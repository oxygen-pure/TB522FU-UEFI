// SPDX-License-Identifier: GPL-2.0
// mojito (Lenovo Y900 13 / TB522FU) Windows 11 ARM64 sensor HID driver.
// Polls the 0x20-byte sensor records maintained by mojito_batt.sys
// (\Device\QcomSensorData) and exposes Ambient Light, Gyrometer 3D,
// Accelerometer 3D and Human Proximity (ADS610X0 ToF) HID sensor collections
// through VHF.

#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>
#include "sensor_desc.h"

#define SENSOR_TAG 'sMjM'
#define SENSOR_FEATURE_LEN 24

#define SENSOR_BUILD 1

typedef struct _SENSOR_CHAN {
    UCHAR ReportId;
    UCHAR RecordId;
    UCHAR ReportLen;
    UCHAR Kind;                 /* 0 = ALS, 1 = gyro (mdeg/s), 2 = accel (mg), 3 = proximity (mm) */
    UCHAR Feature[SENSOR_FEATURE_LEN];
    UCHAR Latest[0x14];
    UCHAR Cached[24];
    UCHAR CachedLen;
    UCHAR HaveLatest;
    UCHAR HaveSent;
    ULONGLONG LastTs;
    ULONGLONG LastSubmit;
    ULONG Submits;
    ULONG Reads;
    ULONG Errors;
} SENSOR_CHAN;

typedef struct _SENSOR_DEV {
    WDFDEVICE Device;
    VHFHANDLE Vhf;
    PETHREAD  Thread;
    KEVENT    StopEvent;
    KSPIN_LOCK Lock;
    volatile LONG Stopping;
    volatile LONG VhfReady;
    volatile LONG VhfStarted;
    SENSOR_CHAN Ch[4];
    ULONG NextChan;
    volatile LONG FeatureGets;
    volatile LONG FeatureSets;
    volatile LONG ReportsSubmitted;
    volatile LONG ReportsFailed;
    volatile LONG SubmitAttempts;
    volatile LONG LastSubmitStatus;
    volatile LONG IoErrors;
    volatile LONG ReadyCallbacks;
    volatile LONG WorkerLoops;
    volatile LONG GetInputReports;
    volatile LONG WriteReports;
    volatile LONG LastSetReportId;
    volatile LONG LastSetReporting;
    volatile LONG LastSetPower;
    volatile LONG LastSetInterval;
    UCHAR LastFeatureSet[SENSOR_FEATURE_LEN];
    ULONG LastDiagFeatureSets;
} SENSOR_DEV;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(SENSOR_DEV, SensorGetDev)

static const UCHAR kFeatAls[SENSOR_FEATURE_LEN] = {
    0x01, 0x01, 0x01, 0x02, 0x04, 0x01,
    0x2c, 0x01, 0x00, 0x00,   /* 300 ms */
    0x64, 0x00, 0x00, 0x00,   /* 100 ms */
    0xf4, 0x01,               /* 500 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0xca, 0x9a, 0x3b    /* 1,000,000,000 */
};

static const UCHAR kFeatGyro[SENSOR_FEATURE_LEN] = {
    0x03, 0x01, 0x01, 0x02, 0x04, 0x01,
    0x14, 0x00, 0x00, 0x00,   /* 20 ms */
    0x14, 0x00, 0x00, 0x00,   /* 20 ms */
    0x64, 0x00,               /* 100 */
    0x80, 0x7b, 0xe1, 0xff,   /* -2,000,000 */
    0x80, 0x84, 0x1e, 0x00    /*  2,000,000 */
};

static const UCHAR kFeatAccel[SENSOR_FEATURE_LEN] = {
    0x04, 0x01, 0x01, 0x02, 0x04, 0x01,
    0x14, 0x00, 0x00, 0x00,   /* 20 ms */
    0x14, 0x00, 0x00, 0x00,   /* 20 ms */
    0x05, 0x00,               /* 5 */
    0x80, 0xc1, 0xff, 0xff,   /* -16000 */
    0x80, 0x3e, 0x00, 0x00    /*  16000 */
};

