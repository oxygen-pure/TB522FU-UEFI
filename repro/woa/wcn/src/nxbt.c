// nxbt.sys - NX789J Bluetooth (Peach / WCN7881-class BT over QUP2 SE6 UART) for Windows on ARM64.
//
// Root-enumerated KMDF bus driver:
//   * brings up GCC clocks (QUPv3 wrap2 + S6), the QUP2 interconnect BCM, TLMM pins gpio24-27 (qup2_se6)
//   * drives the GENI UART in FIFO mode by polling (no interrupt)
//   * runs the Qualcomm BT bring-up (EDL version, baud switch, rampatch TLV, board id, NVM, reset, BD address)
//   * enumerates one child with hardware id MS_BTHX_BTHMINI so the inbox bthmini.sys / BthPort stack loads
//     on it and talks HCI through IOCTL_BTHX_* (bthxddi.h)
// Registry: HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters
//   Mode 0 = off, 1 = read-only probe, 2 = UART bring-up + EDL version test, 3 = full Bluetooth
//   FwDir (REG_SZ, default \??\C:\peach-stage1\bt\), BdAddr (REG_BINARY 6, MSB first), Baud (index, default 0x11)
// BT_EN (PM8550VE GPIO3) is raised by nxkeys.sys; this driver never writes the PMIC.
// References: Linux drivers/bluetooth/btqca.c + hci_qca.c, drivers/tty/serial/qcom_geni_serial.c,
// drivers/soc/qcom/qcom-geni-se.c, drivers/clk/qcom/gcc-sm8750.c, pinctrl-sm8750.c (register/protocol facts only).

#include <ntddk.h>
#include <wdf.h>
#include <bthxddi.h>
#include <ntstrsafe.h>

DRIVER_INITIALIZE DriverEntry;

#define PARAMS L"nxbt\\Parameters"

// ---------------------------------------------------------------- hardware
#define GCC_PA          0x00100000ULL
#define GCC_SIZE        0x00060000UL
#define GCC_VOTE        0x52010UL          // APCS clock branch enable vote 2 (wrap2)
#define GCC_VOTE_BITS   ((1UL << 0) | (1UL << 1) | (1UL << 2) | (1UL << 3) | (1UL << 10)) // core, s_ahb, m_ahb, core2x, s6
#define GCC_S6_CBCR     0x1E76CUL
#define GCC_S6_RCG      0x1E77CUL          // CMD; CFG +4, M +8, N +0xC, D +0x10
#define GCC_W2_CORE     0x232A0UL
#define GCC_W2_CORE2X   0x232B4UL
#define GCC_W2_MAHB     0x23298UL
#define GCC_W2_SAHB     0x2329CUL

#define TLMM_PA         0x0F112000ULL      // gpio18 .. gpio27
#define TLMM_SIZE       0x0000A000UL
#define TLMM_GPIO(n)    (((n) - 18UL) * 0x1000UL)

#define SE_PA           0x00898000ULL      // QUP2 SE6 (uart14)
#define SE_SIZE         0x00004000UL
#define QUP2_PA         0x008C0000ULL      // QUPv3 wrapper 2 common
#define QUP2_SIZE       0x00001000UL

#define CMD_DB_PA       0x81C60000ULL
#define CMD_DB_SIZE     0x00040000UL
#define RSC_PA          0x16520000ULL
#define RSC_SIZE        0x00002000UL
#define TCS0            0x0D00UL

// GENI / UART registers
#define GENI_FORCE_DEFAULT_REG  0x20
#define GENI_OUTPUT_CTRL        0x24
#define SE_GENI_CGC_CTRL        0x28
#define SE_GENI_STATUS          0x40
#define GENI_SER_M_CLK_CFG      0x48
#define GENI_SER_S_CLK_CFG      0x4C
#define GENI_IF_DISABLE_RO      0x64
#define GENI_FW_REVISION_RO     0x68
#define SE_GENI_CLK_SEL         0x7C
#define SE_UART_LOOPBACK_CFG    0x22C
#define SE_GENI_DMA_MODE_EN     0x258
#define SE_UART_TX_TRANS_CFG    0x25C
#define SE_GENI_TX_PACKING_CFG0 0x260
#define SE_GENI_TX_PACKING_CFG1 0x264
#define SE_UART_TX_WORD_LEN     0x268
#define SE_UART_TX_STOP_BIT_LEN 0x26C
#define SE_UART_TX_TRANS_LEN    0x270
#define SE_UART_RX_TRANS_CFG    0x280
#define SE_GENI_RX_PACKING_CFG0 0x284
#define SE_GENI_RX_PACKING_CFG1 0x288
#define SE_UART_RX_WORD_LEN     0x28C
#define SE_UART_RX_STALE_CNT    0x294
#define SE_UART_TX_PARITY_CFG   0x2A4
#define SE_UART_RX_PARITY_CFG   0x2A8
#define SE_UART_MANUAL_RFR      0x2AC
#define SE_GENI_M_CMD0          0x600
#define SE_GENI_M_CMD_CTRL_REG  0x604
#define SE_GENI_M_IRQ_STATUS    0x610
#define SE_GENI_M_IRQ_EN        0x614
#define SE_GENI_M_IRQ_CLEAR     0x618
#define SE_GENI_S_CMD0          0x630
#define SE_GENI_S_CMD_CTRL_REG  0x634
#define SE_GENI_S_IRQ_STATUS    0x640
#define SE_GENI_S_IRQ_EN        0x644
#define SE_GENI_S_IRQ_CLEAR     0x648
#define SE_GENI_TX_FIFOn        0x700
#define SE_GENI_RX_FIFOn        0x780
#define SE_GENI_TX_FIFO_STATUS  0x800
#define SE_GENI_RX_FIFO_STATUS  0x804
#define SE_GENI_TX_WATERMARK    0x80C
#define SE_GENI_RX_WATERMARK    0x810
#define SE_GENI_RX_RFR_WATERMARK 0x814
#define SE_DMA_TX_IRQ_CLR       0xC44
#define SE_DMA_RX_IRQ_CLR       0xD44
#define SE_GSI_EVENT_EN         0xE18
#define SE_IRQ_EN               0xE1C
#define SE_HW_PARAM_0           0xE24
#define SE_HW_PARAM_1           0xE28
#define SE_DMA_GENERAL_CFG      0xE30

#define HCI_EVT_PKT   0x04
#define HCI_ACL_PKT   0x02
#define HCI_CMD_PKT   0x01
#define HCI_SCO_PKT   0x03

#define PKT_MAX       1100
#define RING_SLOTS    96

typedef struct _PKT {
    ULONG Len;
    UCHAR Type;
    UCHAR Data[PKT_MAX];
} PKT;

typedef struct _NXBT {
    WDFDEVICE Device;
    ULONG Mode;
    volatile UCHAR *Gcc, *Tlmm, *Se, *Qup;
    ULONG Sampling, TxDepth, RxDepth, Baud, ClkHz;
    PETHREAD Thread;
    volatile LONG Stop;
    FAST_MUTEX TxLock;
    // RX parser
    UCHAR PState, PType;
    ULONG PNeed, PHave, PHdr;
    UCHAR PBuf[PKT_MAX + 8];
    // setup-time event queue (worker only)
    PKT SetupEvt[8];
    ULONG SetupHead, SetupTail;
    BOOLEAN Transport;
    // transport rings
    KSPIN_LOCK Lock;
    PKT *Ring;
    ULONG RHead, RTail, RCount;
    WDFQUEUE EvtQueue, AclQueue;
    // stats
    ULONG RxBytes, TxBytes, RxPkts, Dropped, Overruns, Stray;
    ULONG EvtDelivered, AclDelivered, Writes, Reads, BadIoctl, EvtLogN, PatchVer, TxTimeouts, CtsDeassert, CtsAssert;
    UCHAR StrayBuf[48];
    LONGLONG TxTimeout100ns;
    // child I/O trace: {Major<<24|n, Code, InLen, OutLen} and PnP minor codes
    ULONG IoLog[24][4];
    volatile LONG IoLogN, IoTotal;
    UCHAR PnpLog[48];
    volatile LONG PnpLogN;
    UCHAR QiLog[8][20];   // GUID + Size(2) + Version(2)
    volatile LONG QiLogN;
    volatile LONG WStep, Ticks, ChildD0, ChildD0Exit, ThreadStuck;
    volatile LONG TimerOn, PollFast;
    WDFTIMER Timer;
} NXBT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXBT, GetBt)

typedef struct _PDO_CTX { NXBT *Bt; } PDO_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(PDO_CTX, GetPdo)

typedef struct _CHILD_DESC {
    WDF_CHILD_IDENTIFICATION_DESCRIPTION_HEADER Header;
    ULONG Id;
} CHILD_DESC;

static NXBT *gBt;

// ---------------------------------------------------------------------------
// Lenovo Tab Pen Pro 2 discovery/ATT shim (registry-gated: PenShim=1 + PenLo/PenHi)
//
// The pen only advertises with BLE extended advertising, while Windows' Bluetooth
// stack on this transport reports IsExtendedAdvertisingSupported=false and never
// enables extended scanning. It also issues legacy LE scan/advertising commands
// that make this controller reject later extended commands with Command Disallowed.
// While the shim is enabled (and a pen address has been provisioned), nxbt:
//   * shadows legacy LE scan/advertising commands with synthetic completions;
//   * injects a synthetic legacy ADV_IND for the pen while Windows scans;
//   * translates LE Create Connection for the pen into LE Extended Create Connection;
//   * keeps ATT MTU at 23 and pads the pen's HID Report Map to byte alignment in
//     ATT responses so Windows' HID over GATT driver accepts it.
// No device address is compiled in; PenLo/PenHi (or PenAddr, 6 bytes HCI order)
// are provisioned per device in HKLM\SYSTEM\CurrentControlSet\Services\nxbt\Parameters.
static volatile LONG g_ScanOn, g_PenAddrState, g_AdvInjected, g_ConnRewrite, g_PenShim;
static UCHAR g_PenAddr[6];
static LARGE_INTEGER g_LastAdvTime, g_LastPenProbe;
static volatile LONG g_RepMapPatched, g_MtuPatched;

// ---------------------------------------------------------------- registry helpers
static VOID RegDw(PCWSTR Name, ULONG v)
{
    (void)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, Name, REG_DWORD, &v, sizeof(v));
}
static VOID RegBin(PCWSTR Name, const VOID *p, ULONG n)
{
    (void)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, Name, REG_BINARY, (PVOID)p, n);
}
static VOID RegSz(PCWSTR Name, PCWSTR s)
{
    (void)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, Name, REG_SZ, (PVOID)s,
                                (ULONG)((wcslen(s) + 1) * sizeof(WCHAR)));
}
static LARGE_INTEGER g_PhaseStart;
static VOID Phase(PCWSTR s)
{
    LARGE_INTEGER now;
    RegSz(L"Phase", s);
    KeQuerySystemTimePrecise(&now);
    if (g_PhaseStart.QuadPart)
        RegDw(L"PhaseMs", (ULONG)((now.QuadPart - g_PhaseStart.QuadPart) / 10000LL));
}

static NTSTATUS QueryCb(PWSTR ValueName, ULONG ValueType, PVOID ValueData, ULONG ValueLength, PVOID Context, PVOID EntryContext)
{
    UNREFERENCED_PARAMETER(ValueName); UNREFERENCED_PARAMETER(Context);
    struct { ULONG Type; PVOID Buf; ULONG Max; ULONG *Got; } *q = EntryContext;
    if (ValueType != q->Type) return STATUS_SUCCESS;
    ULONG n = ValueLength < q->Max ? ValueLength : q->Max;
    RtlCopyMemory(q->Buf, ValueData, n);
    if (q->Got) *q->Got = n;
    return STATUS_SUCCESS;
}
static ULONG RegRaw(PCWSTR Name, ULONG Type, PVOID Buf, ULONG Max)
{
    RTL_QUERY_REGISTRY_TABLE t[2];
    ULONG got = 0;
    struct { ULONG Type; PVOID Buf; ULONG Max; ULONG *Got; } q = { Type, Buf, Max, &got };
    RtlZeroMemory(t, sizeof(t));
    t[0].QueryRoutine = QueryCb;
    t[0].Name = (PWSTR)Name;
    t[0].EntryContext = &q;
    (void)RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, PARAMS, t, NULL, NULL);
    return got;
}
static ULONG RegRd(PCWSTR Name, ULONG Def)
{
    ULONG v = Def;
    if (RegRaw(Name, REG_DWORD, &v, sizeof(v)) != sizeof(v)) v = Def;
    return v;
}

static VOID BtPowerCycle(void);
static VOID PmicDump(void);
static VOID CmdDbDump(void);
static VOID SleepMs(ULONG ms)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)ms * 10000LL;
    (void)KeDelayExecutionThread(KernelMode, FALSE, &d);
}

// ---------------------------------------------------------------- MMIO
static ULONG Rd(volatile UCHAR *b, ULONG o) { return *(volatile ULONG *)(b + o); }
static VOID Wr(volatile UCHAR *b, ULONG o, ULONG v) { *(volatile ULONG *)(b + o) = v; KeMemoryBarrier(); }

static volatile UCHAR *MapIo(ULONGLONG pa, ULONG size)
{
    PHYSICAL_ADDRESS p;
    p.QuadPart = (LONGLONG)pa;
    return MmMapIoSpaceEx(p, size, PAGE_READWRITE | PAGE_NOCACHE);
}

static VOID UnmapAll(NXBT *b)
{
    if (b->Gcc) { MmUnmapIoSpace((PVOID)b->Gcc, GCC_SIZE); b->Gcc = NULL; }
    if (b->Tlmm) { MmUnmapIoSpace((PVOID)b->Tlmm, TLMM_SIZE); b->Tlmm = NULL; }
    if (b->Se) { MmUnmapIoSpace((PVOID)b->Se, SE_SIZE); b->Se = NULL; }
    if (b->Qup) { MmUnmapIoSpace((PVOID)b->Qup, QUP2_SIZE); b->Qup = NULL; }
}

// ---------------------------------------------------------------- RPMh BCM vote (QUP2 interconnect)
static ULONG CmdDb(const CHAR *Name)
{
    PHYSICAL_ADDRESS pa;
    const UCHAR *db;
    UCHAR target[8] = { 0 };
    ULONG i, addr = 0;
    for (i = 0; i < 8 && Name[i]; i++) target[i] = (UCHAR)Name[i];
    pa.QuadPart = CMD_DB_PA;
    db = MmMapIoSpaceEx(pa, CMD_DB_SIZE, PAGE_READONLY);
    if (!db) return 0;
    for (i = 0; i + 20 <= CMD_DB_SIZE; i += 4)
        if (RtlCompareMemory(db + i, target, 8) == 8) { RtlCopyMemory(&addr, db + i + 16, 4); break; }
    MmUnmapIoSpace((PVOID)db, CMD_DB_SIZE);
    return addr;
}

static BOOLEAN RpmhWrite(volatile UCHAR *rsc, ULONG Addr, ULONG Data)
{
    ULONG i, st = 0;
    Wr(rsc, TCS0 + 0x2C, 0);
    Wr(rsc, TCS0 + 0x08, 1);
    Wr(rsc, TCS0 + 0x34, 8UL | (1UL << 8) | (1UL << 16));
    Wr(rsc, TCS0 + 0x38, Addr);
    Wr(rsc, TCS0 + 0x3C, Data);
    Wr(rsc, TCS0 + 0x2C, 1);
    Wr(rsc, TCS0 + 0x24, 0);
    Wr(rsc, TCS0 + 0x24, 1UL << 16);
    Wr(rsc, TCS0 + 0x24, (1UL << 16) | (1UL << 24));
    for (i = 0; i < 200; i++) {
        st = Rd(rsc, TCS0 + 0x40);
        if (st & 0x10000UL) break;
        KeStallExecutionProcessor(20);
    }
    Wr(rsc, TCS0 + 0x24, 1UL << 16);
    Wr(rsc, TCS0 + 0x24, 0);
    Wr(rsc, TCS0 + 0x2C, 0);
    Wr(rsc, TCS0 + 0x08, 1);
    return (st & 0x10000UL) != 0;
}

static ULONG VoteQup2Bcms(void)
{
    static const struct { const CHAR *Name; ULONG Vote; } bcm[] = {
        { "QUP2", 0x60040010UL }, { "CN1", 0x60040010UL }, { "SN2", 0x60040010UL }, { "SH0", 0x60040010UL },
        { "MC0", 0x60040010UL }, { "CN0", 0x60000001UL }, { "SH1", 0x60000001UL }, { "ACV", 0x60000001UL },
    };
    volatile UCHAR *rsc = MapIo(RSC_PA, RSC_SIZE);
    ULONG i, fail = 0;
    if (!rsc) return 0xFFFF;
    for (i = 0; i < ARRAYSIZE(bcm); i++) {
        ULONG a = CmdDb(bcm[i].Name);
        if (!a || !RpmhWrite(rsc, a, bcm[i].Vote)) fail |= 1UL << i;
        if (i == 0) RegDw(L"BcmQup2Addr", a);
    }
    MmUnmapIoSpace((PVOID)rsc, RSC_SIZE);
    RegDw(L"BcmFailMask", fail);
    return fail;
}

