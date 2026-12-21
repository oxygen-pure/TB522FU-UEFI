/* Mojito TB522FU audio DSP/amp backend (kernel).
 * Talks to mojito_batt's \Device\MojitoAdsp GPR transport and drives the
 * six AW88461 amplifiers + Secondary TDM pins. */
#include <ntddk.h>
#include "definitions.h"
#include "mojito_dsp.h"
#include "audio_cmd_blobs.h"
#include "acf_regs.h"
#include "a5_capture_pkts.h"

#define MJAD_POOLTAG 'MJAD'
#define ACX_NTSTATUS(x) ((NTSTATUS)(x))

/* IOCTLs on \Device\MojitoAdsp (must match mojito_batt.c) */
#define MJA_IOCTL_SEND   CTL_CODE(0x8300, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJA_IOCTL_RECV   CTL_CODE(0x8300, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJA_IOCTL_FLUSH  CTL_CODE(0x8300, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJA_IOCTL_RECV_NB   CTL_CODE(0x8300, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJA_IOCTL_RECV_WAIT CTL_CODE(0x8300, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define TLMM_BASE        0x0F100000ULL
#define TLMM_SIZE        0x00102000U
#define TLMM_BIT_OE      (1U << 9)
#define TLMM_IO_OUT      (1U << 1)
#define TLMM_IO_IN       (1U << 0)
#define TLMM_PULL_UP     0x3U
#define TLMM_FUNC_GPIO   0U
#define TLMM_DRV_2MA     (0U << 6)

typedef struct {
    UINT32 Sda, Scl;
    UINT32 OrigSdaCtl, OrigSclCtl;
} BUS;

static HANDLE gDev;
static PVOID gPcmVa;
static PHYSICAL_ADDRESS gPcmPhys;
static ULONG gMapHandle;
static ULONG gPcmSize = MJAD_PCM_BYTES;
static BOOLEAN gReady;
static volatile UINT8 *mTlmm;
static BUS mBus[2] = { { 40, 41, 0, 0 }, { 56, 57, 0, 0 } };
static UINT32 mProfTxen[6], mProfVol[6];
static const UINT32 kTdmPins[3] = { 121, 123, 124 };
static const struct { UINT8 Bus; UINT8 Addr; } kAmpMap[6] = {
    { 0, 0x34 }, { 1, 0x35 }, { 0, 0x35 }, { 1, 0x36 }, { 0, 0x36 }, { 1, 0x34 }
};
static ULONG mAmpDelta = 256;   /* hardware attenuation below profile gain; 256 = ~24 dB */
static UINT32 mTdmOrigCtl[3];

/* --- GPR receive router: single reader thread feeding per-opcode queues --- */
#define MJQ_SLOTS 32
#define MJQ_MAX   1024
typedef struct _MJ_PKTQ {
    UCHAR     Data[MJQ_SLOTS][MJQ_MAX];
    ULONG     Len[MJQ_SLOTS];
    ULONG     Head;
    ULONG     Tail;
    ULONG     Drops;
    ULONG     HighWater;
    KSPIN_LOCK Lock;
    KEVENT    Evt;
} MJ_PKTQ;

static MJ_PKTQ *gCtrlQ;
static MJ_PKTQ *gWrDoneQ;
static MJ_PKTQ *gRdDoneQ;
static HANDLE gRxDev;
static HANDLE gRxThreadHandle;
static PVOID gRxThreadObj;
static volatile LONG gRxStop;
static KEVENT gRxStopEvt;
static BOOLEAN gRxStarted;
static BOOLEAN gDspInitOk;
static KMUTEX gCmdMutex;
static BOOLEAN gSmmuRegistered;

/* Speaker playback software volume/mute (Windows topology hardware-volume path). */
static volatile LONG gSpeakerMuted;
static volatile LONG gSpeakerGainQ15 = 32768;
static const USHORT kSpeakerAttenQ15[193] = {
    32768, 30935, 29205, 27571, 26029, 24573, 23198, 21900, 20675, 19519, 18427, 17396, 16423, 15504, 14637, 13818,
    13045, 12315, 11627, 10976, 10362, 9783, 9235, 8719, 8231, 7771, 7336, 6925, 6538, 6172, 5827, 5501,
    5193, 4903, 4629, 4370, 4125, 3894, 3677, 3471, 3277, 3093, 2920, 2757, 2603, 2457, 2320, 2190,
    2068, 1952, 1843, 1740, 1642, 1550, 1464, 1382, 1305, 1232, 1163, 1098, 1036, 978, 924, 872,
    823, 777, 734, 693, 654, 617, 583, 550, 519, 490, 463, 437, 413, 389, 368, 347,
    328, 309, 292, 276, 260, 246, 232, 219, 207, 195, 184, 174, 164, 155, 146, 138,
    130, 123, 116, 110, 104, 98, 92, 87, 82, 78, 73, 69, 65, 62, 58, 55,
    52, 49, 46, 44, 41, 39, 37, 35, 33, 31, 29, 28, 26, 25, 23, 22,
    21, 20, 18, 17, 16, 16, 15, 14, 13, 12, 12, 11, 10, 10, 9, 9,
    8, 8, 7, 7, 7, 6, 6, 6, 5, 5, 5, 4, 4, 4, 4, 3,
    3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1,
};

static PVOID gCapVa;
static PHYSICAL_ADDRESS gCapPhys;
static ULONG gCapMapHandle;
static BOOLEAN gCapMapped;
static BOOLEAN gCapHwReady;
static volatile UCHAR *gCapLpassTlmm;
static volatile UCHAR *gCapTxMacro;
static volatile UCHAR *gCapVaMacro;
static volatile UCHAR *gCapSwr;
static volatile UCHAR *gCapRsc;
static UCHAR gCapWcmdId;
static UCHAR gCapRcmdId;
static ULONG gCapSwrDepth;
static UCHAR *gCapRing;
static ULONG gCapRingHead;
static ULONG gCapRingTail;
static ULONG gCapRingCnt;
static KSPIN_LOCK gCapRingLock;
static HANDLE gCapThreadHandle;
static PVOID gCapThreadObj;
static volatile LONG gCapThreadStop;
static volatile LONG gCapRxChunks;
static volatile LONG gCapOverruns;
static volatile LONG gCapUnderruns;
static volatile LONG gCapFirstLog;
static volatile LONG gCapLive;
static volatile LONG gCapScanChunks;
static BOOLEAN gCapRunning;

static VOID AudDbg(PCWSTR Name, ULONG Value)
{
    (VOID)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_audio",
                                Name, REG_DWORD, &Value, sizeof(Value));
}

VOID MojitoDspSetSpeakerVolume(LONG VolumeDbQ16)
{
    ULONG steps = 0;
    if (VolumeDbQ16 < 0) {
        ULONGLONG neg = (ULONGLONG)(-(LONGLONG)VolumeDbQ16);
        steps = (ULONG)((neg + 0x4000ULL) / 0x8000ULL);
        if (steps > 192) steps = 192;
    }
    InterlockedExchange((volatile LONG *)&gSpeakerGainQ15, (LONG)kSpeakerAttenQ15[steps]);
    AudDbg(L"AudVolRaw", (ULONG)VolumeDbQ16);
    AudDbg(L"AudVolSteps", steps);
    AudDbg(L"AudGainQ15", (ULONG)kSpeakerAttenQ15[steps]);
}

VOID MojitoDspSetSpeakerMute(BOOLEAN Mute)
{
    InterlockedExchange(&gSpeakerMuted, Mute ? 1 : 0);
    AudDbg(L"AudMute", Mute ? 1 : 0);
}

static inline volatile UINT32 *PinCtl(UINT32 pin) { return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U); }
static inline volatile UINT32 *PinIo(UINT32 pin) { return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U + 4U); }
static inline UINT32 Rd32(volatile UINT32 *p) { return READ_REGISTER_ULONG((PULONG)p); }
static inline void Wr32(volatile UINT32 *p, UINT32 v) { WRITE_REGISTER_ULONG((PULONG)p, v); }
static void Dly(VOID) { KeStallExecutionProcessor(5); }