static const UCHAR kFeatProx[SENSOR_FEATURE_LEN] = {
    0x05, 0x01, 0x01, 0x02, 0x04, 0x01,
    0x64, 0x00, 0x00, 0x00,   /* 100 ms */
    0x64, 0x00, 0x00, 0x00,   /* 100 ms */
    0x00, 0x00,               /* sensitivity 0 */
    0x00, 0x00, 0x00, 0x00,   /* range min 0 */
    0xff, 0xff, 0x00, 0x00    /* range max 65535 mm */
};

static ULONG GetU32(const UCHAR *p)
{
    return (ULONG)p[0] | ((ULONG)p[1] << 8) | ((ULONG)p[2] << 16) | ((ULONG)p[3] << 24);
}
static VOID PutU32(UCHAR *p, ULONG v)
{
    p[0] = (UCHAR)(v & 0xFF);
    p[1] = (UCHAR)((v >> 8) & 0xFF);
    p[2] = (UCHAR)((v >> 16) & 0xFF);
    p[3] = (UCHAR)((v >> 24) & 0xFF);
}
static USHORT GetU16(const UCHAR *p)
{
    return (USHORT)(p[0] | ((USHORT)p[1] << 8));
}
static VOID PutU16(UCHAR *p, USHORT v)
{
    p[0] = (UCHAR)(v & 0xFF);
    p[1] = (UCHAR)((v >> 8) & 0xFF);
}
static ULONGLONG Rd64(const UCHAR *p)
{
    return (ULONGLONG)GetU32(p) | ((ULONGLONG)GetU32(p + 4) << 32);
}
static LONG ClampLong(LONG v, LONG lo, LONG hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static VOID RegWriteDword(PCWSTR Name, ULONG Value)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_sensors\\Parameters",
                          Name, REG_DWORD, &Value, sizeof(Value));
}
static VOID RegWriteBinary(PCWSTR Name, const VOID *Data, ULONG Len)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_sensors\\Parameters",
                          Name, REG_BINARY, (PVOID)Data, Len);
}

static SENSOR_CHAN *FindChan(SENSOR_DEV *d, UCHAR id)
{
    ULONG i;
    for (i = 0; i < 4; i++) {
        if (d->Ch[i].ReportId == id) return &d->Ch[i];
    }
    return NULL;
}

static ULONGLONG SensorInterruptTime(VOID)
{
    return *(volatile ULONGLONG UNALIGNED *)0xFFFFF78000000008ULL;
}

static VOID InitChannels(SENSOR_DEV *d)
{
    RtlZeroMemory(d->Ch, sizeof(d->Ch));
    d->Ch[0].ReportId = 1; d->Ch[0].RecordId = 0; d->Ch[0].ReportLen = 11; d->Ch[0].Kind = 0;
    RtlCopyMemory(d->Ch[0].Feature, kFeatAls, SENSOR_FEATURE_LEN);
    d->Ch[1].ReportId = 3; d->Ch[1].RecordId = 2; d->Ch[1].ReportLen = 15; d->Ch[1].Kind = 1;
    RtlCopyMemory(d->Ch[1].Feature, kFeatGyro, SENSOR_FEATURE_LEN);
    d->Ch[2].ReportId = 4; d->Ch[2].RecordId = 3; d->Ch[2].ReportLen = 15; d->Ch[2].Kind = 2;
    RtlCopyMemory(d->Ch[2].Feature, kFeatAccel, SENSOR_FEATURE_LEN);
    d->Ch[3].ReportId = 5; d->Ch[3].RecordId = 4; d->Ch[3].ReportLen = 9; d->Ch[3].Kind = 3;
    RtlCopyMemory(d->Ch[3].Feature, kFeatProx, SENSOR_FEATURE_LEN);
    d->NextChan = 0;
}

/* ---------- VHF callbacks ---------- */

static VOID EvtVhfReadyForNextReadReport(PVOID VhfClientContext)
{
    SENSOR_DEV *d = (SENSOR_DEV *)VhfClientContext;
    if (!d) return;
    InterlockedIncrement(&d->ReadyCallbacks);
    InterlockedExchange(&d->VhfReady, 1);
}