// ---------------------------------------------------------------- clocks / pins
// SE clock: GPLL0_OUT_EVEN (src 6) with M/N, or TCXO.  7.3728 MHz = 384/15625, 51.2 MHz = 64/375.
static BOOLEAN SetSeClock(NXBT *b, ULONG Hz)
{
    ULONG m, n, cfg, i;
    volatile UCHAR *g = b->Gcc;
    // GPLL0_OUT_EVEN = 300 MHz; Hz = 300 MHz * m / n
    if (Hz == 7372800) { m = 384; n = 15625; }
    else if (Hz == 14745600) { m = 768; n = 15625; }
    else if (Hz == 32000000) { m = 8; n = 75; }
    else if (Hz == 48000000) { m = 4; n = 25; }
    else if (Hz == 51200000) { m = 64; n = 375; }
    else if (Hz == 64000000) { m = 16; n = 75; }
    else if (Hz == 128000000) { m = 32; n = 75; }
    else return FALSE;
    Wr(g, GCC_S6_RCG + 0x8, m);
    Wr(g, GCC_S6_RCG + 0xC, ~(n - m) & 0xFFFFUL);
    Wr(g, GCC_S6_RCG + 0x10, ~n & 0xFFFFUL);
    cfg = Rd(g, GCC_S6_RCG + 0x4);
    cfg &= ~((0x1FUL) | (0x7UL << 8) | (0x3UL << 12));
    cfg |= 1UL | (6UL << 8) | (2UL << 12);   // pre-div 1, GPLL0_OUT_EVEN, dual-edge M/N
    Wr(g, GCC_S6_RCG + 0x4, cfg);
    Wr(g, GCC_S6_RCG, Rd(g, GCC_S6_RCG) | 1UL);  // CMD_UPDATE
    for (i = 0; i < 500 && (Rd(g, GCC_S6_RCG) & 1UL); i++) KeStallExecutionProcessor(10);
    b->ClkHz = Hz;
    return (Rd(g, GCC_S6_RCG) & 1UL) == 0;
}

static BOOLEAN ClocksOn(NXBT *b)
{
    volatile UCHAR *g = b->Gcc;
    ULONG i;
    Wr(g, GCC_VOTE, Rd(g, GCC_VOTE) | GCC_VOTE_BITS);
    for (i = 0; i < 1000; i++) {
        if (!(Rd(g, GCC_W2_SAHB) & 0x80000000UL) && !(Rd(g, GCC_W2_MAHB) & 0x80000000UL) &&
            !(Rd(g, GCC_W2_CORE) & 0x80000000UL))
            break;
        KeStallExecutionProcessor(10);
    }
    RegDw(L"ClkSahb", Rd(g, GCC_W2_SAHB));
    RegDw(L"ClkMahb", Rd(g, GCC_W2_MAHB));
    RegDw(L"ClkCore", Rd(g, GCC_W2_CORE));
    RegDw(L"ClkCore2x", Rd(g, GCC_W2_CORE2X));
    if (!SetSeClock(b, 7372800)) { RegDw(L"ClkRcgStuck", Rd(g, GCC_S6_RCG)); return FALSE; }
    for (i = 0; i < 1000 && (Rd(g, GCC_S6_CBCR) & 0x80000000UL); i++) KeStallExecutionProcessor(10);
    RegDw(L"ClkS6", Rd(g, GCC_S6_CBCR));
    RegDw(L"ClkS6Rcg", Rd(g, GCC_S6_RCG));
    RegDw(L"ClkS6Cfg", Rd(g, GCC_S6_RCG + 4));
    return !(Rd(g, GCC_S6_CBCR) & 0x80000000UL) && !(Rd(g, GCC_W2_SAHB) & 0x80000000UL);
}

static VOID PinsOn(NXBT *b)
{
    // func 1 = qup2_se6. Drive [8:6]: 3 = 8 mA on outputs (3.2 Mbaud edges); pull [1:0]: 0 none, 1 down, 3 up
    ULONG drv = (ULONG)RegRd(L"PinDrive", 3) & 7;
    Wr(b->Tlmm, TLMM_GPIO(24), (1UL << 2) | 0);                 // CTS in, bus-hold none
    Wr(b->Tlmm, TLMM_GPIO(25), (1UL << 2) | (drv << 6) | 1);    // RTS out, pull-down
    Wr(b->Tlmm, TLMM_GPIO(26), (1UL << 2) | (drv << 6) | 3);    // TX out, pull-up
    Wr(b->Tlmm, TLMM_GPIO(27), (1UL << 2) | 3);                 // RX in, pull-up
    RegDw(L"PinCfg26", Rd(b->Tlmm, TLMM_GPIO(26)));
}

// ---------------------------------------------------------------- GENI UART
static VOID UartSetBaud(NXBT *b, ULONG Baud)
{
    ULONG div = (b->ClkHz + Baud * b->Sampling - 1) / (Baud * b->Sampling);
    ULONG v = 1UL | (div << 4);
    Wr(b->Se, GENI_SER_M_CLK_CFG, v);
    Wr(b->Se, GENI_SER_S_CLK_CFG, v);
    Wr(b->Se, SE_GENI_CLK_SEL, 0);
    b->Baud = Baud;
    RegDw(L"UartDiv", div);
}

static VOID UartStopRx(NXBT *b)
{
    ULONG i;
    if (!(Rd(b->Se, SE_GENI_STATUS) & (1UL << 12))) return;
    Wr(b->Se, SE_GENI_S_CMD_CTRL_REG, 1UL << 2);   // cancel
    for (i = 0; i < 1000 && (Rd(b->Se, SE_GENI_STATUS) & (1UL << 12)); i++) KeStallExecutionProcessor(10);
    if (Rd(b->Se, SE_GENI_STATUS) & (1UL << 12)) {
        Wr(b->Se, SE_GENI_S_CMD_CTRL_REG, 1UL << 1);  // abort
        for (i = 0; i < 1000 && (Rd(b->Se, SE_GENI_STATUS) & (1UL << 12)); i++) KeStallExecutionProcessor(10);
    }
    Wr(b->Se, SE_GENI_S_IRQ_CLEAR, 0xFFFFFFFFUL);
}

static VOID UartStartRx(NXBT *b)
{
    Wr(b->Se, SE_GENI_S_CMD0, 1UL << 27);   // UART_START_READ
}

static BOOLEAN UartInit(NXBT *b)
{
    volatile UCHAR *s = b->Se;
    ULONG fw = Rd(s, GENI_FW_REVISION_RO), ifd = Rd(s, GENI_IF_DISABLE_RO), ver, p0, p1;
    RegDw(L"SeFwRev", fw);
    RegDw(L"SeIfDisable", ifd);
    ver = b->Qup ? Rd(b->Qup, 4) : 0;
    RegDw(L"QupHwVer", ver);
    b->Sampling = (ver >= 0x20050000UL) ? 16 : 32;
    if (((fw >> 8) & 0xFF) != 2) { Phase(L"se-not-uart-fw"); return FALSE; }
    if (ifd & 1) { Phase(L"se-fifo-if-disabled"); return FALSE; }
    p0 = Rd(s, SE_HW_PARAM_0); p1 = Rd(s, SE_HW_PARAM_1);
    b->TxDepth = (p0 >> 16) & 0x3F; if (!b->TxDepth) b->TxDepth = 16;
    b->RxDepth = (p1 >> 16) & 0x3F; if (!b->RxDepth) b->RxDepth = 16;
    RegDw(L"SeHwParam0", p0);
    RegDw(L"SeHwParam1", p1);

    UartStopRx(b);
    // a TX left pending by an earlier instance (e.g. blocked by the chip's CTS) wedges every later UartTx
    if (Rd(s, SE_GENI_STATUS) & 1UL) {
        ULONG i;
        RegDw(L"UartInitMActive", Rd(s, SE_GENI_STATUS));
        Wr(s, SE_GENI_M_CMD_CTRL_REG, 1UL << 2);   // cancel
        for (i = 0; i < 1000 && (Rd(s, SE_GENI_STATUS) & 1UL); i++) KeStallExecutionProcessor(10);
        if (Rd(s, SE_GENI_STATUS) & 1UL) {
            Wr(s, SE_GENI_M_CMD_CTRL_REG, 1UL << 1);   // abort
            for (i = 0; i < 1000 && (Rd(s, SE_GENI_STATUS) & 1UL); i++) KeStallExecutionProcessor(10);
        }
        Wr(s, SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFUL);
        RegDw(L"UartInitMAfter", Rd(s, SE_GENI_STATUS));
    }
    // io init
    Wr(s, SE_GENI_CGC_CTRL, Rd(s, SE_GENI_CGC_CTRL) | 0x7FUL);
    Wr(s, SE_DMA_GENERAL_CFG, Rd(s, SE_DMA_GENERAL_CFG) | 0xFUL);
    Wr(s, GENI_OUTPUT_CTRL, 0x7FUL);
    Wr(s, GENI_FORCE_DEFAULT_REG, 1UL);
    // packing: 8 bits/char, 4 chars per FIFO word, LSB first, TX and RX
    Wr(s, SE_GENI_TX_PACKING_CFG0, 0x4380EUL);
    Wr(s, SE_GENI_TX_PACKING_CFG1, 0xC3E0EUL);
    Wr(s, SE_GENI_RX_PACKING_CFG0, 0x4380EUL);
    Wr(s, SE_GENI_RX_PACKING_CFG1, 0xC3E0EUL);
    // irq clear + mode
    Wr(s, SE_GSI_EVENT_EN, 0);
    Wr(s, SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFUL);
    Wr(s, SE_GENI_S_IRQ_CLEAR, 0xFFFFFFFFUL);
    Wr(s, SE_DMA_TX_IRQ_CLR, 0xFFFFFFFFUL);
    Wr(s, SE_DMA_RX_IRQ_CLR, 0xFFFFFFFFUL);
    Wr(s, SE_IRQ_EN, 0xFFFFFFFFUL);
    Wr(s, SE_GENI_DMA_MODE_EN, Rd(s, SE_GENI_DMA_MODE_EN) & ~1UL);
    Wr(s, SE_GENI_RX_WATERMARK, 2);
    Wr(s, SE_GENI_RX_RFR_WATERMARK, b->RxDepth - 2);
    Wr(s, SE_GENI_M_IRQ_EN, Rd(s, SE_GENI_M_IRQ_EN) | 0x33C0007FUL);
    Wr(s, SE_GENI_S_IRQ_EN, Rd(s, SE_GENI_S_IRQ_EN) | 0x0F003E3FUL);
    // 8N1, HW flow control (CTS honoured, RFR automatic)
    Wr(s, SE_UART_LOOPBACK_CFG, 0);
    Wr(s, SE_UART_TX_TRANS_CFG, 0);
    Wr(s, SE_UART_TX_PARITY_CFG, 0);
    Wr(s, SE_UART_RX_TRANS_CFG, 0);
    Wr(s, SE_UART_RX_PARITY_CFG, 0);
    Wr(s, SE_UART_TX_WORD_LEN, 8);
    Wr(s, SE_UART_RX_WORD_LEN, 8);
    Wr(s, SE_UART_TX_STOP_BIT_LEN, 0);
    Wr(s, SE_UART_RX_STALE_CNT, 10 * 16);
    Wr(s, SE_UART_MANUAL_RFR, 0);
    UartSetBaud(b, 115200);
    UartStartRx(b);
    RegDw(L"SeStatus", Rd(s, SE_GENI_STATUS));
    return TRUE;
}

// Blocking FIFO transmit. Caller holds TxLock (or is the only user).
static VOID UartAbortTx(NXBT *b)
{
    volatile UCHAR *s = b->Se;
    ULONG i;
    Wr(s, SE_GENI_M_CMD_CTRL_REG, 1UL << 2);   // cancel
    for (i = 0; i < 1000 && (Rd(s, SE_GENI_STATUS) & 1UL); i++) KeStallExecutionProcessor(10);
    if (Rd(s, SE_GENI_STATUS) & 1UL) {
        Wr(s, SE_GENI_M_CMD_CTRL_REG, 1UL << 1);   // abort
        for (i = 0; i < 1000 && (Rd(s, SE_GENI_STATUS) & 1UL); i++) KeStallExecutionProcessor(10);
    }
    Wr(s, SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFUL);
}

static BOOLEAN UartTx(NXBT *b, const UCHAR *p, ULONG n)
{
    volatile UCHAR *s = b->Se;
    ULONG off = 0, i;
    LARGE_INTEGER t0, t;
    if (!n) return TRUE;
    for (i = 0; i < 100000 && (Rd(s, SE_GENI_STATUS) & 1UL); i++) KeStallExecutionProcessor(10);
    Wr(s, SE_GENI_M_IRQ_CLEAR, 1UL | (3UL << 22));
    Wr(s, SE_UART_TX_TRANS_LEN, n);
    Wr(s, SE_GENI_M_CMD0, 1UL << 27);    // UART_START_TX
    KeQuerySystemTimePrecise(&t0);
    while (off < n) {
        ULONG used = Rd(s, SE_GENI_TX_FIFO_STATUS) & 0x0FFFFFFFUL;
        while (used < b->TxDepth && off < n) {
            ULONG w = 0, k;
            for (k = 0; k < 4 && off + k < n; k++) w |= (ULONG)p[off + k] << (8 * k);
            Wr(s, SE_GENI_TX_FIFOn, w);
            off += k;
            used++;
        }
        if (off < n) {
            KeQuerySystemTimePrecise(&t);
            if (t.QuadPart - t0.QuadPart > 20000000LL) { Phase(L"uart-tx-timeout"); UartAbortTx(b); return FALSE; }
            KeStallExecutionProcessor(20);
        }
    }
    for (;;) {
        if (Rd(s, SE_GENI_M_IRQ_STATUS) & 1UL) break;
        KeQuerySystemTimePrecise(&t);
        if (t.QuadPart - t0.QuadPart > (b->TxTimeout100ns ? b->TxTimeout100ns : 20000000LL)) {
            b->TxTimeouts++;
            RegDw(L"TxStuckMIrq", Rd(s, SE_GENI_M_IRQ_STATUS)); RegDw(L"TxTimeouts", b->TxTimeouts);
            {   // what holds TX: CTS pad level (gpio24, high = chip not ready), FIFO fill, geni status, RX side
                ULONG j, hi = 0;
                for (j = 0; j < 100; j++) { if (Rd(b->Tlmm, TLMM_GPIO(24) + 4) & 1) hi++; KeStallExecutionProcessor(100); }
                RegDw(L"TxStuckCtsHi", hi);
                RegDw(L"TxStuckFifo", Rd(s, SE_GENI_TX_FIFO_STATUS));
                RegDw(L"TxStuckGeni", Rd(s, SE_GENI_STATUS));
                RegDw(L"TxStuckLeft", n - off);
                RegDw(L"TxStuckRx", b->RxBytes);
                RegDw(L"TxStuckStray", b->Stray);
                if (b->Stray) RegBin(L"TxStuckStrayRaw", b->StrayBuf, b->Stray < sizeof(b->StrayBuf) ? b->Stray : sizeof(b->StrayBuf));
                RegDw(L"TxStuckCtsDe", b->CtsDeassert); RegDw(L"TxStuckCtsAs", b->CtsAssert);
            }
            UartAbortTx(b);
            return FALSE;
        }
        KeStallExecutionProcessor(20);
    }
    {   ULONG irq = Rd(s, SE_GENI_M_IRQ_STATUS);
        if (irq & (1UL << 22)) b->CtsDeassert++;
        if (irq & (1UL << 23)) b->CtsAssert++;
        Wr(s, SE_GENI_M_IRQ_CLEAR, 1UL | (3UL << 22));
    }
    b->TxBytes += n;
    return TRUE;
}

// Drain the RX FIFO into Buf; returns bytes read.
static ULONG UartRx(NXBT *b, UCHAR *Buf, ULONG Max)
{
    volatile UCHAR *s = b->Se;
    ULONG got = 0, irq = Rd(s, SE_GENI_S_IRQ_STATUS);
    if (irq) {
        Wr(s, SE_GENI_S_IRQ_CLEAR, irq);
        if (irq & (1UL << 25)) b->Overruns++;
    }
    for (;;) {
        ULONG st = Rd(s, SE_GENI_RX_FIFO_STATUS), wc = st & 0x1FFFFFFUL, i;
        if (!wc) break;
        // never pop more words than the buffer can hold: what stays in the FIFO is read next time
        // (popping and discarding lost bytes at 3.2 Mbaud and desynced the HCI parser)
        for (i = 0; i < wc && got + 4 <= Max; i++) {
            ULONG w = Rd(s, SE_GENI_RX_FIFOn), nb = 4, k;
            if (i == wc - 1 && (st & 0x80000000UL) && ((st >> 28) & 7)) nb = (st >> 28) & 7;
            for (k = 0; k < nb; k++) Buf[got++] = (UCHAR)(w >> (8 * k));
        }
        if (i < wc || got + 4 > Max) break;
    }
    b->RxBytes += got;
    return got;
}

// ---------------------------------------------------------------- HCI framing
static VOID Deliver(NXBT *b, UCHAR Type, const UCHAR *p, ULONG n);