static VOID BusInit(BUS *b)
{
    UINT32 s = Rd32(PinCtl(b->Sda)), c = Rd32(PinCtl(b->Scl));
    b->OrigSdaCtl = s; b->OrigSclCtl = c;
    Wr32(PinIo(b->Sda), 0); Wr32(PinIo(b->Scl), 0);
    s = (s & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
    c = (c & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
    Wr32(PinCtl(b->Sda), s); Wr32(PinCtl(b->Scl), c);
}
static VOID BusRestore(BUS *b)
{
    Wr32(PinCtl(b->Sda), b->OrigSdaCtl);
    Wr32(PinCtl(b->Scl), b->OrigSclCtl);
}
static VOID SdaLow(BUS *b) { Wr32(PinIo(b->Sda), 0); Wr32(PinCtl(b->Sda), Rd32(PinCtl(b->Sda)) | TLMM_BIT_OE); }
static VOID SdaRel(BUS *b) { Wr32(PinCtl(b->Sda), Rd32(PinCtl(b->Sda)) & ~TLMM_BIT_OE); }
static VOID SclLow(BUS *b) { Wr32(PinIo(b->Scl), 0); Wr32(PinCtl(b->Scl), Rd32(PinCtl(b->Scl)) | TLMM_BIT_OE); }
static VOID SclRel(BUS *b) { Wr32(PinCtl(b->Scl), Rd32(PinCtl(b->Scl)) & ~TLMM_BIT_OE); }
static BOOLEAN SdaRead(BUS *b) { return (Rd32(PinIo(b->Sda)) & TLMM_IO_IN) != 0; }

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
static BOOLEAN AwRead16(BUS *b, UINT8 addr7, UINT8 reg, UINT16 *out)
{
    BOOLEAN ok;
    I2cStart(b);
    ok = I2cWriteByte(b, (UINT8)(addr7 << 1));
    ok = ok && I2cWriteByte(b, reg);
    I2cStop(b);
    if (!ok) return FALSE;
    I2cStart(b);
    ok = I2cWriteByte(b, (UINT8)((addr7 << 1) | 1));
    if (ok) {
        UINT8 hi = I2cReadByte(b, TRUE);
        UINT8 lo = I2cReadByte(b, FALSE);
        *out = (UINT16)((hi << 8) | lo);
    }
    I2cStop(b);
    return ok;
}
static BOOLEAN AwWrite16(BUS *b, UINT8 addr7, UINT8 reg, UINT16 val)
{
    BOOLEAN ok;
    I2cStart(b);
    ok = I2cWriteByte(b, (UINT8)(addr7 << 1));
    ok = ok && I2cWriteByte(b, reg);
    ok = ok && I2cWriteByte(b, (UINT8)(val >> 8));
    ok = ok && I2cWriteByte(b, (UINT8)(val & 0xff));
    I2cStop(b);
    return ok;
}

static BOOLEAN LoadAmpProfile(BUS *b, UINT8 addr7, ULONG ch)
{
    ULONG i;
    if (!AwWrite16(b, addr7, 0x00, 0x55aa)) return FALSE;
    KeStallExecutionProcessor(1200);
    for (i = 0; i < 75; i++) {
        UINT16 a = kAcf[ch][i].Addr, v = kAcf[ch][i].Val;
        if (a == 0xff) continue;
        if (a == 0x03) v = 0xffff;
        if (a == 0x04) {
            mProfTxen[ch] = v & 0x2000;
            v |= 0x0001 | 0x0002 | 0x0100 | 0x8000;
            v &= (UINT16)~0x2000;
        }
        if (a == 0x05) { mProfVol[ch] = v & 0x03ff; v |= 0x03ff; }
        if (!AwWrite16(b, addr7, (UINT8)a, v)) return FALSE;
    }
    return TRUE;
}

static VOID TdmPinsInit(VOID)
{
    ULONG i;
    for (i = 0; i < 3; i++) {
        UINT32 o = Rd32(PinCtl(kTdmPins[i]));
        mTdmOrigCtl[i] = o;
        Wr32(PinCtl(kTdmPins[i]), (o & ~(0x3FFU | TLMM_BIT_OE)) | (1U << 2) | (3U << 6));
    }
}

static BOOLEAN StartAmp(BUS *b, UINT8 addr7, ULONG ch)
{
    UINT16 v = 0, st = 0, ng = 0, ready;
    ULONG i;
    if (!AwRead16(b, addr7, 0x04, &v)) return FALSE;
    if (!AwWrite16(b, addr7, 0x04, (UINT16)(v & ~0x0001))) return FALSE;
    KeStallExecutionProcessor(2200);
    for (i = 0; i < 50; i++) {
        if (AwRead16(b, addr7, 0x01, &st) && (st & 0x11) == 0x11) break;
        KeStallExecutionProcessor(2000);
    }
    if ((st & 0x11) != 0x11) return FALSE;
    if (!AwRead16(b, addr7, 0x04, &v)) return FALSE;
    if (!AwWrite16(b, addr7, 0x04, (UINT16)(v & ~0x0002))) return FALSE;
    KeStallExecutionProcessor(1200);
    if (!AwRead16(b, addr7, 0x5e, &ng)) return FALSE;
    ready = 0x11 | 0x0200;
    if (!(ng & 1)) ready |= 0x0100;
    st = 0;
    for (i = 0; i < 10; i++) {
        if (AwRead16(b, addr7, 0x01, &st) && (st & ready) == ready) break;
        KeStallExecutionProcessor(2000);
    }
    if ((st & ready) != ready || (st & ((1U<<14)|(1U<<11)|(1U<<5)|(1U<<3)|(1U<<1)))) return FALSE;
    if (!AwRead16(b, addr7, 0x04, &v)) return FALSE;
    v = (UINT16)((v & ~(0x0100 | 0x8000)) | (mProfTxen[ch] ? 0x2000 : 0));
    if (!AwWrite16(b, addr7, 0x04, v)) return FALSE;
    {
        UINT16 target = (UINT16)(mProfVol[ch] + mAmpDelta);
        if (target > 1023) target = 1023;
        for (i = 1023; i > target; ) {
            UINT16 a = (UINT16)i;
            if (!AwWrite16(b, addr7, 0x05, a)) return FALSE;
            KeStallExecutionProcessor(100);
            i = (i >= target + 64) ? (i - 64) : target;
        }
        if (!AwWrite16(b, addr7, 0x05, target)) return FALSE;
    }
    return TRUE;
}

/* ---------- \Device\MojitoAdsp transport ---------- */
ULONG MojitoDspGetDword(PCWSTR Name, ULONG Default)
{
    ULONG def = Default, val = Default;
    HANDLE h = NULL;
    RTL_QUERY_REGISTRY_TABLE tab[2];
    if (!g_MojitoDriverObject) return Default;
    if (!NT_SUCCESS(IoOpenDriverRegistryKey(g_MojitoDriverObject, DriverRegKeyParameters,
                                            KEY_READ, 0, &h))) return Default;
    RtlZeroMemory(tab, sizeof(tab));
    tab[0].QueryRoutine = NULL;
    tab[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    tab[0].Name = (PWSTR)Name;
    tab[0].EntryContext = &val;
    tab[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD;
    tab[0].DefaultData = &def;
    tab[0].DefaultLength = sizeof(ULONG);
    (VOID)RtlQueryRegistryValues(RTL_REGISTRY_HANDLE, (PCWSTR)h, tab, NULL, NULL);
    ZwClose(h);
    return val;
}

static NTSTATUS DspOpenHandle(PHANDLE OutHandle)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    NTSTATUS st;
    if (!OutHandle) return STATUS_INVALID_PARAMETER;
    RtlInitUnicodeString(&name, L"\\Device\\MojitoAdsp");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    st = ZwCreateFile(OutHandle, 0xC0100000, &oa, &iosb, NULL, 0,
                      FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(st)) *OutHandle = NULL;
    return st;
}

static NTSTATUS DspOpen(VOID)
{
    if (gDev) return STATUS_SUCCESS;
    return DspOpenHandle(&gDev);
}

static NTSTATUS DspIoctlOn(HANDLE Handle, ULONG Code, VOID *In, ULONG InLen, VOID *Out, ULONG OutLen, ULONG *Bytes)
{
    IO_STATUS_BLOCK iosb;
    NTSTATUS st;
    if (!Handle) return STATUS_INVALID_HANDLE;
    RtlZeroMemory(&iosb, sizeof(iosb));
    /* Handle was opened FILE_SYNCHRONOUS_IO_NONALERT; kernel callers must pass
       a NULL event handle (not a KEVENT pointer) to ZwDeviceIoControlFile. */
    st = ZwDeviceIoControlFile(Handle, NULL, NULL, NULL, &iosb, Code, In, InLen, Out, OutLen);
    if (st == STATUS_PENDING) {
        st = STATUS_IO_TIMEOUT;
    } else if (NT_SUCCESS(st)) {
        st = iosb.Status;
    }
    if (Bytes) *Bytes = (ULONG)iosb.Information;
    return st;
}

static NTSTATUS DspIoctl(ULONG Code, VOID *In, ULONG InLen, VOID *Out, ULONG OutLen, ULONG *Bytes)
{
    return DspIoctlOn(gDev, Code, In, InLen, Out, OutLen, Bytes);
}

NTSTATUS MojitoDspSend(const VOID *Pkt, ULONG Len)
{
    UCHAR tmp[1024];
    ULONG bytes = 0;
    NTSTATUS st;
    if (Len > sizeof(tmp)) return STATUS_INVALID_PARAMETER;
    RtlCopyMemory(tmp, Pkt, Len);
    st = DspIoctl(MJA_IOCTL_SEND, tmp, Len, tmp, Len, &bytes);
    return st;
}

static NTSTATUS DspRecvRaw(HANDLE Handle, VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs)
{
    UCHAR tmp[1024];
    ULONG bytes = 0;
    NTSTATUS st;
    ULONG code = (TimeoutMs == 0) ? MJA_IOCTL_RECV_NB : MJA_IOCTL_RECV_WAIT;
    if (Cap > sizeof(tmp) - 4) Cap = sizeof(tmp) - 4;
    RtlZeroMemory(tmp, sizeof(tmp));
    st = DspIoctlOn(Handle, code, tmp, 1, tmp, Cap + 4, &bytes);
    if (Len) *Len = 0;
    if (st == STATUS_TIMEOUT || st == STATUS_IO_TIMEOUT) return STATUS_IO_TIMEOUT;
    if (!NT_SUCCESS(st)) return st;
    {
        ULONG n = *(ULONG UNALIGNED *)tmp;
        if (n == 0) return STATUS_IO_TIMEOUT;
        if (n > Cap) n = Cap;
        if (Buf && n) RtlCopyMemory(Buf, tmp + 4, n);
        if (Len) *Len = n;
    }
    return STATUS_SUCCESS;
}

static BOOLEAN QInit(MJ_PKTQ **Out)
{
    MJ_PKTQ *q = (MJ_PKTQ *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(MJ_PKTQ), MJAD_POOLTAG);
    if (!q) return FALSE;
    RtlZeroMemory(q, sizeof(*q));
    KeInitializeSpinLock(&q->Lock);
    KeInitializeEvent(&q->Evt, NotificationEvent, FALSE);
    *Out = q;
    return TRUE;
}

VOID MojitoDspInit(VOID)
{
    if (gDspInitOk) return;
    gSpeakerMuted = 0;
    InterlockedExchange((volatile LONG *)&gSpeakerGainQ15, 32768);
    KeInitializeMutex(&gCmdMutex, 0);
    KeInitializeSpinLock(&gCapRingLock);
    KeInitializeEvent(&gRxStopEvt, NotificationEvent, FALSE);
    if (!QInit(&gCtrlQ) || !QInit(&gWrDoneQ) || !QInit(&gRdDoneQ)) return;
    gDspInitOk = TRUE;
}

static VOID QClear(MJ_PKTQ *q)
{
    KIRQL irql;
    if (!q) return;
    KeAcquireSpinLock(&q->Lock, &irql);
    q->Head = q->Tail = 0;
    KeReleaseSpinLock(&q->Lock, irql);
}

static VOID QPush(MJ_PKTQ *q, const VOID *Pkt, ULONG Len)
{
    KIRQL irql;
    ULONG next;
    if (!q || Len < 4) return;
    if (Len > MJQ_MAX) Len = MJQ_MAX;
    KeAcquireSpinLock(&q->Lock, &irql);
    next = (q->Head + 1) % MJQ_SLOTS;
    if (next == q->Tail) {
        q->Tail = (q->Tail + 1) % MJQ_SLOTS;
        q->Drops++;
    }
    RtlCopyMemory(q->Data[q->Head], Pkt, Len);
    q->Len[q->Head] = Len;
    q->Head = next;
    {
        ULONG cnt = (q->Head + MJQ_SLOTS - q->Tail) % MJQ_SLOTS;
        if (cnt > q->HighWater) q->HighWater = cnt;
    }
    KeReleaseSpinLock(&q->Lock, irql);
    KeSetEvent(&q->Evt, IO_NO_INCREMENT, FALSE);
}

static NTSTATUS QPop(MJ_PKTQ *q, VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs)
{
    LARGE_INTEGER to;
    if (Len) *Len = 0;
    if (!q) return STATUS_IO_TIMEOUT;
    to.QuadPart = TimeoutMs ? -(LONGLONG)TimeoutMs * 10000LL : 0;
    for (;;) {
        KIRQL irql;
        NTSTATUS wst;
        KeClearEvent(&q->Evt);
        KeAcquireSpinLock(&q->Lock, &irql);
        if (q->Head != q->Tail) {
            ULONG n = q->Len[q->Tail];
            if (n > Cap) n = Cap;
            if (Buf && n) RtlCopyMemory(Buf, q->Data[q->Tail], n);
            if (Len) *Len = n;
            q->Tail = (q->Tail + 1) % MJQ_SLOTS;
            KeReleaseSpinLock(&q->Lock, irql);
            return STATUS_SUCCESS;
        }
        KeReleaseSpinLock(&q->Lock, irql);
        if (TimeoutMs == 0) return STATUS_IO_TIMEOUT;
        wst = KeWaitForSingleObject(&q->Evt, Executive, KernelMode, FALSE, &to);
        if (wst == STATUS_TIMEOUT) {
            TimeoutMs = 0;
            to.QuadPart = 0;
        }
    }
}

NTSTATUS MojitoDspRecvCtrl(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs)
{
    return QPop(gCtrlQ, Buf, Cap, Len, TimeoutMs);
}
NTSTATUS MojitoDspRecvWriteDone(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs)
{
    return QPop(gWrDoneQ, Buf, Cap, Len, TimeoutMs);
}
NTSTATUS MojitoDspRecvReadDone(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs)
{
    return QPop(gRdDoneQ, Buf, Cap, Len, TimeoutMs);
}
VOID MojitoDspFlushWriteDone(VOID) { QClear(gWrDoneQ); }
VOID MojitoDspFlushReadDone(VOID) { QClear(gRdDoneQ); }
VOID MojitoDspDrainCtrl(VOID) { QClear(gCtrlQ); }

VOID MojitoDspFlush(VOID)
{
    UCHAR tmp[8];
    ULONG bytes = 0;
    RtlZeroMemory(tmp, sizeof(tmp));
    (VOID)DspIoctl(MJA_IOCTL_FLUSH, tmp, 0, tmp, sizeof(tmp), &bytes);
    QClear(gCtrlQ);
    QClear(gWrDoneQ);
    QClear(gRdDoneQ);
}

static VOID RxThreadThunk(PVOID Ctx)
{
    UCHAR rsp[MJQ_MAX];
    UNREFERENCED_PARAMETER(Ctx);
    while (!InterlockedCompareExchange(&gRxStop, 0, 0)) {
        ULONG rlen = 0;
        NTSTATUS st = DspRecvRaw(gRxDev, rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) {
            KeStallExecutionProcessor(1000);
            continue;
        }
        if (rlen < 24) continue;
        {
            ULONG op = *(ULONG UNALIGNED *)(rsp + 20);
            if (op == 0x05001004UL) QPush(gWrDoneQ, rsp, rlen);
            else if (op == 0x05001005UL) QPush(gRdDoneQ, rsp, rlen);
            else QPush(gCtrlQ, rsp, rlen);
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

VOID MojitoDspShutdown(VOID)
{
    if (gCapRunning) MojitoDspCaptureClose();
    if (gRxStarted) {
        LARGE_INTEGER to;
        gRxStop = 1;
        if (gRxThreadObj) {
            to.QuadPart = -3000LL * 10000LL;
            (VOID)KeWaitForSingleObject(gRxThreadObj, Executive, KernelMode, FALSE, &to);
            ObDereferenceObject(gRxThreadObj);
            gRxThreadObj = NULL;
        }
        if (gRxThreadHandle) { ZwClose(gRxThreadHandle); gRxThreadHandle = NULL; }
        if (gRxDev) { ZwClose(gRxDev); gRxDev = NULL; }
        if (gDev) { ZwClose(gDev); gDev = NULL; }
        gRxStarted = FALSE;
    } else {
        if (gRxDev) { ZwClose(gRxDev); gRxDev = NULL; }
        if (gDev) { ZwClose(gDev); gDev = NULL; }
    }
}

static NTSTATUS DspEnsureOpen(VOID)
{
    NTSTATUS st;
    if (!gDspInitOk) return STATUS_UNSUCCESSFUL;
    st = DspOpen();
    if (!NT_SUCCESS(st)) return st;
    if (!gRxStarted) {
        /* Drop stale GPR packets queued before this first audio stream. */
        {
            UCHAR tmp[8];
            ULONG bytes = 0;
            RtlZeroMemory(tmp, sizeof(tmp));
            (VOID)DspIoctl(MJA_IOCTL_FLUSH, tmp, 0, tmp, sizeof(tmp), &bytes);
            QClear(gCtrlQ);
            QClear(gWrDoneQ);
            QClear(gRdDoneQ);
        }
        st = DspOpenHandle(&gRxDev);
        if (!NT_SUCCESS(st)) return st;
        gRxStop = 0;
        KeClearEvent(&gRxStopEvt);
        {
            HANDLE h = NULL;
            st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, RxThreadThunk, NULL);
            if (!NT_SUCCESS(st)) {
                ZwClose(gRxDev);
                gRxDev = NULL;
                return st;
            }
            (VOID)ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode,
                                            (PVOID *)&gRxThreadObj, NULL);
            gRxThreadHandle = h;
            gRxStarted = TRUE;
        }
    }
    return STATUS_SUCCESS;
}

BOOLEAN MojitoDspParseDone(const UCHAR *Pkt, ULONG Len, ULONG *AddrLo, ULONG *Status)
{
    if (!Pkt || Len < 40) return FALSE;
    if (*(ULONG UNALIGNED *)(Pkt + 20) != 0x05001004) return FALSE;
    if (AddrLo) *AddrLo = *(ULONG UNALIGNED *)(Pkt + 24);
    if (Status) *Status = *(ULONG UNALIGNED *)(Pkt + 36);
    return TRUE;
}

static NTSTATUS DspCmd(const UCHAR *Pkt, ULONG PktLen, ULONG ExpectOp, PCWSTR Tag)
{
    UCHAR rsp[1024];
    ULONG rlen = 0;
    ULONG t;
    NTSTATUS st;
    MojitoDspDrainCtrl();
    st = MojitoDspSend(Pkt, PktLen);
    if (!NT_SUCCESS(st)) {
        AudDbg(L"AudErrSt", (ULONG)st);
        AudDbg(L"AudErrStep", 1);
        return st;
    }
    for (t = 0; t < 150; t++) {
        st = MojitoDspRecvCtrl(rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) {
            AudDbg(L"AudErrSt", (ULONG)st);
            AudDbg(L"AudErrStep", 2);
            return st;
        }
        if (rlen >= 24) {
            AudDbg(L"AudRxLen", rlen);
            AudDbg(L"AudRxOp", *(ULONG UNALIGNED *)(rsp + 20));
        }
        if (rlen < 32) continue;
        if (*(ULONG UNALIGNED *)(rsp + 20) != ExpectOp) continue;
        if (ExpectOp == 0x02001005UL) {
            ULONG orig = *(ULONG UNALIGNED *)(rsp + 24);
            if (orig != *(ULONG UNALIGNED *)(Pkt + 20)) continue;
        }
        {
            ULONG status = *(ULONG UNALIGNED *)(rsp + 28);
            if (status != 0) {
                AudDbg(L"AudRdStatus", status);
                UNREFERENCED_PARAMETER(Tag);
                return STATUS_UNSUCCESSFUL;
            }
        }
        return STATUS_SUCCESS;
    }
    AudDbg(L"AudErrStep", 3);
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS SmmuRegister(VOID)
{
    UNICODE_STRING devName;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    UINT8 in[0x48], out[0x30];
    NTSTATUS st;
    RtlZeroMemory(in, sizeof(in));
    RtlZeroMemory(out, sizeof(out));
    in[0] = 0x48; in[4] = 1; in[8] = 1;
    in[12] = 'A'; in[13] = 'U'; in[14] = 'D'; in[15] = 'I';
    in[16] = 2;
    in[0x28] = 0x01; in[0x29] = 0x10;
    in[0x2c] = 0x80;
    in[0x30] = 0x41; in[0x31] = 0x10;
    in[0x34] = 0x20;
    RtlInitUnicodeString(&devName, L"\\Device\\QcomSmmu");
    InitializeObjectAttributes(&oa, &devName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    st = ZwCreateFile(&h, 0xC0100000, &oa, &iosb, NULL, 0,
                      FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(st)) return st;
    st = ZwDeviceIoControlFile(h, NULL, NULL, NULL, &iosb, 0x22A600, in, sizeof(in), out, sizeof(out));
    ZwClose(h);
    if (NT_SUCCESS(st) && !NT_SUCCESS(iosb.Status)) st = iosb.Status;
    return st;
}

static NTSTATUS SmmuEnsure(VOID)
{
    NTSTATUS st;
    if (gSmmuRegistered) return STATUS_SUCCESS;
    st = SmmuRegister();
    if (NT_SUCCESS(st)) gSmmuRegistered = TRUE;
    return st;
}

static NTSTATUS BuildMapPacket(UCHAR *Pkt, ULONG *OutLen)
{
    /* Same layout as q6apm __q6apm_map_memory_fixed_region: GPR hdr + map struct
       at offset 24 (20 bytes) + 16 zero bytes padding. */
    ULONG size = 24 + 16 + 20;
    UINT32 w0 = (6u << 4) | (size << 8);
    UINT32 w1 = 2u | (3u << 8);
    ULONG i = 0;
    RtlZeroMemory(Pkt, size);
    *(UINT32 *)(Pkt + 0) = w0;
    *(UINT32 *)(Pkt + 4) = w1;
    *(UINT32 *)(Pkt + 8) = 1;
    *(UINT32 *)(Pkt + 12) = 1;
    *(UINT32 *)(Pkt + 16) = 0;
    *(UINT32 *)(Pkt + 20) = 0x0100100C;
    Pkt[24] = 3; Pkt[25] = 0; Pkt[26] = 1; Pkt[27] = 0;
    *(UINT32 *)(Pkt + 28) = 0;
    *(UINT32 *)(Pkt + 32) = gPcmPhys.LowPart;
    *(UINT32 *)(Pkt + 36) = 1; /* LPASS stream tag (sid 1) */
    *(UINT32 *)(Pkt + 40) = gPcmSize;
    i = 44;
    UNREFERENCED_PARAMETER(i);
    *OutLen = size;
    return STATUS_SUCCESS;
}

NTSTATUS MojitoDspReady(PULONG PhysLo, PULONG MapHandle)
{
    NTSTATUS st = STATUS_UNSUCCESSFUL;
    PHYSICAL_ADDRESS lo, hi, bnd;
    ULONG i, ampMask = 0, t;
    UCHAR mapPkt[64], rsp[1024];
    ULONG rlen = 0, mlen = 0;
    BOOLEAN busesInited = FALSE, tlmmMapped = FALSE, tdmPinsSet = FALSE;

    if (gReady) {
        if (PhysLo) *PhysLo = gPcmPhys.LowPart;
        if (MapHandle) *MapHandle = gMapHandle;
        return STATUS_SUCCESS;
    }
    KeWaitForSingleObject(&gCmdMutex, Executive, KernelMode, FALSE, NULL);
    if (gReady) {
        KeReleaseMutex(&gCmdMutex, FALSE);
        if (PhysLo) *PhysLo = gPcmPhys.LowPart;
        if (MapHandle) *MapHandle = gMapHandle;
        return STATUS_SUCCESS;
    }
    AudDbg(L"AudStage", 1);
    st = DspEnsureOpen();
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 1); goto Cleanup; }
    MojitoDspDrainCtrl();
    MojitoDspFlushWriteDone();
    AudDbg(L"AudStage", 2);

    lo.QuadPart = 0x80000000ULL; hi.QuadPart = 0xFFFFFFFFULL; bnd.QuadPart = 0;
    if (!gPcmVa) {
        gPcmVa = MmAllocateContiguousMemorySpecifyCache(MJAD_PCM_BYTES, lo, hi, bnd, MmNonCached);
        if (!gPcmVa) { st = STATUS_INSUFFICIENT_RESOURCES; AudDbg(L"AudErr", 2); goto Cleanup; }
        gPcmPhys = MmGetPhysicalAddress(gPcmVa);
    }
    gPcmSize = MJAD_PCM_BYTES;
    AudDbg(L"AudPhysLo", gPcmPhys.LowPart);
    if (gPcmPhys.HighPart != 0) { st = STATUS_UNSUCCESSFUL; AudDbg(L"AudErr", 3); goto Cleanup; }
    AudDbg(L"AudStage", 3);

    st = SmmuEnsure();
    AudDbg(L"AudSmmuSt", (ULONG)st);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 4); goto Cleanup; }
    AudDbg(L"AudStage", 4);

    /* Map TLMM and bring up I2C/ACF; TDM pins configured here. */
    {
        PHYSICAL_ADDRESS pa;
        pa.QuadPart = TLMM_BASE;
        mTlmm = (volatile UINT8 *)MmMapIoSpaceEx(pa, TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (!mTlmm) { st = STATUS_INSUFFICIENT_RESOURCES; AudDbg(L"AudErr", 5); goto Cleanup; }
        tlmmMapped = TRUE;
        {
            UINT32 orig = Rd32(PinCtl(120));
            Wr32(PinIo(120), 0);
            Wr32(PinCtl(120), (orig & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_BIT_OE);
            KeStallExecutionProcessor(5000);
            Wr32(PinIo(120), 2U);
            Wr32(PinCtl(120), (orig & ~(0x3FFU)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_BIT_OE);
            KeStallExecutionProcessor(3000);
        }
        BusInit(&mBus[0]); BusInit(&mBus[1]);
        busesInited = TRUE;
        for (i = 0; i < 6; i++) {
            BUS *b = &mBus[kAmpMap[i].Bus];
            if (!LoadAmpProfile(b, kAmpMap[i].Addr, i)) {
                AudDbg(L"AudErr", 10 + i);
                st = STATUS_UNSUCCESSFUL;
                goto Cleanup;
            }
        }
        TdmPinsInit();
        tdmPinsSet = TRUE;
    }
    AudDbg(L"AudStage", 5);

    st = DspCmd(CmdPrmClk, sizeof(CmdPrmClk), 0x02001002, L"prm");
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 20); AudDbg(L"AudErrSt", (ULONG)st); goto Cleanup; }
    AudDbg(L"AudStage", 6);

    BuildMapPacket(mapPkt, &mlen);
    MojitoDspDrainCtrl();
    st = MojitoDspSend(mapPkt, mlen);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 21); goto Cleanup; }
    st = STATUS_IO_TIMEOUT;
    for (t = 0; t < 150; t++) {
        st = MojitoDspRecvCtrl(rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 22); break; }
        if (rlen >= 28 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001001) {
            gMapHandle = *(ULONG UNALIGNED *)(rsp + 24);
            st = STATUS_SUCCESS;
            break;
        }
        if (rlen >= 32 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001005) {
            if (*(ULONG UNALIGNED *)(rsp + 24) == 0x0100100CUL) {
                st = STATUS_UNSUCCESSFUL;
                break;
            }
        }
    }
    if (!NT_SUCCESS(st)) goto Cleanup;
    AudDbg(L"AudMapHandle", gMapHandle);
    AudDbg(L"AudStage", 7);

    {
        struct { const UCHAR *P; ULONG L; } cfg[] = {
            { CmdLogEnFe, sizeof(CmdLogEnFe) }, { CmdLogCfgFe, sizeof(CmdLogCfgFe) },
            { CmdPcmDecFmt, sizeof(CmdPcmDecFmt) }, { CmdPcmCnvFmt, sizeof(CmdPcmCnvFmt) },
            { CmdWrShFmt, sizeof(CmdWrShFmt) }, { CmdLogEnBe, sizeof(CmdLogEnBe) },
            { CmdLogCfgBe, sizeof(CmdLogCfgBe) }, { CmdMfcFmt, sizeof(CmdMfcFmt) },
            { CmdMfcCfg, sizeof(CmdMfcCfg) }, { CmdTdmCfg, sizeof(CmdTdmCfg) },
        };
        for (i = 0; i < sizeof(cfg)/sizeof(cfg[0]); i++) {
            st = DspCmd(cfg[i].P, cfg[i].L, 0x02001005, L"cfg");
            if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 30 + i); goto Cleanup; }
        }
    }
    AudDbg(L"AudStage", 8);

    st = DspCmd(CmdPrepareG0, sizeof(CmdPrepareG0), 0x02001005, L"prep0");
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 40); goto Cleanup; }
    st = DspCmd(CmdPrepareG40, sizeof(CmdPrepareG40), 0x02001005, L"prep40");
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 41); goto Cleanup; }
    AudDbg(L"AudStage", 9);
    st = DspCmd(CmdStartG0, sizeof(CmdStartG0), 0x02001005, L"start0");
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 42); goto Cleanup; }
    st = DspCmd(CmdStartG40, sizeof(CmdStartG40), 0x02001005, L"start40");
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 43); goto Cleanup; }
    AudDbg(L"AudStage", 10);

    mAmpDelta = MojitoDspGetDword(L"AudAmpAtt", 256);
    if (mAmpDelta > 1000) mAmpDelta = 1000;

    KeStallExecutionProcessor(20000);
    for (i = 0; i < 6; i++) {
        BUS *b = &mBus[kAmpMap[i].Bus];
        if (StartAmp(b, kAmpMap[i].Addr, i)) ampMask |= (1U << i);
    }
    AudDbg(L"AudAmpMask", ampMask);
    if (ampMask != 0x3f) { AudDbg(L"AudErr", 44); st = STATUS_UNSUCCESSFUL; goto Cleanup; }

    gReady = TRUE;
    st = STATUS_SUCCESS;
    tdmPinsSet = FALSE;   /* keep the TDM pins routed after successful init */
    AudDbg(L"AudStage", 11);
    if (PhysLo) *PhysLo = gPcmPhys.LowPart;
    if (MapHandle) *MapHandle = gMapHandle;

