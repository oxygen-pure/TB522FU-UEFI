/* SPDX-License-Identifier: MIT
 *
 * mojito_ucsi.sys - USB-C connector driver for the TB522FU (mojito) port.
 *
 * 0.3.0.0: UcmCx connector client, adapted from nx789j-woa ui/usbc/nxucm.c
 * (MIT, Copyright (c) 2026 nx789j-woa contributors). Earlier versions were a
 * UcmUcsiCx PPM client; this driver is now the UCSI OPM itself so it can poll
 * GET_CONNECTOR_STATUS once per second. The ADSP pmic_glink PPM only raises a
 * notification on some transitions (host-mode unplug/replug can leave the
 * class extension with stale state), so polling is what makes the MojitoLink
 * host/function role agent deterministic.
 *
 * The PPM is the ADSP running the pmic_glink UCSI 1.1 service; GLINK is owned
 * by mojito_batt and reached through the \Callback\MojitoUcsi bridge (see
 * mojito_ucsi_if.h).
 *
 * ACPI: \_SB.UCSI (_HID MJTUC001) with child CON0 (_ADR 0, _UPC Type-C,
 * _PLD GroupToken/Position matching URS0's children).
 *
 * Registry diagnostics: Services\mojito_ucsi\Parameters
 * (Phase, Valid, Sends, Gets, Notifies, Fails, LastCci, LastCtrl,
 *  ResetMs, CmdFails, Polls, Kicks, Trace/TraceN, CmdLog/CmdLogN,
 *  plus connector state for the MojitoLink role agent:
 *  StatusRaw, Connected, PowerMode, PowerDirection, PartnerType, Partner, Attached).
 */
#include <ntddk.h>
#include <wdf.h>
#include <ucm/1.0/UcmCx.h>
#include "mojito_ucsi_if.h"

typedef struct {
    UCMCONNECTOR Conn;
    PCALLBACK_OBJECT Obj;
    PVOID Reg;
    KMUTEX Lock;
    KEVENT Kick, Stop;
    PKTHREAD Thread;
    BOOLEAN Attached;
    UCM_TYPEC_PARTNER Partner;
    ULONG Sends, Gets, Notifies, Fails, LastCci;
    ULONG Polls, Kicks, CmdFails, ResetMs;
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
static EVT_WDF_DEVICE_D0_ENTRY D0Entry;
static EVT_WDF_DEVICE_D0_EXIT D0Exit;

static void RegDword(PCWSTR Name, ULONG V)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", Name, REG_DWORD, &V, sizeof(V));
}
static void RegPhase(PCWSTR P)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", L"Phase", REG_SZ, (PVOID)P,
                          (ULONG)(wcslen(P) + 1) * sizeof(WCHAR));
}
static void Sleep(ULONG Ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)Ms * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

/* One round trip through mojito_batt (single slot; retried while busy / not up yet). */
static NTSTATUS Xfer(MJU *u, ULONG Op, UCHAR *Block)
{
    MOJITO_UCSI_REQ r;
    LARGE_INTEGER t;
    NTSTATUS s = STATUS_DEVICE_NOT_READY;
    ULONG tries;
    if (u->Obj == NULL)
        return STATUS_DEVICE_NOT_READY;
    KeWaitForSingleObject(&u->Lock, Executive, KernelMode, FALSE, NULL);
    for (tries = 0; tries < 40; tries++) {
        RtlZeroMemory(&r, sizeof(r));
        r.Op = Op;
        if (Op == MOJITO_UCSI_OP_WRITE)
            RtlCopyMemory(r.Block, Block, MOJITO_UCSI_BLOCK);
        KeInitializeEvent(&r.Done, NotificationEvent, FALSE);
        ExNotifyCallback(u->Obj, MOJITO_UCSI_SUBMIT, &r);
        if (r.Accepted) {
            t.QuadPart = -30000000LL;   /* 3 s */
            if (KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT)
                KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, NULL);   /* r is batt's until Done */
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
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", L"Trace", REG_BINARY,
                              u->Trace, sizeof(u->Trace));
        RegDword(L"TraceN", u->TraceN);
    }
    KeReleaseMutex(&u->Lock, FALSE);
    if (!NT_SUCCESS(s))
        u->Fails++;
    return s;
}