static VOID ParseByte(NXBT *b, UCHAR c)
{
    switch (b->PState) {
    case 0:
        if (c == HCI_EVT_PKT) { b->PType = c; b->PHdr = 2; }
        else if (c == HCI_ACL_PKT) { b->PType = c; b->PHdr = 4; }
        else if (c == HCI_SCO_PKT) { b->PType = c; b->PHdr = 3; }
        else if (c == 0xFD) {
            UCHAR ack = 0xFC;
            if (!b->Transport) {
                (void)UartTx(b, &ack, 1);
            } else {
                ExAcquireFastMutex(&b->TxLock);
                (void)UartTx(b, &ack, 1);
                ExReleaseFastMutex(&b->TxLock);
            }
            RegDw(L"WakeIndAckHci", RegRd(L"WakeIndAckHci", 0) + 1);
            return;
        }
        else { if (b->Stray < sizeof(b->StrayBuf)) b->StrayBuf[b->Stray] = c; b->Stray++; return; }   // IBS bytes or noise
        b->PHave = 0; b->PState = 1;
        return;
    case 1:
        b->PBuf[b->PHave++] = c;
        if (b->PHave < b->PHdr) return;
        if (b->PType == HCI_EVT_PKT) b->PNeed = b->PBuf[1];
        else if (b->PType == HCI_ACL_PKT) b->PNeed = b->PBuf[2] | ((ULONG)b->PBuf[3] << 8);
        else b->PNeed = b->PBuf[2];
        if (b->PHdr + b->PNeed > PKT_MAX) { b->Dropped++; b->PState = 0; return; }
        if (!b->PNeed) { b->RxPkts++; Deliver(b, b->PType, b->PBuf, b->PHave); b->PState = 0; return; }
        b->PState = 2;
        return;
    default:
        b->PBuf[b->PHave++] = c;
        if (b->PHave < b->PHdr + b->PNeed) return;
        b->RxPkts++;
        Deliver(b, b->PType, b->PBuf, b->PHave);
        b->PState = 0;
        return;
    }
}

static VOID Pump(NXBT *b)
{
    UCHAR buf[512];
    ULONG n = UartRx(b, buf, sizeof(buf)), i;
    for (i = 0; i < n; i++) ParseByte(b, buf[i]);
}

// ---------------------------------------------------------------- transport delivery
static BOOLEAN CompleteRead(WDFREQUEST r, UCHAR Type, const UCHAR *p, ULONG n)
{
    PIRP irp = WdfRequestWdmGetIrp(r);
    PIO_STACK_LOCATION sl = IoGetCurrentIrpStackLocation(irp);
    ULONG outLen = sl->Parameters.DeviceIoControl.OutputBufferLength;
    PBTHX_HCI_READ_WRITE_CONTEXT ctx = (PBTHX_HCI_READ_WRITE_CONTEXT)irp->UserBuffer;
    ULONG need = (ULONG)FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + n;
    if (!ctx || outLen < need) { WdfRequestCompleteWithInformation(r, STATUS_BUFFER_TOO_SMALL, 0); return FALSE; }
    ctx->Type = Type;
    ctx->DataLen = n;
    RtlCopyMemory(ctx->Data, p, n);
    WdfRequestCompleteWithInformation(r, STATUS_SUCCESS, need);
    return TRUE;
}

static VOID TryDeliver(NXBT *b)
{
    for (;;) {
        KIRQL irql;
        WDFREQUEST r = NULL;
        PKT *pk;
        if (!b->EvtQueue || !b->AclQueue) return;
        KeAcquireSpinLock(&b->Lock, &irql);
        if (!b->RCount) { KeReleaseSpinLock(&b->Lock, irql); return; }
        pk = &b->Ring[b->RHead];
        if (!NT_SUCCESS(WdfIoQueueRetrieveNextRequest(pk->Type == HCI_EVT_PKT ? b->EvtQueue : b->AclQueue, &r)) || !r) {
            KeReleaseSpinLock(&b->Lock, irql);
            return;
        }
        b->RHead = (b->RHead + 1) % RING_SLOTS;
        b->RCount--;
        KeReleaseSpinLock(&b->Lock, irql);
        if (CompleteRead(r, pk->Type, pk->Data, pk->Len)) {
            if (pk->Type == HCI_EVT_PKT) b->EvtDelivered++; else b->AclDelivered++;
        }
    }
}

static VOID Deliver(NXBT *b, UCHAR Type, const UCHAR *p, ULONG n)
{
    if (!b->Transport) {
        // setup phase: keep events only
        if (Type == HCI_EVT_PKT && ((b->SetupTail + 1) % 8) != b->SetupHead) {
            PKT *k = &b->SetupEvt[b->SetupTail];
            k->Type = Type; k->Len = n; RtlCopyMemory(k->Data, p, n);
            b->SetupTail = (b->SetupTail + 1) % 8;
        }
        if (n > 2 && n <= 64) RegBin(L"LastSetupEvt", p, n);
        if (b->EvtLogN < 16) {
            WCHAR nm[16];
            (void)RtlStringCbPrintfW(nm, sizeof(nm), L"EvtLog%02lu", b->EvtLogN++);
            RegBin(nm, p, n > 32 ? 32 : n);
        }
        return;
    }
    if (Type == HCI_SCO_PKT) { b->Dropped++; return; }
    BOOLEAN patchRepMap = FALSE, patchMtu23 = FALSE;
    if (Type == HCI_ACL_PKT && n >= 9 && g_PenAddrState == 1 && g_PenShim) {
        ULONG l2 = p[4] | (p[5] << 8);
        USHORT cid = p[6] | (p[7] << 8);
        if (cid == 4 && l2 >= 1) {
            ULONG al = l2; if (al > n - 8) al = n - 8;
            UCHAR aop = p[8];
            if (aop == 0x03 && al >= 3) patchMtu23 = TRUE;
            // Pen HID Report Map ends with "... 0A 24 06 81 06 C0"; add 3 padding
            // bits (95 03 75 01 81 01) before the final End Collection so the
            // report (21 bits) is byte aligned (24 bits) as Windows requires.
            if ((aop == 0x0B || aop == 0x0D) && al >= 6 &&
                p[8 + al - 6] == 0x0A && p[8 + al - 5] == 0x24 &&
                p[8 + al - 4] == 0x06 && p[8 + al - 3] == 0x81 &&
                p[8 + al - 2] == 0x06 && p[8 + al - 1] == 0xC0) {
                patchRepMap = TRUE;
            }
        }
    }
    {
        KIRQL irql;
        KeAcquireSpinLock(&b->Lock, &irql);
        if (b->RCount == RING_SLOTS) { b->Dropped++; KeReleaseSpinLock(&b->Lock, irql); return; }
        PKT *k = &b->Ring[(b->RHead + b->RCount) % RING_SLOTS];
        k->Type = Type; k->Len = n; RtlCopyMemory(k->Data, p, n);
        if (patchMtu23 && k->Len >= 11 && g_PenShim) {
            k->Data[9] = 0x17; k->Data[10] = 0x00;
            InterlockedIncrement(&g_MtuPatched);
        }
        if (patchRepMap && n + 6 <= PKT_MAX) {
            ULONG nn = n + 6;
            UCHAR last = k->Data[n - 1];
            k->Data[n - 1] = 0x95; k->Data[n] = 0x03; k->Data[n + 1] = 0x75;
            k->Data[n + 2] = 0x01; k->Data[n + 3] = 0x81; k->Data[n + 4] = 0x01;
            k->Data[n + 5] = last;
            k->Len = nn;
            {
                USHORT acl = (USHORT)(nn - 4);
                k->Data[2] = (UCHAR)acl; k->Data[3] = (UCHAR)(acl >> 8);
                acl = (USHORT)(nn - 8);
                k->Data[4] = (UCHAR)acl; k->Data[5] = (UCHAR)(acl >> 8);
            }
            InterlockedIncrement(&g_RepMapPatched);
        }
        // LE Extended Create Connection produces Command Status/Complete for
        // opcode 0x2043 and LE Enhanced Connection Complete; rewrite them to the
        // legacy-opcode/event shapes Windows requested with LE Create Connection.
        if (Type == HCI_EVT_PKT && g_ConnRewrite && n >= 6 && k->Data[0] == 0x0F &&
            (k->Data[4] | (k->Data[5] << 8)) == 0x2043) {
            k->Data[4] = 0x0D; k->Data[5] = 0x20;
        }
        if (Type == HCI_EVT_PKT && g_ConnRewrite && n >= 5 && k->Data[0] == 0x0E &&
            (k->Data[3] | (k->Data[4] << 8)) == 0x2043) {
            k->Data[3] = 0x0D; k->Data[4] = 0x20;
        }
        if (Type == HCI_EVT_PKT && g_ConnRewrite && n >= 33 && k->Data[0] == 0x3E &&
            k->Data[2] == 0x0A) {
            UCHAR tmp[21];
            tmp[0] = 0x3E; tmp[1] = 0x13; tmp[2] = 0x01;
            RtlCopyMemory(tmp + 3, k->Data + 3, 11);   // status..peer address
            RtlCopyMemory(tmp + 14, k->Data + 26, 2);  // conn interval
            RtlCopyMemory(tmp + 16, k->Data + 28, 2);  // conn latency
            RtlCopyMemory(tmp + 18, k->Data + 30, 2);  // supervision timeout
            tmp[20] = k->Data[32];                     // master clock accuracy
            RtlCopyMemory(k->Data, tmp, sizeof(tmp));
            k->Len = sizeof(tmp);
            InterlockedExchange(&g_ConnRewrite, 0);
        }
        b->RCount++;
        KeReleaseSpinLock(&b->Lock, irql);
    }
    TryDeliver(b);
}

static VOID LoadPenAddr(VOID)
{
    ULONG lo = RegRd(L"PenLo", 0), hi = RegRd(L"PenHi", 0);
    if (lo || hi) {
        g_PenAddr[0] = (UCHAR)lo; g_PenAddr[1] = (UCHAR)(lo >> 8);
        g_PenAddr[2] = (UCHAR)(lo >> 16); g_PenAddr[3] = (UCHAR)(lo >> 24);
        g_PenAddr[4] = (UCHAR)hi; g_PenAddr[5] = (UCHAR)(hi >> 8);
        InterlockedExchange(&g_PenAddrState, 1);
    } else {
        UCHAR a[6];
        if (RegRaw(L"PenAddr", REG_BINARY, a, sizeof(a)) == sizeof(a)) {
            RtlCopyMemory(g_PenAddr, a, sizeof(a));
            InterlockedExchange(&g_PenAddrState, 1);
        } else {
            InterlockedExchange(&g_PenAddrState, 2);
        }
    }
    InterlockedExchange(&g_PenShim, RegRd(L"PenShim", 0) ? 1 : 0);
}

static VOID MaybeInjectAdv(NXBT *b)
{
    static const char PenName[] = "Lenovo Tab Pen Pro 2";
    if (!g_ScanOn || !b->Transport || !g_PenShim) return;
    LARGE_INTEGER now;
    KeQuerySystemTimePrecise(&now);
    if (g_PenAddrState != 1) {
        if (g_LastPenProbe.QuadPart && (now.QuadPart - g_LastPenProbe.QuadPart) < 10000LL * 1000LL) return;
        g_LastPenProbe = now;
        LoadPenAddr();
    }
    if (g_PenAddrState != 1) return;
    if (g_LastAdvTime.QuadPart && (now.QuadPart - g_LastAdvTime.QuadPart) < 1000LL * 10000LL) return;
    g_LastAdvTime = now;
    UCHAR ad[31];
    ULONG dl = 0, i;
    ad[dl++] = 0x02; ad[dl++] = 0x01; ad[dl++] = 0x06;                    // Flags
    ad[dl++] = 0x03; ad[dl++] = 0x02; ad[dl++] = 0x12; ad[dl++] = 0x18;  // 0x1812 HID
    ad[dl++] = 0x15; ad[dl++] = 0x09;                                    // Complete Local Name
    for (i = 0; i < sizeof(PenName) - 1; i++) ad[dl++] = (UCHAR)PenName[i];
    UCHAR ev[64];
    ev[0] = 0x3E; ev[1] = (UCHAR)(12 + dl);   // LE Meta event, plen
    ev[2] = 0x02; ev[3] = 0x01;               // LE Advertising Report, 1 report
    ev[4] = 0x00; ev[5] = 0x00;               // ADV_IND connectable, public address
    for (i = 0; i < 6; i++) ev[6 + i] = g_PenAddr[i];
    ev[12] = (UCHAR)dl;
    for (i = 0; i < dl; i++) ev[13 + i] = ad[i];
    ev[13 + dl] = 0xCE;                        // RSSI -50
    Deliver(b, HCI_EVT_PKT, ev, 14 + dl);
    InterlockedIncrement(&g_AdvInjected);
}

// ---------------------------------------------------------------- setup-time HCI helpers
static BOOLEAN SendCmd(NXBT *b, USHORT Op, const UCHAR *Par, UCHAR Len)
{
    UCHAR f[4 + 255];
    f[0] = HCI_CMD_PKT; f[1] = (UCHAR)Op; f[2] = (UCHAR)(Op >> 8); f[3] = Len;
    if (Len) RtlCopyMemory(f + 4, Par, Len);
    return UartTx(b, f, 4UL + Len);
}

// Wait for Command Complete (0x0E) for Op; copies return params (after ncmd/opcode) to Rp.
static BOOLEAN WaitCcT(NXBT *b, USHORT Op, LONG RType, UCHAR *Rp, ULONG *RpLen, ULONG TimeoutMs);
static BOOLEAN WaitCc(NXBT *b, USHORT Op, UCHAR *Rp, ULONG *RpLen, ULONG TimeoutMs)
{
    return WaitCcT(b, Op, -1, Rp, RpLen, TimeoutMs);
}

// RType >= 0: only accept a Command Complete whose 2nd return byte (EDL rtype) matches.
static BOOLEAN WaitCcT(NXBT *b, USHORT Op, LONG RType, UCHAR *Rp, ULONG *RpLen, ULONG TimeoutMs)
{
    ULONG waited = 0;
    for (;;) {
        Pump(b);
        while (b->SetupHead != b->SetupTail) {
            PKT *k = &b->SetupEvt[b->SetupHead];
            b->SetupHead = (b->SetupHead + 1) % 8;
            if (k->Data[0] == 0x0E && k->Len >= 5 && (k->Data[3] | (k->Data[4] << 8)) == Op &&
                (RType < 0 || (k->Len >= 7 && k->Data[6] == (UCHAR)RType))) {
                ULONG n = k->Len - 5;
                if (Rp && RpLen) { if (n > *RpLen) n = *RpLen; RtlCopyMemory(Rp, k->Data + 5, n); *RpLen = n; }
                return TRUE;
            }
            if (k->Data[0] == 0x0F && k->Len >= 6 && (k->Data[4] | (k->Data[5] << 8)) == Op && k->Data[2]) {
                RegDw(L"CmdStatusErr", ((ULONG)Op << 8) | k->Data[2]);
                return FALSE;
            }
        }
        if (waited >= TimeoutMs) return FALSE;
        SleepMs(1);
        waited++;
    }
}

static BOOLEAN Cmd(NXBT *b, USHORT Op, const UCHAR *Par, UCHAR Len, UCHAR *Rp, ULONG *RpLen, ULONG TimeoutMs)
{
    if (!SendCmd(b, Op, Par, Len)) return FALSE;
    return WaitCc(b, Op, Rp, RpLen, TimeoutMs);
}

