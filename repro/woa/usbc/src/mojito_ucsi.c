/* SPDX-License-Identifier: MIT
 *
 * mojito_ucsi.sys - UcmUcsiCx PPM client for the TB522FU (mojito) USB-C port.
 *
 * Adapted from nx789j-woa ui/usbc/nxucsi.c (MIT, Copyright (c) 2026
 * nx789j-woa contributors) for mojito. The PPM is the ADSP running the
 * pmic_glink UCSI 1.1 service; GLINK is owned by mojito_batt and reached
 * through the \Callback\MojitoUcsi bridge (see mojito_ucsi_if.h).
 *
 * ACPI: \_SB.UCSI (_HID MJTUC001) with child CON0 (_ADR 0, _UPC Type-C,
 * _PLD GroupToken/Position matching URS0's children).
 *
 * The ADSP pmic_glink PPM takes ~1.2 s to complete PPM_RESET, longer than
 * UcmUcsiCx's ~500 ms command timeout. D0Entry therefore issues a warm-up
 * PPM_RESET through the bridge before UcmUcsiPpmStart; the reset the class
 * sends immediately afterwards is acknowledged from that already-completed
 * CCI instead of resetting the PPM a second time.
 *
 * Registry diagnostics: Services\mojito_ucsi\Parameters
 * (Phase, Sends, Gets, Notifies, Fails, LastCci, LastCtrl, PpmStart,
 *  WarmReset/WarmReads/WarmStatus/SkipReset, Trace/TraceN, LastMsgIn).
 */
#include <ntddk.h>
#include <wdf.h>
#include <UcmUcsi/1.0/UcmucsiCx.h>
#include "mojito_ucsi_if.h"

typedef struct {
    UCMUCSIPPM Ppm;
    WDFQUEUE Queue;
    WDFWORKITEM NotifyWork;
    PCALLBACK_OBJECT Obj;
    PVOID Reg;
    KMUTEX Lock;
    volatile LONG Started;
    volatile LONG WorkPending;
    volatile LONG AdspNotifyPending;
    volatile LONG SkipReset;
    ULONG Sends, Gets, Notifies, Fails, LastCci;
    ULONG CmdMask;
    ULONGLONG LastCtrl;
    ULONG Trace[64][4];   /* {op | status<<8, CONTROL lo, CONTROL hi, CCI} ring */
    ULONG TraceN;
    ULONG CmdLog[64][8];  /* {ctrl lo, ctrl hi, cci, msg_in[0..3], sends} ring */
    ULONG CmdLogN;
} MJU;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(MJU, Ctx)

DRIVER_INITIALIZE DriverEntry;
static EVT_WDF_DRIVER_DEVICE_ADD Add;
static EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
static EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
static EVT_WDF_DEVICE_D0_ENTRY D0Entry;
static EVT_WDF_DEVICE_D0_EXIT D0Exit;
static EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL Ioctl;
static EVT_WDF_WORKITEM NotifyWork;

static void RegDword(PCWSTR Name, ULONG V)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", Name, REG_DWORD, &V, sizeof(V));
}
static void RegPhase(PCWSTR P)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", L"Phase", REG_SZ, (PVOID)P,
                          (ULONG)(wcslen(P) + 1) * sizeof(WCHAR));
}