#define CCI_CONN(c) (((c) >> 1) & 0x7F)
#define CCI_RESET (1u << 27)
#define CCI_BUSY (1u << 28)
#define CCI_ACK (1u << 29)
#define CCI_ERR (1u << 30)
#define CCI_DONE (1u << 31)

static void RecordCmd(MJU *u, ULONGLONG Control, ULONG Cci, const UCHAR *Msg)
{
    ULONG *e = u->CmdLog[u->CmdLogN++ & 63];
    e[0] = (ULONG)Control;
    e[1] = (ULONG)(Control >> 32);
    e[2] = Cci;
    e[3] = Msg ? *(const ULONG *)(Msg + 0) : 0;
    e[4] = Msg ? *(const ULONG *)(Msg + 4) : 0;
    e[5] = Msg ? *(const ULONG *)(Msg + 8) : 0;
    e[6] = Msg ? *(const ULONG *)(Msg + 12) : 0;
    e[7] = u->Sends;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_ucsi\\Parameters", L"CmdLog", REG_BINARY,
                          u->CmdLog, sizeof(u->CmdLog));
    RegDword(L"CmdLogN", u->CmdLogN);
}

/* UCSI command: CONTROL write, wait COMMAND_COMPLETE, then ACK_CC_CI. */
static NTSTATUS Cmd(MJU *u, ULONGLONG Control, UCHAR *Msg, ULONG *CciOut)
{
    UCHAR b[MOJITO_UCSI_BLOCK];
    UCHAR rmsg[16];
    ULONG cci = 0, ack, i, c2 = 0;
    NTSTATUS s;
    RtlZeroMemory(rmsg, sizeof(rmsg));
    RtlZeroMemory(b, sizeof(b));
    *(ULONGLONG *)(b + 8) = Control;
    u->LastCtrl = Control;
    u->Sends++;
    RegDword(L"LastCtrlLo", (ULONG)Control);
    s = Xfer(u, MOJITO_UCSI_OP_WRITE, b);
    if (NT_SUCCESS(s)) {
        for (i = 0; i < 20; i++) {
            if (KeReadStateEvent(&u->Stop)) { s = STATUS_CANCELLED; break; }
            RtlZeroMemory(b, sizeof(b));
            if (NT_SUCCESS(Xfer(u, MOJITO_UCSI_OP_READ, b))) {
                cci = *(ULONG *)(b + 4);
                if (cci & (CCI_DONE | CCI_ERR)) {
                    RtlCopyMemory(rmsg, b + 16, 16);
                    break;
                }
            }
            Sleep(20);
        }
        if (!(cci & CCI_DONE) || (cci & CCI_ERR))
            s = STATUS_UNSUCCESSFUL;
    }
    if (Msg)
        RtlCopyMemory(Msg, rmsg, 16);
    if (CciOut)
        *CciOut = cci;
    u->LastCci = cci;
    RecordCmd(u, Control, cci, Msg ? rmsg : NULL);
    /* ACK_COMMAND_COMPLETION, plus connector-change if CCI reports one. */
    ack = 0x04 | (1u << 17) | (CCI_CONN(cci) ? (1u << 16) : 0);
    RtlZeroMemory(b, sizeof(b));
    *(ULONGLONG *)(b + 8) = ack;
    u->LastCtrl = ack;
    if (!KeReadStateEvent(&u->Stop) && NT_SUCCESS(Xfer(u, MOJITO_UCSI_OP_WRITE, b))) {
        for (i = 0; i < 20; i++) {
            if (KeReadStateEvent(&u->Stop)) break;
            RtlZeroMemory(b, sizeof(b));
            if (NT_SUCCESS(Xfer(u, MOJITO_UCSI_OP_READ, b))) {
                c2 = *(ULONG *)(b + 4);
                if (c2 & CCI_ACK)
                    break;
            }
            Sleep(10);
        }
    }
    if (!NT_SUCCESS(s))
        u->CmdFails++;
    RegDword(L"Sends", u->Sends);
    RegDword(L"Fails", u->Fails + u->CmdFails);
    RegDword(L"CmdFails", u->CmdFails);
    RegDword(L"LastCci", u->LastCci);
    return s;
}

