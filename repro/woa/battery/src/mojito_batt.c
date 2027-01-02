/*
 * mojito_batt.sys - TB522FU (SM8750 mojito) battery over ADSP pmic_glink.
 *
 * Adapted from nx789j-woa adsp/nxbatt (MIT, Copyright (c) 2026 nx789j-woa
 * contributors) for mojito: SMEM GLINK edge lpass (remote pid 2), channel
 * PMIC_RTR_ADSP_APPS, pmic_glink battmgr property queries (owner 0x800A).
 * Polling only: RX from the SMEM FIFO, TX doorbell via IPCC (LPASS=3,
 * signal 0). ADSP firmware is loaded by MojitoAdspLoad() in this driver.
 */
#include <ntddk.h>
#include <wmistr.h>
#include <wmilib.h>
#include <batclass.h>
#include "mojito_ucsi_if.h"
#include "mojito_adsp.h"
#include "graph_pkts.h"

#define NOMINAL_MV      3870    /* 1S-equivalent: gauge reports uAh; 12.7 Ah pack */
#define DEFAULT_UAH     12700000

#define SMEM_PA         0x81D00000ULL
#define SMEM_SIZE       0x200000
#define MUTEX_PA        0x01F43000ULL   /* TCSR mutex block, lock 3 (SMEM) */
#define IPCC_PA         0x00406000ULL
#define IPCC_SEND_ID    0x0C
#define IPCC_ADSP_GLINK ((3u << 16) | 0u)
#define REMOTE_PID      2
#define ITEM_DESC       478
#define ITEM_FIFO0      479
#define ITEM_FIFO1      480
#define FIFO0_SIZE      0x4000
#define CHAN_NAME       "PMIC_RTR_ADSP_APPS"
#define LCID            1
#define N_INTENTS       4
#define INTENT_SIZE     1024

/* ADSP GPR/AudioReach channel: second logical channel on the same GLINK edge */
#define ACHAN_NAME      "adsp_apps"
#define ALCID           2
#define A_N_INTENTS     20
#define A_INTENT_SIZE   512
#define A_RX_SIZE       2048
#define PCM_BYTES       (64 * 1024)

/* Sensor transport channels on the same GLINK edge:
   IPCRTR carries QRTR/QMI to the ADSP SSC service; fastrpcglink-apps-dsp
   carries FastRPC invokes for the sensor PD (and the audio PD listener). */
#define SSC_NAME        "IPCRTR"
#define SLCID           3
#define S_N_INTENTS     8
#define S_INTENT_SIZE   4096
#define S_RX_SIZE       8192
#define S_MAX_INTENTS   64

#define FRPC_NAME       "fastrpcglink-apps-dsp"
#define FLCID           4
#define F_N_INTENTS     8
#define F_INTENT_SIZE   1024
#define F_RX_SIZE       2048
#define FRPC_MAX_PENDING 8
#define FRPC_MAX_IOV    16
#define FRPC_MAX_PD     2
#define FRPC_TX_SCRATCH 8192

/* Sensor device kinds (shared extension header for FILE_DEVICE_UNKNOWN nodes) */
#define DEVK_AUX        1
#define DEVK_ALS        2
#define DEVK_QSD        3
#define DEVK_HAP        4
#define DEVK_SSC        5

/* Custom IOCTLs for the user-mode SSC service (device type 0x8300) */
#define MJT_SSC_SEND        CTL_CODE(0x8300, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJT_SSC_RECV        CTL_CODE(0x8300, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJT_SSC_STATUS      CTL_CODE(0x8300, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define MJT_SSC_SET_RECORD  CTL_CODE(0x8300, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* Erhai sensor stack IOCTL codes used by qcom_sensors.exe/.sys */
#define MJT_IOCTL_ALS_READY  0x226090
#define MJT_IOCTL_ALS_FRPC   0x22608c
#define MJT_IOCTL_HAP_STATUS 0x226094
#define MJT_IOCTL_HAP_CTRL   0x2260cc
#define MJT_IOCTL_SENSOR_REC 0x226098

#define GPR_DOMAIN_ADSP 2
#define GPR_DOMAIN_APPS 3
#define GPR_APM_SRC_PORT 1
#define GPR_APM_DST_PORT 1
#define APM_CMD_GET_SPF_STATE     0x01001021
#define APM_CMD_RSP_GET_SPF_STATE 0x02001007
#define GPR_BASIC_RSP_RESULT      0x02001005

#define G_VERSION       0
#define G_VERSION_ACK   1
#define G_OPEN          2
#define G_CLOSE         3
#define G_OPEN_ACK      4
#define G_INTENT        5
#define G_RX_DONE       6
#define G_RX_INTENT_REQ 7
#define G_RX_INTENT_REQ_ACK 8
#define G_TX_DATA       9
#define G_CLOSE_ACK     11
#define G_TX_DATA_CONT  12
#define G_READ_NOTIF    13
#define G_RX_DONE_W_REUSE 14
#define G_SIGNALS       15

#define BM_OWNER        0x800A
#define BM_REQ          1
#define BM_BAT_PROP_GET 0x30
#define BM_BAT_PROP_SET 0x31
#define BM_USB_PROP_GET 0x32
#define BM_CHG_CTRL_LIMIT 0x48
#define BM_PROP_MAX     32
#define BM_CHG_PROP_EN    24
#define BM_CHG_PROP_START 25
#define BM_CHG_PROP_END   26
#define BM_CHG_START_MIN  50
#define BM_CHG_START_MAX  95
#define BM_CHG_END_MIN    55
#define BM_CHG_END_MAX    100
#define BM_CHG_DELTA_DEF  5

/* UCSI over pmic_glink (same owner/opcodes as Linux ucsi_glink) */
#define UC_OWNER        0x800B
#define UC_REQ          1
#define UC_READ_BUF     0x11
#define UC_WRITE_BUF    0x12
#define UC_NOTIFY       0x13

typedef struct {
    PDEVICE_OBJECT Self, Lower;
    PETHREAD Thread;
    KEVENT Stop;
    volatile UCHAR *Smem, *Mutex, *Ipcc;
    volatile ULONG *Desc;              /* [0] tx tail [1] tx head [2] rx tail [3] rx head */
    volatile UCHAR *TxFifo, *RxFifo;
    ULONG TxLen, RxLen;
    ULONG Features, VersionOk, OpenAcked, RemoteOpen, Rcid;
    ULONG LIntAdvertised;
    ULONG RIntentId[8], RIntentSize[8], RIntentBusy[8], RIntents;
    ULONG LIntentNext;
    UCHAR Rx[INTENT_SIZE];
    ULONG RxGot, RxLenTotal;
    /* second channel: ADSP AudioReach GPR (adsp_apps) */
    ULONG AOpenReqSent, AOpenAcked, ARemoteOpen, ARcid;
    ULONG AIntAdvertised;
    ULONG ARIntentId[128], ARIntentSize[128], ARIntentBusy[128], ARIntents;
    ULONG ALIntentNext;
    ULONG AReqPending, AReqCount, AReqAck, AReqGranted, AIntMax, AIntBig;
    UCHAR ARx[A_RX_SIZE];
    ULONG ARxGot, ARxLenTotal;
    ULONG AGprSent, AGprRsp, AGprOpcode, AGprLen, AGprSrcPort, AGprDestPort;
    ULONG AGprW[6], AGprBad;
    ULONG AGprRspCmd, AGprLastStatus, AGraphRsp, AGraphLastStatus;
    ULONG AGraphSent, AGraph0Status, AGraph40Status;
    /* host GPR bridge via registry */
    HANDLE RegKey;
    ULONG RegSeqLast, RegTxLen, RegTxPending, RegTxDone, RegRxSeq, RegRxOpcode;
    UCHAR RegTxBuf[1024], RegRxBuf[1024];
    ULONG RegRxLen;
    PVOID PcmVa, PcmTmp;
    ULONG PcmLoadSeq, PcmLoadedSeq;
    ULONG Prop[BM_PROP_MAX], PropSeen, Usb[8], UsbSeen;
    ULONG ReportFullUah, AdspFullUah, LearnedFullUah, AdspFullLogged;
    ULONG ReplySeq;
    /* GLINK stall diagnostics */
    ULONG DiagLastCmd, DiagLastP1, DiagLastP2, DiagPumpErr;
    /* charge-control threshold (ADSP battmgr opcode 0x48 + props 24..26) */
    ULONG ChargeAck, ChargeResult, ChargeRspLen;
    ULONG ChargeSent, ChargeFails, ChargeTries;
    ULONG ChargeLastValid, ChargeCfgEnable, ChargeCfgEnd, ChargeCfgDelta;
    ULONG ChargeLastP0, ChargeUsbSig;
    /* measured physical stop via BATT_CHG_CTRL_LIM (property 10) = 0 */
    ULONG ChgLimInit, ChgLimStopped, ChgLimValid, ChgLimVal, ChgLimMaxUsed;
    ULONG ChgLimAck, ChgLimFails;
    /* audio GPR transport control device (audio driver <-> GLINK) */
    PDEVICE_OBJECT AuxDev;
    ULONG AuxRecvLog;
    KSPIN_LOCK GprLock;
    KEVENT GprRxEvt;
    UCHAR GprRing[16][512];
    ULONG GprRingLen[16];
    ULONG GprRingHead, GprRingTail, GprRingDrops;
    UCHAR TxScratch[FRPC_TX_SCRATCH];
    /* IPCRTR (SSC/QRTR) channel */
    ULONG SOpenReqSent, SOpenAcked, SRemoteOpen, SRcid;
    ULONG SIntAdvertised;
    ULONG SRIntentId[S_MAX_INTENTS], SRIntentSize[S_MAX_INTENTS], SRIntentBusy[S_MAX_INTENTS], SRIntents;
    ULONG SReqPending, SReqCount, SReqAck;
    ULONG SLLIntentNext;
    UCHAR SRx[S_RX_SIZE];
    ULONG SRxGot, SRxLenTotal;
    KSPIN_LOCK SscLock;
    KEVENT SscEvt;
    UCHAR SscRing[16][S_RX_SIZE];
    ULONG SscRingLen[16];
    ULONG SscRingHead, SscRingTail;
    ULONG SscRxCount, SscTxCount, SscRingDrops, SscBad;
    /* fastrpcglink-apps-dsp channel */
    ULONG FOpenReqSent, FOpenAcked, FRemoteOpen, FRcid;
    ULONG FIntAdvertised;
    ULONG FRIntentId[8], FRIntentSize[8], FRIntentBusy[8], FRIntents;
    ULONG FReqPending, FReqCount, FReqAck;
    ULONG FLLIntentNext;
    UCHAR FRx[F_RX_SIZE];
    ULONG FRxGot, FRxLenTotal;
    ULONG FrpcRxCount, FrpcTxCount, FrpcBad, FrpcTimeouts;
    LONG FrpcLastRetval; ULONG FrpcLastHandle, FrpcLastSc;
    struct FRPEND {
        ULONG InUse;
        ULONGLONG Ctx;
        PIRP Irp;
        PUCHAR Flat;
        ULONG FlatOutLen;
        ULONG Handle, Sc;
        ULONG ClientId;
        ULONG InBufs, NSc;
        ULONG Off[FRPC_MAX_IOV];
        ULONG Len[FRPC_MAX_IOV];
        ULONG FlatOff[FRPC_MAX_IOV];
        ULONG FlatLen[FRPC_MAX_IOV];
        ULONG Pd;
        PVOID Buf;
        PHYSICAL_ADDRESS Phys;
        ULONG BufSize;
    } FrpcPend[FRPC_MAX_PENDING];
    KSPIN_LOCK FrpcLock;
    KMUTEX FrpcMutex;
    ULONG FrpcSeq;
    PVOID FrpcBuf[FRPC_MAX_PD];
    PHYSICAL_ADDRESS FrpcPhys[FRPC_MAX_PD];
    ULONG FrpcBufSize[FRPC_MAX_PD];
    ULONG FrpcPid[FRPC_MAX_PD];
    ULONG FrpcBusy[FRPC_MAX_PD];
    KEVENT FrpcPdEvt[FRPC_MAX_PD];
    ULONG FrpcSmmuDone, FrpcSmmuSt, FrpcSmmuOut[8];
    /* sensor record cache (0x20-byte records read by qcom_sensors.sys) */
    UCHAR SensorRec[16][0x20];
    KSPIN_LOCK SensorLock;
    ULONG SensorRecSeq[16];
    /* sensor device objects */
    PDEVICE_OBJECT AlsDev, QsdDev, HapDev, SscDev;
    ULONG AlsOpenCount;
    /* battery class */
    PDEVICE_OBJECT Pdo;
    PVOID Class;
    WMILIB_CONTEXT Wmi;
    KSPIN_LOCK Lock;
    ULONG Valid, Tag;
    ULONG SProp[BM_PROP_MAX], SUsb[8];
    ULONG Rounds;
    ULONG LastPowerState, LastUsbOnline, LastPercent;
    ULONG NotifyActive, NotifyPowerState, NotifyLow, NotifyHigh;
    ULONG BattInitSt, BattNotifySt, BattUpdateSt, BattNotifyCnt, BattUpdateCnt;
    ULONG BattAskFails;
    /* UCSI PPM bridge for mojito_ucsi (owner 0x800B) */
    UCHAR Ucsi[300]; ULONG UcsiLen, UcsiResp, UcsiWResp, UcsiWRet;
    ULONG UcsiNotify, UcsiLastNotify, UcsiOther;
    PCALLBACK_OBJECT UcsiObj; PVOID UcsiReg;
    MOJITO_UCSI_REQ *volatile UcsiReq;
    volatile LONG UcsiUp;
    ULONG UcsiNotifySent, UcsiOps, UcsiFails;
    KEVENT Kick;
    ULONG FrpcLogHead;
    struct {
        ULONG Handle, Sc, Pd, ClientId, NSc, InBufs;
        LONG Retval;
        ULONG Pad;
        ULONGLONG Ctx;
        UCHAR Out0[16];
        UCHAR Out1[16];
    } FrpcLog[24];
} MJB;

typedef struct { ULONG PdType; ULONG ClientId; } ALSCTX;

static void RegDword(PCWSTR Name, ULONG V)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_batt\\Parameters", Name, REG_DWORD, &V, sizeof(V));
}
static void DiagMark(MJB *x, PCWSTR Name, ULONG V)
{
    RegDword(Name, V);
    if (x && x->RegKey) { (VOID)ZwFlushKey(x->RegKey); }
}

static ULONG RegGetD(HANDLE h, PCWSTR Name, ULONG def)
{
    UNICODE_STRING n;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len;
    if (!h) return def;
    RtlInitUnicodeString(&n, Name);
    if (!NT_SUCCESS(ZwQueryValueKey(h, &n, KeyValuePartialInformation, k, sizeof(buf), &len)) || k->Type != REG_DWORD)
        return def;
    return *(ULONG *)k->Data;
}

