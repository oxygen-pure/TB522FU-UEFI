/* Mojito TB522FU front camera driver: SmartSens SC820ACS -> CSIPHY3/CSID0/VFE0 -> AVStream NV12. */
#include <ntddk.h>
#include <windef.h>
#define NOBITMAP
#include <mmreg.h>
#undef NOBITMAP
#include <unknown.h>
#include <ks.h>
#include <ksmedia.h>
#include "cam_front_tables.h"
#include "cam_front_gamma.h"

#define TLMM_BASE        0x0F100000ULL
#define TLMM_SIZE        0x00102000U
#define TLMM_BIT_OE      (1U << 9)
#define TLMM_IO_OUT      (1U << 1)
#define TLMM_IO_IN       (1U << 0)
#define TLMM_PULL_UP     0x3U
#define TLMM_FUNC_GPIO   0U
#define TLMM_DRV_2MA     (0U << 6)

#define CAM_RESET_PIN 15
#define CAM_SDA_PIN   115
#define CAM_SCL_PIN   116
#define CAM_MCLK_PIN  90

#define GCC_BASE         0x00100000ULL
#define GCC_SIZE         0x00100000U
#define GCC_CAM_BIST_AHB 0x000A0004U
#define CAMCC_BASE       0x0ADE0000ULL
#define CAMCC_SIZE       0x00020000U
#define CAMCC_TITAN_GDSCR 0x1134CU
#define CAMCC_TITAN_CFG   0x11350U
#define GCC_CAM_HF_AXI   0x00026014U
#define CSIPHY3_BASE     0x0ADAF000ULL
#define CSIPHY3_SIZE     0x00002000U
#define CSID0_BASE       0x0AD27000ULL
#define CSID0_SIZE       0x00003000U
#define VFE0_BASE        0x0AC86000ULL
#define VFE0_SIZE        0x00010000U
#define FRONT_SENSOR_ADDR 0x36U
#define FRONT_RAW_W       1632U
#define FRONT_RAW_H       1224U
#define FRONT_RAW_STRIDE  2048U
#define FRONT_CROP_X      16U
#define FRONT_CROP_Y      12U
#define CAM2_FRAME_BYTES  (FRONT_RAW_STRIDE * FRONT_RAW_H)
#define CAM2_BUF_STRIDE   0x00280000U
#define CAM2_BUF_TOTAL    0x00800000U
#define CAM2_SLOT_COUNT   3U
#define MOJ_W             1600U
#define MOJ_H             1200U
#define MOJ_OUT_BYTES     (MOJ_W * MOJ_H * 3U / 2U)
#define MOJ_FPS           30U
#define MOJ_FRAME_TIME    333667LL
#define POOL_TAG_DEV     'vDCM'
#define POOL_TAG_BUF     'bMCM'
#define BIST_BASE        0x01760000ULL
#define BIST_SIZE        0x00006000U
#define PLL_MODE_REG     0x00U
#define PLL_OPMODE_REG   0x04U
#define PLL_STATUS_REG   0x0CU
#define PLL_L_REG        0x10U
#define PLL_USER_CTL_REG 0x14U
#define PLL_CONFIG_REG   0x1CU
#define PLL_CONFIG_U_REG 0x20U
#define PLL_CONFIG_U1    0x24U
#define RCG1_CMD         0x401CU
#define RCG1_CFG         0x4020U
#define RCG1_M           0x4024U
#define RCG1_N           0x4028U
#define RCG1_D           0x402CU
#define RCG1_BRANCH      0x4034U

static volatile UINT8 *gTlmm;

static VOID RegD(PCWSTR Name, ULONG V)
{
    (VOID)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_cam_front",
                                Name, REG_DWORD, &V, sizeof(V));
}

static ULONG RegQ(PCWSTR Name, ULONG Def)
{
    RTL_QUERY_REGISTRY_TABLE tab[2];
    ULONG val = Def;
    RtlZeroMemory(tab, sizeof(tab));
    tab[0].Flags = RTL_QUERY_REGISTRY_DIRECT;
    tab[0].Name = (PWSTR)Name;
    tab[0].EntryContext = &val;
    tab[0].DefaultType = REG_DWORD;
    tab[0].DefaultData = &Def;
    tab[0].DefaultLength = sizeof(Def);
    if (!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"mojito_cam_front",
                                          tab, NULL, NULL)))
        return Def;
    return val;
}

static VOID RegDHist(WCHAR Tag, UINT32 Idx, ULONG V)
{
    WCHAR name[12];
    name[0] = L'C'; name[1] = L'a'; name[2] = L'm'; name[3] = L'A'; name[4] = L'e';
    name[5] = Tag;
    name[6] = (WCHAR)(L'0' + (Idx % 10U));
    name[7] = 0;
    (VOID)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_cam_front",
                                name, REG_DWORD, &V, sizeof(V));
}
static inline volatile UINT32 *PinCtl(UINT32 pin) { return (volatile UINT32 *)(gTlmm + (SIZE_T)pin * 0x1000U); }
static inline volatile UINT32 *PinIo(UINT32 pin) { return (volatile UINT32 *)(gTlmm + (SIZE_T)pin * 0x1000U + 4U); }
static inline UINT32 Rd32(volatile UINT32 *p) { return READ_REGISTER_ULONG((PULONG)p); }
static inline void Wr32(volatile UINT32 *p, UINT32 v) { WRITE_REGISTER_ULONG((PULONG)p, v); }
static inline UINT32 RdReg(volatile UINT8 *b, ULONG off) { return Rd32((volatile UINT32 *)(b + off)); }
static inline void WrReg(volatile UINT8 *b, ULONG off, UINT32 v) { Wr32((volatile UINT32 *)(b + off), v); }
static VOID Dly(VOID) { KeStallExecutionProcessor(5); }

typedef struct { UINT32 Sda, Scl, OrigSda, OrigScl; BOOLEAN Inited; } BUS;
static BUS gBus;

typedef struct _CAM_DEVICE CAM_DEVICE;
typedef struct _CAM_PIN CAM_PIN;

struct _CAM_DEVICE {
    PKSDEVICE Device;
    PKSPIN ActivePin;
    volatile LONG Running;
    volatile LONG StopThread;
    KEVENT ThreadStopEvent;
    PKTHREAD ThreadObj;
    KMUTEX StagingLock;
    BOOLEAN LockInit;

    volatile UINT8 *Phy;
    volatile UINT8 *Csid;
    volatile UINT8 *Vfe;
    PVOID RawVa[CAM2_SLOT_COUNT];
    PHYSICAL_ADDRESS RawPhys[CAM2_SLOT_COUNT];
    PMDL RawMdl[CAM2_SLOT_COUNT];
    PVOID StagingVa;
    UINT32 OrigResetCtl;
    UINT32 OrigMclkCtl;
    BOOLEAN HwReady;

    UINT32 DoneSlot;
    UINT32 FrameSeq;
    UINT32 FramesDone;
    UINT32 FramesConverted;
    UINT32 FramesDelivered;
    UINT32 FramesDropped;
    UINT32 LastAvgY;
    UINT32 LastRawAvg;
    UINT32 LastRawAvgC;
    UINT32 LastRawAvgB;
    UINT32 Exposure;      /* integration lines */
    UINT32 GainA;         /* 0x3e07 fine gain */
    UINT32 AeVts;         /* current VTS lines */
    UINT32 AeVtsMax;      /* max VTS when trading fps for exposure */
    UINT32 AeTarget;      /* target average Y */
    UINT32 AeFrames;
    BOOLEAN AeOff;
    UINT32 LastConvUs;
    UINT32 LastSetExpFrame;

    BOOLEAN StagingValid;
    UINT8 LutR[1024];
    UINT8 LutG[1024];
    UINT8 LutB[1024];
    UINT32 LutWhite;
    UINT32 LutBlack;
    UINT32 WbR;
    UINT32 WbB;
    UINT32 Sat;
    UINT32 ToneWhite;
    UINT32 ToneBlack;
    BOOLEAN LutsInit;
    UINT16 Line0[FRONT_RAW_W + 4U];
    UINT16 Line1[FRONT_RAW_W + 4U];
    UINT16 Line2[FRONT_RAW_W + 4U];
};

struct _CAM_PIN {
    PKSPIN Pin;
    CAM_DEVICE *Dev;
    KS_VIDEOINFOHEADER VideoInfoHeader;
    PIKSREFERENCECLOCK Clock;
    KSSTATE State;
};

static VOID BusInit(BUS *b)
{
    UINT32 s, c;
    if (b->Inited) return;
    s = Rd32(PinCtl(b->Sda)); c = Rd32(PinCtl(b->Scl));
    b->OrigSda = s; b->OrigScl = c;
    b->Inited = TRUE;
    Wr32(PinIo(b->Sda), 0); Wr32(PinIo(b->Scl), 0);
    s = (s & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
    c = (c & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
    Wr32(PinCtl(b->Sda), s); Wr32(PinCtl(b->Scl), c);
    Dly();
}
static VOID BusRestore(BUS *b)
{
    if (!b->Inited) return;
    Wr32(PinCtl(b->Sda), b->OrigSda);
    Wr32(PinCtl(b->Scl), b->OrigScl);
    b->Inited = FALSE;
}
static VOID SdaLow(BUS *b) { Wr32(PinIo(b->Sda), 0); Wr32(PinCtl(b->Sda), Rd32(PinCtl(b->Sda)) | TLMM_BIT_OE); }
static VOID SdaRel(BUS *b) { Wr32(PinCtl(b->Sda), Rd32(PinCtl(b->Sda)) & ~TLMM_BIT_OE); }
static VOID SclLow(BUS *b) { Wr32(PinIo(b->Scl), 0); Wr32(PinCtl(b->Scl), Rd32(PinCtl(b->Scl)) | TLMM_BIT_OE); }
static VOID SclRel(BUS *b) { Wr32(PinCtl(b->Scl), Rd32(PinCtl(b->Scl)) & ~TLMM_BIT_OE); }
static BOOLEAN SdaRead(BUS *b) { return (Rd32(PinIo(b->Sda)) & TLMM_IO_IN) != 0; }
static BOOLEAN SclRead(BUS *b) { return (Rd32(PinIo(b->Scl)) & TLMM_IO_IN) != 0; }

static VOID I2cStart(BUS *b) { SdaRel(b); SclRel(b); Dly(); SdaLow(b); Dly(); SclLow(b); Dly(); }
static VOID I2cStop(BUS *b) { SdaLow(b); Dly(); SclRel(b); Dly(); SdaRel(b); Dly(); }
static BOOLEAN I2cWriteByte(BUS *b, UINT8 v)
{
    SIZE_T i; BOOLEAN ack;
    for (i = 0; i < 8; i++) {
        if (v & (1U << (7U - i))) SdaRel(b); else SdaLow(b);
        Dly(); SclRel(b); Dly(); SclLow(b); Dly();
    }
    SdaRel(b); Dly(); SclRel(b); Dly();
    ack = !SdaRead(b); Dly();
    SclLow(b); Dly();
    return ack;
}
static UINT8 I2cReadByte(BUS *b, BOOLEAN ack)
{
    SIZE_T i; UINT8 v = 0;
    SdaRel(b);
    for (i = 0; i < 8; i++) {
        Dly(); SclRel(b); Dly();
        v = (UINT8)((v << 1) | (SdaRead(b) ? 1 : 0));
        SclLow(b); Dly();
    }
    if (ack) SdaLow(b); else SdaRel(b);
    Dly(); SclRel(b); Dly(); SclLow(b); Dly(); SdaRel(b);
    return v;
}

static BOOLEAN I2cWriteReg(BUS *b, UINT8 addr7, UINT8 reg, UINT8 val, ULONG *mask)
{
    BOOLEAN ok;
    I2cStart(b);
    ok = I2cWriteByte(b, (UINT8)(addr7 << 1)); *mask |= ok ? 1 : 2;
    if (ok) { ok = I2cWriteByte(b, reg); *mask |= ok ? 4 : 8; }
    if (ok) { ok = I2cWriteByte(b, val); *mask |= ok ? 0x10 : 0x20; }
    I2cStop(b);
    return ok;
}

static BOOLEAN I2cReadRegs(BUS *b, UINT8 addr7, UINT8 reg, UINT8 *out, ULONG *mask)
{
    BOOLEAN ok;
    I2cStart(b);
    ok = I2cWriteByte(b, (UINT8)(addr7 << 1)); *mask |= ok ? 1 : 2;
    if (ok) { ok = I2cWriteByte(b, reg); *mask |= ok ? 4 : 8; }
    if (ok) {
        I2cStart(b);
        ok = I2cWriteByte(b, (UINT8)((addr7 << 1) | 1)); *mask |= ok ? 0x10 : 0x20;
        if (ok) {
            out[0] = I2cReadByte(b, TRUE);
            out[1] = I2cReadByte(b, FALSE);
            *mask |= 0x40;
        }
    }
    I2cStop(b);
    return ok;
}

static BOOLEAN I2cWriteReg16(BUS *b, UINT8 addr7, UINT16 reg, UINT8 val, ULONG *mask)
{
    BOOLEAN ok;
    I2cStart(b);
    ok = I2cWriteByte(b, (UINT8)(addr7 << 1)); *mask |= ok ? 1 : 2;
    if (ok) { ok = I2cWriteByte(b, (UINT8)(reg >> 8)); *mask |= ok ? 4 : 8; }
    if (ok) { ok = I2cWriteByte(b, (UINT8)(reg & 0xFF)); *mask |= ok ? 0x10 : 0x20; }
    if (ok) { ok = I2cWriteByte(b, val); *mask |= ok ? 0x40 : 0x80; }
    I2cStop(b);
    return ok;
}

static BOOLEAN I2cReadRegs16(BUS *b, UINT8 addr7, UINT16 reg, UINT8 *out, UINT32 n, ULONG *mask)
{
    BOOLEAN ok;
    UINT32 i;
    I2cStart(b);
    ok = I2cWriteByte(b, (UINT8)(addr7 << 1)); *mask |= ok ? 1 : 2;
    if (ok) { ok = I2cWriteByte(b, (UINT8)(reg >> 8)); *mask |= ok ? 4 : 8; }
    if (ok) { ok = I2cWriteByte(b, (UINT8)(reg & 0xFF)); *mask |= ok ? 0x10 : 0x20; }
    if (ok) {
        I2cStart(b);
        ok = I2cWriteByte(b, (UINT8)((addr7 << 1) | 1)); *mask |= ok ? 0x40 : 0x80;
        if (ok) {
            for (i = 0; i < n; i++) out[i] = I2cReadByte(b, (i + 1U < n) ? TRUE : FALSE);
            *mask |= 0x100;
        }
    }
    I2cStop(b);
    return ok;
}


typedef struct { UINT8 magic[4]; UINT32 version; } CMDDB_HDR;
struct CMDDB_RSC { UINT16 slv_id, header_offset, data_offset, cnt, version, rsv[3]; };
struct CMDDB_ENT { UINT8 id[8]; UINT32 priority[2]; UINT32 addr; UINT16 len; UINT16 offset; };

static UINT32 FindCmdDbAddr(volatile UINT8 *db, const char *name)
{
    struct CMDDB_RSC *r;
    UINT32 i, j;
    if (!db) return 0;
    /* magic 0xdb 0x30 0x03 0x0c at offset 4 */
    if (Rd32((volatile UINT32 *)(db + 4)) != 0x0c0330dbU) return 0;
    {
        volatile UINT8 *hdr = db;
        volatile UINT8 *data = db + 0x30; /* header size 8 + 8*16 = 136? actually hdr 8 + 8*16? */
        /* compute header size: version(4)+magic(4)+8*rsc_hdr(16)+checksum(4)+reserved(4) = 12+128=140? use 8+8*16+8=144? */
        /* Linux struct: version u32 + magic[4] + header[8] (each 16) + checksum u32 + reserved u32 = 4+4+128+4+4=144=0x90 */
        data = db + 0x90;
        r = (struct CMDDB_RSC *)(hdr + 8);
        for (i = 0; i < 8 && r[i].slv_id; i++) {
            UINT32 hoff = r[i].header_offset, doff = r[i].data_offset, cnt = r[i].cnt;
            volatile UINT8 *eh = data + hoff;
            volatile UINT8 *ed = data + doff;
            for (j = 0; j < cnt; j++) {
                struct CMDDB_ENT *e = (struct CMDDB_ENT *)(eh + j * sizeof(struct CMDDB_ENT));
                UINT32 k; INT ok = 1;
                for (k = 0; k < 8; k++) {
                    char a = (char)e->id[k], b = name[k];
                    if (!b) break;
                    if (a != b) { ok = 0; break; }
                }
                if (ok) return *(UINT32 *)((volatile UINT8 *)e + 16);
            }
            (void)ed;
        }
    }
    return 0;
}


static UINT32 FindCmdDbAuxLen(volatile UINT8 *db, const char *name, volatile UINT8 **outAux)
{
    struct CMDDB_RSC *r;
    UINT32 i, j;
    if (!db) return 0;
    if (Rd32((volatile UINT32 *)(db + 4)) != 0x0c0330dbU) return 0;
    r = (struct CMDDB_RSC *)(db + 8);
    for (i = 0; i < 8 && r[i].slv_id; i++) {
        UINT32 cnt = r[i].cnt;
        volatile UINT8 *eh = db + 0x90 + r[i].header_offset;
        for (j = 0; j < cnt; j++) {
            struct CMDDB_ENT *e = (struct CMDDB_ENT *)(eh + j * sizeof(struct CMDDB_ENT));
            UINT32 k; INT ok = 1;
            for (k = 0; k < 8; k++) {
                char a = (char)e->id[k], b = name[k];
                if (!b) break;
                if (a != b) { ok = 0; break; }
            }
            if (ok) {
                *outAux = db + 0x90 + r[i].data_offset + e->offset;
                return e->len;
            }
        }
    }
    return 0;
}

#define RSC_PA        0x16520000ULL
#define RSC_SIZE      0x10000U
#define TCS_OFF       0x0D00U
#define TCS_STRIDE    672U
#define TCS_CONTROL   0x24U
#define TCS_CMD_EN    0x2CU
#define TCS_CMD_MSGID 0x34U
#define TCS_CMD_ADDR  0x38U
#define TCS_CMD_DATA  0x3CU
#define RSC_IRQ_EN    0x00U
#define RSC_IRQ_ST    0x04U
#define RSC_IRQ_CLR   0x08U

static VOID WrSync(volatile UINT8 *b, ULONG off, UINT32 v)
{
    ULONG i;
    Wr32((volatile UINT32 *)(b + off), v);
    for (i = 0; i < 50000; i++) {
        if (Rd32((volatile UINT32 *)(b + off)) == v) return;
        KeStallExecutionProcessor(1);
    }
}

static ULONG RpmhWrite3(volatile UINT8 *rsc, UINT32 base_addr,
                         UINT32 a0, UINT32 d0, UINT32 a1, UINT32 d1,
                         UINT32 a2, UINT32 d2)
{
    ULONG tcs;
    volatile UINT8 *tb = NULL;
    UINT32 ctl;
    ULONG j, i;
    UINT32 addrs[3] = {a0, a1, a2}, data[3] = {d0, d1, d2};
    if (!rsc || !base_addr) return 0;
    for (tcs = 0; tcs < 3; tcs++) {
        tb = rsc + TCS_OFF + tcs * TCS_STRIDE;
        if (Rd32((volatile UINT32 *)(tb + TCS_CMD_EN)) == 0) break;
    }
    if (tcs == 3) return 0;
    ctl = Rd32((volatile UINT32 *)(tb + TCS_CONTROL));
    ctl &= ~(1U << 24); WrSync(tb, TCS_CONTROL, ctl);
    ctl &= ~(1U << 16); WrSync(tb, TCS_CONTROL, ctl);
    WrSync(tb, TCS_CMD_EN, 0);
    for (j = 0; j < 3; j++) {
        volatile UINT8 *cb = tb + TCS_CMD_MSGID + j * 24U;
        Wr32((volatile UINT32 *)(cb), 0x10108U);
        Wr32((volatile UINT32 *)(cb + (TCS_CMD_ADDR - TCS_CMD_MSGID)), base_addr + addrs[j]);
        Wr32((volatile UINT32 *)(cb + (TCS_CMD_DATA - TCS_CMD_MSGID)), data[j]);
    }
    /* Enable IRQ for active TCSes (bits 0..2), then enable commands + trigger. */
    Wr32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_EN), 0x7U);
    WrSync(tb, TCS_CMD_EN, 0x7U);
    WrSync(tb, TCS_CONTROL, (ctl & ~((1U<<16)|(1U<<24))) | (1U << 16));
    Wr32((volatile UINT32 *)(tb + TCS_CONTROL), (ctl & ~((1U<<16)|(1U<<24))) | (1U<<16) | (1U<<24));
    for (i = 0; i < 200; i++) {
        if (Rd32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_ST)) & (1U << tcs)) break;
        KeStallExecutionProcessor(500);
    }
    {
        UINT32 st = Rd32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_ST));
        /* clear trigger/enable then command enable and irq status */
        ctl = Rd32((volatile UINT32 *)(tb + TCS_CONTROL));
        ctl &= ~(1U << 24); WrSync(tb, TCS_CONTROL, ctl);
        ctl &= ~(1U << 16); WrSync(tb, TCS_CONTROL, ctl);
        Wr32((volatile UINT32 *)(tb + TCS_CMD_EN), 0);
        Wr32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_CLR), (1U << tcs));
        return (st & (1U << tcs)) ? (tcs + 1) : 0;
    }
}