Cleanup:
    if (tdmPinsSet) {
        for (i = 0; i < 3; i++) Wr32(PinCtl(kTdmPins[i]), mTdmOrigCtl[i]);
    }
    if (busesInited) {
        BusRestore(&mBus[0]); BusRestore(&mBus[1]);
    }
    if (tlmmMapped) {
        Wr32(PinIo(120), 2U);
        MmUnmapIoSpace((PVOID)mTlmm, TLMM_SIZE);
        mTlmm = NULL;
    }
    KeReleaseMutex(&gCmdMutex, FALSE);
    return st;
}

NTSTATUS MojitoDspSubmit(ULONG Slot, const UCHAR *Data, ULONG Len)
{
    UCHAR pkt[24 + 44];
    UINT32 token = ((Len & 0xffffU) << 16) | (Slot & 0xffffU);
    ULONG physLo;
    ULONG bytes = 0;
    NTSTATUS st;
    if (!gReady || !gPcmVa) return STATUS_DEVICE_NOT_READY;
    if (Slot >= MJAD_SLOTS || Len > MJAD_PERIOD_BYTES) return STATUS_INVALID_PARAMETER;
    {
        LONG gain = InterlockedCompareExchange((volatile LONG *)&gSpeakerGainQ15, 0, 0);
        LONG muted = InterlockedCompareExchange(&gSpeakerMuted, 0, 0);
        UCHAR *dst = (PUCHAR)gPcmVa + Slot * MJAD_PERIOD_BYTES;
        if (muted || gain <= 0) {
            RtlZeroMemory(dst, Len);
        } else if (gain >= 32768) {
            RtlCopyMemory(dst, Data, Len);
        } else {
            ULONG i;
            if (((ULONG_PTR)Data & 1) == 0) {
                const SHORT *src = (const SHORT *)Data;
                SHORT *out = (SHORT *)dst;
                for (i = 0; i < Len / 2; i++) {
                    LONG v = ((LONG)src[i] * gain) >> 15;
                    if (v > 32767) v = 32767;
                    if (v < -32768) v = -32768;
                    out[i] = (SHORT)v;
                }
            } else {
                for (i = 0; i + 1 < Len; i += 2) {
                    SHORT sv;
                    LONG v;
                    RtlCopyMemory(&sv, Data + i, sizeof(sv));
                    v = ((LONG)sv * gain) >> 15;
                    if (v > 32767) v = 32767;
                    if (v < -32768) v = -32768;
                    sv = (SHORT)v;
                    RtlCopyMemory(dst + i, &sv, sizeof(sv));
                }
            }
            if (Len & 1) dst[Len - 1] = 0;
        }
    }
    KeMemoryBarrier();
    physLo = gPcmPhys.LowPart + Slot * MJAD_PERIOD_BYTES;
    RtlZeroMemory(pkt, sizeof(pkt));
    *(UINT32 *)(pkt + 0) = (6u << 4) | ((24u + 44u) << 8);
    *(UINT32 *)(pkt + 4) = 2u | (3u << 8);
    *(UINT32 *)(pkt + 8) = 0x10000000UL;
    *(UINT32 *)(pkt + 12) = 0x6001UL;
    *(UINT32 *)(pkt + 16) = token;
    *(UINT32 *)(pkt + 20) = 0x0400100AUL;
    *(UINT32 *)(pkt + 24) = physLo;
    *(UINT32 *)(pkt + 28) = 1;
    *(UINT32 *)(pkt + 32) = gMapHandle;
    *(UINT32 *)(pkt + 36) = Len;
    *(UINT32 *)(pkt + 40) = 0;
    *(UINT32 *)(pkt + 44) = 0;
    *(UINT32 *)(pkt + 48) = 0xFF00;
    *(UINT32 *)(pkt + 52) = 0;
    *(UINT32 *)(pkt + 56) = 0;
    *(UINT32 *)(pkt + 60) = 0;
    *(UINT32 *)(pkt + 64) = 0;
    st = DspIoctl(MJA_IOCTL_SEND, pkt, sizeof(pkt), pkt, sizeof(pkt), &bytes);
    return st;
}