static NTSTATUS LoadFile(PCWSTR Name, UCHAR **Out, ULONG *OutLen)
{
    WCHAR dir[160] = L"\\??\\C:\\peach-stage1\\bt\\", path[260];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    FILE_STANDARD_INFORMATION fi;
    HANDLE h;
    NTSTATUS st;
    ULONG got = RegRaw(L"FwDir", REG_SZ, dir, sizeof(dir) - sizeof(WCHAR));
    if (got) dir[got / sizeof(WCHAR)] = 0;
    *Out = NULL; *OutLen = 0;
    st = RtlStringCbPrintfW(path, sizeof(path), L"%s%s", dir, Name);
    if (!NT_SUCCESS(st)) return st;
    RtlInitUnicodeString(&us, path);
    InitializeObjectAttributes(&oa, &us, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    st = ZwCreateFile(&h, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, 0, FILE_SHARE_READ, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(st)) return st;
    st = ZwQueryInformationFile(h, &io, &fi, sizeof(fi), FileStandardInformation);
    if (NT_SUCCESS(st) && (fi.EndOfFile.QuadPart <= 0 || fi.EndOfFile.QuadPart > 4 * 1024 * 1024)) st = STATUS_FILE_INVALID;
    if (NT_SUCCESS(st)) {
        ULONG n = (ULONG)fi.EndOfFile.QuadPart;
        UCHAR *p = ExAllocatePool2(POOL_FLAG_NON_PAGED, n, 'tbxn');
        if (!p) st = STATUS_INSUFFICIENT_RESOURCES;
        else {
            st = ZwReadFile(h, NULL, NULL, NULL, &io, p, n, NULL, NULL);
            if (NT_SUCCESS(st) && io.Information == n) { *Out = p; *OutLen = n; }
            else { ExFreePool(p); if (NT_SUCCESS(st)) st = STATUS_END_OF_FILE; }
        }
    }
    ZwClose(h);
    return st;
}

// Patch NVM tags: HCI transport tag 17 -> no in-band sleep, our baud index.
static VOID PatchNvm(UCHAR *d, ULONG n, UCHAR BaudIdx)
{
    ULONG off = 0, tl, len, idx;
    if (n < 4) return;
    tl = d[0] | (d[1] << 8) | (d[2] << 16) | ((ULONG)d[3] << 24);
    if ((tl & 0xFF) == 4) { off = 4; if (n < 8) return; tl = d[4] | (d[5] << 8) | (d[6] << 16) | ((ULONG)d[7] << 24); }
    if ((tl & 0xFF) != 2) return;
    len = tl >> 8;
    off += 4;
    if (off + len > n) return;
    for (idx = 0; idx + 12 <= len;) {
        UCHAR *t = d + off + idx;
        ULONG id = t[0] | (t[1] << 8), tlen = t[2] | (t[3] << 8);
        if (idx + 12 + tlen > len) break;
        if (id == 17 && tlen >= 3) {
            RegDw(L"NvmHciTagOrig", t[12] | (t[13] << 8) | ((ULONG)t[14] << 16));
            t[12] &= (UCHAR)~0x80;      // no software in-band sleep (we do not speak IBS)
            t[13] = BaudIdx;
        }
        if (id == 2 && tlen == 6) RegBin(L"NvmBdAddr", t + 12, 6);
        idx += 12 + tlen;
    }
}

static BOOLEAN Download(NXBT *b, UCHAR *d, ULONG n, BOOLEAN Patch)
{
    UCHAR mode = 0, seg[2 + 243], rp[16];
    ULONG off = 0, segs = 0;
    ULONG gapUs = RegRd(L"SegGapUs", 0);
    if (gapUs > 40000) gapUs = 40000;
    ULONG waitMs = RegRd(L"DnldWaitMs", 10000);
    if (waitMs < 1000) waitMs = 1000;
    if (waitMs > 60000) waitMs = 60000;
    LONGLONG oldTimeout = b->TxTimeout100ns;
    if (Patch && n >= 4 + 18) mode = d[4 + 10];   // tlv_type_patch.download_mode
    RegDw(Patch ? L"PatchDnldMode" : L"NvmDnldMode", mode);
    /* At Baud=0 (115200) the patch download takes >20 s.  The controller
       occasionally pauses CTS >2 s while committing/flow-controlling near the
       tail, and final-CC processing can be slow; use 10 s during download. */
    b->TxTimeout100ns = 100000000LL;
    while (off < n) {
        ULONG sz = n - off > 243 ? 243 : n - off, rl = sizeof(rp);
        BOOLEAN last = (off + sz >= n) || sz < 243;
        seg[0] = 0x1E; seg[1] = (UCHAR)sz;
        RtlCopyMemory(seg + 2, d + off, sz);
        if (!SendCmd(b, 0xFC00, seg, (UCHAR)(sz + 2))) { RegDw(L"DnldTxFailSeg", segs); b->TxTimeout100ns = oldTimeout; return FALSE; }
        if (last || !(mode == 1 || mode == 3)) {
            if (!WaitCcT(b, 0xFC00, 0x1E, rp, &rl, waitMs)) { RegDw(L"DnldFailSeg", segs); b->TxTimeout100ns = oldTimeout; return FALSE; }
            if (rl >= 2 && (rp[0] != 0 || rp[1] != 0x1E)) { RegDw(L"DnldBadResp", rp[0] | (rp[1] << 8)); RegDw(L"DnldFailSeg", segs); b->TxTimeout100ns = oldTimeout; return FALSE; }
        } else {
            Pump(b);
            if (gapUs >= 2000) SleepMs((gapUs + 999) / 1000);
            else if (gapUs) KeStallExecutionProcessor(gapUs);
        }
        off += sz;
        segs++;
    }
    RegDw(Patch ? L"PatchSegs" : L"NvmSegs", segs);
    RegDw(Patch ? L"PatchCtsDe" : L"NvmCtsDe", b->CtsDeassert);
    b->TxTimeout100ns = oldTimeout;
    return TRUE;
}

static BOOLEAN ReadVersion(NXBT *b, BOOLEAN Log)
{
    UCHAR c = 0x19, rp[32];
    ULONG rl = sizeof(rp);
    if (!SendCmd(b, 0xFC00, &c, 1) || !WaitCcT(b, 0xFC00, 0x19, rp, &rl, 1000)) return FALSE;
    if (Log) {
        RegBin(L"EdlVersion", rp, rl);
        if (rl >= 15) {
            RegDw(L"BtProductId", rp[3] | (rp[4] << 8) | (rp[5] << 16) | ((ULONG)rp[6] << 24));
            RegDw(L"BtPatchVer", rp[7] | (rp[8] << 8));
            b->PatchVer = rp[7] | (rp[8] << 8);
            RegDw(L"BtRomVer", rp[9] | (rp[10] << 8));
            RegDw(L"BtSocId", rp[11] | (rp[12] << 8) | (rp[13] << 16) | ((ULONG)rp[14] << 24));
        }
    }
    return rl >= 2 && rp[0] == 0;
}

static BOOLEAN ChangeBaud(NXBT *b, UCHAR Idx, ULONG Baud, ULONG ClkHz)
{
    UCHAR f[5] = { HCI_CMD_PKT, 0x48, 0xFC, 0x01, Idx };
    UCHAR raw[64];
    ULONG got = 0, i, rcg[5];
    // let the controller finish whatever it is still sending (version VSE/CC tail) before the switch
    for (i = 0; i < 50; i++) { got += UartRx(b, raw + (got < 32 ? got : 32), 32); SleepMs(1); }
    RegDw(L"BaudDrainBytes", got);
    RegDw(L"BaudPadBefore", (Rd(b->Tlmm, TLMM_GPIO(24) + 4) & 1) | ((Rd(b->Tlmm, TLMM_GPIO(27) + 4) & 1) << 1));
    got = 0;
    // hold the chip off (RFR not ready) while both sides switch
    if (RegRd(L"BaudRfr", 1)) Wr(b->Se, SE_UART_MANUAL_RFR, (1UL << 31) | (1UL << 1));
    if (RegRd(L"BaudPeri", 1)) {
        // Stock HAL PeriPatchDLManager::SetPeriBaudRateReq for SoC 0x4021020000210200: on this chip the shared
        // UART speed belongs to the peripheral core; non-HCI packet type 0x31, then 20 ms, then the host switch.
        UCHAR pf[7] = { 0x31, 0x00, 0xF1, 0xFF, 0x02, 0x02, Idx };
        RegDw(L"BaudVia", 2);
        if (!UartTx(b, pf, sizeof(pf))) return FALSE;
        SleepMs(RegRd(L"BaudPreMs", 20));
    } else {
        RegDw(L"BaudVia", 1);
        if (!UartTx(b, f, sizeof(f))) return FALSE;
        SleepMs(RegRd(L"BaudPreMs", 10));
    }
    // anything the chip said at the old rate (e.g. a CC) before we switch
    got = UartRx(b, raw, sizeof(raw));
    RegDw(L"BaudPreBytes", got);
    if (got) RegBin(L"BaudPreRaw", raw, got > 32 ? 32 : got);
    UartStopRx(b);
    if (!SetSeClock(b, ClkHz)) return FALSE;
    for (i = 0; i < 5; i++) rcg[i] = Rd(b->Gcc, GCC_S6_RCG + 4 * i);
    RegBin(L"BaudRcg", rcg, sizeof(rcg));
    UartSetBaud(b, Baud);
    b->PState = 0;
    UartStartRx(b);
    Wr(b->Se, SE_UART_MANUAL_RFR, 0);
    {   // pad levels after the switch: CTS (gpio24, chip ready = low) and RX (gpio27, idle = high)
        ULONG ctsHi = 0, rxHi = 0, j;
        for (j = 0; j < 200; j++) {
            if (Rd(b->Tlmm, TLMM_GPIO(24) + 4) & 1) ctsHi++;
            if (Rd(b->Tlmm, TLMM_GPIO(27) + 4) & 1) rxHi++;
            KeStallExecutionProcessor(500);
        }
        RegDw(L"BaudPadCtsHi", ctsHi); RegDw(L"BaudPadRxHi", rxHi);
    }
    b->TxTimeout100ns = 2000000LL;   // 200 ms while probing rates
    // raw capture at the new rate (vendor event expected), no parsing
    got = 0;
    for (i = 0; i < 200 && got < sizeof(raw); i++) { got += UartRx(b, raw + got, sizeof(raw) - got); SleepMs(1); }
    RegDw(L"BaudPostBytes", got);
    if (got) RegBin(L"BaudPostRaw", raw, got > 32 ? 32 : got);
    for (i = 0; i < got; i++) ParseByte(b, raw[i]);
    b->SetupHead = b->SetupTail = 0;
    if (RegRd(L"BaudPeri", 1) && RegRd(L"PeriActivate", 1)) {
        // HAL PeriSocInit ends with ActivateSS(BT, 1): 31 00 F1 FF 03 00 01 01; reply comes as a 0x34 packet
        UCHAR act[8] = { 0x31, 0x00, 0xF1, 0xFF, 0x03, 0x00, 0x01, 0x01 };
        act[7] = (UCHAR)RegRd(L"PeriActAction", 1);
        if (UartTx(b, act, sizeof(act))) {
            got = 0;
            for (i = 0; i < 300 && got < sizeof(raw); i++) { got += UartRx(b, raw + got, sizeof(raw) - got); SleepMs(1); }
            RegDw(L"PeriActBytes", got);
            if (got) RegBin(L"PeriActRaw", raw, got > 32 ? 32 : got);
            SleepMs(RegRd(L"PeriActDelayMs", 50));
            Pump(b);
            b->SetupHead = b->SetupTail = 0;
        } else RegDw(L"PeriActBytes", 0xEEEE);
    }
    if (RegRd(L"BaudPeri", 1) && RegRd(L"PeriArb", 1)) {
        UCHAR arb[8] = { 0x31, 0x00, 0xF0, 0xFF, 0x03, 0x08, 0x00, 0x00 };
        arb[6] = (UCHAR)RegRd(L"PeriArbFlag", 0);
        if (UartTx(b, arb, sizeof(arb))) {
            got = 0;
            for (i = 0; i < 300 && got < sizeof(raw); i++) { got += UartRx(b, raw + got, sizeof(raw) - got); SleepMs(1); }
            RegDw(L"PeriArbBytes", got);
            if (got) RegBin(L"PeriArbRaw", raw, got > 32 ? 32 : got);
        }
    }
    if (RegRd(L"BaudPeri", 1) && RegRd(L"PeriWake", 1)) {
        UCHAR w = 0xFD;
        ULONG t;
        got = 0;
        for (t = 0; t < 10 && !got; t++) {
            (void)UartTx(b, &w, 1);
            for (i = 0; i < 20 && got < sizeof(raw); i++) { got += UartRx(b, raw + got, sizeof(raw) - got); SleepMs(1); }
        }
        RegDw(L"PeriWakeTries", t);
        RegDw(L"PeriWakeBytes", got);
        if (got) RegBin(L"PeriWakeRaw", raw, got > 32 ? 32 : got);
    }
    b->PState = 0;
    b->SetupHead = b->SetupTail = 0;
    return TRUE;
}


// ---------------------------------------------------------------- WCN7861 peripheral bring-up
// Linux hci_qca.c qca_peripheral_setup equivalence: the shared UART/Peripheral core must be
// woken, switched to the operating baud, patched (brhperifw20.tlv + brhperinv20.bin), reset,
// TME-loaded (tmel_peach_20.elf) and activated before HCI setup at the high rate.
typedef struct { UCHAR d[2048]; ULONG n; } PERIRX;

static VOID PeriNvmPatch(UCHAR *d, ULONG n, UCHAR BaudIdx)
{
    ULONG off = 4;
    if (n < 16) return;
    while (off + 12 <= n) {
        UCHAR *t = d + off;
        ULONG id = t[0] | (t[1] << 8), len = t[2] | (t[3] << 8);
        if (off + 12 + len > n) break;
        if (id == 17 && len >= 2) {
            RegDw(L"PeriNvmHciOrig", t[12] | (t[13] << 8));
            t[13] = BaudIdx;
        }
        if (id == 27 && len >= 2) {
            RegDw(L"PeriNvmDeepOrig", t[12] | (t[13] << 8));
            t[13] |= 0x01;
        }
        off += 12 + len;
    }
}

static ULONG g_PeriPktLog;
static BOOLEAN PeriNext(NXBT *b, PERIRX *r, ULONG timeoutMs, UCHAR *pkt, ULONG *pktLen)
{
    ULONG waited = 0;
    for (;;) {
        ULONG off = 0, total = 0;
        BOOLEAN found = FALSE;
        while (off + 4 <= r->n) {
            if (r->d[off] == 0x34 && r->d[off + 1] == 0x00 && r->d[off + 2] == 0xFF) {
                ULONG len = r->d[off + 3];
                if (len >= 4 && len <= 260) {
                    if (off + 4 + len <= r->n) {
                        if (r->d[off + 4] == 0xF0) { found = TRUE; total = 4 + len; break; }
                    } else break;
                }
            }
            off++;
        }
        if (found) {
            ULONG cp = total < 280 ? total : 280;
            RtlCopyMemory(pkt, r->d + off, cp);
            *pktLen = total;
            if (off + total < r->n) RtlMoveMemory(r->d, r->d + off + total, r->n - off - total);
            r->n -= off + total;
            return TRUE;
        }
        if (off > 0) {
            ULONG q;
            for (q = 0; q < off; q++) {
                if (r->d[q] == 0xFD) {
                    UCHAR ack = 0xFC;
                    (void)UartTx(b, &ack, 1);
                    RegDw(L"PeriWakeIndAck", RegRd(L"PeriWakeIndAck", 0) + 1);
                }
            }
            RtlMoveMemory(r->d, r->d + off, r->n - off); r->n -= off;
        }
        if (r->n >= sizeof(r->d) - 4) return FALSE;
        if (waited >= timeoutMs) return FALSE;
        {
            ULONG got = UartRx(b, r->d + r->n, sizeof(r->d) - r->n);
            if (got) r->n += got; else SleepMs(1);
            waited++;
        }
    }
}

static BOOLEAN PeriWaitResp(NXBT *b, PERIRX *r, USHORT ExpOp, UCHAR ExpSub, ULONG TimeoutMs,
                            BOOLEAN AllowKind0, UCHAR *Status, UCHAR *Raw, ULONG *RawLen)
{
    LARGE_INTEGER t0, now;
    KeQuerySystemTimePrecise(&t0);
    for (;;) {
        UCHAR pkt[280]; ULONG pl = 0, elapsed;
        KeQuerySystemTimePrecise(&now);
        elapsed = (ULONG)((now.QuadPart - t0.QuadPart) / 10000LL);
        if (elapsed >= TimeoutMs) return FALSE;
        if (!PeriNext(b, r, TimeoutMs - elapsed, pkt, &pl)) return FALSE;
        RegBin(L"PeriLastPkt", pkt, pl > 64 ? 64 : pl);
        RegDw(L"PeriLastPlen", pl);
        if (g_PeriPktLog < 16) {
            WCHAR nm[24];
            (void)RtlStringCbPrintfW(nm, sizeof(nm), L"PeriPkt%02lu", g_PeriPktLog++);
            RegBin(nm, pkt, pl > 64 ? 64 : pl);
        }
        if (pl >= 6 && pkt[4] == 0xF0) {
            UCHAR kind = pkt[5];
            if (kind == 1 && pl >= 11) {
                USHORT op = pkt[7] | (pkt[8] << 8);
                if (op == ExpOp && pkt[10] == ExpSub) {
                    if (Status) *Status = pkt[9];
                    if (Raw && RawLen) { ULONG n = pl < *RawLen ? pl : *RawLen; RtlCopyMemory(Raw, pkt, n); *RawLen = n; }
                    return TRUE;
                }
            } else if (AllowKind0 && kind == 0 && pl >= 10) {
                USHORT op = pkt[8] | (pkt[9] << 8);
                if (op == ExpOp) {
                    if (Status) *Status = pkt[6];
                    if (Raw && RawLen) { ULONG n = pl < *RawLen ? pl : *RawLen; RtlCopyMemory(Raw, pkt, n); *RawLen = n; }
                    return TRUE;
                }
            }
        }
    }
}

static BOOLEAN PeriWake(NXBT *b, PERIRX *r, ULONG TimeoutMs)
{
    UCHAR w = 0xFD, raw[64];
    ULONG got = 0, t, i, seen = 0, quiet = 0;
    r->n = 0;
    for (t = 0; t < 3 && !seen; t++) {
        if (t) SleepMs(20);
        (void)UartTx(b, &w, 1);
        // Linux waits up to 100 ms for the IBS wake ack; keep reading through a short quiet gap
        for (i = 0; i < (TimeoutMs ? TimeoutMs : 100); i++) {
            UCHAR tmp[32];
            ULONG g = UartRx(b, tmp, sizeof(tmp)), j;
            for (j = 0; j < g; j++) {
                if (got < sizeof(raw)) raw[got++] = tmp[j];
                if (tmp[j] == 0xFC) seen = 1;
            }
            if (g) quiet = 0; else quiet++;
            if (seen && quiet >= 5) break;
            SleepMs(1);
        }
    }
    RegDw(L"PeriWakeTries", t);
    RegDw(L"PeriWakeBytes", got);
    if (got) RegBin(L"PeriWakeRaw", raw, got > 32 ? 32 : got);
    if (seen) SleepMs(5);
    return seen || (TimeoutMs == 0);
}

static BOOLEAN PeriDownload(NXBT *b, PERIRX *r, const UCHAR *fw, ULONG fwLen, BOOLEAN Nvm, BOOLEAN Tme)
{
    UCHAR cmd[8 + 243];
    ULONG off = 0, segs = 0;
    while (off < fwLen) {
        ULONG len = fwLen - off > 243 ? 243 : fwLen - off;
        BOOLEAN last = (off + len >= fwLen);
        UCHAR status = 0xFF;
        cmd[0] = 0x31; cmd[1] = 0x00; cmd[2] = 0xF0; cmd[3] = 0xFF;
        cmd[4] = (UCHAR)(len + 3); cmd[5] = 6; cmd[6] = Tme ? 3 : 0; cmd[7] = (UCHAR)len;
        RtlCopyMemory(cmd + 8, fw + off, len);
        if (!UartTx(b, cmd, len + 8)) { RegDw(Tme ? L"PeriTmelTxFail" : L"PeriDnldTxFail", segs); return FALSE; }
        if (Nvm || last) {
            if (!PeriWaitResp(b, r, 0xFFF0, 6, 3000, FALSE, &status, NULL, NULL)) {
                RegDw(Tme ? L"PeriTmelFailSeg" : (Nvm ? L"PeriNvmFailSeg" : L"PeriFwFailSeg"), segs);
                RegDw(L"PeriFailRxLen", r->n);
                if (r->n) RegBin(L"PeriFailRxRaw", r->d, r->n > 64 ? 64 : r->n);
                return FALSE;
            }
            if (status != 0) { RegDw(L"PeriDnldStatus", status); RegDw(L"PeriDnldFailSeg", segs); return FALSE; }
        }
        off += len; segs++;
    }
    RegDw(Nvm ? L"PeriNvmSegs" : (Tme ? L"PeriTmelSegs" : L"PeriFwSegs"), segs);
    return TRUE;
}

static BOOLEAN PeriSetup(NXBT *b, UCHAR Idx, ULONG TargetBaud, ULONG TargetClk, UCHAR *FwDir)
{
    PERIRX r;
    UCHAR *fw = NULL;
    ULONG fwLen = 0;
    UCHAR status = 0xFF;
    NTSTATUS st;
    BOOLEAN patched = FALSE;
    UNREFERENCED_PARAMETER(FwDir);
    r.n = 0;
    g_PeriPktLog = 0;
    Phase(L"bt-peri");
    {
        UCHAR junk[64]; ULONG i, g = 0;
        for (i = 0; i < 20; i++) { ULONG x = UartRx(b, junk, sizeof(junk)); g += x; if (!x) SleepMs(1); }
        RegDw(L"PeriDrain", g);
    }
    if (!PeriWake(b, &r, 100)) { RegDw(L"PeriFail", 1); Phase(L"bt-peri-wake-fail"); return FALSE; }
    {
        UCHAR v[7] = { 0x31, 0x00, 0xF0, 0xFF, 0x02, 0x05, 0x00 };
        if (!UartTx(b, v, sizeof(v)) || !PeriWaitResp(b, &r, 0xFFF0, 0x05, 1000, FALSE, &status, NULL, NULL) || status != 0) {
            RegDw(L"PeriFail", 2); RegDw(L"PeriStatus", status); Phase(L"bt-peri-ver-fail"); return FALSE;
        }
    }
    {
        UCHAR v[7] = { 0x31, 0x00, 0xF1, 0xFF, 0x02, 0x02, 0x00 };
        UCHAR raw[64];
        ULONG got = 0, i;
        v[6] = Idx;
        RegDw(L"BaudVia", 3);
        r.n = 0;
        // drain the old rate before switching, then hold RFR while both sides move to the new rate
        for (i = 0; i < 20; i++) { got += UartRx(b, raw, sizeof(raw)); SleepMs(1); }
        RegDw(L"BaudDrainBytes", got);
        if (RegRd(L"BaudRfr", 1)) Wr(b->Se, SE_UART_MANUAL_RFR, (1UL << 31) | (1UL << 1));
        if (!UartTx(b, v, sizeof(v))) return FALSE;
        SleepMs(RegRd(L"BaudPreMs", 20));
        got = UartRx(b, raw, sizeof(raw));
        RegDw(L"BaudPreBytes", got);
        if (got) RegBin(L"BaudPreRaw", raw, got > 32 ? 32 : got);
        // Keep the secondary RX command running across the clock change: restarting it
        // after a stop makes GENI deliver only 4-byte-aligned prefixes (packet tails stall).
        if (!SetSeClock(b, TargetClk)) { RegDw(L"PeriFail", 3); Phase(L"bt-peri-clk-fail"); return FALSE; }
        UartSetBaud(b, TargetBaud);
        b->PState = 0;
        Wr(b->Se, SE_UART_MANUAL_RFR, 0);
        {
            ULONG i2;
            for (i2 = 0; i2 < 300; i2++) {
                ULONG g2 = UartRx(b, r.d + r.n, sizeof(r.d) - r.n);
                if (g2) r.n += g2; else SleepMs(1);
            }
            RegDw(L"BaudPostBytes", r.n);
            if (r.n) RegBin(L"BaudPostRaw", r.d, r.n > 64 ? 64 : r.n);
            RegDw(L"BaudFifoSt", Rd(b->Se, SE_GENI_RX_FIFO_STATUS));
            RegDw(L"BaudSIrq", Rd(b->Se, SE_GENI_S_IRQ_STATUS));
            {
                ULONG i3;
                for (i3 = 0; i3 < 200; i3++) {
                    ULONG g3 = UartRx(b, r.d + r.n, sizeof(r.d) - r.n);
                    if (g3) { r.n += g3; RegDw(L"BaudLateBytes", r.n); if (r.n > 64) break; }
                    else SleepMs(1);
                }
                RegDw(L"BaudFifoSt2", Rd(b->Se, SE_GENI_RX_FIFO_STATUS));
            }
        }
        if (!PeriWaitResp(b, &r, 0xFFF1, 0x02, 1500, FALSE, &status, NULL, NULL) || status != 1) {
            RegDw(L"PeriFail", 4); RegDw(L"PeriStatus", status); Phase(L"bt-peri-baud-fail"); return FALSE;
        }
        RegDw(L"BaudActive", TargetBaud);
    }
    {
        UCHAR v[8] = { 0x31, 0x00, 0xF0, 0xFF, 0x03, 0x08, 0x00, 0x00 };
        if (!UartTx(b, v, sizeof(v)) || !PeriWaitResp(b, &r, 0xFFF0, 0x08, 1000, FALSE, &status, NULL, NULL)) {
            RegDw(L"PeriFail", 5); Phase(L"bt-peri-arb-fail"); return FALSE;
        }
        RegDw(L"PeriArbStatus", status);
        if (status == 0x17) patched = TRUE;
        else if (status != 0) { RegDw(L"PeriFail", 6); Phase(L"bt-peri-arb-status"); return FALSE; }
    }
    if (!patched) {
        st = LoadFile(L"brhperifw20.tlv", &fw, &fwLen);
        if (!NT_SUCCESS(st) || fwLen < 24 || fw[0] != 1) { RegDw(L"PeriFwLoad", (ULONG)st); Phase(L"bt-peri-fw-missing"); return FALSE; }
        RegDw(L"PeriFwLen", fwLen);
        if (!PeriDownload(b, &r, fw, fwLen, FALSE, FALSE)) { ExFreePool(fw); Phase(L"bt-peri-fw-failed"); return FALSE; }
        ExFreePool(fw); fw = NULL;
        st = LoadFile(L"brhperinv20.bin", &fw, &fwLen);
        if (!NT_SUCCESS(st) || fwLen < 24 || fw[0] != 2) { RegDw(L"PeriNvmLoad", (ULONG)st); Phase(L"bt-peri-nvm-missing"); return FALSE; }
        PeriNvmPatch(fw, fwLen, Idx);
        RegDw(L"PeriNvmLen", fwLen);
        if (!PeriDownload(b, &r, fw, fwLen, TRUE, FALSE)) { ExFreePool(fw); Phase(L"bt-peri-nvm-failed"); return FALSE; }
        ExFreePool(fw); fw = NULL;
        {
            UCHAR rst[6] = { 0x31, 0x00, 0xF1, 0xFF, 0x01, 0x03 };
            BOOLEAN resp = FALSE, notif = FALSE;
            UCHAR rstat = 0xFF;
            LARGE_INTEGER t0, now;
            KeQuerySystemTimePrecise(&t0);
            if (!UartTx(b, rst, sizeof(rst))) return FALSE;
            while (!(resp && notif)) {
                UCHAR pkt[280]; ULONG pl = 0;
                KeQuerySystemTimePrecise(&now);
                if ((ULONG)((now.QuadPart - t0.QuadPart) / 10000LL) >= 3000) break;
                if (!PeriNext(b, &r, 3000, pkt, &pl)) break;
                if (pl >= 6 && pkt[4] == 0xF0) {
                    if (pkt[5] == 1 && pl >= 11 && (pkt[7] | (pkt[8] << 8)) == 0xFFF1 && pkt[10] == 3) {
                        rstat = pkt[9]; resp = (rstat == 0);
                    }
                    if (pkt[5] == 3 && pl >= 8 && pkt[6] == 0 && pkt[7] == 0) notif = TRUE;
                }
            }
            RegDw(L"PeriResetResp", resp ? 1 : 0); RegDw(L"PeriResetNotif", notif ? 1 : 0); RegDw(L"PeriResetStatus", rstat);
            if (!resp || !notif) { RegDw(L"PeriFail", 7); Phase(L"bt-peri-reset-failed"); return FALSE; }
        }
        if (!PeriWake(b, &r, 100)) { RegDw(L"PeriFail", 8); Phase(L"bt-peri-wake2-failed"); return FALSE; }
    } else {
        if (!PeriWake(b, &r, 100)) { RegDw(L"PeriFail", 9); Phase(L"bt-peri-wake2-failed"); return FALSE; }
    }
    {
        UCHAR v[8] = { 0x31, 0x00, 0xF0, 0xFF, 0x03, 0x08, 0x03, 0x00 };
        if (!UartTx(b, v, sizeof(v)) || !PeriWaitResp(b, &r, 0xFFF0, 0x08, 1000, FALSE, &status, NULL, NULL)) {
            RegDw(L"PeriFail", 10); Phase(L"bt-peri-tme-fail"); return FALSE;
        }
        RegDw(L"PeriTmeStatus", status);
        if (status == 0 || status == 0x17) {
            BOOLEAN tmePatched = (status == 0x17);
            UCHAR tv[7] = { 0x31, 0x00, 0xF0, 0xFF, 0x02, 0x05, 0x03 };
            if (!UartTx(b, tv, sizeof(tv)) || !PeriWaitResp(b, &r, 0xFFF0, 0x05, 1000, FALSE, &status, NULL, NULL)) {
                RegDw(L"PeriFail", 11); Phase(L"bt-peri-tme-ver-fail"); return FALSE;
            }
            RegDw(L"PeriTmeVerStatus", status);
            if (status != 0) { RegDw(L"PeriFail", 12); Phase(L"bt-peri-tme-ver-status"); return FALSE; }
            if (!tmePatched) {
                st = LoadFile(L"tmel_peach_20.elf", &fw, &fwLen);
                if (!NT_SUCCESS(st) || fwLen < 16 || fw[0] != 0x7F || fw[1] != 'E' || fw[2] != 'L' || fw[3] != 'F') {
                    RegDw(L"PeriTmelLoad", (ULONG)st); Phase(L"bt-peri-tmel-missing"); return FALSE;
                }
                RegDw(L"PeriTmelLen", fwLen);
                if (!PeriDownload(b, &r, fw, fwLen, FALSE, TRUE)) { ExFreePool(fw); Phase(L"bt-peri-tmel-failed"); return FALSE; }
                ExFreePool(fw); fw = NULL;
                {
                    BOOLEAN notif = FALSE;
                    LARGE_INTEGER t0, now;
                    KeQuerySystemTimePrecise(&t0);
                    while (!notif) {
                        UCHAR pkt[280]; ULONG pl = 0;
                        KeQuerySystemTimePrecise(&now);
                        if ((ULONG)((now.QuadPart - t0.QuadPart) / 10000LL) >= 3000) break;
                        if (!PeriNext(b, &r, 3000, pkt, &pl)) break;
                        if (pl >= 8 && pkt[4] == 0xF0 && pkt[5] == 3 && pkt[6] == 0 && pkt[7] == 3) notif = TRUE;
                    }
                    RegDw(L"PeriTmelNotif", notif ? 1 : 0);
                    if (!notif) { RegDw(L"PeriFail", 13); Phase(L"bt-peri-tmel-notif"); return FALSE; }
                }
            }
        } else if (status != 5 && status != 6) { RegDw(L"PeriFail", 14); Phase(L"bt-peri-tme-status"); return FALSE; }
    }
    {
        UCHAR v[8] = { 0x31, 0x00, 0xF1, 0xFF, 0x03, 0x00, 0x01, 0x01 };
        if (!UartTx(b, v, sizeof(v)) || !PeriWaitResp(b, &r, 0xFFF1, 0x00, 1500, TRUE, &status, NULL, NULL)) {
            RegDw(L"PeriFail", 15); Phase(L"bt-peri-act-fail"); return FALSE;
        }
        RegDw(L"PeriActStatus", status);
        if (status == 0) {
            BOOLEAN notif = FALSE;
            LARGE_INTEGER t0, now;
            KeQuerySystemTimePrecise(&t0);
            while (!notif) {
                UCHAR pkt[280]; ULONG pl = 0;
                KeQuerySystemTimePrecise(&now);
                if ((ULONG)((now.QuadPart - t0.QuadPart) / 10000LL) >= 3000) break;
                if (!PeriNext(b, &r, 3000, pkt, &pl)) break;
                if (pl >= 8 && pkt[4] == 0xF0 && pkt[5] == 2 && pkt[6] == 1 && pkt[7] == 1) notif = TRUE;
            }
            RegDw(L"PeriActNotif", notif ? 1 : 0);
            if (!notif) { RegDw(L"PeriFail", 16); Phase(L"bt-peri-act-notif"); return FALSE; }
        } else if (status != 0x17) { RegDw(L"PeriFail", 17); Phase(L"bt-peri-act-status"); return FALSE; }
    }
    Phase(L"bt-peri-done");
    return TRUE;
}

static BOOLEAN BtSetup(NXBT *b)
{
    static const struct { UCHAR Idx; ULONG Baud, Clk; } fastBt[] = {
        { 0x0A, 921600, 14745600 }, { 0x0D, 2000000, 32000000 }, { 0x0E, 3000000, 48000000 },
        { 0x11, 3200000, 51200000 }, { 0x0F, 4000000, 64000000 }, { 0x15, 8000000, 128000000 } };
    UCHAR *fw = NULL, rp[32], bd[6] = { 0x02, 0x4E, 0x58, 0x37, 0x38, 0x39 };
    ULONG fwLen = 0, rl, bid = 0, fk;
    UCHAR baudIdx = (UCHAR)RegRd(L"Baud", 0x15);
    UCHAR nvmBaud = (UCHAR)RegRd(L"NvmBaud", 0);       // 0 = off; else baud index applied via NVM tag 17 + HCI_Reset
    ULONG nvmBaudHz = 0, nvmClk = 0;
    WCHAR nvm[40];
    NTSTATUS st;
    int tries;
    BOOLEAN fastPeri = FALSE;

    for (fk = 0; fk < ARRAYSIZE(fastBt) && fastBt[fk].Idx != baudIdx; fk++) ;
    if (baudIdx != 0 && fk < ARRAYSIZE(fastBt) && RegRd(L"BaudPeri", 1) && RegRd(L"PeriFull", 1)) {
        if (!PeriSetup(b, fastBt[fk].Idx, fastBt[fk].Baud, fastBt[fk].Clk, NULL)) {
            Phase(L"bt-peri-failed");
            return FALSE;
        }
        b->PState = 0;
        b->SetupHead = b->SetupTail = 0;
        SleepMs(10);
        Phase(L"bt-version");
        for (tries = 0; tries < 3 && !ReadVersion(b, TRUE); tries++) SleepMs(100);
        if (tries == 3) { Phase(L"bt-version-no-answer"); return FALSE; }
        RegDw(L"BaudVia", 3);
        RegDw(L"BaudActive", fastBt[fk].Baud);
        fastPeri = TRUE;
    }

    if (!fastPeri) {
    Phase(L"bt-version");
    for (tries = 0; tries < 3 && !ReadVersion(b, TRUE); tries++) SleepMs(100);
    if (tries == 3) {
        // chip may still be running from an earlier setup: try an IBS wake, then the NVM's 3.2 Mbaud
        UCHAR wake = 0xFD;
        (void)UartTx(b, &wake, 1);
        SleepMs(20);
        Pump(b);
        b->SetupHead = b->SetupTail = 0;
        if (ReadVersion(b, TRUE)) RegDw(L"VersionVia", 1);
        else {
            UartStopRx(b);
            if (SetSeClock(b, 51200000)) {
                UartSetBaud(b, 3200000);
                b->PState = 0;
                UartStartRx(b);
                SleepMs(10);
                Pump(b);
                b->SetupHead = b->SetupTail = 0;
                for (tries = 0; tries < 3 && !ReadVersion(b, TRUE); tries++) SleepMs(100);
                if (tries < 3) { RegDw(L"VersionVia", 2); RegDw(L"BaudActive", 3200000); baudIdx = 0x11; goto have_version_fast; }
            }
            RegDw(L"VersionStray", b->Stray); RegDw(L"VersionRxBytes", b->RxBytes);
            Phase(L"bt-version-no-answer");
            return FALSE;
        }
    }

    if (RegRd(L"EdlFix", 1)) {
        // Like the stock HAL (PatchDLManager::GetAppVerCmd/EdlModeChange): EDL_GETAPPVER_REQ (0xFC00 [06]);
        // status 0x10 = SoC still in EDL mode -> 0xFC69 [00] "change mode to normal", no reply, 500 ms.
        UCHAR c = 0x06, z = 0x00;
        Phase(L"bt-appver");
        rl = sizeof(rp);
        if (SendCmd(b, 0xFC00, &c, 1) && WaitCcT(b, 0xFC00, 0x06, rp, &rl, 1000)) {
            RegBin(L"AppVerResp", rp, rl);
            RegDw(L"AppVerStatus", rl ? rp[0] : 0xFFFF);
            if (rl && rp[0] == 0x10) {
                Phase(L"bt-edl-mode-change");
                (void)SendCmd(b, 0xFC69, &z, 1);
                SleepMs(500);
                Pump(b);
                b->SetupHead = b->SetupTail = 0;
                RegDw(L"EdlModeChanged", 1);
                rl = sizeof(rp);
                if (SendCmd(b, 0xFC00, &c, 1) && WaitCcT(b, 0xFC00, 0x06, rp, &rl, 1000)) RegDw(L"AppVerStatus2", rl ? rp[0] : 0xFFFF);
                else RegDw(L"AppVerStatus2", 0xEEEE);
            }
        } else RegDw(L"AppVerStatus", 0xEEEE);
        Pump(b);
        b->SetupHead = b->SetupTail = 0;
    }

    {
        static const struct { UCHAR Idx; ULONG Baud, Clk; } bt[] = {
            { 0x0A, 921600, 14745600 }, { 0x0D, 2000000, 32000000 }, { 0x0E, 3000000, 48000000 },
            { 0x11, 3200000, 51200000 }, { 0x0F, 4000000, 64000000 }, { 0x15, 8000000, 128000000 } };
        ULONG k;
        for (k = 0; k < ARRAYSIZE(bt) && bt[k].Idx != baudIdx; k++) ;
        if (k < ARRAYSIZE(bt)) {
            Phase(L"bt-baud");
            if (!ChangeBaud(b, bt[k].Idx, bt[k].Baud, bt[k].Clk)) { Phase(L"bt-baud-failed"); return FALSE; }
            if (!RegRd(L"BaudVerify", 1)) {   // like Linux for WCN7850: no event/version check, go straight to the download
                RegDw(L"BaudActive", bt[k].Baud);
                goto baud_done;
            }
            if (!ReadVersion(b, FALSE)) {
                RegDw(L"BaudFailStray", b->Stray);
                {   // where did the chip go? try the version command at other rates
                    static const struct { ULONG Clk, Baud; } sc[] = {
                        { 7372800, 460800 }, { 7372800, 230400 }, { 14745600, 921600 }, { 48000000, 1000000 },
                        { 48000000, 1500000 }, { 51200000, 1600000 }, { 32000000, 2000000 }, { 48000000, 3000000 },
                        { 64000000, 4000000 }, { 51200000, 3200000 }, { 128000000, 8000000 } };
                    ULONG q;
                    for (q = 0; q < ARRAYSIZE(sc); q++) {
                        UartStopRx(b);
                        if (!SetSeClock(b, sc[q].Clk)) continue;
                        UartSetBaud(b, sc[q].Baud);
                        b->PState = 0;
                        UartStartRx(b);
                        SleepMs(5);
                        Pump(b);
                        b->SetupHead = b->SetupTail = 0;
                        if (ReadVersion(b, FALSE)) { RegDw(L"BaudScanHit", sc[q].Baud); break; }
                    }
                    RegDw(L"BaudScanStray", b->Stray);
                    if (q < ARRAYSIZE(sc)) { RegDw(L"BaudActive", sc[q].Baud); goto baud_done; }
                }
                // fall back so the radio still comes up
                UartStopRx(b);
                (void)SetSeClock(b, 7372800);
                UartSetBaud(b, 115200);
                b->PState = 0;
                UartStartRx(b);
                SleepMs(10);
                Pump(b);
                b->SetupHead = b->SetupTail = 0;
                if (!ReadVersion(b, FALSE)) { Phase(L"bt-baud-no-answer"); return FALSE; }
                RegDw(L"BaudFellBack", bt[k].Baud);
                baudIdx = 0;
                RegDw(L"BaudActive", 115200);
            } else RegDw(L"BaudActive", bt[k].Baud);
baud_done:;
        } else baudIdx = 0xFF;
    }
    if (baudIdx == 0xFF) {
        baudIdx = 0;
        RegDw(L"BaudActive", 115200);
    }
    }   // !fastPeri

have_version_fast:
    b->TxTimeout100ns = 0;
    Phase(L"bt-rampatch");
    st = LoadFile(L"brhbtfw20.tlv", &fw, &fwLen);
    if (!NT_SUCCESS(st)) { RegDw(L"FwLoadStatus", (ULONG)st); Phase(L"bt-rampatch-missing"); return FALSE; }
    RegDw(L"RampatchLen", fwLen);
    if (fwLen >= 24 && b->PatchVer == (ULONG)(fw[20] | (fw[21] << 8))) {
        RegDw(L"RampatchSkipped", b->PatchVer);   // chip kept power: patch already resident
    } else if (!Download(b, fw, fwLen, TRUE)) { ExFreePool(fw); Phase(L"bt-rampatch-failed"); return FALSE; }
    ExFreePool(fw); fw = NULL;
    SleepMs(10);

    Phase(L"bt-board-id");
    {
        UCHAR c = 0x23;
        rl = sizeof(rp);
        if (Cmd(b, 0xFC00, &c, 1, rp, &rl, 1000) && rl >= 5 && rp[0] == 0) bid = ((ULONG)rp[3] << 8) | rp[4];
        RegDw(L"BtBoardId", bid);
    }

    Phase(L"bt-nvm");
    st = STATUS_NOT_FOUND;
    if (bid && bid != 0xFFFF) {
        (void)RtlStringCbPrintfW(nvm, sizeof(nvm), L"brhbtnv20.b%02x", bid);
        st = LoadFile(nvm, &fw, &fwLen);
    }
    if (!NT_SUCCESS(st)) {
        (void)RtlStringCbPrintfW(nvm, sizeof(nvm), L"brhbtnv20.bin");
        st = LoadFile(nvm, &fw, &fwLen);
    }
    if (!NT_SUCCESS(st)) { RegDw(L"FwLoadStatus", (ULONG)st); Phase(L"bt-nvm-missing"); return FALSE; }
    RegSz(L"NvmFile", nvm);
    if (nvmBaud == 0x11) { nvmBaudHz = 3200000; nvmClk = 51200000; }
    else if (nvmBaud == 0x0E) { nvmBaudHz = 3000000; nvmClk = 48000000; }
    else if (nvmBaud == 0x0A) { nvmBaudHz = 921600; nvmClk = 14745600; }
    else nvmBaud = 0;
    PatchNvm(fw, fwLen, nvmBaud ? nvmBaud : baudIdx);
    { ULONG nd = RegRd(L"NvmDelayMs", 0); if (nd) SleepMs(nd); }
    if (!Download(b, fw, fwLen, FALSE)) { ExFreePool(fw); Phase(L"bt-nvm-failed"); return FALSE; }
    ExFreePool(fw);

    Phase(L"bt-logging-off");
    {
        UCHAR c[2] = { 0x14, 0x00 };
        rl = sizeof(rp);
        (void)Cmd(b, 0xFC17, c, 2, rp, &rl, 1000);
    }
    Phase(L"bt-reset");
    if (nvmBaud && baudIdx == 0) {
        // chip should come out of HCI_Reset at the NVM rate. Capture what it says at the old rate first.
        UCHAR raw[64], rcmd[4] = { HCI_CMD_PKT, 0x03, 0x0C, 0x00 };
        ULONG got = 0, i;
        Pump(b);
        b->SetupHead = b->SetupTail = 0;
        if (!UartTx(b, rcmd, sizeof(rcmd))) { Phase(L"bt-reset-failed"); return FALSE; }
        for (i = 0; i < 100 && got < sizeof(raw); i++) { got += UartRx(b, raw + got, sizeof(raw) - got); SleepMs(1); }
        RegDw(L"NvmResetOldBytes", got);
        if (got) RegBin(L"NvmResetOldRaw", raw, got > 32 ? 32 : got);
        UartStopRx(b);
        if (!SetSeClock(b, nvmClk)) { Phase(L"bt-baud-failed"); return FALSE; }
        UartSetBaud(b, nvmBaudHz);
        b->PState = 0;
        UartStartRx(b);
        got = 0;
        for (i = 0; i < 300 && got < sizeof(raw); i++) { got += UartRx(b, raw + got, sizeof(raw) - got); SleepMs(1); }
        RegDw(L"NvmResetNewBytes", got);
        if (got) RegBin(L"NvmResetNewRaw", raw, got > 32 ? 32 : got);
        b->SetupHead = b->SetupTail = 0;
        // prove the new rate: HCI_Read_Local_Version
        rl = sizeof(rp);
        if (Cmd(b, 0x1001, NULL, 0, rp, &rl, 1000) && rl >= 1 && rp[0] == 0) {
            RegDw(L"BaudActive", nvmBaudHz);
            RegDw(L"NvmBaudOk", nvmBaudHz);
        } else {
            RegDw(L"NvmBaudOk", 0);
            UartStopRx(b);
            (void)SetSeClock(b, 7372800);
            UartSetBaud(b, 115200);
            b->PState = 0;
            UartStartRx(b);
            SleepMs(10);
            Pump(b);
            b->SetupHead = b->SetupTail = 0;
            rl = sizeof(rp);
            if (!Cmd(b, 0x1001, NULL, 0, rp, &rl, 1000)) { Phase(L"bt-nvm-baud-lost"); return FALSE; }
            RegDw(L"BaudActive", 115200);
        }
    } else {
        ULONG tries;
        BOOLEAN ok = FALSE;
        for (tries = 0; tries < 3 && !ok; tries++) {
            ULONG rx0 = b->RxBytes, st0 = b->Stray;
            rl = sizeof(rp);
            ok = Cmd(b, 0x0C03, NULL, 0, rp, &rl, 2000) && rl >= 1 && rp[0] == 0;
            if (!ok) {
                UCHAR w = 0xFD, raw[32];
                ULONG got = 0, i;
                RegDw(L"ResetFailRx", b->RxBytes - rx0); RegDw(L"ResetFailStray", b->Stray - st0);
                RegDw(L"ResetFailRl", rl); RegDw(L"ResetFailSt", rl ? rp[0] : 0xFFFF);
                // chip may have dropped into in-band sleep behind the peripheral core: wake it, then retry
                (void)UartTx(b, &w, 1);
                for (i = 0; i < 50 && got < sizeof(raw); i++) { got += UartRx(b, raw + got, sizeof(raw) - got); SleepMs(1); }
                if (got) RegBin(L"ResetWakeRaw", raw, got);
                b->PState = 0;
                Pump(b);
                b->SetupHead = b->SetupTail = 0;
            }
        }
        RegDw(L"ResetTries", tries);
        if (!ok) { Phase(L"bt-reset-failed"); return FALSE; }
    }

    Phase(L"bt-bdaddr");
    (void)RegRaw(L"BdAddr", REG_BINARY, bd, 6);
    rl = sizeof(rp);
    if (!Cmd(b, 0xFC14, bd, 6, rp, &rl, 1000)) RegDw(L"BdAddrFailed", 1);
    rl = sizeof(rp);
    if (Cmd(b, 0x1009, NULL, 0, rp, &rl, 1000) && rl >= 7) RegBin(L"BdAddrRead", rp + 1, 6);  // HCI_Read_BD_ADDR
    Phase(L"bt-ready");
    return TRUE;
}

// ---------------------------------------------------------------- worker
static VOID Probe(NXBT *b)
{
    ULONG n;
    RegDw(L"ProbeVote", Rd(b->Gcc, GCC_VOTE));
    RegDw(L"ProbeS6Cbcr", Rd(b->Gcc, GCC_S6_CBCR));
    RegDw(L"ProbeS6Rcg", Rd(b->Gcc, GCC_S6_RCG));
    RegDw(L"ProbeS6Cfg", Rd(b->Gcc, GCC_S6_RCG + 4));
    RegDw(L"ProbeSahb", Rd(b->Gcc, GCC_W2_SAHB));
    RegDw(L"ProbeMahb", Rd(b->Gcc, GCC_W2_MAHB));
    RegDw(L"ProbeCore", Rd(b->Gcc, GCC_W2_CORE));
    for (n = 24; n <= 27; n++) {
        WCHAR name[24];
        (void)RtlStringCbPrintfW(name, sizeof(name), L"ProbeGpio%luCfg", n);
        RegDw(name, Rd(b->Tlmm, TLMM_GPIO(n)));
        (void)RtlStringCbPrintfW(name, sizeof(name), L"ProbeGpio%luIo", n);
        RegDw(name, Rd(b->Tlmm, TLMM_GPIO(n) + 4));
    }
    RegDw(L"ProbeGpio18Cfg", Rd(b->Tlmm, TLMM_GPIO(18)));
    RegDw(L"ProbeGpio18Io", Rd(b->Tlmm, TLMM_GPIO(18) + 4));   // SW_CTRL from the BT chip
    if (!(Rd(b->Gcc, GCC_W2_SAHB) & 0x80000000UL) && !(Rd(b->Gcc, GCC_W2_CORE) & 0x80000000UL)) {
        RegDw(L"ProbeSeFwRev", Rd(b->Se, GENI_FW_REVISION_RO));
        RegDw(L"ProbeSeStatus", Rd(b->Se, SE_GENI_STATUS));
        if (b->Qup) RegDw(L"ProbeQupVer", Rd(b->Qup, 4));
    }
    Phase(L"probe-done");
}

static VOID Worker(PVOID Ctx)
{
    NXBT *b = Ctx;
    ULONG delay = RegRd(L"StartDelayMs", 500);

    RegDw(L"Version", 0x0001003E);
    KeQuerySystemTimePrecise(&g_PhaseStart);
    Phase(L"worker-start");
    SleepMs(delay);   // let nxkeys raise BT_EN and nxtouch finish its RPMh votes
    if (b->Stop) goto out;
    if (b->Mode == 1) { Probe(b); goto out; }

    Phase(L"bcm-vote");
    if (VoteQup2Bcms() & 1) { Phase(L"bcm-qup2-failed"); goto out; }
    Phase(L"clocks");
    if (!ClocksOn(b)) { Phase(L"clocks-failed"); goto out; }
    PinsOn(b);
    if (RegRd(L"PmicDumpReq", 0)) PmicDump();
    if (RegRd(L"CmdDbReq", 0)) CmdDbDump();
    if (b->Mode == 3) { Phase(L"bt-en-cycle"); BtPowerCycle(); }
    RegDw(L"Gpio18Io", Rd(b->Tlmm, TLMM_GPIO(18) + 4));
    if (b->Qup == NULL) b->Qup = MapIo(QUP2_PA, QUP2_SIZE);
    Phase(L"uart-init");
    if (!UartInit(b)) goto out;

    if (b->Mode == 4) {
        // host-only baud measurement in GENI internal loopback (TX->RX, nothing reaches the chip)
        static const ULONG clk[] = { 7372800, 14745600, 32000000, 48000000, 51200000, 64000000 };
        static const ULONG baud[] = { 115200, 921600, 2000000, 3000000, 3200000, 4000000 };
        static UCHAR buf[2000];
        ULONG res[6][3], k, i;
        LARGE_INTEGER t0, t1;
        Phase(L"baud-measure");
        for (i = 0; i < sizeof(buf); i++) buf[i] = (UCHAR)(0x55 ^ i);
        Wr(b->Se, SE_UART_LOOPBACK_CFG, 1);
        Wr(b->Se, SE_UART_TX_TRANS_CFG, 2);   // UART_CTS_MASK: ignore the chip's CTS while measuring
        for (k = 0; k < 6; k++) {
            ULONG n = (k == 0) ? 200 : sizeof(buf), got = 0;
            UCHAR rx[64];
            UartStopRx(b);
            res[k][0] = SetSeClock(b, clk[k]);
            UartSetBaud(b, baud[k]);
            UartStartRx(b);
            KeQuerySystemTimePrecise(&t0);
            if (!UartTx(b, buf, n)) { RegDw(L"BaudMeasureFailK", k); }
            KeQuerySystemTimePrecise(&t1);
            got = UartRx(b, rx, sizeof(rx));   // drain
            {   // RX integrity: 24 bytes fit the RX FIFO
                UCHAR tx[24], r2[64];
                ULONG g2 = 0, ok = 0, j;
                for (j = 0; j < sizeof(tx); j++) tx[j] = (UCHAR)(0x04 + 37 * j);
                (void)UartTx(b, tx, sizeof(tx));
                for (j = 0; j < 20 && g2 < sizeof(tx); j++) { g2 += UartRx(b, r2 + g2, sizeof(r2) - g2); SleepMs(1); }
                for (j = 0; j < sizeof(tx) && j < g2; j++) if (r2[j] == tx[j]) ok++;
                got = (g2 << 16) | ok;
                if (k == 4) RegBin(L"Rx32Raw", r2, g2 > 24 ? 24 : g2);
            }
            // measured bit rate: n bytes * 10 bits / elapsed (100 ns units)
            res[k][1] = (ULONG)((t1.QuadPart - t0.QuadPart) / 10);   // us
            res[k][2] = res[k][1] ? (ULONG)((ULONGLONG)n * 10 * 1000000 / res[k][1]) : 0;
            res[k][0] |= got << 8;   // [31:24]=rx bytes, [15:8]=matching bytes
        }
        Wr(b->Se, SE_UART_LOOPBACK_CFG, 0);
        Wr(b->Se, SE_UART_TX_TRANS_CFG, 0);
        RegBin(L"BaudMeasure", res, sizeof(res));
        UartStopRx(b);
        (void)SetSeClock(b, 7372800);
        UartSetBaud(b, 115200);
        Phase(L"baud-measured");
        goto out;
    }
    if (b->Mode == 2) {
        UCHAR dump[256];
        ULONG n = 0, i;
        UCHAR f[5] = { HCI_CMD_PKT, 0x00, 0xFC, 0x01, 0x19 };
        Phase(L"uart-test");
        (void)UartTx(b, f, sizeof(f));
        for (i = 0; i < 500 && n < sizeof(dump); i++) { n += UartRx(b, dump + n, sizeof(dump) - n); SleepMs(1); }
        RegDw(L"TestRxLen", n);
        if (n) RegBin(L"TestRx", dump, n);
        RegDw(L"TestSeStatus", Rd(b->Se, SE_GENI_STATUS));
        RegDw(L"TestSIrq", Rd(b->Se, SE_GENI_S_IRQ_STATUS));
        RegDw(L"TestMIrq", Rd(b->Se, SE_GENI_M_IRQ_STATUS));
        Phase(n ? L"uart-test-rx" : L"uart-test-silent");
        goto out;
    }

    BOOLEAN timerOn = FALSE;
    BOOLEAN setupOk = FALSE;
    ULONG attempt;
    (void)ExSetTimerResolution(10000, TRUE);
    timerOn = TRUE;
    InterlockedExchange(&b->TimerOn, 1); InterlockedExchange(&b->PollFast, 1);
    /* The controller occasionally drops a rampatch segment/CC at 115200 baud
       (~1 in 3 boots in cleanroom tests).  Toggle BT_EN, reset the GENI/UART
       state and retry the whole bring-up from the boot ROM instead of leaving
       Bluetooth dead until the next reboot. */
    { ULONG maxAtt = RegRd(L"MaxAttempts", 3); if (maxAtt < 1) maxAtt = 1; if (maxAtt > 3) maxAtt = 3;
    for (attempt = 0; attempt < maxAtt && !setupOk; attempt++) {
        if (attempt) {
            RegDw(L"SetupRetry", attempt);
            b->PState = 0; b->PHave = 0; b->PNeed = 0; b->PHdr = 0;
            b->SetupHead = b->SetupTail = 0;
            if (b->Mode == 3) BtPowerCycle();
            if (!UartInit(b)) continue;
        }
        setupOk = BtSetup(b);
    }
    }
    RegDw(L"SetupAttempts", attempt);
    if (!setupOk) {
        RegDw(L"Stray", b->Stray); RegDw(L"Overruns", b->Overruns);
        if (b->Stray) RegBin(L"StrayRaw", b->StrayBuf, b->Stray < sizeof(b->StrayBuf) ? b->Stray : sizeof(b->StrayBuf));
        goto res;
    }

    // hand over to the Windows Bluetooth stack
    b->Ring = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(PKT) * RING_SLOTS, 'tbxn');
    if (!b->Ring) { Phase(L"no-memory"); goto res; }
    b->Transport = TRUE;
    g_ScanOn = 0; g_PenAddrState = 0; g_AdvInjected = 0; g_RepMapPatched = 0; g_MtuPatched = 0;
    g_ConnRewrite = 0; g_LastAdvTime.QuadPart = 0; g_LastPenProbe.QuadPart = 0;
    LoadPenAddr();
    {
        CHILD_DESC d;
        WDF_CHILD_IDENTIFICATION_DESCRIPTION_HEADER_INIT(&d.Header, sizeof(d));
        d.Id = 1;
        NTSTATUS st = WdfChildListAddOrUpdateChildDescriptionAsPresent(WdfFdoGetDefaultChildList(b->Device), &d.Header, NULL);
        RegDw(L"ChildAddStatus", (ULONG)st);
    }
    Phase(L"transport");
    {
        /* Idle power: keep 1 ms polling/timer resolution only during setup and
           short active bursts.  Bluetooth HCI is low bandwidth (115200 baud
           here), so idle polling at 10 ms (actual tick when the system timer is
           back at default) is ample; any I/O or RX packet boosts back to 1 ms
           for FastHoldMs.  ExSetTimerResolution is always balanced/released. */
        ULONG idlePoll = RegRd(L"IdlePollMs", 10);
        ULONG fastHold = RegRd(L"FastHoldTicks", 200);
        ULONG idle = 0, lastIo = (ULONG)b->IoTotal, lastRx = b->RxPkts, lastTx = b->Writes;
        if (idlePoll < 2) idlePoll = 2; if (idlePoll > 100) idlePoll = 100;
        if (fastHold < 10) fastHold = 10;
        while (!b->Stop) {
            b->WStep = 1; Pump(b);
            b->WStep = 2; MaybeInjectAdv(b); TryDeliver(b);
            if ((ULONG)b->IoTotal != lastIo || b->RxPkts != lastRx || b->Writes != lastTx) {
                lastIo = (ULONG)b->IoTotal; lastRx = b->RxPkts; lastTx = b->Writes;
                idle = 0;
            } else if (idle < 0x7FFFFFFFUL) idle++;
            if (!timerOn && idle == 0) {
                (void)ExSetTimerResolution(10000, TRUE);
                timerOn = TRUE; InterlockedExchange(&b->TimerOn, 1); InterlockedExchange(&b->PollFast, 1);
            } else if (timerOn && idle >= fastHold) {
                (void)ExSetTimerResolution(0, FALSE);
                timerOn = FALSE; InterlockedExchange(&b->TimerOn, 0); InterlockedExchange(&b->PollFast, 0);
            }
            b->WStep = timerOn ? 3 : 4;
            SleepMs(timerOn ? 1 : idlePoll);
            InterlockedIncrement(&b->Ticks);
        }
        b->WStep = 9;
    }
res:
    if (timerOn) {
        (void)ExSetTimerResolution(0, FALSE);
        InterlockedExchange(&b->TimerOn, 0); InterlockedExchange(&b->PollFast, 0);
    }
out:
    RegDw(L"RxBytes", b->RxBytes); RegDw(L"TxBytes", b->TxBytes);
    PsTerminateSystemThread(STATUS_SUCCESS);
}


