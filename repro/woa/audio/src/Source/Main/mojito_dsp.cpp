/* Mojito TB522FU audio DSP/amp backend (kernel).
 * Talks to mojito_batt's \Device\MojitoAdsp GPR transport and drives the
 * six AW88461 amplifiers + Secondary TDM pins. */
#include <ntddk.h>
#include "definitions.h"
#include "mojito_dsp.h"
#include "audio_cmd_blobs.h"
#include "acf_regs.h"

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

static VOID AudDbg(PCWSTR Name, ULONG Value)
{
    HANDLE h = NULL;
    UNICODE_STRING n;
    if (!g_MojitoDriverObject) return;
    if (!NT_SUCCESS(IoOpenDriverRegistryKey(g_MojitoDriverObject, DriverRegKeyParameters,
                                            KEY_SET_VALUE, 0, &h))) return;
    RtlInitUnicodeString(&n, Name);
    (VOID)ZwSetValueKey(h, &n, 0, REG_DWORD, &Value, sizeof(Value));
    ZwClose(h);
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

static NTSTATUS DspOpen(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    if (gDev) return STATUS_SUCCESS;
    RtlInitUnicodeString(&name, L"\\Device\\MojitoAdsp");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    return ZwCreateFile(&gDev, 0xC0100000, &oa, &iosb, NULL, 0,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                        FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
}

static NTSTATUS DspIoctl(ULONG Code, VOID *In, ULONG InLen, VOID *Out, ULONG OutLen, ULONG *Bytes)
{
    IO_STATUS_BLOCK iosb;
    NTSTATUS st;
    if (!gDev) return STATUS_INVALID_HANDLE;
    RtlZeroMemory(&iosb, sizeof(iosb));
    /* Handle was opened FILE_SYNCHRONOUS_IO_NONALERT; kernel callers must pass
       a NULL event handle (not a KEVENT pointer) to ZwDeviceIoControlFile. */
    st = ZwDeviceIoControlFile(gDev, NULL, NULL, NULL, &iosb, Code, In, InLen, Out, OutLen);
    if (st == STATUS_PENDING) {
        /* Should not happen on a synchronous handle; avoid hanging. */
        st = STATUS_IO_TIMEOUT;
    } else if (NT_SUCCESS(st)) {
        /* Use the driver's exact final status (including positive STATUS_TIMEOUT). */
        st = iosb.Status;
    }
    if (Bytes) *Bytes = (ULONG)iosb.Information;
    return st;
}

NTSTATUS MojitoDspSend(const VOID *Pkt, ULONG Len);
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

NTSTATUS MojitoDspRecv(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs)
{
    UCHAR tmp[1024];
    ULONG bytes = 0;
    NTSTATUS st;
    ULONG code = (TimeoutMs == 0) ? MJA_IOCTL_RECV_NB : MJA_IOCTL_RECV_WAIT;
    if (Cap > sizeof(tmp) - 4) Cap = sizeof(tmp) - 4;
    RtlZeroMemory(tmp, sizeof(tmp));
    st = DspIoctl(code, tmp, 1, tmp, Cap + 4, &bytes);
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

VOID MojitoDspFlush(VOID)
{
    UCHAR tmp[8];
    ULONG bytes = 0;
    RtlZeroMemory(tmp, sizeof(tmp));
    (VOID)DspIoctl(MJA_IOCTL_FLUSH, tmp, 0, tmp, sizeof(tmp), &bytes);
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
    st = MojitoDspSend(Pkt, PktLen);
    if (!NT_SUCCESS(st)) {
        AudDbg(L"AudErrSt", (ULONG)st);
        AudDbg(L"AudErrStep", 1);
        return st;
    }
    for (t = 0; t < 50; t++) {
        st = MojitoDspRecv(rsp, sizeof(rsp), &rlen, 20);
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
    AudDbg(L"AudStage", 1);
    st = DspOpen();
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 1); return st; }
    MojitoDspFlush();
    AudDbg(L"AudStage", 2);

    lo.QuadPart = 0x80000000ULL; hi.QuadPart = 0xFFFFFFFFULL; bnd.QuadPart = 0;
    if (!gPcmVa) {
        gPcmVa = MmAllocateContiguousMemorySpecifyCache(MJAD_PCM_BYTES, lo, hi, bnd, MmNonCached);
        if (!gPcmVa) { AudDbg(L"AudErr", 2); return STATUS_INSUFFICIENT_RESOURCES; }
        gPcmPhys = MmGetPhysicalAddress(gPcmVa);
    }
    gPcmSize = MJAD_PCM_BYTES;
    AudDbg(L"AudPhysLo", gPcmPhys.LowPart);
    if (gPcmPhys.HighPart != 0) { AudDbg(L"AudErr", 3); return STATUS_UNSUCCESSFUL; }
    AudDbg(L"AudStage", 3);

    st = SmmuRegister();
    AudDbg(L"AudSmmuSt", (ULONG)st);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 4); return st; }
    AudDbg(L"AudStage", 4);

    /* Map TLMM and bring up I2C/ACF; TDM pins configured here. */
    {
        PHYSICAL_ADDRESS pa;
        pa.QuadPart = TLMM_BASE;
        mTlmm = (volatile UINT8 *)MmMapIoSpaceEx(pa, TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (!mTlmm) { AudDbg(L"AudErr", 5); return STATUS_INSUFFICIENT_RESOURCES; }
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
    st = MojitoDspSend(mapPkt, mlen);
    if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 21); goto Cleanup; }
    st = STATUS_IO_TIMEOUT;
    for (t = 0; t < 50; t++) {
        st = MojitoDspRecv(rsp, sizeof(rsp), &rlen, 20);
        if (st == STATUS_IO_TIMEOUT) continue;
        if (!NT_SUCCESS(st)) { AudDbg(L"AudErr", 22); break; }
        if (rlen >= 28 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001001) {
            gMapHandle = *(ULONG UNALIGNED *)(rsp + 24);
            st = STATUS_SUCCESS;
            break;
        }
        if (rlen >= 32 && *(ULONG UNALIGNED *)(rsp + 20) == 0x02001005) {
            st = STATUS_UNSUCCESSFUL;
            break;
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
    RtlCopyMemory((PUCHAR)gPcmVa + Slot * MJAD_PERIOD_BYTES, Data, Len);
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
