/* Mojito TB522FU camera driver: OV02B10 -> CSIPHY5/CSID0/VFE0 -> AVStream NV12. */
#include <ntddk.h>
#include <windef.h>
#define NOBITMAP
#include <mmreg.h>
#undef NOBITMAP
#include <unknown.h>
#include <ks.h>
#include <ksmedia.h>
#include "cam2_tables.h"

#define TLMM_BASE        0x0F100000ULL
#define TLMM_SIZE        0x00102000U
#define TLMM_BIT_OE      (1U << 9)
#define TLMM_IO_OUT      (1U << 1)
#define TLMM_IO_IN       (1U << 0)
#define TLMM_PULL_UP     0x3U
#define TLMM_FUNC_GPIO   0U
#define TLMM_DRV_2MA     (0U << 6)

#define CAM_RESET_PIN 109
#define CAM_SDA_PIN   117
#define CAM_SCL_PIN   118
#define CAM_MCLK_PIN  92

#define GCC_BASE         0x00100000ULL
#define GCC_SIZE         0x00100000U
#define GCC_CAM_BIST_AHB 0x000A0004U
#define CAMCC_BASE       0x0ADE0000ULL
#define CAMCC_SIZE       0x00020000U
#define CAMCC_TITAN_GDSCR 0x1134CU
#define CAMCC_TITAN_CFG   0x11350U
#define GCC_CAM_HF_AXI   0x00026014U
#define CSIPHY5_BASE     0x0ADB3000ULL
#define CSIPHY5_SIZE     0x00002000U
#define CSID0_BASE       0x0AD27000ULL
#define CSID0_SIZE       0x00003000U
#define VFE0_BASE        0x0AC86000ULL
#define VFE0_SIZE        0x00010000U
#define CAM2_FRAME_BYTES 2400000U
#define CAM2_BUF_STRIDE  0x00280000U
#define CAM2_BUF_TOTAL   0x00800000U
#define CAM2_SLOT_COUNT  3U
#define MOJ_W            1600U
#define MOJ_H            1200U
#define MOJ_STRIDE       2000U
#define MOJ_OUT_BYTES    (MOJ_W * MOJ_H * 3U / 2U)
#define MOJ_FPS          30U
#define MOJ_FRAME_TIME   333667LL
#define EXP_MAX          0x4BFU
#define EXP_MIN          0x20U
#define GAIN_MIN         0x10U
#define GAIN_MAX         0xF8U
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
#define RCG3_CMD         0x4054U
#define RCG3_CFG         0x4058U
#define RCG3_M           0x405CU
#define RCG3_N           0x4060U
#define RCG3_D           0x4064U
#define RCG3_BRANCH      0x406CU

static volatile UINT8 *gTlmm;

static VOID RegD(PCWSTR Name, ULONG V)
{
    (VOID)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_cam",
                                Name, REG_DWORD, &V, sizeof(V));
}
static inline volatile UINT32 *PinCtl(UINT32 pin) { return (volatile UINT32 *)(gTlmm + (SIZE_T)pin * 0x1000U); }
static inline volatile UINT32 *PinIo(UINT32 pin) { return (volatile UINT32 *)(gTlmm + (SIZE_T)pin * 0x1000U + 4U); }
static inline UINT32 Rd32(volatile UINT32 *p) { return READ_REGISTER_ULONG((PULONG)p); }
static inline void Wr32(volatile UINT32 *p, UINT32 v) { WRITE_REGISTER_ULONG((PULONG)p, v); }
static inline UINT32 RdReg(volatile UINT8 *b, ULONG off) { return Rd32((volatile UINT32 *)(b + off)); }
static inline void WrReg(volatile UINT8 *b, ULONG off, UINT32 v) { Wr32((volatile UINT32 *)(b + off), v); }
static VOID Dly(VOID) { KeStallExecutionProcessor(50); }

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
    PVOID RawVa;
    PHYSICAL_ADDRESS RawPhys;
    PMDL RawMdl;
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
    UINT32 Exposure;
    UINT32 GainA;
    UINT32 LastConvUs;
    UINT32 LastSetExpFrame;

    BOOLEAN StagingValid;
    UINT8 LutR[1024];
    UINT8 LutG[1024];
    UINT8 LutB[1024];
    BOOLEAN LutsInit;
    UINT16 Line0[MOJ_W];
    UINT16 Line1[MOJ_W];
    UINT16 Line2[MOJ_W];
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