static ULONG RegGetServiceD(PCWSTR Name, ULONG def)
{
    UNICODE_STRING k;
    OBJECT_ATTRIBUTES oa;
    HANDLE h = NULL;
    ULONG v = def;
    RtlInitUnicodeString(&k, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_batt\\Parameters");
    InitializeObjectAttributes(&oa, &k, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) {
        v = RegGetD(h, Name, def);
        ZwClose(h);
    }
    return v;
}

static void RegSetBin(HANDLE h, PCWSTR Name, const void *Data, ULONG Len);
static BOOLEAN SendGprBuf(MJB *x, const UCHAR *Data, ULONG Len);

static PDRIVER_OBJECT gDrv;
static UNICODE_STRING gRegPath;
static WCHAR gRegBuf[260];
static ULONGLONG gDiagLoadTick;
static ULONGLONG DiagNow(VOID) { LARGE_INTEGER t; KeQuerySystemTimePrecise(&t); return (ULONGLONG)t.QuadPart; }

/* uncached copies (device-ish memory: aligned 32-bit accesses only) */
static ULONG Rd32(volatile UCHAR *p) { return *(volatile ULONG *)p; }
static void Wr32(volatile UCHAR *p, ULONG v) { *(volatile ULONG *)p = v; }

/* ---------- SMEM ---------- */
static BOOLEAN SmemLock(MJB *x)
{
    ULONG i;
    for (i = 0; i < 1000; i++) {
        Wr32(x->Mutex, 1);
        KeMemoryBarrier();
        if (Rd32(x->Mutex) == 1) return TRUE;
        KeStallExecutionProcessor(10);
    }
    return FALSE;
}
static void SmemUnlock(MJB *x) { KeMemoryBarrier(); Wr32(x->Mutex, 0); }

typedef struct { volatile UCHAR *Hdr; ULONG Size, Cacheline; } PART;

static BOOLEAN SmemPart(MJB *x, PART *P)
{
    volatile UCHAR *t = x->Smem + SMEM_SIZE - 0x1000;
    ULONG n, i;
    if (Rd32(t) != 0x434F5424 || Rd32(t + 4) != 1) return FALSE;      /* "$TOC" v1 */
    n = Rd32(t + 8);
    if (n > 64) return FALSE;
    for (i = 0; i < n; i++) {
        volatile UCHAR *e = t + 32 + i * 48;
        ULONG off = Rd32(e), size = Rd32(e + 4), hosts = Rd32(e + 12);
        USHORT h0 = (USHORT)(hosts & 0xFFFF), h1 = (USHORT)(hosts >> 16);
        if (!((h0 == 0 && h1 == REMOTE_PID) || (h0 == REMOTE_PID && h1 == 0))) continue;
        if (off == 0 || size == 0 || off + size > SMEM_SIZE) return FALSE;
        P->Hdr = x->Smem + off; P->Size = size; P->Cacheline = Rd32(e + 16);
        return Rd32(P->Hdr) == 0x54525024;                              /* "$PRT" */
    }
    return FALSE;
}

static volatile UCHAR *SmemGet(PART *P, ULONG Item, ULONG *Size)
{
    ULONG fu = Rd32(P->Hdr + 12), fc = Rd32(P->Hdr + 16), off, guard;
    off = 32;
    for (guard = 0; off + 16 <= fu && off < P->Size && guard < 512; guard++) {
        volatile UCHAR *e = P->Hdr + off;
        ULONG w0 = Rd32(e), sz = Rd32(e + 4), w2 = Rd32(e + 8);
        ULONG padd = w2 & 0xFFFF, padh = w2 >> 16;
        if ((w0 & 0xFFFF) != 0xA5A5) return NULL;
        if ((w0 >> 16) == Item) { *Size = sz - padd; return e + 16 + padh; }
        off += 16 + padh + sz;
    }
    if (P->Cacheline && P->Cacheline <= 4096 && fc <= P->Size && Rd32(P->Hdr + 8) <= P->Size) {
        ULONG hl = (16 + P->Cacheline - 1) & ~(P->Cacheline - 1);
        LONG o = (LONG)Rd32(P->Hdr + 8) - (LONG)hl;
        for (guard = 0; o > (LONG)fc && o >= 32 && guard < 512; guard++) {
            volatile UCHAR *e = P->Hdr + o;
            ULONG w0 = Rd32(e), sz = Rd32(e + 4), w2 = Rd32(e + 8);
            if ((w0 & 0xFFFF) != 0xA5A5) return NULL;
            if ((w0 >> 16) == Item) { *Size = sz - (w2 & 0xFFFF); return e - sz; }
            o -= (LONG)(sz + hl);
        }
    }
    return NULL;
}

static volatile UCHAR *SmemAlloc(MJB *x, PART *P, ULONG Item, ULONG Size, ULONG *Got)
{
    volatile UCHAR *p;
    ULONG fu, fc, need;
    if (!SmemLock(x)) return NULL;
    p = SmemGet(P, Item, Got);
    if (p == NULL) {
        fu = Rd32(P->Hdr + 12); fc = Rd32(P->Hdr + 16);
        need = 16 + ((Size + 7) & ~7u);
        if (fu + need <= fc && fu + need <= P->Size) {
            volatile UCHAR *e = P->Hdr + fu;
            ULONG i;
            Wr32(e, 0xA5A5 | (Item << 16));
            Wr32(e + 4, (Size + 7) & ~7u);
            Wr32(e + 8, ((Size + 7) & ~7u) - Size);
            Wr32(e + 12, 0);
            for (i = 0; i < ((Size + 7) & ~7u); i += 4) Wr32(e + 16 + i, 0);
            KeMemoryBarrier();
            Wr32(P->Hdr + 12, fu + need);
            p = e + 16; *Got = Size;
        }
    }
    SmemUnlock(x);
    return p;
}

/* ---------- GLINK pipes ---------- */
static ULONG RxAvail(MJB *x)
{
    ULONG h, t;
    if (x->RxFifo == NULL) return 0;
    h = x->Desc[3]; t = x->Desc[2];
    if (h >= x->RxLen || t >= x->RxLen) return 0;
    return h >= t ? h - t : x->RxLen - t + h;
}
static void RxPeek(MJB *x, void *Out, ULONG Off, ULONG Len)
{
    ULONG t = x->Desc[2] + Off, i;
    for (i = 0; i < Len; i += 4) {
        if (t >= x->RxLen) t -= x->RxLen;
        *(ULONG UNALIGNED *)((UCHAR *)Out + i) = Rd32(x->RxFifo + t);
        t += 4;
    }
}
static void RxAdvance(MJB *x, ULONG Len)
{
    ULONG t = x->Desc[2] + ((Len + 7) & ~7u);
    if (t >= x->RxLen) t -= x->RxLen;
    KeMemoryBarrier();
    x->Desc[2] = t;
}
static ULONG TxFree(MJB *x)
{
    ULONG h = x->Desc[1], t = x->Desc[0], a;
    a = (t <= h) ? x->TxLen - h + t : t - h;
    return a < 16 ? 0 : a - 16;
}
static void Kick(MJB *x) { KeMemoryBarrier(); Wr32(x->Ipcc + IPCC_SEND_ID, IPCC_ADSP_GLINK); }
static BOOLEAN TxRaw(MJB *x, const void *Hdr, ULONG HLen, const void *Data, ULONG DLen)
{
    ULONG total = ((HLen + DLen) + 7) & ~7u, h, i, w;
    UCHAR *buf = x->TxScratch;
    if (total > sizeof(x->TxScratch) || TxFree(x) < total) return FALSE;
    RtlZeroMemory(buf, total);
    RtlCopyMemory(buf, Hdr, HLen);
    if (DLen) RtlCopyMemory(buf + HLen, Data, DLen);
    h = x->Desc[1];
    for (i = 0; i < total; i += 4) {
        if (h >= x->TxLen) h -= x->TxLen;
        w = *(ULONG UNALIGNED *)(buf + i);
        Wr32(x->TxFifo + h, w);
        h += 4;
    }
    if (h >= x->TxLen) h -= x->TxLen;
    KeMemoryBarrier();
    x->Desc[1] = h;
    Kick(x);
    return TRUE;
}
static BOOLEAN Tx(MJB *x, const void *Hdr, ULONG HLen, const void *Data, ULONG DLen)
{
    KIRQL irql;
    BOOLEAN r;
    KeAcquireSpinLock(&x->GprLock, &irql);
    r = TxRaw(x, Hdr, HLen, Data, DLen);
    KeReleaseSpinLock(&x->GprLock, irql);
    return r;
}
static BOOLEAN TxCmd(MJB *x, USHORT Cmd, USHORT P1, ULONG P2)
{
    ULONG m[2];
    m[0] = Cmd | ((ULONG)P1 << 16); m[1] = P2;
    return Tx(x, m, 8, NULL, 0);
}
static void AdvertiseIntents(MJB *x, ULONG Count)
{
    ULONG m[2 + 2 * N_INTENTS], i;
    if (Count > N_INTENTS) Count = N_INTENTS;
    m[0] = G_INTENT | ((ULONG)LCID << 16); m[1] = Count;
    for (i = 0; i < Count; i++) { m[2 + 2 * i] = INTENT_SIZE; m[3 + 2 * i] = ++x->LIntentNext; }
    Tx(x, m, 8 + 8 * Count, NULL, 0);
}
static void AdvertiseAudioIntents(MJB *x, ULONG Count)
{
    ULONG m[2 + 2 * A_N_INTENTS], i;
    if (Count > A_N_INTENTS) Count = A_N_INTENTS;
    m[0] = G_INTENT | ((ULONG)ALCID << 16); m[1] = Count;
    for (i = 0; i < Count; i++) { m[2 + 2 * i] = A_INTENT_SIZE; m[3 + 2 * i] = ++x->ALIntentNext; }
    Tx(x, m, 8 + 8 * Count, NULL, 0);
}
static void AdvertiseSscIntents(MJB *x, ULONG Count)
{
    ULONG m[2 + 2 * S_N_INTENTS], i;
    if (Count > S_N_INTENTS) Count = S_N_INTENTS;
    m[0] = G_INTENT | ((ULONG)SLCID << 16); m[1] = Count;
    for (i = 0; i < Count; i++) { m[2 + 2 * i] = S_INTENT_SIZE; m[3 + 2 * i] = ++x->SLLIntentNext; }
    Tx(x, m, 8 + 8 * Count, NULL, 0);
}
static void AdvertiseFrpcIntents(MJB *x, ULONG Count)
{
    ULONG m[2 + 2 * F_N_INTENTS], i;
    if (Count > F_N_INTENTS) Count = F_N_INTENTS;
    m[0] = G_INTENT | ((ULONG)FLCID << 16); m[1] = Count;
    for (i = 0; i < Count; i++) { m[2 + 2 * i] = F_INTENT_SIZE; m[3 + 2 * i] = ++x->FLLIntentNext; }
    Tx(x, m, 8 + 8 * Count, NULL, 0);
}
static BOOLEAN SendSscPacket(MJB *x, const UCHAR *Data, ULONG Len)
{
    ULONG hd[4], k, m[2];
    KIRQL irql;
    BOOLEAN ok = FALSE;
    if (Len == 0 || Len > S_INTENT_SIZE) return FALSE;
    KeAcquireSpinLock(&x->GprLock, &irql);
    for (k = 0; k < x->SRIntents; k++)
        if (!x->SRIntentBusy[k] && x->SRIntentSize[k] >= Len) break;
    if (k == x->SRIntents) {
        if (!x->SReqPending && x->SReqCount < 16) {
            m[0] = G_RX_INTENT_REQ | ((ULONG)SLCID << 16); m[1] = Len;
            if (TxRaw(x, m, 8, NULL, 0)) { x->SReqPending = 1; x->SReqCount++; }
        }
        KeReleaseSpinLock(&x->GprLock, irql);
        return FALSE;
    }
    hd[0] = G_TX_DATA | ((ULONG)SLCID << 16);
    hd[1] = x->SRIntentId[k];
    hd[2] = Len;
    hd[3] = 0;
    if (TxRaw(x, hd, 16, Data, Len)) {
        x->SRIntentBusy[k] = 1;
        x->SscTxCount++;
        ok = TRUE;
    }
    KeReleaseSpinLock(&x->GprLock, irql);
    return ok;
}
static BOOLEAN SendFrpcMsg(MJB *x, const UCHAR *Data, ULONG Len)
{
    ULONG hd[4], k, m[2];
    KIRQL irql;
    BOOLEAN ok = FALSE;
    if (Len == 0 || Len > F_INTENT_SIZE) return FALSE;
    KeAcquireSpinLock(&x->GprLock, &irql);
    for (k = 0; k < x->FRIntents; k++)
        if (!x->FRIntentBusy[k] && x->FRIntentSize[k] >= Len) break;
    if (k == x->FRIntents) {
        if (!x->FReqPending && x->FReqCount < 16) {
            m[0] = G_RX_INTENT_REQ | ((ULONG)FLCID << 16); m[1] = Len;
            if (TxRaw(x, m, 8, NULL, 0)) { x->FReqPending = 1; x->FReqCount++; }
        }
        KeReleaseSpinLock(&x->GprLock, irql);
        return FALSE;
    }
    hd[0] = G_TX_DATA | ((ULONG)FLCID << 16);
    hd[1] = x->FRIntentId[k];
    hd[2] = Len;
    hd[3] = 0;
    if (TxRaw(x, hd, 16, Data, Len)) {
        x->FRIntentBusy[k] = 1;
        x->FrpcTxCount++;
        ok = TRUE;
    }
    KeReleaseSpinLock(&x->GprLock, irql);
    return ok;
}
static BOOLEAN SendOpenChan(MJB *x, USHORT Lcid, const CHAR *Name)
{
    ULONG m[2], nl = (ULONG)strlen(Name) + 1;
    CHAR name[32];
    if (nl > sizeof(name)) return FALSE;
    RtlZeroMemory(name, sizeof(name));
    RtlCopyMemory(name, Name, nl);
    m[0] = G_OPEN | ((ULONG)Lcid << 16); m[1] = nl;
    return Tx(x, m, 8, name, nl);
}
static BOOLEAN SendOpen(MJB *x) { return SendOpenChan(x, LCID, CHAN_NAME); }

static BOOLEAN NameIs(const CHAR *Name, const CHAR *Lit)
{
    while (*Lit) { if (*Name++ != *Lit++) return FALSE; }
    return *Name == 0;
}

static void OnGpr(MJB *x, const UCHAR *D, ULONG Len)
{
    ULONG i;
    if (Len < 24) { x->AGprBad++; return; }
    x->AGprRsp++;
    x->AGprLen = Len;
    x->AGprSrcPort = *(ULONG UNALIGNED *)(D + 8);
    x->AGprDestPort = *(ULONG UNALIGNED *)(D + 12);
    x->AGprOpcode = *(ULONG UNALIGNED *)(D + 20);
    if (Len >= 32 && x->AGprOpcode == GPR_BASIC_RSP_RESULT) {
        x->AGprRspCmd = *(ULONG UNALIGNED *)(D + 24);
        x->AGprLastStatus = Len >= 32 ? *(ULONG UNALIGNED *)(D + 28) : 0xFFFFFFFFU;
        if (x->AGprRspCmd == 0x01001000) {   /* APM_CMD_GRAPH_OPEN */
            x->AGraphRsp++;
            x->AGraphLastStatus = x->AGprLastStatus;
        }
    }
    for (i = 0; i < 6; i++) {
        ULONG off = 24 + i * 4;
        x->AGprW[i] = off + 4 <= Len ? *(ULONG UNALIGNED *)(D + off) : 0;
    }
    /* queue every audio GPR packet for the kernel audio client */
    {
        KIRQL q;
        KeAcquireSpinLock(&x->GprLock, &q);
        {
            ULONG nxt = (x->GprRingHead + 1) % 16;
            if (nxt != x->GprRingTail) {
                ULONG cp = Len > 512 ? 512 : Len;
                RtlCopyMemory(x->GprRing[x->GprRingHead], D, cp);
                x->GprRingLen[x->GprRingHead] = cp;
                x->GprRingHead = nxt;
                KeSetEvent(&x->GprRxEvt, IO_NO_INCREMENT, FALSE);
            } else {
                x->GprRingDrops++;
            }
        }
        KeReleaseSpinLock(&x->GprLock, q);
    }
    if (Len > sizeof(x->RegRxBuf)) Len = sizeof(x->RegRxBuf);
    RtlCopyMemory(x->RegRxBuf, D, Len);
    x->RegRxLen = Len;
    x->RegRxSeq++;
    x->RegRxOpcode = x->AGprOpcode;
    if (x->RegKey && x->AGprOpcode != 0x05001004) {
        RegDword(L"GprRxSeq", x->RegRxSeq);
        RegDword(L"GprRxLen", x->RegRxLen);
        RegDword(L"GprRxOpcode", x->RegRxOpcode);
        RegSetBin(x->RegKey, L"GprRxData", x->RegRxBuf, x->RegRxLen);
    }
}

static void RegSetBin(HANDLE h, PCWSTR Name, const void *Data, ULONG Len)
{
    UNICODE_STRING n;
    if (!h) return;
    RtlInitUnicodeString(&n, Name);
    (VOID)ZwSetValueKey(h, &n, 0, REG_BINARY, (PVOID)Data, Len);
}

static BOOLEAN RegGetBin(HANDLE h, PCWSTR Name, void *Buf, ULONG Cap, ULONG *Len)
{
    UNICODE_STRING n;
    UCHAR tmp[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 1024];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)tmp;
    ULONG l;
    if (!h) return FALSE;
    RtlInitUnicodeString(&n, Name);
    if (!NT_SUCCESS(ZwQueryValueKey(h, &n, KeyValuePartialInformation, k, sizeof(tmp), &l))) return FALSE;
    if (k->Type != REG_BINARY || k->DataLength > Cap) return FALSE;
    RtlCopyMemory(Buf, k->Data, k->DataLength);
    *Len = k->DataLength;
    return TRUE;
}

static void PollGprReg(MJB *x)
{
    ULONG seq, len = 0;
    if (!x->RegKey) return;
    seq = RegGetD(x->RegKey, L"GprTxSeq", 0);
    if (seq && seq != x->RegSeqLast) {
        if (RegGetBin(x->RegKey, L"GprTxData", x->RegTxBuf, sizeof(x->RegTxBuf), &len)) {
            x->RegSeqLast = seq;
            x->RegTxLen = len;
            x->RegTxPending = 1;
        }
    }
    if (x->RegTxPending) {
        if (SendGprBuf(x, x->RegTxBuf, x->RegTxLen)) {
            x->RegTxPending = 0;
            x->RegTxDone = x->RegSeqLast;
            RegDword(L"GprTxDone", x->RegTxDone);
        }
    }
}

static void PollPcmReg(MJB *x)
{
    ULONG seq;
    UNICODE_STRING n;
    PKEY_VALUE_PARTIAL_INFORMATION k;
    ULONG l;
    if (!x->RegKey || !x->PcmVa || !x->PcmTmp) return;
    seq = RegGetD(x->RegKey, L"PcmLoadSeq", 0);
    if (!seq || seq == x->PcmLoadedSeq) return;
    RtlInitUnicodeString(&n, L"PcmData");
    k = (PKEY_VALUE_PARTIAL_INFORMATION)x->PcmTmp;
    if (NT_SUCCESS(ZwQueryValueKey(x->RegKey, &n, KeyValuePartialInformation, k,
                                   sizeof(KEY_VALUE_PARTIAL_INFORMATION) + PCM_BYTES, &l)) &&
        k->Type == REG_BINARY && k->DataLength <= PCM_BYTES) {
        RtlCopyMemory(x->PcmVa, k->Data, k->DataLength);
        KeMemoryBarrier();
        x->PcmLoadedSeq = seq;
        RegDword(L"PcmLoadedSeq", seq);
        RegDword(L"PcmLoadedLen", k->DataLength);
    }
}

static BOOLEAN SendGprBuf(MJB *x, const UCHAR *Data, ULONG Len)
{
    ULONG hd[4], k, m[2];
    KIRQL irql;
    BOOLEAN ok = FALSE;
    KeAcquireSpinLock(&x->GprLock, &irql);
    for (k = 0; k < x->ARIntents; k++)
        if (!x->ARIntentBusy[k] && x->ARIntentSize[k] >= Len) break;
    if (k == x->ARIntents) {
        if (!x->AReqPending && x->AReqCount < 8) {
            m[0] = G_RX_INTENT_REQ | ((ULONG)ALCID << 16); m[1] = Len;
            if (TxRaw(x, m, 8, NULL, 0)) {
                x->AReqPending = 1;
                x->AReqCount++;
            }
        }
        KeReleaseSpinLock(&x->GprLock, irql);
        return FALSE;
    }
    hd[0] = G_TX_DATA | ((ULONG)ALCID << 16);
    hd[1] = x->ARIntentId[k];
    hd[2] = Len;
    hd[3] = 0;
    if (TxRaw(x, hd, 16, Data, Len)) {
        x->ARIntentBusy[k] = 1;
        x->AGprSent++;
        ok = TRUE;
    }
    KeReleaseSpinLock(&x->GprLock, irql);
    return ok;
}

static BOOLEAN SendGprState(MJB *x)
{
    ULONG pkt[10];
    RtlZeroMemory(pkt, sizeof(pkt));
    pkt[0] = (6u << 4) | (sizeof(pkt) << 8);     /* ver 0, hdr 6 words, pkt_size 40 */
    pkt[1] = GPR_DOMAIN_ADSP | (GPR_DOMAIN_APPS << 8);
    pkt[2] = GPR_APM_SRC_PORT;
    pkt[3] = GPR_APM_DST_PORT;
    pkt[4] = 0;
    pkt[5] = APM_CMD_GET_SPF_STATE;
    /* pkt[6..9] = APM command header (payload_address/mem_map/payload_size = 0) */
    return SendGprBuf(x, (const UCHAR *)pkt, sizeof(pkt));
}