// ---------------------------------------------------------------- BT_EN power cycle
// Owner-approved 2026-12-08: BT_EN = PM8550VE SID5 GPIO3 (PPID 0x58A) DIG_OUT_SOURCE_CTL 0x44, 0x80 -> 0x00 -> 0x80.
// Only this register is written. Reads go through the observer channel, the write through the owner channel
// (same mechanism nxkeys uses for its approved 0x00 -> 0x80 write at boot).
#define ARB_CORE  0x0C400000ULL
#define ARB_CFG   0x0C42D000ULL
#define ARB_OBS   0x0C440000ULL
#define ARB_CHNLS 0x0C500000ULL

static BOOLEAN SpmiRead(volatile ULONG *Obs, USHORT Apid, USHORT Addr, UCHAR *Val)
{
    volatile ULONG *ch = (volatile ULONG *)((volatile UCHAR *)Obs + 0x20UL * Apid);
    ULONG st, i;
    WRITE_REGISTER_ULONG((PULONG)ch, (1UL << 27) | (((ULONG)Addr & 0xFFUL) << 4));
    for (i = 0; i < 2000; i++) {
        st = READ_REGISTER_ULONG((PULONG)(ch + 2));
        if (st & 1) { if (st & 0xE) return FALSE; *Val = (UCHAR)READ_REGISTER_ULONG((PULONG)(ch + 6)); return TRUE; }
        KeStallExecutionProcessor(1);
    }
    return FALSE;
}