/* One round trip through mojito_batt (PASSIVE_LEVEL, serialized by its single slot). */
static NTSTATUS Xfer(MJU *u, ULONG Op, UCHAR *Block)
{
    MOJITO_UCSI_REQ r;
    LARGE_INTEGER t;
    NTSTATUS s = STATUS_DEVICE_NOT_READY;
    ULONG tries;
    if (u->Obj == NULL)
        return STATUS_DEVICE_NOT_READY;
    KeWaitForSingleObject(&u->Lock, Executive, KernelMode, FALSE, NULL);
    for (tries = 0; tries < 40; tries++) {   /* mojito_batt may be busy or not up yet: retry ~2 s */
        RtlZeroMemory(&r, sizeof(r));
        r.Op = Op;
        if (Op == MOJITO_UCSI_OP_WRITE)
            RtlCopyMemory(r.Block, Block, MOJITO_UCSI_BLOCK);
        KeInitializeEvent(&r.Done, NotificationEvent, FALSE);
        ExNotifyCallback(u->Obj, MOJITO_UCSI_SUBMIT, &r);
        if (r.Accepted) {
            t.QuadPart = -30000000LL;   /* 3 s */
            if (KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT) {
                /* mojito_batt still owns r: do not return while it can write to the stack. */
                KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, NULL);
            }
            s = r.Status;
            if (NT_SUCCESS(s) && Op == MOJITO_UCSI_OP_READ)
                RtlCopyMemory(Block, r.Block, MOJITO_UCSI_BLOCK);
            break;
        }
        t.QuadPart = -500000LL;   /* 50 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &t);
    }
    {
        ULONG *tr = u->Trace[u->TraceN++ & 63];
        tr[0] = Op | ((ULONG)(s & 0xFF) << 8) | (r.Accepted ? 0x10000 : 0) |
                (((ULONG)(KeQueryUnbiasedInterruptTime() / 10000) & 0x7FFF) << 17);
        tr[1] = *(ULONG *)(Block + 8);
        tr[2] = *(ULONG *)(Block + 12);
        tr[3] = *(ULONG *)(Block + 4);
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", L"Trace", REG_BINARY, u->Trace, sizeof(u->Trace));
        RegDword(L"TraceN", u->TraceN);
    }
    if (NT_SUCCESS(s) && Op == MOJITO_UCSI_OP_READ && ((*(ULONG *)(Block + 4) >> 8) & 0xFF))
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", L"LastMsgIn", REG_BINARY, Block + 16, 16);
    KeReleaseMutex(&u->Lock, FALSE);
    if (!NT_SUCCESS(s))
        u->Fails++;
    return s;
}

/* Queue the single notification worker; coalesces concurrent kicks. */
static VOID ScheduleNotify(MJU *u)
{
    if (u->Started) {
        InterlockedExchange(&u->WorkPending, 1);
        WdfWorkItemEnqueue(u->NotifyWork);
    }
}

/* mojito_batt -> us: ADSP raised UC_UCSI_USBC_NOTIFY_IND. Never block on this thread. */
static VOID BridgeCb(PVOID Context, PVOID A1, PVOID A2)
{
    MJU *u = (MJU *)Context;
    UNREFERENCED_PARAMETER(A2);
    if (A1 == MOJITO_UCSI_NOTIFY && u->Started) {
        InterlockedExchange(&u->AdspNotifyPending, 1);
        ScheduleNotify(u);
    }
}

/*
 * Command-completion notification worker. The ADSP PPM (pmic_glink) does not
 * always raise a separate UC_UCSI_USBC_NOTIFY_IND for command completion
 * (Linux polls CCI for reset/completion), while UcmUcsiCx expects a client
 * notification to advance OPM. After sending a command, poll CCI for its
 * completion bit, then call UcmUcsiPpmNotification outside any lock. ADSP
 * attach/detach notifications also enter here via BridgeCb.
 */
static VOID NotifyWork(WDFWORKITEM W)
{
    MJU *u = Ctx(WdfWorkItemGetParentObject(W));
    for (;;) {
        UCSI_DATA_BLOCK b;
        ULONG cci = 0, mask, i;
        LARGE_INTEGER d;
        InterlockedExchange(&u->WorkPending, 0);
        if (!u->Started)
            return;
        mask = u->CmdMask;
        RtlZeroMemory(&b, sizeof(b));
        for (i = 0; i < 300; i++) {
            if (!u->Started)
                return;
            RtlZeroMemory(&b, sizeof(b));
            if (NT_SUCCESS(Xfer(u, MOJITO_UCSI_OP_READ, (UCHAR *)&b))) {
                cci = *(ULONG *)&b.CCI;
                if (!(cci & 0x10000000U)) {   /* CCI.Busy */
                    if (InterlockedExchange(&u->AdspNotifyPending, 0) && cci)
                        break;
                    if (!mask || (cci & mask) || (cci & 0x42000000U))
                        break;
                }
            }
            d.QuadPart = -100000LL;   /* 10 ms */
            KeDelayExecutionThread(KernelMode, FALSE, &d);
        }
        u->Notifies++;
        u->LastCci = cci;
        u->CmdMask = 0;
        {
            ULONG *e = u->CmdLog[u->CmdLogN++ & 63];
            e[0] = (ULONG)u->LastCtrl;
            e[1] = (ULONG)(u->LastCtrl >> 32);
            e[2] = cci;
            e[3] = *(ULONG *)((UCHAR *)&b + 16);
            e[4] = *(ULONG *)((UCHAR *)&b + 20);
            e[5] = *(ULONG *)((UCHAR *)&b + 24);
            e[6] = *(ULONG *)((UCHAR *)&b + 28);
            e[7] = u->Sends;
            RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", L"CmdLog", REG_BINARY, u->CmdLog, sizeof(u->CmdLog));
            RegDword(L"CmdLogN", u->CmdLogN);
        }
        RegDword(L"Notifies", u->Notifies);
        RegDword(L"LastCci", u->LastCci);
        UcmUcsiPpmNotification(u->Ppm, &b);
        if (!u->Started || !InterlockedCompareExchange(&u->WorkPending, 0, 0))
            break;
    }
}

static VOID Ioctl(WDFQUEUE Q, WDFREQUEST R, size_t OutLen, size_t InLen, ULONG Code)
{
    MJU *u = Ctx(WdfIoQueueGetDevice(Q));
    NTSTATUS s = STATUS_INVALID_DEVICE_REQUEST;
    size_t info = 0;
    UNREFERENCED_PARAMETER(OutLen);
    UNREFERENCED_PARAMETER(InLen);
    if (Code == IOCTL_UCMUCSI_PPM_SEND_UCSI_DATA_BLOCK) {
        PUCMUCSI_PPM_SEND_UCSI_DATA_BLOCK_IN_PARAMS in;
        s = WdfRequestRetrieveInputBuffer(R, sizeof(*in), (PVOID *)&in, NULL);
        if (NT_SUCCESS(s)) {
            UCHAR cmd;
            u->Sends++;
            u->LastCtrl = *(ULONGLONG *)&in->UcmUcsiDataBlock.Control;
            cmd = (UCHAR)(u->LastCtrl & 0xFF);
            /* Complete the send as soon as the PPM accepted the CONTROL write;
               command completion is delivered by NotifyWork once CCI reports it. */
            u->CmdMask = cmd == 0x01 ? 0x08000000U :   /* PPM_RESET -> ResetCompleted */
                         cmd == 0x04 ? 0x20000000U :   /* ACK_CC_CI -> AckComplete */
                                       0x80000000U;    /* CommandComplete */
            if (cmd == 0x01 && InterlockedExchange(&u->SkipReset, 0)) {
                /* The D0Entry warm-up reset already reset the ADSP PPM; do not
                   start a second slow reset that trips UcmUcsiCx's timeout. */
                s = STATUS_SUCCESS;
                RegDword(L"SkipReset", 1);
            } else {
                s = Xfer(u, MOJITO_UCSI_OP_WRITE, (UCHAR *)&in->UcmUcsiDataBlock);
            }
            RegDword(L"Sends", u->Sends);
            RegDword(L"LastCtrlLo", (ULONG)u->LastCtrl);
        }
    } else if (Code == IOCTL_UCMUCSI_PPM_GET_UCSI_DATA_BLOCK) {
        PUCMUCSI_PPM_GET_UCSI_DATA_BLOCK_OUT_PARAMS out;
        s = WdfRequestRetrieveOutputBuffer(R, sizeof(*out), (PVOID *)&out, NULL);
        if (NT_SUCCESS(s)) {
            u->Gets++;
            s = Xfer(u, MOJITO_UCSI_OP_READ, (UCHAR *)&out->UcmUcsiDataBlock);
            if (NT_SUCCESS(s))
                info = sizeof(*out);
            RegDword(L"Gets", u->Gets);
        }
    }
    WdfRequestCompleteWithInformation(R, s, info);
    if (Code == IOCTL_UCMUCSI_PPM_SEND_UCSI_DATA_BLOCK && NT_SUCCESS(s))
        ScheduleNotify(u);
    RegDword(L"Fails", u->Fails);
}

static NTSTATUS Prepare(WDFDEVICE D, WDFCMRESLIST Raw, WDFCMRESLIST Trans)
{
    MJU *u = Ctx(D);
    UCMUCSI_CONNECTOR_COLLECTION coll;
    UCMUCSI_CONNECTOR_INFO ci;
    UCMUCSI_PPM_CONFIG pc;
    WDF_IO_QUEUE_CONFIG qc;
    WDF_OBJECT_ATTRIBUTES a;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Raw);
    UNREFERENCED_PARAMETER(Trans);
    if (u->Ppm)
        return STATUS_SUCCESS;
    s = UcmUcsiConnectorCollectionCreate(D, WDF_NO_OBJECT_ATTRIBUTES, &coll);
    if (!NT_SUCCESS(s)) { RegPhase(L"collection-create failed"); RegDword(L"Status", s); return s; }
    UCMUCSI_CONNECTOR_INFO_INIT(&ci);
    ci.ConnectorId = 0;   /* = _ADR of \_SB.UCSI.CON0 */
    s = UcmUcsiConnectorCollectionAddConnector(coll, &ci);
    if (!NT_SUCCESS(s)) { RegPhase(L"add-connector failed"); RegDword(L"Status", s); return s; }
    UCMUCSI_PPM_CONFIG_INIT(&pc, coll);
    pc.UsbDeviceControllerEnabled = TRUE;
    s = UcmUcsiPpmCreate(D, &pc, WDF_NO_OBJECT_ATTRIBUTES, &u->Ppm);
    if (!NT_SUCCESS(s)) { RegPhase(L"ppm-create failed"); RegDword(L"Status", s); return s; }
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchSequential);
    qc.PowerManaged = WdfTrue;
    qc.EvtIoDeviceControl = Ioctl;
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ExecutionLevel = WdfExecutionLevelPassive;
    s = WdfIoQueueCreate(D, &qc, &a, &u->Queue);
    if (!NT_SUCCESS(s)) { RegPhase(L"queue-create failed"); RegDword(L"Status", s); return s; }
    UcmUcsiPpmSetUcsiCommandRequestQueue(u->Ppm, u->Queue);
    RegPhase(L"prepared");
    return STATUS_SUCCESS;
}