static VOID EvtVhfGetFeature(PVOID VhfClientContext,
                             VHFOPERATIONHANDLE VhfOperationHandle,
                             PVOID VhfOperationContext,
                             PHID_XFER_PACKET HidTransferPacket)
{
    SENSOR_DEV *d = (SENSOR_DEV *)VhfClientContext;
    UCHAR id;
    SENSOR_CHAN *c;
    NTSTATUS st = STATUS_INVALID_PARAMETER;
    KIRQL q;
    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (!d || !HidTransferPacket) {
        VhfAsyncOperationComplete(VhfOperationHandle, STATUS_INVALID_PARAMETER);
        return;
    }
    InterlockedIncrement(&d->FeatureGets);
    id = HidTransferPacket->reportId;
    if (id == 0 && HidTransferPacket->reportBuffer && HidTransferPacket->reportBufferLen >= 1) {
        id = HidTransferPacket->reportBuffer[0];
    }
    c = FindChan(d, id);
    if (c && HidTransferPacket->reportBuffer) {
        if (HidTransferPacket->reportBufferLen >= SENSOR_FEATURE_LEN) {
            KeAcquireSpinLock(&d->Lock, &q);
            RtlCopyMemory(HidTransferPacket->reportBuffer, c->Feature, SENSOR_FEATURE_LEN);
            KeReleaseSpinLock(&d->Lock, q);
            HidTransferPacket->reportBuffer[0] = c->ReportId;
            st = STATUS_SUCCESS;
        } else {
            st = STATUS_BUFFER_TOO_SMALL;
        }
    }
    VhfAsyncOperationComplete(VhfOperationHandle, st);
}

static VOID EvtVhfSetFeature(PVOID VhfClientContext,
                             VHFOPERATIONHANDLE VhfOperationHandle,
                             PVOID VhfOperationContext,
                             PHID_XFER_PACKET HidTransferPacket)
{
    SENSOR_DEV *d = (SENSOR_DEV *)VhfClientContext;
    UCHAR buf[SENSOR_FEATURE_LEN];
    UCHAR id;
    SENSOR_CHAN *c;
    NTSTATUS st = STATUS_INVALID_PARAMETER;
    KIRQL q;
    USHORT sens;
    ULONG interval, minint;
    UCHAR rstate, pstate;
    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (!d || !HidTransferPacket) {
        VhfAsyncOperationComplete(VhfOperationHandle, STATUS_INVALID_PARAMETER);
        return;
    }
    InterlockedIncrement(&d->FeatureSets);
    pstate = 0; rstate = 0; interval = 0; sens = 0;
    if (!HidTransferPacket->reportBuffer || HidTransferPacket->reportBufferLen < SENSOR_FEATURE_LEN) {
        VhfAsyncOperationComplete(VhfOperationHandle, STATUS_BUFFER_TOO_SMALL);
        return;
    }
    RtlZeroMemory(buf, sizeof(buf));
    RtlCopyMemory(buf, HidTransferPacket->reportBuffer,
                  HidTransferPacket->reportBufferLen > SENSOR_FEATURE_LEN
                      ? SENSOR_FEATURE_LEN : HidTransferPacket->reportBufferLen);
    id = HidTransferPacket->reportId;
    if (id == 0) id = buf[0];
    c = FindChan(d, id);
    if (c && buf[0] == c->ReportId) {
        rstate = buf[2];
        pstate = buf[3];
        interval = GetU32(buf + 6);
        minint = GetU32(c->Feature + 10);
        sens = GetU16(buf + 14);
        if (rstate < 1 || rstate > 6) rstate = 2;
        if (pstate < 1 || pstate > 6) pstate = 2;
        if (interval < minint) interval = minint;
        if (interval < 20) interval = 20;
        if (interval > 60000) interval = 60000;
        if (c->ReportId == 1 && sens > 10000) sens = 10000;
        KeAcquireSpinLock(&d->Lock, &q);
        c->Feature[2] = rstate;
        c->Feature[3] = pstate;
        PutU32(c->Feature + 6, interval);
        PutU16(c->Feature + 14, sens);
        RtlCopyMemory(d->LastFeatureSet, buf, SENSOR_FEATURE_LEN);
        d->LastSetReportId = c->ReportId;
        d->LastSetReporting = rstate;
        d->LastSetPower = pstate;
        d->LastSetInterval = interval;
        KeReleaseSpinLock(&d->Lock, q);
        c->LastSubmit = 0;
        c->HaveSent = 0;
        st = STATUS_SUCCESS;
    } else {
        KeAcquireSpinLock(&d->Lock, &q);
        RtlCopyMemory(d->LastFeatureSet, buf, SENSOR_FEATURE_LEN);
        d->LastSetReportId = id;
        KeReleaseSpinLock(&d->Lock, q);
    }
    VhfAsyncOperationComplete(VhfOperationHandle, st);
}