static BOOLEAN BtEnWrite(USHORT Apid, UCHAR v)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *ch;
    ULONG st = 0, i;
    pa.QuadPart = ARB_CHNLS + 0x1000ULL * Apid;
    ch = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!ch) return FALSE;
    WRITE_REGISTER_ULONG((PULONG)(ch + 4), v);                       // WDATA0
    WRITE_REGISTER_ULONG((PULONG)ch, (0UL << 27) | (0x44UL << 4));     // EXT_WRITEL 1 byte @0x44
    for (i = 0; i < 2000; i++) { st = READ_REGISTER_ULONG((PULONG)(ch + 2)); if (st & 1) break; KeStallExecutionProcessor(5); }
    MmUnmapIoSpace((PVOID)ch, 0x1000);
    return (st & 0xF) == 1;
}

static VOID BtPowerCycle(void)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *core = NULL, *cfg = NULL, *obs = NULL;
    ULONG cnt, i;
    USHORT apid = 0xFFFF;
    UCHAR v0 = 0xEE, v1 = 0xEE, v2 = 0xEE;
    if (!RegRd(L"BtEnCycle", 1)) { RegDw(L"BtEnCyclePhase", 1); return; }
    pa.QuadPart = ARB_CORE; core = MmMapIoSpaceEx(pa, 0x3000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = ARB_CFG;  cfg  = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = ARB_OBS;  obs  = MmMapIoSpaceEx(pa, 0x8000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!core || !cfg || !obs) { RegDw(L"BtEnCyclePhase", 2); goto done; }
    cnt = READ_REGISTER_ULONG((PULONG)&core[1]) & 0x7FF;
    for (i = 0; i < cnt && i < 1024; i++) {
        ULONG map = READ_REGISTER_ULONG((PULONG)&core[(0x2000 / 4) + i]);
        if (map && ((map >> 8) & 0xFFF) == 0x58A && (READ_REGISTER_ULONG((PULONG)&cfg[i]) & 7) == 0) apid = (USHORT)i;
    }
    if (apid == 0xFFFF) { RegDw(L"BtEnCyclePhase", 3); goto done; }
    if (!SpmiRead(obs, apid, 0x44, &v0)) { RegDw(L"BtEnCyclePhase", 4); goto done; }
    // mojito: no userspace nxkeys pre-raises BT_EN; PMIC POR value is 0x00.
    // Allow 0x00 (inactive) as well as 0x80 so the driver can power the chip on.
    if (v0 != 0x80 && v0 != 0x00) { RegDw(L"BtEnCyclePhase", 5); RegDw(L"BtEnCycleBefore", v0); goto done; }
    RegDw(L"BtEnCyclePhase", 6);
    if (!BtEnWrite(apid, 0x00)) { RegDw(L"BtEnCyclePhase", 7); }
    (void)SpmiRead(obs, apid, 0x44, &v1);
    SleepMs(100);
    if (!BtEnWrite(apid, 0x80)) { RegDw(L"BtEnCyclePhase", 8); }
    (void)SpmiRead(obs, apid, 0x44, &v2);
    RegDw(L"BtEnCycleVals", v0 | (v1 << 8) | (v2 << 16));
    if (v2 != 0x80) { (void)BtEnWrite(apid, 0x80); (void)SpmiRead(obs, apid, 0x44, &v2); }
    RegDw(L"BtEnCyclePhase", v2 == 0x80 ? 9 : 10);
    SleepMs(150);   // chip boot
done:
    if (core) MmUnmapIoSpace((PVOID)core, 0x3000);
    if (cfg)  MmUnmapIoSpace((PVOID)cfg, 0x1000);
    if (obs)  MmUnmapIoSpace((PVOID)obs, 0x8000);
}


