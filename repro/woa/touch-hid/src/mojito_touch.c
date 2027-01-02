// SPDX-License-Identifier: GPL-2.0
// mojito (Lenovo Y900 13 / TB522FU) Novatek NT36536 touchscreen driver for
// Windows 11 ARM64.  KMDF function driver bound to ACPI\MJT3653, bit-banging
// SPI on QUP1 SE4 pins (GPIO48-51) through the SM8750 TLMM, downloading the
// vendor NT36536 firmware on startup, and exposing a VHF HID multi-touch
// digitizer to Windows.

#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

#include "mojito_touch_api.h"

#define MOJITO_TAG 'jTMM'

#define TLMM_PA(n)      (0x0F100000ULL + ((ULONGLONG)(n) * 0x1000ULL))
#define TLMM_CFG        0x00UL
#define TLMM_IN_OUT     0x04UL
#define TLMM_INTR_CFG   0x08UL
#define TLMM_INTR_STATUS 0x0CUL

#define PIN_MISO        0   // GPIO48
#define PIN_MOSI        1   // GPIO49
#define PIN_CLK         2   // GPIO50
#define PIN_CS          3   // GPIO51
#define PIN_RESET       4   // GPIO161 (untouched)
#define PIN_IRQ         5   // GPIO162

#define NVT_EVENT_BUF   0x130900UL
#define NVT_EVENT_FWINFO (NVT_EVENT_BUF + 0x78UL)
#define NVT_EVENT_HOST_CMD 0x50U
#define NVT_CMD_EXT      0x7FU
#define NVT_EXT_PEN_SCAN_ON 0x10U
#define NVT_EXT_PEN_SCAN_OFF 0x11U
#define NVT_HOST_PEN_ENABLE 0x7BU
#define NVT_PEN_COORD_SCALE 10U
#define NVT_PEN_X_MAX_RAW 25599U
#define NVT_PEN_Y_MAX_RAW 38399U
#define NVT_PEN_PRESSURE_MAX 4095U
#define MOJITO_ENG_RST_ADDR 0x7FFF80UL
#define NVT_MAX_PARTITIONS 32U

typedef struct _NVT_PARTITION {
    ULONG BinAddr;
    ULONG SramAddr;
    ULONG Size;
    ULONG Crc;
} NVT_PARTITION;

typedef struct _NVT_IMAGE {
    ULONG NeedWriteSize;
    ULONG Count;
    BOOLEAN Cascade2ndHeader;
    UCHAR FwVer;
    NVT_PARTITION Part[NVT_MAX_PARTITIONS];
} NVT_IMAGE;

typedef struct _NVT_MAP {
    ULONG EventBuf;
    ULONG TxAutoCopyEn;
    ULONG BootRdy;
    ULONG IlmDes;
    ULONG IlmLength;
    ULONG GIlmChecksum;
    ULONG DlmDes;
    ULONG DlmLength;
    ULONG GDlmChecksum;
    ULONG PollInfo;
} NVT_MAP;

extern const UCHAR g_mojito_touch_fw[];
extern const ULONG g_mojito_touch_fw_size;

#define MOJITO_RAW_X_MAX    2560U
#define MOJITO_RAW_Y_MAX    3840U
#define MOJITO_DISP_W       3840U
#define MOJITO_DISP_H       2560U
#define NVT_COORD_SCALE     10U

#define MOJITO_MAX_CONTACTS 10

#define FB_BASE_PA      0xFC800000ULL
#define FB_W            3840UL
#define FB_H            2560UL
#define DBG_X           8UL
#define DBG_Y           8UL
#define DBG_PIXELS      96UL
#define DBG_MAP_BYTES   0x40000UL

typedef struct _MOJITO_CONTACT {
    UCHAR  Id;
    USHORT X;
    USHORT Y;
    USHORT W;
} MOJITO_CONTACT;

#pragma pack(push, 1)
typedef struct _MOJITO_TOUCH_SLOT {
    UCHAR  Id;
    UCHAR  Reserved;
    USHORT X;
    USHORT Y;
    USHORT W;
} MOJITO_TOUCH_SLOT;

typedef struct _MOJITO_TOUCH_STATE {
    ULONG Count;
    ULONG FrameCount;
    ULONG FrameOk;
    ULONG FrameBad;
    ULONG TouchFrames;
    MOJITO_TOUCH_SLOT Slots[MOJITO_MAX_CONTACTS];
    ULONG FwFmtByte;
    ULONG FwByte13;
    ULONG Format16;
    ULONG LastRawValid;
    UCHAR LastRaw[16];
    ULONG LastAnyValid;
    UCHAR LastAny[16];
    ULONG FwDownloadStatus;
    ULONG FwDownloadAttempts;
    ULONG FwRecoveryCount;
    ULONG FwVer;
    ULONG FwResetState;
} MOJITO_TOUCH_STATE;
#pragma pack(pop)

typedef struct _MOJITO_DEV {
    WDFDEVICE Device;
    VHFHANDLE Vhf;
    PETHREAD  Thread;
    KEVENT    StopEvent;

    volatile UCHAR *Pin[6];
    ULONG OrigCfg[6];
    ULONG OrigIo[6];
    ULONG OrigIntr[6];
    ULONG CrsCount;
    PHYSICAL_ADDRESS CrsBase[4];
    ULONG CrsLen[4];

    UCHAR *DbgFb;
    ULONG  DbgFbOff;
    UCHAR *TickFb;
    ULONG  TickFbOff;
    ULONG  Markers[8];

    BOOLEAN VhfStarted;
    BOOLEAN Format16;
    ULONG FwFmtByte;
    ULONG FwByte13;
    UCHAR LastRaw[16];
    ULONG LastRawValid;
    UCHAR LastAny[16];
    ULONG LastAnyValid;
    ULONG FwDownloadStatus;
    ULONG FwDownloadAttempts;
    ULONG FwRecoveryCount;
    ULONG FwVer;
    ULONG FwResetState;
    ULONG IrqLowSamples;
    ULONG IrqHighSamples;
    ULONG IdleReads;
    ULONG IrqEdges;
    ULONG HostReads;
    ULONG LastFrame0;
    ULONG LastFrame1;
    ULONG LastFrame2;
    ULONG LastFrame3;

    ULONG PrevCount;
    MOJITO_CONTACT Prev[MOJITO_MAX_CONTACTS];

    MOJITO_TOUCH_SLOT Latest[MOJITO_MAX_CONTACTS];
    volatile LONG LatestCount;
    volatile LONG RelaySeen;

    USHORT ScanTime;

    ULONG FrameCount;
    ULONG FrameOk;
    ULONG FrameBad;
    ULONG TouchFrames;
    ULONG VhfReports;
    ULONG LastX;
    ULONG LastY;

    ULONG PenScanStatus;
    ULONG PenEnableStatus;
    ULONG PenDeferredDone;
    ULONG PenFrames;
    ULONG PenReports;
    ULONG PenFormatByte;
    ULONG PenRawX;
    ULONG PenRawY;
    ULONG PenX;
    ULONG PenY;
    ULONG PenPressure;
    ULONG PenDistance;
    ULONG PenButtons;
    ULONG PenBattery;
    ULONG PenAuxByte;
    ULONG PenByte77;
    ULONG PenTouchInfo;
    ULONG PenTouchLast;
    ULONG PenTouchChanges;
    ULONG PenTouchHist;
    ULONG PenRaw2;
    ULONG PenRaw3;
    ULONG PenTailFrames;
    ULONG PenTailReports;
    ULONG PenOtherFmt;
    ULONG PenOtherCount;
    ULONG PenOtherRaw0;
    ULONG PenOtherRaw1;
    ULONG PenOtherRaw2;
    ULONG PenOtherRaw3;
    ULONG PenMacLo;
    ULONG PenMacHi;
    ULONG PenMacSeen;
    ULONG LastPenCmd;
    ULONG LastPenArm;
    ULONG PenArmAck;
    ULONG PenCmdAck;
    ULONG PenIdValid;
    ULONG PenIdType;
    ULONG PenIdVid;
    ULONG PenIdPid;
    ULONG PenIdSn;
    ULONG PenIdSeen;
    LONG  PenTiltX;
    LONG  PenTiltY;
    BOOLEAN PenWasActive;
    ULONG PenNonFF;
    ULONG PenDbg0;
    ULONG PenDbg1;
    LARGE_INTEGER ScanLastQpc;
} MOJITO_DEV;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(MOJITO_DEV, MojitoGetDev)

/* Shared state for the KMDF control device (\\.\MojitoTouch).  The worker
   keeps its diagnostic/status mirror in the registry for compatibility with
   older helpers and scripts, while request state (ModeSwitchSeq/PenWant/
   PenArm) is owned here and exchanged through IOCTL. */
typedef struct _MOJITO_TOUCH_SHARED {
    ULONG ModeSwitchSeq;
    ULONG ModeSwitchMirror;
    ULONG WorkerSeq;
    ULONG PenWant;
    ULONG PenWantMirror;
    ULONG PenArm;
    ULONG PenArmMirror;
    ULONG PenArmAck;
    ULONG PenEnableStatus;
    ULONG PenScanStatus;
    ULONG PenDeferredDone;
    ULONG PenCmdAck;
    ULONG PenFrames;
    ULONG PenTailFrames;
    ULONG PenTailReports;
    ULONG PenIdSeen;
    ULONG PenOtherCount;
    ULONG PenNonFF;
    ULONG PenReports;
    ULONG PenFormatByte;
    ULONG PenBattery;
    ULONG PenByte77;
    ULONG PenTouchInfo;
    ULONG PenPressure;
    ULONG PenDistance;
    ULONG PenRawX;
    ULONG PenRawY;
    LONG  PenTiltX;
    LONG  PenTiltY;
    ULONG PenIdValid;
    ULONG PenIdType;
    ULONG PenIdVid;
    ULONG PenIdPid;
    ULONG PenIdSn;
    ULONG FrameCount;
    ULONG FrameOk;
    ULONG FrameBad;
    ULONG TouchFrames;
    ULONG VhfReports;
    ULONG FwRecoveryCount;
    ULONG ControlQueries;
    ULONG ControlBumps;
    ULONG ControlSetPen;
} MOJITO_TOUCH_SHARED;

static MOJITO_TOUCH_SHARED g_TouchShared;
static KSPIN_LOCK g_TouchSharedLock;

static VOID RegWriteDword(PCWSTR Name, ULONG Value)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_touch\\Status",
                          Name, REG_DWORD, &Value, sizeof(Value));
}

static VOID SavePenInfo(MOJITO_DEV *d)
{
    RegWriteDword(L"PenBattery", d->PenBattery);
    RegWriteDword(L"PenAuxByte", d->PenAuxByte);
    RegWriteDword(L"PenByte77", d->PenByte77);
    RegWriteDword(L"PenTouchInfo", d->PenTouchInfo);
    RegWriteDword(L"PenTouchLast", d->PenTouchLast);
    RegWriteDword(L"PenTouchChanges", d->PenTouchChanges);
    RegWriteDword(L"PenTouchHist", d->PenTouchHist);
    RegWriteDword(L"PenRaw2", d->PenRaw2);
    RegWriteDword(L"PenRaw3", d->PenRaw3);
    RegWriteDword(L"PenTailFrames", d->PenTailFrames);
    RegWriteDword(L"PenTailReports", d->PenTailReports);
    RegWriteDword(L"PenOtherFmt", d->PenOtherFmt);
    RegWriteDword(L"PenOtherCount", d->PenOtherCount);
    RegWriteDword(L"PenOtherRaw0", d->PenOtherRaw0);
    RegWriteDword(L"PenOtherRaw1", d->PenOtherRaw1);
    RegWriteDword(L"PenOtherRaw2", d->PenOtherRaw2);
    RegWriteDword(L"PenOtherRaw3", d->PenOtherRaw3);
    RegWriteDword(L"PenMacLo", d->PenMacLo);
    RegWriteDword(L"PenMacHi", d->PenMacHi);
    RegWriteDword(L"PenMacSeen", d->PenMacSeen);
    RegWriteDword(L"PenCmdAck", d->PenCmdAck);
    RegWriteDword(L"PenIdValid", d->PenIdValid);
    RegWriteDword(L"PenIdType", d->PenIdType);
    RegWriteDword(L"PenIdVid", d->PenIdVid);
    RegWriteDword(L"PenIdPid", d->PenIdPid);
    RegWriteDword(L"PenIdSn", d->PenIdSn);
    RegWriteDword(L"PenIdSeen", d->PenIdSeen);
}