static VOID EvtVhfGetInputReport(PVOID VhfClientContext,
                                 VHFOPERATIONHANDLE VhfOperationHandle,
                                 PVOID VhfOperationContext,
                                 PHID_XFER_PACKET HidTransferPacket)
{
    SENSOR_DEV *d = (SENSOR_DEV *)VhfClientContext;
    SENSOR_CHAN *c;
    UCHAR id, tmp[24];
    ULONG len;
    NTSTATUS st = STATUS_INVALID_PARAMETER;
    KIRQL q;
    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (!d || !HidTransferPacket) {
        VhfAsyncOperationComplete(VhfOperationHandle, STATUS_INVALID_PARAMETER);
        return;
    }
    InterlockedIncrement(&d->GetInputReports);
    id = HidTransferPacket->reportId;
    if (id == 0 && HidTransferPacket->reportBuffer && HidTransferPacket->reportBufferLen >= 1) {
        id = HidTransferPacket->reportBuffer[0];
    }
    c = FindChan(d, id);
    if (!c || !HidTransferPacket->reportBuffer) {
        VhfAsyncOperationComplete(VhfOperationHandle, STATUS_INVALID_PARAMETER);
        return;
    }
    KeAcquireSpinLock(&d->Lock, &q);
    len = c->CachedLen;
    if (len == 0 || len > sizeof(tmp)) {
        len = c->ReportLen;
        RtlZeroMemory(tmp, sizeof(tmp));
        tmp[0] = c->ReportId;
        tmp[1] = 4;             /* NoData */
        tmp[2] = 5;             /* PollResponse */
        if (len > 3) RtlZeroMemory(tmp + 3, len - 3);
    } else {
        RtlCopyMemory(tmp, c->Cached, len);
        if (len > 2) tmp[2] = 5; /* PollResponse */
    }
    KeReleaseSpinLock(&d->Lock, q);
    if (HidTransferPacket->reportBufferLen < len) {
        st = STATUS_BUFFER_TOO_SMALL;
    } else {
        RtlCopyMemory(HidTransferPacket->reportBuffer, tmp, len);
        st = STATUS_SUCCESS;
    }
    VhfAsyncOperationComplete(VhfOperationHandle, st);
}

static VOID EvtVhfWriteReport(PVOID VhfClientContext,
                              VHFOPERATIONHANDLE VhfOperationHandle,
                              PVOID VhfOperationContext,
                              PHID_XFER_PACKET HidTransferPacket)
{
    SENSOR_DEV *d = (SENSOR_DEV *)VhfClientContext;
    UNREFERENCED_PARAMETER(VhfOperationContext);
    UNREFERENCED_PARAMETER(HidTransferPacket);
    if (d) InterlockedIncrement(&d->WriteReports);
    VhfAsyncOperationComplete(VhfOperationHandle, STATUS_SUCCESS);
}

static NTSTATUS SensorVhfCreate(SENSOR_DEV *d)
{
    VHF_CONFIG cfg;
    NTSTATUS st;

    VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(d->Device),
                    SENSOR_REPORT_DESC_LEN, (PUCHAR)gSensorReportDesc);
    cfg.VhfClientContext = d;
    cfg.VendorID = 0x3653;
    cfg.ProductID = 0x5366;
    cfg.VersionNumber = 0x0001;
    cfg.EvtVhfReadyForNextReadReport = EvtVhfReadyForNextReadReport;
    cfg.EvtVhfAsyncOperationGetFeature = EvtVhfGetFeature;
    cfg.EvtVhfAsyncOperationSetFeature = EvtVhfSetFeature;
    cfg.EvtVhfAsyncOperationGetInputReport = EvtVhfGetInputReport;
    cfg.EvtVhfAsyncOperationWriteReport = EvtVhfWriteReport;

    st = VhfCreate(&cfg, &d->Vhf);
    if (!NT_SUCCESS(st)) return st;
    st = VhfStart(d->Vhf);
    if (!NT_SUCCESS(st)) {
        VhfDelete(d->Vhf, TRUE);
        d->Vhf = NULL;
        return st;
    }
    InterlockedExchange(&d->VhfStarted, 1);
    return STATUS_SUCCESS;
}