// Read-only PMIC survey (observer reads only): per channel PPID, TYPE 0x04, SUBTYPE 0x05, STATUS1 0x08, EN_CTL 0x46.
static VOID PmicDump(void)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *core = NULL, *obs = NULL;
    UCHAR *out = NULL;
    ULONG cnt, i, n = 0;
    pa.QuadPart = ARB_CORE; core = MmMapIoSpaceEx(pa, 0x3000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = ARB_OBS;  obs  = MmMapIoSpaceEx(pa, 0x8000, PAGE_READWRITE | PAGE_NOCACHE);
    out = ExAllocatePool2(POOL_FLAG_NON_PAGED, 1024 * 9, 'dPxN');
    if (!core || !obs || !out) { RegDw(L"PmicDumpPhase", 2); goto done; }
    cnt = READ_REGISTER_ULONG((PULONG)&core[1]) & 0x7FF;
    for (i = 0; i < cnt && i < 1024; i++) {
        ULONG map = READ_REGISTER_ULONG((PULONG)&core[(0x2000 / 4) + i]);
        USHORT ppid = (USHORT)((map >> 8) & 0xFFF);
        UCHAR t = 0xEE, st = 0xEE, s1 = 0xEE, en = 0xEE;
        if (!map) continue;
        if (!SpmiRead(obs, (USHORT)i, 0x04, &t)) t = 0xEE;
        (void)SpmiRead(obs, (USHORT)i, 0x05, &st);
        (void)SpmiRead(obs, (USHORT)i, 0x08, &s1);
        (void)SpmiRead(obs, (USHORT)i, 0x46, &en);
        {   UCHAR vl = 0, vh = 0, md = 0, *o = out + n * 9;
            if (t == 0x1C || t == 0x04) {   // regulator: VSET_LB/UB 0x40/0x41 (mV), MODE 0x45
                (void)SpmiRead(obs, (USHORT)i, 0x40, &vl);
                (void)SpmiRead(obs, (USHORT)i, 0x41, &vh);
                (void)SpmiRead(obs, (USHORT)i, 0x45, &md);
            }
            o[0] = (UCHAR)ppid; o[1] = (UCHAR)(ppid >> 8); o[2] = t; o[3] = st; o[4] = s1; o[5] = en;
            o[6] = vl; o[7] = vh; o[8] = md;
        }
        n++;
    }
    RegBin(L"PmicDump", out, n * 9);
    RegDw(L"PmicDumpPhase", 9);
done:
    if (out) ExFreePoolWithTag(out, 'dPxN');
    if (core) MmUnmapIoSpace((PVOID)core, 0x3000);
    if (obs)  MmUnmapIoSpace((PVOID)obs, 0x8000);
}


// Read-only copy of the AOP cmd-db (RPMh resource name -> address table), as Linux cmd-db.c reads it.
static VOID CmdDbDump(void)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *m;
    UCHAR *out;
    ULONG i;
    pa.QuadPart = 0x81C60000ULL;
    m = (volatile UCHAR *)MmMapIoSpaceEx(pa, 0x4000, PAGE_READONLY | PAGE_NOCACHE);
    if (!m) { RegDw(L"CmdDbPhase", 2); return; }
    out = ExAllocatePool2(POOL_FLAG_NON_PAGED, 0x4000, 'dPxN');
    if (out) {
        for (i = 0; i < 0x4000; i += 4) *(ULONG *)(out + i) = READ_REGISTER_ULONG((PULONG)(m + i));
        RegBin(L"CmdDb", out, 0x4000);
        ExFreePoolWithTag(out, 'dPxN');
        RegDw(L"CmdDbPhase", 9);
    }
    MmUnmapIoSpace((PVOID)m, 0x4000);
}

// ---------------------------------------------------------------- stats flush (passive timer, independent of worker)
static VOID StatTimer(WDFTIMER Timer)
{
    NXBT *b = GetBt(WdfTimerGetParentObject(Timer));
    ULONG ms = RegRd(L"StatMs", 30000);
    RegDw(L"Ticks", (ULONG)b->Ticks); RegDw(L"WStep", (ULONG)b->WStep);
    RegDw(L"TimerOn", (ULONG)b->TimerOn); RegDw(L"PollFast", (ULONG)b->PollFast);
    RegDw(L"RxBytes", b->RxBytes); RegDw(L"TxBytes", b->TxBytes);
    RegDw(L"RxPkts", b->RxPkts); RegDw(L"Dropped", b->Dropped);
    RegDw(L"EvtDelivered", b->EvtDelivered); RegDw(L"AclDelivered", b->AclDelivered);
    RegDw(L"Writes", b->Writes); RegDw(L"Reads", b->Reads);
    RegDw(L"Overruns", b->Overruns); RegDw(L"Stray", b->Stray); RegDw(L"BadIoctl", b->BadIoctl);
    RegDw(L"IoTotal", (ULONG)b->IoTotal); RegDw(L"ChildD0", (ULONG)b->ChildD0); RegDw(L"ChildD0Exit", (ULONG)b->ChildD0Exit);
    RegDw(L"RCount", b->RCount);
    RegDw(L"PenShimActive", (ULONG)g_PenShim); RegDw(L"PenState", (ULONG)g_PenAddrState);
    RegDw(L"AdvInjected", (ULONG)g_AdvInjected); RegDw(L"RepMapPatched", (ULONG)g_RepMapPatched);
    RegDw(L"MtuPatched", (ULONG)g_MtuPatched);
    if (b->IoLogN) RegBin(L"IoLog", b->IoLog, (ULONG)b->IoLogN * 16);
    if (b->PnpLogN) RegBin(L"PnpLog", b->PnpLog, (ULONG)(b->PnpLogN > 48 ? 48 : b->PnpLogN));
    if (b->QiLogN) RegBin(L"QiLog", b->QiLog, (ULONG)(b->QiLogN > 8 ? 8 : b->QiLogN) * 20);
    if (ms < 1000) ms = 1000;
    if (ms <= 3600000) (void)WdfTimerStart(Timer, WDF_REL_TIMEOUT_IN_MS(ms));
}

static NTSTATUS ChildD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Prev)
{
    NXBT *b = GetPdo(Device)->Bt;
    UNREFERENCED_PARAMETER(Prev);
    if (b) InterlockedIncrement(&b->ChildD0);
    return STATUS_SUCCESS;
}
static NTSTATUS ChildD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    NXBT *b = GetPdo(Device)->Bt;
    UNREFERENCED_PARAMETER(Target);
    if (b) InterlockedIncrement(&b->ChildD0Exit);
    return STATUS_SUCCESS;
}