static void OnData(MJB *x, const UCHAR *D, ULONG Len)
{
    ULONG owner, type, op, prop, val, res;
    if (Len < 12) return;
    owner = *(ULONG UNALIGNED *)D; type = *(ULONG UNALIGNED *)(D + 4); op = *(ULONG UNALIGNED *)(D + 8);
    UNREFERENCED_PARAMETER(type);
    if (owner == UC_OWNER) {
        if (op == UC_READ_BUF && Len > 12) {
            ULONG n = Len - 12;
            if (n > sizeof(x->Ucsi)) n = sizeof(x->Ucsi);
            RtlCopyMemory(x->Ucsi, D + 12, n);
            x->UcsiLen = Len;
            x->UcsiResp++;
        } else if (op == UC_WRITE_BUF) {
            x->UcsiWRet = Len >= 16 ? *(ULONG UNALIGNED *)(D + 12) : 0xFFFFFFFF;
            x->UcsiWResp++;
        } else if (op == UC_NOTIFY) {
            x->UcsiNotify++;
            x->UcsiLastNotify = Len >= 16 ? *(ULONG UNALIGNED *)(D + 12) : 0;
        } else x->UcsiOther++;
        return;
    }
    if (owner != BM_OWNER) return;
    if (op == BM_CHG_CTRL_LIMIT) {
        x->ReplySeq++;
        x->ChargeAck++;
        x->ChargeRspLen = Len;
        x->ChargeResult = Len >= 16 ? *(ULONG UNALIGNED *)(D + 12) : 0;
        return;
    }
    if (Len < 24) return;
    prop = *(ULONG UNALIGNED *)(D + 12); val = *(ULONG UNALIGNED *)(D + 16);
    res = *(ULONG UNALIGNED *)(D + 20);
    x->ReplySeq++;
    if (op == BM_BAT_PROP_GET && prop < BM_PROP_MAX && res == 0) {
        if (prop == 17) {
            /* ADSP 'last full capacity' moves with SOC/temperature.  Windows
               power manager keeps the MaxCapacity captured when the battery
               class was first registered (our StartDevice placeholder for
               this boot); report a fixed full capacity matching that
               placeholder so GetSystemPowerStatus/WMI agree.  Keep the ADC
               value for diagnostics and learn it at high SOC for next boot. */
            x->AdspFullUah = val;
            if (x->ReportFullUah) val = x->ReportFullUah;
        }
        x->Prop[prop] = val; x->PropSeen |= 1u << prop;
    }
    else if (op == BM_USB_PROP_GET && prop < 8 && res == 0) { x->Usb[prop] = val; x->UsbSeen |= 1u << prop; }
}

static void OnSscPacket(MJB *x, const UCHAR *D, ULONG Len);
static void OnFrpcPacket(MJB *x, const UCHAR *D, ULONG Len);

/* process everything in the RX FIFO; returns FALSE on a protocol error */
static BOOLEAN Pump(MJB *x)
{
    ULONG guard;
    for (guard = 0; guard < 256; guard++) {
        ULONG avail = RxAvail(x), m[4], cmd, p1, p2;
        if (avail < 8) return TRUE;
        RxPeek(x, m, 0, 8);
        cmd = m[0] & 0xFFFF; p1 = m[0] >> 16; p2 = m[1];
        x->DiagLastCmd = cmd; x->DiagLastP1 = p1; x->DiagLastP2 = p2;
        switch (cmd) {
        case G_VERSION:
            x->Features &= p2;
            RxAdvance(x, 8);
            TxCmd(x, G_VERSION_ACK, 1, x->Features);
            x->VersionOk = 1;
            break;
        case G_VERSION_ACK:
            RxAdvance(x, 8);
            if (p1 == 1 && p2 != x->Features) { x->Features &= p2; TxCmd(x, G_VERSION, 1, x->Features); }
            else if (p1 == 1) x->VersionOk = 1;
            break;
        case G_OPEN: {
            ULONG nl = p2 & 0xFFFF;
            CHAR name[40];
            if (nl > 32 || avail < 8 + ((nl + 3) & ~3u)) return TRUE;
            RtlZeroMemory(name, sizeof(name));
            RxPeek(x, name, 8, (nl + 3) & ~3u);
            RxAdvance(x, 8 + nl);
            /* Do not advertise RX intents here: the remote peer has not yet
               processed our own G_OPEN for this channel, so its rcids[] has no
               entry for our local cid and it silently drops G_INTENT with our
               cid. Intents are advertised from G_OPEN_ACK below. */
            if (NameIs(name, CHAN_NAME)) {
                x->Rcid = p1; x->RemoteOpen = 1;
                TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0);
            } else if (NameIs(name, ACHAN_NAME)) {
                x->ARcid = p1; x->ARemoteOpen = 1;
                TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0);
            } else if (NameIs(name, SSC_NAME)) {
                x->SRcid = p1; x->SRemoteOpen = 1;
                TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0);
            } else if (NameIs(name, FRPC_NAME)) {
                x->FRcid = p1; x->FRemoteOpen = 1;
                TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0);
            } else TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0);
            break; }
        case G_OPEN_ACK:
            RxAdvance(x, 8);
            if (p1 == LCID) {
                x->OpenAcked = 1;
                if (!x->LIntAdvertised) { x->LIntAdvertised = 1; AdvertiseIntents(x, N_INTENTS); }
            } else if (p1 == ALCID) {
                x->AOpenAcked = 1;
                if (!x->AIntAdvertised) { x->AIntAdvertised = 1; AdvertiseAudioIntents(x, A_N_INTENTS); }
            } else if (p1 == SLCID) {
                x->SOpenAcked = 1;
                if (!x->SIntAdvertised) { x->SIntAdvertised = 1; AdvertiseSscIntents(x, S_N_INTENTS); }
            } else if (p1 == FLCID) {
                x->FOpenAcked = 1;
                if (!x->FIntAdvertised) { x->FIntAdvertised = 1; AdvertiseFrpcIntents(x, F_N_INTENTS); }
            }
            break;
        case G_CLOSE:
            RxAdvance(x, 8);
            TxCmd(x, G_CLOSE_ACK, (USHORT)p1, 0);
            if (p1 == x->Rcid) { x->RemoteOpen = 0; x->OpenAcked = 0; x->RIntents = 0; x->LIntAdvertised = 0; }
            else if (p1 == x->ARcid) { KIRQL q; x->ARemoteOpen = 0; x->AOpenAcked = 0; x->AIntAdvertised = 0; KeAcquireSpinLock(&x->GprLock,&q); x->ARIntents = 0; KeReleaseSpinLock(&x->GprLock,q); }
            else if (x->SRcid && p1 == x->SRcid) { KIRQL q; x->SRemoteOpen = 0; x->SOpenAcked = 0; x->SIntAdvertised = 0; KeAcquireSpinLock(&x->GprLock,&q); x->SRIntents = 0; KeReleaseSpinLock(&x->GprLock,q); }
            else if (x->FRcid && p1 == x->FRcid) { KIRQL q; x->FRemoteOpen = 0; x->FOpenAcked = 0; x->FIntAdvertised = 0; KeAcquireSpinLock(&x->GprLock,&q); x->FRIntents = 0; KeReleaseSpinLock(&x->GprLock,q); }
            break;
        case G_CLOSE_ACK:
        case G_SIGNALS:
            RxAdvance(x, 8);
            break;
        case G_RX_INTENT_REQ_ACK:
            RxAdvance(x, 8);
            if (p1 == x->ARcid) {
                x->AReqPending = 0;
                x->AReqAck++;
                x->AReqGranted = p2;
            } else if (x->SRcid && p1 == x->SRcid) {
                x->SReqPending = 0;
                x->SReqAck++;
            } else if (x->FRcid && p1 == x->FRcid) {
                x->FReqPending = 0;
                x->FReqAck++;
            }
            break;
        case G_READ_NOTIF:
            RxAdvance(x, 8);
            Kick(x);
            break;
        case G_INTENT: {
            ULONG n = p2, k, pair[2];
            if (n > 32 || avail < 8 + 8 * n) return TRUE;
            for (k = 0; k < n; k++) {
                RxPeek(x, pair, 8 + 8 * k, 8);
                if (p1 == x->Rcid && x->RIntents < 8) {
                    x->RIntentSize[x->RIntents] = pair[0]; x->RIntentId[x->RIntents] = pair[1];
                    x->RIntentBusy[x->RIntents] = 0; x->RIntents++;
                } else if (p1 == x->ARcid) {
                    KIRQL q;
                    KeAcquireSpinLock(&x->GprLock,&q);
                    if (x->ARIntents < 128) {
                        x->ARIntentSize[x->ARIntents] = pair[0]; x->ARIntentId[x->ARIntents] = pair[1];
                        x->ARIntentBusy[x->ARIntents] = 0; x->ARIntents++;
                    }
                    x->AReqPending = 0;
                    KeReleaseSpinLock(&x->GprLock,q);
                    if (pair[0] > x->AIntMax) x->AIntMax = pair[0];
                    if (pair[0] >= 440) x->AIntBig++;
                } else if (x->SRcid && p1 == x->SRcid) {
                    KIRQL q;
                    KeAcquireSpinLock(&x->GprLock,&q);
                    if (x->SRIntents < S_MAX_INTENTS) {
                        x->SRIntentSize[x->SRIntents] = pair[0]; x->SRIntentId[x->SRIntents] = pair[1];
                        x->SRIntentBusy[x->SRIntents] = 0; x->SRIntents++;
                    }
                    x->SReqPending = 0;
                    KeReleaseSpinLock(&x->GprLock,q);
                } else if (x->FRcid && p1 == x->FRcid) {
                    KIRQL q;
                    KeAcquireSpinLock(&x->GprLock,&q);
                    if (x->FRIntents < 8) {
                        x->FRIntentSize[x->FRIntents] = pair[0]; x->FRIntentId[x->FRIntents] = pair[1];
                        x->FRIntentBusy[x->FRIntents] = 0; x->FRIntents++;
                    }
                    x->FReqPending = 0;
                    KeReleaseSpinLock(&x->GprLock,q);
                }
            }
            RxAdvance(x, 8 + 8 * n);
            break; }
        case G_RX_DONE:
        case G_RX_DONE_W_REUSE: {
            ULONG k;
            RxAdvance(x, 8);
            if (p1 == x->ARcid) {
                KIRQL q;
                KeAcquireSpinLock(&x->GprLock,&q);
                for (k = 0; k < x->ARIntents; k++) if (x->ARIntentId[k] == p2) {
                    if (cmd == G_RX_DONE_W_REUSE) x->ARIntentBusy[k] = 0;
                    else { x->ARIntents--; x->ARIntentId[k] = x->ARIntentId[x->ARIntents]; x->ARIntentSize[k] = x->ARIntentSize[x->ARIntents]; x->ARIntentBusy[k] = x->ARIntentBusy[x->ARIntents]; }
                    break;
                }
                KeReleaseSpinLock(&x->GprLock,q);
            } else if (x->SRcid && p1 == x->SRcid) {
                KIRQL q;
                KeAcquireSpinLock(&x->GprLock,&q);
                for (k = 0; k < x->SRIntents; k++) if (x->SRIntentId[k] == p2) {
                    if (cmd == G_RX_DONE_W_REUSE) x->SRIntentBusy[k] = 0;
                    else { x->SRIntents--; x->SRIntentId[k] = x->SRIntentId[x->SRIntents]; x->SRIntentSize[k] = x->SRIntentSize[x->SRIntents]; x->SRIntentBusy[k] = x->SRIntentBusy[x->SRIntents]; }
                    break;
                }
                KeReleaseSpinLock(&x->GprLock,q);
            } else if (x->FRcid && p1 == x->FRcid) {
                KIRQL q;
                KeAcquireSpinLock(&x->GprLock,&q);
                for (k = 0; k < x->FRIntents; k++) if (x->FRIntentId[k] == p2) {
                    if (cmd == G_RX_DONE_W_REUSE) x->FRIntentBusy[k] = 0;
                    else { x->FRIntents--; x->FRIntentId[k] = x->FRIntentId[x->FRIntents]; x->FRIntentSize[k] = x->FRIntentSize[x->FRIntents]; x->FRIntentBusy[k] = x->FRIntentBusy[x->FRIntents]; }
                    break;
                }
                KeReleaseSpinLock(&x->GprLock,q);
            } else {
                for (k = 0; k < x->RIntents; k++) if (x->RIntentId[k] == p2) {
                    if (cmd == G_RX_DONE_W_REUSE) x->RIntentBusy[k] = 0;
                    else { x->RIntents--; x->RIntentId[k] = x->RIntentId[x->RIntents]; x->RIntentSize[k] = x->RIntentSize[x->RIntents]; x->RIntentBusy[k] = x->RIntentBusy[x->RIntents]; }
                    break;
                }
            }
            break; }
        case G_RX_INTENT_REQ: {
            ULONG m2[4];
            RxAdvance(x, 8);
            if (p1 == x->ARcid) {
                TxCmd(x, G_RX_INTENT_REQ_ACK, ALCID, 1);
                m2[0] = G_INTENT | ((ULONG)ALCID << 16); m2[1] = 1;
                m2[2] = p2 > A_INTENT_SIZE ? p2 : A_INTENT_SIZE;
                m2[3] = ++x->ALIntentNext;
                Tx(x, m2, 16, NULL, 0);
            } else if (x->SRcid && p1 == x->SRcid) {
                TxCmd(x, G_RX_INTENT_REQ_ACK, SLCID, 1);
                m2[0] = G_INTENT | ((ULONG)SLCID << 16); m2[1] = 1;
                m2[2] = p2 > S_INTENT_SIZE ? p2 : S_INTENT_SIZE;
                m2[3] = ++x->SLLIntentNext;
                Tx(x, m2, 16, NULL, 0);
            } else if (x->FRcid && p1 == x->FRcid) {
                TxCmd(x, G_RX_INTENT_REQ_ACK, FLCID, 1);
                m2[0] = G_INTENT | ((ULONG)FLCID << 16); m2[1] = 1;
                m2[2] = p2 > F_INTENT_SIZE ? p2 : F_INTENT_SIZE;
                m2[3] = ++x->FLLIntentNext;
                Tx(x, m2, 16, NULL, 0);
            } else {
                TxCmd(x, G_RX_INTENT_REQ_ACK, LCID, 1);
                m2[0] = G_INTENT | ((ULONG)LCID << 16); m2[1] = 1; m2[2] = p2 > INTENT_SIZE ? p2 : INTENT_SIZE; m2[3] = ++x->LIntentNext;
                Tx(x, m2, 16, NULL, 0);
            }
            break; }
        case G_TX_DATA:
        case G_TX_DATA_CONT: {
            ULONG hd[4], chunk, left;
            BOOLEAN audio, ssc, frpc;
            if (avail < 16) return TRUE;
            RxPeek(x, hd, 0, 16);
            chunk = hd[2]; left = hd[3];
            if (chunk > x->RxLen || avail < 16 + chunk) return TRUE;
            audio = (p1 == x->ARcid);
            ssc = (x->SRcid && p1 == x->SRcid);
            frpc = (x->FRcid && p1 == x->FRcid);
            if (cmd == G_TX_DATA) {
                if (audio) { x->ARxGot = 0; x->ARxLenTotal = chunk + left; }
                else if (ssc) { x->SRxGot = 0; x->SRxLenTotal = chunk + left; }
                else if (frpc) { x->FRxGot = 0; x->FRxLenTotal = chunk + left; }
                else { x->RxGot = 0; x->RxLenTotal = chunk + left; }
            }
            if (audio) {
                if (x->ARxGot + chunk <= sizeof(x->ARx)) {
                    ULONG cpy = (chunk + 3) & ~3u;
                    UCHAR tmp[INTENT_SIZE + 4];
                    if (cpy <= sizeof(tmp)) { RxPeek(x, tmp, 16, cpy); RtlCopyMemory(x->ARx + x->ARxGot, tmp, chunk); }
                    x->ARxGot += chunk;
                }
            } else if (ssc) {
                ULONG cpy = (chunk + 3) & ~3u;
                if (x->SRxGot + cpy <= sizeof(x->SRx)) {
                    RxPeek(x, x->SRx + x->SRxGot, 16, cpy);
                    x->SRxGot += chunk;
                }
            } else if (frpc) {
                ULONG cpy = (chunk + 3) & ~3u;
                if (x->FRxGot + cpy <= sizeof(x->FRx)) {
                    RxPeek(x, x->FRx + x->FRxGot, 16, cpy);
                    x->FRxGot += chunk;
                }
            } else if (x->RxGot + chunk <= sizeof(x->Rx)) {
                ULONG cpy = (chunk + 3) & ~3u;
                UCHAR tmp[INTENT_SIZE + 4];
                if (cpy <= sizeof(tmp)) { RxPeek(x, tmp, 16, cpy); RtlCopyMemory(x->Rx + x->RxGot, tmp, chunk); }
                x->RxGot += chunk;
            }
            RxAdvance(x, 16 + chunk);
            if (left == 0) {
                if (audio) {
                    if (p1 == x->ARcid) OnGpr(x, x->ARx, x->ARxGot);
                    if (x->Features & 1) TxCmd(x, G_RX_DONE_W_REUSE, ALCID, p2);
                    else { TxCmd(x, G_RX_DONE, ALCID, p2); AdvertiseAudioIntents(x, 1); }
                } else if (ssc) {
                    if (p1 == x->SRcid) OnSscPacket(x, x->SRx, x->SRxGot);
                    if (x->Features & 1) TxCmd(x, G_RX_DONE_W_REUSE, SLCID, p2);
                    else { TxCmd(x, G_RX_DONE, SLCID, p2); AdvertiseSscIntents(x, 1); }
                } else if (frpc) {
                    if (p1 == x->FRcid) OnFrpcPacket(x, x->FRx, x->FRxGot);
                    if (x->Features & 1) TxCmd(x, G_RX_DONE_W_REUSE, FLCID, p2);
                    else { TxCmd(x, G_RX_DONE, FLCID, p2); AdvertiseFrpcIntents(x, 1); }
                } else {
                    if (p1 == x->Rcid) OnData(x, x->Rx, x->RxGot);
                    if (x->Features & 1) TxCmd(x, G_RX_DONE_W_REUSE, LCID, p2);
                    else { TxCmd(x, G_RX_DONE, LCID, p2); AdvertiseIntents(x, 1); }
                }
            }
            break; }
        default:
            x->DiagPumpErr++;
            return FALSE;
        }
    }
    return TRUE;
}

/* ---------- sensor transport: IPCRTR + FastRPC ---------- */
static void OnSscPacket(MJB *x, const UCHAR *D, ULONG Len)
{
    KIRQL q;
    ULONG nxt;
    BOOLEAN wake = FALSE;
    if (Len == 0 || Len > S_RX_SIZE) { x->SscBad++; return; }
    KeAcquireSpinLock(&x->SscLock, &q);
    nxt = (x->SscRingHead + 1) % 16;
    if (nxt != x->SscRingTail) {
        RtlCopyMemory(x->SscRing[x->SscRingHead], D, Len);
        x->SscRingLen[x->SscRingHead] = Len;
        x->SscRingHead = nxt;
        x->SscRxCount++;
        wake = TRUE;
    } else {
        x->SscRingDrops++;
    }
    KeReleaseSpinLock(&x->SscLock, q);
    if (wake) KeSetEvent(&x->SscEvt, IO_NO_INCREMENT, FALSE);
}