static UINT32 RpmhRead1(volatile UINT8 *rsc, UINT32 addr, ULONG *outSt, ULONG *outWait)
{
    ULONG tcs, i;
    volatile UINT8 *tb = NULL;
    UINT32 ctl, st = 0, resp = 0;
    if (!rsc || !addr) return 0;
    for (tcs = 0; tcs < 3; tcs++) {
        tb = rsc + TCS_OFF + tcs * TCS_STRIDE;
        if (Rd32((volatile UINT32 *)(tb + TCS_CMD_EN)) == 0) break;
    }
    if (tcs == 3) { *outSt = 0xFFFFFFFF; return 0; }
    ctl = Rd32((volatile UINT32 *)(tb + TCS_CONTROL));
    ctl &= ~(1U << 24); WrSync(tb, TCS_CONTROL, ctl);
    ctl &= ~(1U << 16); WrSync(tb, TCS_CONTROL, ctl);
    WrSync(tb, TCS_CMD_EN, 0);
    {
        volatile UINT8 *cb = tb + TCS_CMD_MSGID;
        Wr32((volatile UINT32 *)(cb), 0x108U);
        Wr32((volatile UINT32 *)(cb + (TCS_CMD_ADDR - TCS_CMD_MSGID)), addr);
        Wr32((volatile UINT32 *)(cb + (TCS_CMD_DATA - TCS_CMD_MSGID)), 0);
    }
    Wr32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_EN), 0x7U);
    WrSync(tb, TCS_CMD_EN, 0x1U);
    ctl &= ~((1U<<16)|(1U<<24));
    WrSync(tb, TCS_CONTROL, ctl | (1U<<16));
    Wr32((volatile UINT32 *)(tb + TCS_CONTROL), ctl | (1U<<16) | (1U<<24));
    for (i = 0; i < 200; i++) {
        if (Rd32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_ST)) & (1U << tcs)) break;
        KeStallExecutionProcessor(500);
    }
    st = Rd32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_ST));
    if (st & (1U << tcs)) resp = Rd32((volatile UINT32 *)(tb + 0x44U));
    *outSt = st; *outWait = (ULONG)i;
    ctl = Rd32((volatile UINT32 *)(tb + TCS_CONTROL));
    ctl &= ~(1U << 24); WrSync(tb, TCS_CONTROL, ctl);
    ctl &= ~(1U << 16); WrSync(tb, TCS_CONTROL, ctl);
    Wr32((volatile UINT32 *)(tb + TCS_CMD_EN), 0);
    Wr32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_CLR), (1U << tcs));
    return resp;
}

/* ---- Camera C2: CAMCC / CSIPHY5 / CSID0 / VFE0 raw capture ---- */
static UINT32 gClkErr;
static UINT32 gSensFail;
static UINT32 gSensLastReg;

typedef struct { UINT32 Nz, Xor, Min, Max, W[8]; } BUF_STATS;

static VOID SleepMs(ULONG ms)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)ms * 10000LL;
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &d);
}

static VOID SensWr16(UINT16 reg, UINT8 val)
{
    ULONG m = 0;
    if (!I2cWriteReg16(&gBus, FRONT_SENSOR_ADDR, reg, val, &m)) {
        gSensFail++;
        gSensLastReg = ((UINT32)reg << 8) | val;
    }
}

static UINT32 SensRd16(UINT16 reg, UINT32 n)
{
    UINT8 buf[4] = {0,0,0,0};
    ULONG m = 0;
    if (!I2cReadRegs16(&gBus, FRONT_SENSOR_ADDR, reg, buf, n, &m)) return 0xFFFFFFFFU;
    if (n == 1U) return buf[0];
    return ((UINT32)buf[0] << 8) | buf[1];
}

static VOID SensWriteAe(CAM_DEVICE *dev)
{
    UINT32 code = dev->Exposure * 32U; /* 20-bit code, 1/32 line units */
    SensWr16(0x320EU, (UINT8)((dev->AeVts >> 8) & 0xFFU));
    SensWr16(0x320FU, (UINT8)(dev->AeVts & 0xFFU));
    SensWr16(0x3E20U, (UINT8)((code >> 20) & 0x0FU));
    SensWr16(0x3E00U, (UINT8)((code >> 16) & 0x0FU));
    SensWr16(0x3E01U, (UINT8)((code >> 8) & 0xFFU));
    SensWr16(0x3E02U, (UINT8)(code & 0xFFU));
    SensWr16(0x3E08U, 0x08U);          /* standard coarse gain step (0x23 distorted channels) */
    SensWr16(0x3E07U, (UINT8)(dev->GainA & 0xFFU));
}

static ULONG GdscEnable(volatile UINT8 *b, UINT32 gdscrOff, UINT32 cfgOff,
                        UINT32 *outPre, UINT32 *outPost, UINT32 *outCfg)
{
    UINT32 gdscr = RdReg(b, gdscrOff), v;
    ULONG i;
    if (outPre) *outPre = gdscr;
    v = (gdscr & ~0x00FFF006U) | 0x0022F000U;
    WrReg(b, gdscrOff, v);
    v = RdReg(b, gdscrOff);
    WrReg(b, gdscrOff, (v & ~1U) | 0x800U);
    for (i = 0; i < 200; i++) {
        if (RdReg(b, cfgOff) & 0x00010000U) break;
        KeStallExecutionProcessor(1000);
    }
    if (outPost) *outPost = RdReg(b, gdscrOff);
    if (outCfg) *outCfg = RdReg(b, cfgOff);
    return i;
}

/* Taycan ELU (lucid_evo) PLL config/enable, matching Linux clk-alpha-pll. */
static ULONG CamPllEnable(volatile UINT8 *b, UINT32 off, UINT32 l, UINT32 alpha,
                          UINT32 uctl, UINT32 cfg, UINT32 cfgu, UINT32 cfgu1)
{
    UINT32 mode, op;
    ULONG i;
    mode = RdReg(b, off + 0x00U);
    op = RdReg(b, off + 0x04U);
    if ((op & 1U) && (mode & 1U)) return 0;
    WrReg(b, off + 0x10U, l | 0x00440000U); /* L_VAL + TRION cal value */
    WrReg(b, off + 0x14U, alpha);
    WrReg(b, off + 0x20U, cfg);
    WrReg(b, off + 0x24U, cfgu);
    WrReg(b, off + 0x28U, cfgu1);
    WrReg(b, off + 0x18U, uctl);
    WrReg(b, off + 0x1CU, 2U);              /* USER_CTL_U */
    WrReg(b, off + 0x00U, RdReg(b, off + 0x00U) & ~1U);
    WrReg(b, off + 0x04U, 0U);
    WrReg(b, off + 0x00U, RdReg(b, off + 0x00U) | 4U); /* RESET_N */
    if (RdReg(b, off + 0x00U) & 0x100U) {
        /* PCAL not done: enable once, then disable, like prepare(). */
        WrReg(b, off + 0x00U, RdReg(b, off + 0x00U) | 4U);
        WrReg(b, off + 0x04U, 1U);
        for (i = 0; i < 2000; i++) {
            if (RdReg(b, off + 0x00U) & 0x80000000U) break;
            KeStallExecutionProcessor(1);
        }
        WrReg(b, off + 0x18U, RdReg(b, off + 0x18U) | 7U);
        WrReg(b, off + 0x00U, RdReg(b, off + 0x00U) | 1U);
        WrReg(b, off + 0x00U, RdReg(b, off + 0x00U) & ~1U);
        WrReg(b, off + 0x18U, RdReg(b, off + 0x18U) & ~7U);
        WrReg(b, off + 0x04U, 0U);
    }
    WrReg(b, off + 0x00U, RdReg(b, off + 0x00U) | 4U);
    WrReg(b, off + 0x04U, 1U);
    for (i = 0; i < 2000; i++) {
        if (RdReg(b, off + 0x00U) & 0x80000000U) break;
        KeStallExecutionProcessor(1);
    }
    WrReg(b, off + 0x18U, RdReg(b, off + 0x18U) | 7U);
    WrReg(b, off + 0x00U, RdReg(b, off + 0x00U) | 1U);
    return i;
}