// ---------------------------------------------------------------- child (MS_BTHX_BTHMINI) I/O
static VOID ChildIoctl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutLen, size_t InLen, ULONG Code)
{
    NXBT *b = GetPdo(WdfIoQueueGetDevice(Queue))->Bt;
    PIRP irp = WdfRequestWdmGetIrp(Request);
    PIO_STACK_LOCATION sl = IoGetCurrentIrpStackLocation(irp);
    PVOID in = sl->Parameters.DeviceIoControl.Type3InputBuffer;
    PVOID out = irp->UserBuffer;
    NTSTATUS st = STATUS_SUCCESS;
    ULONG_PTR info = 0;
    {
        LONG n = InterlockedIncrement(&b->IoTotal) - 1;
        if (n < 24) {
            b->IoLog[n][0] = ((ULONG)sl->MajorFunction << 24) | (ULONG)n;
            b->IoLog[n][1] = Code; b->IoLog[n][2] = (ULONG)InLen; b->IoLog[n][3] = (ULONG)OutLen;
            InterlockedExchange(&b->IoLogN, n + 1);
        }
    }

    switch (Code) {
    case IOCTL_BTHX_GET_VERSION:
        if (!out || OutLen < sizeof(BTHX_VERSION)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        ((PBTHX_VERSION)out)->Version = BTHX_DDI_VERSION_1;
        info = sizeof(BTHX_VERSION);
        break;
    case IOCTL_BTHX_SET_VERSION:
        if (in && InLen >= sizeof(BTHX_VERSION)) RegDw(L"BthxSetVersion", ((PBTHX_VERSION)in)->Version);
        break;
    case IOCTL_BTHX_QUERY_CAPABILITIES:
        if (!out || OutLen < sizeof(BTHX_CAPABILITIES)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        {
            PBTHX_CAPABILITIES c = out;
            RtlZeroMemory(c, sizeof(*c));
            c->MaxAclTransferInSize = 1021 + 4;
            // BthMini's PrepareHardware rejects anything but HCI-bypass SCO with exactly one channel.
            c->ScoSupport = ScoSupportHCIBypass;
            c->MaxScoChannels = 1;
            c->IsDeviceIdleCapable = FALSE;
            c->IsDeviceWakeCapable = FALSE;
            info = sizeof(*c);
        }
        break;
    case IOCTL_BTHX_WRITE_HCI: {
        PBTHX_HCI_READ_WRITE_CONTEXT ctx = in;
        UCHAR f[PKT_MAX + 1];
        if (!ctx || InLen < (size_t)FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) ||
            ctx->DataLen > PKT_MAX || InLen < FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + (size_t)ctx->DataLen ||
            (ctx->Type != HciPacketCommand && ctx->Type != HciPacketAclData)) {
            st = STATUS_INVALID_PARAMETER; b->BadIoctl++; break;
        }
        USHORT cmdOp = 0;
        BOOLEAN isCmd = (ctx->Type == HciPacketCommand && ctx->DataLen >= 3);
        if (isCmd) cmdOp = ctx->Data[0] | (ctx->Data[1] << 8);
        if (isCmd && (cmdOp == 0x200C || cmdOp == 0x2042) && ctx->DataLen >= 4 && ctx->Data[2] >= 1)
            InterlockedExchange(&g_ScanOn, ctx->Data[3] ? 1 : 0);

        f[0] = ctx->Type;
        RtlCopyMemory(f + 1, ctx->Data, ctx->DataLen);
        ULONG txLen = ctx->DataLen + 1;
        BOOLEAN skipTx = FALSE;

        if (isCmd && g_PenAddrState == 1 && g_PenShim) {
            if (cmdOp == 0x2006 || cmdOp == 0x2007 || cmdOp == 0x2008 || cmdOp == 0x2009 ||
                cmdOp == 0x200A || cmdOp == 0x200B || cmdOp == 0x200C) {
                // Legacy LE scan/advertising commands poison extended-mode commands
                // on this controller; shadow their completions while pen shim is on.
                if (cmdOp == 0x2007) {
                    UCHAR ev[7] = { 0x0E, 0x05, 0x01, 0x07, 0x20, 0x00, 0x0F };
                    Deliver(b, HCI_EVT_PKT, ev, sizeof(ev));
                } else {
                    UCHAR ev[6] = { 0x0E, 0x04, 0x01, (UCHAR)(cmdOp & 0xFF), (UCHAR)(cmdOp >> 8), 0x00 };
                    Deliver(b, HCI_EVT_PKT, ev, sizeof(ev));
                }
                skipTx = TRUE;
            } else if (cmdOp == 0x200D && ctx->DataLen >= 28 && ctx->Data[8] == 0) {
                BOOLEAN match = TRUE; ULONG i;
                for (i = 0; i < 6; i++) if (ctx->Data[9 + i] != g_PenAddr[i]) { match = FALSE; break; }
                if (match) {
                    f[0] = HCI_CMD_PKT;
                    f[1] = 0x43; f[2] = 0x20; f[3] = 0x1A;      // LE Extended Create Connection, plen 26
                    f[4] = ctx->Data[7];                        // initiating filter policy
                    f[5] = ctx->Data[15];                       // own address type
                    f[6] = ctx->Data[8];                        // peer address type
                    RtlCopyMemory(f + 7, ctx->Data + 9, 6);     // peer address
                    f[13] = 0x01;                               // initiating PHY: 1M
                    f[14] = ctx->Data[3]; f[15] = ctx->Data[4]; // scan interval
                    f[16] = ctx->Data[5]; f[17] = ctx->Data[6]; // scan window
                    f[18] = ctx->Data[16]; f[19] = ctx->Data[17]; // conn interval min
                    f[20] = ctx->Data[18]; f[21] = ctx->Data[19]; // conn interval max
                    f[22] = ctx->Data[20]; f[23] = ctx->Data[21]; // conn latency
                    f[24] = ctx->Data[22]; f[25] = ctx->Data[23]; // supervision timeout
                    f[26] = ctx->Data[24]; f[27] = ctx->Data[25]; // min CE length
                    f[28] = ctx->Data[26]; f[29] = ctx->Data[27]; // max CE length
                    txLen = 30;
                    InterlockedExchange(&g_ConnRewrite, 1);
                }
            }
        }
        if (!skipTx && ctx->Type == HciPacketAclData && ctx->DataLen >= 11 &&
            g_PenAddrState == 1 && g_PenShim) {
            ULONG l2 = ctx->Data[4] | (ctx->Data[5] << 8);
            USHORT cid = ctx->Data[6] | (ctx->Data[7] << 8);
            if (cid == 4 && l2 >= 3 && ctx->Data[8] == 0x03) {
                // Keep both ATT peers at MTU 23 so Windows' long-read steps in
                // 22-byte offsets matching the pen's Read Responses.
                f[10] = 0x17; f[11] = 0x00;
                InterlockedIncrement(&g_MtuPatched);
            }
        }
        if (!skipTx) {
            ExAcquireFastMutex(&b->TxLock);
            BOOLEAN ok = UartTx(b, f, txLen);
            ExReleaseFastMutex(&b->TxLock);
            b->Writes++;
            if (!ok) st = STATUS_IO_DEVICE_ERROR;
            else info = FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + ctx->DataLen;
        } else {
            info = FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + ctx->DataLen;
        }
        break;
    }
    case IOCTL_BTHX_READ_HCI: {
        UCHAR t = 0;
        if (in && InLen >= 1 && (((PUCHAR)in)[0] == HciPacketEvent || ((PUCHAR)in)[0] == HciPacketAclData)) t = ((PUCHAR)in)[0];
        else if (in && InLen >= 5 && (((PUCHAR)in)[4] == HciPacketEvent || ((PUCHAR)in)[4] == HciPacketAclData)) t = ((PUCHAR)in)[4];
        else if (out && OutLen >= 5 && (((PBTHX_HCI_READ_WRITE_CONTEXT)out)->Type == HciPacketEvent ||
                                        ((PBTHX_HCI_READ_WRITE_CONTEXT)out)->Type == HciPacketAclData))
            t = ((PBTHX_HCI_READ_WRITE_CONTEXT)out)->Type;
        if (!b->Reads) { RegDw(L"FirstReadInLen", (ULONG)InLen); RegDw(L"FirstReadOutLen", (ULONG)OutLen); RegDw(L"FirstReadType", t); }
        b->Reads++;
        if (!t) { st = STATUS_INVALID_PARAMETER; b->BadIoctl++; break; }
        st = WdfRequestForwardToIoQueue(Request, t == HciPacketEvent ? b->EvtQueue : b->AclQueue);
        if (NT_SUCCESS(st)) { TryDeliver(b); return; }
        break;
    }
    default:
        b->BadIoctl++;
        RegDw(L"LastBadIoctl", Code);
        st = STATUS_NOT_SUPPORTED;
        break;
    }
    WdfRequestCompleteWithInformation(Request, st, info);
}

static NTSTATUS ChildPnpPre(WDFDEVICE Device, PIRP Irp)
{
    NXBT *b = GetPdo(Device)->Bt;
    PIO_STACK_LOCATION sl = IoGetCurrentIrpStackLocation(Irp);
    if (b) {
        LONG n = InterlockedIncrement(&b->PnpLogN) - 1;
        if (n < 48) b->PnpLog[n] = sl->MinorFunction; else InterlockedExchange(&b->PnpLogN, 48);
        if (sl->MinorFunction == IRP_MN_QUERY_INTERFACE && sl->Parameters.QueryInterface.InterfaceType) {
            LONG q = InterlockedIncrement(&b->QiLogN) - 1;
            if (q < 8) {
                RtlCopyMemory(b->QiLog[q], sl->Parameters.QueryInterface.InterfaceType, 16);
                *(USHORT *)&b->QiLog[q][16] = sl->Parameters.QueryInterface.Size;
                *(USHORT *)&b->QiLog[q][18] = sl->Parameters.QueryInterface.Version;
            } else InterlockedExchange(&b->QiLogN, 8);
        }
    }
    IoSkipCurrentIrpStackLocation(Irp);
    return WdfDeviceWdmDispatchPreprocessedIrp(Device, Irp);
}

static NTSTATUS CreateChild(WDFCHILDLIST List, PWDF_CHILD_IDENTIFICATION_DESCRIPTION_HEADER Desc, PWDFDEVICE_INIT Init)
{
    DECLARE_CONST_UNICODE_STRING(devId, L"NXBT\\BTHMINI");
    DECLARE_CONST_UNICODE_STRING(hwId, L"MS_BTHX_BTHMINI");
    DECLARE_CONST_UNICODE_STRING(instId, L"0");
    DECLARE_CONST_UNICODE_STRING(text, L"NX789J Bluetooth (UART)");
    DECLARE_CONST_UNICODE_STRING(loc, L"QUP2 SE6");
    WDF_OBJECT_ATTRIBUTES a;
    WDF_IO_QUEUE_CONFIG qc;
    WDFDEVICE child;
    NXBT *b = GetBt(WdfChildListGetDevice(List));
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Desc);

    st = WdfPdoInitAssignDeviceID(Init, &devId); if (!NT_SUCCESS(st)) return st;
    st = WdfPdoInitAddHardwareID(Init, &hwId); if (!NT_SUCCESS(st)) return st;
    st = WdfPdoInitAddHardwareID(Init, &devId); if (!NT_SUCCESS(st)) return st;
    st = WdfPdoInitAssignInstanceID(Init, &instId); if (!NT_SUCCESS(st)) return st;
    st = WdfPdoInitAddDeviceText(Init, &text, &loc, 0x409); if (!NT_SUCCESS(st)) return st;
    WdfPdoInitSetDefaultLocale(Init, 0x409);
    st = WdfDeviceInitAssignWdmIrpPreprocessCallback(Init, ChildPnpPre, IRP_MJ_PNP, NULL, 0);
    if (!NT_SUCCESS(st)) return st;
    {
        WDF_PNPPOWER_EVENT_CALLBACKS cp;
        WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&cp);
        cp.EvtDeviceD0Entry = ChildD0Entry;
        cp.EvtDeviceD0Exit = ChildD0Exit;
        WdfDeviceInitSetPnpPowerEventCallbacks(Init, &cp);
    }

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, PDO_CTX);
    a.ExecutionLevel = WdfExecutionLevelPassive;
    st = WdfDeviceCreate(&Init, &a, &child);
    if (!NT_SUCCESS(st)) return st;
    GetPdo(child)->Bt = b;

    // BthMini sends IOCTL_BTHX_GET_VERSION synchronously from its AddDevice, i.e. before this PDO is
    // started. A power-managed queue would hold it until D0, which never comes: PnP deadlock.
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc, WdfIoQueueDispatchParallel);
    qc.PowerManaged = WdfFalse;
    qc.EvtIoDeviceControl = ChildIoctl;
    qc.EvtIoInternalDeviceControl = ChildIoctl;
    st = WdfIoQueueCreate(child, &qc, WDF_NO_OBJECT_ATTRIBUTES, NULL);
    if (!NT_SUCCESS(st)) return st;

    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchManual);
    qc.PowerManaged = WdfFalse;
    st = WdfIoQueueCreate(child, &qc, WDF_NO_OBJECT_ATTRIBUTES, &b->EvtQueue);
    if (!NT_SUCCESS(st)) return st;
    st = WdfIoQueueCreate(child, &qc, WDF_NO_OBJECT_ATTRIBUTES, &b->AclQueue);
    RegDw(L"ChildCreateStatus", (ULONG)st);
    return st;
}

// ---------------------------------------------------------------- FDO
static NTSTATUS BtPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Xlat)
{
    NXBT *b = GetBt(Device);
    UNREFERENCED_PARAMETER(Raw); UNREFERENCED_PARAMETER(Xlat);
    b->Mode = RegRd(L"Mode", 0);
    RegDw(L"ModeSeen", b->Mode);
    if (!b->Mode) { Phase(L"off"); return STATUS_SUCCESS; }
    b->Gcc = MapIo(GCC_PA, GCC_SIZE);
    b->Tlmm = MapIo(TLMM_PA, TLMM_SIZE);
    b->Se = MapIo(SE_PA, SE_SIZE);
    if (!b->Gcc || !b->Tlmm || !b->Se) { UnmapAll(b); Phase(L"map-failed"); b->Mode = 0; }
    return STATUS_SUCCESS;
}

static NTSTATUS BtRelease(WDFDEVICE Device, WDFCMRESLIST Xlat)
{
    UNREFERENCED_PARAMETER(Xlat);
    if (!GetBt(Device)->ThreadStuck) UnmapAll(GetBt(Device));   // a stuck worker may still touch MMIO
    return STATUS_SUCCESS;
}

static NTSTATUS BtD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Prev)
{
    NXBT *b = GetBt(Device);
    HANDLE h;
    UNREFERENCED_PARAMETER(Prev);
    if (!b->Mode || b->Thread) return STATUS_SUCCESS;
    b->Stop = 0;
    if (NT_SUCCESS(PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, b))) {
        (void)ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&b->Thread, NULL);
        ZwClose(h);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS BtD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    NXBT *b = GetBt(Device);
    UNREFERENCED_PARAMETER(Target);
    if (b->Thread) {
        LARGE_INTEGER to;
        to.QuadPart = -50000000LL;   // 5 s: never hang PnP/shutdown on a stuck worker
        InterlockedExchange(&b->Stop, 1);
        if (KeWaitForSingleObject(b->Thread, Executive, KernelMode, FALSE, &to) == STATUS_TIMEOUT) {
            b->ThreadStuck = 1;
            RegDw(L"ThreadStuck", (ULONG)b->WStep | 0x100);
        } else {
            ObDereferenceObject(b->Thread);
            b->Thread = NULL;
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS BtAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_CHILD_LIST_CONFIG cl;
    WDF_OBJECT_ATTRIBUTES a;
    WDFDEVICE dev;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Driver);

    WdfDeviceInitSetDeviceType(Init, FILE_DEVICE_BUS_EXTENDER);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = BtPrepare;
    pnp.EvtDeviceReleaseHardware = BtRelease;
    pnp.EvtDeviceD0Entry = BtD0Entry;
    pnp.EvtDeviceD0Exit = BtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);

    WDF_CHILD_LIST_CONFIG_INIT(&cl, sizeof(CHILD_DESC), CreateChild);
    WdfFdoInitSetDefaultChildListConfig(Init, &cl, WDF_NO_OBJECT_ATTRIBUTES);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, NXBT);
    st = WdfDeviceCreate(&Init, &a, &dev);
    if (!NT_SUCCESS(st)) { RegDw(L"AddStatus", (ULONG)st); return st; }
    NXBT *b = GetBt(dev);
    RtlZeroMemory(b, sizeof(*b));
    b->Device = dev;
    b->Sampling = 16;
    ExInitializeFastMutex(&b->TxLock);
    KeInitializeSpinLock(&b->Lock);
    gBt = b;
    {
        WDF_TIMER_CONFIG tc;
        WDF_OBJECT_ATTRIBUTES ta;
        WDF_TIMER_CONFIG_INIT(&tc, StatTimer);   // passive timers must be one-shot; re-armed in the callback
        tc.AutomaticSerialization = FALSE;
        WDF_OBJECT_ATTRIBUTES_INIT(&ta);
        ta.ParentObject = dev;
        ta.ExecutionLevel = WdfExecutionLevelPassive;
        if (NT_SUCCESS(WdfTimerCreate(&tc, &ta, &b->Timer))) (void)WdfTimerStart(b->Timer, WDF_REL_TIMEOUT_IN_MS(2000));
        else RegDw(L"TimerFailed", 2);
    }
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, PARAMS);
    Phase(L"driver-entry");
    WDF_DRIVER_CONFIG_INIT(&cfg, BtAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