static ULONG RegReadStatusDword(PCWSTR Name, ULONG Default)
{
    UNICODE_STRING kn, vn;
    OBJECT_ATTRIBUTES oa;
    HANDLE h = NULL;
    UCHAR buf[128];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len = 0;
    ULONG val = Default;
    RtlInitUnicodeString(&kn, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_touch\\Status");
    InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) return Default;
    RtlInitUnicodeString(&vn, Name);
    if (NT_SUCCESS(ZwQueryValueKey(h, &vn, KeyValuePartialInformation, info, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        val = *(ULONG *)info->Data;
    }
    ZwClose(h);
    return val;
}

static BOOLEAN RegReadStatusDwordOpt(PCWSTR Name, ULONG *Out)
{
    UNICODE_STRING kn, vn;
    OBJECT_ATTRIBUTES oa;
    HANDLE h = NULL;
    UCHAR buf[128];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len = 0;
    BOOLEAN ok = FALSE;
    RtlInitUnicodeString(&kn, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_touch\\Status");
    InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) return FALSE;
    RtlInitUnicodeString(&vn, Name);
    if (NT_SUCCESS(ZwQueryValueKey(h, &vn, KeyValuePartialInformation, info, sizeof(buf), &len)) &&
        info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
        *Out = *(ULONG *)info->Data;
        ok = TRUE;
    }
    ZwClose(h);
    return ok;
}

static VOID SharedAdoptLegacyMode(VOID)
{
    ULONG v;
    KIRQL irql;
    if (!RegReadStatusDwordOpt(L"ModeSwitchSeq", &v)) {
        return;
    }
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    if (v != g_TouchShared.ModeSwitchMirror) {
        if (v > g_TouchShared.ModeSwitchSeq) {
            g_TouchShared.ModeSwitchSeq = v;
        }
        g_TouchShared.ModeSwitchMirror = v;
    }
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
}

static VOID SharedAdoptLegacyPen(VOID)
{
    ULONG v;
    KIRQL irql;
    if (RegReadStatusDwordOpt(L"PenWant", &v)) {
        v = v ? 1UL : 0UL;
        KeAcquireSpinLock(&g_TouchSharedLock, &irql);
        if (v != g_TouchShared.PenWantMirror) {
            g_TouchShared.PenWant = v;
            g_TouchShared.PenWantMirror = v;
        }
        KeReleaseSpinLock(&g_TouchSharedLock, irql);
    }
    if (RegReadStatusDwordOpt(L"PenArm", &v)) {
        KeAcquireSpinLock(&g_TouchSharedLock, &irql);
        if (v != g_TouchShared.PenArmMirror) {
            g_TouchShared.PenArm = v;
            g_TouchShared.PenArmMirror = v;
        }
        KeReleaseSpinLock(&g_TouchSharedLock, irql);
    }
}

static ULONG SharedGetModeSeq(VOID)
{
    ULONG v;
    KIRQL irql;
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    v = g_TouchShared.ModeSwitchSeq;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
    return v;
}

static VOID SharedGetPen(ULONG *Want, ULONG *Arm)
{
    KIRQL irql;
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    *Want = g_TouchShared.PenWant;
    *Arm = g_TouchShared.PenArm;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
}

static VOID SharedMirrorModeSeq(VOID)
{
    ULONG v, mirror;
    KIRQL irql;
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    v = g_TouchShared.ModeSwitchSeq;
    mirror = g_TouchShared.ModeSwitchMirror;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
    if (v == mirror) {
        return;
    }
    RegWriteDword(L"ModeSwitchSeq", v);
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    g_TouchShared.ModeSwitchMirror = v;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
}

static VOID SharedMirrorPen(VOID)
{
    ULONG want, arm, mwant, marm;
    KIRQL irql;
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    want = g_TouchShared.PenWant;
    arm = g_TouchShared.PenArm;
    mwant = g_TouchShared.PenWantMirror;
    marm = g_TouchShared.PenArmMirror;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
    if (want != mwant) {
        RegWriteDword(L"PenWant", want);
        KeAcquireSpinLock(&g_TouchSharedLock, &irql);
        g_TouchShared.PenWantMirror = want;
        KeReleaseSpinLock(&g_TouchSharedLock, irql);
    }
    if (arm != marm) {
        RegWriteDword(L"PenArm", arm);
        KeAcquireSpinLock(&g_TouchSharedLock, &irql);
        g_TouchShared.PenArmMirror = arm;
        KeReleaseSpinLock(&g_TouchSharedLock, irql);
    }
}

static ULONG SharedWorkerStart(MOJITO_DEV *d, ULONG *WantOut, ULONG *ArmOut,
                               ULONG *ModeOut)
{
    ULONG seq, want, arm, mode;
    KIRQL irql;
    SharedAdoptLegacyMode();
    SharedAdoptLegacyPen();
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    seq = ++g_TouchShared.WorkerSeq;
    want = g_TouchShared.PenWant;
    arm = g_TouchShared.PenArm;
    mode = g_TouchShared.ModeSwitchSeq;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
    RegWriteDword(L"WorkerSeq", seq);
    d->LastPenArm = arm;
    *WantOut = want;
    *ArmOut = arm;
    *ModeOut = mode;
    return seq;
}

static VOID SharedSyncFromDev(MOJITO_DEV *d)
{
    KIRQL irql;
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    g_TouchShared.PenArmAck = d->PenArmAck;
    g_TouchShared.PenEnableStatus = d->PenEnableStatus;
    g_TouchShared.PenScanStatus = d->PenScanStatus;
    g_TouchShared.PenDeferredDone = d->PenDeferredDone;
    g_TouchShared.PenCmdAck = d->PenCmdAck;
    g_TouchShared.PenFrames = d->PenFrames;
    g_TouchShared.PenTailFrames = d->PenTailFrames;
    g_TouchShared.PenTailReports = d->PenTailReports;
    g_TouchShared.PenIdSeen = d->PenIdSeen;
    g_TouchShared.PenOtherCount = d->PenOtherCount;
    g_TouchShared.PenNonFF = d->PenNonFF;
    g_TouchShared.PenReports = d->PenReports;
    g_TouchShared.PenFormatByte = d->PenFormatByte;
    g_TouchShared.PenBattery = d->PenBattery;
    g_TouchShared.PenByte77 = d->PenByte77;
    g_TouchShared.PenTouchInfo = d->PenTouchInfo;
    g_TouchShared.PenPressure = d->PenPressure;
    g_TouchShared.PenDistance = d->PenDistance;
    g_TouchShared.PenRawX = d->PenRawX;
    g_TouchShared.PenRawY = d->PenRawY;
    g_TouchShared.PenTiltX = d->PenTiltX;
    g_TouchShared.PenTiltY = d->PenTiltY;
    g_TouchShared.PenIdValid = d->PenIdValid;
    g_TouchShared.PenIdType = d->PenIdType;
    g_TouchShared.PenIdVid = d->PenIdVid;
    g_TouchShared.PenIdPid = d->PenIdPid;
    g_TouchShared.PenIdSn = d->PenIdSn;
    g_TouchShared.FrameCount = d->FrameCount;
    g_TouchShared.FrameOk = d->FrameOk;
    g_TouchShared.FrameBad = d->FrameBad;
    g_TouchShared.TouchFrames = d->TouchFrames;
    g_TouchShared.VhfReports = d->VhfReports;
    g_TouchShared.FwRecoveryCount = d->FwRecoveryCount;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
}

static VOID SharedFillQuery(MOJITO_TOUCH_QUERY *q)
{
    KIRQL irql;
    RtlZeroMemory(q, sizeof(*q));
    q->Size = sizeof(*q);
    q->Version = MOJITO_TOUCH_API_VERSION;
    KeAcquireSpinLock(&g_TouchSharedLock, &irql);
    q->ModeSwitchSeq = g_TouchShared.ModeSwitchSeq;
    q->WorkerSeq = g_TouchShared.WorkerSeq;
    q->PenWant = g_TouchShared.PenWant;
    q->PenArm = g_TouchShared.PenArm;
    q->PenArmAck = g_TouchShared.PenArmAck;
    q->PenEnableStatus = g_TouchShared.PenEnableStatus;
    q->PenScanStatus = g_TouchShared.PenScanStatus;
    q->PenDeferredDone = g_TouchShared.PenDeferredDone;
    q->PenCmdAck = g_TouchShared.PenCmdAck;
    q->PenFrames = g_TouchShared.PenFrames;
    q->PenTailFrames = g_TouchShared.PenTailFrames;
    q->PenTailReports = g_TouchShared.PenTailReports;
    q->PenIdSeen = g_TouchShared.PenIdSeen;
    q->PenOtherCount = g_TouchShared.PenOtherCount;
    q->PenNonFF = g_TouchShared.PenNonFF;
    q->PenReports = g_TouchShared.PenReports;
    q->PenFormatByte = g_TouchShared.PenFormatByte;
    q->PenBattery = g_TouchShared.PenBattery;
    q->PenByte77 = g_TouchShared.PenByte77;
    q->PenTouchInfo = g_TouchShared.PenTouchInfo;
    q->PenPressure = g_TouchShared.PenPressure;
    q->PenDistance = g_TouchShared.PenDistance;
    q->PenRawX = g_TouchShared.PenRawX;
    q->PenRawY = g_TouchShared.PenRawY;
    q->PenTiltX = g_TouchShared.PenTiltX;
    q->PenTiltY = g_TouchShared.PenTiltY;
    q->PenIdValid = g_TouchShared.PenIdValid;
    q->PenIdType = g_TouchShared.PenIdType;
    q->PenIdVid = g_TouchShared.PenIdVid;
    q->PenIdPid = g_TouchShared.PenIdPid;
    q->PenIdSn = g_TouchShared.PenIdSn;
    q->FrameCount = g_TouchShared.FrameCount;
    q->FrameOk = g_TouchShared.FrameOk;
    q->FrameBad = g_TouchShared.FrameBad;
    q->TouchFrames = g_TouchShared.TouchFrames;
    q->VhfReports = g_TouchShared.VhfReports;
    q->FwRecoveryCount = g_TouchShared.FwRecoveryCount;
    q->ControlQueries = ++g_TouchShared.ControlQueries;
    q->ControlBumps = g_TouchShared.ControlBumps;
    q->ControlSetPen = g_TouchShared.ControlSetPen;
    KeReleaseSpinLock(&g_TouchSharedLock, irql);
}

static VOID RegWriteStr(PCWSTR Name, PCWSTR Value)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_touch\\Status",
                          Name, REG_SZ, (PVOID)Value,
                          (ULONG)((wcslen(Value) + 1) * sizeof(WCHAR)));
}

static inline ULONG Rd32(volatile UCHAR *Base, ULONG Off)
{
    return *(volatile ULONG *)(Base + Off);
}

static inline VOID Wr32(volatile UCHAR *Base, ULONG Off, ULONG Val)
{
    *(volatile ULONG *)(Base + Off) = Val;
    KeMemoryBarrier();
}

static VOID DrawMarker(MOJITO_DEV *d, ULONG Index)
{
    ULONG x, y;
    ULONG stride = FB_W * 4;
    UCHAR *base;

    if (!d->DbgFb || !d->Markers[Index]) {
        return;
    }
    base = d->DbgFb + d->DbgFbOff;
    for (y = 0; y < 8; y++) {
        volatile ULONG *row = (volatile ULONG *)(base + y * stride +
                                                 (DBG_X + Index * 12) * 4);
        for (x = 0; x < 8; x++) {
            row[x] = d->Markers[Index];
        }
    }
}

static VOID SetMarker(MOJITO_DEV *d, ULONG Index, ULONG Color)
{
    d->Markers[Index] = Color;
    DrawMarker(d, Index);
}

static VOID RedrawMarkers(MOJITO_DEV *d)
{
    ULONG i;
    for (i = 0; i < 8; i++) {
        if (d->Markers[i]) {
            DrawMarker(d, i);
        }
    }
}

static VOID BbDelay(VOID)
{
    volatile ULONG i;
    for (i = 0; i < 24; i++) {
        __asm__ __volatile__ ("nop");
    }
}

static VOID PinOut(MOJITO_DEV *d, ULONG Pin, BOOLEAN High)
{
    Wr32(d->Pin[Pin], TLMM_IN_OUT, High ? 2U : 0U);
}

static BOOLEAN PinIn(MOJITO_DEV *d, ULONG Pin)
{
    return (Rd32(d->Pin[Pin], TLMM_IN_OUT) & 1U) != 0;
}

static VOID BbXfer(MOJITO_DEV *d, const UCHAR *Tx, UCHAR *Rx, ULONG Len)
{
    ULONG i;
    PinOut(d, PIN_CS, FALSE);
    BbDelay();
    for (i = 0; i < Len; i++) {
        UCHAR out = Tx ? Tx[i] : 0;
        UCHAR in = 0;
        int b;
        for (b = 7; b >= 0; b--) {
            PinOut(d, PIN_MOSI, ((out >> b) & 1) != 0);
            BbDelay();
            PinOut(d, PIN_CLK, TRUE);
            BbDelay();
            if (Rx) {
                if (PinIn(d, PIN_MISO)) {
                    in |= (UCHAR)(1U << b);
                }
            }
            PinOut(d, PIN_CLK, FALSE);
            BbDelay();
        }
        if (Rx) {
            Rx[i] = in;
        }
    }
    BbDelay();
    PinOut(d, PIN_CS, TRUE);
    BbDelay();
}