static void OnFrpcPacket(MJB *x, const UCHAR *D, ULONG Len)
{
    ULONGLONG ctx;
    LONG retval;
    ULONG i, idx = 0xFFFFFFFF;
    KIRQL q;
    if (Len < 16) { x->FrpcBad++; return; }
    ctx = *(ULONGLONG UNALIGNED *)D;
    retval = *(LONG UNALIGNED *)(D + 8);
    x->FrpcRxCount++;
    KeAcquireSpinLock(&x->FrpcLock, &q);
    for (i = 0; i < FRPC_MAX_PENDING; i++) {
        if (x->FrpcPend[i].InUse &&
            ((x->FrpcPend[i].Ctx & ~0xFULL) == (ctx & ~0xFULL))) { idx = i; break; }
    }
    if (idx == 0xFFFFFFFF) { KeReleaseSpinLock(&x->FrpcLock, q); x->FrpcBad++; return; }
    KeReleaseSpinLock(&x->FrpcLock, q);
    {
        struct FRPEND *p = &x->FrpcPend[idx];
        UCHAR *b = (UCHAR *)p->Buf;
        ULONG k, info = 0x90;
        if (b) {
            for (k = p->InBufs; k < p->NSc; k++) {
                ULONG len = p->FlatLen[k];
                if (p->Flat && p->Handle == 7 && p->Sc == 0x06020200 && p->NSc == 4 && k == 3) {
                    /* Listener poll: output[0] (+0xc) is filled by ADSP with
                       the actual request payload length; copy that many bytes
                       from output[1] (the 0x480000 buffer). Reading the flat
                       buffer's output[0]+0xc sees only the pre-call zeros. */
                    ULONG w3 = *(ULONG UNALIGNED *)(b + p->Off[2] + 0xc);
                    len = (w3 <= len) ? w3 : len;
                }
                if (len && p->Flat && p->FlatOff[k] + len <= p->FlatOutLen) {
                    RtlCopyMemory(p->Flat + p->FlatOff[k], b + p->Off[k], len);
                    if (p->FlatOff[k] + len > info) info = p->FlatOff[k] + len;
                }
            }
        }
        {
            ULONG li = x->FrpcLogHead;
            ULONG k2;
            if (li >= 24) li = 0;
            x->FrpcLog[li].Handle = p->Handle;
            x->FrpcLog[li].Sc = p->Sc;
            x->FrpcLog[li].Pd = p->Pd;
            x->FrpcLog[li].ClientId = p->ClientId;
            x->FrpcLog[li].NSc = p->NSc;
            x->FrpcLog[li].InBufs = p->InBufs;
            x->FrpcLog[li].Retval = retval;
            x->FrpcLog[li].Ctx = p->Ctx;
            for (k2 = 0; k2 < 16; k2++) { x->FrpcLog[li].Out0[k2] = 0; x->FrpcLog[li].Out1[k2] = 0; }
            if (b) {
                if (p->InBufs < p->NSc && p->Off[p->InBufs] < p->BufSize)
                    RtlCopyMemory(x->FrpcLog[li].Out0, b + p->Off[p->InBufs], 16);
                if (p->InBufs + 1 < p->NSc && p->Off[p->InBufs + 1] < p->BufSize)
                    RtlCopyMemory(x->FrpcLog[li].Out1, b + p->Off[p->InBufs + 1], 16);
            }
            x->FrpcLogHead = (li + 1) % 24;
        }
        x->FrpcLastRetval = retval;
        x->FrpcLastHandle = p->Handle;
        x->FrpcLastSc = p->Sc;
        if (p->Flat) *(ULONG UNALIGNED *)(p->Flat + 8) = (ULONG)retval;
        {
            PIRP done_irp = p->Irp;
            KeAcquireSpinLock(&x->FrpcLock, &q);
            p->InUse = 0;
            p->Ctx = 0;
            p->Irp = NULL;
            p->Flat = NULL;
            KeReleaseSpinLock(&x->FrpcLock, q);
            if (done_irp) {
                done_irp->IoStatus.Status = STATUS_SUCCESS;
                done_irp->IoStatus.Information = info;
                IoCompleteRequest(done_irp, IO_NO_INCREMENT);
            }
        }
    }
}

static NTSTATUS FrpcSmmuConfig(MJB *x)
{
    UNICODE_STRING devName;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    UCHAR in[0x48], out[0x30];
    NTSTATUS st;
    ULONG i;
    RtlZeroMemory(in, sizeof(in));
    RtlZeroMemory(out, sizeof(out));
    RtlZeroMemory(&iosb, sizeof(iosb));
    in[0] = 0x48; in[4] = 1; in[8] = 1;
    in[12] = 'A'; in[13] = 'U'; in[14] = 'D'; in[15] = 'O';
    in[16] = 4;
    *(ULONG UNALIGNED *)(in + 0x28) = 0x1003; *(ULONG UNALIGNED *)(in + 0x2c) = 0x80;
    *(ULONG UNALIGNED *)(in + 0x30) = 0x1043; *(ULONG UNALIGNED *)(in + 0x34) = 0x20;
    *(ULONG UNALIGNED *)(in + 0x38) = 0x1001; *(ULONG UNALIGNED *)(in + 0x3c) = 0x80;
    *(ULONG UNALIGNED *)(in + 0x40) = 0x1041; *(ULONG UNALIGNED *)(in + 0x44) = 0x20;
    RtlInitUnicodeString(&devName, L"\\Device\\QcomSmmu");
    InitializeObjectAttributes(&oa, &devName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    st = ZwCreateFile(&h, 0xC0100000, &oa, &iosb, NULL, 0,
                      FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(st)) { x->FrpcSmmuSt = (ULONG)st; return st; }
    st = ZwDeviceIoControlFile(h, NULL, NULL, NULL, &iosb, 0x22A600,
                               in, sizeof(in), out, sizeof(out));
    ZwClose(h);
    if (!NT_SUCCESS(st)) x->FrpcSmmuSt = (ULONG)st;
    else if (!NT_SUCCESS(iosb.Status)) x->FrpcSmmuSt = (ULONG)iosb.Status;
    else x->FrpcSmmuSt = 0;
    for (i = 0; i < 8; i++) x->FrpcSmmuOut[i] = *(ULONG UNALIGNED *)(out + i * 4);
    return st;
}

static PVOID FrpcAllocNew(MJB *x, ULONG size, PHYSICAL_ADDRESS *phys)
{
    PVOID buf;
    PHYSICAL_ADDRESS lo, hi, bnd;
    if (!x->FrpcSmmuDone) {
        (VOID)FrpcSmmuConfig(x);
        x->FrpcSmmuDone = 1;
        RegDword(L"FrpcSmmuSt", x->FrpcSmmuSt);
        RegDword(L"FrpcSmmuOut0", x->FrpcSmmuOut[0]);
        RegDword(L"FrpcSmmuOut1", x->FrpcSmmuOut[1]);
        RegDword(L"FrpcSmmuOut2", x->FrpcSmmuOut[2]);
        RegDword(L"FrpcSmmuOut3", x->FrpcSmmuOut[3]);
        RegDword(L"FrpcSmmuOut4", x->FrpcSmmuOut[4]);
        RegDword(L"FrpcSmmuOut5", x->FrpcSmmuOut[5]);
    }
    /* Keep FastRPC DMA buffers in the low 32-bit physical range: the
       remote metadata encodes the page address with bit32 set and the ADSP
       only consumes the low 32 bits (all working camera/audio drivers use
       lo=0x80000000..hi=0xFFFFFFFF). Allocating above 4 GiB makes ADSP
       access the wrong page and can reset the subsystem. */
    lo.QuadPart = 0x80000000ULL; hi.QuadPart = 0xFFFFFFFFULL; bnd.QuadPart = 0;
    buf = MmAllocateContiguousMemorySpecifyCache(size, lo, hi, bnd, MmNonCached);
    if (!buf) return NULL;
    *phys = MmGetPhysicalAddress(buf);
    return buf;
}

static NTSTATUS FrpcInvoke(MJB *x, PDEVICE_OBJECT D, PIRP I)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(I);
    PUCHAR flat = (PUCHAR)I->AssociatedIrp.SystemBuffer;
    ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    ULONG handle, sc, nsc, inbufs, outbufs, pd, i, metalen, cur, total, allocSize;
    ULONG off[FRPC_MAX_IOV], len[FRPC_MAX_IOV], foff[FRPC_MAX_IOV], flen[FRPC_MAX_IOV];
    PVOID buf;
    PHYSICAL_ADDRESS phys;
    UCHAR *b;
    ULONG slot = 0xFFFFFFFF;
    KIRQL q;
    ULONGLONG ctx;
    struct {
        LONG pid;
        LONG tid;
        ULONGLONG ctx;
        ULONG handle;
        ULONG sc;
        ULONGLONG addr;
        ULONGLONG size;
    } msg;
    UNREFERENCED_PARAMETER(D);

    if (!flat || inLen < 0x90 || outLen < 0x90) return STATUS_INVALID_PARAMETER;
    DiagMark(x, L"FrpcStage", 1);
    handle = *(ULONG UNALIGNED *)(flat + 0);
    sc = *(ULONG UNALIGNED *)(flat + 4);
    nsc = *(ULONG UNALIGNED *)(flat + 0xc);
    if (nsc > FRPC_MAX_IOV) return STATUS_INVALID_PARAMETER;
    inbufs = (sc >> 16) & 0xff;
    outbufs = (sc >> 8) & 0xff;
    if ((sc & 0xff) != 0) return STATUS_INVALID_PARAMETER;
    if (inbufs + outbufs > nsc) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < nsc; i++) {
        foff[i] = *(ULONG UNALIGNED *)(flat + 0x10 + 8 * i);
        flen[i] = *(ULONG UNALIGNED *)(flat + 0x14 + 8 * i);
        if (flen[i] > 0 && (foff[i] > outLen || flen[i] > outLen - foff[i]))
            return STATUS_INVALID_PARAMETER;
        if (i < inbufs && flen[i] > 0 && (foff[i] > inLen || flen[i] > inLen - foff[i]))
            return STATUS_INVALID_PARAMETER;
    }
    {
        ALSCTX *c = (ALSCTX *)sp->FileObject->FsContext;
        pd = (c && c->PdType != 0xFFFFFFFF) ? c->PdType : 0;
        if (handle == 1 && sc == 0x00010000) { pd = 0; if (c) c->PdType = 0; }
        if (handle == 1 && sc == 0x08030000) { pd = 1; if (c) c->PdType = 1; }
        if (pd > 1) pd = 0;
        /* Per-open FastRPC client id. The INIT_ATTACH/CREATE_STATIC kernel
           calls pass it in the first input dword and use client_id=0 on air;
           later user invokes on the same file object must send it in the
           fastrpc_msg pid field, like Linux fastrpc_user->client_id. */
        if (c && handle == 1 && sc == 0x00010000 && nsc >= 1 && flen[0] >= 4) {
            c->ClientId = *(ULONG UNALIGNED *)(flat + foff[0]);
            x->FrpcPid[0] = c->ClientId;
        } else if (c && handle == 1 && sc == 0x08030000 && nsc >= 1 && flen[0] >= 4) {
            c->ClientId = *(ULONG UNALIGNED *)(flat + foff[0]);
            x->FrpcPid[1] = c->ClientId;
        }
        if (handle == 1) msg.pid = 0;
        else if (c && c->ClientId) msg.pid = (LONG)c->ClientId;
        else msg.pid = (LONG)x->FrpcPid[pd];
    }

    metalen = (0x28 * nsc + 0x203) & ~0x7fUL;
    cur = metalen;
    for (i = 0; i < nsc; i++) {
        if (i > 0) cur = (cur + 0x7f) & ~0x7fUL;
        off[i] = cur;
        len[i] = flen[i];
        cur += len[i];
    }
    total = cur;
    allocSize = (total > 0xe001 ? total : 0xe001);
    allocSize = (allocSize + 0x1fff) & ~0xfffUL;

    KeWaitForSingleObject(&x->FrpcMutex, Executive, KernelMode, FALSE, NULL);
    DiagMark(x, L"FrpcStage", 2);
    /* Reserve a pending slot first; each pending call owns its own contiguous
       buffer so a blocking listener poll does not block the listener register
       call (or any other concurrent invocation) on the same PD. */
    KeAcquireSpinLock(&x->FrpcLock, &q);
    for (i = 0; i < FRPC_MAX_PENDING; i++) if (!x->FrpcPend[i].InUse) { slot = i; break; }
    if (slot == 0xFFFFFFFF) {
        KeReleaseSpinLock(&x->FrpcLock, q);
        KeReleaseMutex(&x->FrpcMutex, FALSE);
        return STATUS_DEVICE_BUSY;
    }
    x->FrpcPend[slot].InUse = 1;
    x->FrpcPend[slot].Ctx = 0;
    KeReleaseSpinLock(&x->FrpcLock, q);
    {
        struct FRPEND *p = &x->FrpcPend[slot];
        if (!p->Buf || p->BufSize < allocSize) {
            if (p->Buf) { MmFreeContiguousMemory(p->Buf); p->Buf = NULL; p->BufSize = 0; }
            buf = FrpcAllocNew(x, allocSize, &phys);
            if (!buf) {
                KeAcquireSpinLock(&x->FrpcLock, &q);
                p->InUse = 0;
                KeReleaseSpinLock(&x->FrpcLock, q);
                KeReleaseMutex(&x->FrpcMutex, FALSE);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            p->Buf = buf;
            p->Phys = phys;
            p->BufSize = allocSize;
        } else {
            buf = p->Buf;
            phys = p->Phys;
        }
    }
    DiagMark(x, L"FrpcStage", 3);
    b = (UCHAR *)buf;
    RtlZeroMemory(b, metalen);
    for (i = 0; i < nsc; i++) {
        *(ULONGLONG UNALIGNED *)(b + 16 * i) = (ULONGLONG)(ULONG_PTR)(b + off[i]);
        *(ULONGLONG UNALIGNED *)(b + 16 * i + 8) = len[i];
        *(ULONG UNALIGNED *)(b + 16 * nsc + 8 * i) = len[i] ? 1 : 0;
        *(ULONG UNALIGNED *)(b + 16 * nsc + 8 * i + 4) = i;
        *(ULONGLONG UNALIGNED *)(b + 24 * nsc + 16 * i) =
            (ULONGLONG)(phys.QuadPart + (off[i] & ~0xfffUL)) | (1ULL << 32);
        *(ULONGLONG UNALIGNED *)(b + 24 * nsc + 16 * i + 8) =
            ((ULONGLONG)off[i] + len[i] + 0xfff) & ~0xfffULL;
        if (i < inbufs && len[i] > 0)
            RtlCopyMemory(b + off[i], flat + foff[i], len[i]);
    }
    ctx = ((ULONGLONG)(++x->FrpcSeq) << 16) | ((ULONGLONG)slot << 6) | (pd == 0 ? 2ULL : 1ULL);
    KeAcquireSpinLock(&x->FrpcLock, &q);
    {
        struct FRPEND *p = &x->FrpcPend[slot];
        PVOID sbuf = p->Buf;
        PHYSICAL_ADDRESS sphys = p->Phys;
        ULONG ssz = p->BufSize;
        RtlZeroMemory(p, sizeof(*p));
        p->Buf = sbuf; p->Phys = sphys; p->BufSize = ssz;
        p->InUse = 1;
        p->Ctx = ctx;
        p->Irp = I;
        p->Flat = flat;
        p->FlatOutLen = outLen;
        p->Handle = handle;
        p->Sc = sc;
        p->ClientId = (ULONG)msg.pid;
        p->InBufs = inbufs;
        p->NSc = nsc;
        p->Pd = pd;
        for (i = 0; i < nsc; i++) {
            p->Off[i] = off[i];
            p->Len[i] = len[i];
            p->FlatOff[i] = foff[i];
            p->FlatLen[i] = flen[i];
        }
    }
    KeReleaseSpinLock(&x->FrpcLock, q);

    msg.tid = (LONG)(ULONG_PTR)PsGetCurrentThreadId();
    msg.ctx = ctx;
    msg.handle = handle;
    msg.sc = sc;
    msg.addr = (ULONGLONG)phys.QuadPart | (1ULL << 32);
    msg.size = ((ULONGLONG)total + 0xfff) & ~0xfffULL;
    DiagMark(x, L"FrpcStage", 4);
    IoMarkIrpPending(I);
    {
        BOOLEAN sent = SendFrpcMsg(x, (const UCHAR *)&msg, sizeof(msg));
        DiagMark(x, L"FrpcStage", sent ? 6 : 5);
        if (!sent) {
            ULONG t;
            for (t = 0; t < 5000 && !sent; t++) {
                KeStallExecutionProcessor(100);
                sent = SendFrpcMsg(x, (const UCHAR *)&msg, sizeof(msg));
            }
        }
        DiagMark(x, L"FrpcStage", sent ? 7 : 6);
        if (!sent) {
            BOOLEAN still = FALSE;
            KeAcquireSpinLock(&x->FrpcLock, &q);
            if (x->FrpcPend[slot].InUse && x->FrpcPend[slot].Ctx == ctx) {
                x->FrpcPend[slot].InUse = 0;
                x->FrpcPend[slot].Ctx = 0;
                still = TRUE;
            }
            KeReleaseSpinLock(&x->FrpcLock, q);
            if (still) {
                KeReleaseMutex(&x->FrpcMutex, FALSE);
                I->IoStatus.Status = STATUS_DEVICE_BUSY;
                I->IoStatus.Information = 0;
                IoCompleteRequest(I, IO_NO_INCREMENT);
                return STATUS_PENDING;
            }
        }
    }
    KeReleaseMutex(&x->FrpcMutex, FALSE);
    return STATUS_PENDING;
}