/* Parse GET_CONNECTOR_STATUS and publish the Type-C partner state for the
 * MojitoLink role agent. UCSI 1.x MESSAGE_IN: [2]=power mode/connect/direction,
 * [3]=partner flags/type. Raw partner types: 1=DFP host, 2=UFP device,
 * 3/4=powered cable, 5=debug accessory, 6=audio accessory. */
static void Refresh(MJU *u)
{
    UCHAR m[16];
    ULONG cci = 0, raw, connected, pdir, pmode, ptype, partner = 0;
    NTSTATUS s;
    RtlZeroMemory(m, sizeof(m));
    s = Cmd(u, 0x12 | (1ULL << 16), m, &cci);   /* GET_CONNECTOR_STATUS(1) */
    if (!NT_SUCCESS(s))
        return;
    u->Polls++;
    raw = *(ULONG *)m;
    connected = (m[2] >> 3) & 1;
    pdir = (m[2] >> 4) & 1;       /* 0=consumer/sink, 1=provider/source */
    pmode = m[2] & 7;             /* 1=DefaultUsb, 3=PD, ... */
    ptype = (m[3] >> 5) & 7;
    switch (ptype) {
    case 1: partner = 2; break;
    case 2: partner = 1; break;
    case 3: partner = 3; break;
    case 4: partner = 4; break;
    case 5: partner = 6; break;
    case 6: partner = 5; break;
    default: partner = 0; break;
    }
    RegDword(L"StatusRaw", raw);
    RegDword(L"Connected", connected);
    RegDword(L"PowerMode", pmode);
    RegDword(L"PowerDirection", pdir);
    RegDword(L"PartnerType", ptype);
    RegDword(L"Partner", partner);
    RegDword(L"Attached", connected);
    RegDword(L"Valid", 1);
    /* Do not call UcmConnectorTypeCAttach/Detach here. Role switching is
       driven by RoleSwitchMode + URS restart; issuing UCM connector events
       concurrently with URS PnP teardown can race the USB stack on this
       platform. The role agent consumes the registry state above. */
    RegDword(L"Polls", u->Polls);
    RegDword(L"Gets", u->Polls);
}

static NTSTATUS PpmInit(MJU *u)
{
    UCHAR b[MOJITO_UCSI_BLOCK];
    ULONG cci = 0, ms, i;
    /* PPM_RESET takes ~0.5-1.3 s on the ADSP; Linux allows 10 s. */
    RtlZeroMemory(b, sizeof(b));
    *(ULONGLONG *)(b + 8) = 0x01;
    u->LastCtrl = 0x01;
    u->Sends++;
    if (!NT_SUCCESS(Xfer(u, MOJITO_UCSI_OP_WRITE, b)))
        return STATUS_DEVICE_NOT_READY;
    for (ms = 0; ms < 10000; ms += 50) {
        RtlZeroMemory(b, sizeof(b));
        if (NT_SUCCESS(Xfer(u, MOJITO_UCSI_OP_READ, b))) {
            cci = *(ULONG *)(b + 4);
            if (cci & CCI_RESET)
                break;
        }
        Sleep(50);
    }
    u->ResetMs = ms;
    RegDword(L"ResetMs", ms);
    if (ms >= 10000)
        return STATUS_IO_TIMEOUT;
    RecordCmd(u, 0x01, cci, NULL);
    /* SET_NOTIFICATION_ENABLE with the mask Windows' UcmUcsiCx uses (0xDA05). */
    for (i = 0; i < 2; i++) {
        if (NT_SUCCESS(Cmd(u, 0x05 | (0xDA05ULL << 16), NULL, &cci)))
            return STATUS_SUCCESS;
        Sleep(200);
    }
    return STATUS_UNSUCCESSFUL;
}