static VOID NvtSetPage(MOJITO_DEV *d, ULONG Addr)
{
    UCHAR tx[3];
    tx[0] = 0xFF;
    tx[1] = (UCHAR)((Addr >> 15) & 0xFF);
    tx[2] = (UCHAR)((Addr >> 7) & 0xFF);
    BbXfer(d, tx, NULL, sizeof(tx));
}

static VOID NvtWriteBytes(MOJITO_DEV *d, UCHAR *Buf, ULONG Len)
{
    Buf[0] |= 0x80;
    BbXfer(d, Buf, NULL, Len);
}

static VOID NvtReadAddr(MOJITO_DEV *d, ULONG Addr, UCHAR *Out, ULONG Len)
{
    UCHAR tx[64];
    UCHAR rx[66];
    ULONG i;

    if (Len > 48) {
        Len = 48;
    }
    NvtSetPage(d, Addr);
    RtlZeroMemory(tx, sizeof(tx));
    tx[0] = (UCHAR)(Addr & 0x7F);
    BbXfer(d, tx, rx, Len + 2);
    for (i = 0; i < Len; i++) {
        Out[i] = rx[i + 2];
    }
}

static UCHAR g_fwBuf[1100];

static VOID NvtStallMs(ULONG Ms);
static VOID NvtWriteBuf(MOJITO_DEV *d, const UCHAR *Buf, ULONG Len);

static VOID MojitoSupportPenCmd(MOJITO_DEV *d, UCHAR arg)
{
    UCHAR buf[3];
    UCHAR status[2];
    ULONG i;
    NvtSetPage(d, NVT_EVENT_BUF | NVT_EVENT_HOST_CMD);
    for (i = 0; i < 8; i++) {
        buf[0] = NVT_EVENT_HOST_CMD;
        buf[1] = NVT_HOST_PEN_ENABLE;
        buf[2] = arg;
        NvtWriteBuf(d, buf, sizeof(buf));
        NvtStallMs(20);
        status[0] = 0xFF;
        status[1] = 0xFF;
        NvtReadAddr(d, NVT_EVENT_BUF | NVT_EVENT_HOST_CMD, status, 2);
        if (status[0] == 0x00) {
            d->PenCmdAck = (0x100UL | arg) << 16 | i;
            SavePenInfo(d);
            return;
        }
    }
    d->PenCmdAck = 0xEEUL;
    SavePenInfo(d);
}