/* ======================== A5 microphone capture ======================== */
#define CAP_TLMM_BASE      0x0F100000ULL
#define CAP_TLMM_SIZE      0x00102000U
#define CAP_LPASS_TLMM_BASE 0x07760000ULL
#define CAP_LPASS_TLMM_SIZE 0x00020000U
#define CAP_TXMACRO_BASE   0x06AE0000ULL
#define CAP_TXMACRO_SIZE   0x00001000U
#define CAP_VAMACRO_BASE   0x07660000ULL
#define CAP_VAMACRO_SIZE   0x00002000U
#define CAP_SWR2_BASE      0x07630000ULL
#define CAP_SWR2_SIZE      0x00010000U
#define CAP_RSC_PA         0x16520000ULL
#define CAP_RSC_SIZE       0x00010000U
#define CAP_TCS_OFF        0x0D00U
#define CAP_TCS_STRIDE     672U
#define CAP_TCS_CONTROL    0x24U
#define CAP_TCS_CMD_EN     0x2CU
#define CAP_TCS_CMD_MSGID  0x34U
#define CAP_TCS_CMD_ADDR   0x38U
#define CAP_TCS_CMD_DATA   0x3CU
#define CAP_RSC_IRQ_EN     0x00U
#define CAP_RSC_IRQ_ST     0x04U
#define CAP_RSC_IRQ_CLR    0x08U