static VOID BridgeCb(PVOID Context, PVOID A1, PVOID A2)
{
    MJU *u = (MJU *)Context;
    /* A2 is the CCI the PPM sent; our own command completions also notify,
       so only connector-change bits need an immediate poll. */
    if (A1 == MOJITO_UCSI_NOTIFY && CCI_CONN((ULONG)(ULONG_PTR)A2)) {
        u->Kicks++;
        KeSetEvent(&u->Kick, 0, FALSE);
    }
}

static VOID Worker(PVOID C)
{
    MJU *u = (MJU *)C;
    PVOID o[2];
    LARGE_INTEGER t;
    NTSTATUS w;
    o[0] = &u->Stop;
    o[1] = &u->Kick;
    RegDword(L"Valid", 0);
    RegDword(L"Connected", 0);
    RegDword(L"PowerMode", 0);
    RegDword(L"PowerDirection", 0);
    RegDword(L"PartnerType", 0);
    RegDword(L"Partner", 0);
    RegDword(L"Attached", 0);
    RegDword(L"StatusRaw", 0);
    RegPhase(L"ppm reset");
    while (!NT_SUCCESS(PpmInit(u))) {
        RegPhase(L"ppm reset failed, retrying");
        t.QuadPart = -50000000LL;   /* 500 ms */
        if (KeWaitForSingleObject(&u->Stop, Executive, KernelMode, FALSE, &t) == STATUS_SUCCESS)
            goto out;
    }
    RegPhase(L"running");
    for (;;) {
        Refresh(u);
        RegDword(L"Polls", u->Polls);
        RegDword(L"Gets", u->Polls);
        RegDword(L"Notifies", u->Notifies);
        RegDword(L"Kicks", u->Kicks);
        RegDword(L"Sends", u->Sends);
        RegDword(L"Fails", u->Fails + u->CmdFails);
        RegDword(L"CmdFails", u->CmdFails);
        KeClearEvent(&u->Kick);
        t.QuadPart = -10000000LL;   /* 1 s poll */
        w = KeWaitForMultipleObjects(2, o, WaitAny, Executive, KernelMode, FALSE, &t, NULL);
        if (w == STATUS_WAIT_0)
            break;
        if (w == STATUS_WAIT_1) {
            KeClearEvent(&u->Kick);
            u->Notifies++;
        }
    }
out:
    if (u->Attached) {
        if (u->Conn)
            UcmConnectorTypeCDetach(u->Conn);
        u->Attached = FALSE;
    }
    RegPhase(L"stopped");
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* Role swaps requested by Windows (e.g. from Settings) are not forwarded to
   the ADSP PPM; MojitoLink drives RoleSwitchMode directly on this platform.
   Report NOT_SUPPORTED rather than falsely returning success, so the UcmCx
   client does not claim a data/power role transition that never happened. */
static NTSTATUS SetDataRole(UCMCONNECTOR C, UCM_DATA_ROLE R)
{
    UNREFERENCED_PARAMETER(C);
    RegDword(L"SetDataRole", (ULONG)R);
    return STATUS_NOT_SUPPORTED;
}
static NTSTATUS SetPowerRole(UCMCONNECTOR C, UCM_POWER_ROLE R)
{
    UNREFERENCED_PARAMETER(C);
    RegDword(L"SetPowerRole", (ULONG)R);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS Prepare(WDFDEVICE D, WDFCMRESLIST Raw, WDFCMRESLIST Trans)
{
    MJU *u = Ctx(D);
    UCM_CONNECTOR_CONFIG cc;
    UCM_CONNECTOR_TYPEC_CONFIG tc;
    UCM_CONNECTOR_PD_CONFIG pd;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Raw);
    UNREFERENCED_PARAMETER(Trans);
    if (u->Conn)
        return STATUS_SUCCESS;
    UCM_CONNECTOR_TYPEC_CONFIG_INIT(&tc, UcmTypeCOperatingModeDrp | UcmTypeCOperatingModeDfp | UcmTypeCOperatingModeUfp,
                                    UcmTypeCCurrentDefaultUsb | UcmTypeCCurrent1500mA | UcmTypeCCurrent3000mA);
    tc.EvtSetDataRole = SetDataRole;
    UCM_CONNECTOR_PD_CONFIG_INIT(&pd, UcmPowerRoleSink | UcmPowerRoleSource);
    pd.EvtSetPowerRole = SetPowerRole;
    UCM_CONNECTOR_CONFIG_INIT(&cc, 0);
    cc.TypeCConfig = &tc;
    cc.PdConfig = &pd;
    s = UcmConnectorCreate(D, &cc, WDF_NO_OBJECT_ATTRIBUTES, &u->Conn);
    RegDword(L"ConnectorCreate", (ULONG)s);
    return s;
}

static NTSTATUS D0Entry(WDFDEVICE D, WDF_POWER_DEVICE_STATE Prev)
{
    MJU *u = Ctx(D);
    HANDLE h;
    UNREFERENCED_PARAMETER(Prev);
    if (u->Thread)
        return STATUS_SUCCESS;
    RegDword(L"Valid", 0);
    RegDword(L"Connected", 0);
    RegDword(L"PowerMode", 0);
    RegDword(L"PowerDirection", 0);
    RegDword(L"PartnerType", 0);
    RegDword(L"Partner", 0);
    RegDword(L"Attached", 0);
    RegDword(L"StatusRaw", 0);
    KeClearEvent(&u->Stop);
    if (NT_SUCCESS(PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, u))) {
        ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&u->Thread, NULL);
        ZwClose(h);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS D0Exit(WDFDEVICE D, WDF_POWER_DEVICE_STATE Target)
{
    MJU *u = Ctx(D);
    UNREFERENCED_PARAMETER(Target);
    if (u->Thread) {
        KeSetEvent(&u->Stop, 0, FALSE);
        KeWaitForSingleObject(u->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(u->Thread);
        u->Thread = NULL;
    }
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
    UCM_MANAGER_CONFIG mc;
    WDFDEVICE d;
    MJU *u;
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Drv);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = Prepare;
    pnp.EvtDeviceD0Entry = D0Entry;
    pnp.EvtDeviceD0Exit = D0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, MJU);
    a.EvtCleanupCallback = Cleanup;
    s = WdfDeviceCreate(&Init, &a, &d);
    if (!NT_SUCCESS(s)) { RegPhase(L"device-create failed"); RegDword(L"Status", (ULONG)s); return s; }
    u = Ctx(d);
    KeInitializeMutex(&u->Lock, 0);
    KeInitializeEvent(&u->Kick, SynchronizationEvent, FALSE);
    KeInitializeEvent(&u->Stop, NotificationEvent, FALSE);
    UCM_MANAGER_CONFIG_INIT(&mc);
    s = UcmInitializeDevice(d, &mc);
    if (!NT_SUCCESS(s)) { RegPhase(L"ucm-init failed"); RegDword(L"Status", (ULONG)s); return s; }
    RtlInitUnicodeString(&n, MOJITO_UCSI_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    s = ExCreateCallback(&u->Obj, &oa, TRUE, TRUE);
    if (!NT_SUCCESS(s)) { RegPhase(L"bridge failed"); RegDword(L"Status", (ULONG)s); return s; }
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