static VOID SensorVhfDelete(SENSOR_DEV *d)
{
    if (d->Vhf) {
        VhfDelete(d->Vhf, TRUE);
        d->Vhf = NULL;
    }
    InterlockedExchange(&d->VhfStarted, 0);
}

/* ---------- report construction and polling ---------- */

static ULONG BuildReport(SENSOR_CHAN *c, const UCHAR *rec, UCHAR *rep)
{
    RtlZeroMemory(rep, 24);
    rep[0] = c->ReportId;
    rep[1] = 2;                 /* Ready */
    rep[2] = 4;                 /* DataUpdated */
    if (c->Kind == 0) {
        PutU32(rep + 3, GetU32(rec + 0));
        PutU32(rep + 7, GetU32(rec + 4));
        return 11;
    } else if (c->Kind == 3) {
        ULONG near = GetU32(rec + 0);
        ULONG dist = GetU32(rec + 4);
        /* SSC proximity raw distance is in centimeters (Android TYPE_PROXIMITY
           convention); the HID range field is millimeters (unit exponent -3). */
        if (dist > 6553) dist = 6553;
        dist *= 10;
        rep[3] = near ? 1 : 0;      /* Human Presence (0x04B1) */
        rep[4] = near ? 0 : 1;      /* Human Proximity Out of Range (0x04B3) */
        PutU32(rep + 5, dist);      /* Human Proximity Range (0x04B2), mm */
        return 9;
    } else {
        LONG x = (LONG)GetU32(rec + 0);
        LONG y = (LONG)GetU32(rec + 4);
        LONG z = (LONG)GetU32(rec + 8);
        LONG ox, oy, oz;
        LONG lim = (c->Kind == 1) ? 2000000 : 16000;
        if (c->Kind == 1) {
            /* Gyrometer: rotate sensor axes to the device frame. */
            ox = -y; oy = x; oz = z;
        } else {
            /* Windows accelerometer reports the gravity vector (FaceUp gives
               -1 G on Z), opposite in sign to Android's proper acceleration. */
            ox = y; oy = -x; oz = -z;
        }
        ox = ClampLong(ox, -lim, lim);
        oy = ClampLong(oy, -lim, lim);
        oz = ClampLong(oz, -lim, lim);
        PutU32(rep + 3, (ULONG)ox);
        PutU32(rep + 7, (ULONG)oy);
        PutU32(rep + 11, (ULONG)oz);
        return 15;
    }
}