static inline ULONG CapRd32(volatile UCHAR *b, ULONG off)
{
    return READ_REGISTER_ULONG((PULONG)(b + off));
}
static inline VOID CapWr32(volatile UCHAR *b, ULONG off, ULONG v)
{
    WRITE_REGISTER_ULONG((PULONG)(b + off), v);
}
static VOID CapSleepMs(ULONG ms)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)ms * 10000LL;
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &d);
}
static VOID CapWrSync(volatile UCHAR *b, ULONG off, ULONG v)
{
    ULONG i;
    CapWr32(b, off, v);
    for (i = 0; i < 50000; i++) {
        if (CapRd32(b, off) == v) return;
        KeStallExecutionProcessor(1);
    }
}

static ULONG CapRpmhWrite3(volatile UCHAR *rsc, ULONG base, ULONG a0, ULONG d0,
                           ULONG a1, ULONG d1, ULONG a2, ULONG d2)
{
    ULONG tcs, j, i;
    volatile UCHAR *tb = NULL;
    ULONG ctl;
    ULONG addrs[3] = { a0, a1, a2 }, data[3] = { d0, d1, d2 };
    if (!rsc || !base) return 0;
    for (tcs = 0; tcs < 3; tcs++) {
        tb = rsc + CAP_TCS_OFF + tcs * CAP_TCS_STRIDE;
        if (CapRd32(tb, CAP_TCS_CMD_EN) == 0) break;
    }
    if (tcs == 3) return 0;
    ctl = CapRd32(tb, CAP_TCS_CONTROL);
    ctl &= ~(1U << 24); CapWrSync(tb, CAP_TCS_CONTROL, ctl);
    ctl &= ~(1U << 16); CapWrSync(tb, CAP_TCS_CONTROL, ctl);
    CapWrSync(tb, CAP_TCS_CMD_EN, 0);
    for (j = 0; j < 3; j++) {
        volatile UCHAR *cb = tb + CAP_TCS_CMD_MSGID + j * 24U;
        CapWr32(cb, 0, 0x10108U);
        CapWr32(cb, CAP_TCS_CMD_ADDR - CAP_TCS_CMD_MSGID, base + addrs[j]);
        CapWr32(cb, CAP_TCS_CMD_DATA - CAP_TCS_CMD_MSGID, data[j]);
    }
    CapWr32(rsc, CAP_TCS_OFF + CAP_RSC_IRQ_EN, 0x7U);
    CapWrSync(tb, CAP_TCS_CMD_EN, 0x7U);
    CapWrSync(tb, CAP_TCS_CONTROL, (ctl & ~((1U << 16) | (1U << 24))) | (1U << 16));
    CapWr32(tb, CAP_TCS_CONTROL, (ctl & ~((1U << 16) | (1U << 24))) | (1U << 16) | (1U << 24));
    for (i = 0; i < 200; i++) {
        if (CapRd32(rsc, CAP_TCS_OFF + CAP_RSC_IRQ_ST) & (1U << tcs)) break;
        KeStallExecutionProcessor(500);
    }
    {
        ULONG st = CapRd32(rsc, CAP_TCS_OFF + CAP_RSC_IRQ_ST);
        ctl = CapRd32(tb, CAP_TCS_CONTROL);
        ctl &= ~(1U << 24); CapWrSync(tb, CAP_TCS_CONTROL, ctl);
        ctl &= ~(1U << 16); CapWrSync(tb, CAP_TCS_CONTROL, ctl);
        CapWr32(tb, CAP_TCS_CMD_EN, 0);
        CapWr32(rsc, CAP_TCS_OFF + CAP_RSC_IRQ_CLR, (1U << tcs));
        return (st & (1U << tcs)) ? (tcs + 1) : 0;
    }
}

static ULONG CapPrmPacket(UCHAR *pkt, ULONG ParamId, const UCHAR *Inner, ULONG InnerLen)
{
    ULONG payloadLen = 16 + InnerLen;
    ULONG pktSize = 24 + 16 + payloadLen;
    RtlZeroMemory(pkt, pktSize);
    *(ULONG *)(pkt + 0) = (6U << 4) | (pktSize << 8);
    *(ULONG *)(pkt + 4) = 2U | (3U << 8);
    *(ULONG *)(pkt + 8) = 2;
    *(ULONG *)(pkt + 12) = 2;
    *(ULONG *)(pkt + 16) = 0;
    *(ULONG *)(pkt + 20) = 0x0100100FUL;
    *(ULONG *)(pkt + 24) = 0; *(ULONG *)(pkt + 28) = 0;
    *(ULONG *)(pkt + 32) = 0; *(ULONG *)(pkt + 36) = payloadLen;
    *(ULONG *)(pkt + 40) = 2;
    *(ULONG *)(pkt + 44) = ParamId;
    *(ULONG *)(pkt + 48) = InnerLen;
    *(ULONG *)(pkt + 52) = 0;
    RtlCopyMemory(pkt + 56, Inner, InnerLen);
    return pktSize;
}

static NTSTATUS CapPrmReq(ULONG ParamId, const UCHAR *Inner, ULONG InnerLen)
{
    UCHAR pkt[128];
    ULONG len = CapPrmPacket(pkt, ParamId, Inner, InnerLen);
    return DspCmd(pkt, len, 0x02001002UL, L"capPrm");
}

/* ---- SoundWire master helpers ---- */
static BOOLEAN CapSwrWaitWrAvail(VOID)
{
    ULONG i;
    for (i = 0; i < 40; i++) {
        ULONG status = CapRd32(gCapSwr, 0x5050);
        ULONG cnt = (status >> 8) & 0x1FU;
        if (gCapSwrDepth == 0 || cnt < gCapSwrDepth) return TRUE;
        KeStallExecutionProcessor(500);
    }
    return FALSE;
}
static BOOLEAN CapSwrWriteReg(UCHAR dev, USHORT reg, UCHAR val)
{
    ULONG packed;
    if (!CapSwrWaitWrAvail()) return FALSE;
    if (gCapWcmdId < 14) gCapWcmdId++; else gCapWcmdId = 0;
    packed = (ULONG)reg | ((ULONG)gCapWcmdId << 16) | ((ULONG)dev << 20) | ((ULONG)val << 24);
    CapWr32(gCapSwr, 0x5020, packed);
    return TRUE;
}
static BOOLEAN CapSwrReadReg(UCHAR dev, USHORT reg, PUCHAR out)
{
    ULONG packed, status, cmdData, cid, i, j;
    for (j = 0; j < 3; j++) {
        if (!CapSwrWaitWrAvail()) return FALSE;
        if (gCapRcmdId < 14) gCapRcmdId++; else gCapRcmdId = 0;
        packed = (ULONG)reg | ((ULONG)gCapRcmdId << 16) | ((ULONG)dev << 20) | (1UL << 24);
        CapWr32(gCapSwr, 0x5024, packed);
        KeStallExecutionProcessor(50);
        for (i = 0; i < 40; i++) {
            status = CapRd32(gCapSwr, 0x5050);
            if (((status >> 16) & 0x1FU) > 0) break;
            KeStallExecutionProcessor(500);
        }
        if (i >= 40) continue;
        cmdData = CapRd32(gCapSwr, 0x5040);
        cid = (cmdData >> 8) & 0xFU;
        if (cid == gCapRcmdId) { *out = (UCHAR)(cmdData & 0xFF); return TRUE; }
        CapWr32(gCapSwr, 0x308, 1);
    }
    return FALSE;
}
static BOOLEAN CapSwrWaitWrEmpty(VOID)
{
    ULONG i;
    for (i = 0; i < 100; i++) {
        ULONG status = CapRd32(gCapSwr, 0x5050);
        if (((status >> 8) & 0x1FU) == 0) return TRUE;
        KeStallExecutionProcessor(500);
    }
    return FALSE;
}

typedef struct { USHORT Reg; UCHAR Val; } CAP_WCD_WRITE;
static const CAP_WCD_WRITE kCapWcdProbe[] = {
    {0x3022,0x24},{0x3025,0x24},{0x3026,0x10},
    {0x3001,0x80},{0x3001,0xc0},{0x3001,0x80},
    {0x3140,0x95},{0x3141,0x95},{0x345b,0x06},{0x31e1,0x14},{0x31df,0x08},
    {0x306b,0xfa},{0x306e,0xfa},{0x3071,0xfa},{0x3074,0xfa},{0x308f,0xfa},
    {0x30ce,0x38},{0x30ce,0x3a},{0x3581,0x05},
    {0x3474,0x00},{0x3475,0x00},{0x3476,0x00},
    {0x346c,0xa7},{0x346c,0x87},{0x346c,0x07},{0x346c,0x47},{0x346c,0x67},{0x346c,0xe7},
    {0x346b,0xef},{0x346b,0xee},{0x346b,0xec},{0x346b,0xe4},{0x346b,0xec},
    {0x346b,0xe8},{0x346b,0xec},{0x346b,0x6c},{0x346b,0x4c},
    {0x300e,0x28},{0x300f,0x08},{0x3127,0x19},
};
static const CAP_WCD_WRITE kCapWcdCapture[] = {
    {0x3001,0x80},{0x300e,0x28},{0x300f,0x08},{0x3022,0x24},{0x3025,0x24},{0x3026,0x10},
    {0x306b,0xfa},{0x306e,0xfa},{0x3071,0xfa},{0x3074,0xfa},{0x308f,0xfa},{0x30ce,0x3a},
    {0x3127,0x19},{0x3140,0x95},{0x3141,0x95},{0x31df,0x08},{0x31e1,0x14},{0x345b,0x06},
    {0x346b,0x4c},{0x3581,0x05},
    {0x3408,0x10},{0x3417,0x1f},{0x306c,0x01},{0x306f,0x01},{0x3072,0x81},{0x3075,0x81},
    {0x3022,0x64},{0x3025,0x64},{0x3457,0x03},{0x3457,0x02},{0x300f,0x48},{0x3410,0x03},
    {0x300f,0x08},{0x300f,0x28},{0x3410,0x33},{0x300f,0x08},{0x3408,0x18},
    {0x3029,0x55},{0x3136,0x00},{0x346d,0x0e},
};
static const ULONG kCapTxInit[][2] = {
    {0x0000,0x1},{0x0004,0x1},{0x0090,0x1},{0x0008,0x1},
    {0x0088,0x60},{0x00a4,0x0c},
    {0x00c0,0x0e},{0x00c4,0x0e},{0x00c8,0x0e},{0x00cc,0x0e},
    {0x00d0,0x00},{0x00d4,0x00},
    {0x0100,0x01},{0x0104,0x01},{0x0108,0x02},{0x010c,0x01},
    {0x0400,0x24},{0x0404,0x10},{0x0408,0x0b},{0x040c,0x0c},{0x0410,0x04},
    {0x0418,0x01},{0x041c,0x3c},{0x0420,0x20},{0x042c,0x0a},
    {0x0480,0x24},{0x0484,0x10},{0x0488,0x0b},{0x048c,0x0c},{0x0490,0x04},
    {0x0498,0x01},{0x049c,0x3c},{0x04a0,0x20},
    {0x0500,0x04},{0x0504,0x10},{0x0508,0x0b},{0x0518,0x01},{0x051c,0x3c},{0x0520,0x20},
    {0x0580,0x04},{0x0584,0x10},{0x0588,0x0b},{0x0598,0x01},{0x059c,0x3c},{0x05a0,0x20},
    {0x0600,0x04},{0x0604,0x10},{0x0608,0x0b},{0x0618,0x01},{0x061c,0x3c},{0x0620,0x20},
    {0x0680,0x04},{0x0684,0x10},{0x0688,0x0b},{0x0698,0x01},{0x069c,0x3c},{0x06a0,0x20},
    {0x0700,0x04},{0x0704,0x10},{0x0708,0x0b},{0x0718,0x01},{0x071c,0x3c},{0x0720,0x20},
    {0x0780,0x04},{0x0784,0x10},{0x0788,0x0b},{0x0798,0x01},{0x079c,0x3c},{0x07a0,0x20},
};