static NTSTATUS Release(WDFDEVICE D, WDFCMRESLIST Trans)
{
    UNREFERENCED_PARAMETER(D);
    UNREFERENCED_PARAMETER(Trans);
    return STATUS_SUCCESS;
}

/* Reset the ADSP PPM before UcmUcsiPpmStart and wait for ResetCompleted.
   PPM_RESET takes ~1.2 s on the ADSP; UcmUcsiCx would time out at ~500 ms. */
static void WarmReset(MJU *u)
{
    UCHAR blk[MOJITO_UCSI_BLOCK];
    ULONG i, cci = 0, reads = 0;
    NTSTATUS s;
    LARGE_INTEGER d;
    RtlZeroMemory(blk, sizeof(blk));
    *(ULONGLONG *)(blk + 8) = 1ULL;   /* UCSI Control: PPM_RESET */
    s = Xfer(u, MOJITO_UCSI_OP_WRITE, blk);
    RegDword(L"WarmStatus", (ULONG)s);
    if (!NT_SUCCESS(s)) {
        RegDword(L"WarmReset", 0);
        return;
    }
    for (i = 0; i < 500; i++) {
        RtlZeroMemory(blk, sizeof(blk));
        s = Xfer(u, MOJITO_UCSI_OP_READ, blk);
        reads++;
        cci = *(ULONG *)(blk + 4);
        if (NT_SUCCESS(s) && (cci & 0x08000000U))
            break;
        d.QuadPart = -100000LL;   /* 10 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &d);
    }
    RegDword(L"WarmReads", reads);
    RegDword(L"WarmStatus", (ULONG)s);
    if (NT_SUCCESS(s) && (cci & 0x08000000U)) {
        InterlockedExchange(&u->SkipReset, 1);
        RegDword(L"WarmReset", 1);
    } else {
        RegDword(L"WarmReset", 0);
    }
}

static NTSTATUS D0Entry(WDFDEVICE D, WDF_POWER_DEVICE_STATE Prev)
{
    MJU *u = Ctx(D);
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Prev);
    WarmReset(u);
    InterlockedExchange(&u->Started, 1);
    s = UcmUcsiPpmStart(u->Ppm);
    RegDword(L"PpmStart", (ULONG)s);
    RegPhase(NT_SUCCESS(s) ? L"ppm started" : L"ppm start failed");
    if (!NT_SUCCESS(s))
        InterlockedExchange(&u->Started, 0);
    return s;
}

static NTSTATUS D0Exit(WDFDEVICE D, WDF_POWER_DEVICE_STATE Target)
{
    MJU *u = Ctx(D);
    UNREFERENCED_PARAMETER(Target);
    InterlockedExchange(&u->Started, 0);
    UcmUcsiPpmStop(u->Ppm);
    return STATUS_SUCCESS;
}

static VOID Cleanup(WDFOBJECT O)
{
    MJU *u = Ctx(O);
    if (u->Reg) { ExUnregisterCallback(u->Reg); u->Reg = NULL; }
    if (u->Obj) { ObDereferenceObject(u->Obj); u->Obj = NULL; }
}

static NTSTATUS Add(WDFDRIVER Drv, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES a;
    WDF_WORKITEM_CONFIG wc;
    UCMUCSI_DEVICE_CONFIG dc;
    WDFDEVICE d;
    MJU *u;
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Drv);

    s = UcmUcsiDeviceInitInitialize(Init);
    if (!NT_SUCCESS(s)) { RegPhase(L"devinit failed"); RegDword(L"Status", s); return s; }
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = Prepare;
    pnp.EvtDeviceReleaseHardware = Release;
    pnp.EvtDeviceD0Entry = D0Entry;
    pnp.EvtDeviceD0Exit = D0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, MJU);
    a.EvtCleanupCallback = Cleanup;
    s = WdfDeviceCreate(&Init, &a, &d);
    if (!NT_SUCCESS(s)) { RegPhase(L"device-create failed"); RegDword(L"Status", s); return s; }
    u = Ctx(d);
    KeInitializeMutex(&u->Lock, 0);
    UCMUCSI_DEVICE_CONFIG_INIT(&dc);
    s = UcmUcsiDeviceInitialize(d, &dc);
    if (!NT_SUCCESS(s)) { RegPhase(L"ucsi-device-init failed"); RegDword(L"Status", s); return s; }
    WDF_WORKITEM_CONFIG_INIT(&wc, NotifyWork);
    wc.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = d;
    s = WdfWorkItemCreate(&wc, &a, &u->NotifyWork);
    if (!NT_SUCCESS(s)) { RegPhase(L"workitem failed"); return s; }
    RtlInitUnicodeString(&n, MOJITO_UCSI_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    s = ExCreateCallback(&u->Obj, &oa, TRUE, TRUE);
    if (NT_SUCCESS(s))
        u->Reg = ExRegisterCallback(u->Obj, BridgeCb, u);
    RegDword(L"Bridge", u->Reg != NULL);
    RegPhase(L"added");
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT D, PUNICODE_STRING Reg)
{
    WDF_DRIVER_CONFIG c;
    WDF_DRIVER_CONFIG_INIT(&c, Add);
    return WdfDriverCreate(D, Reg, WDF_NO_OBJECT_ATTRIBUTES, &c, WDF_NO_HANDLE);
}
void *volatile MojitoRelocAnchor = (void *)DriverEntry;