static VOID WriteDiag(SENSOR_DEV *d)
{
    UCHAR feat[SENSOR_FEATURE_LEN], f0[SENSOR_FEATURE_LEN], f1[SENSOR_FEATURE_LEN], f2[SENSOR_FEATURE_LEN], f3[SENSOR_FEATURE_LEN];
    UCHAR r0[24], r1[24], r2[24], r3[24];
    KIRQL q;

    RegWriteDword(L"DriverBuild", SENSOR_BUILD);
    RegWriteDword(L"FeatureGets", (ULONG)d->FeatureGets);
    RegWriteDword(L"FeatureSets", (ULONG)d->FeatureSets);
    RegWriteDword(L"ReportsSubmitted", (ULONG)d->ReportsSubmitted);
    RegWriteDword(L"ReportsFailed", (ULONG)d->ReportsFailed);
    RegWriteDword(L"SubmitAttempts", (ULONG)d->SubmitAttempts);
    RegWriteDword(L"LastSubmitStatus", (ULONG)d->LastSubmitStatus);
    RegWriteDword(L"VhfReadyNow", (ULONG)d->VhfReady);
    RegWriteDword(L"HaveLatestMask", (ULONG)d->Ch[0].HaveLatest | ((ULONG)d->Ch[1].HaveLatest << 1) | ((ULONG)d->Ch[2].HaveLatest << 2) | ((ULONG)d->Ch[3].HaveLatest << 3));
    RegWriteDword(L"AccelLastTsLo", (ULONG)d->Ch[2].LastTs);
    RegWriteDword(L"AccelLatest0", GetU32(d->Ch[2].Latest));
    RegWriteDword(L"AlsLatest0", GetU32(d->Ch[0].Latest));
    RegWriteDword(L"ProxLastTsLo", (ULONG)d->Ch[3].LastTs);
    RegWriteDword(L"ProxNear", GetU32(d->Ch[3].Latest));
    RegWriteDword(L"ProxDistance", GetU32(d->Ch[3].Latest + 4));
    RegWriteDword(L"ProxAccuracy", GetU32(d->Ch[3].Latest + 8));
    RegWriteDword(L"IoErrors", (ULONG)d->IoErrors);
    RegWriteDword(L"ReadyCallbacks", (ULONG)d->ReadyCallbacks);
    RegWriteDword(L"WorkerLoops", (ULONG)d->WorkerLoops);
    RegWriteDword(L"GetInputReports", (ULONG)d->GetInputReports);
    RegWriteDword(L"WriteReports", (ULONG)d->WriteReports);
    RegWriteDword(L"LastSetReportId", (ULONG)d->LastSetReportId);
    RegWriteDword(L"LastSetReporting", (ULONG)d->LastSetReporting);
    RegWriteDword(L"LastSetPower", (ULONG)d->LastSetPower);
    RegWriteDword(L"LastSetInterval", (ULONG)d->LastSetInterval);
    RegWriteDword(L"AlsSubmits", d->Ch[0].Submits);
    RegWriteDword(L"GyroSubmits", d->Ch[1].Submits);
    RegWriteDword(L"AccelSubmits", d->Ch[2].Submits);
    RegWriteDword(L"ProxSubmits", d->Ch[3].Submits);
    RegWriteDword(L"AlsReads", d->Ch[0].Reads);
    RegWriteDword(L"GyroReads", d->Ch[1].Reads);
    RegWriteDword(L"AccelReads", d->Ch[2].Reads);
    RegWriteDword(L"ProxReads", d->Ch[3].Reads);
    KeAcquireSpinLock(&d->Lock, &q);
    RtlCopyMemory(feat, d->LastFeatureSet, SENSOR_FEATURE_LEN);
    RtlCopyMemory(f0, d->Ch[0].Feature, SENSOR_FEATURE_LEN);
    RtlCopyMemory(f1, d->Ch[1].Feature, SENSOR_FEATURE_LEN);
    RtlCopyMemory(f2, d->Ch[2].Feature, SENSOR_FEATURE_LEN);
    RtlCopyMemory(f3, d->Ch[3].Feature, SENSOR_FEATURE_LEN);
    RtlCopyMemory(r0, d->Ch[0].Cached, 24);
    RtlCopyMemory(r1, d->Ch[1].Cached, 24);
    RtlCopyMemory(r2, d->Ch[2].Cached, 24);
    RtlCopyMemory(r3, d->Ch[3].Cached, 24);
    KeReleaseSpinLock(&d->Lock, q);
    RegWriteBinary(L"LastFeatureSet", feat, SENSOR_FEATURE_LEN);
    RegWriteBinary(L"FeatAls", f0, SENSOR_FEATURE_LEN);
    RegWriteBinary(L"FeatGyro", f1, SENSOR_FEATURE_LEN);
    RegWriteBinary(L"FeatAccel", f2, SENSOR_FEATURE_LEN);
    RegWriteBinary(L"FeatProx", f3, SENSOR_FEATURE_LEN);
    RegWriteBinary(L"RepAls", r0, 24);
    RegWriteBinary(L"RepGyro", r1, 24);
    RegWriteBinary(L"RepAccel", r2, 24);
    RegWriteBinary(L"RepProx", r3, 24);
}