static BOOLEAN RcgSet(volatile UINT8 *b, UINT32 cmd, UINT32 cfg)
{
    UINT32 v;
    ULONG i;
    BOOLEAN ok = TRUE;
    v = RdReg(b, cmd);
    WrReg(b, cmd, v | 2U);
    for (i = 0; i < 500; i++) {
        if (!(RdReg(b, cmd) & 0x80000000U)) break;
        KeStallExecutionProcessor(1);
    }
    if (i == 500) ok = FALSE;
    v = RdReg(b, cmd + 4U);
    v = (v & ~0x10371FU) | (cfg & 0x10371FU);
    WrReg(b, cmd + 4U, v);
    v = RdReg(b, cmd);
    WrReg(b, cmd, v | 1U);
    for (i = 0; i < 500; i++) {
        if (!(RdReg(b, cmd) & 1U)) break;
        KeStallExecutionProcessor(1);
    }
    if (i == 500) ok = FALSE;
    v = RdReg(b, cmd);
    WrReg(b, cmd, v & ~2U);
    return ok;
}

static BOOLEAN BranchOn(volatile UINT8 *b, UINT32 reg, BOOLEAN waitHalt)
{
    UINT32 v;
    ULONG i;
    WrReg(b, reg, RdReg(b, reg) | 1U);
    if (!waitHalt) return TRUE;
    for (i = 0; i < 1000; i++) {
        v = RdReg(b, reg);
        if (!(v & 0x80000000U) || (((v >> 28) & 7U) == 2U)) return TRUE;
        KeStallExecutionProcessor(1);
    }
    return FALSE;
}

static UINT32 Phy3Init(volatile UINT8 *phy, UINT32 *outRefWait)
{
    UINT32 settleNs, count, settle, i, v;
    ULONG wait;
    /* SC820ACS 3264x2448/1632x1224 mode: 272 MHz pixel clock, 4 lanes -> 340 MHz link. */
    settleNs = 85U + (UINT32)((6ULL * 1000000000ULL) / (2ULL * 340000000ULL));
    count = (UINT32)(((UINT64)settleNs * 400000000ULL) / 1000000000ULL);
    settle = count - 10U;
    WrReg(phy, 0x1000U, 1U); /* reset assert */
    KeStallExecutionProcessor(25);
    for (wait = 0; wait < 10000; wait++) {
        if (RdReg(phy, 0x1184U) & 0x80U) break;
        KeStallExecutionProcessor(1);
    }
    if (outRefWait) *outRefWait = (UINT32)wait;
    WrReg(phy, 0x1014U, 0xD5U); /* clk lane 7 + data lanes 0..3 */
    WrReg(phy, 0x1084U, 0U);
    WrReg(phy, 0x108CU, 0U);
    KeStallExecutionProcessor(10);
    WrReg(phy, 0x101CU, 0x7AU);
    WrReg(phy, 0x1018U, 1U);
    for (i = 0; i < sizeof(gFrontDphyInit) / sizeof(gFrontDphyInit[0]); i++) {
        v = gFrontDphyInit[i].val;
        if (gFrontDphyInit[i].param == 2U) v = settle;
        else if (gFrontDphyInit[i].param == 7U) v = 0U;
        WrReg(phy, gFrontDphyInit[i].addr, v);
        if (gFrontDphyInit[i].delay)
            KeStallExecutionProcessor(gFrontDphyInit[i].delay + 5U);
    }
    for (i = 0; i < 11; i++) WrReg(phy, 0x102CU + 4U * i, 0U);
    WrReg(phy, 0x1000U, 2U); /* reset release */
    KeStallExecutionProcessor(15);
    return settle;
}

static ULONG Csid0Reset(volatile UINT8 *csid, UINT32 *outTop)
{
    ULONG i;
    WrReg(csid, 0x8CU, 0x9U);
    WrReg(csid, 0x88U, 0x9U);
    WrReg(csid, 0xACU, 0x00010000U);
    WrReg(csid, 0xA8U, 0x00010000U);
    WrReg(csid, 0x14U, 1U);
    WrReg(csid, 0x0CU, 0x11U);
    WrReg(csid, 0x10U, 0x05U);
    for (i = 0; i < 500; i++) {
        if (RdReg(csid, 0x84U) & 1U) break;
        KeStallExecutionProcessor(1000);
    }
    if (outTop) *outTop = RdReg(csid, 0x84U);
    return i;
}

static VOID Csid0Config(volatile UINT8 *csid)
{
    UINT32 i, v;
    WrReg(csid, 0x400U, 0x00432103U); /* 4 lanes, lane_assign 0x3210, phy3 -> base idx 4 */
    WrReg(csid, 0x404U, 1U);          /* ECC correction */
    for (i = 0; i < 5; i++) {
        WrReg(csid, 0x114U + i * 0x10U + 4U, i == 0 ? 0x00800000U : 0U);
        WrReg(csid, 0x11CU + i * 0x10U, 0xFFFFFFFFU);
    }
    WrReg(csid, 0xA8U, 0x00010000U);
    WrReg(csid, 0xACU, 0xFFFFFFFFU);
    WrReg(csid, 0x88U, 0x00010009U);
    WrReg(csid, 0x8CU, 0xFFFFFFFFU);
    WrReg(csid, 0x14U, 1U);
    WrReg(csid, 0xE00U, 0x002BF160U); /* timestamp + payload-only + RAW10 */
    WrReg(csid, 0xE10U, 0x00008000U);
    WrReg(csid, 0xE14U, 9U);
    WrReg(csid, 0xE04U, 0U);
    v = RdReg(csid, 0xE00U);
    WrReg(csid, 0xE00U, v | 0x80000000U);
    for (i = 0; i < 2; i++) {
        WrReg(csid, 0x1CU, 0x100U);
        WrReg(csid, 0x20U, 1U);
    }
    WrReg(csid, 0x18U, 0x100U);
    WrReg(csid, 0x20U, 1U);
    WrReg(csid, 0xE04U, 1U);
}

static VOID Vfe0Start(volatile UINT8 *vfe, UINT64 phys0, UINT64 phys1)
{
    const UINT32 wm = 0x2400U; /* BUS_REG_BASE 0x800 + 0x500 + RDI0_WM(23)*0x100 */
    WrReg(vfe, 0x808U, 0x07FFFFFFU);
    WrReg(vfe, 0x928U, 0U);
    WrReg(vfe, wm + 0x08U, 9792U); /* ALIGN(2040,16)*1224 >> 8 */
    WrReg(vfe, wm + 0x0CU, 0xFFFFU);
    WrReg(vfe, wm + 0x14U, 0xFFFFU);
    WrReg(vfe, wm + 0x18U, 0U);
    WrReg(vfe, wm + 0x38U, 0U);
    WrReg(vfe, wm + 0x3CU, 1U);
    WrReg(vfe, wm + 0x30U, 0U);
    WrReg(vfe, wm + 0x34U, 1U);
    WrReg(vfe, wm + 0x60U, 1U);
    WrReg(vfe, wm + 0x64U, 0xFFFFFFFFU);
    WrReg(vfe, wm + 0x00U, 0x00010001U);
    WrReg(vfe, wm + 0x04U, (UINT32)(phys0 >> 8));
    WrReg(vfe, wm + 0x04U, (UINT32)(phys1 >> 8));
}