static NTSTATUS MojitoPenScanCmd(MOJITO_DEV *d, UCHAR sub)
{
    UCHAR buf[3];
    UCHAR status[2];
    ULONG i;

    NvtSetPage(d, NVT_EVENT_BUF);
    for (i = 0; i < 8; i++) {
        buf[0] = NVT_EVENT_HOST_CMD;
        buf[1] = NVT_CMD_EXT;
        buf[2] = sub;
        NvtWriteBuf(d, buf, sizeof(buf));
        NvtStallMs(20);
        status[0] = 0xFF;
        status[1] = 0xFF;
        NvtReadAddr(d, NVT_EVENT_BUF | NVT_EVENT_HOST_CMD, status, 2);
        if (status[0] == 0x00) {
            d->PenScanStatus = 0x100UL | i;
            return STATUS_SUCCESS;
        }
    }
    d->PenScanStatus = 0xEEUL;
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS MojitoPenScanOn(MOJITO_DEV *d)
{
    return MojitoPenScanCmd(d, NVT_EXT_PEN_SCAN_ON);
}

static NTSTATUS MojitoPenScanOff(MOJITO_DEV *d)
{
    return MojitoPenScanCmd(d, NVT_EXT_PEN_SCAN_OFF);
}

static VOID MojitoPenEnable(MOJITO_DEV *d)
{
    UCHAR buf[3];
    UCHAR status[2];
    ULONG i;

    NvtStallMs(35);
    NvtSetPage(d, NVT_EVENT_BUF | NVT_EVENT_HOST_CMD);
    for (i = 0; i < 8; i++) {
        buf[0] = NVT_EVENT_HOST_CMD;
        buf[1] = NVT_HOST_PEN_ENABLE;
        buf[2] = 0x01;
        NvtWriteBuf(d, buf, sizeof(buf));
        NvtStallMs(20);
        status[0] = 0xFF;
        status[1] = 0xFF;
        NvtReadAddr(d, NVT_EVENT_BUF | NVT_EVENT_HOST_CMD, status, 2);
        if (status[0] == 0x00) {
            d->PenEnableStatus = 0x100UL | i;
            return;
        }
    }
    d->PenEnableStatus = 0xEEUL;
}

static VOID MojitoPenArmSequence(MOJITO_DEV *d)
{
    /* Normalize the pen state machine first (same off->on path that works
       after a dock cycle), then enable and send the scan command twice.
       The first enable after a fresh touch-worker start otherwise reports
       success but does not produce pen frames until a later re-arm. */
    (void)MojitoPenScanOff(d);
    MojitoSupportPenCmd(d, 0x00);
    NvtSetPage(d, NVT_EVENT_BUF);
    MojitoPenEnable(d);
    if (d->PenEnableStatus != 0xEEUL) {
        NvtStallMs(200);
        NvtSetPage(d, NVT_EVENT_BUF);
        (void)MojitoPenScanOn(d);
        NvtStallMs(200);
        NvtSetPage(d, NVT_EVENT_BUF);
        (void)MojitoPenScanOn(d);
    } else {
        NvtSetPage(d, NVT_EVENT_BUF);
    }
}

static VOID NvtStallMs(ULONG Ms)
{
    LARGE_INTEGER interval;
    interval.QuadPart = -((LONGLONG)Ms * 10000LL);
    KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

static ULONG NvtWord(const UCHAR *P)
{
    return (ULONG)P[0] | ((ULONG)P[1] << 8) |
           ((ULONG)P[2] << 16) | ((ULONG)P[3] << 24);
}

static NTSTATUS NvtParseImage(const UCHAR *D, ULONG Bytes, NVT_IMAGE *Image)
{
    ULONG S, Ver, End, InfoEnd, Pos, Info, Cascade, Overlay, Count, CascEnd;
    ULONG L, At;
    BOOLEAN FoundHeader = FALSE;
    NVT_PARTITION *P;

    if (!D || !Image || Bytes < 0x30 || Bytes > 0x1000000UL) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(Image, sizeof(*Image));
    for (S = Bytes / 4096; S > 0 && !Image->NeedWriteSize; --S) {
        const UCHAR *E = D + S * 4096 - 3;
        if ((E[0] == 'N' && E[1] == 'V' && E[2] == 'T') ||
            (E[0] == 'M' && E[1] == 'O' && E[2] == 'D')) {
            Image->NeedWriteSize = S * 4096;
        }
    }
    if (!Image->NeedWriteSize) {
        return STATUS_DATA_ERROR;
    }
    Ver = Image->NeedWriteSize - 4096;
    if ((UCHAR)(D[Ver] + D[Ver + 1]) != 0xFF) {
        return STATUS_DATA_ERROR;
    }
    Image->FwVer = D[Ver];
    End = NvtWord(D);
    if (End < 0x30 || End > Bytes) {
        return STATUS_DATA_ERROR;
    }
    Image->Cascade2ndHeader = (D[0x20] & 0x02) != 0;
    InfoEnd = End;
    if (End >= 0x31) {
        for (Pos = 0x40; Pos < InfoEnd; Pos += 0x10) {
            if (NvtWord(D + Pos - 0x10 + 4) != 0 &&
                NvtWord(D + Pos - 0x10 + 8) == 0) {
                InfoEnd = Pos;
                break;
            }
        }
    }
    Info = (InfoEnd < 0x31) ? 0 : ((InfoEnd - 0x31) >> 4) + 1;
    Cascade = Image->Cascade2ndHeader ? 1U : 0U;
    Overlay = (D[0x28] & 0x10) ? (ULONG)(D[0x28] & 0x0F) : 0;
    Count = 2 + Info + Cascade + Overlay;
    if (Count > NVT_MAX_PARTITIONS) {
        return STATUS_NOT_SUPPORTED;
    }
    CascEnd = InfoEnd << Cascade;
    for (L = 0; L < Count; ++L) {
        P = &Image->Part[L];
        if (L < 2) {
            P->BinAddr = NvtWord(D + L * 12);
            P->SramAddr = NvtWord(D + 4 + L * 12);
            P->Size = NvtWord(D + 8 + L * 12);
            P->Crc = NvtWord(D + 0x18 + L * 4);
        } else if (L < 2 + Info + Cascade) {
            if (!FoundHeader) {
                At = 0x30 + 0x10 * (L - 2);
            } else {
                At = CascEnd - 0x10;
            }
            if ((ULONGLONG)At + 16 > Bytes) {
                return STATUS_DATA_ERROR;
            }
            P->SramAddr = NvtWord(D + At);
            P->Size = NvtWord(D + At + 4);
            P->BinAddr = NvtWord(D + At + 8);
            P->Crc = NvtWord(D + At + 12);
            if (P->BinAddr < CascEnd && P->Size) {
                FoundHeader = TRUE;
            }
        } else {
            At = Image->Part[1].BinAddr +
                 0x10 * (L - 2 - Info - Cascade);
            if ((ULONGLONG)At + 16 > Bytes) {
                return STATUS_DATA_ERROR;
            }
            P->SramAddr = NvtWord(D + At);
            P->Size = NvtWord(D + At + 4);
            P->BinAddr = NvtWord(D + At + 8);
            P->Crc = NvtWord(D + At + 12);
        }
        if ((ULONGLONG)P->BinAddr + (ULONGLONG)P->Size + 1 > Bytes ||
            (ULONGLONG)P->SramAddr + (ULONGLONG)P->Size + 1 > 0x1000000ULL) {
            return STATUS_DATA_ERROR;
        }
    }
    Image->Count = Count;
    return STATUS_SUCCESS;
}

static VOID NvtMemoryMap(NVT_MAP *M)
{
    M->TxAutoCopyEn = 0x1FC825UL;
    M->BootRdy = 0x1FB50DUL;
    M->IlmDes = 0x1FCC30UL;
    M->IlmLength = 0x1FCC34UL;
    M->GIlmChecksum = 0x1FCC38UL;
    M->DlmDes = 0x1FCC40UL;
    M->DlmLength = 0x1FCC44UL;
    M->GDlmChecksum = 0x1FCC48UL;
    M->EventBuf = 0x130900UL;
    M->PollInfo = 0;
}

static VOID NvtWriteBuf(MOJITO_DEV *d, const UCHAR *Buf, ULONG Len)
{
    if (Len == 0 || Len > sizeof(g_fwBuf)) {
        return;
    }
    RtlCopyMemory(g_fwBuf, Buf, Len);
    g_fwBuf[0] |= 0x80;
    BbXfer(d, g_fwBuf, NULL, Len);
}

static VOID NvtWriteAddr(MOJITO_DEV *d, ULONG Addr, UCHAR Data)
{
    UCHAR b[2];
    NvtSetPage(d, Addr);
    b[0] = (UCHAR)(Addr & 0x7F);
    b[1] = Data;
    NvtWriteBuf(d, b, 2);
}

static VOID NvtWriteBank(MOJITO_DEV *d, ULONG DesAddr, ULONG Sram,
                         ULONG LenAddr, ULONG Size, ULONG CrcAddr, ULONG Crc)
{
    UCHAR b[5];
    NvtSetPage(d, DesAddr);
    b[0] = (UCHAR)(DesAddr & 0x7F);
    b[1] = (UCHAR)Sram;
    b[2] = (UCHAR)(Sram >> 8);
    b[3] = (UCHAR)(Sram >> 16);
    NvtWriteBuf(d, b, 4);
    NvtSetPage(d, LenAddr);
    b[0] = (UCHAR)(LenAddr & 0x7F);
    b[1] = (UCHAR)Size;
    b[2] = (UCHAR)(Size >> 8);
    b[3] = (UCHAR)(Size >> 16);
    NvtWriteBuf(d, b, 4);
    NvtSetPage(d, CrcAddr);
    b[0] = (UCHAR)(CrcAddr & 0x7F);
    b[1] = (UCHAR)Crc;
    b[2] = (UCHAR)(Crc >> 8);
    b[3] = (UCHAR)(Crc >> 16);
    b[4] = (UCHAR)(Crc >> 24);
    NvtWriteBuf(d, b, 5);
}

static VOID NvtWriteBlock(MOJITO_DEV *d, ULONG Addr,
                          const UCHAR *Data, ULONG Len)
{
    if (Len == 0 || Len + 1 > sizeof(g_fwBuf)) {
        return;
    }
    NvtSetPage(d, Addr);
    g_fwBuf[0] = (UCHAR)(Addr & 0x7F) | 0x80;
    RtlCopyMemory(g_fwBuf + 1, Data, Len);
    BbXfer(d, g_fwBuf, NULL, Len + 1);
}

static VOID NvtPhase3Recover(MOJITO_DEV *d)
{
    UCHAR value = 0;
    ULONG I;
    for (I = 0; I < 5; ++I) {
        NvtWriteAddr(d, 0x1FB43EUL, 0xAA);
        NvtWriteAddr(d, 0x1FB43EUL, 0xAA);
        NvtStallMs(1);
        NvtWriteAddr(d, 0x1FB535UL, 0xA5);
        NvtReadAddr(d, 0x1FB535UL, &value, 1);
        if (value == 0xA5) {
            break;
        }
    }
    value = 0;
    NvtReadAddr(d, 0x3F035UL, &value, 1);
    if (value == 0xA5) {
        NvtWriteAddr(d, 0x3F035UL, 0);
    }
}

static void MojitoResetPulse(MOJITO_DEV *d)
{
    ULONG base = d->OrigCfg[PIN_RESET] & ~0x3FFUL;
    Wr32(d->Pin[PIN_RESET], TLMM_CFG, base | 0x200UL);
    Wr32(d->Pin[PIN_RESET], TLMM_IN_OUT, 2U);
    KeMemoryBarrier();
    NvtStallMs(10);
    Wr32(d->Pin[PIN_RESET], TLMM_IN_OUT, 0U);
    KeMemoryBarrier();
    NvtStallMs(60);
}

static NTSTATUS NvtDownloadAttempt(MOJITO_DEV *d, const NVT_IMAGE *Image,
                                   const NVT_MAP *Map, BOOLEAN EngReset,
                                   ULONG *ResetStateOut)
{
    UCHAR value = 0;
    UCHAR state = 0;
    /* TB522FU variant: reset_clear_len=7, crc_enable_len=3 */
    UCHAR clear[7] = { 0x60, 0x00 };
    UCHAR crc[3] = { 0x50, 0xAE };
    ULONG P, O, Total, Len, I;

    if (EngReset) {
        NvtWriteAddr(d, MOJITO_ENG_RST_ADDR, 0x5A);
        NvtStallMs(10);
    }
    NvtWriteAddr(d, 0x1FB43EUL, 0x69);
    NvtStallMs(5);
    NvtWriteBank(d, Map->IlmDes, Image->Part[0].SramAddr, Map->IlmLength,
                 Image->Part[0].Size, Map->GIlmChecksum, Image->Part[0].Crc);
    NvtWriteBank(d, Map->DlmDes, Image->Part[1].SramAddr, Map->DlmLength,
                 Image->Part[1].Size, Map->GDlmChecksum, Image->Part[1].Crc);
    if (Image->Cascade2ndHeader) {
        NvtWriteAddr(d, Map->TxAutoCopyEn, 0x56);
        NvtReadAddr(d, Map->TxAutoCopyEn, &value, 1);
    }
    for (P = 0; P < Image->Count; ++P) {
        if (Image->Part[P].Size == 0) {
            continue;
        }
        Total = Image->Part[P].Size + 1;
        for (O = 0; O < Total; O += 1024) {
            Len = Total - O;
            if (Len > 1024) {
                Len = 1024;
            }
            NvtWriteBlock(d, Image->Part[P].SramAddr + O,
                          g_mojito_touch_fw + Image->Part[P].BinAddr + O,
                          Len);
        }
    }
    if (Image->Cascade2ndHeader) {
        value = 0xFF;
        for (I = 0; I < 200; ++I) {
            NvtReadAddr(d, Map->TxAutoCopyEn, &value, 1);
            if (value == 0) {
                break;
            }
            NvtStallMs(1);
        }
        if (value != 0) {
            return STATUS_IO_TIMEOUT;
        }
    }
    NvtSetPage(d, Map->EventBuf);
    NvtWriteBuf(d, clear, sizeof(clear));
    NvtWriteBuf(d, crc, sizeof(crc));
    NvtWriteAddr(d, Map->BootRdy, 1);
    NvtStallMs(5);
    for (I = 0; I < 10; ++I) {
        NvtStallMs(10);
        NvtReadAddr(d, Map->EventBuf + 0x60, &state, 1);
        if (state >= 0xA0 && state <= 0xAF) {
            *ResetStateOut = state;
            return STATUS_SUCCESS;
        }
    }
    *ResetStateOut = state;
    return STATUS_DEVICE_CONFIGURATION_ERROR;
}

static NTSTATUS MojitoDownloadFirmware(MOJITO_DEV *d)
{
    NVT_IMAGE Image;
    NVT_MAP Map;
    NTSTATUS st;
    ULONG attempt;
    ULONG state = 0;

    st = NvtParseImage(g_mojito_touch_fw, g_mojito_touch_fw_size, &Image);
    if (!NT_SUCCESS(st)) {
        d->FwDownloadStatus = (ULONG)st;
        d->FwDownloadAttempts = 0;
        return st;
    }
    NvtMemoryMap(&Map);
    d->FwVer = Image.FwVer;
    for (attempt = 0; attempt < 3; ++attempt) {
        d->FwDownloadAttempts = attempt + 1;
        st = NvtDownloadAttempt(d, &Image, &Map, attempt != 1, &state);
        if (NT_SUCCESS(st)) {
            break;
        }
        NvtPhase3Recover(d);
    }
    d->FwDownloadStatus = (ULONG)st;
    d->FwResetState = state;
    RegWriteDword(L"FwDownloadStatus", d->FwDownloadStatus);
    RegWriteDword(L"FwDownloadAttempts", d->FwDownloadAttempts);
    RegWriteDword(L"FwVer", d->FwVer);
    RegWriteDword(L"FwResetState", state);
    return st;
}

static NTSTATUS ReadFrame(MOJITO_DEV *d, UCHAR *PointData)
{
    /* TB522FU variant (stock nvt_36xxx.ko): report_len = 109, i.e. total
       110 SPI bytes (read command + dummy + 108 data bytes).  Page is
       selected once as EVENT_BUF before the poll loop (Linux/vendor IRQ
       handler also reads without re-issuing set-page on every frame). */
    static UCHAR tx[110];
    static UCHAR rx[110];

    RtlZeroMemory(tx, sizeof(tx));
    tx[0] = 0x00;
    BbXfer(d, tx, rx, sizeof(tx));
    // CTP_SPI_READ(109): point_data[1..108] = rx[2..109]
    RtlZeroMemory(PointData, 121);
    RtlCopyMemory(PointData + 1, rx + 2, sizeof(rx) - 2);
    return STATUS_SUCCESS;
}

static BOOLEAN FrameChecksumOk(const UCHAR *PointData)
{
    ULONG sum = 0;
    ULONG i;
    // point_data[1..64] is the 64-byte touch payload; [65] is checksum
    for (i = 1; i <= 64; i++) {
        sum += PointData[i];
    }
    return (UCHAR)(sum + PointData[65]) == 0;
}

static ULONG ParseContacts(MOJITO_DEV *d, const UCHAR *PointData,
                           MOJITO_CONTACT *Out)
{
    ULONG i, count = 0;

    for (i = 0; i < MOJITO_MAX_CONTACTS; i++) {
        ULONG pos = 1 + 6 * i;
        UCHAR id = (UCHAR)(PointData[pos] >> 3);
        UCHAR act = (UCHAR)(PointData[pos] & 7);
        ULONG rawX, rawY, inputW;
        ULONG x, y, w;

        if (id == 0 || id > MOJITO_MAX_CONTACTS) {
            continue;
        }
        if (act != 1 && act != 2) {
            continue;
        }

        if (d->Format16) {
            rawX = ((ULONG)PointData[pos + 1] << 8) | PointData[pos + 2];
            rawY = ((ULONG)PointData[pos + 3] << 8) | PointData[pos + 4];
            inputW = PointData[pos + 5];
            if (rawX >= MOJITO_RAW_X_MAX * NVT_COORD_SCALE ||
                rawY >= MOJITO_RAW_Y_MAX * NVT_COORD_SCALE) {
                continue;
            }
            rawX /= NVT_COORD_SCALE;
            rawY /= NVT_COORD_SCALE;
        } else {
            rawX = ((ULONG)PointData[pos + 1] << 4) |
                   (PointData[pos + 3] >> 4);
            rawY = ((ULONG)PointData[pos + 2] << 4) |
                   (PointData[pos + 3] & 0x0F);
            inputW = PointData[pos + 4];
            if (rawX >= MOJITO_RAW_X_MAX || rawY >= MOJITO_RAW_Y_MAX) {
                continue;
            }
        }

        // Native raw axes: X 0..2559 (portrait short axis), Y 0..3839.
        // The Linux/UEFI mapping is swapped and X inverted for the landscape
        // display: display X = rawY, display Y = 2559 - rawX.
        x = rawY;
        y = (MOJITO_DISP_H - 1) - rawX;
        if (x >= MOJITO_DISP_W) {
            x = MOJITO_DISP_W - 1;
        }
        if (y >= MOJITO_DISP_H) {
            y = MOJITO_DISP_H - 1;
        }
        w = inputW ? inputW : 1;
        if (w > 255) {
            w = 255;
        }

        Out[count].Id = (UCHAR)(id - 1);
        Out[count].X = (USHORT)x;
        Out[count].Y = (USHORT)y;
        Out[count].W = (USHORT)w;
        count++;
    }
    return count;
}

// ---- VHF HID descriptor --------------------------------------------------

#define REPORT_ID_TOUCH      1
#define REPORT_ID_MAX_COUNT  2
#define REPORT_ID_THQA       3
#define REPORT_ID_PEN        4
#define MAX_CONTACTS         10

#define FINGER_BLOCK_DEF \
    0x09, 0x22,             /* Usage (Finger) */ \
    0xA1, 0x02,             /* Collection (Logical) */ \
    0x05, 0x0D,             /*   Usage Page (Digitizers) */ \
    0x09, 0x42,             /*   Usage (Tip Switch) */ \
    0x15, 0x00,             /*   Logical Minimum (0) */ \
    0x25, 0x01,             /*   Logical Maximum (1) */ \
    0x75, 0x01,             /*   Report Size (1) */ \
    0x95, 0x01,             /*   Report Count (1) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x95, 0x07,             /*   Report Count (7) - padding */ \
    0x81, 0x03,             /*   Input (Const,Var,Abs) */ \
    0x09, 0x51,             /*   Usage (Contact Identifier) */ \
    0x26, 0xFF, 0x00,       /*   Logical Maximum (255) */ \
    0x75, 0x08,             /*   Report Size (8) */ \
    0x95, 0x01,             /*   Report Count (1) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x05, 0x01,             /*   Usage Page (Generic Desktop) */ \
    0x09, 0x30,             /*   Usage (X) */ \
    0x26, 0xFF, 0x0E,       /*   Logical Maximum (3839) */ \
    0x35, 0x00,             /*   Physical Minimum (0) */ \
    0x46, 0xFF, 0x0E,       /*   Physical Maximum (3839) */ \
    0x55, 0x00,             /*   Unit Exponent (0) */ \
    0x65, 0x00,             /*   Unit (None) */ \
    0x75, 0x10,             /*   Report Size (16) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x09, 0x31,             /*   Usage (Y) */ \
    0x26, 0xFF, 0x09,       /*   Logical Maximum (2559) */ \
    0x46, 0xFF, 0x09,       /*   Physical Maximum (2559) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x05, 0x0D,             /*   Usage Page (Digitizers) */ \
    0x09, 0x48,             /*   Usage (Width) */ \
    0x26, 0xFF, 0x00,       /*   Logical Maximum (255) */ \
    0x45, 0x00,             /*   Physical Maximum (0) */ \
    0x65, 0x00,             /*   Unit (None) */ \
    0x55, 0x00,             /*   Unit Exponent (0) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0xC0                    /* End Collection */

static UCHAR gTouchReportDesc[] = {
    0x05, 0x0D,             // Usage Page (Digitizers)
    0x09, 0x04,             // Usage (Touch Screen)
    0xA1, 0x01,             // Collection (Application)
    0x85, REPORT_ID_TOUCH,  //   Report ID (1)
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    0x05, 0x0D,             //   Usage Page (Digitizers)
    0x09, 0x56,             //   Usage (Scan Time)
    0x55, 0x0C,             //   Unit Exponent (-4)
    0x66, 0x01, 0x10,       //   Unit (Seconds)
    0x15, 0x00,             //   Logical Minimum (0)
    0x27, 0xFF, 0xFF, 0x00, 0x00, // Logical Maximum (65535)
    0x75, 0x10,             //   Report Size (16)
    0x95, 0x01,             //   Report Count (1)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x09, 0x54,             //   Usage (Contact Count)
    0x25, MAX_CONTACTS,     //   Logical Maximum (10)
    0x75, 0x08,             //   Report Size (8)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x85, REPORT_ID_MAX_COUNT, // Report ID (2)
    0x09, 0x55,             //   Usage (Contact Count Maximum)
    0x25, MAX_CONTACTS,
    0x75, 0x08,
    0x95, 0x01,
    0xB1, 0x02,             //   Feature (Data,Var,Abs)
    0x85, REPORT_ID_THQA,   // Report ID (3)
    0x06, 0x00, 0xFF,       //   Usage Page (Vendor Defined 0xFF00)
    0x09, 0xC5,             //   Usage (0xC5)
    0x15, 0x00,
    0x26, 0xFF, 0x00,
    0x75, 0x08,
    0x96, 0x00, 0x01,       //   Report Count (256)
    0xB1, 0x02,             //   Feature (Data,Var,Abs)
    0xC0,                   // End Collection (Touch Screen)
    0x05, 0x0D,             // Usage Page (Digitizers)
    0x09, 0x02,             // Usage (Pen)
    0xA1, 0x01,             // Collection (Application)
    0x85, REPORT_ID_PEN,    //   Report ID (4)
    0x09, 0x42,             //   Usage (Tip Switch)
    0x15, 0x00,             //   Logical Minimum (0)
    0x25, 0x01,             //   Logical Maximum (1)
    0x75, 0x01,             //   Report Size (1)
    0x95, 0x01,             //   Report Count (1)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x09, 0x32,             //   Usage (In Range)
    0x95, 0x01,
    0x81, 0x02,
    0x09, 0x44,             //   Usage (Barrel Switch)
    0x95, 0x01,
    0x81, 0x02,
    0x09, 0x5A,             //   Usage (Secondary Barrel Switch)
    0x95, 0x01,
    0x81, 0x02,
    0x09, 0x3C,             //   Usage (Invert / eraser)
    0x95, 0x01,
    0x81, 0x02,
    0x95, 0x03,             //   Report Count (3) - padding
    0x81, 0x03,             //   Input (Const,Var,Abs)
    0x05, 0x01,             //   Usage Page (Generic Desktop)
    0x09, 0x30,             //   Usage (X)
    0x26, 0xFF, 0x0E,       //   Logical Maximum (3839)
    0x75, 0x10,             //   Report Size (16)
    0x95, 0x01,             //   Report Count (1)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x09, 0x31,             //   Usage (Y)
    0x26, 0xFF, 0x09,       //   Logical Maximum (2559)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x05, 0x0D,             //   Usage Page (Digitizers)
    0x09, 0x30,             //   Usage (Tip Pressure)
    0x26, 0xFF, 0x0F,       //   Logical Maximum (4095)
    0x75, 0x10,             //   Report Size (16)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x09, 0x3D,             //   Usage (X Tilt)
    0x15, 0xC4,             //   Logical Minimum (-60)
    0x25, 0x3C,             //   Logical Maximum (60)
    0x75, 0x08,             //   Report Size (8)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x09, 0x3E,             //   Usage (Y Tilt)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0xC0                    // End Collection (Pen)
};

#pragma pack(push, 1)
typedef struct _HID_TOUCH_SLOT {
    UCHAR  TipSwitch;
    UCHAR  ContactId;
    USHORT X;
    USHORT Y;
    USHORT Width;
} HID_TOUCH_SLOT;

typedef struct _HID_TOUCH_REPORT {
    UCHAR ReportId;
    HID_TOUCH_SLOT Slots[MAX_CONTACTS];
    USHORT ScanTime;
    UCHAR ContactCount;
} HID_TOUCH_REPORT;
#pragma pack(pop)

C_ASSERT(sizeof(HID_TOUCH_REPORT) == 84);

#pragma pack(push, 1)
typedef struct _HID_PEN_REPORT {
    UCHAR ReportId;
    UCHAR Flags;
    USHORT X;
    USHORT Y;
    USHORT Pressure;
    signed char TiltX;
    signed char TiltY;
} HID_PEN_REPORT;
#pragma pack(pop)

C_ASSERT(sizeof(HID_PEN_REPORT) == 10);

static VOID EvtVhfGetFeature(
    PVOID VhfClientContext,
    VHFOPERATIONHANDLE VhfOperationHandle,
    PVOID VhfOperationContext,
    PHID_XFER_PACKET HidTransferPacket)
{
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    UNREFERENCED_PARAMETER(VhfClientContext);
    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (HidTransferPacket->reportId == REPORT_ID_MAX_COUNT &&
        HidTransferPacket->reportBufferLen >= 2) {
        HidTransferPacket->reportBuffer[0] = REPORT_ID_MAX_COUNT;
        HidTransferPacket->reportBuffer[1] = MAX_CONTACTS;
        status = STATUS_SUCCESS;
    } else if (HidTransferPacket->reportId == REPORT_ID_THQA &&
               HidTransferPacket->reportBufferLen >= 257) {
        static const UCHAR thqaHead[12] = {
            0xFC, 0x28, 0xFE, 0x84, 0x40, 0xCB, 0x9A, 0x87, 0x0D, 0xBE, 0x57, 0x3C
        };
        RtlZeroMemory(HidTransferPacket->reportBuffer,
                      HidTransferPacket->reportBufferLen);
        HidTransferPacket->reportBuffer[0] = REPORT_ID_THQA;
        RtlCopyMemory(HidTransferPacket->reportBuffer + 1,
                      thqaHead, sizeof(thqaHead));
        status = STATUS_SUCCESS;
    }
    VhfAsyncOperationComplete(VhfOperationHandle, status);
}

static NTSTATUS MojitoVhfCreate(MOJITO_DEV *d)
{
    VHF_CONFIG cfg;
    static UCHAR reportDesc[sizeof(gTouchReportDesc)];
    NTSTATUS st;

    RtlCopyMemory(reportDesc, gTouchReportDesc, sizeof(gTouchReportDesc));
    VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(d->Device),
                    sizeof(reportDesc), reportDesc);
    cfg.VhfClientContext = d;
    cfg.VendorID = 0x3653;
    cfg.ProductID = 0x5365;
    cfg.VersionNumber = 0x0001;
    cfg.EvtVhfAsyncOperationGetFeature = EvtVhfGetFeature;

    st = VhfCreate(&cfg, &d->Vhf);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    st = VhfStart(d->Vhf);
    if (!NT_SUCCESS(st)) {
        VhfDelete(d->Vhf, TRUE);
        d->Vhf = NULL;
        return st;
    }
    d->VhfStarted = TRUE;
    return STATUS_SUCCESS;
}

static VOID MojitoVhfDelete(MOJITO_DEV *d)
{
    if (d->Vhf) {
        VhfDelete(d->Vhf, TRUE);
        d->Vhf = NULL;
        d->VhfStarted = FALSE;
    }
}

static NTSTATUS MojitoVhfSubmit(MOJITO_DEV *d,
                                const MOJITO_CONTACT *Contacts, ULONG Count)
{
    HID_TOUCH_REPORT rep;
    HID_XFER_PACKET pkt;
    ULONG i, j, active = Count;
    ULONG out = 0;
    NTSTATUS st;

    if (!d->VhfStarted) {
        return STATUS_DEVICE_NOT_READY;
    }
    if (active > MAX_CONTACTS) {
        active = MAX_CONTACTS;
    }
    RtlZeroMemory(&rep, sizeof(rep));
    rep.ReportId = REPORT_ID_TOUCH;

    for (i = 0; i < active; i++) {
        rep.Slots[out].TipSwitch = 1;
        rep.Slots[out].ContactId = Contacts[i].Id;
        rep.Slots[out].X = Contacts[i].X;
        rep.Slots[out].Y = Contacts[i].Y;
        rep.Slots[out].Width = Contacts[i].W;
        out++;
    }
    // Explicitly release contacts that disappeared since the last report.
    for (i = 0; i < d->PrevCount && out < MAX_CONTACTS; i++) {
        BOOLEAN still = FALSE;
        for (j = 0; j < active; j++) {
            if (Contacts[j].Id == d->Prev[i].Id) {
                still = TRUE;
                break;
            }
        }
        if (!still) {
            rep.Slots[out].TipSwitch = 0;
            rep.Slots[out].ContactId = d->Prev[i].Id;
            rep.Slots[out].X = d->Prev[i].X;
            rep.Slots[out].Y = d->Prev[i].Y;
            rep.Slots[out].Width = 0;
            out++;
        }
    }
    if (out == 0) {
        return STATUS_SUCCESS;
    }

    {
        LARGE_INTEGER now, freq;
        now = KeQueryPerformanceCounter(&freq);
        if (d->ScanLastQpc.QuadPart != 0 && freq.QuadPart > 0) {
            ULONGLONG dt = (ULONGLONG)(now.QuadPart - d->ScanLastQpc.QuadPart);
            ULONGLONG units = (dt * 10000ULL) / (ULONGLONG)freq.QuadPart;
            if (units > 0xFFFFULL) {
                units = 0xFFFFULL;
            }
            d->ScanTime = (USHORT)(d->ScanTime + (USHORT)units);
        } else {
            d->ScanTime = 0;
        }
        d->ScanLastQpc = now;
    }
    rep.ScanTime = d->ScanTime;
    /* Windows requires Contact Count to cover every contact record in the
       frame, including the TipSwitch=0 records used for releases. */
    rep.ContactCount = (UCHAR)out;

    pkt.reportBuffer = (PUCHAR)&rep;
    pkt.reportBufferLen = sizeof(rep);
    pkt.reportId = REPORT_ID_TOUCH;
    st = VhfReadReportSubmit(d->Vhf, &pkt);
    if (NT_SUCCESS(st)) {
        d->VhfReports++;
        d->PrevCount = active;
        if (active > 0) {
            RtlCopyMemory(d->Prev, Contacts, active * sizeof(MOJITO_CONTACT));
        }
    }
    return st;
}

static NTSTATUS MojitoVhfSubmitPen(MOJITO_DEV *d, UCHAR Flags,
                                    USHORT X, USHORT Y, USHORT Pressure,
                                    signed char TiltX, signed char TiltY)
{
    HID_PEN_REPORT rep;
    HID_XFER_PACKET pkt;
    NTSTATUS st;

    if (!d->VhfStarted) {
        return STATUS_DEVICE_NOT_READY;
    }
    RtlZeroMemory(&rep, sizeof(rep));
    rep.ReportId = REPORT_ID_PEN;
    rep.Flags = Flags;
    rep.X = X;
    rep.Y = Y;
    rep.Pressure = Pressure;
    rep.TiltX = TiltX;
    rep.TiltY = TiltY;
    pkt.reportBuffer = (PUCHAR)&rep;
    pkt.reportBufferLen = sizeof(rep);
    pkt.reportId = REPORT_ID_PEN;
    st = VhfReadReportSubmit(d->Vhf, &pkt);
    if (NT_SUCCESS(st)) {
        d->PenReports++;
        if (Flags & 0x10) d->PenTailReports++;
        d->PenX = X;
        d->PenY = Y;
        d->PenPressure = Pressure;
        d->PenTiltX = TiltX;
        d->PenTiltY = TiltY;
        d->PenButtons = Flags & 0x0C;
    }
    return st;
}

// ---- hardware map / pin setup -------------------------------------------

static VOID UnmapAll(MOJITO_DEV *d)
{
    ULONG i;
    for (i = 0; i < 6; i++) {
        if (d->Pin[i]) {
            MmUnmapIoSpace((PVOID)d->Pin[i], 0x1000);
            d->Pin[i] = NULL;
        }
    }
    if (d->DbgFb) {
        MmUnmapIoSpace((PVOID)d->DbgFb, DBG_MAP_BYTES);
        d->DbgFb = NULL;
    }
    if (d->TickFb) {
        MmUnmapIoSpace((PVOID)d->TickFb, 0x1000);
        d->TickFb = NULL;
    }
}

static NTSTATUS MapAll(MOJITO_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    static const ULONG pins[6] = { 48, 49, 50, 51, 161, 162 };
    ULONG i, j;
    BOOLEAN crsUsed = FALSE;

    // No framebuffer access in the installed-Windows driver: Windows drives
    // the panel continuously, so the touch firmware scans on its own.  The
    // WinPE build used the UEFI GOP framebuffer for status markers/tick.
    for (i = 0; i < 6; i++) {
        pa.QuadPart = TLMM_PA(pins[i]);
        if (d->CrsCount) {
            BOOLEAN inCrs = FALSE;
            for (j = 0; j < d->CrsCount; j++) {
                ULONGLONG base = (ULONGLONG)d->CrsBase[j].QuadPart;
                ULONGLONG len = (ULONGLONG)d->CrsLen[j];
                if (pa.QuadPart >= base && pa.QuadPart + 0x1000ULL <= base + len) {
                    inCrs = TRUE;
                    break;
                }
            }
            if (!inCrs) {
                RegWriteDword(L"CrsMode", 2);
                UnmapAll(d);
                return STATUS_INVALID_ADDRESS;
            }
            crsUsed = TRUE;
        }
        d->Pin[i] = MmMapIoSpaceEx(pa, 0x1000,
                                   PAGE_READWRITE | PAGE_NOCACHE);
        if (!d->Pin[i]) {
            UnmapAll(d);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        d->OrigCfg[i] = Rd32(d->Pin[i], TLMM_CFG);
        d->OrigIo[i] = Rd32(d->Pin[i], TLMM_IN_OUT);
        d->OrigIntr[i] = Rd32(d->Pin[i], TLMM_INTR_CFG);
    }
    RegWriteDword(L"CrsMode", crsUsed ? 1 : 0);
    return STATUS_SUCCESS;
}

static VOID ConfigPins(MOJITO_DEV *d)
{
    ULONG base48 = d->OrigCfg[PIN_MISO] & ~0x3FFUL;
    ULONG base49 = d->OrigCfg[PIN_MOSI] & ~0x3FFUL;
    ULONG base50 = d->OrigCfg[PIN_CLK]  & ~0x3FFUL;
    ULONG base51 = d->OrigCfg[PIN_CS]   & ~0x3FFUL;
    ULONG baseIrq = d->OrigCfg[PIN_IRQ] & ~0x3FFUL;

    // Idle levels before enabling outputs.
    Wr32(d->Pin[PIN_CLK], TLMM_IN_OUT, 0);
    Wr32(d->Pin[PIN_MOSI], TLMM_IN_OUT, 0);
    Wr32(d->Pin[PIN_CS], TLMM_IN_OUT, 2);

    // MISO: GPIO input, drive 2, pull-down (stock pinctrl).
    Wr32(d->Pin[PIN_MISO], TLMM_CFG, base48 | 0x081UL);
    // MOSI: GPIO output, drive 2, pull-down, OE bit9.
    Wr32(d->Pin[PIN_MOSI], TLMM_CFG, base49 | 0x281UL);
    // CLK: GPIO output, drive 6, pull-down, OE bit9.
    Wr32(d->Pin[PIN_CLK], TLMM_CFG, base50 | 0x381UL);
    // CS: GPIO output, drive 4, pull-up, OE bit9.
    Wr32(d->Pin[PIN_CS], TLMM_CFG, base51 | 0x303UL);
    // IRQ: GPIO input, pull-up.
    Wr32(d->Pin[PIN_IRQ], TLMM_CFG, baseIrq | 0x03UL);
    Wr32(d->Pin[PIN_IRQ], TLMM_INTR_STATUS, 0);
    /* falling edge, raw status enabled, target APSS (3), enable */
    Wr32(d->Pin[PIN_IRQ], TLMM_INTR_CFG, 0x31BUL);

    Wr32(d->Pin[PIN_CS], TLMM_IN_OUT, 2);
    BbDelay();
}

static VOID RestorePins(MOJITO_DEV *d)
{
    ULONG i;
    static const ULONG order[6] = { PIN_CS, PIN_CLK, PIN_MOSI, PIN_MISO,
                                    PIN_IRQ, PIN_RESET };
    for (i = 0; i < 6; i++) {
        ULONG p = order[i];
        if (!d->Pin[p]) {
            continue;
        }
        Wr32(d->Pin[p], TLMM_CFG, d->OrigCfg[p]);
        Wr32(d->Pin[p], TLMM_IN_OUT, d->OrigIo[p]);
        Wr32(d->Pin[p], TLMM_INTR_CFG, d->OrigIntr[p]);
    }
}

// ---- worker --------------------------------------------------------------

static VOID MojitoWorker(PVOID Context)
{
    MOJITO_DEV *d = (MOJITO_DEV *)Context;
    UCHAR point[121];
    ULONG idleTicks = 0;
    ULONG zeroFrames = 0;
    ULONG wdtCount = 0;
    ULONG lastRecoverFrame = 0;
    ULONG wdtHoldTicks = 0;
    ULONG modeSeqTicks = 0;
    ULONG modeSeqPrev = 0;
    ULONG penDelayTicks = 0;
    ULONG penKeepTicks = 0;
    ULONG cmdTicks = 0;
    ULONG armTicks = 0;
    ULONG wantNow = 0, armNow = 0, modeNow = 0;
    BOOLEAN penDeferred = FALSE;
    BOOLEAN penPending = FALSE;


    RegWriteStr(L"Phase", L"worker-start");
    SharedWorkerStart(d, &wantNow, &armNow, &modeNow);
    modeSeqPrev = modeNow;
    d->PenFrames = 0;
    d->PenReports = 0;
    d->PenBattery = 0;
    d->PenAuxByte = 0;
    d->PenByte77 = 0;
    d->PenTouchInfo = 0;
    d->PenTouchLast = 0;
    d->PenTouchChanges = 0;
    d->PenTouchHist = 0;
    d->PenRaw2 = 0;
    d->PenRaw3 = 0;
    d->PenTailFrames = 0;
    d->PenTailReports = 0;
    d->PenOtherFmt = 0;
    d->PenOtherCount = 0;
    d->PenOtherRaw0 = 0;
    d->PenOtherRaw1 = 0;
    d->PenOtherRaw2 = 0;
    d->PenOtherRaw3 = 0;
    d->PenMacLo = 0;
    d->PenMacHi = 0;
    d->PenMacSeen = 0;
    d->LastPenCmd = 0;
    d->LastPenArm = armNow;
    d->PenArmAck = RegReadStatusDword(L"PenArmAck", 0);
    d->PenEnableStatus = 0;
    d->PenScanStatus = 0;
    d->PenDeferredDone = 0;
    RegWriteDword(L"PenEnableStatus", 0);
    RegWriteDword(L"PenScanStatus", 0);
    RegWriteDword(L"PenDeferredDone", 0);
    d->PenCmdAck = 0;
    d->PenIdValid = 0;
    d->PenIdType = 0;
    d->PenIdVid = 0;
    d->PenIdPid = 0;
    d->PenIdSn = 0;
    d->PenIdSeen = 0;
    RegWriteDword(L"PenFrames", 0);
    RegWriteDword(L"PenReports", 0);
    RegWriteDword(L"PenFormatByte", 0xFF);
    SavePenInfo(d);
    SharedSyncFromDev(d);

    if (!d->Pin[PIN_CS]) {
        RegWriteStr(L"Phase", L"map-missing");
        PsTerminateSystemThread(STATUS_DEVICE_NOT_READY);
        return;
    }
    /* Linux has no host-wired touch reset: GPIO161 is shared with the panel
       and toggling it here may wipe TDDI pen state.  Let the SPI bootloader
       reset (0x69) enter download mode instead. */
    MojitoDownloadFirmware(d);
    RegWriteDword(L"FwRecoveryCount", 0);

    // Determine the firmware report format from the FWINFO block.
    // Linux nvt_get_fw_info() stores the command byte at buf[0] and copies
    // register data to buf[1..], so its buf[13] is register offset 12 here;
    // offset 13 is the following byte (fw_type=0x01 on this firmware).
    {
        UCHAR info[16];
        RtlZeroMemory(info, sizeof(info));
        NvtReadAddr(d, NVT_EVENT_FWINFO, info, 14);
        d->FwFmtByte = info[12];
        d->FwByte13 = info[13];
        d->Format16 = (info[12] == 0xF1);
        RegWriteDword(L"FwFmtByte", d->FwFmtByte);
        RegWriteDword(L"FwByte13", d->FwByte13);
        RegWriteDword(L"Format16", d->Format16 ? 1 : 0);
    }
    /* Pen scanning stays off until the refresh helper actually switches the
       panel to native 120 Hz and requests PenWant=1 / PenArm (startup pen
       enable commands at 144 Hz leave the TDDI in a FD/FE WDT loop).  When
       starting at a non-pen timing, explicitly quiesce the pen engine once:
       the same off sequence after a 144 Hz dock cycle kept the firmware
       stable through long idle/touch runs. */
    if (!wantNow) {
        (void)MojitoPenScanOff(d);
        MojitoSupportPenCmd(d, 0x00);
        d->PenEnableStatus = 0;
        RegWriteDword(L"PenEnableStatus", 0);
        RegWriteDword(L"PenScanStatus", d->PenScanStatus);
        SharedSyncFromDev(d);
    }
    NvtSetPage(d, NVT_EVENT_BUF);
    Wr32(d->Pin[PIN_IRQ], TLMM_INTR_STATUS, 0);
    RegWriteDword(L"IrqEdges", 0);
    RegWriteDword(L"IrqLow", 0);

    for (;;) {
        LARGE_INTEGER wait;
        MOJITO_CONTACT contacts[MOJITO_MAX_CONTACTS];
        ULONG count;

        wait.QuadPart = -80000LL; // 8 ms
        if (KeWaitForSingleObject(&d->StopEvent, Executive, KernelMode,
                                  FALSE, &wait) == STATUS_SUCCESS) {
            break;
        }

        if ((++modeSeqTicks & 7) == 0) {
            ULONG seq;
            SharedAdoptLegacyMode();
            seq = SharedGetModeSeq();
            if (seq != modeSeqPrev) {
                /* Helper is switching the Windows display mode.  TDDI emits
                   transient FD/FE frames while the panel link is reset; do
                   not treat that burst as a firmware WDT. */
                modeSeqPrev = seq;
                wdtHoldTicks = 200;
                wdtCount = 0;
                lastRecoverFrame = d->FrameCount;
            }
            SharedMirrorModeSeq();
        }
        if (wdtHoldTicks > 0) wdtHoldTicks--;
        if ((++cmdTicks & 127) == 0) {
            ULONG cmd = RegReadStatusDword(L"PenCmd", 0);
            if (cmd != 0 && cmd != d->LastPenCmd) {
                d->LastPenCmd = cmd;
                if ((cmd & 0xFF) >= 1 && (cmd & 0xFF) <= 3)
                    MojitoSupportPenCmd(d, (UCHAR)(cmd & 0xFF));
            } else if (cmd == 0) {
                d->LastPenCmd = 0;
            }
        }
        if ((++armTicks & 15) == 0) {
            ULONG arm, want;
            SharedAdoptLegacyPen();
            SharedGetPen(&want, &arm);
            if (arm != d->LastPenArm) {
                d->LastPenArm = arm;
                if (arm != 0 && want) {
                    /* Host switched the display timing to 120 Hz: normalize
                       the pen state machine and re-arm it. */
                    MojitoPenArmSequence(d);
                    if (d->PenEnableStatus == 0xEEUL) {
                        penDeferred = FALSE;
                        penPending = TRUE;
                        penDelayTicks = 0;
                    } else {
                        penDeferred = TRUE;
                        penPending = FALSE;
                        penDelayTicks = 0;
                        penKeepTicks = 0;
                    }
                    d->PenDeferredDone = 1;
                    d->PenArmAck = arm;
                    RegWriteDword(L"PenDeferredDone", 1);
                    RegWriteDword(L"PenEnableStatus", d->PenEnableStatus);
                    RegWriteDword(L"PenScanStatus", d->PenScanStatus);
                    RegWriteDword(L"PenArmAck", arm);
                } else if (arm != 0) {
                    d->PenArmAck = arm;
                    RegWriteDword(L"PenArmAck", arm);
                }
            }
            if (!want) {
                if (penDeferred || penPending) {
                    /* Leaving 120 Hz: quiesce the pen engine so the TDDI does
                       not sit in pen mode at a non-native display timing. */
                    penDeferred = FALSE;
                    penPending = FALSE;
                    penDelayTicks = 0;
                    penKeepTicks = 0;
                    (void)MojitoPenScanOff(d);
                    MojitoSupportPenCmd(d, 0x00);
                    NvtSetPage(d, NVT_EVENT_BUF);
                    d->PenEnableStatus = 0;
                    RegWriteDword(L"PenEnableStatus", d->PenEnableStatus);
                    RegWriteDword(L"PenScanStatus", d->PenScanStatus);
                }
            } else if (penPending && ++penDelayTicks >= 250) {
                penPending = FALSE;
                MojitoPenArmSequence(d);
                if (d->PenEnableStatus == 0xEEUL) {
                    penDeferred = FALSE;
                    penPending = TRUE;
                    penDelayTicks = 0;
                } else {
                    penDeferred = TRUE;
                    penDelayTicks = 0;
                    penKeepTicks = 0;
                    d->PenDeferredDone = 1;
                    RegWriteDword(L"PenDeferredDone", 1);
                }
                RegWriteDword(L"PenEnableStatus", d->PenEnableStatus);
                RegWriteDword(L"PenScanStatus", d->PenScanStatus);
            } else if (penDeferred && ++penKeepTicks >= 375) {
                penKeepTicks = 0;
                (void)MojitoPenScanOn(d);
            }
            SharedMirrorPen();
            SharedSyncFromDev(d);
        }
        idleTicks++;
        if ((idleTicks & 63) == 0) {
            RedrawMarkers(d);
        }
        if (d->TickFb) {
            *(volatile ULONG *)(d->TickFb + d->TickFbOff) =
                (d->FrameCount & 1U) ? 0x00FFFFFFU : 0x00000000U;
            KeMemoryBarrier();
        }

        {
            ULONG irqSt = Rd32(d->Pin[PIN_IRQ], TLMM_INTR_STATUS);
            if (irqSt & 1U) {
                Wr32(d->Pin[PIN_IRQ], TLMM_INTR_STATUS, 0);
                d->IrqEdges++;
            } else {
                if (!PinIn(d, PIN_IRQ)) {
                    d->IrqLowSamples++;
                }
                continue;
            }
        }
        ReadFrame(d, point);
        d->LastFrame0 = (ULONG)point[1] | ((ULONG)point[2] << 8) |
                        ((ULONG)point[3] << 16) | ((ULONG)point[4] << 24);
        d->LastFrame1 = (ULONG)point[5] | ((ULONG)point[6] << 8) |
                        ((ULONG)point[7] << 16) | ((ULONG)point[8] << 24);
        d->LastFrame2 = (ULONG)point[9] | ((ULONG)point[10] << 8) |
                        ((ULONG)point[11] << 16) | ((ULONG)point[12] << 24);
        d->LastFrame3 = (ULONG)point[13] | ((ULONG)point[14] << 8) |
                        ((ULONG)point[15] << 16) | ((ULONG)point[16] << 24);
        if (!d->Markers[2]) {
            SetMarker(d, 2, 0x00FF8000); // orange: SPI transfer done
        }
        {
            BOOLEAN wdt = (point[1] == 0xFD || point[1] == 0xFE);
            ULONG wi;
            for (wi = 2; wi <= 6; wi++) {
                if (point[wi] != point[1]) {
                    wdt = FALSE;
                    break;
                }
            }
            if (wdt) {
                if (wdtHoldTicks > 0) wdtCount = 0;
                else wdtCount++;
            } else {
                wdtCount = 0;
            }
            if (wdt && wdtHoldTicks == 0 && wdtCount > 40 &&
                (lastRecoverFrame == 0 ||
                 (d->FrameCount - lastRecoverFrame) > 128)) {
                MOJITO_CONTACT none[1];
                lastRecoverFrame = d->FrameCount;
                wdtCount = 0;
                d->FwRecoveryCount++;
                RegWriteDword(L"FwRecoveryCount", d->FwRecoveryCount);
                if (d->PrevCount > 0 && d->VhfStarted) {
                    RtlZeroMemory(none, sizeof(none));
                    (void)MojitoVhfSubmit(d, none, 0);
                }
                MojitoDownloadFirmware(d);
                NvtSetPage(d, NVT_EVENT_BUF);
                Wr32(d->Pin[PIN_IRQ], TLMM_INTR_STATUS, 0);
                d->LatestCount = 0;
                zeroFrames = 0;
                penDeferred = FALSE;
                {
                    ULONG w, a;
                    SharedGetPen(&w, &a);
                    penPending = w ? TRUE : FALSE;
                }
                penDelayTicks = 0;
                penKeepTicks = 0;
                continue;
            }
        }
        {
            BOOLEAN anynz = FALSE;
            BOOLEAN active = FALSE;
            ULONG ri, si;
            for (ri = 0; ri < 16; ri++) {
                if (point[1 + ri] != 0) {
                    anynz = TRUE;
                }
            }
            if (anynz) {
                for (ri = 0; ri < 16; ri++) {
                    d->LastAny[ri] = point[1 + ri];
                }
                d->LastAnyValid = 1;
            }
            for (si = 0; si < MOJITO_MAX_CONTACTS; si++) {
                UCHAR b = point[1 + 6 * si];
                UCHAR id = (UCHAR)(b >> 3);
                UCHAR act = (UCHAR)(b & 7U);
                if (id >= 1 && id <= MOJITO_MAX_CONTACTS &&
                    (act == 1 || act == 2)) {
                    active = TRUE;
                    break;
                }
            }
            if (active) {
                for (ri = 0; ri < 16; ri++) {
                    d->LastRaw[ri] = point[1 + ri];
                }
                d->LastRawValid = 1;
            }
        }
        d->FrameCount++;
        if (FrameChecksumOk(point)) {
            d->FrameOk++;
            if (!d->Markers[3]) {
                SetMarker(d, 3, 0x0000FF00); // green: valid frame
                RegWriteStr(L"Phase", L"frames-valid");
            }
        } else {
            d->FrameBad++;
        }

        count = ParseContacts(d, point, contacts);
        if (count > 0) {
            ULONG si;
            ULONG sc = count;
            if (sc > MOJITO_MAX_CONTACTS) {
                sc = MOJITO_MAX_CONTACTS;
            }
            for (si = 0; si < sc; si++) {
                d->Latest[si].Id = contacts[si].Id;
                d->Latest[si].Reserved = 0;
                d->Latest[si].X = contacts[si].X;
                d->Latest[si].Y = contacts[si].Y;
                d->Latest[si].W = contacts[si].W;
            }
            KeMemoryBarrier();
            d->LatestCount = (LONG)sc;
            KeMemoryBarrier();
            zeroFrames = 0;
        } else {
            if (zeroFrames < 1000) {
                zeroFrames++;
            }
            if (zeroFrames >= 4 && d->LatestCount != 0) {
                KeMemoryBarrier();
                d->LatestCount = 0;
                KeMemoryBarrier();
            }
        }
        if (count > 0) {
            d->TouchFrames++;
            d->LastX = contacts[0].X;
            d->LastY = contacts[0].Y;
            if (!d->Markers[4]) {
                SetMarker(d, 4, 0x0000FFFF); // cyan: touch parsed
                RegWriteStr(L"Phase", L"touch-parsed");
            }
        }
        if (d->VhfStarted && (count > 0 || d->PrevCount > 0)) {
            if (NT_SUCCESS(MojitoVhfSubmit(d, contacts, count))) {
                if (!d->Markers[6] && count > 0) {
                    SetMarker(d, 6, 0x000000FF); // blue: VHF submit ok
                }
            }
        }

        /* Pen block: point_data[66..79], present when pen scanning is on. */
        {
            UCHAR fmt = point[66];
            d->PenFormatByte = fmt;
            if (fmt != 0xFF) {
                d->PenNonFF++;
                d->PenDbg0 = (ULONG)point[66] | ((ULONG)point[67] << 8) |
                             ((ULONG)point[68] << 16) | ((ULONG)point[69] << 24);
                d->PenDbg1 = (ULONG)point[70] | ((ULONG)point[71] << 8) |
                             ((ULONG)point[72] << 16) | ((ULONG)point[73] << 24);
            }
            if (fmt == 0x01 || fmt == 0x02) {
                BOOLEAN IsEraser = (fmt == 0x02);
                ULONG px = ((ULONG)point[67] << 8) | point[68];
                ULONG py = ((ULONG)point[69] << 8) | point[70];
                ULONG pres = ((ULONG)point[71] << 8) | point[72];
                signed char tx = (signed char)point[73];
                signed char ty = (signed char)point[74];
                ULONG dist = ((ULONG)point[75] << 8) | point[76];
                UCHAR btn1 = point[77] & 0x01;
                UCHAR btn2 = (point[77] >> 1) & 0x01;
                ULONG touchInfo = (ULONG)((point[77] >> 2) & 0x3F);
                ULONG dispX, dispY;
                UCHAR flags = 0;

                if (IsEraser) d->PenTailFrames++;
                else d->PenFrames++;
                d->PenRawX = px;
                d->PenRawY = py;
                d->PenDistance = dist;
                d->PenRaw2 = (ULONG)point[74] | ((ULONG)point[75] << 8) |
                             ((ULONG)point[76] << 16) | ((ULONG)point[77] << 24);
                d->PenRaw3 = (ULONG)point[78] | ((ULONG)point[79] << 8);
                d->PenByte77 = (ULONG)point[77];
                if (d->PenTouchInfo != touchInfo) {
                    d->PenTouchInfo = touchInfo;
                    if (touchInfo != 0) d->PenTouchLast = touchInfo;
                    d->PenTouchChanges++;
                    d->PenTouchHist = (d->PenTouchHist << 8) | touchInfo;
                    SavePenInfo(d);
                }
                if (d->PenButtons != (ULONG)(btn1 | (btn2 << 1))) {
                    d->PenButtons = (ULONG)(btn1 | (btn2 << 1));
                    SavePenInfo(d);
                }
                if (d->PenBattery != (ULONG)point[78]) {
                    d->PenBattery = (ULONG)point[78];
                    d->PenAuxByte = (ULONG)point[79];
                    SavePenInfo(d);
                }
                if (pres > NVT_PEN_PRESSURE_MAX) pres = NVT_PEN_PRESSURE_MAX;
                if (tx > 60) tx = 60;
                if (tx < -60) tx = -60;
                if (ty > 60) ty = 60;
                if (ty < -60) ty = -60;
                /* Pen coordinates use the same controller frame as touch on a
                   10x finer grid: swap X/Y and invert controller X. */
                if (py > NVT_PEN_Y_MAX_RAW) py = NVT_PEN_Y_MAX_RAW;
                if (px > NVT_PEN_X_MAX_RAW) px = NVT_PEN_X_MAX_RAW;
                dispX = py / NVT_PEN_COORD_SCALE;
                dispY = (NVT_PEN_X_MAX_RAW - px) / NVT_PEN_COORD_SCALE;
                if (dispX >= MOJITO_DISP_W) dispX = MOJITO_DISP_W - 1;
                if (dispY >= MOJITO_DISP_H) dispY = MOJITO_DISP_H - 1;
                if (pres > 0) flags |= 0x01;             /* Tip Switch */
                if (dist > 0 || pres > 0) flags |= 0x02; /* In Range */
                if (btn1) flags |= 0x04;                 /* Barrel Switch */
                if (btn2) flags |= 0x08;                 /* Secondary Barrel */
                if (IsEraser) flags |= 0x10;              /* Invert (tail eraser) */
                if (d->VhfStarted) {
                    (void)MojitoVhfSubmitPen(d, flags,
                                             (USHORT)dispX, (USHORT)dispY,
                                             (USHORT)pres, tx, ty);
                }
                d->PenWasActive = (flags != 0);
            } else if (fmt == 0xF0) {
                d->PenMacLo = (ULONG)point[67] | ((ULONG)point[68] << 8) |
                              ((ULONG)point[69] << 16) | ((ULONG)point[70] << 24);
                d->PenMacHi = (ULONG)point[71] | ((ULONG)point[72] << 8);
                d->PenMacSeen++;
                SavePenInfo(d);
            } else if (fmt == 0xF1) {
                /* Pen ID report: id[0..6] packed sn/vid/pid, checksum, type. */
                const UCHAR *id = &point[67];
                ULONG sn = (ULONG)id[0] | ((ULONG)id[1] << 8) |
                           ((ULONG)(id[2] & 0x3F) << 16);
                ULONG vid = (ULONG)((id[2] >> 6) | ((id[3] & 0x3F) << 2)) |
                            ((ULONG)((id[3] >> 6) | ((id[4] & 0x3F) << 2)) << 8);
                ULONG pid = (ULONG)((id[4] >> 6) | ((id[5] & 0x3F) << 2)) |
                            ((ULONG)((id[5] >> 6) | ((id[6] & 0x3F) << 2)) << 8);
                d->PenIdValid = 1;
                d->PenIdType = (ULONG)point[75];
                d->PenIdVid = vid;
                d->PenIdPid = pid;
                d->PenIdSn = sn;
                d->PenIdSeen++;
                SavePenInfo(d);
            } else if (fmt != 0xFF) {
                /* Unknown/OEM format (e.g. 0x02): keep raw 14-byte block. */
                d->PenOtherFmt = (ULONG)fmt;
                d->PenOtherCount++;
                d->PenOtherRaw0 = (ULONG)point[66] | ((ULONG)point[67] << 8) |
                                  ((ULONG)point[68] << 16) | ((ULONG)point[69] << 24);
                d->PenOtherRaw1 = (ULONG)point[70] | ((ULONG)point[71] << 8) |
                                  ((ULONG)point[72] << 16) | ((ULONG)point[73] << 24);
                d->PenOtherRaw2 = (ULONG)point[74] | ((ULONG)point[75] << 8) |
                                  ((ULONG)point[76] << 16) | ((ULONG)point[77] << 24);
                d->PenOtherRaw3 = (ULONG)point[78] | ((ULONG)point[79] << 8);
                SavePenInfo(d);
            } else if (fmt == 0xFF && d->PenWasActive) {
                if (d->VhfStarted) {
                    (void)MojitoVhfSubmitPen(d, 0,
                                             (USHORT)d->PenX, (USHORT)d->PenY,
                                             0, 0, 0);
                }
                d->PenWasActive = FALSE;
            }
        }

        if ((d->FrameCount & 31) == 0) {
            RegWriteDword(L"FrameCount", d->FrameCount);
            RegWriteDword(L"FrameOk", d->FrameOk);
            RegWriteDword(L"FrameBad", d->FrameBad);
            RegWriteDword(L"TouchFrames", d->TouchFrames);
            RegWriteDword(L"VhfReports", d->VhfReports);
            RegWriteDword(L"LastX", d->LastX);
            RegWriteDword(L"LastY", d->LastY);
            RegWriteDword(L"IrqLow", d->IrqLowSamples);
            RegWriteDword(L"IrqHigh", d->IrqHighSamples);
            RegWriteDword(L"IrqEdges", d->IrqEdges);
            RegWriteDword(L"HostReads", d->HostReads);
            RegWriteDword(L"LastF0", d->LastFrame0);
            RegWriteDword(L"LastF1", d->LastFrame1);
            RegWriteDword(L"LastF2", d->LastFrame2);
            RegWriteDword(L"LastF3", d->LastFrame3);
            RegWriteDword(L"PenScanStatus", d->PenScanStatus);
            RegWriteDword(L"PenEnableStatus", d->PenEnableStatus);
            RegWriteDword(L"PenDeferredDone", d->PenDeferredDone);
            RegWriteDword(L"PenFrames", d->PenFrames);
            RegWriteDword(L"PenReports", d->PenReports);
            RegWriteDword(L"PenNonFF", d->PenNonFF);
            RegWriteDword(L"PenDbg0", d->PenDbg0);
            RegWriteDword(L"PenDbg1", d->PenDbg1);
            RegWriteDword(L"PenFormatByte", d->PenFormatByte);
            RegWriteDword(L"PenRawX", d->PenRawX);
            RegWriteDword(L"PenRawY", d->PenRawY);
            RegWriteDword(L"PenX", d->PenX);
            RegWriteDword(L"PenY", d->PenY);
            RegWriteDword(L"PenPressure", d->PenPressure);
            RegWriteDword(L"PenDistance", d->PenDistance);
            RegWriteDword(L"PenButtons", d->PenButtons);
            RegWriteDword(L"PenTiltX", (ULONG)d->PenTiltX);
            RegWriteDword(L"PenTiltY", (ULONG)d->PenTiltY);
            SavePenInfo(d);
            SharedSyncFromDev(d);
        }
    }

    RegWriteStr(L"Phase", L"worker-exit");
}

// ---- KMDF PnP plumbing ---------------------------------------------------

static NTSTATUS MojitoPrepareHardware(WDFDEVICE Device,
                                      WDFCMRESLIST ResourcesRaw,
                                      WDFCMRESLIST ResourcesTranslated)
{
    MOJITO_DEV *d = MojitoGetDev(Device);
    ULONG i, n;
    UNREFERENCED_PARAMETER(ResourcesRaw);
    d->CrsCount = 0;
    n = WdfCmResourceListGetCount(ResourcesTranslated);
    for (i = 0; i < n && d->CrsCount < 4; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (r && r->Type == CmResourceTypeMemory) {
            d->CrsBase[d->CrsCount] = r->u.Memory.Start;
            d->CrsLen[d->CrsCount] = r->u.Memory.Length;
            d->CrsCount++;
        }
    }
    RegWriteDword(L"CrsCount", d->CrsCount);
    return STATUS_SUCCESS;
}

static NTSTATUS MojitoReleaseHardware(WDFDEVICE Device,
                                      WDFCMRESLIST ResourcesTranslated)
{
    MOJITO_DEV *d = MojitoGetDev(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    if (d->Pin[PIN_CS]) {
        RestorePins(d);
    }
    UnmapAll(d);
    return STATUS_SUCCESS;
}

static NTSTATUS MojitoD0Entry(WDFDEVICE Device,
                              WDF_POWER_DEVICE_STATE PreviousState)
{
    MOJITO_DEV *d = MojitoGetDev(Device);
    NTSTATUS st;
    HANDLE h;

    UNREFERENCED_PARAMETER(PreviousState);
    RegWriteStr(L"Phase", L"d0-entry");

    if (d->Thread) {
        return STATUS_SUCCESS;
    }
    if (!d->Pin[PIN_CS]) {
        st = MapAll(d);
        if (!NT_SUCCESS(st)) {
            RegWriteDword(L"MapStatus", (ULONG)st);
            RegWriteStr(L"Phase", L"map-failed");
            return st;
        }
        ConfigPins(d);
        SetMarker(d, 1, 0x00FFFF00); // yellow: TLMM mapped/configured
    }

    st = MojitoVhfCreate(d);
    RegWriteDword(L"VhfCreateStatus", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        /* PnP/Power retry path: leave no mapped TLMM/pins behind when the
           HID transport cannot be created. */
        if (d->Pin[PIN_CS]) RestorePins(d);
        UnmapAll(d);
        RegWriteStr(L"Phase", L"vhf-failed");
        return st;
    }
    SetMarker(d, 5, 0x00FF00FF); // magenta: VHF started

    KeClearEvent(&d->StopEvent);
    st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                              MojitoWorker, d);
    if (NT_SUCCESS(st)) {
        (void)ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType,
                                        KernelMode, (PVOID *)&d->Thread, NULL);
        ZwClose(h);
    } else {
        RegWriteDword(L"ThreadStatus", (ULONG)st);
        MojitoVhfDelete(d);
        if (d->Pin[PIN_CS]) RestorePins(d);
        UnmapAll(d);
        RegWriteStr(L"Phase", L"thread-failed");
        return st;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS MojitoD0Exit(WDFDEVICE Device,
                             WDF_POWER_DEVICE_STATE TargetState)
{
    MOJITO_DEV *d = MojitoGetDev(Device);
    UNREFERENCED_PARAMETER(TargetState);

    if (d->Thread) {
        KeSetEvent(&d->StopEvent, 0, FALSE);
        KeWaitForSingleObject(d->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(d->Thread);
        d->Thread = NULL;
    }
    MojitoVhfDelete(d);
    if (d->Pin[PIN_CS]) {
        RestorePins(d);
    }
    UnmapAll(d);
    return STATUS_SUCCESS;
}

static NTSTATUS MojitoDeviceAdd(WDFDRIVER Driver,
                                PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attr;
    WDFDEVICE device;
    MOJITO_DEV *d;
    NTSTATUS st;

    UNREFERENCED_PARAMETER(Driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = MojitoPrepareHardware;
    pnp.EvtDeviceReleaseHardware = MojitoReleaseHardware;
    pnp.EvtDeviceD0Entry = MojitoD0Entry;
    pnp.EvtDeviceD0Exit = MojitoD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, MOJITO_DEV);
    st = WdfDeviceCreate(&DeviceInit, &attr, &device);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    d = MojitoGetDev(device);
    RtlZeroMemory(d, sizeof(*d));
    d->Device = device;
    KeInitializeEvent(&d->StopEvent, NotificationEvent, FALSE);
    return STATUS_SUCCESS;
}

static VOID MojitoTouchControl(WDFQUEUE Queue, WDFREQUEST Request,
                               size_t OutputBufferLength,
                               size_t InputBufferLength,
                               ULONG IoControlCode)
{
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR info = 0;
    UNREFERENCED_PARAMETER(Queue);

    switch (IoControlCode) {
    case MOJITO_TOUCH_IOCTL_QUERY:
        if (OutputBufferLength < sizeof(MOJITO_TOUCH_QUERY)) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        {
            MOJITO_TOUCH_QUERY *q = NULL;
            size_t len = 0;
            if (!NT_SUCCESS(WdfRequestRetrieveOutputBuffer(
                    Request, sizeof(*q), (PVOID *)&q, &len))) {
                status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            SharedFillQuery(q);
            info = sizeof(*q);
            status = STATUS_SUCCESS;
        }
        break;

    case MOJITO_TOUCH_IOCTL_BUMP_MODE:
        {
            KIRQL irql;
            ULONG seq;
            KeAcquireSpinLock(&g_TouchSharedLock, &irql);
            seq = ++g_TouchShared.ModeSwitchSeq;
            g_TouchShared.ControlBumps++;
            KeReleaseSpinLock(&g_TouchSharedLock, irql);
            if (OutputBufferLength >= sizeof(ULONG)) {
                ULONG *out = NULL;
                size_t len = 0;
                if (NT_SUCCESS(WdfRequestRetrieveOutputBuffer(
                        Request, sizeof(ULONG), (PVOID *)&out, &len))) {
                    *out = seq;
                    info = sizeof(ULONG);
                }
            }
            status = STATUS_SUCCESS;
        }
        break;

    case MOJITO_TOUCH_IOCTL_SET_PEN:
        if (InputBufferLength < 2 * sizeof(ULONG)) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        {
            MOJITO_TOUCH_PEN_CTL *in = NULL;
            MOJITO_TOUCH_PEN_CTL *out = NULL;
            size_t len = 0, olen = 0;
            ULONG want, arm, outArm, outAck;
            KIRQL irql;
            if (!NT_SUCCESS(WdfRequestRetrieveInputBuffer(
                    Request, 2 * sizeof(ULONG), (PVOID *)&in, &len))) {
                status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            want = in->Want ? 1UL : 0UL;
            arm = in->Arm;
            KeAcquireSpinLock(&g_TouchSharedLock, &irql);
            g_TouchShared.PenWant = want;
            g_TouchShared.ControlSetPen++;
            if (arm) {
                g_TouchShared.PenArm++;
            }
            outArm = g_TouchShared.PenArm;
            outAck = g_TouchShared.PenArmAck;
            KeReleaseSpinLock(&g_TouchSharedLock, irql);
            if (OutputBufferLength >= sizeof(*out) &&
                NT_SUCCESS(WdfRequestRetrieveOutputBuffer(
                    Request, sizeof(*out), (PVOID *)&out, &olen))) {
                out->Want = want;
                out->Arm = arm;
                out->PenArm = outArm;
                out->PenArmAck = outAck;
                info = sizeof(*out);
            }
            status = STATUS_SUCCESS;
        }
        break;

    default:
        break;
    }
    WdfRequestCompleteWithInformation(Request, status, info);
}

static NTSTATUS MojitoCreateControlDevice(WDFDRIVER Driver)
{
    PWDFDEVICE_INIT init;
    WDFDEVICE control = NULL;
    WDF_IO_QUEUE_CONFIG qcfg;
    UNICODE_STRING sddl, name, link;
    NTSTATUS st;

    RtlInitUnicodeString(&sddl, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)");
    init = WdfControlDeviceInitAllocate(Driver, &sddl);
    if (!init) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    WdfDeviceInitSetDeviceType(init, FILE_DEVICE_UNKNOWN);
    WdfDeviceInitSetExclusive(init, FALSE);
    WdfDeviceInitSetIoType(init, WdfDeviceIoBuffered);
    RtlInitUnicodeString(&name, L"\\Device\\MojitoTouch");
    st = WdfDeviceInitAssignName(init, &name);
    if (!NT_SUCCESS(st)) {
        WdfDeviceInitFree(init);
        return st;
    }
    st = WdfDeviceCreate(&init, WDF_NO_OBJECT_ATTRIBUTES, &control);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchParallel);
    qcfg.EvtIoDeviceControl = MojitoTouchControl;
    st = WdfIoQueueCreate(control, &qcfg, WDF_NO_OBJECT_ATTRIBUTES, NULL);
    if (!NT_SUCCESS(st)) {
        WdfObjectDelete(control);
        return st;
    }
    RtlInitUnicodeString(&link, L"\\DosDevices\\MojitoTouch");
    st = WdfDeviceCreateSymbolicLink(control, &link);
    if (!NT_SUCCESS(st)) {
        WdfObjectDelete(control);
        return st;
    }
    WdfControlFinishInitializing(control);
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    WDFDRIVER driver = NULL;
    NTSTATUS st;

    KeInitializeSpinLock(&g_TouchSharedLock);
    RtlZeroMemory(&g_TouchShared, sizeof(g_TouchShared));
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, L"mojito_touch\\Status");
    RegWriteStr(L"Phase", L"driver-entry");
    WDF_DRIVER_CONFIG_INIT(&cfg, MojitoDeviceAdd);
    st = WdfDriverCreate(DriverObject, RegistryPath,
                         WDF_NO_OBJECT_ATTRIBUTES, &cfg, &driver);
    if (!NT_SUCCESS(st)) {
        return st;
    }
    st = MojitoCreateControlDevice(driver);
    RegWriteDword(L"ControlDeviceStatus", (ULONG)st);
    RegWriteDword(L"ControlApiVersion", MOJITO_TOUCH_API_VERSION);
    RtlDeleteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_touch\\Status",
                           L"ControlInterfaceStatus");
    return STATUS_SUCCESS;
}

void *volatile MojitoRelocAnchor = (void *)DriverEntry;