static VOID SensorWorker(PVOID Context)
{
    SENSOR_DEV *d = (SENSOR_DEV *)Context;
    HANDLE h = NULL;
    LARGE_INTEGER delay;
    ULONG loops = 0;

    delay.QuadPart = -50000; /* 5 ms */

    while (!d->Stopping) {
        ULONG i, k;
        if (h == NULL) {
            UNICODE_STRING devName;
            OBJECT_ATTRIBUTES oa;
            IO_STATUS_BLOCK iosb;
            RtlInitUnicodeString(&devName, L"\\Device\\QcomSensorData");
            InitializeObjectAttributes(&oa, &devName,
                                       OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                                       NULL, NULL);
            if (NT_SUCCESS(ZwCreateFile(&h, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE,
                                        &oa, &iosb, NULL, 0,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT,
                                        NULL, 0))) {
                RegWriteDword(L"OpenStatus", 0);
            } else {
                h = NULL;
                RegWriteDword(L"OpenStatus", 1);
                KeWaitForSingleObject(&d->StopEvent, Executive, KernelMode, FALSE, &delay);
                continue;
            }
        }

        InterlockedIncrement(&d->WorkerLoops);

        /* Refresh all four records. */
        for (i = 0; i < 4; i++) {
            SENSOR_CHAN *c = &d->Ch[i];
            UCHAR rec[0x20];
            ULONG id = c->RecordId;
            IO_STATUS_BLOCK iosb;
            NTSTATUS st;
            ULONGLONG ts;

            RtlZeroMemory(rec, sizeof(rec));
            RtlZeroMemory(&iosb, sizeof(iosb));
            st = ZwDeviceIoControlFile(h, NULL, NULL, NULL, &iosb, 0x226098,
                                       &id, sizeof(id), rec, sizeof(rec));
            if (!NT_SUCCESS(st) || !NT_SUCCESS(iosb.Status)) {
                InterlockedIncrement(&d->IoErrors);
                c->Errors++;
                if (!NT_SUCCESS(st)) {
                    ZwClose(h);
                    h = NULL;
                    break;
                }
                continue;
            }
            c->Reads++;
            ts = Rd64(rec + 0x18);
            if (ts == 0) continue;
            if (ts != c->LastTs) {
                KIRQL q;
                c->LastTs = ts;
                RtlCopyMemory(c->Latest, rec, sizeof(c->Latest));
                c->HaveLatest = 1;
                KeAcquireSpinLock(&d->Lock, &q);
                c->Feature[4] = 2; /* Ready */
                KeReleaseSpinLock(&d->Lock, q);
            }
        }

        /* Submit due reports, at most one per VHF ready token. */
        for (k = 0; k < 4; k++) {
            SENSOR_CHAN *c;
            UCHAR rep[24];
            UCHAR power, feat[SENSOR_FEATURE_LEN];
            ULONG interval, minint, len;
            ULONGLONG now, due;
            HID_XFER_PACKET pkt;
            NTSTATUS st;
            KIRQL q;

            i = (d->NextChan + k) % 4;
            c = &d->Ch[i];
            if (!c->HaveLatest) continue;
            KeAcquireSpinLock(&d->Lock, &q);
            RtlCopyMemory(feat, c->Feature, SENSOR_FEATURE_LEN);
            KeReleaseSpinLock(&d->Lock, q);
            power = feat[3];
            if (power < 2 || power > 3) continue;
            interval = GetU32(feat + 6);
            minint = GetU32(feat + 10);
            if (interval < minint) interval = minint;
            if (interval < 20) interval = 20;
            if (interval > 60000) interval = 60000;
            now = SensorInterruptTime();
            due = (ULONGLONG)interval * 10000ULL;
            if (c->HaveSent && (now - c->LastSubmit) < due) continue;
            if (InterlockedCompareExchange(&d->VhfReady, 0, 1) != 1) break;
            len = BuildReport(c, c->Latest, rep);
            pkt.reportBuffer = rep;
            pkt.reportBufferLen = len;
            pkt.reportId = rep[0];
            InterlockedIncrement(&d->SubmitAttempts);
            st = VhfReadReportSubmit(d->Vhf, &pkt);
            d->LastSubmitStatus = (LONG)st;
            if (NT_SUCCESS(st)) {
                c->LastSubmit = now;
                c->HaveSent = 1;
                c->Submits++;
                InterlockedIncrement(&d->ReportsSubmitted);
                d->NextChan = (i + 1) % 4;
                KeAcquireSpinLock(&d->Lock, &q);
                RtlCopyMemory(c->Cached, rep, len);
                c->CachedLen = (UCHAR)len;
                KeReleaseSpinLock(&d->Lock, q);
            } else {
                InterlockedExchange(&d->VhfReady, 1);
                InterlockedIncrement(&d->ReportsFailed);
                c->Errors++;
                break;
            }
        }

        loops++;
        if ((loops % 6000) == 0 || d->LastDiagFeatureSets != (ULONG)d->FeatureSets) {
            d->LastDiagFeatureSets = (ULONG)d->FeatureSets;
            WriteDiag(d);
        }

        KeWaitForSingleObject(&d->StopEvent, Executive, KernelMode, FALSE, &delay);
    }

    if (h != NULL) ZwClose(h);
    WriteDiag(d);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---------- KMDF plumbing ---------- */

static NTSTATUS SensorPrepareHardware(WDFDEVICE Device,
                                      WDFCMRESLIST ResourcesRaw,
                                      WDFCMRESLIST ResourcesTranslated)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(ResourcesRaw);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    return STATUS_SUCCESS;
}