static NTSTATUS SmmuRegisterCam(UINT32 *outWords, UINT32 *outIosb)
{
    UNICODE_STRING devName;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    UINT8 in[0x48], out[0x30];
    NTSTATUS st;
    ULONG i;
    RtlZeroMemory(in, sizeof(in));
    RtlZeroMemory(out, sizeof(out));
    RtlZeroMemory(&iosb, sizeof(iosb));
    in[0] = 0x48; in[4] = 1; in[8] = 1;
    in[12] = 'C'; in[13] = 'A'; in[14] = 'M'; in[15] = 'R';
    in[16] = 1;
    in[0x28] = 0x00; in[0x29] = 0x1C; /* SID 0x1c00 */
    in[0x2C] = 0x00;                   /* exact match mask */
    RtlInitUnicodeString(&devName, L"\\Device\\QcomSmmu");
    InitializeObjectAttributes(&oa, &devName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    st = ZwCreateFile(&h, 0xC0100000, &oa, &iosb, NULL, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(st)) {
        if (outIosb) *outIosb = (UINT32)st;
        return st;
    }
    st = ZwDeviceIoControlFile(h, NULL, NULL, NULL, &iosb, 0x22A600, in, sizeof(in), out, sizeof(out));
    ZwClose(h);
    if (outIosb) *outIosb = (UINT32)iosb.Status;
    if (outWords) for (i = 0; i < 6; i++) outWords[i] = *(UINT32 UNALIGNED *)(out + i * 4U);
    if (NT_SUCCESS(st) && !NT_SUCCESS(iosb.Status)) st = iosb.Status;
    return st;
}

static VOID DumpFileK(PCWSTR Path, PVOID Buf, ULONG Len)
{
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    LARGE_INTEGER off;
    NTSTATUS st;
    ULONG done = 0;
    RtlInitUnicodeString(&us, Path);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    st = ZwCreateFile(&h, GENERIC_WRITE | SYNCHRONIZE, &oa, &iosb, NULL,
                      FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF,
                      FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(st)) { RegD(L"CamDumpSt", (UINT32)st); return; }
    off.QuadPart = 0;
    while (done < Len) {
        ULONG chunk = Len - done;
        if (chunk > 0x10000U) chunk = 0x10000U;
        st = ZwWriteFile(h, NULL, NULL, NULL, &iosb, (PUCHAR)Buf + done, chunk, &off, NULL);
        if (!NT_SUCCESS(st)) { RegD(L"CamDumpSt", (UINT32)st); break; }
        done += chunk;
        off.QuadPart += chunk;
    }
    ZwClose(h);
    RegD(L"CamDumpDone", done);
}

static VOID ScanBuf(volatile UINT32 *p, UINT32 bytes, BUF_STATS *s)
{
    UINT32 n = bytes / 4U, i, v;
    UINT32 nz = 0, xr = 0, mn = 0xFFFFFFFFU, mx = 0;
    KeMemoryBarrier();
    for (i = 0; i < 8; i++) s->W[i] = p[i];
    for (i = 0; i < n; i++) {
        v = p[i];
        if (v) nz++;
        xr ^= v;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }
    s->Nz = nz; s->Xor = xr; s->Min = mn; s->Max = mx;
}

static NTSTATUS CamHwBringup(CAM_DEVICE *dev)
{
    PHYSICAL_ADDRESS pa, cpa;
    UINT32 ctl15, ctl90, ctl115, ctl116;
    UINT32 ldo1 = 0, ldo3 = 0, ldo5 = 0, s3g = 0, lf1 = 0, lg3 = 0;
    volatile UINT8 *rsc = NULL;
    UINT8 id[2] = {0,0};
    ULONG rmask = 0;
    BOOLEAN rok;
    UINT32 i, v;

    RegD(L"CamStage", 1);
    if (!gTlmm) {
        pa.QuadPart = TLMM_BASE;
        gTlmm = (volatile UINT8 *)MmMapIoSpaceEx(pa, TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (!gTlmm) { RegD(L"CamErr", 1); return STATUS_INSUFFICIENT_RESOURCES; }
        dev->OrigResetCtl = Rd32(PinCtl(CAM_RESET_PIN));
        dev->OrigMclkCtl = Rd32(PinCtl(CAM_MCLK_PIN));
    }
    if (dev->Vfe) WrReg(dev->Vfe, 0x2400U, 0U);
    if (dev->Csid) WrReg(dev->Csid, 0xE04U, 0U);
    RegD(L"CamStage", 2);

    /* Read RPMh command DB addresses. */
    {
        PHYSICAL_ADDRESS dbpa;
        volatile UINT8 *db = NULL;
        dbpa.QuadPart = 0x81C60000ULL;
        db = (volatile UINT8 *)MmMapIoSpaceEx(dbpa, 0x20000, PAGE_READWRITE | PAGE_NOCACHE);
        if (db) {
            RegD(L"CamCmdDbMagic", Rd32((volatile UINT32 *)(db + 4)));
            ldo1 = FindCmdDbAddr(db, "ldon1");
            ldo3 = FindCmdDbAddr(db, "ldon3");
            ldo5 = FindCmdDbAddr(db, "ldon5");
            s3g  = FindCmdDbAddr(db, "smpg3");
            lf1  = FindCmdDbAddr(db, "ldof1");
            lg3  = FindCmdDbAddr(db, "ldog3");
            RegD(L"CamLdo1Addr", ldo1); RegD(L"CamLdo3Addr", ldo3);
            RegD(L"CamLdo5Addr", ldo5); RegD(L"CamS3gAddr", s3g);
            RegD(L"CamLf1Addr", lf1); RegD(L"CamLg3Addr", lg3);
            MmUnmapIoSpace((PVOID)db, 0x20000);
        }
        cpa.QuadPart = RSC_PA;
        rsc = (volatile UINT8 *)MmMapIoSpaceEx(cpa, RSC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (rsc) RegD(L"CamRscId", Rd32((volatile UINT32 *)(rsc + 0x00)));
    }

    ctl15 = Rd32(PinCtl(CAM_RESET_PIN));
    ctl90 = Rd32(PinCtl(CAM_MCLK_PIN));
    ctl115 = Rd32(PinCtl(CAM_SDA_PIN));
    ctl116 = Rd32(PinCtl(CAM_SCL_PIN));
    RegD(L"CamCtl15", ctl15); RegD(L"CamCtl90", ctl90);
    RegD(L"CamCtl115", ctl115); RegD(L"CamCtl116", ctl116);

    /* Assert reset1 low before changing the sensor rails. */
    Wr32(PinIo(CAM_RESET_PIN), 0);
    Wr32(PinCtl(CAM_RESET_PIN), (ctl15 & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_BIT_OE);
    KeStallExecutionProcessor(2000);

    if (rsc) {
        if (ldo3) (VOID)RpmhWrite3(rsc, ldo3, 0x4, 0, 0x4, 0, 0x4, 0);
        if (ldo1) (VOID)RpmhWrite3(rsc, ldo1, 0x4, 0, 0x4, 0, 0x4, 0);
        if (ldo5) (VOID)RpmhWrite3(rsc, ldo5, 0x4, 0, 0x4, 0, 0x4, 0);
        KeStallExecutionProcessor(8000);

        if (s3g) {
            RegD(L"CamS3gRes", RpmhWrite3(rsc, s3g, 0x0, 1904, 0x8, 7, 0x4, 1));
            KeStallExecutionProcessor(1000);
        }
        if (lf1) {
            RegD(L"CamLf1Res", RpmhWrite3(rsc, lf1, 0x0, 880, 0x8, 7, 0x4, 1));
            KeStallExecutionProcessor(1000);
        }
        if (lg3) {
            RegD(L"CamLg3Res", RpmhWrite3(rsc, lg3, 0x0, 1200, 0x8, 7, 0x4, 1));
            KeStallExecutionProcessor(1000);
        }
        /* cam_vio=ldon3 1.84 V, cam_vdig=ldon1 1.2 V, cam_vana=ldon5 2.8 V. */
        if (ldo3) {
            RegD(L"CamLdo3Res", RpmhWrite3(rsc, ldo3, 0x0, 1840, 0x8, 7, 0x4, 1));
            KeStallExecutionProcessor(1500);
        }
        if (ldo1) {
            RegD(L"CamLdo1Res", RpmhWrite3(rsc, ldo1, 0x0, 1200, 0x8, 7, 0x4, 1));
            KeStallExecutionProcessor(1500);
        }
        if (ldo5) {
            RegD(L"CamLdo5Res", RpmhWrite3(rsc, ldo5, 0x0, 2800, 0x8, 7, 0x4, 1));
            KeStallExecutionProcessor(8000);
        }
        {
            ULONG st = 0, wt = 0;
            if (ldo3) {
                RegD(L"CamL3V", RpmhRead1(rsc, ldo3 + 0x0U, &st, &wt));
                RegD(L"CamL3E", RpmhRead1(rsc, ldo3 + 0x4U, &st, &wt));
            }
            if (ldo1) {
                RegD(L"CamL1V", RpmhRead1(rsc, ldo1 + 0x0U, &st, &wt));
                RegD(L"CamL1E", RpmhRead1(rsc, ldo1 + 0x4U, &st, &wt));
            }
            if (ldo5) {
                RegD(L"CamL5V", RpmhRead1(rsc, ldo5 + 0x0U, &st, &wt));
                RegD(L"CamL5E", RpmhRead1(rsc, ldo5 + 0x4U, &st, &wt));
            }
            RegD(L"CamLdoReadSt", st); RegD(L"CamLdoReadWait", wt);
        }
        MmUnmapIoSpace((PVOID)rsc, RSC_SIZE);
        rsc = NULL;
    }

    /* Release reset1 high. */
    Wr32(PinIo(CAM_RESET_PIN), TLMM_IO_OUT);
    Wr32(PinCtl(CAM_RESET_PIN), (ctl15 & ~0x3FFU) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_BIT_OE);
    KeStallExecutionProcessor(10000);
    RegD(L"CamResetIo", Rd32(PinIo(CAM_RESET_PIN)));
    RegD(L"CamStage", 25);

    /* Enable camera titan-top GDSC, GCC branches, then 24 MHz CAM_BIST_MCLK1 (GPIO90). */
    {
        volatile UINT8 *camcc = NULL, *gcc = NULL, *bist = NULL;
        UINT32 cmd, cfg, br;

        cpa.QuadPart = CAMCC_BASE;
        camcc = (volatile UINT8 *)MmMapIoSpaceEx(cpa, CAMCC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (camcc) {
            UINT32 gdscr = RdReg(camcc, CAMCC_TITAN_GDSCR);
            RegD(L"CamGdscPre", gdscr);
            RegD(L"CamGdscCfgPre", RdReg(camcc, CAMCC_TITAN_CFG));
            v = (gdscr & ~0x00FFF006U) | 0x0022F000U;
            WrReg(camcc, CAMCC_TITAN_GDSCR, v);
            v = RdReg(camcc, CAMCC_TITAN_GDSCR);
            WrReg(camcc, CAMCC_TITAN_GDSCR, (v & ~1U) | 0x800U);
            for (i = 0; i < 200; i++) {
                if (RdReg(camcc, CAMCC_TITAN_CFG) & 0x00010000U) break;
                KeStallExecutionProcessor(1000);
            }
            RegD(L"CamGdscWait", (UINT32)i);
            RegD(L"CamGdscPost", RdReg(camcc, CAMCC_TITAN_GDSCR));
            RegD(L"CamGdscCfgPost", RdReg(camcc, CAMCC_TITAN_CFG));
        }

        cpa.QuadPart = GCC_BASE;
        gcc = (volatile UINT8 *)MmMapIoSpaceEx(cpa, GCC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (gcc) {
            v = RdReg(gcc, GCC_CAM_BIST_AHB); WrReg(gcc, GCC_CAM_BIST_AHB, v | 1U);
            v = RdReg(gcc, 0x26004U); WrReg(gcc, 0x26004U, v | 1U);
            v = RdReg(gcc, 0x26034U); WrReg(gcc, 0x26034U, v | 1U);
            v = RdReg(gcc, GCC_CAM_HF_AXI); WrReg(gcc, GCC_CAM_HF_AXI, v | 1U);
            KeStallExecutionProcessor(10);
            RegD(L"CamGccAhbPost", RdReg(gcc, GCC_CAM_BIST_AHB));
            RegD(L"CamGccHfPost", RdReg(gcc, GCC_CAM_HF_AXI));
        }

        cpa.QuadPart = BIST_BASE;
        bist = (volatile UINT8 *)MmMapIoSpaceEx(cpa, BIST_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (bist) {
            v = RdReg(bist, 0x40F8U); WrReg(bist, 0x40F8U, v | 1U);

            /* PLL0 960 MHz (parent 19.2 MHz TCXO/2, L=50). */
            WrReg(bist, PLL_CONFIG_REG, 0x12000000U);
            WrReg(bist, PLL_CONFIG_U_REG, 0x00890263U);
            WrReg(bist, PLL_CONFIG_U1, 0x1AF04237U);
            WrReg(bist, PLL_L_REG, 0x32U);
            WrReg(bist, PLL_OPMODE_REG, 0U);
            v = RdReg(bist, PLL_MODE_REG);
            WrReg(bist, PLL_MODE_REG, (v & ~0x7U) | 0x6U);
            v = RdReg(bist, PLL_MODE_REG);
            WrReg(bist, PLL_MODE_REG, v | 0x4U);
            WrReg(bist, PLL_OPMODE_REG, 1U);
            for (i = 0; i < 2000; i++) {
                if (RdReg(bist, PLL_MODE_REG) & 0x80000000U) break;
                KeStallExecutionProcessor(1);
            }
            RegD(L"CamPllLockWait", (UINT32)i);
            v = RdReg(bist, PLL_USER_CTL_REG);
            WrReg(bist, PLL_USER_CTL_REG, v | 0x7U);
            v = RdReg(bist, PLL_MODE_REG);
            WrReg(bist, PLL_MODE_REG, v | 0x1U);

            /* RCG1 24 MHz: same proven RCG3 settings. */
            cmd = RdReg(bist, RCG1_CMD);
            WrReg(bist, RCG1_CMD, cmd | 0x2U);
            for (i = 0; i < 1000; i++) {
                if (!(RdReg(bist, RCG1_CMD) & 0x80000000U)) break;
                KeStallExecutionProcessor(1);
            }
            RegD(L"CamRcgForceWait", (UINT32)i);
            cfg = RdReg(bist, RCG1_CFG);
            cfg = (cfg & ~0x10371FU) | 0x2313U;
            v = RdReg(bist, RCG1_M); WrReg(bist, RCG1_M, (v & ~0xFFU) | 0x01U);
            v = RdReg(bist, RCG1_N); WrReg(bist, RCG1_N, (v & ~0xFFU) | 0xFCU);
            v = RdReg(bist, RCG1_D); WrReg(bist, RCG1_D, (v & ~0xFFU) | 0xFBU);
            WrReg(bist, RCG1_CFG, cfg);
            cmd = RdReg(bist, RCG1_CMD);
            WrReg(bist, RCG1_CMD, cmd | 0x1U);
            for (i = 0; i < 1000; i++) {
                if (!(RdReg(bist, RCG1_CMD) & 0x1U)) break;
                KeStallExecutionProcessor(1);
            }
            RegD(L"CamRcgUpdateWait", (UINT32)i);
            cmd = RdReg(bist, RCG1_CMD);
            WrReg(bist, RCG1_CMD, cmd & ~0x2U);
            KeStallExecutionProcessor(10);
            br = RdReg(bist, RCG1_BRANCH);
            WrReg(bist, RCG1_BRANCH, (br & ~1U) | 1U);
            for (i = 0; i < 2000; i++) {
                if (!(RdReg(bist, RCG1_BRANCH) & 0x80000000U)) break;
                KeStallExecutionProcessor(1);
            }
            RegD(L"CamMclkBranchWait", (UINT32)i);
            RegD(L"CamRcgCfgPost", RdReg(bist, RCG1_CFG));
            RegD(L"CamRcgBranchPost", RdReg(bist, RCG1_BRANCH));
        }

        /* GPIO90 -> function 1 (cam_mclk), 2 mA, bias disable, no OE. */
        ctl90 = Rd32(PinCtl(CAM_MCLK_PIN));
        RegD(L"CamCtl90Pre", ctl90);
        v = (ctl90 & ~0x1FFU) | (1U << 2);
        Wr32(PinCtl(CAM_MCLK_PIN), v);
        RegD(L"CamCtl90Post", Rd32(PinCtl(CAM_MCLK_PIN)));
        KeStallExecutionProcessor(6000);
        {
            UINT32 ones = 0;
            for (i = 0; i < 1000; i++) {
                if (Rd32(PinIo(CAM_MCLK_PIN)) & TLMM_IO_IN) ones++;
            }
            RegD(L"CamMclkOnes", ones);
        }
        if (bist) MmUnmapIoSpace((PVOID)bist, BIST_SIZE);
        if (gcc) MmUnmapIoSpace((PVOID)gcc, GCC_SIZE);
        if (camcc) MmUnmapIoSpace((PVOID)camcc, CAMCC_SIZE);
    }
    RegD(L"CamStage", 26);

    if (!gBus.Inited) { gBus.Sda = CAM_SDA_PIN; gBus.Scl = CAM_SCL_PIN; }
    BusInit(&gBus);
    Dly();
    SdaLow(&gBus); Dly(); RegD(L"CamSelfSda0", Rd32(PinIo(CAM_SDA_PIN))); SdaRel(&gBus); Dly(); RegD(L"CamSelfSda1", Rd32(PinIo(CAM_SDA_PIN)));
    SclLow(&gBus); Dly(); RegD(L"CamSelfScl0", Rd32(PinIo(CAM_SCL_PIN))); SclRel(&gBus); Dly(); RegD(L"CamSelfScl1", Rd32(PinIo(CAM_SCL_PIN)));
    RegD(L"CamIdleSda", SdaRead(&gBus) ? 1 : 0);
    RegD(L"CamIdleScl", SclRead(&gBus) ? 1 : 0);
    RegD(L"CamStage", 3);

    rok = I2cReadRegs16(&gBus, FRONT_SENSOR_ADDR, 0x3107U, id, 2, &rmask);
    RegD(L"CamReadOk", rok ? 1 : 0); RegD(L"CamReadMask", rmask);
    RegD(L"CamIdHi", id[0]); RegD(L"CamIdLo", id[1]);
    RegD(L"CamId", ((ULONG)id[0] << 8) | id[1]);
    RegD(L"CamStage", 4);

    /* ---- front capture: CAMCC / CSIPHY3 / CSID0 / VFE0 ---- */
    RegD(L"CamStage", 30);
    {
        volatile UINT8 *camcc = NULL, *phy = NULL, *csid = NULL, *vfe = NULL;
        PVOID capVa = NULL;
        PHYSICAL_ADDRESS capPhys;
        UINT32 pre = 0, post = 0, cfgp = 0, w = 0;
        UINT32 refWait = 0, settle = 0, resetTop = 0;
        ULONG resetWait = 0;
        UINT32 smmuOut[6] = {0,0,0,0,0,0}, smmuIosb = 0;
        NTSTATUS smmuSt;

        cpa.QuadPart = CAMCC_BASE;
        camcc = (volatile UINT8 *)MmMapIoSpaceEx(cpa, CAMCC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (camcc) {
            RegD(L"CamTfeGdscCfgPre", RdReg(camcc, 0x11008U));
            GdscEnable(camcc, 0x11004U, 0x11008U, &pre, &post, &cfgp);
            RegD(L"CamTfeGdscPre", pre);
            RegD(L"CamTfeGdscPost", post);
            RegD(L"CamTfeGdscCfgPost", cfgp);
            gClkErr = 0;
            w = CamPllEnable(camcc, 0x0000U, 0x3EU, 0x8000U, 0x00008400U,
                             0x19660387U, 0x098060A0U, 0xB416CB20U);
            RegD(L"CamPll0Wait", w);
            w = CamPllEnable(camcc, 0x3000U, 0x25U, 0x8777U, 0x00000400U,
                             0x19660387U, 0x098060A0U, 0xB416CB20U);
            RegD(L"CamPll3Wait", w);
            if (!RcgSet(camcc, 0x10100U, 0x000U)) gClkErr |= (1U << 0);
            if (!RcgSet(camcc, 0x100DCU, 0x000U)) gClkErr |= (1U << 1);
            if (!RcgSet(camcc, 0x112C0U, 0x105U)) gClkErr |= (1U << 2);
            if (!RcgSet(camcc, 0x11068U, 0x108U)) gClkErr |= (1U << 3);
            if (!RcgSet(camcc, 0x10064U, 0x105U)) gClkErr |= (1U << 4); /* csi3phytimer_clk_src */
            if (!RcgSet(camcc, 0x11018U, 0x601U)) gClkErr |= (1U << 5);
            if (!RcgSet(camcc, 0x112E8U, 0x205U)) gClkErr |= (1U << 6);
            if (!RcgSet(camcc, 0x11098U, 0x000U)) gClkErr |= (1U << 20);
            if (!RcgSet(camcc, 0x11100U, 0x000U)) gClkErr |= (1U << 22);
            if (!RcgSet(camcc, 0x11364U, 0x000U)) gClkErr |= (1U << 24);
            if (!BranchOn(camcc, 0x113ACU, TRUE)) gClkErr |= (1U << 8);
            if (!BranchOn(camcc, 0x1139CU, TRUE)) gClkErr |= (1U << 9);
            if (!BranchOn(camcc, 0x11360U, TRUE)) gClkErr |= (1U << 10);
            if (!BranchOn(camcc, 0x112D8U, TRUE)) gClkErr |= (1U << 11);
            if (!BranchOn(camcc, 0x10020U, TRUE)) gClkErr |= (1U << 12);
            if (!BranchOn(camcc, 0x10080U, TRUE)) gClkErr |= (1U << 13); /* csiphy3_clk */
            if (!BranchOn(camcc, 0x1007CU, TRUE)) gClkErr |= (1U << 14); /* csi3phytimer_clk */
            if (!BranchOn(camcc, 0x11300U, TRUE)) gClkErr |= (1U << 15);
            if (!BranchOn(camcc, 0x11310U, FALSE)) gClkErr |= (1U << 16);
            if (!BranchOn(camcc, 0x11030U, TRUE)) gClkErr |= (1U << 17);
            if (!BranchOn(camcc, 0x11040U, TRUE)) gClkErr |= (1U << 18);
            if (!BranchOn(camcc, 0x11060U, TRUE)) gClkErr |= (1U << 19);
            if (!BranchOn(camcc, 0x110C0U, TRUE)) gClkErr |= (1U << 21);
            if (!BranchOn(camcc, 0x11128U, TRUE)) gClkErr |= (1U << 23);
            if (!BranchOn(camcc, 0x11348U, TRUE)) gClkErr |= (1U << 25);
            RegD(L"CamClkErr", gClkErr);
            RegD(L"CamCsidSrcCfg", RdReg(camcc, 0x112C4U));
            RegD(L"CamCphySrcCfg", RdReg(camcc, 0x1106CU));
            RegD(L"CamCsiphy3Br", RdReg(camcc, 0x10080U));
            RegD(L"CamCsi3TimerBr", RdReg(camcc, 0x1007CU));
            RegD(L"CamPhyTimerSrcCfg", RdReg(camcc, 0x10068U));
            RegD(L"CamTfe0SrcCfg", RdReg(camcc, 0x1101CU));
            MmUnmapIoSpace((PVOID)camcc, CAMCC_SIZE);
            camcc = NULL;
        } else {
            RegD(L"CamClkMapErr", 1);
        }
        RegD(L"CamStage", 31);

        phy = dev->Phy;
        if (!phy) {
            cpa.QuadPart = CSIPHY3_BASE;
            phy = (volatile UINT8 *)MmMapIoSpaceEx(cpa, CSIPHY3_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
            dev->Phy = phy;
        }
        csid = dev->Csid;
        if (!csid) {
            cpa.QuadPart = CSID0_BASE;
            csid = (volatile UINT8 *)MmMapIoSpaceEx(cpa, CSID0_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
            dev->Csid = csid;
        }
        vfe = dev->Vfe;
        if (!vfe) {
            cpa.QuadPart = VFE0_BASE;
            vfe = (volatile UINT8 *)MmMapIoSpaceEx(cpa, VFE0_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
            dev->Vfe = vfe;
        }
        RegD(L"CamMapMask", (phy ? 1U : 0U) | (csid ? 2U : 0U) | (vfe ? 4U : 0U));
        if (vfe) RegD(L"CamVfeVer", RdReg(vfe, 0U));
        if (csid) RegD(L"CamCsidVer", RdReg(csid, 0U));

        if (dev->RawVa[0]) {
            capVa = dev->RawVa[0];
            capPhys = dev->RawPhys[0];
        } else {
            PHYSICAL_ADDRESS lo, hi, bnd;
            UINT32 si, ri;
            BOOLEAN allocOk = FALSE;
            bnd.QuadPart = 0;
            for (ri = 0; ri < 2U && !allocOk; ri++) {
                lo.QuadPart = (ri == 0U) ? 0x10000000ULL : 0x100000000ULL;
                hi.QuadPart = (ri == 0U) ? 0xFFFFFFFFULL : 0xFFFFFFFFFFULL;
                allocOk = TRUE;
                for (si = 0; si < CAM2_SLOT_COUNT; si++) {
                    dev->RawVa[si] = MmAllocateContiguousMemorySpecifyCache(CAM2_BUF_STRIDE, lo, hi, bnd, MmCached);
                    if (!dev->RawVa[si]) { allocOk = FALSE; break; }
                    dev->RawPhys[si] = MmGetPhysicalAddress(dev->RawVa[si]);
                    dev->RawMdl[si] = IoAllocateMdl(dev->RawVa[si], CAM2_BUF_STRIDE, FALSE, FALSE, NULL);
                    if (dev->RawMdl[si]) MmBuildMdlForNonPagedPool(dev->RawMdl[si]);
                }
                if (!allocOk) {
                    for (si = 0; si < CAM2_SLOT_COUNT; si++) {
                        if (dev->RawMdl[si]) { IoFreeMdl(dev->RawMdl[si]); dev->RawMdl[si] = NULL; }
                        if (dev->RawVa[si]) { MmFreeContiguousMemory(dev->RawVa[si]); dev->RawVa[si] = NULL; }
                    }
                }
            }
            if (!allocOk) {
                capVa = NULL;
                capPhys.QuadPart = 0;
                RegD(L"CamCapAllocErr", 1);
            } else {
                capVa = dev->RawVa[0];
                capPhys = dev->RawPhys[0];
                RegD(L"CamCapAllocErr", 0);
                RegD(L"CamCapPhysLo", capPhys.LowPart);
                RegD(L"CamCapPhysHi", capPhys.HighPart);
                RegD(L"CamCapPhys1Lo", dev->RawPhys[1].LowPart);
                RegD(L"CamCapPhys1Hi", dev->RawPhys[1].HighPart);
                RegD(L"CamCapPhys2Lo", dev->RawPhys[2].LowPart);
                RegD(L"CamCapPhys2Hi", dev->RawPhys[2].HighPart);
                RegD(L"CamRawMdl", dev->RawMdl[0] ? 1U : 0U);
            }
        }
        smmuSt = SmmuRegisterCam(smmuOut, &smmuIosb);
        RegD(L"CamSmmuSt", (UINT32)smmuSt);
        RegD(L"CamSmmuIosb", smmuIosb);
        RegD(L"CamSmmuOut0", smmuOut[0]);
        RegD(L"CamStage", 32);

        if (phy && csid && vfe && capVa) {
            UINT64 phys0 = dev->RawPhys[0].QuadPart;
            UINT64 phys1 = dev->RawPhys[1].QuadPart;
            resetWait = Csid0Reset(csid, &resetTop);
            RegD(L"CamCsidResetWait", (UINT32)resetWait);
            RegD(L"CamCsidRstTop", resetTop);
            Vfe0Start(vfe, phys0, phys1);
            RegD(L"CamStage", 33);
            RegD(L"CamVfeCfgSet", RdReg(vfe, 0x2400U));
            RegD(L"CamStage", 34);
            Csid0Config(csid);
            RegD(L"CamCsidRdiCfg0", RdReg(csid, 0xE00U));
            RegD(L"CamCsidRdiCtrl", RdReg(csid, 0xE04U));
            RegD(L"CamCsidRdiCfg1", RdReg(csid, 0xE10U));
            RegD(L"CamCsidRxCfg0", RdReg(csid, 0x400U));
            RegD(L"CamStage", 35);
            settle = Phy3Init(phy, &refWait);
            RegD(L"CamPhySettle", settle);
            RegD(L"CamPhyRefWait", refWait);
            RegD(L"CamPhyResetPost", RdReg(phy, 0x1000U));
            RegD(L"CamPhyLanesPost", RdReg(phy, 0x1014U));
            RegD(L"CamPhyPowerPost", RdReg(phy, 0x1018U));
            RegD(L"CamStage", 36);

            gSensFail = 0;
            gSensLastReg = 0;
            for (i = 0; i < sizeof(gFrontSensorMode) / sizeof(gFrontSensorMode[0]); i++) {
                SensWr16(gFrontSensorMode[i].reg, gFrontSensorMode[i].val);
                if (gFrontSensorMode[i].reg == 0x0103U) KeStallExecutionProcessor(2000);
            }
            dev->AeVts = 2500U;
            dev->AeVtsMax = RegQ(L"AeVtsMax", 5000U);
            if (dev->AeVtsMax < 2500U) dev->AeVtsMax = 2500U;
            if (dev->AeVtsMax > 10000U) dev->AeVtsMax = 10000U;
            dev->Exposure = 2496U;
            dev->GainA = RegQ(L"AeStartFine", 0x80U) & 0xFFU;
            if (dev->GainA == 0) dev->GainA = 0x80U;
            dev->AeTarget = RegQ(L"AeTargetB", 360U); /* bright-region raw target */
            if (dev->AeTarget < 80U) dev->AeTarget = 80U;
            if (dev->AeTarget > 800U) dev->AeTarget = 800U;
            dev->AeOff = (RegQ(L"AeOff", 0U) != 0U);
            dev->WbR = RegQ(L"WbR", 132U); if (dev->WbR < 50U) dev->WbR = 50U; if (dev->WbR > 300U) dev->WbR = 300U;
            dev->WbB = RegQ(L"WbB", 150U); if (dev->WbB < 50U) dev->WbB = 50U; if (dev->WbB > 300U) dev->WbB = 300U;
            dev->Sat = RegQ(L"Sat", 150U); if (dev->Sat < 50U) dev->Sat = 50U; if (dev->Sat > 400U) dev->Sat = 400U;
            dev->ToneBlack = RegQ(L"ToneBlack", 0U);
            dev->ToneWhite = RegQ(L"ToneWhite", 550U);
            if (dev->ToneWhite > 1023U) dev->ToneWhite = 1023U;
            dev->LutsInit = FALSE;
            dev->AeFrames = 0;
            SensWriteAe(dev);
            {
                static const WCHAR *tuneNames[8] = {
                    L"Tune0", L"Tune1", L"Tune2", L"Tune3",
                    L"Tune4", L"Tune5", L"Tune6", L"Tune7"
                };
                UINT32 ti;
                for (ti = 0; ti < 8U; ti++) {
                    ULONG t = RegQ(tuneNames[ti], 0);
                    if (t != 0) SensWr16((UINT16)(t >> 8), (UINT8)(t & 0xFFU));
                }
            }
            /* Keep the sensor out of streaming until KSSTATE_RUN. */
            SensWr16(0x0100U, 0x00U);
            RegD(L"CamSensFail", gSensFail);
            RegD(L"CamSensLast", gSensLastReg);
            RegD(L"CamRb0100", SensRd16(0x0100U, 1));
            RegD(L"CamRb0103", SensRd16(0x0103U, 1));
            RegD(L"CamRb301F", SensRd16(0x301FU, 1));
            RegD(L"CamRb3205", SensRd16(0x3205U, 1));
            RegD(L"CamRb3E00", SensRd16(0x3E00U, 1));
            RegD(L"CamRb3E01", SensRd16(0x3E01U, 1));
            RegD(L"CamRb3E02", SensRd16(0x3E02U, 1));
            RegD(L"CamRb3E07", SensRd16(0x3E07U, 1));
            RegD(L"CamRb3E08", SensRd16(0x3E08U, 1));
            RegD(L"CamRb4501", SensRd16(0x4501U, 1));
            RegD(L"CamRb3337", SensRd16(0x3337U, 1));
            RegD(L"CamRb391F", SensRd16(0x391FU, 1));
            RegD(L"CamRb5000", SensRd16(0x5000U, 1));
            RegD(L"CamStage", 37);

            dev->HwReady = TRUE;
            dev->DoneSlot = 0;
            dev->FrameSeq = 0;
            dev->FramesDone = 0;
            dev->FramesConverted = 0;
            dev->FramesDelivered = 0;
            dev->FramesDropped = 0;
            dev->LastAvgY = 0;
            RegD(L"CamStage", 40);
            return STATUS_SUCCESS;
        }

        RegD(L"CamCaptureSkip", 1);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
}

/* ---- capture streaming, conversion, and AVStream plumbing ---- */
#define FOURCC_NV12 0x3231564EU

static const GUID g_TypeVideo = { STATICGUIDOF(KSDATAFORMAT_TYPE_VIDEO) };
static const GUID g_SpecVideoInfo = { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_VIDEOINFO) };
static const GUID g_PinCategoryCapture = { STATIC_PINNAME_VIDEO_CAPTURE };
static const GUID g_PinNameVideoCapture = { STATIC_PINNAME_VIDEO_CAPTURE };
static const GUID g_SubtypeNv12 = {
    0x3231564E, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
};

static VOID CamSensorGate(BOOLEAN On)
{
    if (!gBus.Inited) return;
    if (On) {
        if (RegQ(L"NoStreamOn", 0) == 0) {
            SensWr16(0x0100U, 0x01U);
            SensWr16(0x302DU, 0x00U);
        }
        RegD(L"CamGateFail", gSensFail);
        RegD(L"CamGate0100", SensRd16(0x0100U, 1));
        RegD(L"CamGate302D", SensRd16(0x302DU, 1));
        RegD(L"CamGateE00", SensRd16(0x3E00U, 1));
        RegD(L"CamGateE01", SensRd16(0x3E01U, 1));
        RegD(L"CamGateE02", SensRd16(0x3E02U, 1));
        RegD(L"CamGateE07", SensRd16(0x3E07U, 1));
        RegD(L"CamGateE08", SensRd16(0x3E08U, 1));
        RegD(L"CamGateE09", SensRd16(0x3E09U, 1));
        RegD(L"CamGateVtsH", SensRd16(0x320EU, 1));
        RegD(L"CamGateVtsL", SensRd16(0x320FU, 1));
    } else {
        SensWr16(0x0100U, 0x00U);
    }
}

static VOID CamAdjustExposure(CAM_DEVICE *dev, UINT32 AvgY, UINT32 AvgRaw)
{
    UINT32 target, avg, lines, fine, vts, ratio;
    BOOLEAN changed = FALSE;

    UNREFERENCED_PARAMETER(AvgY);
    if (dev->AeOff) return;
    if ((dev->FramesConverted % 3U) != 0U) return;

    target = dev->AeTarget;
    avg = (AvgRaw < 1U) ? 1U : AvgRaw;
    lines = dev->Exposure;
    fine = dev->GainA;
    vts = dev->AeVts;

    if (avg >= target - (target / 8U) && avg <= target + (target / 6U))
        return;

    ratio = (target * 100U) / avg;
    if (ratio < 70U) ratio = 70U;
    if (ratio > 140U) ratio = 140U;

    if (avg < target) {
        /* Prefer integration time (lower noise); then VTS/fps; gain last. */
        if (lines + 8U < vts) {
            UINT32 nl = (lines * ratio) / 100U;
            if (nl <= lines) nl = lines + 16U;
            if (nl + 8U > vts) nl = vts - 8U;
            if (nl != lines) { lines = nl; changed = TRUE; }
        } else if (vts < dev->AeVtsMax) {
            vts += 1000U;
            if (vts > dev->AeVtsMax) vts = dev->AeVtsMax;
            lines = vts - 8U;
            changed = TRUE;
        } else if (fine < 0xFFU) {
            UINT32 nf = (fine * ratio) / 100U;
            if (nf <= fine) nf = fine + 8U;
            if (nf < fine + 4U) nf = fine + 4U;
            if (nf > 0xFFU) nf = 0xFFU;
            fine = nf;
            changed = TRUE;
        }
    } else {
        if (vts > 2500U) {
            UINT32 nl = (lines * ratio) / 100U;
            if (nl >= lines && lines > 16U) nl = lines - 16U;
            if (nl <= 2496U) {
                vts = 2500U;
                lines = (nl < 8U) ? 8U : nl;
            } else {
                lines = nl;
            }
            changed = TRUE;
        } else if (fine > 0x20U) {
            UINT32 nf = (fine * ratio) / 100U;
            if (nf >= fine) nf = fine - 4U;
            if (nf < 0x20U) nf = 0x20U;
            fine = nf;
            changed = TRUE;
        } else if (lines > 8U) {
            UINT32 nl = (lines * ratio) / 100U;
            if (nl >= lines) nl = lines - 8U;
            if (nl < 8U) nl = 8U;
            lines = nl;
            changed = TRUE;
        }
    }

    if (changed) {
        UINT32 hi = dev->AeFrames++;
        dev->Exposure = lines;
        dev->GainA = fine;
        dev->AeVts = vts;
        SensWriteAe(dev);
        RegD(L"CamAeRbE00", SensRd16(0x3E00U, 1));
        RegD(L"CamAeRbE01", SensRd16(0x3E01U, 1));
        RegD(L"CamAeRbE02", SensRd16(0x3E02U, 1));
        RegD(L"CamAeRbE07", SensRd16(0x3E07U, 1));
        RegD(L"CamAeRbE08", SensRd16(0x3E08U, 1));
        RegD(L"CamAeRbVtsH", SensRd16(0x320EU, 1));
        RegD(L"CamAeRbVtsL", SensRd16(0x320FU, 1));
        RegD(L"CamAeLines", lines);
        RegD(L"CamAeFine", fine);
        RegD(L"CamAeVts", vts);
        RegD(L"CamAeRaw", avg);
        RegD(L"CamSensFail", gSensFail);
        RegDHist(L'L', hi, lines);
        RegDHist(L'F', hi, fine);
        RegDHist(L'V', hi, vts);
        RegDHist(L'R', hi, avg);
    }
}

static VOID CamInitLuts(CAM_DEVICE *dev, UINT32 AvgRaw)
{
    UINT32 v, white, black;
    black = dev->ToneBlack;
    if (black > 200U) black = 200U;
    if (dev->ToneWhite != 0U) {
        white = dev->ToneWhite;
    } else {
        if (AvgRaw < 16U) AvgRaw = 16U;
        white = AvgRaw * 2U + 64U;
    }
    if (white < 120U) white = 120U;
    if (white > 1023U) white = 1023U;
    if (white <= black + 16U) white = black + 16U;
    white = (white + 8U) & ~15U;
    if (white > 1023U) white = 1023U;
    if (dev->LutsInit && dev->LutWhite == white && dev->LutBlack == black) return;
    dev->LutWhite = white;
    dev->LutBlack = black;
    for (v = 0; v < 1024U; v++) {
        UINT32 vr = (v * dev->WbR + 50U) / 100U;
        UINT32 vb = (v * dev->WbB + 50U) / 100U;
        UINT32 yg = 0, yr = 0, yb = 0;
        if (v > black && v < white) {
            UINT32 idx = 18U + ((v - black) * (1023U - 18U)) / (white - black);
            if (idx > 1023U) idx = 1023U;
            yg = gFrontGamma[idx];
        } else if (v >= white) {
            yg = gFrontGamma[1023];
        }
        if (vr > black && vr < white) {
            UINT32 idx = 18U + ((vr - black) * (1023U - 18U)) / (white - black);
            if (idx > 1023U) idx = 1023U;
            yr = gFrontGamma[idx];
        } else if (vr >= white) {
            yr = gFrontGamma[1023];
        }
        if (vb > black && vb < white) {
            UINT32 idx = 18U + ((vb - black) * (1023U - 18U)) / (white - black);
            if (idx > 1023U) idx = 1023U;
            yb = gFrontGamma[idx];
        } else if (vb >= white) {
            yb = gFrontGamma[1023];
        }
        dev->LutG[v] = (UINT8)(yg > 255U ? 255U : yg);
        dev->LutR[v] = (UINT8)(yr > 255U ? 255U : yr);
        dev->LutB[v] = (UINT8)(yb > 255U ? 255U : yb);
    }
    dev->LutsInit = TRUE;
}

static VOID UnpackRow(const volatile UINT8 *src, UINT16 *dst)
{
    UINT32 g;
    for (g = 0; g < FRONT_RAW_W / 4U; g++, src += 5, dst += 4) {
        UINT32 b0 = src[0], b1 = src[1], b2 = src[2], b3 = src[3], b4 = src[4];
        dst[0] = (UINT16)((b0 << 2) | (b4 & 3U));
        dst[1] = (UINT16)((b1 << 2) | ((b4 >> 2) & 3U));
        dst[2] = (UINT16)((b2 << 2) | ((b4 >> 4) & 3U));
        dst[3] = (UINT16)((b3 << 2) | ((b4 >> 6) & 3U));
    }
}

static inline UINT8 Clamp8(INT32 v)
{
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (UINT8)v;
}

static inline VOID RgbToYuv(UINT8 R, UINT8 G, UINT8 B, UINT8 *Y, UINT8 *U, UINT8 *V)
{
    INT32 y = 16 + ((66 * (INT32)R + 129 * (INT32)G + 25 * (INT32)B + 128) >> 8);
    INT32 u = 128 + ((-38 * (INT32)R - 74 * (INT32)G + 112 * (INT32)B + 128) >> 8);
    INT32 v = 128 + ((112 * (INT32)R - 94 * (INT32)G - 18 * (INT32)B + 128) >> 8);
    *Y = Clamp8(y); *U = Clamp8(u); *V = Clamp8(v);
}

static VOID ConvertRawToNv12(CAM_DEVICE *dev, const volatile UINT8 *raw, UINT8 *dst, UINT32 *outAvgY, UINT32 *outAvgRaw, UINT32 *outAvgRawC, UINT32 *outAvgRawB)
{
    UINT32 y, x;
    UINT64 sumY = 0, sumRaw = 0, sumRawC = 0, sumRawB = 0;
    UINT32 cntRawC = 0, cntRawB = 0;
    UINT16 *prev, *cur, *next, *tmp;
    UINT8 *uvbase = dst + (SIZE_T)MOJ_W * MOJ_H;
    CamInitLuts(dev, dev->LastRawAvgB ? dev->LastRawAvgB : (dev->LastRawAvgC ? dev->LastRawAvgC : dev->LastRawAvg));

    /* Mode2 is 1632x1224 RAW10 RGGB with 2048-byte VFE rows; crop to 1600x1200. */
    UnpackRow(raw + (SIZE_T)(FRONT_CROP_Y - 1U) * FRONT_RAW_STRIDE, dev->Line0);
    UnpackRow(raw + (SIZE_T)FRONT_CROP_Y * FRONT_RAW_STRIDE, dev->Line1);
    UnpackRow(raw + (SIZE_T)(FRONT_CROP_Y + 1U) * FRONT_RAW_STRIDE, dev->Line2);
    prev = dev->Line0; cur = dev->Line1; next = dev->Line2;

    for (y = 0; y < MOJ_H; y++) {
        UINT8 *yrow = dst + (SIZE_T)y * MOJ_W;
        UINT8 *uvrow = uvbase + (SIZE_T)(y >> 1) * MOJ_W;
        BOOLEAN even = ((y & 1U) == 0U);
        if (even) {
            for (x = 0; x < MOJ_W; x += 2U) {
                UINT32 sx = x + FRONT_CROP_X;
                UINT32 xl = sx - 1U, xr = sx + 2U;
                UINT32 p0 = cur[sx], p1 = cur[sx + 1U];
                /* RGGB even row: R G */
                UINT32 r0 = p0;
                UINT32 g0 = (cur[xl] + p1 + prev[sx] + next[sx]) >> 2;
                UINT32 b0 = (prev[xl] + prev[sx + 1U] + next[xl] + next[sx + 1U]) >> 2;
                UINT32 g1 = p1;
                UINT32 r1 = (p0 + cur[xr]) >> 1;
                UINT32 b1 = (prev[sx + 1U] + next[sx + 1U]) >> 1;
                UINT8 Y0, U0, V0, Y1, U1, V1;
                {
                    UINT32 pair = r0 + 2U * g0 + b0 + r1 + 2U * g1 + b1;
                    sumRaw += pair;
                    if (x >= 400U && x < 1200U && y >= 300U && y < 900U) {
                        sumRawC += pair;
                        cntRawC += 2U;
                        if (pair > 320U) { sumRawB += pair; cntRawB += 2U; }
                    }
                }
                RgbToYuv(dev->LutR[r0], dev->LutG[g0], dev->LutB[b0], &Y0, &U0, &V0);
                RgbToYuv(dev->LutR[r1], dev->LutG[g1], dev->LutB[b1], &Y1, &U1, &V1);
                yrow[x] = Y0;
                yrow[x + 1U] = Y1;
                uvrow[x] = (UINT8)(((UINT32)U0 + U1) >> 1);
                uvrow[x + 1U] = (UINT8)(((UINT32)V0 + V1) >> 1);
                sumY += (UINT32)Y0 + Y1;
            }
        } else {
            for (x = 0; x < MOJ_W; x += 2U) {
                UINT32 sx = x + FRONT_CROP_X;
                UINT32 xl = sx - 1U, xr = sx + 2U;
                UINT32 p0 = cur[sx], p1 = cur[sx + 1U];
                /* RGGB odd row: G B */
                UINT32 g0 = p0;
                UINT32 r0 = (prev[sx] + next[sx]) >> 1;
                UINT32 b0 = (cur[xl] + p1) >> 1;
                UINT32 b1 = p1;
                UINT32 r1 = (prev[sx] + prev[xr] + next[sx] + next[xr]) >> 2;
                UINT32 g1 = (p0 + cur[xr] + prev[sx + 1U] + next[sx + 1U]) >> 2;
                UINT8 Y0, U0, V0, Y1, U1, V1;
                {
                    UINT32 pair = r0 + 2U * g0 + b0 + r1 + 2U * g1 + b1;
                    sumRaw += pair;
                    if (x >= 400U && x < 1200U && y >= 300U && y < 900U) {
                        sumRawC += pair;
                        cntRawC += 2U;
                        if (pair > 320U) { sumRawB += pair; cntRawB += 2U; }
                    }
                }
                RgbToYuv(dev->LutR[r0], dev->LutG[g0], dev->LutB[b0], &Y0, &U0, &V0);
                RgbToYuv(dev->LutR[r1], dev->LutG[g1], dev->LutB[b1], &Y1, &U1, &V1);
                yrow[x] = Y0;
                yrow[x + 1U] = Y1;
                sumY += (UINT32)Y0 + Y1;
            }
        }
        tmp = prev; prev = cur; cur = next; next = tmp;
        if (y + FRONT_CROP_Y + 2U < FRONT_RAW_H)
            UnpackRow(raw + (SIZE_T)(y + FRONT_CROP_Y + 2U) * FRONT_RAW_STRIDE, next);
    }
    *outAvgY = (UINT32)(sumY / ((UINT64)MOJ_W * MOJ_H));
    if (outAvgRaw)
        *outAvgRaw = (UINT32)(sumRaw / ((UINT64)MOJ_W * MOJ_H * 4ULL));
    if (outAvgRawC)
        *outAvgRawC = cntRawC ? (UINT32)(sumRawC / ((UINT64)cntRawC * 4ULL)) : 0U;
    if (outAvgRawB)
        *outAvgRawB = cntRawB ? (UINT32)(sumRawB / ((UINT64)cntRawB * 4ULL)) : 0U;

    /* Low-light chroma denoise: 3-tap horizontal + 2-row vertical average on
     * the NV12 UV plane.  Line0/Line1 are free now; reuse them as byte rows. */
    {
        UINT8 *tmpA = (UINT8 *)dev->Line0;
        UINT8 *tmpB = (UINT8 *)dev->Line1;
        UINT32 r, p, i;
        for (r = 0; r < MOJ_H / 2U; r++) {
            UINT8 *row = uvbase + (SIZE_T)r * MOJ_W;
            for (p = 0; p < MOJ_W / 2U; p++) {
                UINT32 pl = (p == 0U) ? 0U : (p - 1U);
                UINT32 pr = (p + 1U >= MOJ_W / 2U) ? p : (p + 1U);
                tmpA[p * 2U] = (UINT8)(((UINT32)row[pl * 2U] + row[p * 2U] + row[pr * 2U]) / 3U);
                tmpA[p * 2U + 1U] = (UINT8)(((UINT32)row[pl * 2U + 1U] + row[p * 2U + 1U] + row[pr * 2U + 1U]) / 3U);
            }
            if (r == 0U) {
                RtlCopyMemory(row, tmpA, MOJ_W);
                RtlCopyMemory(tmpB, tmpA, MOJ_W);
            } else {
                for (i = 0; i < MOJ_W; i++) {
                    INT32 c = (INT32)(((UINT32)tmpA[i] + tmpB[i]) >> 1);
                    row[i] = (UINT8)(128 + ((c - 128) * (INT32)dev->Sat) / 100);
                }
                RtlCopyMemory(tmpB, tmpA, MOJ_W);
            }
        }
    }
}
static VOID CamClearStaging(CAM_DEVICE *dev)
{
    if (!dev->LockInit) return;
    KeWaitForSingleObject(&dev->StagingLock, Executive, KernelMode, FALSE, NULL);
    dev->StagingValid = FALSE;
    KeReleaseMutex(&dev->StagingLock, FALSE);
}

static VOID CamCaptureThread(PVOID Context)
{
    CAM_DEVICE *dev = (CAM_DEVICE *)Context;
    for (;;) {
        LARGE_INTEGER timeout;
        timeout.QuadPart = -5 * 10000LL;
        KeWaitForSingleObject(&dev->ThreadStopEvent, Executive, KernelMode, FALSE, &timeout);
        if (dev->StopThread) break;
        if (!dev->Csid || !dev->Vfe) continue;
        if (RdReg(dev->Csid, 0xA4U) & 0x00010000U) {
            UINT32 done = dev->DoneSlot % CAM2_SLOT_COUNT;
            UINT32 next = (done + 2U) % CAM2_SLOT_COUNT;
            UINT64 pa = dev->RawPhys[next].QuadPart;
            UINT32 avg = 0, rawavg = 0, rawavgc = 0, rawavgb = 0;
            UINT32 bd, top, rdin;
            BOOLEAN convert = FALSE;
            /* Clear core + wrapper + top CSID interrupt latches like Linux
             * camss-csid-980.c does; otherwise RDIN status keeps re-latching
             * BUF_DONE and the capture loop free-runs over stale slots. */
            bd = RdReg(dev->Csid, 0xA4U);
            top = RdReg(dev->Csid, 0x84U);
            rdin = RdReg(dev->Csid, 0x114U);
            WrReg(dev->Csid, 0xACU, bd);
            WrReg(dev->Csid, 0x8CU, top);
            WrReg(dev->Csid, 0x11CU, rdin);
            WrReg(dev->Csid, 0x14U, 1U);
            dev->DoneSlot = (done + 1U) % CAM2_SLOT_COUNT;
            WrReg(dev->Vfe, 0x2404U, (UINT32)(pa >> 8));
            WrReg(dev->Csid, 0x1CU, 0x100U);
            WrReg(dev->Csid, 0x20U, 1U);
            WrReg(dev->Csid, 0x18U, 0x100U);
            WrReg(dev->Csid, 0x20U, 1U);
            dev->FramesDone++;
            KeWaitForSingleObject(&dev->StagingLock, Executive, KernelMode, FALSE, NULL);
            if (!dev->StagingValid) convert = TRUE;
            KeReleaseMutex(&dev->StagingLock, FALSE);
            if (convert) {
                LARGE_INTEGER c0, c1, freq;
                UINT32 convUs = 0;
                BOOLEAN published = FALSE;
                freq.QuadPart = 0;
                if (dev->RawMdl[done]) KeFlushIoBuffers(dev->RawMdl[done], TRUE, TRUE);
                c0 = KeQueryPerformanceCounter(&freq);
                ConvertRawToNv12(dev,
                    (const volatile UINT8 *)dev->RawVa[done],
                    (UINT8 *)dev->StagingVa, &avg, &rawavg, &rawavgc, &rawavgb);
                c1 = KeQueryPerformanceCounter(NULL);
                if (freq.QuadPart > 0)
                    convUs = (UINT32)(((c1.QuadPart - c0.QuadPart) * 1000000LL) / freq.QuadPart);
                KeWaitForSingleObject(&dev->StagingLock, Executive, KernelMode, FALSE, NULL);
                if (!dev->StagingValid) {
                    dev->StagingValid = TRUE;
                    dev->FramesConverted++;
                    dev->LastAvgY = avg;
                    dev->LastRawAvg = rawavg;
                    dev->LastRawAvgC = rawavgc;
                    dev->LastRawAvgB = rawavgb;
                    dev->LastConvUs = convUs;
                    dev->FrameSeq++;
                    published = TRUE;
                } else {
                    dev->FramesDropped++;
                }
                KeReleaseMutex(&dev->StagingLock, FALSE);
                if (published) {
                    CamAdjustExposure(dev, avg, rawavgb ? rawavgb : (rawavgc ? rawavgc : rawavg));
                    if (dev->Running && dev->ActivePin)
                        KsPinAttemptProcessing(dev->ActivePin, TRUE);
                }
            } else {
                dev->FramesDropped++;
            }
            if ((dev->FramesConverted % 10U) == 0U || (dev->FramesDone % 15U) == 0U) {
                RegD(L"CamFramesDone", dev->FramesDone);
                RegD(L"CamFramesConverted", dev->FramesConverted);
                RegD(L"CamFramesDelivered", dev->FramesDelivered);
                RegD(L"CamFramesDropped", dev->FramesDropped);
                RegD(L"CamAvgY", dev->LastAvgY);
                RegD(L"CamRawAvg", dev->LastRawAvg);
                RegD(L"CamRawAvgC", dev->LastRawAvgC);
                RegD(L"CamRawAvgB", dev->LastRawAvgB);
                RegD(L"CamConvUs", dev->LastConvUs);
            }
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS CamStartThread(CAM_DEVICE *dev)
{
    HANDLE h = NULL;
    NTSTATUS st;
    if (dev->ThreadObj) return STATUS_SUCCESS;
    InterlockedExchange(&dev->StopThread, 0);
    KeResetEvent(&dev->ThreadStopEvent);
    st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, CamCaptureThread, dev);
    if (!NT_SUCCESS(st)) return st;
    st = ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&dev->ThreadObj, NULL);
    ZwClose(h);
    if (!NT_SUCCESS(st)) {
        InterlockedExchange(&dev->StopThread, 1);
        KeSetEvent(&dev->ThreadStopEvent, IO_NO_INCREMENT, FALSE);
        dev->ThreadObj = NULL;
        return st;
    }
    return STATUS_SUCCESS;
}

static VOID CamSignalStop(CAM_DEVICE *dev)
{
    if (!dev->ThreadObj) return;
    InterlockedExchange(&dev->StopThread, 1);
    KeSetEvent(&dev->ThreadStopEvent, IO_NO_INCREMENT, FALSE);
}

/* Wait for the capture thread to exit.  A bounded wait is used in KS pin
 * callbacks: the thread may be inside KsPinAttemptProcessing() waiting for the
 * pin lock held by the caller, so waiting forever there deadlocks. */
static BOOLEAN CamReapThread(CAM_DEVICE *dev, LONGLONG TimeoutMs)
{
    LARGE_INTEGER t;
    NTSTATUS st;
    if (!dev->ThreadObj) return TRUE;
    if (TimeoutMs <= 0) {
        st = KeWaitForSingleObject(dev->ThreadObj, Executive, KernelMode, FALSE, NULL);
    } else {
        t.QuadPart = -TimeoutMs * 10000LL;
        st = KeWaitForSingleObject(dev->ThreadObj, Executive, KernelMode, FALSE, &t);
    }
    if (st != STATUS_SUCCESS) return FALSE;
    ObDereferenceObject(dev->ThreadObj);
    dev->ThreadObj = NULL;
    InterlockedExchange(&dev->StopThread, 0);
    return TRUE;
}

static VOID CamHwStop(CAM_DEVICE *dev)
{
    CamSensorGate(FALSE);
    SleepMs(70);
    if (dev->Vfe) WrReg(dev->Vfe, 0x2400U, 0U);
    if (dev->Csid) {
        WrReg(dev->Csid, 0xE04U, 0U);
        SleepMs(2);
        WrReg(dev->Csid, 0xACU, 0x00010000U);
    }
    dev->HwReady = FALSE;
}

static VOID CamHwCleanup(CAM_DEVICE *dev)
{
    if (dev->HwReady || gBus.Inited) CamHwStop(dev);
    if (dev->Phy) { MmUnmapIoSpace((PVOID)dev->Phy, CSIPHY3_SIZE); dev->Phy = NULL; }
    if (dev->Csid) { MmUnmapIoSpace((PVOID)dev->Csid, CSID0_SIZE); dev->Csid = NULL; }
    if (dev->Vfe) { MmUnmapIoSpace((PVOID)dev->Vfe, VFE0_SIZE); dev->Vfe = NULL; }
    {
        UINT32 si;
        for (si = 0; si < CAM2_SLOT_COUNT; si++) {
            if (dev->RawMdl[si]) { IoFreeMdl(dev->RawMdl[si]); dev->RawMdl[si] = NULL; }
            if (dev->RawVa[si]) { MmFreeContiguousMemory(dev->RawVa[si]); dev->RawVa[si] = NULL; }
        }
    }
    if (dev->StagingVa) { ExFreePool(dev->StagingVa); dev->StagingVa = NULL; }
    if (gTlmm) {
        BusRestore(&gBus);
        if (dev->OrigResetCtl) Wr32(PinCtl(CAM_RESET_PIN), dev->OrigResetCtl);
        if (dev->OrigMclkCtl) Wr32(PinCtl(CAM_MCLK_PIN), dev->OrigMclkCtl);
        MmUnmapIoSpace((PVOID)gTlmm, TLMM_SIZE);
        gTlmm = NULL;
    }
}

static NTSTATUS CamAcquire(CAM_DEVICE *dev)
{
    NTSTATUS st;
    if (!dev->StagingVa) {
        dev->StagingVa = ExAllocatePoolZero(NonPagedPoolNx, MOJ_OUT_BYTES, POOL_TAG_BUF);
        if (!dev->StagingVa) return STATUS_INSUFFICIENT_RESOURCES;
    }
    st = CamHwBringup(dev);
    if (!NT_SUCCESS(st)) return st;
    CamClearStaging(dev);
    return STATUS_SUCCESS;
}

/* ---- AVStream glue ---- */
static const KSFILTER_DESCRIPTOR g_FilterDescriptor;
static NTSTATUS CameraDeviceAdd(PKSDEVICE Device);
static NTSTATUS CameraDeviceStart(PKSDEVICE Device, PIRP Irp,
    PCM_RESOURCE_LIST TranslatedResourceList, PCM_RESOURCE_LIST UntranslatedResourceList);
static VOID CameraDeviceStop(PKSDEVICE Device, PIRP Irp);
static NTSTATUS CameraFilterCreate(PKSFILTER Filter, PIRP Irp);
static NTSTATUS CameraPinCreate(PKSPIN Pin, PIRP Irp);
static NTSTATUS CameraPinSetDataFormat(PKSPIN Pin, PKSDATAFORMAT OldFormat,
    PKSMULTIPLE_ITEM OldAttributeList, const KSDATARANGE *DataRange,
    const KSATTRIBUTE_LIST *AttributeRange);
static NTSTATUS CameraPinSetDeviceState(PKSPIN Pin, KSSTATE ToState, KSSTATE FromState);
static NTSTATUS CameraPinProcess(PKSPIN Pin);
static NTSTATUS CameraPinIntersect(PVOID Context, PIRP Irp, PKSP_PIN PinInstance,
    PKSDATARANGE CallerDataRange, PKSDATARANGE DescriptorDataRange,
    ULONG BufferSize, PVOID Data, PULONG DataSize);

static VOID CameraPinCleanup(PVOID Ctx)
{
    CAM_PIN *p = (CAM_PIN *)Ctx;
    if (!p) return;
    if (p->Clock) { p->Clock->lpVtbl->Release(p->Clock); p->Clock = NULL; }
    ExFreePoolWithTag(p, POOL_TAG_DEV);
}

static VOID CameraDeviceCleanup(PVOID Ctx)
{
    CAM_DEVICE *dev = (CAM_DEVICE *)Ctx;
    if (!dev) return;
    InterlockedExchange(&dev->Running, 0);
    dev->ActivePin = NULL;
    CamSignalStop(dev);
    if (!CamReapThread(dev, 2000)) {
        RegD(L"CamStopTimeout", 1);
        return;
    }
    CamHwCleanup(dev);
    ExFreePoolWithTag(dev, POOL_TAG_DEV);
}

static NTSTATUS CameraPinCreate(PKSPIN Pin, PIRP Irp)
{
    PAGED_CODE();
    RegD(L"CamPinCreate", 1);
    UNREFERENCED_PARAMETER(Irp);
    CAM_DEVICE *dev = (CAM_DEVICE *)KsPinGetDevice(Pin)->Context;
    CAM_PIN *p;
    PKS_DATAFORMAT_VIDEOINFOHEADER cf;
    NTSTATUS st;
    if (!dev) return STATUS_DEVICE_CONFIGURATION_ERROR;
    if (!Pin->ConnectionFormat || Pin->ConnectionFormat->FormatSize < sizeof(KS_DATAFORMAT_VIDEOINFOHEADER))
        return STATUS_INVALID_PARAMETER;
    p = ExAllocatePoolZero(NonPagedPoolNx, sizeof(CAM_PIN), POOL_TAG_DEV);
    if (!p) return STATUS_INSUFFICIENT_RESOURCES;
    p->Pin = Pin;
    p->Dev = dev;
    p->State = KSSTATE_STOP;
    cf = (PKS_DATAFORMAT_VIDEOINFOHEADER)Pin->ConnectionFormat;
    p->VideoInfoHeader = cf->VideoInfoHeader;
    st = KsAddItemToObjectBag(Pin->Bag, p, CameraPinCleanup);
    if (!NT_SUCCESS(st)) { ExFreePoolWithTag(p, POOL_TAG_DEV); return st; }
    Pin->Context = p;

    st = KsEdit(Pin, &Pin->Descriptor, POOL_TAG_DEV);
    if (!NT_SUCCESS(st)) return st;
    st = KsEdit(Pin, &Pin->Descriptor->AllocatorFraming, POOL_TAG_DEV);
    if (!NT_SUCCESS(st)) return st;
    {
        PKSALLOCATOR_FRAMING_EX fr = (PKSALLOCATOR_FRAMING_EX)Pin->Descriptor->AllocatorFraming;
        fr->FramingItem[0].Frames = 4;
        fr->FramingItem[0].PhysicalRange.MinFrameSize = MOJ_OUT_BYTES;
        fr->FramingItem[0].PhysicalRange.MaxFrameSize = MOJ_OUT_BYTES;
        fr->FramingItem[0].PhysicalRange.Stepping = 0;
        fr->FramingItem[0].FramingRange.Range.MinFrameSize = MOJ_OUT_BYTES;
        fr->FramingItem[0].FramingRange.Range.MaxFrameSize = MOJ_OUT_BYTES;
        fr->FramingItem[0].FramingRange.Range.Stepping = 0;
    }
    Pin->StreamHeaderSize = sizeof(KSSTREAM_HEADER) + sizeof(KS_FRAME_INFO);
    return STATUS_SUCCESS;
}

static NTSTATUS CameraFilterCreate(PKSFILTER Filter, PIRP Irp)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Filter);
    UNREFERENCED_PARAMETER(Irp);
    return STATUS_SUCCESS;
}

static NTSTATUS CameraPinSetDataFormat(PKSPIN Pin, PKSDATAFORMAT OldFormat,
    PKSMULTIPLE_ITEM OldAttributeList, const KSDATARANGE *DataRange,
    const KSATTRIBUTE_LIST *AttributeRange)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(OldAttributeList);
    UNREFERENCED_PARAMETER(DataRange);
    UNREFERENCED_PARAMETER(AttributeRange);
    if (!Pin || !Pin->ConnectionFormat ||
        Pin->ConnectionFormat->FormatSize < sizeof(KS_DATAFORMAT_VIDEOINFOHEADER))
        return STATUS_INVALID_PARAMETER;
    if (!IsEqualGUID(&Pin->ConnectionFormat->Specifier, &g_SpecVideoInfo))
        return STATUS_NO_MATCH;
    if (!IsEqualGUID(&Pin->ConnectionFormat->MajorFormat, &g_TypeVideo) ||
        !IsEqualGUID(&Pin->ConnectionFormat->SubFormat, &g_SubtypeNv12))
        return STATUS_NO_MATCH;
    {
        PKS_DATAFORMAT_VIDEOINFOHEADER cf = (PKS_DATAFORMAT_VIDEOINFOHEADER)Pin->ConnectionFormat;
        if (cf->VideoInfoHeader.bmiHeader.biWidth != (LONG)MOJ_W ||
            cf->VideoInfoHeader.bmiHeader.biHeight != (LONG)MOJ_H ||
            cf->VideoInfoHeader.bmiHeader.biBitCount != 12 ||
            cf->VideoInfoHeader.bmiHeader.biCompression != FOURCC_NV12 ||
            cf->VideoInfoHeader.bmiHeader.biSizeImage < MOJ_OUT_BYTES)
            return STATUS_NO_MATCH;
        if (OldFormat) {
            CAM_PIN *p = (CAM_PIN *)Pin->Context;
            if (Pin->DeviceState != KSSTATE_STOP || !p) return STATUS_INVALID_DEVICE_STATE;
            RtlCopyMemory(&p->VideoInfoHeader, &cf->VideoInfoHeader, sizeof(KS_VIDEOINFOHEADER));
        }
    }
    RegD(L"CamSetFmt", 1);
    return STATUS_SUCCESS;
}

static NTSTATUS CameraPinSetDeviceState(PKSPIN Pin, KSSTATE ToState, KSSTATE FromState)
{
    PAGED_CODE();
    CAM_PIN *p = (CAM_PIN *)Pin->Context;
    CAM_DEVICE *dev;
    NTSTATUS st = STATUS_SUCCESS;
    if (!p) return STATUS_INVALID_PARAMETER;
    dev = p->Dev;
    RegD(L"CamPinState", ((ULONG)ToState << 8) | ((ULONG)FromState & 0xFF));
    switch (ToState) {
    case KSSTATE_STOP:
        if (FromState != KSSTATE_STOP) {
            InterlockedExchange(&dev->Running, 0);
            dev->ActivePin = NULL;
            CamSignalStop(dev);
            /* Do not block indefinitely while the KS pin lock is held. */
            if (!CamReapThread(dev, 50)) RegD(L"CamStopDeferred", 1);
            if (dev->HwReady) CamHwStop(dev);
            CamClearStaging(dev);
            RegD(L"CamStop", 1);
            if (p->Clock) { p->Clock->lpVtbl->Release(p->Clock); p->Clock = NULL; }
        }
        break;
    case KSSTATE_ACQUIRE:
        if (FromState == KSSTATE_STOP) {
            if (dev->ThreadObj) {
                CamSignalStop(dev);
                if (!CamReapThread(dev, 1000)) return STATUS_DEVICE_BUSY;
            }
            st = CamAcquire(dev);
            RegD(L"CamAcquireSt", (ULONG)st);
            if (!NT_SUCCESS(st)) return st;
            if (!NT_SUCCESS(KsPinGetReferenceClockInterface(Pin, &p->Clock)))
                p->Clock = NULL;
        }
        break;
    case KSSTATE_PAUSE:
        if (FromState == KSSTATE_RUN) CamClearStaging(dev);
        break;
    case KSSTATE_RUN:
        dev->ActivePin = Pin;
        InterlockedExchange(&dev->Running, 1);
        if (!dev->ThreadObj) {
            st = CamStartThread(dev);
            if (!NT_SUCCESS(st)) {
                InterlockedExchange(&dev->Running, 0);
                dev->ActivePin = NULL;
                return st;
            }
        }
        CamSensorGate(TRUE);
        RegD(L"CamRun", 1);
        KsPinAttemptProcessing(Pin, TRUE);
        break;
    }
    p->State = ToState;
    return STATUS_SUCCESS;
}

static NTSTATUS CameraPinProcess(PKSPIN Pin)
{
    PAGED_CODE();
    CAM_PIN *p = (CAM_PIN *)Pin->Context;
    CAM_DEVICE *dev;
    PKSSTREAM_POINTER leading;
    PKSSTREAM_HEADER sh;
    BOOLEAN have = FALSE;
    UINT32 seq = 0;
    if (!p) return STATUS_SUCCESS;
    dev = p->Dev;
    if (!InterlockedCompareExchange(&dev->Running, 1, 1)) return STATUS_SUCCESS;
    leading = KsPinGetLeadingEdgeStreamPointer(Pin, KSSTREAM_POINTER_STATE_LOCKED);
    if (!leading) return STATUS_SUCCESS;
    sh = leading->StreamHeader;
    if (!sh || !sh->Data) {
        KsStreamPointerUnlock(leading, FALSE);
        return STATUS_SUCCESS;
    }
    if (sh->FrameExtent < MOJ_OUT_BYTES) {
        KsStreamPointerUnlock(leading, FALSE);
        return STATUS_BUFFER_TOO_SMALL;
    }
    KeWaitForSingleObject(&dev->StagingLock, Executive, KernelMode, FALSE, NULL);
    if (dev->StagingValid) {
        RtlCopyMemory(sh->Data, dev->StagingVa, MOJ_OUT_BYTES);
        dev->StagingValid = FALSE;
        have = TRUE;
        seq = dev->FrameSeq;
        dev->FramesDelivered++;
        if (dev->FramesDelivered == 1U) RegD(L"CamFirstDeliver", 1);
    }
    KeReleaseMutex(&dev->StagingLock, FALSE);
    if (!have) {
        KsStreamPointerUnlock(leading, FALSE);
        return STATUS_SUCCESS;
    }
    sh->DataUsed = MOJ_OUT_BYTES;
    sh->Duration = MOJ_FRAME_TIME;
    sh->PresentationTime.Numerator = 1;
    sh->PresentationTime.Denominator = 1;
    if (p->Clock) {
        sh->PresentationTime.Time = p->Clock->lpVtbl->GetTime(p->Clock);
        sh->OptionsFlags = KSSTREAM_HEADER_OPTIONSF_TIMEVALID | KSSTREAM_HEADER_OPTIONSF_DURATIONVALID;
    } else {
        sh->PresentationTime.Time = 0;
        sh->OptionsFlags = KSSTREAM_HEADER_OPTIONSF_DURATIONVALID;
    }
    if (sh->Size >= sizeof(KSSTREAM_HEADER) + sizeof(KS_FRAME_INFO)) {
        PKS_FRAME_INFO fi = (PKS_FRAME_INFO)(sh + 1);
        fi->ExtendedHeaderSize = sizeof(KS_FRAME_INFO);
        fi->dwFrameFlags = KS_VIDEO_FLAG_FRAME;
        fi->PictureNumber = (LONGLONG)seq;
        fi->DropCount = (LONGLONG)dev->FramesDropped;
    }
    KsStreamPointerAdvanceOffsetsAndUnlock(leading, 0, MOJ_OUT_BYTES, TRUE);
    return STATUS_SUCCESS;
}

static NTSTATUS CameraPinIntersect(PVOID Context, PIRP Irp, PKSP_PIN PinInstance,
    PKSDATARANGE CallerDataRange, PKSDATARANGE DescriptorDataRange,
    ULONG BufferSize, PVOID Data, PULONG DataSize)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Irp);
    UNREFERENCED_PARAMETER(PinInstance);
    UNREFERENCED_PARAMETER(DescriptorDataRange);
    if (!CallerDataRange || !DataSize) return STATUS_INVALID_PARAMETER;
    if (!IsEqualGUID(&CallerDataRange->Specifier, &g_SpecVideoInfo) ||
        !IsEqualGUID(&CallerDataRange->MajorFormat, &g_TypeVideo) ||
        !IsEqualGUID(&CallerDataRange->SubFormat, &g_SubtypeNv12))
        return STATUS_NO_MATCH;
    {
        ULONG needed = sizeof(KS_DATAFORMAT_VIDEOINFOHEADER);
        if (BufferSize == 0) {
            *DataSize = needed;
            return STATUS_BUFFER_OVERFLOW;
        }
        if (BufferSize < needed) {
            *DataSize = needed;
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (!Data) return STATUS_INVALID_PARAMETER;
        {
            PKS_DATAFORMAT_VIDEOINFOHEADER out = (PKS_DATAFORMAT_VIDEOINFOHEADER)Data;
            RtlZeroMemory(out, needed);
            out->DataFormat.FormatSize = needed;
            out->DataFormat.MajorFormat = g_TypeVideo;
            out->DataFormat.SubFormat = g_SubtypeNv12;
            out->DataFormat.Specifier = g_SpecVideoInfo;
            out->DataFormat.SampleSize = MOJ_OUT_BYTES;
            out->VideoInfoHeader.rcSource.left = 0;
            out->VideoInfoHeader.rcSource.top = 0;
            out->VideoInfoHeader.rcSource.right = MOJ_W;
            out->VideoInfoHeader.rcSource.bottom = MOJ_H;
            out->VideoInfoHeader.dwBitRate = MOJ_OUT_BYTES * 8U * MOJ_FPS;
            out->VideoInfoHeader.AvgTimePerFrame = MOJ_FRAME_TIME;
            out->VideoInfoHeader.bmiHeader.biSize = sizeof(KS_BITMAPINFOHEADER);
            out->VideoInfoHeader.bmiHeader.biWidth = MOJ_W;
            out->VideoInfoHeader.bmiHeader.biHeight = MOJ_H;
            out->VideoInfoHeader.bmiHeader.biPlanes = 1;
            out->VideoInfoHeader.bmiHeader.biBitCount = 12;
            out->VideoInfoHeader.bmiHeader.biCompression = FOURCC_NV12;
            out->VideoInfoHeader.bmiHeader.biSizeImage = MOJ_OUT_BYTES;
            *DataSize = needed;
            return STATUS_SUCCESS;
        }
    }
}

static NTSTATUS CameraDeviceAdd(PKSDEVICE Device)
{
    PAGED_CODE();
    CAM_DEVICE *dev = ExAllocatePoolZero(NonPagedPoolNx, sizeof(CAM_DEVICE), POOL_TAG_DEV);
    NTSTATUS st;
    if (!dev) return STATUS_INSUFFICIENT_RESOURCES;
    dev->Device = Device;
    dev->Exposure = 2496U;
    dev->GainA = 0x40U;
    KeInitializeEvent(&dev->ThreadStopEvent, NotificationEvent, FALSE);
    KeInitializeMutex(&dev->StagingLock, 0);
    dev->LockInit = TRUE;
    KsAcquireDevice(Device);
    st = KsAddItemToObjectBag(Device->Bag, dev, CameraDeviceCleanup);
    KsReleaseDevice(Device);
    if (!NT_SUCCESS(st)) {
        ExFreePoolWithTag(dev, POOL_TAG_DEV);
        return st;
    }
    Device->Context = dev;
    RegD(L"CamDeviceAdd", 1);
    return STATUS_SUCCESS;
}

static NTSTATUS CameraDeviceStart(PKSDEVICE Device, PIRP Irp,
    PCM_RESOURCE_LIST TranslatedResourceList, PCM_RESOURCE_LIST UntranslatedResourceList)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    UNREFERENCED_PARAMETER(TranslatedResourceList);
    UNREFERENCED_PARAMETER(UntranslatedResourceList);
    CAM_DEVICE *dev = (CAM_DEVICE *)Device->Context;
    NTSTATUS st = STATUS_SUCCESS;
    if (!dev) return STATUS_DEVICE_CONFIGURATION_ERROR;
    if (!Device->Started) {
        KsAcquireDevice(Device);
        st = KsCreateFilterFactory(Device->FunctionalDeviceObject, &g_FilterDescriptor,
            L"GLOBAL", NULL, KSCREATE_ITEM_FREEONSTOP, NULL, NULL, NULL);
        KsReleaseDevice(Device);
        RegD(L"CamDeviceStartSt", (ULONG)st);
    }
    return st;
}

static VOID CameraDeviceStop(PKSDEVICE Device, PIRP Irp)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    CAM_DEVICE *dev = (CAM_DEVICE *)Device->Context;
    if (!dev) return;
    InterlockedExchange(&dev->Running, 0);
    dev->ActivePin = NULL;
    CamSignalStop(dev);
    if (!CamReapThread(dev, 2000)) {
        RegD(L"CamStopTimeout", 1);
        return;
    }
    CamHwCleanup(dev);
    RegD(L"CamDeviceStop", 1);
}


static KS_DATARANGE_VIDEO g_DataRange = {
    {
        sizeof(KS_DATARANGE_VIDEO),
        0,
        MOJ_OUT_BYTES,
        0,
        STATICGUIDOF(KSDATAFORMAT_TYPE_VIDEO),
        0x3231564E, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71,
        STATICGUIDOF(KSDATAFORMAT_SPECIFIER_VIDEOINFO)
    },
    TRUE,
    FALSE,
    0,
    0,
    {
        STATICGUIDOF(KSDATAFORMAT_SPECIFIER_VIDEOINFO),
        KS_AnalogVideo_None,
        MOJ_W, MOJ_H,
        MOJ_W, MOJ_H,
        MOJ_W, MOJ_H,
        2, 1, 2, 1,
        MOJ_W, MOJ_H,
        MOJ_W, MOJ_H,
        2, 1,
        0, 0, 0, 0,
        MOJ_FRAME_TIME, MOJ_FRAME_TIME,
        MOJ_OUT_BYTES * 8U * MOJ_FPS,
        MOJ_OUT_BYTES * 8U * MOJ_FPS
    },
    {
        {0, 0, 0, 0},
        {0, 0, 0, 0},
        MOJ_OUT_BYTES * 8U * MOJ_FPS,
        0,
        MOJ_FRAME_TIME,
        sizeof(KS_BITMAPINFOHEADER),
        MOJ_W,
        MOJ_H,
        1,
        12,
        FOURCC_NV12,
        MOJ_OUT_BYTES,
        0, 0, 0, 0
    }
};

static const KSPIN_INTERFACE g_PinInterfaces[] = {
    { STATICGUIDOF(KSINTERFACESETID_Standard), KSINTERFACE_STANDARD_STREAMING, 0 }
};
static const KSPIN_MEDIUM g_PinMediums[] = {
    { STATICGUIDOF(KSMEDIUMSETID_Standard), KSMEDIUM_TYPE_ANYINSTANCE, 0 }
};

static const PKSDATARANGE g_DataRanges[] = {
    (PKSDATARANGE)&g_DataRange
};

DECLARE_SIMPLE_FRAMING_EX(g_AllocFraming,
    STATICGUIDOF(KSMEMORY_TYPE_KERNEL_NONPAGED),
    KSALLOCATOR_REQUIREMENTF_SYSTEM_MEMORY | KSALLOCATOR_REQUIREMENTF_PREFERENCES_ONLY,
    4,
    0,
    PAGE_SIZE,
    PAGE_SIZE);

static const KSPIN_DISPATCH g_PinDispatch = {
    CameraPinCreate,
    NULL,
    CameraPinProcess,
    NULL,
    CameraPinSetDataFormat,
    CameraPinSetDeviceState,
    NULL,
    NULL,
    NULL,
    NULL
};

static const KSPIN_DESCRIPTOR_EX g_PinDescriptors[] = {
    {
        &g_PinDispatch,
        NULL,
        {
            SIZEOF_ARRAY(g_PinInterfaces),
            g_PinInterfaces,
            SIZEOF_ARRAY(g_PinMediums),
            g_PinMediums,
            SIZEOF_ARRAY(g_DataRanges),
            g_DataRanges,
            KSPIN_DATAFLOW_OUT,
            KSPIN_COMMUNICATION_BOTH,
            &g_PinCategoryCapture,
            &g_PinNameVideoCapture,
            0
        },
        KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY,
        1,
        1,
        &g_AllocFraming,
        CameraPinIntersect
    }
};

static const GUID g_FilterCategories[] = {
    STATICGUIDOF(KSCATEGORY_VIDEO),
    STATICGUIDOF(KSCATEGORY_CAPTURE),
    STATICGUIDOF(KSCATEGORY_VIDEO_CAMERA)
};

static const KSFILTER_DISPATCH g_FilterDispatch = {
    CameraFilterCreate,
    NULL,
    NULL,
    NULL
};

static const KSFILTER_DESCRIPTOR g_FilterDescriptor = {
    &g_FilterDispatch,
    NULL,
    KSFILTER_DESCRIPTOR_VERSION,
    0,
    &KSNAME_Filter,
    DEFINE_KSFILTER_PIN_DESCRIPTORS(g_PinDescriptors),
    DEFINE_KSFILTER_CATEGORIES(g_FilterCategories),
    0,
    sizeof(KSNODE_DESCRIPTOR),
    NULL,
    0,
    NULL,
    NULL
};

static const KSDEVICE_DISPATCH g_DeviceDispatch = {
    CameraDeviceAdd,
    CameraDeviceStart,
    NULL,
    NULL,
    NULL,
    CameraDeviceStop,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL
};

static const KSDEVICE_DESCRIPTOR g_DeviceDescriptor = {
    &g_DeviceDispatch,
    0,
    NULL,
    KSDEVICE_DESCRIPTOR_VERSION
};

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    RegD(L"CamStage", 0);
    return KsInitializeDriver(DriverObject, RegistryPath, &g_DeviceDescriptor);
}