static VOID SensWr(UINT8 reg, UINT8 val)
{
    ULONG m = 0;
    if (!I2cWriteReg(&gBus, 0x3C, reg, val, &m)) {
        gSensFail++;
        gSensLastReg = ((UINT32)reg << 8) | val;
    }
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

static UINT32 Phy5Init(volatile UINT8 *phy, UINT32 *outRefWait)
{
    UINT32 settleNs, count, settle, i, v;
    ULONG wait;
    settleNs = 85U + (UINT32)((6ULL * 1000000000ULL) / (2ULL * 330000000ULL));
    count = (UINT32)(((UINT64)settleNs * 400000000ULL) / 1000000000ULL);
    settle = count - 10U;
    WrReg(phy, 0x1000U, 1U); /* reset assert */
    KeStallExecutionProcessor(25);
    for (wait = 0; wait < 10000; wait++) {
        if (RdReg(phy, 0x1184U) & 0x80U) break;
        KeStallExecutionProcessor(1);
    }
    if (outRefWait) *outRefWait = (UINT32)wait;
    WrReg(phy, 0x1014U, 0x81U); /* clk lane 7 + data lane 0 */
    WrReg(phy, 0x1084U, 0U);
    WrReg(phy, 0x108CU, 0U);
    KeStallExecutionProcessor(10);
    WrReg(phy, 0x101CU, 0x7AU);
    WrReg(phy, 0x1018U, 1U);
    for (i = 0; i < sizeof(gDphy5Init) / sizeof(gDphy5Init[0]); i++) {
        v = gDphy5Init[i].val;
        if (gDphy5Init[i].param == 2U) v = settle;
        else if (gDphy5Init[i].param == 7U) v = 0U;
        WrReg(phy, gDphy5Init[i].addr, v);
        if (gDphy5Init[i].delay)
            KeStallExecutionProcessor(gDphy5Init[i].delay + 5U);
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
    WrReg(csid, 0x400U, 0x00600000U); /* 1 lane, lane_assign 0, phy5 -> base idx 6 */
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

static VOID Vfe0Start(volatile UINT8 *vfe, UINT32 phys0, UINT32 phys1)
{
    const UINT32 wm = 0x2400U; /* BUS_REG_BASE 0x800 + 0x500 + RDI0_WM(23)*0x100 */
    WrReg(vfe, 0x808U, 0x07FFFFFFU);
    WrReg(vfe, 0x928U, 0U);
    WrReg(vfe, wm + 0x08U, 9375U); /* ALIGN(2000,16)*1200 >> 8 */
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
    WrReg(vfe, wm + 0x04U, phys0 >> 8);
    WrReg(vfe, wm + 0x04U, phys1 >> 8);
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
    PHYSICAL_ADDRESS pa;
    UINT32 ctl109, ctl92, ctl117, ctl118;
    UINT32 ldo7 = 0, ldo10 = 0, mmcx = 0, mx = 0, xo = 0, s3g = 0, lf1 = 0, lg3 = 0;
    volatile UINT8 *rsc = NULL;
    UINT8 id[2] = {0,0};
    ULONG wmask = 0, rmask = 0;
    BOOLEAN wok, rok;
    UINT8 lo, hi;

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

    /* Read RPMh command DB + apps_rsc registers (read-only diagnostics). */
    {
        PHYSICAL_ADDRESS cpa;
        volatile UINT8 *db = NULL;
        cpa.QuadPart = 0x81C60000ULL;
        db = (volatile UINT8 *)MmMapIoSpaceEx(cpa, 0x20000, PAGE_READWRITE | PAGE_NOCACHE);
        if (db) {
            RegD(L"CamCmdDbMagic", Rd32((volatile UINT32 *)(db + 4)));
            RegD(L"CamCmdDbVer", Rd32((volatile UINT32 *)(db + 0)));
            ldo7 = FindCmdDbAddr(db, "ldob7");
            ldo10 = FindCmdDbAddr(db, "ldob10");
            RegD(L"CamLdo7Addr", ldo7);
            RegD(L"CamLdo10Addr", ldo10);
            mmcx = FindCmdDbAddr(db, "mmcx.lvl");
            mx = FindCmdDbAddr(db, "mx.lvl");
            xo = FindCmdDbAddr(db, "xo.lvl");
            s3g = FindCmdDbAddr(db, "smpg3");
            lf1 = FindCmdDbAddr(db, "ldof1");
            lg3 = FindCmdDbAddr(db, "ldog3");
            RegD(L"CamMmcxAddr", mmcx);
            RegD(L"CamMxAddr", mx);
            RegD(L"CamXoAddr", xo);
            RegD(L"CamS3gAddr", s3g);
            RegD(L"CamLf1Addr", lf1);
            RegD(L"CamLg3Addr", lg3);
            {
                volatile UINT8 *aux = NULL;
                UINT32 len;
                if (mmcx) {
                    len = FindCmdDbAuxLen(db, "mmcx.lvl", &aux);
                    RegD(L"CamMmcxAuxLen", len);
                    if (aux) {
                        UINT32 w = aux[0] | (aux[1] << 8) | (aux[2] << 16) | (aux[3] << 24);
                        UINT32 w2 = aux[4] | (aux[5] << 8) | (aux[6] << 16) | (aux[7] << 24);
                        UINT32 w3 = aux[8] | (aux[9] << 8) | (aux[10] << 16) | (aux[11] << 24);
                        RegD(L"CamMmcxAux0", w); RegD(L"CamMmcxAux1", w2); RegD(L"CamMmcxAux2", w3);
                    }
                }
                if (mx) {
                    len = FindCmdDbAuxLen(db, "mx.lvl", &aux);
                    RegD(L"CamMxAuxLen", len);
                    if (aux) {
                        UINT32 w = aux[0] | (aux[1] << 8) | (aux[2] << 16) | (aux[3] << 24);
                        UINT32 w2 = aux[4] | (aux[5] << 8) | (aux[6] << 16) | (aux[7] << 24);
                        UINT32 w3 = aux[8] | (aux[9] << 8) | (aux[10] << 16) | (aux[11] << 24);
                        RegD(L"CamMxAux0", w); RegD(L"CamMxAux1", w2); RegD(L"CamMxAux2", w3);
                    }
                }
            }
            MmUnmapIoSpace((PVOID)db, 0x20000);
            db = NULL;
        }
        cpa.QuadPart = RSC_PA;
        rsc = (volatile UINT8 *)MmMapIoSpaceEx(cpa, RSC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (rsc) {
            RegD(L"CamRscId", Rd32((volatile UINT32 *)(rsc + 0x00)));
            RegD(L"CamRscCfg", Rd32((volatile UINT32 *)(rsc + 0x0C)));
            RegD(L"CamRscIrqEn", Rd32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_EN)));
            RegD(L"CamRscIrqSt", Rd32((volatile UINT32 *)(rsc + TCS_OFF + RSC_IRQ_ST)));
            RegD(L"CamTcsCtl0", Rd32((volatile UINT32 *)(rsc + TCS_OFF + TCS_CONTROL)));
            RegD(L"CamTcsEn0", Rd32((volatile UINT32 *)(rsc + TCS_OFF + TCS_CMD_EN)));
        }
    }

    ctl109 = Rd32(PinCtl(CAM_RESET_PIN));
    ctl92  = Rd32(PinCtl(CAM_MCLK_PIN));
    ctl117 = Rd32(PinCtl(CAM_SDA_PIN));
    ctl118 = Rd32(PinCtl(CAM_SCL_PIN));
    RegD(L"CamCtl109", ctl109); RegD(L"CamCtl92", ctl92);
    RegD(L"CamCtl117", ctl117); RegD(L"CamCtl118", ctl118);

    /* Explicitly bring S3G (L10B input supply) to HPM before the camera rails. */
    if (rsc && s3g) {
        RegD(L"CamS3gRes", RpmhWrite3(rsc, s3g, 0x0, 1904, 0x8, 7, 0x4, 1));
        KeStallExecutionProcessor(1000);
    }
    /* CSIPHY5 supplies: L1F 0.88 V and L3G 1.2 V. */
    if (rsc && lf1) {
        RegD(L"CamLf1Res", RpmhWrite3(rsc, lf1, 0x0, 880, 0x8, 7, 0x4, 1));
        KeStallExecutionProcessor(1000);
    }
    if (rsc && lg3) {
        RegD(L"CamLg3Res", RpmhWrite3(rsc, lg3, 0x0, 1200, 0x8, 7, 0x4, 1));
        KeStallExecutionProcessor(1000);
    }
    /* Power-cycle camera rails before re-applying the Linux power-on order. */
    if (rsc && ldo10) {
        (VOID)RpmhWrite3(rsc, ldo10, 0x4, 0, 0x4, 0, 0x4, 0);
    }
    if (rsc && ldo7) {
        (VOID)RpmhWrite3(rsc, ldo7, 0x4, 0, 0x4, 0, 0x4, 0);
    }
    KeStallExecutionProcessor(10000);
    /* Reset sequence (active low): assert low, wait, release high, wait. */
    Wr32(PinIo(CAM_RESET_PIN), 0);
    Wr32(PinCtl(CAM_RESET_PIN), (ctl109 & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_BIT_OE);
    KeStallExecutionProcessor(2000);
    RegD(L"CamResetLowIo", Rd32(PinIo(CAM_RESET_PIN)));
    /* Power-on order (Linux ov02b10_power_on): DOVDD=L10B 1.8 V, AVDD=L7B 2.88 V. */
    if (rsc && ldo10) {
        RegD(L"CamLdo10Res", RpmhWrite3(rsc, ldo10, 0x0, 1800, 0x8, 7, 0x4, 1));
        KeStallExecutionProcessor(1500);
    }
    if (rsc && ldo7) {
        RegD(L"CamLdo7Res", RpmhWrite3(rsc, ldo7, 0x0, 2880, 0x8, 7, 0x4, 1));
        KeStallExecutionProcessor(8000);
    }
    if (rsc) {
        ULONG st = 0, wt = 0;
        UINT32 v;
        KeStallExecutionProcessor(1000);
        if (ldo10) {
            v = RpmhRead1(rsc, ldo10 + 0x0U, &st, &wt); RegD(L"CamLdo10VoltRd", v); RegD(L"CamLdo10VoltSt", st);
            v = RpmhRead1(rsc, ldo10 + 0x4U, &st, &wt); RegD(L"CamLdo10EnRd", v);
            v = RpmhRead1(rsc, ldo10 + 0x8U, &st, &wt); RegD(L"CamLdo10ModeRd", v);
        }
        if (ldo7) {
            v = RpmhRead1(rsc, ldo7 + 0x0U, &st, &wt); RegD(L"CamLdo7VoltRd", v);
            v = RpmhRead1(rsc, ldo7 + 0x4U, &st, &wt); RegD(L"CamLdo7EnRd", v);
            v = RpmhRead1(rsc, ldo7 + 0x8U, &st, &wt); RegD(L"CamLdo7ModeRd", v);
        }
        RegD(L"CamLdoReadSt", st); RegD(L"CamLdoReadWait", wt);
        if (mmcx) { v = RpmhRead1(rsc, mmcx, &st, &wt); RegD(L"CamMmcxRd", v); RegD(L"CamMmcxRdSt", st); }
        if (mx) { v = RpmhRead1(rsc, mx, &st, &wt); RegD(L"CamMxRd", v); RegD(L"CamMxRdSt", st); }
        if (xo) { v = RpmhRead1(rsc, xo, &st, &wt); RegD(L"CamXoRd", v); RegD(L"CamXoRdSt", st); }
        if (s3g) {
            v = RpmhRead1(rsc, s3g + 0x0U, &st, &wt); RegD(L"CamS3gVoltRd", v);
            v = RpmhRead1(rsc, s3g + 0x4U, &st, &wt); RegD(L"CamS3gEnRd", v);
            v = RpmhRead1(rsc, s3g + 0x8U, &st, &wt); RegD(L"CamS3gModeRd", v);
        }
        if (lf1) {
            v = RpmhRead1(rsc, lf1 + 0x0U, &st, &wt); RegD(L"CamLf1VoltRd", v);
            v = RpmhRead1(rsc, lf1 + 0x4U, &st, &wt); RegD(L"CamLf1EnRd", v);
        }
        if (lg3) {
            v = RpmhRead1(rsc, lg3 + 0x0U, &st, &wt); RegD(L"CamLg3VoltRd", v);
            v = RpmhRead1(rsc, lg3 + 0x4U, &st, &wt); RegD(L"CamLg3EnRd", v);
        }
    }
    if (rsc) { MmUnmapIoSpace((PVOID)rsc, RSC_SIZE); rsc = NULL; }
    Wr32(PinIo(CAM_RESET_PIN), TLMM_IO_OUT);
    Wr32(PinCtl(CAM_RESET_PIN), (ctl109 & ~(0x3FFU)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_BIT_OE);
    KeStallExecutionProcessor(10000);
    RegD(L"CamResetIo", Rd32(PinIo(CAM_RESET_PIN)));
    RegD(L"CamStage", 25);

    /* Enable camera titan-top GDSC, GCC branches, then 24 MHz CAM_BIST_MCLK3. */
    {
        PHYSICAL_ADDRESS cpa;
        volatile UINT8 *camcc = NULL, *gcc = NULL, *bist = NULL;
        UINT32 v, cmd, cfg, br;
        ULONG i;

        /* CAMCC titan top GDSC: configure waits, clear SW_COLLAPSE, wait power-up complete. */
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
            RegD(L"CamGccAhbPre", RdReg(gcc, GCC_CAM_BIST_AHB));
            RegD(L"CamGccCamAhbPre", RdReg(gcc, 0x26004U));
            RegD(L"CamGccCamXoPre", RdReg(gcc, 0x26034U));
            RegD(L"CamGccHfPre", RdReg(gcc, GCC_CAM_HF_AXI));
            v = RdReg(gcc, GCC_CAM_BIST_AHB); WrReg(gcc, GCC_CAM_BIST_AHB, v | 1U);
            v = RdReg(gcc, 0x26004U); WrReg(gcc, 0x26004U, v | 1U);
            v = RdReg(gcc, 0x26034U); WrReg(gcc, 0x26034U, v | 1U);
            v = RdReg(gcc, GCC_CAM_HF_AXI); WrReg(gcc, GCC_CAM_HF_AXI, v | 1U);
            KeStallExecutionProcessor(10);
            RegD(L"CamGccAhbPost", RdReg(gcc, GCC_CAM_BIST_AHB));
            RegD(L"CamGccCamAhbPost", RdReg(gcc, 0x26004U));
            RegD(L"CamGccCamXoPost", RdReg(gcc, 0x26034U));
            RegD(L"CamGccHfPost", RdReg(gcc, GCC_CAM_HF_AXI));
        }

        cpa.QuadPart = BIST_BASE;
        bist = (volatile UINT8 *)MmMapIoSpaceEx(cpa, BIST_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (bist) {
            RegD(L"CamBistPllModePre", RdReg(bist, PLL_MODE_REG));
            RegD(L"CamBistPllOpPre", RdReg(bist, PLL_OPMODE_REG));
            RegD(L"CamBistPllR08Pre", RdReg(bist, 0x08U));
            RegD(L"CamBistPllUctlPre", RdReg(bist, PLL_USER_CTL_REG));
            RegD(L"CamBistPllUctlUPre", RdReg(bist, 0x18U));
            RegD(L"CamBistPllLPre", RdReg(bist, PLL_L_REG));
            RegD(L"CamBistPllCfgPre", RdReg(bist, PLL_CONFIG_REG));
            RegD(L"CamBistPllCfgU2Pre", RdReg(bist, 0x28U));
            RegD(L"CamBistRcgCmdPre", RdReg(bist, RCG3_CMD));
            RegD(L"CamBistRcgCfgPre", RdReg(bist, RCG3_CFG));
            RegD(L"CamBistBranchPre", RdReg(bist, RCG3_BRANCH));
            RegD(L"CamBistSleepCmdPre", RdReg(bist, 0x40E0U));
            RegD(L"CamBistSleepCfgPre", RdReg(bist, 0x40E4U));
            RegD(L"CamBistSleepBrPre", RdReg(bist, 0x40F8U));
            v = RdReg(bist, 0x40F8U); WrReg(bist, 0x40F8U, v | 1U);

            /* PLL0 960 MHz config (parent 19.2 MHz TCXO/2, L=50). */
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
            RegD(L"CamPllModePost", RdReg(bist, PLL_MODE_REG));
            RegD(L"CamPllOpModePost", RdReg(bist, PLL_OPMODE_REG));
            RegD(L"CamPllUctlPost", RdReg(bist, PLL_USER_CTL_REG));
            RegD(L"CamPllUctlUPost", RdReg(bist, 0x18U));
            RegD(L"CamPllCfgU2Post", RdReg(bist, 0x28U));

            /* RCG3 24 MHz: force enable, cfg parent=3 (PLL0 even), pre_div=19,
             * dual-edge 2, M=1, N=0xfc, D=0xfb, update, clear force enable. */
            cmd = RdReg(bist, RCG3_CMD);
            WrReg(bist, RCG3_CMD, cmd | 0x2U);
            for (i = 0; i < 1000; i++) {
                if (!(RdReg(bist, RCG3_CMD) & 0x80000000U)) break;
                KeStallExecutionProcessor(1);
            }
            RegD(L"CamRcgForceWait", (UINT32)i);
            cfg = RdReg(bist, RCG3_CFG);
            cfg = (cfg & ~0x10371FU) | 0x2313U;
            v = RdReg(bist, RCG3_M); WrReg(bist, RCG3_M, (v & ~0xFFU) | 0x01U);
            v = RdReg(bist, RCG3_N); WrReg(bist, RCG3_N, (v & ~0xFFU) | 0xFCU);
            v = RdReg(bist, RCG3_D); WrReg(bist, RCG3_D, (v & ~0xFFU) | 0xFBU);
            WrReg(bist, RCG3_CFG, cfg);
            cmd = RdReg(bist, RCG3_CMD);
            WrReg(bist, RCG3_CMD, cmd | 0x1U);
            for (i = 0; i < 1000; i++) {
                if (!(RdReg(bist, RCG3_CMD) & 0x1U)) break;
                KeStallExecutionProcessor(1);
            }
            RegD(L"CamRcgUpdateWait", (UINT32)i);
            cmd = RdReg(bist, RCG3_CMD);
            WrReg(bist, RCG3_CMD, cmd & ~0x2U);
            KeStallExecutionProcessor(10);
            /* Enable MCLK3 branch and wait for CLK_OFF to clear. */
            br = RdReg(bist, RCG3_BRANCH);
            WrReg(bist, RCG3_BRANCH, (br & ~1U) | 1U);
            for (i = 0; i < 2000; i++) {
                if (!(RdReg(bist, RCG3_BRANCH) & 0x80000000U)) break;
                KeStallExecutionProcessor(1);
            }
            RegD(L"CamMclkBranchWait", (UINT32)i);
            RegD(L"CamRcgCmdPost", RdReg(bist, RCG3_CMD));
            RegD(L"CamRcgCfgPost", RdReg(bist, RCG3_CFG));
            RegD(L"CamRcgMPost", RdReg(bist, RCG3_M));
            RegD(L"CamRcgNPost", RdReg(bist, RCG3_N));
            RegD(L"CamRcgDPost", RdReg(bist, RCG3_D));
            RegD(L"CamRcgBranchPost", RdReg(bist, RCG3_BRANCH));
            (VOID)cfg;
        }

        /* GPIO92 -> function 1 (cam_mclk), drive 2 mA (raw 0), bias disable (raw 0), no OE. */
        ctl92 = Rd32(PinCtl(CAM_MCLK_PIN));
        RegD(L"CamCtl92Pre", ctl92);
        v = (ctl92 & ~0x1FFU) | (1U << 2);
        Wr32(PinCtl(CAM_MCLK_PIN), v);
        RegD(L"CamCtl92Post", Rd32(PinCtl(CAM_MCLK_PIN)));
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
    RegD(L"CamBusCtlSda", Rd32(PinCtl(CAM_SDA_PIN)));
    RegD(L"CamBusCtlScl", Rd32(PinCtl(CAM_SCL_PIN)));
    RegD(L"CamBusIo", Rd32(PinIo(CAM_SDA_PIN)) | (Rd32(PinIo(CAM_SCL_PIN)) << 8));
    hi = SdaRead(&gBus) ? 1 : 0; lo = SclRead(&gBus) ? 1 : 0;
    RegD(L"CamIdleSda", hi); RegD(L"CamIdleScl", lo);
    RegD(L"CamStage", 3);

    wok = I2cWriteReg(&gBus, 0x3c, 0xfd, 0x00, &wmask);
    RegD(L"CamWriteOk", wok ? 1 : 0); RegD(L"CamWriteMask", wmask);
    if (!wok) {
        UINT32 a, loMask = 0, hiMask = 0;
        for (a = 0x08; a < 0x78; a++) {
            BOOLEAN ack;
            I2cStart(&gBus);
            ack = I2cWriteByte(&gBus, (UINT8)(a << 1));
            I2cStop(&gBus);
            if (ack) {
                if (a < 0x40) loMask |= (1U << a);
                else hiMask |= (1U << (a - 0x40));
            }
            Dly();
        }
        RegD(L"CamScanLo", loMask); RegD(L"CamScanHi", hiMask);
    }
    rok = FALSE; rmask = 0;
    if (wok) {
        rok = I2cReadRegs(&gBus, 0x3c, 0x02, id, &rmask);
        RegD(L"CamReadOk", rok ? 1 : 0); RegD(L"CamReadMask", rmask);
        RegD(L"CamIdHi", id[0]); RegD(L"CamIdLo", id[1]);
        RegD(L"CamId", ((ULONG)id[0] << 8) | id[1]);
    }
    RegD(L"CamStage", 4);

    /* ---- Camera C2: clock/power, SMMU buffer, CSID/PHY/VFE/sensor capture ---- */
    RegD(L"CamStage", 30);
    {
        PHYSICAL_ADDRESS cpa;
        volatile UINT8 *camcc = NULL, *phy = NULL, *csid = NULL, *vfe = NULL;
        PVOID capVa = NULL;
        PHYSICAL_ADDRESS capPhys;
        UINT32 pre = 0, post = 0, cfgp = 0, w = 0, i = 0;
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
            RegD(L"CamPll0Mode", RdReg(camcc, 0x0000U));
            RegD(L"CamPll0Op", RdReg(camcc, 0x0004U));
            RegD(L"CamPll0Uctl", RdReg(camcc, 0x0018U));
            w = CamPllEnable(camcc, 0x3000U, 0x25U, 0x8777U, 0x00000400U,
                             0x19660387U, 0x098060A0U, 0xB416CB20U);
            RegD(L"CamPll3Wait", w);
            RegD(L"CamPll3Mode", RdReg(camcc, 0x3000U));
            RegD(L"CamPll3Op", RdReg(camcc, 0x3004U));
            RegD(L"CamPll3Uctl", RdReg(camcc, 0x3018U));
            if (!RcgSet(camcc, 0x10100U, 0x000U)) gClkErr |= (1U << 0);
            if (!RcgSet(camcc, 0x100DCU, 0x000U)) gClkErr |= (1U << 1);
            if (!RcgSet(camcc, 0x112C0U, 0x105U)) gClkErr |= (1U << 2);
            if (!RcgSet(camcc, 0x11068U, 0x108U)) gClkErr |= (1U << 3);
            if (!RcgSet(camcc, 0x100A4U, 0x105U)) gClkErr |= (1U << 4);
            if (!RcgSet(camcc, 0x11018U, 0x601U)) gClkErr |= (1U << 5);
            if (!RcgSet(camcc, 0x112E8U, 0x205U)) gClkErr |= (1U << 6);
            if (!RcgSet(camcc, 0x11098U, 0x000U)) gClkErr |= (1U << 20);
            if (!RcgSet(camcc, 0x11100U, 0x000U)) gClkErr |= (1U << 22);
            if (!RcgSet(camcc, 0x11364U, 0x000U)) gClkErr |= (1U << 24);
            RegD(L"CamCoreAhbPre", RdReg(camcc, 0x11360U));
            if (!BranchOn(camcc, 0x113ACU, TRUE)) gClkErr |= (1U << 8);
            if (!BranchOn(camcc, 0x1139CU, TRUE)) gClkErr |= (1U << 9);
            if (!BranchOn(camcc, 0x11360U, TRUE)) gClkErr |= (1U << 10);
            RegD(L"CamCoreAhbNow", RdReg(camcc, 0x11360U));
            if (!BranchOn(camcc, 0x112D8U, TRUE)) gClkErr |= (1U << 11);
            if (!BranchOn(camcc, 0x10020U, TRUE)) gClkErr |= (1U << 12);
            if (!BranchOn(camcc, 0x100C0U, TRUE)) gClkErr |= (1U << 13);
            if (!BranchOn(camcc, 0x100BCU, TRUE)) gClkErr |= (1U << 14);
            if (!BranchOn(camcc, 0x11300U, TRUE)) gClkErr |= (1U << 15);
            if (!BranchOn(camcc, 0x11310U, FALSE)) gClkErr |= (1U << 16);
            if (!BranchOn(camcc, 0x11030U, TRUE)) gClkErr |= (1U << 17);
            if (!BranchOn(camcc, 0x11040U, TRUE)) gClkErr |= (1U << 18);
            if (!BranchOn(camcc, 0x11060U, TRUE)) gClkErr |= (1U << 19);
            if (!BranchOn(camcc, 0x110C0U, TRUE)) gClkErr |= (1U << 21);
            if (!BranchOn(camcc, 0x11128U, TRUE)) gClkErr |= (1U << 23);
            if (!BranchOn(camcc, 0x11348U, TRUE)) gClkErr |= (1U << 25);
            RegD(L"CamClkErr", gClkErr);
            RegD(L"CamCamTopAhb", RdReg(camcc, 0x113ACU));
            RegD(L"CamCamTopFastAhb", RdReg(camcc, 0x1139CU));
            RegD(L"CamCoreAhb", RdReg(camcc, 0x11360U));
            RegD(L"CamCsidSrcCmd", RdReg(camcc, 0x112C0U));
            RegD(L"CamCsidSrcCfg", RdReg(camcc, 0x112C4U));
            RegD(L"CamCsidBr", RdReg(camcc, 0x112D8U));
            RegD(L"CamCphySrcCmd", RdReg(camcc, 0x11068U));
            RegD(L"CamCphySrcCfg", RdReg(camcc, 0x1106CU));
            RegD(L"CamCsidPhyRxBr", RdReg(camcc, 0x10020U));
            RegD(L"CamCsiphy5Br", RdReg(camcc, 0x100C0U));
            RegD(L"CamPhyTimerSrcCfg", RdReg(camcc, 0x100A8U));
            RegD(L"CamPhyTimerBr", RdReg(camcc, 0x100BCU));
            RegD(L"CamTfe0SrcCmd", RdReg(camcc, 0x11018U));
            RegD(L"CamTfe0SrcCfg", RdReg(camcc, 0x1101CU));
            RegD(L"CamTfe0Br", RdReg(camcc, 0x11030U));
            RegD(L"CamCamnocTfe0Br", RdReg(camcc, 0x11040U));
            RegD(L"CamTfe0FastAhbBr", RdReg(camcc, 0x11060U));
            RegD(L"CamCamnocSrcCfg", RdReg(camcc, 0x112ECU));
            RegD(L"CamCamnocRtBr", RdReg(camcc, 0x11300U));
            RegD(L"CamCamnocNrtBr", RdReg(camcc, 0x11310U));
            RegD(L"CamTfe1SrcCfg", RdReg(camcc, 0x1109CU));
            RegD(L"CamCpasVfe1", RdReg(camcc, 0x110C0U));
            RegD(L"CamTfe2SrcCfg", RdReg(camcc, 0x11104U));
            RegD(L"CamCpasVfe2", RdReg(camcc, 0x11128U));
            RegD(L"CamXoSrcCfg", RdReg(camcc, 0x11368U));
            RegD(L"CamQdssXo", RdReg(camcc, 0x11348U));
            MmUnmapIoSpace((PVOID)camcc, CAMCC_SIZE);
            camcc = NULL;
        } else {
            RegD(L"CamClkMapErr", 1);
        }
        RegD(L"CamStage", 31);

        phy = dev->Phy;
        if (!phy) {
            cpa.QuadPart = CSIPHY5_BASE;
            phy = (volatile UINT8 *)MmMapIoSpaceEx(cpa, CSIPHY5_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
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

        if (dev->RawVa) {
            capVa = dev->RawVa;
            capPhys = dev->RawPhys;
        } else {
            PHYSICAL_ADDRESS lo, hi, bnd;
            lo.QuadPart = 0x80000000ULL;
            hi.QuadPart = 0xFFFFFFFFULL;
            bnd.QuadPart = 0;
            capVa = MmAllocateContiguousMemorySpecifyCache(CAM2_BUF_TOTAL, lo, hi, bnd, MmCached);
            if (capVa) {
                capPhys = MmGetPhysicalAddress(capVa);
                dev->RawVa = capVa;
                dev->RawPhys = capPhys;
                dev->RawMdl = IoAllocateMdl(capVa, CAM2_BUF_TOTAL, FALSE, FALSE, NULL);
                if (dev->RawMdl) MmBuildMdlForNonPagedPool(dev->RawMdl);
                RegD(L"CamCapPhysLo", capPhys.LowPart);
                RegD(L"CamCapPhysHi", capPhys.HighPart);
                RegD(L"CamRawMdl", dev->RawMdl ? 1U : 0U);
            } else {
                capPhys.QuadPart = 0;
                RegD(L"CamCapAllocErr", 1);
            }
        }
        smmuSt = SmmuRegisterCam(smmuOut, &smmuIosb);
        RegD(L"CamSmmuSt", (UINT32)smmuSt);
        RegD(L"CamSmmuIosb", smmuIosb);
        RegD(L"CamSmmuOut0", smmuOut[0]);
        RegD(L"CamSmmuOut1", smmuOut[1]);
        RegD(L"CamSmmuOut2", smmuOut[2]);
        RegD(L"CamSmmuOut3", smmuOut[3]);
        RegD(L"CamStage", 32);

        if (phy && csid && vfe && capVa) {
            UINT32 phys0 = capPhys.LowPart;
            UINT32 phys1 = phys0 + CAM2_BUF_STRIDE;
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
            RegD(L"CamCsidTopMask", RdReg(csid, 0x88U));
            RegD(L"CamStage", 35);
            settle = Phy5Init(phy, &refWait);
            RegD(L"CamPhySettle", settle);
            RegD(L"CamPhyRefWait", refWait);
            RegD(L"CamPhyResetPost", RdReg(phy, 0x1000U));
            RegD(L"CamPhyLanesPost", RdReg(phy, 0x1014U));
            RegD(L"CamPhyPowerPost", RdReg(phy, 0x1018U));
            RegD(L"CamStage", 36);

            gSensFail = 0;
            gSensLastReg = 0;
            for (i = 0; i < sizeof(gSensorMode) / sizeof(gSensorMode[0]); i++) {
                SensWr(gSensorMode[i].reg, gSensorMode[i].val);
                if (gSensorMode[i].reg == 0xFCU) KeStallExecutionProcessor(6000);
            }
            SensWr(0xFDU, 0x01); SensWr(0x14U, 0x00); SensWr(0x15U, 0x02); SensWr(0xFEU, 0x02);
            SensWr(0xFDU, 0x01);
            SensWr(0x0EU, (UINT8)(dev->Exposure >> 8));
            SensWr(0x0FU, (UINT8)(dev->Exposure & 0xFF));
            SensWr(0xFEU, 0x02);
            SensWr(0xFDU, 0x01); SensWr(0x22U, (UINT8)dev->GainA); SensWr(0xFEU, 0x02);
            SensWr(0xFDU, 0x03); SensWr(0x9BU, 0x40); SensWr(0xFEU, 0x02);
            SensWr(0xFDU, 0x01); SensWr(0x12U, 0x00); SensWr(0xFEU, 0x02);
            SensWr(0xFDU, 0x03); SensWr(0xC2U, 0x00); SensWr(0xFDU, 0x01);
            RegD(L"CamSensFail", gSensFail);
            RegD(L"CamSensLast", gSensLastReg);
            RegD(L"CamStage", 37);

            dev->HwReady = TRUE;
            dev->DoneSlot = 0;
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
    SensWr(0xFDU, 0x03);
    SensWr(0xC2U, On ? 0x01 : 0x00);
    SensWr(0xFDU, 0x01);
}

static VOID CamSetExposure(CAM_DEVICE *dev, UINT32 Exp, UINT32 Gain)
{
    if (!gBus.Inited) return;
    SensWr(0xFDU, 0x01);
    SensWr(0x0EU, (UINT8)(Exp >> 8));
    SensWr(0x0FU, (UINT8)(Exp & 0xFF));
    SensWr(0x22U, (UINT8)Gain);
    SensWr(0xFEU, 0x02);
    dev->Exposure = Exp;
    dev->GainA = Gain;
}

static VOID CamAdjustExposure(CAM_DEVICE *dev, UINT32 AvgY)
{
    UINT32 exp = dev->Exposure, gain = dev->GainA;
    if ((dev->FramesConverted % 10U) != 0U) return;
    if (AvgY < 80U) {
        UINT32 scale = (95U * 100U) / (AvgY < 5U ? 5U : AvgY);
        if (scale > 250U) scale = 250U;
        if (scale < 110U) scale = 110U;
        if (exp < EXP_MAX) {
            UINT32 ne = (exp * scale) / 100U;
            if (ne <= exp) ne = exp + 8U;
            if (ne > EXP_MAX) ne = EXP_MAX;
            exp = ne;
        } else if (gain < GAIN_MAX) {
            UINT32 ng = (gain * scale) / 100U;
            if (ng <= gain) ng = gain + 8U;
            if (ng > GAIN_MAX) ng = GAIN_MAX;
            gain = ng;
        }
    } else if (AvgY > 135U) {
        UINT32 scale = (95U * 100U) / AvgY;
        if (scale > 95U) scale = 95U;
        if (gain > GAIN_MIN) {
            UINT32 ng = (gain * scale) / 100U;
            if (ng >= gain) ng = gain - 8U;
            if (ng < GAIN_MIN) ng = GAIN_MIN;
            gain = ng;
        } else if (exp > EXP_MIN) {
            UINT32 ne = (exp * scale) / 100U;
            if (ne >= exp) ne = exp - 8U;
            if (ne < EXP_MIN) ne = EXP_MIN;
            exp = ne;
        }
    }
    if (exp != dev->Exposure || gain != dev->GainA) {
        CamSetExposure(dev, exp, gain);
        RegD(L"CamExposure", exp);
        RegD(L"CamGainA", gain);
    }
}

static VOID CamInitLuts(CAM_DEVICE *dev)
{
    UINT32 v;
    if (dev->LutsInit) return;
    for (v = 0; v < 1024U; v++) {
        UINT32 x = (v > 64U) ? (v - 64U) : 0U;
        UINT32 y = (x * 255U) / 959U;
        UINT32 r = (y * 160U + 50U) / 100U;
        UINT32 b = (y * 135U + 50U) / 100U;
        dev->LutG[v] = (UINT8)(y > 255U ? 255U : y);
        dev->LutR[v] = (UINT8)(r > 255U ? 255U : r);
        dev->LutB[v] = (UINT8)(b > 255U ? 255U : b);
    }
    dev->LutsInit = TRUE;
}

static VOID UnpackRow(const volatile UINT8 *src, UINT16 *dst)
{
    UINT32 g;
    for (g = 0; g < MOJ_W / 4U; g++, src += 5, dst += 4) {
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

static VOID RotateNv12_180(UINT8 *buf);

static VOID ConvertRawToNv12(CAM_DEVICE *dev, const volatile UINT8 *raw, UINT8 *dst, UINT32 *outAvgY)
{
    UINT32 y, x;
    UINT64 sumY = 0;
    UINT16 *line[3];
    UINT8 *uvbase = dst + (SIZE_T)MOJ_W * MOJ_H;
    CamInitLuts(dev);
    line[0] = dev->Line0; line[1] = dev->Line1; line[2] = dev->Line2;
    UnpackRow(raw, line[0]);
    for (y = 0; y < MOJ_H; y++) {
        UINT16 *cur = line[y % 3U];
        UINT16 *prev;
        UINT16 *next;
        UINT8 *yrow = dst + (SIZE_T)y * MOJ_W;
        UINT8 *uvrow = uvbase + (SIZE_T)(y >> 1) * MOJ_W;
        BOOLEAN even = ((y & 1U) == 0U);
        if (y + 1U < MOJ_H)
            UnpackRow(raw + (SIZE_T)(y + 1U) * MOJ_STRIDE, line[(y + 1U) % 3U]);
        prev = (y == 0U) ? cur : line[(y - 1U) % 3U];
        next = (y + 1U < MOJ_H) ? line[(y + 1U) % 3U] : cur;
        if (even) {
            for (x = 0; x < MOJ_W; x += 2U) {
                UINT32 xl = (x > 0U) ? (x - 1U) : 0U;
                UINT32 xr = (x + 2U < MOJ_W) ? (x + 2U) : (MOJ_W - 1U);
                UINT32 p0 = cur[x], p1 = cur[x + 1U];
                UINT32 b0 = p0;
                UINT32 g0 = (cur[xl] + p1 + prev[x] + next[x]) >> 2;
                UINT32 r0 = (prev[xl] + prev[x + 1U] + next[xl] + next[x + 1U]) >> 2;
                UINT32 g1 = p1;
                UINT32 b1 = (p0 + cur[xr]) >> 1;
                UINT32 r1 = (prev[x + 1U] + next[x + 1U]) >> 1;
                UINT8 Y0, U0, V0, Y1, U1, V1;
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
                UINT32 xl = (x > 0U) ? (x - 1U) : 0U;
                UINT32 xr = (x + 2U < MOJ_W) ? (x + 2U) : (MOJ_W - 1U);
                UINT32 p0 = cur[x], p1 = cur[x + 1U];
                UINT32 g0 = p0;
                UINT32 r0 = (cur[xl] + p1) >> 1;
                UINT32 b0 = (prev[x] + next[x]) >> 1;
                UINT32 r1 = p1;
                UINT32 g1 = (p0 + cur[xr] + prev[x + 1U] + next[x + 1U]) >> 2;
                UINT32 b1 = (prev[x] + prev[xr] + next[x] + next[xr]) >> 2;
                UINT8 Y0, U0, V0, Y1, U1, V1;
                RgbToYuv(dev->LutR[r0], dev->LutG[g0], dev->LutB[b0], &Y0, &U0, &V0);
                RgbToYuv(dev->LutR[r1], dev->LutG[g1], dev->LutB[b1], &Y1, &U1, &V1);
                yrow[x] = Y0;
                yrow[x + 1U] = Y1;
                sumY += (UINT32)Y0 + Y1;
            }
        }
    }
    RotateNv12_180(dst);
    *outAvgY = (UINT32)(sumY / ((UINT64)MOJ_W * MOJ_H));
}

/* Sensor is mounted 180 degrees rotated relative to the device. */
static VOID RotateNv12_180(UINT8 *buf)
{
    UINT32 y, x;
    UINT8 *uv = buf + (SIZE_T)MOJ_W * MOJ_H;
    for (y = 0; y < MOJ_H / 2U; y++) {
        UINT8 *a = buf + (SIZE_T)y * MOJ_W;
        UINT8 *b = buf + (SIZE_T)(MOJ_H - 1U - y) * MOJ_W;
        for (x = 0; x < MOJ_W; x++) {
            UINT8 t = a[x];
            a[x] = b[MOJ_W - 1U - x];
            b[MOJ_W - 1U - x] = t;
        }
    }
    for (y = 0; y < MOJ_H / 4U; y++) {
        UINT8 *a = uv + (SIZE_T)y * MOJ_W;
        UINT8 *b = uv + (SIZE_T)(MOJ_H / 2U - 1U - y) * MOJ_W;
        for (x = 0; x < MOJ_W; x += 2U) {
            UINT8 u = a[x], v = a[x + 1U];
            a[x] = b[MOJ_W - 2U - x];
            a[x + 1U] = b[MOJ_W - 1U - x];
            b[MOJ_W - 2U - x] = u;
            b[MOJ_W - 1U - x] = v;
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
            UINT32 pa = dev->RawPhys.LowPart + next * CAM2_BUF_STRIDE;
            UINT32 avg = 0;
            BOOLEAN convert = FALSE;
            WrReg(dev->Csid, 0xACU, 0x00010000U);
            dev->DoneSlot = (done + 1U) % CAM2_SLOT_COUNT;
            WrReg(dev->Vfe, 0x2404U, pa >> 8);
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
                if (dev->RawMdl) KeFlushIoBuffers(dev->RawMdl, TRUE, TRUE);
                c0 = KeQueryPerformanceCounter(&freq);
                ConvertRawToNv12(dev,
                    (const volatile UINT8 *)dev->RawVa + (SIZE_T)done * CAM2_BUF_STRIDE,
                    (UINT8 *)dev->StagingVa, &avg);
                c1 = KeQueryPerformanceCounter(NULL);
                if (freq.QuadPart > 0)
                    convUs = (UINT32)(((c1.QuadPart - c0.QuadPart) * 1000000LL) / freq.QuadPart);
                KeWaitForSingleObject(&dev->StagingLock, Executive, KernelMode, FALSE, NULL);
                if (!dev->StagingValid) {
                    dev->StagingValid = TRUE;
                    dev->FramesConverted++;
                    dev->LastAvgY = avg;
                    dev->LastConvUs = convUs;
                    dev->FrameSeq++;
                    published = TRUE;
                } else {
                    dev->FramesDropped++;
                }
                KeReleaseMutex(&dev->StagingLock, FALSE);
                if (published) {
                    CamAdjustExposure(dev, avg);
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

static VOID CamStopThread(CAM_DEVICE *dev)
{
    if (!dev->ThreadObj) return;
    InterlockedExchange(&dev->StopThread, 1);
    KeSetEvent(&dev->ThreadStopEvent, IO_NO_INCREMENT, FALSE);
    KeWaitForSingleObject(dev->ThreadObj, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(dev->ThreadObj);
    dev->ThreadObj = NULL;
    InterlockedExchange(&dev->StopThread, 0);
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
    if (dev->Phy) { MmUnmapIoSpace((PVOID)dev->Phy, CSIPHY5_SIZE); dev->Phy = NULL; }
    if (dev->Csid) { MmUnmapIoSpace((PVOID)dev->Csid, CSID0_SIZE); dev->Csid = NULL; }
    if (dev->Vfe) { MmUnmapIoSpace((PVOID)dev->Vfe, VFE0_SIZE); dev->Vfe = NULL; }
    if (dev->RawMdl) { IoFreeMdl(dev->RawMdl); dev->RawMdl = NULL; }
    if (dev->RawVa) { MmFreeContiguousMemory(dev->RawVa); dev->RawVa = NULL; }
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
    CamStopThread(dev);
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
            CamStopThread(dev);
            if (dev->HwReady) CamHwStop(dev);
            CamClearStaging(dev);
            RegD(L"CamStop", 1);
            dev->ActivePin = NULL;
            if (p->Clock) { p->Clock->lpVtbl->Release(p->Clock); p->Clock = NULL; }
        }
        break;
    case KSSTATE_ACQUIRE:
        if (FromState == KSSTATE_STOP) {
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
    dev->Exposure = 0x4B0U;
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
    CamStopThread(dev);
    if (dev->HwReady) CamHwStop(dev);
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