static NTSTATUS SensorReleaseHardware(WDFDEVICE Device,
                                      WDFCMRESLIST ResourcesTranslated)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    return STATUS_SUCCESS;
}

static NTSTATUS SensorD0Entry(WDFDEVICE Device,
                              WDF_POWER_DEVICE_STATE PreviousState)
{
    SENSOR_DEV *d = SensorGetDev(Device);
    NTSTATUS st;
    HANDLE h;
    ULONG i;

    UNREFERENCED_PARAMETER(PreviousState);
    if (d->Thread) return STATUS_SUCCESS;

    /* Clear state before VHF starts: HID class can queue its first
       READ_REPORT and trigger the ready callback during VhfStart. */
    InterlockedExchange(&d->Stopping, 0);
    InterlockedExchange(&d->VhfReady, 0);
    KeClearEvent(&d->StopEvent);
    for (i = 0; i < 4; i++) {
        d->Ch[i].HaveSent = 0;
        d->Ch[i].HaveLatest = 0;
        d->Ch[i].LastTs = 0;
        d->Ch[i].LastSubmit = 0;
    }

    st = SensorVhfCreate(d);
    RegWriteDword(L"VhfCreateStatus", (ULONG)st);
    if (!NT_SUCCESS(st)) return st;

    st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                              SensorWorker, d);
    if (NT_SUCCESS(st)) {
        (void)ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType,
                                        KernelMode, (PVOID *)&d->Thread, NULL);
        ZwClose(h);
    } else {
        RegWriteDword(L"ThreadStatus", (ULONG)st);
        SensorVhfDelete(d);
        return st;
    }
    WriteDiag(d);
    return STATUS_SUCCESS;
}

static NTSTATUS SensorD0Exit(WDFDEVICE Device,
                             WDF_POWER_DEVICE_STATE TargetState)
{
    SENSOR_DEV *d = SensorGetDev(Device);
    UNREFERENCED_PARAMETER(TargetState);

    InterlockedExchange(&d->Stopping, 1);
    KeSetEvent(&d->StopEvent, IO_NO_INCREMENT, FALSE);
    if (d->Thread) {
        KeWaitForSingleObject(d->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(d->Thread);
        d->Thread = NULL;
    }
    SensorVhfDelete(d);
    return STATUS_SUCCESS;
}

static NTSTATUS SensorDeviceAdd(WDFDRIVER Driver,
                                PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attr;
    WDFDEVICE device;
    SENSOR_DEV *d;
    NTSTATUS st;

    UNREFERENCED_PARAMETER(Driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = SensorPrepareHardware;
    pnp.EvtDeviceReleaseHardware = SensorReleaseHardware;
    pnp.EvtDeviceD0Entry = SensorD0Entry;
    pnp.EvtDeviceD0Exit = SensorD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, SENSOR_DEV);
    st = WdfDeviceCreate(&DeviceInit, &attr, &device);
    if (!NT_SUCCESS(st)) return st;

    d = SensorGetDev(device);
    RtlZeroMemory(d, sizeof(*d));
    d->Device = device;
    KeInitializeEvent(&d->StopEvent, NotificationEvent, FALSE);
    KeInitializeSpinLock(&d->Lock);
    InitChannels(d);
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;

    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, L"mojito_sensors\\Parameters");
    WDF_DRIVER_CONFIG_INIT(&cfg, SensorDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath,
                           WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}

void *volatile MojitoRelocAnchor = (void *)DriverEntry;