static NTSTATUS AlsIoctl(MJB *x, PDEVICE_OBJECT D, PIRP I)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(I);
    ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
    DiagMark(x, L"AlsIoctlCode", code);
    if (code == MJT_IOCTL_ALS_READY) {
        I->IoStatus.Status = STATUS_SUCCESS;
        I->IoStatus.Information = 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    if (code == MJT_IOCTL_ALS_FRPC) {
        NTSTATUS st = FrpcInvoke(x, D, I);
        if (st != STATUS_PENDING) {
            I->IoStatus.Status = st;
            I->IoStatus.Information = 0;
            IoCompleteRequest(I, IO_NO_INCREMENT);
        }
        return st;
    }
    I->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    I->IoStatus.Information = 0;
    IoCompleteRequest(I, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS QsdIoctl(MJB *x, PDEVICE_OBJECT D, PIRP I)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(I);
    ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
    PUCHAR buf = (PUCHAR)I->AssociatedIrp.SystemBuffer;
    ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    UNREFERENCED_PARAMETER(D);
    if (code == MJT_IOCTL_SENSOR_REC) {
        ULONG id;
        if (!buf || inLen < 4 || outLen < 0x20) {
            I->IoStatus.Status = STATUS_INVALID_PARAMETER;
            I->IoStatus.Information = 0;
            IoCompleteRequest(I, IO_NO_INCREMENT);
            return STATUS_INVALID_PARAMETER;
        }
        id = *(ULONG UNALIGNED *)buf;
        if (id >= 16) {
            I->IoStatus.Status = STATUS_INVALID_PARAMETER;
            I->IoStatus.Information = 0;
            IoCompleteRequest(I, IO_NO_INCREMENT);
            return STATUS_INVALID_PARAMETER;
        }
        {
            KIRQL q;
            KeAcquireSpinLock(&x->SensorLock, &q);
            RtlCopyMemory(buf, x->SensorRec[id], 0x20);
            KeReleaseSpinLock(&x->SensorLock, q);
        }
        I->IoStatus.Status = STATUS_SUCCESS;
        I->IoStatus.Information = 0x20;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    I->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    I->IoStatus.Information = 0;
    IoCompleteRequest(I, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS HapIoctl(MJB *x, PDEVICE_OBJECT D, PIRP I)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(I);
    ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
    PUCHAR buf = (PUCHAR)I->AssociatedIrp.SystemBuffer;
    ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    UNREFERENCED_PARAMETER(x);
    UNREFERENCED_PARAMETER(D);
    if (code == MJT_IOCTL_HAP_STATUS) {
        if (buf && outLen >= 4) RtlZeroMemory(buf, 4);
        I->IoStatus.Status = STATUS_SUCCESS;
        I->IoStatus.Information = (outLen >= 4) ? 4 : 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    if (code == MJT_IOCTL_HAP_CTRL) {
        if (buf && outLen >= 0x18) RtlZeroMemory(buf, 0x18);
        I->IoStatus.Status = STATUS_SUCCESS;
        I->IoStatus.Information = (outLen >= 0x18) ? 0x18 : 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    I->IoStatus.Status = STATUS_SUCCESS;
    I->IoStatus.Information = 0;
    IoCompleteRequest(I, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static ULONGLONG MjtInterruptTime(VOID)
{
    return *(volatile ULONGLONG *)0xFFFFF78000000008ULL;
}

static NTSTATUS SscIoctl(MJB *x, PDEVICE_OBJECT D, PIRP I)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(I);
    ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
    PUCHAR buf = (PUCHAR)I->AssociatedIrp.SystemBuffer;
    ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
    ULONG outInfo = 0;
    UNREFERENCED_PARAMETER(D);
    if (code == MJT_SSC_SEND) {
        if (!buf || inLen == 0 || inLen > S_INTENT_SIZE) st = STATUS_INVALID_PARAMETER;
        else {
            BOOLEAN ok = SendSscPacket(x, buf, inLen);
            if (!ok) {
                ULONG t;
                for (t = 0; t < 1000 && !ok; t++) {
                    KeStallExecutionProcessor(100);
                    ok = SendSscPacket(x, buf, inLen);
                }
            }
            st = ok ? STATUS_SUCCESS : STATUS_DEVICE_BUSY;
        }
    } else if (code == MJT_SSC_RECV) {
        ULONG timeout = 100;
        LARGE_INTEGER now, deadline, to;
        if (inLen >= 4 && buf) RtlCopyMemory(&timeout, buf, 4);
        if (timeout > 10000) timeout = 10000;
        if (outLen < 4) st = STATUS_BUFFER_TOO_SMALL;
        else {
            KeQuerySystemTimePrecise(&now);
            deadline.QuadPart = now.QuadPart + (LONGLONG)timeout * 10000;
            for (;;) {
                KIRQL q;
                BOOLEAN got = FALSE;
                ULONG len = 0;
                KeClearEvent(&x->SscEvt);
                KeAcquireSpinLock(&x->SscLock, &q);
                if (x->SscRingHead != x->SscRingTail) {
                    len = x->SscRingLen[x->SscRingTail];
                    if (len > outLen - 4) len = outLen - 4;
                    *(ULONG UNALIGNED *)buf = len;
                    RtlCopyMemory(buf + 4, x->SscRing[x->SscRingTail], len);
                    x->SscRingTail = (x->SscRingTail + 1) % 16;
                    got = TRUE;
                }
                KeReleaseSpinLock(&x->SscLock, q);
                if (got) { outInfo = 4 + len; st = STATUS_SUCCESS; break; }
                KeQuerySystemTimePrecise(&now);
                if (now.QuadPart >= deadline.QuadPart) { st = STATUS_IO_TIMEOUT; break; }
                to.QuadPart = -(deadline.QuadPart - now.QuadPart);
                if (to.QuadPart < -10000) to.QuadPart = -10000;
                (VOID)KeWaitForSingleObject(&x->SscEvt, Executive, KernelMode, FALSE, &to);
            }
        }
    } else if (code == MJT_SSC_STATUS) {
        ULONG *o = (ULONG *)buf;
        if (!buf || outLen < 16 * sizeof(ULONG)) st = STATUS_BUFFER_TOO_SMALL;
        else {
            o[0] = x->SOpenAcked; o[1] = x->SRemoteOpen; o[2] = x->SRcid;
            o[3] = x->SRIntents; o[4] = x->SscRxCount; o[5] = x->SscTxCount;
            o[6] = x->SscRingDrops; o[7] = x->SscBad;
            o[8] = x->FOpenAcked; o[9] = x->FRemoteOpen; o[10] = x->FRcid;
            o[11] = x->FRIntents; o[12] = x->FrpcRxCount; o[13] = x->FrpcTxCount;
            o[14] = x->FrpcBad; o[15] = x->FrpcSmmuSt;
            outInfo = 16 * sizeof(ULONG);
            st = STATUS_SUCCESS;
        }
    } else if (code == MJT_SSC_SET_RECORD) {
        if (!buf || inLen < 4 + 0x20) st = STATUS_INVALID_PARAMETER;
        else {
            ULONG id = *(ULONG UNALIGNED *)buf;
            if (id >= 16) st = STATUS_INVALID_PARAMETER;
            else {
                KIRQL q;
                KeAcquireSpinLock(&x->SensorLock, &q);
                RtlCopyMemory(x->SensorRec[id], buf + 4, 0x20);
                *(ULONGLONG UNALIGNED *)(x->SensorRec[id] + 0x18) = MjtInterruptTime();
                x->SensorRecSeq[id]++;
                KeReleaseSpinLock(&x->SensorLock, q);
                st = STATUS_SUCCESS;
            }
        }
    }
    I->IoStatus.Status = st;
    I->IoStatus.Information = outInfo;
    IoCompleteRequest(I, IO_NO_INCREMENT);
    return st;
}

static BOOLEAN QueryOp(MJB *x, ULONG Op, ULONG A, ULONG B, ULONG C)
{
    ULONG msg[6], hd[4], k;
    for (k = 0; k < x->RIntents; k++) if (!x->RIntentBusy[k] && x->RIntentSize[k] >= sizeof(msg)) break;
    if (k == x->RIntents) return FALSE;
    msg[0] = BM_OWNER; msg[1] = BM_REQ; msg[2] = Op; msg[3] = A; msg[4] = B; msg[5] = C;
    hd[0] = G_TX_DATA | ((ULONG)LCID << 16); hd[1] = x->RIntentId[k]; hd[2] = sizeof(msg); hd[3] = 0;
    if (!Tx(x, hd, 16, msg, sizeof(msg))) return FALSE;
    x->RIntentBusy[k] = 1;
    return TRUE;
}

static BOOLEAN Query(MJB *x, ULONG Op, ULONG Prop)
{
    return QueryOp(x, Op, 0, Prop, 0);
}

/* ADSP battmgr charge-limit request (Linux qcom_battmgr opcode 0x48):
   {owner=0x800A, type=1, opcode=0x48, enable, target_soc, delta_soc}. */
static BOOLEAN ChargeQuery(MJB *x, ULONG Enable, ULONG End, ULONG Delta)
{
    return QueryOp(x, BM_CHG_CTRL_LIMIT, Enable, End, Delta);
}

static NTSTATUS ClassInit(MJB *x);

static void SendChargingUpdate(MJB *x, ULONG usb0)
{
    BATTERY_MINIPORT_UPDATE_DATA upd;
    NTSTATUS st;
    RtlZeroMemory(&upd, sizeof(upd));
    upd.Version = BATTERY_MINIPORT_UPDATE_DATA_VER_1;
    upd.NotifyEvent.BatteryChargingState = usb0 ? BatteryAdequatePowerSupply : BatteryNoPowerSupply;
    st = BatteryClassUpdateData(x->Class, &upd);
    x->BattUpdateSt = (ULONG)st;
    x->BattUpdateCnt++;
    RegDword(L"BattUpdateSt", x->BattUpdateSt);
    RegDword(L"BattUpdateCnt", x->BattUpdateCnt);
}

static void Publish(MJB *x)
{
    if ((x->PropSeen & 0x1095) == 0x1095 && ((x->PropSeen & 0x30000) || x->Rounds > 2)) {
        KIRQL q;
        ULONG full, cap, pct, ps = 0, notify = 0, usbChange = 0;
        if (!(x->PropSeen & 0x10000) && !x->Prop[16]) x->Prop[16] = DEFAULT_UAH;
        if (!(x->PropSeen & 0x20000) && !x->Prop[17]) x->Prop[17] = x->Prop[16];
        ULONG st0 = x->Prop[0], usb0 = x->Usb[0];
        /* ADSP may keep USB online=1 after cable pull; require real VBUS */
        if ((x->UsbSeen & 2) && x->Usb[1] < 3500000) usb0 = 0;
        if (!usb0 && st0 == 1) st0 = 2;
        /* SM8750 ADSP reports fast-charge current as negative while charging;
           do not demote charging state on negative current (Linux battmgr
           normalizes the sign instead). */
        if (usb0) ps |= BATTERY_POWER_ON_LINE;
        if (st0 == 1) ps |= BATTERY_CHARGING;
        else if (!usb0) ps |= BATTERY_DISCHARGING;
        full = (ULONG)(((ULONGLONG)(x->Prop[17] ? x->Prop[17] : x->Prop[16]) * NOMINAL_MV) / 1000000ULL);
        cap = (ULONG)(((ULONGLONG)full * (x->Prop[4] > 10000 ? 10000 : x->Prop[4])) / 10000);
        pct = (x->Prop[4] > 10000 ? 10000U : x->Prop[4]) + 50U;
        pct /= 100U;
        KeAcquireSpinLock(&x->Lock, &q);
        RtlCopyMemory(x->SProp, x->Prop, sizeof(x->SProp));
        RtlCopyMemory(x->SUsb, x->Usb, sizeof(x->SUsb));
        x->SProp[0] = st0; x->SUsb[0] = usb0;
        if (!x->Valid) { x->Valid = 1; x->Tag = 1; notify = 1; }
        if (ps != x->LastPowerState || pct != x->LastPercent ||
            (x->NotifyActive && (ps != x->NotifyPowerState || cap < x->NotifyLow || cap > x->NotifyHigh)))
            notify = 1;
        if (usb0 != x->LastUsbOnline) usbChange = 1;
        x->LastPowerState = ps;
        x->LastUsbOnline = usb0;
        x->LastPercent = pct;
        KeReleaseSpinLock(&x->Lock, q);
        if (!x->Class && x->Valid && x->Prop[2]) {
            x->BattInitSt = (ULONG)ClassInit(x);
            RegDword(L"BattInitSt", x->BattInitSt);
            notify = 1;
        }
        if (notify && x->Class) {
            NTSTATUS ns = BatteryClassStatusNotify(x->Class);
            x->BattNotifySt = (ULONG)ns;
            x->BattNotifyCnt++;
            RegDword(L"BattNotifySt", x->BattNotifySt);
            RegDword(L"BattNotifyCnt", x->BattNotifyCnt);
        }
        if (usbChange && x->Class) SendChargingUpdate(x, usb0);
    }
}

static void Snap(MJB *x, ULONG *P, ULONG *U, ULONG *Valid)
{
    KIRQL q;
    KeAcquireSpinLock(&x->Lock, &q);
    RtlCopyMemory(P, x->SProp, sizeof(x->SProp));
    RtlCopyMemory(U, x->SUsb, sizeof(x->SUsb));
    *Valid = x->Valid;
    KeReleaseSpinLock(&x->Lock, q);
}
static ULONG MwhFromUah(ULONG Uah) { return (ULONG)(((ULONGLONG)Uah * NOMINAL_MV) / 1000000ULL); }

static NTSTATUS BQueryTag0(PVOID C, PULONG Tag)
{
    MJB *x = (MJB *)C;
    ULONG P[BM_PROP_MAX], U[8], v;
    Snap(x, P, U, &v);
    if (!v || !P[2]) return STATUS_NO_SUCH_DEVICE;
    *Tag = x->Tag;
    return STATUS_SUCCESS;
}

static NTSTATUS Out(PVOID Buf, ULONG Len, PULONG Ret, const void *Src, ULONG SLen)
{
    *Ret = SLen;
    if (Len < SLen) return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(Buf, Src, SLen);
    return STATUS_SUCCESS;
}

static NTSTATUS BQueryInfo0(PVOID C, ULONG Tag, BATTERY_QUERY_INFORMATION_LEVEL Level, LONG AtRate, PVOID Buf, ULONG Len, PULONG Ret)
{
    MJB *x = (MJB *)C;
    ULONG P[BM_PROP_MAX], U[8], v;
    *Ret = 0;
    Snap(x, P, U, &v);
    if (!v || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    switch (Level) {
    case BatteryInformation: {
        BATTERY_INFORMATION bi;
        ULONG design_uah = P[16] ? P[16] : (P[17] ? P[17] : DEFAULT_UAH);
        ULONG full_uah = P[17] ? P[17] : design_uah;
        RtlZeroMemory(&bi, sizeof(bi));
        bi.Capabilities = BATTERY_SYSTEM_BATTERY;
        bi.Technology = 1;
        RtlCopyMemory(bi.Chemistry, "LiP ", 4);
        bi.DesignedCapacity = MwhFromUah(design_uah);
        bi.FullChargedCapacity = MwhFromUah(full_uah);
        bi.DefaultAlert1 = bi.FullChargedCapacity * 10 / 100;
        bi.DefaultAlert2 = bi.FullChargedCapacity * 5 / 100;
        bi.CriticalBias = 0;
        bi.CycleCount = P[15];
        return Out(Buf, Len, Ret, &bi, sizeof(bi)); }
    case BatteryGranularityInformation: {
        BATTERY_REPORTING_SCALE scale[1];
        ULONG full_uah = P[17] ? P[17] : (P[16] ? P[16] : DEFAULT_UAH);
        scale[0].Granularity = 1;
        scale[0].Capacity = MwhFromUah(full_uah);
        return Out(Buf, Len, Ret, scale, sizeof(scale)); }
    case BatteryTemperature: {
        ULONG t = P[12] / 10 + 2731;
        return Out(Buf, Len, Ret, &t, sizeof(t)); }
    case BatteryEstimatedTime: {
        ULONG t = BATTERY_UNKNOWN_TIME, full = MwhFromUah(P[17] ? P[17] : (P[16] ? P[16] : DEFAULT_UAH));
        ULONGLONG cap = ((ULONGLONG)full * (P[4] > 10000 ? 10000 : P[4])) / 10000;
        LONGLONG mw = AtRate ? AtRate : ((LONGLONG)(LONG)P[7] / 1000) * ((LONGLONG)(LONG)P[9] / 1000) / 1000;
        if (P[0] == 1 || U[0]) mw = 0;
        else if (mw > 0) mw = -mw;
        if (mw < -50) t = (ULONG)((cap * 3600ULL) / (ULONGLONG)(-mw));
        else if (!AtRate && P[0] == 2 && !U[0] && P[20] > 0 && P[20] < 864000) t = P[20];
        return Out(Buf, Len, Ret, &t, sizeof(t)); }
    case BatteryDeviceName: {
        static const WCHAR n[] = L"Mojito TB522FU Battery";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryManufactureName: {
        static const WCHAR n[] = L"Lenovo";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryManufactureDate: {
        BATTERY_MANUFACTURE_DATE md;
        RtlZeroMemory(&md, sizeof(md));
        md.Day = 1; md.Month = 1; md.Year = 2026;
        return Out(Buf, Len, Ret, &md, sizeof(md)); }
    case BatterySerialNumber: {
        static const WCHAR n[] = L"MJTB0001-0";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryUniqueID: {
        static const WCHAR n[] = L"Mojito-TB522FU-ADSP";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    default:
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}

static NTSTATUS BQueryStatus0(PVOID C, ULONG Tag, PBATTERY_STATUS St)
{
    MJB *x = (MJB *)C;
    ULONG P[BM_PROP_MAX], U[8], v, full;
    LONGLONG mw;
    Snap(x, P, U, &v);
    if (!v || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    RtlZeroMemory(St, sizeof(*St));
    if (U[0]) St->PowerState |= BATTERY_POWER_ON_LINE;
    if (P[0] == 1) St->PowerState |= BATTERY_CHARGING;
    else if (!U[0]) St->PowerState |= BATTERY_DISCHARGING;
    full = MwhFromUah(P[17] ? P[17] : (P[16] ? P[16] : DEFAULT_UAH));
    St->Capacity = (ULONG)(((ULONGLONG)full * (P[4] > 10000 ? 10000 : P[4])) / 10000);
    St->Voltage = P[7] / 1000;
    mw = ((LONGLONG)(LONG)P[7] / 1000) * ((LONGLONG)(LONG)P[9] / 1000) / 1000;
    if ((St->PowerState & BATTERY_DISCHARGING) && mw > 0) mw = -mw;
    if ((St->PowerState & BATTERY_CHARGING) && mw < 0) mw = -mw;
    if (!(St->PowerState & (BATTERY_CHARGING | BATTERY_DISCHARGING))) mw = 0;
    St->Rate = (LONG)mw;
    return STATUS_SUCCESS;
}

static NTSTATUS BSetNotify0(PVOID C, ULONG Tag, PBATTERY_NOTIFY N)
{
    MJB *x = (MJB *)C;
    KIRQL q;
    if (!x->Valid || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    KeAcquireSpinLock(&x->Lock, &q);
    x->NotifyActive = 1;
    x->NotifyPowerState = N->PowerState;
    x->NotifyLow = N->LowCapacity;
    x->NotifyHigh = N->HighCapacity;
    KeReleaseSpinLock(&x->Lock, q);
    return STATUS_SUCCESS;
}
static NTSTATUS BDisableNotify0(PVOID C)
{
    MJB *x = (MJB *)C;
    KIRQL q;
    KeAcquireSpinLock(&x->Lock, &q);
    x->NotifyActive = 0;
    KeReleaseSpinLock(&x->Lock, q);
    return STATUS_SUCCESS;
}

static BCLASS_QUERY_TAG_CALLBACK BQueryTag;
static NTSTATUS BQueryTag(PVOID C, PULONG Tag) { return BQueryTag0(C, Tag); }
static BCLASS_QUERY_INFORMATION_CALLBACK BQueryInfo;
static NTSTATUS BQueryInfo(PVOID C, ULONG Tag, BATTERY_QUERY_INFORMATION_LEVEL Level, LONG AtRate, PVOID Buf, ULONG Len, PULONG Ret)
{ return BQueryInfo0(C, Tag, Level, AtRate, Buf, Len, Ret); }
static BCLASS_QUERY_STATUS_CALLBACK BQueryStatus;
static NTSTATUS BQueryStatus(PVOID C, ULONG Tag, PBATTERY_STATUS St)
{ return BQueryStatus0(C, Tag, St); }
static BCLASS_SET_STATUS_NOTIFY_CALLBACK BSetNotify;
static NTSTATUS BSetNotify(PVOID C, ULONG Tag, PBATTERY_NOTIFY N) { return BSetNotify0(C, Tag, N); }
static BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK BDisableNotify;
static NTSTATUS BDisableNotify(PVOID C) { return BDisableNotify0(C); }

static BCLASS_SET_INFORMATION_CALLBACK BSetInfo;
static NTSTATUS BSetInfo(PVOID C, ULONG Tag, BATTERY_SET_INFORMATION_LEVEL L, PVOID B)
{ UNREFERENCED_PARAMETER(C); UNREFERENCED_PARAMETER(Tag); UNREFERENCED_PARAMETER(L); UNREFERENCED_PARAMETER(B); return STATUS_NOT_SUPPORTED; }

/* STATUS_SUCCESS (= STATUS_WAIT_0) only when Stop is set; a UCSI kick just ends
   the wait early (STATUS_WAIT_1). */
static NTSTATUS Wait(MJB *x, ULONG Ms)
{
    LARGE_INTEGER T;
    PVOID o[2];
    o[0] = &x->Stop; o[1] = &x->Kick;
    T.QuadPart = -(LONGLONG)Ms * 10000;
    return KeWaitForMultipleObjects(2, o, WaitAny, Executive, KernelMode, FALSE, &T, NULL);
}

/* UCSI header-only read-buffer request: hdr {owner 0x800B, type 1, opcode 0x11} */
static BOOLEAN UcsiReadReq(MJB *x)
{
    ULONG msg[3], hd[4], k;
    for (k = 0; k < x->RIntents; k++) if (!x->RIntentBusy[k] && x->RIntentSize[k] >= sizeof(msg)) break;
    if (k == x->RIntents) return FALSE;
    msg[0] = UC_OWNER; msg[1] = UC_REQ; msg[2] = UC_READ_BUF;
    hd[0] = G_TX_DATA | ((ULONG)LCID << 16); hd[1] = x->RIntentId[k]; hd[2] = sizeof(msg); hd[3] = 0;
    if (!Tx(x, hd, 16, msg, sizeof(msg))) return FALSE;
    x->RIntentBusy[k] = 1;
    return TRUE;
}

/* UCSI write-buffer request: hdr + 48-byte data block + reserved u32 */
static BOOLEAN UcsiWriteReq(MJB *x, const UCHAR *Block)
{
    ULONG msg[3 + MOJITO_UCSI_BLOCK / 4 + 1], hd[4], k;
    for (k = 0; k < x->RIntents; k++) if (!x->RIntentBusy[k] && x->RIntentSize[k] >= sizeof(msg)) break;
    if (k == x->RIntents) return FALSE;
    RtlZeroMemory(msg, sizeof(msg));
    msg[0] = UC_OWNER; msg[1] = UC_REQ; msg[2] = UC_WRITE_BUF;
    RtlCopyMemory(&msg[3], Block, MOJITO_UCSI_BLOCK);
    hd[0] = G_TX_DATA | ((ULONG)LCID << 16); hd[1] = x->RIntentId[k]; hd[2] = sizeof(msg); hd[3] = 0;
    if (!Tx(x, hd, 16, msg, sizeof(msg))) return FALSE;
    x->RIntentBusy[k] = 1;
    return TRUE;
}

static VOID UcsiCbFn(PVOID Ctx, PVOID A1, PVOID A2)
{
    MJB *x = (MJB *)Ctx;
    MOJITO_UCSI_REQ *r = (MOJITO_UCSI_REQ *)A2;
    if (A1 != MOJITO_UCSI_SUBMIT || r == NULL || !x->UcsiUp) return;
    if (InterlockedCompareExchangePointer((PVOID volatile *)&x->UcsiReq, r, NULL) != NULL) return;
    InterlockedExchange(&r->Accepted, 1);
    KeSetEvent(&x->Kick, 0, FALSE);
}

/* Run on the GLINK worker thread: forward ASC notifications and complete one pending request. */
static BOOLEAN UcsiService(MJB *x)
{
    MOJITO_UCSI_REQ *r;
    ULONG i, before;
    if (x->UcsiObj && x->UcsiNotifySent != x->UcsiNotify) {
        x->UcsiNotifySent = x->UcsiNotify;
        ExNotifyCallback(x->UcsiObj, MOJITO_UCSI_NOTIFY, (PVOID)(ULONG_PTR)x->UcsiLastNotify);
    }
    r = x->UcsiReq;
    if (r == NULL) return TRUE;
    x->UcsiOps++;
    r->Status = STATUS_IO_TIMEOUT;
    if (r->Op == MOJITO_UCSI_OP_WRITE) {
        before = x->UcsiWResp;
        for (i = 0; i < 20 && !UcsiWriteReq(x, r->Block); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return FALSE; }
        for (i = 0; i < 150 && x->UcsiWResp == before; i++) { Pump(x); if (x->UcsiWResp != before) break; if (Wait(x, 10) == STATUS_SUCCESS) return FALSE; }
        if (x->UcsiWResp != before) {
            r->RetCode = x->UcsiWRet;
            r->Status = x->UcsiWRet == 0 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
        }
    } else if (r->Op == MOJITO_UCSI_OP_READ) {
        before = x->UcsiResp;
        for (i = 0; i < 20 && !UcsiReadReq(x); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return FALSE; }
        for (i = 0; i < 150 && x->UcsiResp == before; i++) { Pump(x); if (x->UcsiResp != before) break; if (Wait(x, 10) == STATUS_SUCCESS) return FALSE; }
        if (x->UcsiResp != before) {
            RtlCopyMemory(r->Block, x->Ucsi, MOJITO_UCSI_BLOCK);
            r->RetCode = x->UcsiLen >= 12 + MOJITO_UCSI_BLOCK + 4 ?
                         *(ULONG UNALIGNED *)(x->Ucsi + MOJITO_UCSI_BLOCK) : 0;
            r->Status = r->RetCode == 0 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
        }
    } else r->Status = STATUS_INVALID_PARAMETER;
    if (!NT_SUCCESS(r->Status)) x->UcsiFails++;
    RegDword(L"UcsiOps", x->UcsiOps);
    RegDword(L"UcsiFails", x->UcsiFails);
    InterlockedExchangePointer((PVOID volatile *)&x->UcsiReq, NULL);
    KeSetEvent(&r->Done, 0, FALSE);
    return TRUE;
}

static void UcsiOpen(MJB *x)
{
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    RtlInitUnicodeString(&n, MOJITO_UCSI_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ExCreateCallback(&x->UcsiObj, &oa, TRUE, TRUE)))
        x->UcsiReg = ExRegisterCallback(x->UcsiObj, UcsiCbFn, x);
    RegDword(L"UcsiBridge", x->UcsiReg != NULL);
}

static void UcsiClose(MJB *x)
{
    MOJITO_UCSI_REQ *r;
    InterlockedExchange(&x->UcsiUp, 0);
    if (x->UcsiReg) { ExUnregisterCallback(x->UcsiReg); x->UcsiReg = NULL; }
    r = (MOJITO_UCSI_REQ *)InterlockedExchangePointer((PVOID volatile *)&x->UcsiReq, NULL);
    if (r) { r->Status = STATUS_DEVICE_REMOVED; KeSetEvent(&r->Done, 0, FALSE); }
    if (x->UcsiObj) { ObDereferenceObject(x->UcsiObj); x->UcsiObj = NULL; }
}

static BOOLEAN Ask(MJB *x, ULONG Op, ULONG Prop)
{
    ULONG i, before;
    for (i = 0; i < 100 && !Query(x, Op, Prop); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return FALSE; }
    before = x->ReplySeq;
    for (i = 0; i < 200 && x->ReplySeq == before; i++) { Pump(x); if (x->ReplySeq != before) break; if (Wait(x, 1) == STATUS_SUCCESS) return FALSE; }
    return x->ReplySeq != before;
}

static BOOLEAN BmSetProp(MJB *x, ULONG Prop, ULONG Val)
{
    ULONG i, before = x->ReplySeq;
    for (i = 0; i < 100 && !QueryOp(x, BM_BAT_PROP_SET, 0, Prop, Val); i++) {
        Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return FALSE;
    }
    for (i = 0; i < 400 && x->ReplySeq == before; i++) {
        Pump(x); if (x->ReplySeq != before) break; if (Wait(x, 1) == STATUS_SUCCESS) return FALSE;
    }
    return x->ReplySeq != before;
}

static void ApplyChargeConfig(MJB *x)
{
    ULONG en, end, start, delta, i, before, limMax, wantLim, cfgChanged = 0;
    if (!x->RegKey) return;
    en = RegGetD(x->RegKey, L"ChargeLimitEnable", 0xFFFFFFFFu);
    if (en == 0xFFFFFFFFu) return;
    if (en != 0) {
        en = 1;
        end = RegGetD(x->RegKey, L"ChargeLimitEnd", 80);
        start = RegGetD(x->RegKey, L"ChargeLimitStart", 0);
        if (end < BM_CHG_END_MIN || end > BM_CHG_END_MAX) end = 80;
        if (start < BM_CHG_START_MIN || start > BM_CHG_START_MAX || start >= end)
            start = (end > BM_CHG_START_MIN + BM_CHG_DELTA_DEF) ? end - BM_CHG_DELTA_DEF : BM_CHG_START_MIN;
        if (start >= end) start = BM_CHG_START_MIN;
    } else {
        en = 0; end = 100; start = 95;
    }
    delta = end - start;
    if (delta < 1) delta = BM_CHG_DELTA_DEF;
    if (x->ChargeCfgEnable != en || x->ChargeCfgEnd != end || x->ChargeCfgDelta != delta) cfgChanged = 1;
    if (!(x->ChargeLastValid == 1 && !cfgChanged)) {
        if (x->ChargeLastValid == 2 && x->ChargeCfgEnable == en && x->ChargeCfgEnd == end && x->ChargeCfgDelta == delta) {
            x->ChargeTries++;
            if ((x->ChargeTries % 12) == 0) cfgChanged = 1; else cfgChanged = 0;
        } else {
            cfgChanged = 1;
        }
        if (cfgChanged) {
            x->ChargeCfgEnable = en; x->ChargeCfgEnd = end; x->ChargeCfgDelta = delta; x->ChargeTries = 0;
            x->ChgLimInit = 0;
            before = x->ChargeAck;
            for (i = 0; i < 100 && !ChargeQuery(x, 1, end, delta); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return; }
            for (i = 0; i < 400 && x->ChargeAck == before; i++) { Pump(x); if (x->ChargeAck != before) break; if (Wait(x, 1) == STATUS_SUCCESS) return; }
            x->ChargeSent++;
            if (x->ChargeAck != before) { x->ChargeLastValid = 1; x->ChargeFails = 0; }
            else { x->ChargeLastValid = 2; x->ChargeFails++; }
            RegDword(L"ChargeCmdTarget", end);
            RegDword(L"ChargeCmdStart", start);
            RegDword(L"ChargeCmdDelta", delta);
            RegDword(L"ChargeCmdLimit", en);
            RegDword(L"ChargeLimitActive", en);
            RegDword(L"ChargeLimitEffStart", start);
            RegDword(L"ChargeLimitEffEnd", end);
            RegDword(L"ChargeSent", x->ChargeSent);
            RegDword(L"ChargeAck", x->ChargeAck);
            RegDword(L"ChargeResult", x->ChargeResult);
            RegDword(L"ChargeRspLen", x->ChargeRspLen);
            RegDword(L"ChargeFails", x->ChargeFails);
            RegDword(L"ChargeLastOk", x->ChargeLastValid == 1);
        }
    }
    /* Physical charge stop/cut via BATT_CHG_CTRL_LIM (prop 10): 0 = stop,
       prop 11 max = normal. Keep 0x48 only for ADSP threshold/status/readback. */
    limMax = (x->PropSeen & (1u << 11)) && x->Prop[11] ? x->Prop[11] : 12400000u;
    if (en) {
        ULONG soc = x->Prop[4];
        if (!x->ChgLimInit) {
            x->ChgLimStopped = (soc >= end * 100u);
            x->ChgLimInit = 1;
        } else if (soc >= end * 100u) {
            x->ChgLimStopped = 1;
        } else if (soc <= start * 100u) {
            x->ChgLimStopped = 0;
        }
        wantLim = x->ChgLimStopped ? 0 : limMax;
    } else {
        x->ChgLimStopped = 0;
        wantLim = limMax;
    }
    {
        ULONG ac = x->Usb[0] && (!(x->UsbSeen & 2) || x->Usb[1] >= 3500000);
        LONG cur = (LONG)x->Prop[9];
        ULONG need = (!x->ChgLimValid || x->ChgLimVal != wantLim);
        /* If charging current is still substantial while stopped, the limit
           write raced with ADSP's 0x48/charger state change: retry prop10=0
           each round until the physical current actually falls. */
        if (wantLim == 0 && ac && (cur > 400000 || cur < -400000)) need = 1;
        if (need) {
            if (BmSetProp(x, 10, wantLim)) {
                x->ChgLimValid = 1; x->ChgLimVal = wantLim; x->ChgLimMaxUsed = limMax;
                x->ChgLimAck++;
            } else {
                x->ChgLimFails++;
                x->ChgLimValid = 0;
            }
            RegDword(L"ChargeLimitCmd", wantLim);
            RegDword(L"ChargeLimitAck", x->ChgLimAck);
            RegDword(L"ChargeLimitFails", x->ChgLimFails);
            RegDword(L"ChargeLimitStopped", x->ChgLimStopped);
        }
    }
}

static void Session(MJB *x)
{
    PART P;
    ULONG got = 0, i, n;
    if (!SmemPart(x, &P)) return;
    x->Desc = (volatile ULONG *)SmemAlloc(x, &P, ITEM_DESC, 32, &got);
    if (x->Desc == NULL || got != 32) return;
    x->TxFifo = SmemAlloc(x, &P, ITEM_FIFO0, FIFO0_SIZE, &x->TxLen);
    if (x->TxFifo == NULL) return;
    x->Features = 1;
    x->Desc[2] = 0;
    x->Desc[1] = 0;
    KeMemoryBarrier();
    for (i = 0; i < 600 && x->RxFifo == NULL; i++) {
        if (SmemLock(x)) { x->RxFifo = SmemGet(&P, ITEM_FIFO1, &x->RxLen); SmemUnlock(x); }
        if (x->RxFifo == NULL && Wait(x, 100) == STATUS_SUCCESS) return;
    }
    if (x->RxFifo == NULL) return;
    TxCmd(x, G_VERSION, 1, x->Features);
    for (i = 0; i < 500 && !x->VersionOk; i++) { if (!Pump(x)) break; if (Wait(x, 10) == STATUS_SUCCESS) return; }
    if (!x->VersionOk) { Publish(x); return; }
    SendOpen(x);
    for (i = 0; i < 1000 && !(x->OpenAcked && x->RemoteOpen && x->RIntents); i++) { if (!Pump(x)) break; if (Wait(x, 10) == STATUS_SUCCESS) return; }
    if (!(x->OpenAcked && x->RemoteOpen)) { Publish(x); return; }
    UcsiOpen(x);
    InterlockedExchange(&x->UcsiUp, 1);
    RegDword(L"ChargeCtrlSeen", 0);
    RegDword(L"ChargeLastOk", 0);
    for (n = 0;; n++) {
        static const UCHAR Props[] = { 0, 1, 2, 3, 4, 5, 7, 9, 10, 11, 12, 15, 16, 17, 20, 22, 24, 25, 26 };
        static const UCHAR UProps[] = { 0, 1, 3, 4, 5, 6, 7 };
        static const UCHAR Quick[] = { 0, 4, 9 };
        ULONG k, on;
        if (!x->AOpenReqSent) {
            if (SendOpenChan(x, ALCID, ACHAN_NAME)) {
                x->AOpenReqSent = 1;
                RegDword(L"AudioOpenReq", 1);
            }
        }
        if (!x->SOpenReqSent) {
            if (SendOpenChan(x, SLCID, SSC_NAME)) {
                x->SOpenReqSent = 1;
                RegDword(L"SscOpenReq", 1);
            }
        }
        if (!x->FOpenReqSent) {
            if (SendOpenChan(x, FLCID, FRPC_NAME)) {
                x->FOpenReqSent = 1;
                RegDword(L"FrpcOpenReq", 1);
            }
        }
        /* Never re-send G_OPEN for an already-open channel: duplicate G_OPEN
           (same cid/name) makes the ADSP GLINK peer stall its RX worker and
           drops all later TX (battery/UCSI/SSC freeze). Linux GLINK does not
           retransmit G_OPEN either. */
        /* Drain G_OPEN_ACK / small control replies before sending property
           queries, so the G_INTENT advertisements triggered by G_OPEN_ACK land
           in the TX FIFO right behind our G_OPENs (before any TX_DATA). */
        for (k = 0; k < 4; k++) (void)Pump(x);
        {
            ULONG bm = 0, ki;
            for (ki = 0; ki < x->RIntents && ki < 8; ki++) if (x->RIntentBusy[ki]) bm |= 1u << ki;
            RegDword(L"DiagRxAvail", RxAvail(x));
            RegDword(L"DiagRxHead", x->RxFifo ? x->Desc[3] : 0);
            RegDword(L"DiagRxTail", x->RxFifo ? x->Desc[2] : 0);
            RegDword(L"DiagTxFree", TxFree(x));
            RegDword(L"DiagRIntents", x->RIntents);
            RegDword(L"DiagRIntentBusy", bm);
            RegDword(L"DiagFeatures", x->Features);
            RegDword(L"DiagOpen", (x->OpenAcked ? 1u : 0u) | (x->RemoteOpen ? 2u : 0u) | (x->Rcid ? 4u : 0u));
            RegDword(L"DiagLastCmd", x->DiagLastCmd);
            RegDword(L"DiagLastP1", x->DiagLastP1);
            RegDword(L"DiagLastP2", x->DiagLastP2);
            RegDword(L"DiagPumpErr", x->DiagPumpErr);
        }
        PollGprReg(x);
        PollPcmReg(x);
        if (x->AOpenReqSent && x->AOpenAcked && x->ARemoteOpen && x->ARIntents > 0 &&
            (x->AGprSent == 0 || (x->AGprRsp == 0 && x->AGprSent < 5 && (n % 100) == 0))) {
            (void)SendGprState(x);
        }
        if (x->AGprRsp > 0 && x->AGraphSent == 0) {
            if (SendGprBuf(x, kGraph0, GRAPH0_LEN)) x->AGraphSent = 1;
        } else if (x->AGraphSent == 1 && x->AGraphRsp >= 1) {
            x->AGraph0Status = x->AGraphLastStatus;
            if (SendGprBuf(x, kGraph40, GRAPH40_LEN)) x->AGraphSent = 2;
        } else if (x->AGraphSent == 2 && x->AGraphRsp >= 2) {
            x->AGraph40Status = x->AGraphLastStatus;
            x->AGraphSent = 3;
        }
        if ((n % 20) == 0) {
            RegDword(L"AReqCount", x->AReqCount);
            RegDword(L"AReqAck", x->AReqAck);
            RegDword(L"AReqGranted", x->AReqGranted);
            RegDword(L"AIntSz0", x->ARIntents > 0 ? x->ARIntentSize[0] : 0);
            RegDword(L"AIntSz1", x->ARIntents > 1 ? x->ARIntentSize[1] : 0);
            RegDword(L"AIntSz2", x->ARIntents > 2 ? x->ARIntentSize[2] : 0);
            RegDword(L"AIntSz3", x->ARIntents > 3 ? x->ARIntentSize[3] : 0);
            RegDword(L"AIntMax", x->AIntMax);
            RegDword(L"AIntBig", x->AIntBig);
            RegDword(L"GraphSent", x->AGraphSent);
            RegDword(L"GraphRsp", x->AGraphRsp);
            RegDword(L"Graph0Status", x->AGraph0Status);
            RegDword(L"Graph40Status", x->AGraph40Status);
            RegDword(L"GprRspCmd", x->AGprRspCmd);
            RegDword(L"GprLastStatus", x->AGprLastStatus);
            RegDword(L"AudioOpenAck", x->AOpenAcked);
            RegDword(L"AudioRemoteOpen", x->ARemoteOpen);
            RegDword(L"AudioRcid", x->ARcid);
            RegDword(L"AudioRIntents", x->ARIntents);
            RegDword(L"GprSent", x->AGprSent);
            RegDword(L"GprRsp", x->AGprRsp);
            RegDword(L"GprLen", x->AGprLen);
            RegDword(L"GprOpcode", x->AGprOpcode);
            RegDword(L"GprSrcPort", x->AGprSrcPort);
            RegDword(L"GprDestPort", x->AGprDestPort);
            RegDword(L"GprW0", x->AGprW[0]);
            RegDword(L"GprW1", x->AGprW[1]);
            RegDword(L"GprW2", x->AGprW[2]);
            RegDword(L"GprW3", x->AGprW[3]);
            RegDword(L"GprBad", x->AGprBad);
            RegDword(L"SscOpenAck", x->SOpenAcked);
            RegDword(L"SscRemoteOpen", x->SRemoteOpen);
            RegDword(L"SscRcid", x->SRcid);
            RegDword(L"SscRIntents", x->SRIntents);
            RegDword(L"SscRxCount", x->SscRxCount);
            RegDword(L"SscTxCount", x->SscTxCount);
            RegDword(L"SscRingDrops", x->SscRingDrops);
            RegDword(L"SscBad", x->SscBad);
            RegDword(L"FrpcOpenAck", x->FOpenAcked);
            RegDword(L"FrpcRemoteOpen", x->FRemoteOpen);
            RegDword(L"FrpcRcid", x->FRcid);
            RegDword(L"FrpcRIntents", x->FRIntents);
            RegDword(L"FrpcRxCount", x->FrpcRxCount);
            RegDword(L"FrpcTxCount", x->FrpcTxCount);
            RegDword(L"FrpcBad", x->FrpcBad);
            RegDword(L"FrpcLastRetval", (ULONG)x->FrpcLastRetval);
            RegDword(L"FrpcLastHandle", x->FrpcLastHandle);
            RegDword(L"FrpcLastSc", x->FrpcLastSc);
            RegDword(L"FrpcSmmuSt", x->FrpcSmmuSt);
        }
        if ((n % 10) == 0) {
            BOOLEAN ok = TRUE;
            x->Rounds++;
            for (k = 0; k < sizeof(Props); k++) if (!Ask(x, BM_BAT_PROP_GET, Props[k])) { ok = FALSE; break; }
            if (ok) for (k = 0; k < sizeof(UProps); k++) if (!Ask(x, BM_USB_PROP_GET, UProps[k])) { ok = FALSE; break; }
            if (!ok) {
                x->BattAskFails++;
                RegDword(L"BattAskFails", x->BattAskFails);
                Pump(x);
                if (!UcsiService(x)) return;
                Wait(x, 200);
                continue;
            }
            Publish(x);
            RegDword(L"DiagUsbSeen", x->UsbSeen);
            RegDword(L"DiagPropSeen", x->PropSeen);
            RegDword(L"DiagUsb0", x->Usb[0]);
            RegDword(L"DiagUsb1", x->Usb[1]);
            RegDword(L"DiagProp0", x->Prop[0]);
            RegDword(L"DiagProp4", x->Prop[4]);
            RegDword(L"DiagProp7", x->Prop[7]);
            RegDword(L"DiagProp9", x->Prop[9]);
            {
                ULONG cs = x->PropSeen & ((1u << BM_CHG_PROP_EN) | (1u << BM_CHG_PROP_START) | (1u << BM_CHG_PROP_END));
                ULONG sig;
                RegDword(L"ChargeCtrlSeen", cs);
                if (x->PropSeen & (1u << BM_CHG_PROP_EN)) RegDword(L"ChargeCtrlEn", x->Prop[BM_CHG_PROP_EN]);
                if (x->PropSeen & (1u << BM_CHG_PROP_START)) RegDword(L"ChargeCtrlStart", x->Prop[BM_CHG_PROP_START]);
                if (x->PropSeen & (1u << BM_CHG_PROP_END)) RegDword(L"ChargeCtrlEnd", x->Prop[BM_CHG_PROP_END]);
                /* Persist physical-stop latch for UI / diagnostics */
                RegDword(L"ChargeLimitStopped", x->ChgLimStopped);
                /* Re-apply the 0x48 threshold after a charger/adapter change or
                   battery status transition (PD negotiation can reset charger
                   state while props 24..26 keep the requested values). */
                sig = (x->Usb[0] ? 1u : 0u) | ((x->Usb[6] & 0xFFu) << 1) | ((x->Usb[7] & 0xFFu) << 9);
                if (sig != x->ChargeUsbSig) { x->ChargeUsbSig = sig; x->ChargeLastValid = 0; x->ChargeTries = 0; }
                if (x->Prop[0] != x->ChargeLastP0) { x->ChargeLastP0 = x->Prop[0]; x->ChargeLastValid = 0; x->ChargeTries = 0; }
                ApplyChargeConfig(x);
                if ((x->PropSeen & ((1u << 16) | (1u << 17))) == ((1u << 16) | (1u << 17))) {
                    RegDword(L"DesignUah", x->Prop[16]);
                    RegDword(L"ReportFullUah", x->ReportFullUah);
                    if (x->AdspFullUah && x->AdspFullUah != x->AdspFullLogged) {
                        RegDword(L"AdspFullUah", x->AdspFullUah);
                        x->AdspFullLogged = x->AdspFullUah;
                    }
                    if ((x->PropSeen & (1u << 4)) && x->Prop[4] >= 9800u &&
                        x->AdspFullUah >= 8000000u && x->AdspFullUah <= 16000000u &&
                        (x->AdspFullUah > x->LearnedFullUah + 100000u ||
                         x->AdspFullUah + 100000u < x->LearnedFullUah)) {
                        x->LearnedFullUah = x->AdspFullUah;
                        RegDword(L"LearnedFullUah", x->AdspFullUah);
                    }
                }
            }
        } else {
            if (!Ask(x, BM_USB_PROP_GET, 0) || !Ask(x, BM_USB_PROP_GET, 1)) {
                x->BattAskFails++;
                RegDword(L"BattAskFails", x->BattAskFails);
                Pump(x);
                if (!UcsiService(x)) return;
                Wait(x, 200);
                continue;
            }
            on = x->Usb[0] && (!(x->UsbSeen & 2) || x->Usb[1] >= 3500000);
            if (on != x->LastUsbOnline) {
                BOOLEAN qok = TRUE;
                for (k = 0; k < sizeof(Quick); k++) if (!Ask(x, BM_BAT_PROP_GET, Quick[k])) { qok = FALSE; break; }
                if (qok) Publish(x);
            }
        }
        Pump(x);
        if (!UcsiService(x)) return;
        for (i = 0; i < 10; i++) { Pump(x); if (Wait(x, 50) == STATUS_SUCCESS) return; }
    }
}

static VOID Worker(PVOID Ctx)
{
    MJB *x = (MJB *)Ctx;
    PHYSICAL_ADDRESS pa;
    RegDword(L"DriverBuild", 0x0924);   /* 0.9.2.4: CPU-pinned Windows ADSP PAS/PIL loader */
    pa.QuadPart = SMEM_PA;  x->Smem = (volatile UCHAR *)MmMapIoSpaceEx(pa, SMEM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = MUTEX_PA; x->Mutex = (volatile UCHAR *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = IPCC_PA;  x->Ipcc = (volatile UCHAR *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    {
        UNICODE_STRING pk;
        OBJECT_ATTRIBUTES oa;
        HANDLE rh = NULL;
        RtlInitUnicodeString(&pk, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_batt\\Parameters");
        InitializeObjectAttributes(&oa, &pk, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (NT_SUCCESS(ZwOpenKey(&rh, KEY_ALL_ACCESS, &oa))) x->RegKey = rh;
    }
    if (x->RegKey) {
        /* Do not replay stale host test packets left from a previous boot. */
        x->RegSeqLast = RegGetD(x->RegKey, L"GprTxSeq", 0);
        x->RegTxDone = x->RegSeqLast;
        x->PcmLoadedSeq = RegGetD(x->RegKey, L"PcmLoadSeq", 0);
    }
    if (x->RegKey) {
        PHYSICAL_ADDRESS lo, hi, bnd;
        lo.QuadPart = 0; hi.QuadPart = 0x00000000FFFFF000ULL; bnd.QuadPart = 0;
        x->PcmTmp = ExAllocatePoolWithTag(NonPagedPool, sizeof(KEY_VALUE_PARTIAL_INFORMATION) + PCM_BYTES, 'mjtP');
        x->PcmVa = MmAllocateContiguousMemorySpecifyCache(PCM_BYTES, lo, hi, bnd, MmCached);
        if (x->PcmVa) {
            PHYSICAL_ADDRESS ph = MmGetPhysicalAddress(x->PcmVa);
            RegDword(L"PcmPhysLo", ph.LowPart);
            RegDword(L"PcmPhysHi", ph.HighPart);
            RegDword(L"PcmSize", PCM_BYTES);
        }
    }
    if (x->Smem && x->Mutex && x->Ipcc) { Session(x); UcsiClose(x); }
    if (x->PcmVa) { MmFreeContiguousMemory(x->PcmVa); x->PcmVa = NULL; }
    if (x->PcmTmp) { ExFreePoolWithTag(x->PcmTmp, 'mjtP'); x->PcmTmp = NULL; }
    if (x->RegKey) { ZwClose(x->RegKey); x->RegKey = NULL; }
    if (x->Smem) MmUnmapIoSpace((PVOID)x->Smem, SMEM_SIZE);
    if (x->Mutex) MmUnmapIoSpace((PVOID)x->Mutex, 0x1000);
    if (x->Ipcc) MmUnmapIoSpace((PVOID)x->Ipcc, 0x1000);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---------- WDM plumbing (ACPI-enumerated FDO) ---------- */
static WMI_QUERY_REGINFO_CALLBACK BQueryWmiRegInfo;
static WMI_QUERY_DATABLOCK_CALLBACK BQueryWmiDataBlock;
static NTSTATUS ClassInit(MJB *x)
{
    BATTERY_MINIPORT_INFO_V1_1 mi;
    NTSTATUS bSt;
    RtlZeroMemory(&mi, sizeof(mi));
    mi.MajorVersion = BATTERY_CLASS_MAJOR_VERSION;
    mi.MinorVersion = BATTERY_CLASS_MINOR_VERSION_1;
    mi.Context = x;
    mi.QueryTag = BQueryTag;
    mi.QueryInformation = BQueryInfo;
    mi.SetInformation = BSetInfo;
    mi.QueryStatus = BQueryStatus;
    mi.SetStatusNotify = BSetNotify;
    mi.DisableStatusNotify = BDisableNotify;
    mi.Pdo = x->Pdo;
    mi.DeviceName = NULL;
    mi.Fdo = x->Self;
    PVOID cls = NULL;
    x->Wmi.GuidCount = 0;
    x->Wmi.GuidList = NULL;
    x->Wmi.QueryWmiRegInfo = BQueryWmiRegInfo;
    x->Wmi.QueryWmiDataBlock = BQueryWmiDataBlock;
    bSt = BatteryClassInitializeDevice((PBATTERY_MINIPORT_INFO)&mi, &cls);
    if (NT_SUCCESS(bSt)) {
        InterlockedExchangePointer(&x->Class, cls);
        (void)IoWMIRegistrationControl(x->Self, WMIREG_ACTION_REGISTER);
    }
    return bSt;
}

static NTSTATUS Pass(PDEVICE_OBJECT D, PIRP I)
{
    MJB *x;
    if (D->DeviceType == FILE_DEVICE_UNKNOWN) {
        I->IoStatus.Status = STATUS_SUCCESS;
        I->IoStatus.Information = 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    x = (MJB *)D->DeviceExtension;
    IoSkipCurrentIrpStackLocation(I);
    return IoCallDriver(x->Lower, I);
}

static IO_COMPLETION_ROUTINE OnDone;
static NTSTATUS OnDone(PDEVICE_OBJECT D, PIRP I, PVOID C) { UNREFERENCED_PARAMETER(D); UNREFERENCED_PARAMETER(I); KeSetEvent((PKEVENT)C, 0, FALSE); return STATUS_MORE_PROCESSING_REQUIRED; }

static void StopWorker(MJB *x)
{
    if (x->Thread) {
        KeSetEvent(&x->Stop, 0, FALSE);
        KeWaitForSingleObject(x->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(x->Thread);
        x->Thread = NULL;
    }
}

/* Complete any outstanding FastRPC IRPs before STOP/REMOVE frees the worker or
   its per-slot contiguous buffers.  OnFrpcPacket uses the same spinlock and
   clears Irp before completing, so exactly one side owns each completion. */
static void CancelFrpcPending(MJB *x, NTSTATUS status)
{
    ULONG i;
    KIRQL q;
    for (i = 0; i < FRPC_MAX_PENDING; i++) {
        PIRP irp = NULL;
        KeAcquireSpinLock(&x->FrpcLock, &q);
        if (x->FrpcPend[i].InUse && x->FrpcPend[i].Irp) {
            irp = x->FrpcPend[i].Irp;
            x->FrpcPend[i].Irp = NULL;
            x->FrpcPend[i].Flat = NULL;
            x->FrpcPend[i].InUse = 0;
            x->FrpcPend[i].Ctx = 0;
        }
        KeReleaseSpinLock(&x->FrpcLock, q);
        if (irp) {
            irp->IoStatus.Status = status;
            irp->IoStatus.Information = 0;
            IoCompleteRequest(irp, IO_NO_INCREMENT);
        }
    }
}

static NTSTATUS BQueryWmiRegInfo(PDEVICE_OBJECT D, PULONG RegFlags, PUNICODE_STRING InstanceName, PUNICODE_STRING *RegistryPath, PUNICODE_STRING MofResourceName, PDEVICE_OBJECT *Pdo)
{
    MJB *x = (MJB *)D->DeviceExtension;
    UNREFERENCED_PARAMETER(InstanceName);
    UNREFERENCED_PARAMETER(MofResourceName);
    *RegFlags = WMIREG_FLAG_INSTANCE_PDO;
    *RegistryPath = &gRegPath;
    *Pdo = x->Pdo;
    return STATUS_SUCCESS;
}

static NTSTATUS BQueryWmiDataBlock(PDEVICE_OBJECT D, PIRP I, ULONG GuidIndex, ULONG InstanceIndex, ULONG InstanceCount, PULONG InstanceLengthArray, ULONG OutBufferSize, PUCHAR Buffer)
{
    MJB *x = (MJB *)D->DeviceExtension;
    NTSTATUS st = STATUS_WMI_GUID_NOT_FOUND;
    UNREFERENCED_PARAMETER(InstanceIndex);
    UNREFERENCED_PARAMETER(InstanceCount);
    if (x->Class)
        st = BatteryClassQueryWmiDataBlock(x->Class, D, I, GuidIndex, InstanceLengthArray, OutBufferSize, Buffer);
    if (st == STATUS_WMI_GUID_NOT_FOUND)
        return WmiCompleteRequest(D, I, STATUS_WMI_GUID_NOT_FOUND, 0, IO_NO_INCREMENT);
    return st;
}

static NTSTATUS SysCtrl(PDEVICE_OBJECT D, PIRP I)
{
    MJB *x;
    SYSCTL_IRP_DISPOSITION disp = IrpForward;
    NTSTATUS st;
    if (D->DeviceType == FILE_DEVICE_UNKNOWN) {
        I->IoStatus.Status = STATUS_SUCCESS;
        I->IoStatus.Information = 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    x = (MJB *)D->DeviceExtension;
    if (x->Class) {
        st = BatteryClassSystemControl(x->Class, &x->Wmi, D, I, &disp);
        if (disp != IrpForward) {
            if (disp == IrpNotWmi) return Pass(D, I);
            return st;
        }
    }
    return Pass(D, I);
}

static void DeleteSensDev(PDEVICE_OBJECT dev, PCWSTR sym)
{
    if (dev) {
        UNICODE_STRING sn;
        RtlInitUnicodeString(&sn, sym);
        IoDeleteSymbolicLink(&sn);
        IoDeleteDevice(dev);
    }
}

static NTSTATUS Pnp(PDEVICE_OBJECT D, PIRP I)
{
    MJB *x;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(I);
    NTSTATUS st;
    if (D->DeviceType == FILE_DEVICE_UNKNOWN) {
        I->IoStatus.Status = STATUS_SUCCESS;
        I->IoStatus.Information = 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    x = (MJB *)D->DeviceExtension;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        KEVENT e;
        HANDLE h;
        KIRQL q;
        ULONGLONG tSt0 = DiagNow();
        KeInitializeEvent(&e, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(I);
        IoSetCompletionRoutine(I, OnDone, &e, TRUE, TRUE, TRUE);
        st = IoCallDriver(x->Lower, I);
        if (st == STATUS_PENDING) KeWaitForSingleObject(&e, Executive, KernelMode, FALSE, NULL);
        st = I->IoStatus.Status;
        RegDword(L"StartLowerMs", (ULONG)((DiagNow() - tSt0) / 10000ULL));
        if (NT_SUCCESS(st) && x->Thread == NULL) {
            /* Register a valid battery before the ADSP worker blocks on GLINK.
               Power Manager enumerates early at boot and marks a battery that
               is absent/unknown at that point as Abandoned (Kernel-Power 521:
               ValidBatteryCount=0/AbandonedBatteryCount=1), which later status
               notifications cannot undo.  Real ADSP data replaces these
               placeholders in Publish(). */
            if (!x->Class) {
                ULONG learned = RegGetServiceD(L"LearnedFullUah", 0);
                if (learned < 8000000u || learned > 16000000u) learned = 0;
                x->LearnedFullUah = learned;
                x->ReportFullUah = learned ? learned : DEFAULT_UAH;
                x->AdspFullUah = 0;
                x->AdspFullLogged = 0;
                RtlZeroMemory(x->Prop, sizeof(x->Prop));
                x->Prop[0] = 2;              /* discharging placeholder */
                x->Prop[2] = DEFAULT_UAH;    /* present/design placeholder */
                x->Prop[4] = 5000;           /* 50.00% placeholder */
                x->Prop[7] = 3900000;        /* voltage, uV (3900 mV) */
                x->Prop[9] = 0;              /* current */
                x->Prop[12] = 2500;          /* temperature */
                x->Prop[15] = 0;             /* cycle count */
                x->Prop[16] = DEFAULT_UAH;   /* design capacity placeholder */
                x->Prop[17] = x->ReportFullUah; /* reported full (learned/default) */
                x->Usb[0] = 0;
                x->Usb[1] = 0;
                KeAcquireSpinLock(&x->Lock, &q);
                RtlCopyMemory(x->SProp, x->Prop, sizeof(x->SProp));
                RtlCopyMemory(x->SUsb, x->Usb, sizeof(x->SUsb));
                x->Valid = 1;
                x->Tag = 1;
                x->LastPowerState = 0;
                x->LastPercent = 0xFFFFFFFFU;
                x->LastUsbOnline = 0;
                KeReleaseSpinLock(&x->Lock, q);
                x->BattInitSt = (ULONG)ClassInit(x);
                RegDword(L"BattInitSt", x->BattInitSt);
            }
            {
                NTSTATUS adspSt = MojitoAdspLoad();
                RegDword(L"AdspLoadStatus", (ULONG)adspSt);
            }
            KeClearEvent(&x->Stop);
            if (NT_SUCCESS(PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, x))) {
                ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&x->Thread, NULL);
                ZwClose(h);
            }
        }
        RegDword(L"StartTotalMs", (ULONG)((DiagNow() - tSt0) / 10000ULL));
        I->IoStatus.Status = st;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return st; }
    case IRP_MN_REMOVE_DEVICE: {
        PDEVICE_OBJECT lower = x->Lower;
        StopWorker(x);
        CancelFrpcPending(x, STATUS_CANCELLED);
        if (x->Class) {
            (void)IoWMIRegistrationControl(D, WMIREG_ACTION_DEREGISTER);
            BatteryClassUnload(x->Class);
            x->Class = NULL;
        }
        DeleteSensDev(x->AlsDev, L"\\DosDevices\\AlsCharge"); x->AlsDev = NULL;
        DeleteSensDev(x->QsdDev, L"\\DosDevices\\QcomSensorData"); x->QsdDev = NULL;
        DeleteSensDev(x->HapDev, L"\\DosDevices\\QcomHaptics"); x->HapDev = NULL;
        DeleteSensDev(x->SscDev, L"\\DosDevices\\MojitoSsc"); x->SscDev = NULL;
        if (x->AuxDev) {
            UNICODE_STRING sn;
            RtlInitUnicodeString(&sn, L"\\DosDevices\\MojitoAdsp");
            IoDeleteSymbolicLink(&sn);
            IoDeleteDevice(x->AuxDev);
            x->AuxDev = NULL;
        }
        {
            ULONG fi;
            for (fi = 0; fi < FRPC_MAX_PENDING; fi++) {
                if (x->FrpcPend[fi].Buf) { MmFreeContiguousMemory(x->FrpcPend[fi].Buf); x->FrpcPend[fi].Buf = NULL; }
            }
        }
        I->IoStatus.Status = STATUS_SUCCESS;
        IoSkipCurrentIrpStackLocation(I);
        st = IoCallDriver(lower, I);
        IoDetachDevice(lower);
        IoDeleteDevice(D);
        return st; }
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
        StopWorker(x);
        CancelFrpcPending(x, STATUS_CANCELLED);
        I->IoStatus.Status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
        I->IoStatus.Status = STATUS_SUCCESS;
        break;
    default:
        break;
    }
    return Pass(D, I);
}

typedef struct { MJB *Owner; ULONG Kind; } AUXDEV;
typedef struct { MJB *Owner; ULONG Kind; ULONG PdType; } SENSDEV;

static NTSTATUS AuxRecvCommon(MJB *x, PUCHAR buf, ULONG outLen, ULONG timeoutMs, ULONG *outInfo)
{
    ULONG len = 0;
    UCHAR tmp[512];
    LARGE_INTEGER now, deadline, to;
    *outInfo = 0;
    if (outLen < 4) return STATUS_BUFFER_TOO_SMALL;
    KeQuerySystemTimePrecise(&now);
    deadline.QuadPart = now.QuadPart + (LONGLONG)timeoutMs * 10000;
    for (;;) {
        KIRQL q;
        BOOLEAN got = FALSE;
        KeClearEvent(&x->GprRxEvt);
        KeAcquireSpinLock(&x->GprLock, &q);
        if (x->GprRingHead != x->GprRingTail) {
            len = x->GprRingLen[x->GprRingTail];
            if (len > 512) len = 512;
            RtlCopyMemory(tmp, x->GprRing[x->GprRingTail], len);
            x->GprRingTail = (x->GprRingTail + 1) % 16;
            got = TRUE;
        }
        KeReleaseSpinLock(&x->GprLock, q);
        if (got) {
            if (outLen < 4 + len) return STATUS_BUFFER_TOO_SMALL;
            *(ULONG *)buf = len;
            RtlCopyMemory(buf + 4, tmp, len);
            *outInfo = 4 + len;
            return STATUS_SUCCESS;
        }
        KeQuerySystemTimePrecise(&now);
        if (now.QuadPart >= deadline.QuadPart) return STATUS_IO_TIMEOUT;
        to.QuadPart = -(deadline.QuadPart - now.QuadPart);
        if (to.QuadPart < -10000) to.QuadPart = -10000;
        if (timeoutMs == 0) return STATUS_IO_TIMEOUT;
        (VOID)KeWaitForSingleObject(&x->GprRxEvt, Executive, KernelMode, FALSE, &to);
    }
}

static NTSTATUS AuxIoctl(PDEVICE_OBJECT D, PIRP I)
{
    AUXDEV *a = (AUXDEV *)D->DeviceExtension;
    MJB *x = a ? a->Owner : NULL;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(I);
    ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
    ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    PUCHAR buf = (PUCHAR)I->AssociatedIrp.SystemBuffer;
    NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
    ULONG outInfo = 0;
    ULONG recvTimeout = 0;
    BOOLEAN doRecv = FALSE;

    if (code == CTL_CODE(0x8300, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)) {
        if (!x || !buf) st = (!x) ? STATUS_DEVICE_NOT_READY : STATUS_INVALID_PARAMETER;
        else if (inLen < 24 || inLen > 1024) st = STATUS_INVALID_PARAMETER;
        else {
            BOOLEAN ok = SendGprBuf(x, buf, inLen);
            if (!ok) {
                ULONG t;
                for (t = 0; t < 100 && !ok; t++) { KeStallExecutionProcessor(100); ok = SendGprBuf(x, buf, inLen); }
            }
            st = ok ? STATUS_SUCCESS : STATUS_DEVICE_BUSY;
        }
    } else if (code == CTL_CODE(0x8300, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)) {
        doRecv = TRUE; recvTimeout = 500;
        if (inLen >= 4 && buf) RtlCopyMemory(&recvTimeout, buf, 4);
        if (recvTimeout > 10000) recvTimeout = 10000;
    } else if (code == CTL_CODE(0x8300, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)) {
        doRecv = TRUE; recvTimeout = 0;
    } else if (code == CTL_CODE(0x8300, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)) {
        doRecv = TRUE; recvTimeout = 20;
    } else if (code == CTL_CODE(0x8300, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)) {
        KIRQL q;
        if (!x) st = STATUS_DEVICE_NOT_READY;
        else {
            KeAcquireSpinLock(&x->GprLock, &q);
            x->GprRingHead = x->GprRingTail = 0;
            KeReleaseSpinLock(&x->GprLock, q);
            st = STATUS_SUCCESS;
        }
    }

    if (doRecv) {
        if (!x) st = STATUS_DEVICE_NOT_READY;
        else if (!buf) st = STATUS_INVALID_PARAMETER;
        else {
            if (x->AuxRecvLog < 12) {
                RegDword(L"AuxRcTo", recvTimeout);
                RegDword(L"AuxRcIn", inLen);
                RegDword(L"AuxRcOut", outLen);
                RegDword(L"AuxRcCode", code);
                RegDword(L"AuxRcCount", x->AuxRecvLog);
            }
            st = AuxRecvCommon(x, buf, outLen, recvTimeout, &outInfo);
            if (x->AuxRecvLog < 12) {
                RegDword(L"AuxRcSt", (ULONG)st);
                RegDword(L"AuxRcInfo", outInfo);
            }
            x->AuxRecvLog++;
        }
    }

    I->IoStatus.Status = st;
    I->IoStatus.Information = outInfo;
    IoCompleteRequest(I, IO_NO_INCREMENT);
    return st;
}

static NTSTATUS Ioctl(PDEVICE_OBJECT D, PIRP I)
{
    if (D->DeviceType == FILE_DEVICE_UNKNOWN) {
        SENSDEV *sd = (SENSDEV *)D->DeviceExtension;
        if (sd->Kind == DEVK_ALS) return AlsIoctl(sd->Owner, D, I);
        if (sd->Kind == DEVK_QSD) return QsdIoctl(sd->Owner, D, I);
        if (sd->Kind == DEVK_HAP) return HapIoctl(sd->Owner, D, I);
        if (sd->Kind == DEVK_SSC) return SscIoctl(sd->Owner, D, I);
        return AuxIoctl(D, I);
    }
    MJB *x = (MJB *)D->DeviceExtension;
    NTSTATUS st = STATUS_NOT_SUPPORTED;
    if (x->Class) st = BatteryClassIoctl(x->Class, I);
    /* BatteryClassIoctl leaves unsupported IOCTLs (e.g. charging-source
       change) for the miniport to complete; forwarding them to the ACPI
       PDO hangs the device stack. Complete them locally. */
    if (st == STATUS_NOT_SUPPORTED) {
        I->IoStatus.Status = STATUS_NOT_SUPPORTED;
        I->IoStatus.Information = 0;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_NOT_SUPPORTED;
    }
    return st;
}

static NTSTATUS Power(PDEVICE_OBJECT D, PIRP I)
{
    MJB *x;
    if (D->DeviceType == FILE_DEVICE_UNKNOWN) {
        PoStartNextPowerIrp(I);
        I->IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    x = (MJB *)D->DeviceExtension;
    PoStartNextPowerIrp(I);
    IoSkipCurrentIrpStackLocation(I);
    return PoCallDriver(x->Lower, I);
}
static NTSTATUS CreateClose(PDEVICE_OBJECT D, PIRP I)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(I);
    if (D->DeviceType == FILE_DEVICE_UNKNOWN) {
        SENSDEV *sd = (SENSDEV *)D->DeviceExtension;
        if (sp->MajorFunction == IRP_MJ_CREATE && sd->Kind == DEVK_ALS && sd->Owner) {
            ALSCTX *c = (ALSCTX *)ExAllocatePoolWithTag(NonPagedPool, sizeof(ALSCTX), 'mjtA');
            if (c) {
                c->PdType = 0xFFFFFFFF;
                c->ClientId = 0;
                sp->FileObject->FsContext = c;
                InterlockedIncrement((LONG *)&sd->Owner->AlsOpenCount);
            }
        } else if (sp->MajorFunction == IRP_MJ_CLOSE && sd->Kind == DEVK_ALS && sd->Owner) {
            ALSCTX *c = (ALSCTX *)sp->FileObject->FsContext;
            if (c) {
                sp->FileObject->FsContext = NULL;
                ExFreePoolWithTag(c, 'mjtA');
                if (sd->Owner->AlsOpenCount) InterlockedDecrement((LONG *)&sd->Owner->AlsOpenCount);
            }
        }
    }
    I->IoStatus.Status = STATUS_SUCCESS;
    I->IoStatus.Information = 0;
    IoCompleteRequest(I, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static PDEVICE_OBJECT CreateSensDev(PDRIVER_OBJECT Drv, MJB *x, PCWSTR DevName, PCWSTR SymName, ULONG Kind)
{
    UNICODE_STRING dn, sn;
    PDEVICE_OBJECT dev = NULL;
    SENSDEV *sd;
    RtlInitUnicodeString(&dn, DevName);
    RtlInitUnicodeString(&sn, SymName);
    if (!NT_SUCCESS(IoCreateDevice(Drv, sizeof(SENSDEV), &dn, FILE_DEVICE_UNKNOWN,
                                   FILE_DEVICE_SECURE_OPEN, FALSE, &dev)))
        return NULL;
    sd = (SENSDEV *)dev->DeviceExtension;
    sd->Owner = x;
    sd->Kind = Kind;
    sd->PdType = 0;
    dev->Flags &= ~DO_DEVICE_INITIALIZING;
    (VOID)IoCreateSymbolicLink(&sn, &dn);
    return dev;
}

static NTSTATUS AddDevice(PDRIVER_OBJECT Drv, PDEVICE_OBJECT Pdo)
{
    PDEVICE_OBJECT d;
    ULONGLONG tAdd0 = DiagNow();
    MJB *x;
    NTSTATUS st = IoCreateDevice(Drv, sizeof(MJB), NULL, FILE_DEVICE_BATTERY, FILE_DEVICE_SECURE_OPEN, FALSE, &d);
    if (!NT_SUCCESS(st)) return st;
    x = (MJB *)d->DeviceExtension;
    RtlZeroMemory(x, sizeof(*x));
    x->Self = d;
    KeInitializeEvent(&x->Stop, NotificationEvent, FALSE);
    KeInitializeEvent(&x->Kick, SynchronizationEvent, FALSE);
    KeInitializeSpinLock(&x->GprLock);
    KeInitializeEvent(&x->GprRxEvt, NotificationEvent, FALSE);
    KeInitializeSpinLock(&x->SscLock);
    KeInitializeEvent(&x->SscEvt, NotificationEvent, FALSE);
    KeInitializeSpinLock(&x->FrpcLock);
    KeInitializeMutex(&x->FrpcMutex, 0);
    KeInitializeSpinLock(&x->SensorLock);
    KeInitializeEvent(&x->FrpcPdEvt[0], NotificationEvent, FALSE);
    KeInitializeEvent(&x->FrpcPdEvt[1], NotificationEvent, FALSE);
    x->Pdo = Pdo;
    x->LastPercent = 0xFFFFFFFFU;
    KeInitializeSpinLock(&x->Lock);
    x->Lower = IoAttachDeviceToDeviceStack(d, Pdo);
    if (x->Lower == NULL) { IoDeleteDevice(d); return STATUS_NO_SUCH_DEVICE; }
    d->Flags |= DO_POWER_PAGABLE;
    d->Flags &= ~DO_DEVICE_INITIALIZING;
    {
        UNICODE_STRING dn, sn;
        PDEVICE_OBJECT ad = NULL;
        AUXDEV *a;
        RtlInitUnicodeString(&dn, L"\\Device\\MojitoAdsp");
        RtlInitUnicodeString(&sn, L"\\DosDevices\\MojitoAdsp");
        if (NT_SUCCESS(IoCreateDevice(Drv, sizeof(AUXDEV), &dn, FILE_DEVICE_UNKNOWN,
                                      FILE_DEVICE_SECURE_OPEN, FALSE, &ad))) {
            a = (AUXDEV *)ad->DeviceExtension;
            a->Owner = x;
            a->Kind = DEVK_AUX;
            ad->Flags &= ~DO_DEVICE_INITIALIZING;
            (VOID)IoCreateSymbolicLink(&sn, &dn);
            x->AuxDev = ad;
        }
    }
    x->AlsDev = CreateSensDev(Drv, x, L"\\Device\\AlsCharge", L"\\DosDevices\\AlsCharge", DEVK_ALS);
    x->QsdDev = CreateSensDev(Drv, x, L"\\Device\\QcomSensorData", L"\\DosDevices\\QcomSensorData", DEVK_QSD);
    x->HapDev = CreateSensDev(Drv, x, L"\\Device\\QcomHaptics", L"\\DosDevices\\QcomHaptics", DEVK_HAP);
    x->SscDev = CreateSensDev(Drv, x, L"\\Device\\MojitoSsc", L"\\DosDevices\\MojitoSsc", DEVK_SSC);
    RegDword(L"AlsDevOk", x->AlsDev ? 1 : 0);
    RegDword(L"QsdDevOk", x->QsdDev ? 1 : 0);
    RegDword(L"HapDevOk", x->HapDev ? 1 : 0);
    RegDword(L"SscDevOk", x->SscDev ? 1 : 0);
    /* FastRPC buffers are allocated lazily in FrpcAlloc(); two 4.5 MiB
       contiguous non-cached allocations in AddDevice delayed boot by ~35-50 s. */
    {
        static const PCWSTR zeros[] = { L"SscOpenReq", L"SscOpenAck", L"SscRemoteOpen", L"SscRcid", L"SscRIntents",
            L"SscRxCount", L"SscTxCount", L"FrpcOpenReq", L"FrpcOpenAck", L"FrpcRemoteOpen", L"FrpcRcid",
            L"FrpcRIntents", L"FrpcRxCount", L"FrpcTxCount", L"AudioOpenReq", L"AudioOpenAck", L"AudioRemoteOpen",
            L"AudioRIntents", L"GprSent", L"GprRsp", L"ChargeAck", L"ChargeFails", L"ChargeLimitAck",
            L"ChargeLimitFails", L"BattUpdateCnt", L"BattNotifyCnt", L"BattInitSt", L"UcsiOps", L"UcsiFails",
            L"AlsDevOk", L"QsdDevOk", L"HapDevOk", L"SscDevOk" };
        ULONG zi;
        for (zi = 0; zi < sizeof(zeros) / sizeof(zeros[0]); zi++) RegDword(zeros[zi], 0);
    }
    RegDword(L"FrpcPrealloc0", 0);
    RegDword(L"FrpcPrealloc1", 0);
    RegDword(L"DriverBuild", 0x0924);
    RegDword(L"AddDevMs", (ULONG)((DiagNow() - tAdd0) / 10000ULL));
    RegDword(L"AddDevSinceEntryMs", (ULONG)((DiagNow() - gDiagLoadTick) / 10000ULL));
    return STATUS_SUCCESS;
}

static VOID Unload(PDRIVER_OBJECT Drv) { UNREFERENCED_PARAMETER(Drv); }

NTSTATUS DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING Reg)
{
    gDiagLoadTick = DiagNow();
    ULONG i;
    gDrv = Drv;
    gRegPath.Buffer = gRegBuf;
    gRegPath.MaximumLength = sizeof(gRegBuf);
    RtlCopyUnicodeString(&gRegPath, Reg);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) Drv->MajorFunction[i] = Pass;
    Drv->MajorFunction[IRP_MJ_PNP] = Pnp;
    Drv->MajorFunction[IRP_MJ_POWER] = Power;
    Drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = Ioctl;
    Drv->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = SysCtrl;
    Drv->MajorFunction[IRP_MJ_CREATE] = CreateClose;
    Drv->MajorFunction[IRP_MJ_CLOSE] = CreateClose;
    Drv->MajorFunction[IRP_MJ_CLEANUP] = CreateClose;
    Drv->MajorFunction[IRP_MJ_SHUTDOWN] = CreateClose;
    Drv->DriverExtension->AddDevice = AddDevice;
    Drv->DriverUnload = Unload;
    return STATUS_SUCCESS;
}