static VOID CapUnmapHw(VOID)
{
    if (gCapRsc) { MmUnmapIoSpace((PVOID)gCapRsc, CAP_RSC_SIZE); gCapRsc = NULL; }
    if (gCapSwr) { MmUnmapIoSpace((PVOID)gCapSwr, CAP_SWR2_SIZE); gCapSwr = NULL; }
    if (gCapVaMacro) { MmUnmapIoSpace((PVOID)gCapVaMacro, CAP_VAMACRO_SIZE); gCapVaMacro = NULL; }
    if (gCapTxMacro) { MmUnmapIoSpace((PVOID)gCapTxMacro, CAP_TXMACRO_SIZE); gCapTxMacro = NULL; }
    if (gCapLpassTlmm) { MmUnmapIoSpace((PVOID)gCapLpassTlmm, CAP_LPASS_TLMM_SIZE); gCapLpassTlmm = NULL; }
}

static NTSTATUS CapHwInit(VOID)
{
    PHYSICAL_ADDRESS pa;
    ULONG st, i, errs = 0, slaveDev = 0;
    UCHAR inner[24];

    AudDbg(L"AudCapStage", 1);
    if (!gCapRing) {
        gCapRing = (UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, MJAD_CAP_BUF_BYTES, MJAD_POOLTAG);
        if (!gCapRing) return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(gCapRing, MJAD_CAP_BUF_BYTES);
    gCapRingHead = gCapRingTail = gCapRingCnt = 0;

    pa.QuadPart = CAP_RSC_PA;
    gCapRsc = (volatile UCHAR *)MmMapIoSpaceEx(pa, CAP_RSC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (!gCapRsc) { AudDbg(L"AudCapErr", 1); return STATUS_INSUFFICIENT_RESOURCES; }

    /* Rails: S3G -> L15B (1.8V) and BOB1 (~3.03V) */
    st = CapRpmhWrite3(gCapRsc, 0x40500UL, 0x0, 1904, 0x8, 7, 0x4, 1);
    CapSleepMs(1);
    st = CapRpmhWrite3(gCapRsc, 0x40b00UL, 0x0, 1800, 0x8, 7, 0x4, 1);
    CapSleepMs(1);
    st = CapRpmhWrite3(gCapRsc, 0x40000UL, 0x0, 3032, 0x8, 7, 0x4, 1);
    CapSleepMs(2);
    AudDbg(L"AudCapStage", 2);

    /* Q6PRM clocks/votes */
    RtlZeroMemory(inner, sizeof(inner));
    *(ULONG *)(inner + 0) = 1; /* LPASS core */
    st = CapPrmReq(0x08001032UL, inner, 4);
    AudDbg(L"AudCapPrm1", (ULONG)st);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 3); CapUnmapHw(); return STATUS_UNSUCCESSFUL; }
    *(ULONG *)(inner + 0) = 2; /* DCODEC core */
    st = CapPrmReq(0x08001032UL, inner, 4);
    AudDbg(L"AudCapPrm2", (ULONG)st);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 3); CapUnmapHw(); return STATUS_UNSUCCESSFUL; }
    *(ULONG *)(inner + 0) = 1;
    *(ULONG *)(inner + 4) = 0x30c; /* TX_CORE_MCLK */
    *(ULONG *)(inner + 8) = 19200000;
    *(ULONG *)(inner + 12) = 1;
    *(ULONG *)(inner + 16) = 0;
    st = CapPrmReq(0x0800102CUL, inner, 20);
    AudDbg(L"AudCapPrmTx", (ULONG)st);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 3); CapUnmapHw(); return STATUS_UNSUCCESSFUL; }
    *(ULONG *)(inner + 4) = 0x307; /* VA_CORE_MCLK */
    st = CapPrmReq(0x0800102CUL, inner, 20);
    AudDbg(L"AudCapPrmVa", (ULONG)st);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 3); CapUnmapHw(); return STATUS_UNSUCCESSFUL; }
    CapSleepMs(5);
    AudDbg(L"AudCapStage", 3);

    /* Map LPASS blocks */
    pa.QuadPart = CAP_LPASS_TLMM_BASE;
    gCapLpassTlmm = (volatile UCHAR *)MmMapIoSpaceEx(pa, CAP_LPASS_TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = CAP_TXMACRO_BASE;
    gCapTxMacro = (volatile UCHAR *)MmMapIoSpaceEx(pa, CAP_TXMACRO_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = CAP_VAMACRO_BASE;
    gCapVaMacro = (volatile UCHAR *)MmMapIoSpaceEx(pa, CAP_VAMACRO_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = CAP_SWR2_BASE;
    gCapSwr = (volatile UCHAR *)MmMapIoSpaceEx(pa, CAP_SWR2_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (!gCapLpassTlmm || !gCapTxMacro || !gCapVaMacro || !gCapSwr) {
        AudDbg(L"AudCapErr", 4); CapUnmapHw(); return STATUS_INSUFFICIENT_RESOURCES;
    }

    /* LPASS TLMM SWR TX pins */
    CapWr32(gCapLpassTlmm, 0x0 * 0x1000U, 0x804U);
    CapWr32(gCapLpassTlmm, 0x1 * 0x1000U, 0x806U);
    CapWr32(gCapLpassTlmm, 0x2 * 0x1000U, 0x806U);
    CapWr32(gCapLpassTlmm, 0xE * 0x1000U, 0x806U);
    AudDbg(L"AudCapStage", 4);

    /* VA macro: enable FSgen for TX macro */
    CapWr32(gCapVaMacro, 0x0000, 1U);
    CapWr32(gCapVaMacro, 0x0004, 3U);
    KeStallExecutionProcessor(100);
    CapWr32(gCapVaMacro, 0x0004, 1U);
    CapWr32(gCapVaMacro, 0x0080, 2U);
    CapWr32(gCapVaMacro, 0x0008, 3U);
    KeStallExecutionProcessor(100);
    CapWr32(gCapVaMacro, 0x0008, 1U);
    CapWr32(gCapVaMacro, 0x00D0, 0xCCU);
    CapWr32(gCapVaMacro, 0x00D4, 0xCCU);
    CapWr32(gCapVaMacro, 0x00D8, 0xCCU);
    KeStallExecutionProcessor(500);

    /* TX macro init */
    CapWr32(gCapTxMacro, 0x0008, 0x2);
    KeStallExecutionProcessor(100);
    CapWr32(gCapTxMacro, 0x0008, 0x3);
    KeStallExecutionProcessor(100);
    CapWr32(gCapTxMacro, 0x0008, 0x1);
    for (i = 0; i < sizeof(kCapTxInit) / sizeof(kCapTxInit[0]); i++)
        CapWr32(gCapTxMacro, kCapTxInit[i][0], kCapTxInit[i][1]);
    KeStallExecutionProcessor(500);
    AudDbg(L"AudCapStage", 5);

    /* SWR2 master init */
    CapWr32(gCapSwr, 0x008, 1);
    KeStallExecutionProcessor(150);
    CapWr32(gCapSwr, 0x04, 1);
    CapWr32(gCapSwr, 0x04, 2);
    CapWr32(gCapSwr, 0x101c, 0x0f);
    CapWr32(gCapSwr, 0x105c, 0x0f);
    CapWr32(gCapSwr, 0x500, 1);
    st = CapRd32(gCapSwr, 0x1048);
    st = (st & ~(0x1fUL << 17)) | (0x1fUL << 17);
    CapWr32(gCapSwr, 0x1048, st);
    CapWr32(gCapSwr, 0x18, 1);
    CapWr32(gCapSwr, 0x5060, 1);
    KeStallExecutionProcessor(1000);
    CapWr32(gCapSwr, 0x314, 0x80000007UL);
    CapWr32(gCapSwr, 0x04, 1);
    CapWr32(gCapSwr, 0x04, 2);
    CapWr32(gCapSwr, 0x5008, 0xffffffffUL);
    CapWr32(gCapSwr, 0x5004, 0x1ffffUL);
    CapWr32(gCapSwr, 0x04, 3);
    CapWr32(gCapSwr, 0x5060, 1);
    for (i = 0; i < 200; i++) {
        if (CapRd32(gCapSwr, 0x5064) & 1U) break;
        KeStallExecutionProcessor(500);
    }
    gCapSwrDepth = (CapRd32(gCapSwr, 0x100) >> 10) & 0x1fU;
    AudDbg(L"AudCapStage", 6);

    /* WCD9390 reset on main TLMM GPIO101 (active low) */
    {
        PHYSICAL_ADDRESS tpa;
        volatile UCHAR *tlmm;
        ULONG orig, ctl;
        tpa.QuadPart = CAP_TLMM_BASE;
        tlmm = (volatile UCHAR *)MmMapIoSpaceEx(tpa, CAP_TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (!tlmm) { AudDbg(L"AudCapErr", 5); CapUnmapHw(); return STATUS_INSUFFICIENT_RESOURCES; }
        orig = CapRd32(tlmm, 101 * 0x1000U);
        ctl = (orig & ~0x3FFUL) | 0U | (7U << 6) | (1U << 9);
        CapWr32(tlmm, 101 * 0x1000U + 4U, 0);
        CapWr32(tlmm, 101 * 0x1000U, ctl);
        KeStallExecutionProcessor(50);
        CapWr32(tlmm, 101 * 0x1000U + 4U, 2U);
        KeStallExecutionProcessor(50);
        MmUnmapIoSpace((PVOID)tlmm, CAP_TLMM_SIZE);
    }
    for (i = 0; i < 1000; i++) {
        ULONG s = CapRd32(gCapSwr, 0x1090);
        ULONG d;
        for (d = 1; d <= 11; d++) {
            if (((s >> (d * 2)) & 0x3U) == 1U) { slaveDev = d; break; }
        }
        if (slaveDev) break;
        KeStallExecutionProcessor(200);
    }
    AudDbg(L"AudCapDev", slaveDev);
    if (!slaveDev) { AudDbg(L"AudCapErr", 6); CapUnmapHw(); return STATUS_UNSUCCESSFUL; }
    CapSleepMs(5);
    AudDbg(L"AudCapStage", 7);

    /* WCD9390 codec init and capture enable */
    gCapWcmdId = 0;
    gCapRcmdId = 0;
    for (i = 0; i < sizeof(kCapWcdProbe) / sizeof(kCapWcdProbe[0]); i++) {
        if (!CapSwrWriteReg((UCHAR)slaveDev, kCapWcdProbe[i].Reg, kCapWcdProbe[i].Val)) errs++;
        if (kCapWcdProbe[i].Reg == 0x3001 && kCapWcdProbe[i].Val == 0xc0) {
            CapSwrWaitWrEmpty();
            CapSleepMs(10);
        }
    }
    for (i = 0; i < sizeof(kCapWcdCapture) / sizeof(kCapWcdCapture[0]); i++) {
        if (!CapSwrWriteReg((UCHAR)slaveDev, kCapWcdCapture[i].Reg, kCapWcdCapture[i].Val)) errs++;
        if (kCapWcdCapture[i].Reg == 0x3025 && kCapWcdCapture[i].Val == 0x64) {
            CapSwrWaitWrEmpty();
            CapSleepMs(2);
        }
    }
    CapSwrWaitWrEmpty();
    CapSleepMs(2);
    AudDbg(L"AudCapWrErrs", errs);
    AudDbg(L"AudCapStage", 8);

    /* Slave DP1 and master port2 transport config */
    (void)CapSwrWriteReg((UCHAR)slaveDev, 0x120, 0x0f);
    (void)CapSwrWriteReg((UCHAR)slaveDev, 0x122, 0x01);
    (void)CapSwrWriteReg((UCHAR)slaveDev, 0x128, 0x02);
    (void)CapSwrWriteReg((UCHAR)slaveDev, 0x130, 0x00);
    (void)CapSwrWriteReg((UCHAR)slaveDev, 0x132, 0x01);
    (void)CapSwrWriteReg((UCHAR)slaveDev, 0x138, 0x02);
    CapWr32(gCapSwr, 0x1224, 0x0f000001UL);
    CapWr32(gCapSwr, 0x1228, 2U);
    CapWr32(gCapSwr, 0x1264, 1U);
    CapWr32(gCapSwr, 0x1268, 2U);
    CapSwrWaitWrEmpty();
    AudDbg(L"AudCapStage", 9);

    if (errs) { CapUnmapHw(); return STATUS_UNSUCCESSFUL; }
    CapUnmapHw();
    gCapHwReady = TRUE;
    return STATUS_SUCCESS;
}

/* ---- AudioReach capture commands ---- */
static NTSTATUS CapBasic(const UCHAR *Pkt, ULONG Len, ULONG ExpectOrig, PULONG OutStatus)
{
    UCHAR rsp[1024];
    ULONG rlen = 0, t;
    NTSTATUS st;
    if (OutStatus) *OutStatus = 0xFFFFFFFF;
    MojitoDspDrainCtrl();
    st = MojitoDspSend(Pkt, Len);
    if (!NT_SUCCESS(st)) return st;
    for (t = 0; t < 150; t++) {
        st = MojitoDspRecvCtrl(rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) return st;
        if (rlen >= 32 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001005UL &&
            *(ULONG UNALIGNED *)(rsp + 24) == ExpectOrig) {
            ULONG status = *(ULONG UNALIGNED *)(rsp + 28);
            if (OutStatus) *OutStatus = status;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS CapMapRegions(VOID)
{
    UCHAR pkt[60], rsp[1024];
    ULONG rlen = 0, t;
    NTSTATUS st;
    RtlZeroMemory(pkt, sizeof(pkt));
    *(ULONG *)(pkt + 0) = (6U << 4) | ((ULONG)sizeof(pkt) << 8);
    *(ULONG *)(pkt + 4) = 2U | (3U << 8);
    *(ULONG *)(pkt + 8) = 1;
    *(ULONG *)(pkt + 12) = 1;
    *(ULONG *)(pkt + 16) = 0x4003UL;
    *(ULONG *)(pkt + 20) = 0x0100100CUL;
    *(USHORT *)(pkt + 24) = 3;
    *(USHORT *)(pkt + 26) = 1;
    *(ULONG *)(pkt + 28) = 0;
    *(ULONG *)(pkt + 32) = gCapPhys.LowPart;
    *(ULONG *)(pkt + 36) = 1;
    *(ULONG *)(pkt + 40) = MJAD_CAP_BUF_BYTES;
    MojitoDspDrainCtrl();
    st = MojitoDspSend(pkt, sizeof(pkt));
    if (!NT_SUCCESS(st)) return st;
    for (t = 0; t < 150; t++) {
        st = MojitoDspRecvCtrl(rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) return st;
        if (rlen >= 28 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001001UL) {
            gCapMapHandle = *(ULONG UNALIGNED *)(rsp + 24);
            return STATUS_SUCCESS;
        }
        if (rlen >= 32 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001005UL &&
            *(ULONG UNALIGNED *)(rsp + 24) == 0x0100100CUL)
            return STATUS_UNSUCCESSFUL;
    }
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS CapUnmapRegions(VOID)
{
    UCHAR pkt[44], rsp[1024];
    ULONG rlen = 0, t;
    NTSTATUS st;
    if (!gCapMapped || !gCapMapHandle) return STATUS_SUCCESS;
    RtlZeroMemory(pkt, sizeof(pkt));
    *(ULONG *)(pkt + 0) = (6U << 4) | ((ULONG)sizeof(pkt) << 8);
    *(ULONG *)(pkt + 4) = 2U | (3U << 8);
    *(ULONG *)(pkt + 8) = 1;
    *(ULONG *)(pkt + 12) = 1;
    *(ULONG *)(pkt + 16) = 0x4003UL;
    *(ULONG *)(pkt + 20) = 0x0100100DUL;
    *(ULONG *)(pkt + 24) = gCapMapHandle;
    *(ULONG *)(pkt + 36) = 4; /* APM cmd header payload_size, as Linux q6apm */
    MojitoDspDrainCtrl();
    st = MojitoDspSend(pkt, sizeof(pkt));
    if (!NT_SUCCESS(st)) return st;
    for (t = 0; t < 60; t++) {
        st = MojitoDspRecvCtrl(rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) return st;
        if (rlen >= 32 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001005UL &&
            *(ULONG UNALIGNED *)(rsp + 24) == 0x0100100DUL) {
            ULONG s = *(ULONG UNALIGNED *)(rsp + 28);
            AudDbg(L"AudCapUnmap", s);
            return s ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
        }
        if (rlen >= 24 && *(ULONG UNALIGNED *)(rsp + 20) == 0x0100100DUL) {
            AudDbg(L"AudCapUnmap", 0x80000000UL);
            return STATUS_SUCCESS;
        }
    }
    return STATUS_IO_TIMEOUT;
}

static VOID CapSendRead(ULONG Slot)
{
    UCHAR pkt[56];
    ULONG phys = gCapPhys.LowPart + Slot * MJAD_CAP_SLOT_STRIDE;
    RtlZeroMemory(pkt, sizeof(pkt));
    *(ULONG *)(pkt + 0) = (6U << 4) | ((ULONG)sizeof(pkt) << 8);
    *(ULONG *)(pkt + 4) = 2U | (3U << 8);
    *(ULONG *)(pkt + 8) = 0x10000000UL;
    *(ULONG *)(pkt + 12) = 0x6024UL;
    *(ULONG *)(pkt + 16) = Slot;
    *(ULONG *)(pkt + 20) = 0x0400100BUL;
    *(ULONG *)(pkt + 24) = phys;
    *(ULONG *)(pkt + 28) = 1;
    *(ULONG *)(pkt + 32) = gCapMapHandle;
    *(ULONG *)(pkt + 36) = MJAD_CAP_PERIOD_BYTES;
    (VOID)MojitoDspSend(pkt, sizeof(pkt));
}

static VOID CapRingPush(const UCHAR *Src, ULONG Len)
{
    KIRQL irql;
    ULONG i;
    if (!gCapRing || !Len) return;
    if (Len > MJAD_CAP_BUF_BYTES) {
        Src += (Len - MJAD_CAP_BUF_BYTES);
        Len = MJAD_CAP_BUF_BYTES;
    }
    KeAcquireSpinLock(&gCapRingLock, &irql);
    if (gCapRingCnt + Len > MJAD_CAP_BUF_BYTES) {
        ULONG drop = gCapRingCnt + Len - MJAD_CAP_BUF_BYTES;
        gCapRingTail = (gCapRingTail + drop) % MJAD_CAP_BUF_BYTES;
        gCapRingCnt -= drop;
        InterlockedIncrement(&gCapOverruns);
    }
    for (i = 0; i < Len; i++) {
        gCapRing[gCapRingHead] = Src[i];
        gCapRingHead = (gCapRingHead + 1) % MJAD_CAP_BUF_BYTES;
    }
    gCapRingCnt += Len;
    KeReleaseSpinLock(&gCapRingLock, irql);
}

static VOID CapThreadThunk(PVOID Ctx)
{
    ULONG i;
    UNREFERENCED_PARAMETER(Ctx);
    for (i = 0; i < MJAD_CAP_SLOTS; i++) CapSendRead(i);
    while (!InterlockedCompareExchange(&gCapThreadStop, 0, 0)) {
        UCHAR rsp[512];
        ULONG rlen = 0;
        NTSTATUS st = MojitoDspRecvReadDone(rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) { KeStallExecutionProcessor(1000); continue; }
        if (rlen >= 64 && *(ULONG UNALIGNED *)(rsp + 20) == 0x05001005UL) {
            ULONG tok = *(ULONG UNALIGNED *)(rsp + 16) & 0xFUL;
            ULONG status = *(ULONG UNALIGNED *)(rsp + 24);
            ULONG sz = *(ULONG UNALIGNED *)(rsp + 40);
            if (tok < MJAD_CAP_SLOTS) {
                if (status == 0 && sz > 0) {
                    const UCHAR *cb = (const UCHAR *)gCapVa + tok * MJAD_CAP_SLOT_STRIDE;
                    if (sz > MJAD_CAP_SLOT_STRIDE) sz = MJAD_CAP_SLOT_STRIDE;
                    KeMemoryBarrier();
                    if (!InterlockedCompareExchange(&gCapLive, 0, 0)) {
                        ULONG j;
                        for (j = 0; j + 1 < sz; j += 2) {
                            SHORT sv = (SHORT)((USHORT)cb[j] | ((USHORT)cb[j + 1] << 8));
                            if (sv > 6 || sv < -6) { gCapLive = 1; break; }
                        }
                    }
                    if (InterlockedCompareExchange(&gCapFirstLog, 1, 0) == 0) {
                        AudDbg(L"AudCapFSt", status);
                        AudDbg(L"AudCapFSz", sz);
                        AudDbg(L"AudCapFTk", tok);
                        AudDbg(L"AudCapF0", *(ULONG UNALIGNED *)cb);
                        AudDbg(L"AudCapF1", *(ULONG UNALIGNED *)(cb + 4));
                        AudDbg(L"AudCapFL", *(ULONG UNALIGNED *)(cb + (sz >= 4 ? sz - 4 : 0)));
                        AudDbg(L"AudCapS1", *(ULONG UNALIGNED *)((const UCHAR *)gCapVa + MJAD_CAP_SLOT_STRIDE));
                    }
                    CapRingPush(cb, sz);
                    InterlockedIncrement(&gCapRxChunks);
                    InterlockedIncrement(&gCapScanChunks);
                }
                if (!InterlockedCompareExchange(&gCapThreadStop, 0, 0)) {
                    if (status == 0) {
                        CapSendRead(tok);
                    } else {
                        KeStallExecutionProcessor(1000);
                        CapSendRead(tok);
                    }
                }
            }
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

VOID MojitoDspCaptureFlush(VOID)
{
    KIRQL irql;
    KeAcquireSpinLock(&gCapRingLock, &irql);
    gCapRingHead = gCapRingTail = gCapRingCnt = 0;
    KeReleaseSpinLock(&gCapRingLock, irql);
}

ULONG MojitoDspCaptureRead(UCHAR *Dst, ULONG Len)
{
    KIRQL irql;
    ULONG copied = 0;
    if (!Dst || !Len) return 0;
    KeAcquireSpinLock(&gCapRingLock, &irql);
    while (copied < Len && gCapRingCnt > 0 && gCapRing) {
        Dst[copied++] = gCapRing[gCapRingTail];
        gCapRingTail = (gCapRingTail + 1) % MJAD_CAP_BUF_BYTES;
        gCapRingCnt--;
    }
    KeReleaseSpinLock(&gCapRingLock, irql);
    if (copied < Len) {
        RtlZeroMemory(Dst + copied, Len - copied);
        InterlockedIncrement(&gCapUnderruns);
    }
    return copied;
}

static VOID CapStopThread(VOID)
{
    LARGE_INTEGER to;
    gCapThreadStop = 1;
    if (gCapThreadObj) {
        to.QuadPart = -2000LL * 10000LL;
        (VOID)KeWaitForSingleObject(gCapThreadObj, Executive, KernelMode, FALSE, &to);
        ObDereferenceObject(gCapThreadObj);
        gCapThreadObj = NULL;
    }
    if (gCapThreadHandle) { ZwClose(gCapThreadHandle); gCapThreadHandle = NULL; }
}

static VOID CapTeardownSession(BOOLEAN devOpen, BOOLEAN streamOpen, PULONG StatusOut)
{
    ULONG status = 0xFFFFFFFF;
    if (streamOpen)
        (void)CapBasic(A5PktStopStream, sizeof(A5PktStopStream), 0x01001003UL, &status);
    if (devOpen)
        (void)CapBasic(A5PktStopDev, sizeof(A5PktStopDev), 0x01001003UL, &status);
    if (gCapMapped) {
        (void)CapUnmapRegions();
        gCapMapped = FALSE;
        gCapMapHandle = 0;
    }
    if (streamOpen)
        (void)CapBasic(A5PktCloseStream, sizeof(A5PktCloseStream), 0x01001004UL, &status);
    if (devOpen)
        (void)CapBasic(A5PktCloseDev, sizeof(A5PktCloseDev), 0x01001004UL, &status);
    MojitoDspFlushReadDone();
    if (StatusOut) *StatusOut = status;
}

#define CAP_MAX_ATTEMPTS 12

NTSTATUS MojitoDspCaptureOpen(VOID)
{
    NTSTATUS st = STATUS_UNSUCCESSFUL;
    ULONG status = 0xFFFFFFFF;
    PHYSICAL_ADDRESS lo, hi, bnd;
    ULONG i, attempt;
    BOOLEAN openedDev, openedStream;
    struct { const UCHAR *P; ULONG L; } cfgs[] = {
        { A5PktBeCdmaCfg, sizeof(A5PktBeCdmaCfg) },
        { A5PktBeLogEn, sizeof(A5PktBeLogEn) },
        { A5PktBeLogCfg, sizeof(A5PktBeLogCfg) },
        { A5PktFeLogEn, sizeof(A5PktFeLogEn) },
        { A5PktFeLogCfg, sizeof(A5PktFeLogCfg) },
        { A5PktFeMfcFmt, sizeof(A5PktFeMfcFmt) },
        { A5PktFeCnvFmt, sizeof(A5PktFeCnvFmt) },
        { A5PktFeEncFmt, sizeof(A5PktFeEncFmt) },
    };

    if (!gDspInitOk) return STATUS_UNSUCCESSFUL;
    KeWaitForSingleObject(&gCmdMutex, Executive, KernelMode, FALSE, NULL);
    AudDbg(L"AudCapOpen", 1);
    st = DspEnsureOpen();
    if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 10); goto Done; }
    if (!gCapVa) {
        lo.QuadPart = 0x80000000ULL; hi.QuadPart = 0xFFFFFFFFULL; bnd.QuadPart = 0;
        gCapVa = MmAllocateContiguousMemorySpecifyCache(MJAD_CAP_BUF_BYTES, lo, hi, bnd, MmNonCached);
        if (!gCapVa) { st = STATUS_INSUFFICIENT_RESOURCES; AudDbg(L"AudCapErr", 12); goto Done; }
        gCapPhys = MmGetPhysicalAddress(gCapVa);
        RtlZeroMemory(gCapVa, MJAD_CAP_BUF_BYTES);
    }
    if (gCapPhys.HighPart != 0) { st = STATUS_UNSUCCESSFUL; AudDbg(L"AudCapErr", 13); goto Done; }
    st = SmmuEnsure();
    if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 14); goto Done; }

    for (attempt = 0; attempt < CAP_MAX_ATTEMPTS; attempt++) {
        openedDev = FALSE;
        openedStream = FALSE;
        status = 0xFFFFFFFF;
        MojitoDspFlushReadDone();
        MojitoDspCaptureFlush();
        *(volatile LONG *)&gCapRxChunks = 0;
        *(volatile LONG *)&gCapOverruns = 0;
        *(volatile LONG *)&gCapUnderruns = 0;
        *(volatile LONG *)&gCapFirstLog = 0;
        *(volatile LONG *)&gCapLive = 0;
        *(volatile LONG *)&gCapScanChunks = 0;

        if (!gCapHwReady || attempt > 0) {
            st = CapHwInit();
            if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 11); goto Done; }
            gCapHwReady = TRUE;
        }
        st = CapBasic(A5PktOpenDev, sizeof(A5PktOpenDev), 0x01001000UL, &status);
        if (!NT_SUCCESS(st) || status) { AudDbg(L"AudCapErr", 20); goto FailAttempt; }
        openedDev = TRUE;
        st = CapBasic(A5PktOpenStream, sizeof(A5PktOpenStream), 0x01001000UL, &status);
        if (!NT_SUCCESS(st) || status) { AudDbg(L"AudCapErr", 21); goto FailAttempt; }
        openedStream = TRUE;
        for (i = 0; i < sizeof(cfgs) / sizeof(cfgs[0]); i++) {
            st = CapBasic(cfgs[i].P, cfgs[i].L, 0x01001006UL, &status);
            if (!NT_SUCCESS(st) || status) { AudDbg(L"AudCapErr", 30 + i); goto FailAttempt; }
        }
        if (!gCapMapped) {
            st = CapMapRegions();
            if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 15); goto FailAttempt; }
            gCapMapped = TRUE;
            AudDbg(L"AudCapPhys", gCapPhys.LowPart);
            AudDbg(L"AudCapHnd", gCapMapHandle);
        }
        RtlZeroMemory(gCapVa, MJAD_CAP_BUF_BYTES);
        st = CapBasic(A5PktPrepDev, sizeof(A5PktPrepDev), 0x01001001UL, &status);
        if (!NT_SUCCESS(st) || status) { AudDbg(L"AudCapErr", 40); goto FailAttempt; }
        st = CapBasic(A5PktPrepStream, sizeof(A5PktPrepStream), 0x01001001UL, &status);
        if (!NT_SUCCESS(st) || status) { AudDbg(L"AudCapErr", 41); goto FailAttempt; }
        st = CapBasic(A5PktStartDev, sizeof(A5PktStartDev), 0x01001002UL, &status);
        if (!NT_SUCCESS(st) || status) { AudDbg(L"AudCapErr", 42); goto FailAttempt; }
        st = CapBasic(A5PktStartStream, sizeof(A5PktStartStream), 0x01001002UL, &status);
        if (!NT_SUCCESS(st) || status) { AudDbg(L"AudCapErr", 43); goto FailAttempt; }

        gCapThreadStop = 0;
        {
            HANDLE h = NULL;
            st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, CapThreadThunk, NULL);
            if (!NT_SUCCESS(st)) { AudDbg(L"AudCapErr", 44); goto FailAttempt; }
            (VOID)ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode,
                                            (PVOID *)&gCapThreadObj, NULL);
            gCapThreadHandle = h;
        }
        for (i = 0; i < 100; i++) {
            if (InterlockedCompareExchange(&gCapLive, 0, 0)) break;
            if (InterlockedCompareExchange(&gCapScanChunks, 0, 0) >= 3) break;
            CapSleepMs(2);
        }
        if (InterlockedCompareExchange(&gCapLive, 0, 0)) {
            gCapRunning = TRUE;
            AudDbg(L"AudCapAttempts", attempt + 1);
            AudDbg(L"AudCapStage", 10);
            st = STATUS_SUCCESS;
            goto Done;
        }
        AudDbg(L"AudCapRetry", attempt + 1);
        CapStopThread();
        CapTeardownSession(openedDev, openedStream, &status);
        gCapHwReady = FALSE;
        st = STATUS_UNSUCCESSFUL;
        continue;

FailAttempt:
        if (gCapThreadHandle || gCapThreadObj) CapStopThread();
        CapTeardownSession(openedDev, openedStream, &status);
        if (attempt + 1 < CAP_MAX_ATTEMPTS) {
            gCapHwReady = FALSE;
            continue;
        }
        st = STATUS_UNSUCCESSFUL;
        goto Done;
    }
    st = STATUS_UNSUCCESSFUL;
Done:
    AudDbg(L"AudCapOpenSt", (ULONG)st);
    KeReleaseMutex(&gCmdMutex, FALSE);
    return st;
}

VOID MojitoDspCaptureClose(VOID)
{
    ULONG status = 0xFFFFFFFF;
    if (!gDspInitOk) return;
    KeWaitForSingleObject(&gCmdMutex, Executive, KernelMode, FALSE, NULL);
    if (gCapRunning) {
        CapStopThread();
        MojitoDspDrainCtrl();
        CapTeardownSession(TRUE, TRUE, &status);
        gCapRunning = FALSE;
        AudDbg(L"AudCapClose", status);
        AudDbg(L"AudCapRx", (ULONG)gCapRxChunks);
        AudDbg(L"AudCapOver", (ULONG)gCapOverruns);
        AudDbg(L"AudCapUnder", (ULONG)gCapUnderruns);
    }
    KeReleaseMutex(&gCmdMutex, FALSE);
}
