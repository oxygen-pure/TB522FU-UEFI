// SPDX-License-Identifier: GPL-2.0
// mojito (Lenovo Y900 13 / TB522FU) power/volume keys for Windows 11 ARM64.
// KMDF 1.33 PnP function driver bound to ACPI\MJT4B59, read-only SPMI arbiter v7
// observer reads (SM8750):
//   PMK8550 PON_HLOS PPID 0x013, RT_STS 0x1310: bit7 power, bit6 volume-down
//   PM8550 GPIO6    PPID 0x18D, STATUS 0x8D10: bit0 level, active-low volume-up
// Exposes a VHF HID device: Report 1 System Control (System Power Down),
// Report 2 Consumer Control (Volume Increment / Decrement), Report 3 Keyboard
// (left GUI + X for the long-press power menu).
//
// Short power press (release before LongPressMs) sends System Power Down.
// Holding power for LongPressMs (default 5000 ms) sends Win+X instead, so the
// display is not turned off before the power menu opens.
#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

#define KEYS_TAG 'kMJM'
#define ARB_CORE 0x0C400000ULL
#define ARB_CFG  0x0C42D000ULL
#define ARB_OBS  0x0C440000ULL
#define STATUS_PATH L"mojito_keys\\Status"

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD KeysAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE KeysPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE KeysRelease;
EVT_WDF_DEVICE_D0_ENTRY KeysD0Entry;
EVT_WDF_DEVICE_D0_EXIT KeysD0Exit;
EVT_WDF_TIMER KeysTimer;

typedef struct {
    WDFDEVICE Device;
    WDFTIMER Timer;
    VHFHANDLE Vhf;
    BOOLEAN VhfStarted;
    volatile BOOLEAN Running;
    volatile ULONG *Core, *Cfg, *Obs;
    USHORT PonApid, GpioApid;
    UCHAR Stable, Pending, PendingCount;
    ULONG ReadFails, Polls, PressPower, PressUp, PressDown, ReportFails;
    ULONG LongPress, LongPressMs;
    ULONG PollMs;
    ULONG PowerEnable;
    BOOLEAN PowerHeld, PowerLongFired, WinXDown;
    ULONG PowerHoldPolls, WinXReleasePolls, ShortReleasePolls;
} KEYS_DEV;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(KEYS_DEV, KeysGet)

#define K_POWER 1
#define K_UP    2
#define K_DOWN  4

static UCHAR gDesc[] = {
    0x05, 0x01, 0x09, 0x80, 0xA1, 0x01,     // Generic Desktop / System Control / App
    0x85, 0x01,                             //  Report ID 1
    0x09, 0x81,                             //  System Power Down
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
    0x75, 0x07, 0x95, 0x01, 0x81, 0x03,
    0xC0,
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01,     // Consumer / Consumer Control / App
    0x85, 0x02,                             //  Report ID 2
    0x09, 0xE9, 0x09, 0xEA,                 //  Volume Increment, Volume Decrement
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02,
    0x75, 0x06, 0x95, 0x01, 0x81, 0x03,
    0xC0,
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,     // Generic Desktop / Keyboard / App
    0x85, 0x03,                             //  Report ID 3
    0x05, 0x07,                             //  Usage Page (Keyboard/Keypad)
    0x19, 0xE0, 0x29, 0xE7,                 //  Modifiers (LCtrl..RGui)
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,     //  Reserved byte
    0x95, 0x06, 0x75, 0x08,                 //  6 key slots
    0x19, 0x00, 0x29, 0xFF, 0x81, 0x00,
    0xC0,
};

static VOID RegDw(PCWSTR Name, ULONG v)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, STATUS_PATH, Name, REG_DWORD, &v, sizeof(v));
}

static ULONG RegRd(PCWSTR Name, ULONG Def)
{
    RTL_QUERY_REGISTRY_TABLE q[2];
    ULONG v = Def, d = Def;
    RtlZeroMemory(q, sizeof(q));
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)Name;
    q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD;
    q[0].DefaultData = &d;
    q[0].DefaultLength = sizeof(d);
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, STATUS_PATH, q, NULL, NULL);
    return v;
}

static BOOLEAN ReadByte(KEYS_DEV *k, USHORT Apid, USHORT Addr, UCHAR *Val)
{
    volatile ULONG *ch;
    ULONG st, i;
    if (Apid >= 1024) return FALSE;
    ch = (volatile ULONG *)((volatile UCHAR *)k->Obs + 0x20UL * Apid);
    // Read-only observer request: EXT_READL (opcode 1), 1 byte.
    WRITE_REGISTER_ULONG((PULONG)ch, (1UL << 27) | (((ULONG)Addr & 0xFFUL) << 4));
    for (i = 0; i < 2000; i++) {
        st = READ_REGISTER_ULONG((PULONG)(ch + 2));
        if (st & 1) {
            if (st & 0xE) return FALSE;
            *Val = (UCHAR)READ_REGISTER_ULONG((PULONG)(ch + 6));
            return TRUE;
        }
        KeStallExecutionProcessor(1);
    }
    return FALSE;
}

static BOOLEAN FindApid(KEYS_DEV *k, USHORT Ppid, ULONG Count, USHORT *Out)
{
    BOOLEAN found = FALSE;
    for (ULONG i = 0; i < Count; i++) {
        ULONG map = READ_REGISTER_ULONG((PULONG)&k->Core[(0x2000 / 4) + i]);
        if (!map || ((map >> 8) & 0xFFF) != Ppid) continue;
        if ((READ_REGISTER_ULONG((PULONG)&k->Cfg[i]) & 7) == 0) {
            *Out = (USHORT)i;
            found = TRUE;
        }
    }
    return found;
}

static VOID Unmap(KEYS_DEV *k)
{
    if (k->Core) { MmUnmapIoSpace((PVOID)k->Core, 0x3000); k->Core = NULL; }
    if (k->Cfg)  { MmUnmapIoSpace((PVOID)k->Cfg, 0x1000);  k->Cfg = NULL; }
    if (k->Obs)  { MmUnmapIoSpace((PVOID)k->Obs, 0x8000);  k->Obs = NULL; }
}

static VOID Submit(KEYS_DEV *k, UCHAR id, UCHAR bits)
{
    UCHAR buf[2] = { id, bits };
    HID_XFER_PACKET p;
    p.reportBuffer = buf;
    p.reportBufferLen = sizeof(buf);
    p.reportId = id;
    if (!k->VhfStarted || !NT_SUCCESS(VhfReadReportSubmit(k->Vhf, &p))) k->ReportFails++;
}

static VOID SubmitWinX(KEYS_DEV *k, BOOLEAN Down)
{
    UCHAR buf[9] = { 3, 0, 0, 0, 0, 0, 0, 0, 0 };
    HID_XFER_PACKET p;
    if (Down) {
        buf[1] = 0x08; /* left GUI */
        buf[3] = 0x1B; /* X */
    }
    p.reportBuffer = buf;
    p.reportBufferLen = sizeof(buf);
    p.reportId = 3;
    if (!k->VhfStarted || !NT_SUCCESS(VhfReadReportSubmit(k->Vhf, &p))) k->ReportFails++;
}

static VOID Poll(KEYS_DEV *k)
{
    UCHAR pon, gpio, now, changed;
    k->Polls++;
    if ((k->Polls % 50) == 1) {
        RegDw(L"Polls", k->Polls);
        RegDw(L"ReadFails", k->ReadFails);
        RegDw(L"PressPower", k->PressPower);
        RegDw(L"PressUp", k->PressUp);
        RegDw(L"PressDown", k->PressDown);
        RegDw(L"LongPress", k->LongPress);
        RegDw(L"ReportFails", k->ReportFails);
        RegDw(L"State", k->Stable);
    }
    // These run every poll, including while the raw key state is unchanged.
    if (k->ShortReleasePolls && --k->ShortReleasePolls == 0) Submit(k, 1, 0);
    if (k->WinXReleasePolls && --k->WinXReleasePolls == 0 && k->WinXDown) {
        SubmitWinX(k, FALSE);
        k->WinXDown = FALSE;
    }
    if (k->PowerHeld && !k->PowerLongFired && (k->Stable & K_POWER) &&
        k->LongPressMs) {
        k->PowerHoldPolls++;
        if ((ULONGLONG)k->PowerHoldPolls * k->PollMs >= k->LongPressMs) {
            SubmitWinX(k, TRUE);
            k->WinXDown = TRUE;
            k->WinXReleasePolls = 3; /* keep key down ~60 ms */
            k->PowerLongFired = TRUE;
            k->LongPress++;
            RegDw(L"LongPress", k->LongPress);
        }
    }
    if (!ReadByte(k, k->PonApid, 0x1310, &pon) ||
        !ReadByte(k, k->GpioApid, 0x8D10, &gpio)) {
        k->ReadFails++;
        return;
    }
    now = (UCHAR)(((pon & 0x80) ? K_POWER : 0) |
                  ((pon & 0x40) ? K_DOWN : 0) |
                  ((gpio & 1) ? 0 : K_UP));
    if (!k->PowerEnable) now &= (UCHAR)~K_POWER;
    if (now != k->Pending) {
        k->Pending = now;
        k->PendingCount = 1;
        return;
    }
    if (k->PendingCount < 2) k->PendingCount++;
    if (k->PendingCount < 2 || now == k->Stable) return;
    changed = (UCHAR)(now ^ k->Stable);
    if ((now & ~k->Stable) & K_POWER) k->PressPower++;
    if ((now & ~k->Stable) & K_UP) k->PressUp++;
    if ((now & ~k->Stable) & K_DOWN) k->PressDown++;
    k->Stable = now;
    RegDw(L"PressPower", k->PressPower);
    RegDw(L"PressUp", k->PressUp);
    RegDw(L"PressDown", k->PressDown);
    RegDw(L"State", now);
    if (changed & K_POWER) {
        if (now & K_POWER) {
            if (k->ShortReleasePolls) {
                Submit(k, 1, 0);
                k->ShortReleasePolls = 0;
            }
            k->PowerHeld = TRUE;
            k->PowerLongFired = FALSE;
            k->PowerHoldPolls = 0;
        } else {
            if (k->PowerHeld && !k->PowerLongFired && k->PowerEnable) {
                Submit(k, 1, 1);
                k->ShortReleasePolls = 2; /* release on a later 20 ms poll */
            }
            k->PowerHeld = FALSE;
            k->PowerLongFired = FALSE;
            k->PowerHoldPolls = 0;
        }
    }
    if (changed & (K_UP | K_DOWN))
        Submit(k, 2, (UCHAR)(((now & K_UP) ? 1 : 0) | ((now & K_DOWN) ? 2 : 0)));
}

static VOID KeysTimer(WDFTIMER Timer)
{
    KEYS_DEV *k = KeysGet(WdfTimerGetParentObject(Timer));
    Poll(k);
    // Passive-level KMDF timers cannot be periodic: re-arm one-shot.
    if (k->Running) WdfTimerStart(Timer, WDF_REL_TIMEOUT_IN_MS(k->PollMs));
}

static NTSTATUS KeysPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Xlat)
{
    KEYS_DEV *k = KeysGet(Device);
    PHYSICAL_ADDRESS pa;
    PHYSICAL_ADDRESS corePa, cfgPa, obsPa;
    PHYSICAL_ADDRESS memPa[4];
    ULONG memLen[4], memN = 0, crsMode = 0, ri;
    ULONG ver, cnt;
    VHF_CONFIG cfg;
    NTSTATUS st;
    UCHAR pon = 0xEE, gpio = 0xEE;
    BOOLEAN a, b;
    UNREFERENCED_PARAMETER(Raw);

    RegDw(L"Phase", 1);
    if (!RegRd(L"Enable", 1)) { RegDw(L"Phase", 2); return STATUS_SUCCESS; }
    /* Prefer the ACPI _CRS memory windows (KEY0 in acpi232+); keep the
       hardcoded SPMI arbiter observer addresses as a fallback for older
       firmware snapshots without _CRS. */
    for (ri = 0; ri < WdfCmResourceListGetCount(Xlat); ri++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = WdfCmResourceListGetDescriptor(Xlat, ri);
        if (d && d->Type == CmResourceTypeMemory && memN < 4) {
            memPa[memN] = d->u.Memory.Start;
            memLen[memN] = d->u.Memory.Length;
            memN++;
        }
    }
    corePa.QuadPart = ARB_CORE; cfgPa.QuadPart = ARB_CFG; obsPa.QuadPart = ARB_OBS;
    for (ri = 0; ri < memN; ri++) {
        if (memLen[ri] >= 0x8000UL) { obsPa = memPa[ri]; crsMode |= 4; }
        else if (memLen[ri] >= 0x3000UL) { corePa = memPa[ri]; crsMode |= 1; }
        else if (memLen[ri] >= 0x1000UL) { cfgPa = memPa[ri]; crsMode |= 2; }
    }
    if (crsMode != 7) {
        corePa.QuadPart = ARB_CORE; cfgPa.QuadPart = ARB_CFG; obsPa.QuadPart = ARB_OBS;
        crsMode = 0;
    }
    RegDw(L"CrsCount", memN);
    RegDw(L"CrsMode", crsMode);
    pa = corePa; k->Core = MmMapIoSpaceEx(pa, 0x3000, PAGE_READWRITE | PAGE_NOCACHE);
    pa = cfgPa;  k->Cfg  = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa = obsPa;  k->Obs  = MmMapIoSpaceEx(pa, 0x8000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!k->Core || !k->Cfg || !k->Obs) { Unmap(k); RegDw(L"Phase", 4); return STATUS_SUCCESS; }
    ver = READ_REGISTER_ULONG((PULONG)&k->Core[0]);
    cnt = READ_REGISTER_ULONG((PULONG)&k->Core[1]) & 0x7FF;
    RegDw(L"ArbVersion", ver);
    RegDw(L"ArbCount", cnt);
    if (ver < 0x70000000 || ver >= 0x80000000 || !cnt || cnt > 1024 ||
        !FindApid(k, 0x013, cnt, &k->PonApid) ||
        !FindApid(k, 0x18D, cnt, &k->GpioApid)) {
        Unmap(k); RegDw(L"Phase", 5); return STATUS_SUCCESS;
    }
    RegDw(L"PonApid", k->PonApid);
    RegDw(L"GpioApid", k->GpioApid);
    a = ReadByte(k, k->PonApid, 0x1310, &pon);
    b = ReadByte(k, k->GpioApid, 0x8D10, &gpio);
    RegDw(L"FirstPon", a ? pon : 0x100);
    RegDw(L"FirstGpio", b ? gpio : 0x100);
    if (!a || !b) { Unmap(k); RegDw(L"Phase", 6); return STATUS_SUCCESS; }

    VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(Device), sizeof(gDesc), gDesc);
    cfg.VendorID = 0x3653;
    cfg.ProductID = 0x4B59;
    cfg.VersionNumber = 1;
    st = VhfCreate(&cfg, &k->Vhf);
    RegDw(L"VhfCreateStatus", (ULONG)st);
    if (NT_SUCCESS(st)) {
        st = VhfStart(k->Vhf);
        RegDw(L"VhfStartStatus", (ULONG)st);
        if (NT_SUCCESS(st)) k->VhfStarted = TRUE;
        else { VhfDelete(k->Vhf, TRUE); k->Vhf = NULL; }
    }
    if (!k->VhfStarted) { Unmap(k); RegDw(L"Phase", 7); return STATUS_SUCCESS; }
    k->PollMs = RegRd(L"PollMs", 20);
    if (k->PollMs < 5 || k->PollMs > 200) k->PollMs = 20;
    k->PowerEnable = RegRd(L"PowerEnable", 0) ? 1 : 0;
    RegDw(L"PowerEnable", k->PowerEnable);
    k->LongPressMs = RegRd(L"LongPressMs", 5000);
    if (k->LongPressMs > 60000) k->LongPressMs = 60000;
    RegDw(L"LongPressMs", k->LongPressMs);
    RegDw(L"Phase", 9);
    return STATUS_SUCCESS;
}

static NTSTATUS KeysRelease(WDFDEVICE Device, WDFCMRESLIST Xlat)
{
    KEYS_DEV *k = KeysGet(Device);
    UNREFERENCED_PARAMETER(Xlat);
    k->Running = FALSE;
    WdfTimerStop(k->Timer, TRUE);
    if (k->Vhf) { VhfDelete(k->Vhf, TRUE); k->Vhf = NULL; k->VhfStarted = FALSE; }
    Unmap(k);
    return STATUS_SUCCESS;
}

static NTSTATUS KeysD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Prev)
{
    KEYS_DEV *k = KeysGet(Device);
    UNREFERENCED_PARAMETER(Prev);
    k->Running = k->VhfStarted;
    if (k->VhfStarted) WdfTimerStart(k->Timer, WDF_REL_TIMEOUT_IN_MS(k->PollMs));
    return STATUS_SUCCESS;
}

static NTSTATUS KeysD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    KEYS_DEV *k = KeysGet(Device);
    UNREFERENCED_PARAMETER(Target);
    k->Running = FALSE;
    WdfTimerStop(k->Timer, TRUE);
    if (k->WinXDown) { SubmitWinX(k, FALSE); k->WinXDown = FALSE; }
    if (k->ShortReleasePolls) { Submit(k, 1, 0); k->ShortReleasePolls = 0; }
    RegDw(L"Polls", k->Polls);
    RegDw(L"ReadFails", k->ReadFails);
    return STATUS_SUCCESS;
}

static NTSTATUS KeysAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES a;
    WDF_TIMER_CONFIG tc;
    WDFDEVICE dev;
    KEYS_DEV *k;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = KeysPrepare;
    pnp.EvtDeviceReleaseHardware = KeysRelease;
    pnp.EvtDeviceD0Entry = KeysD0Entry;
    pnp.EvtDeviceD0Exit = KeysD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, KEYS_DEV);
    st = WdfDeviceCreate(&Init, &a, &dev);
    RegDw(L"AddStatus", (ULONG)st);
    if (!NT_SUCCESS(st)) return st;
    k = KeysGet(dev);
    k->Device = dev;
    k->PollMs = 20;
    WDF_TIMER_CONFIG_INIT(&tc, KeysTimer);
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = dev;
    a.ExecutionLevel = WdfExecutionLevelPassive;
    st = WdfTimerCreate(&tc, &a, &k->Timer);
    RegDw(L"TimerStatus", (ULONG)st);
    return st;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, STATUS_PATH);
    RegDw(L"Phase", 0);
    WDF_DRIVER_CONFIG_INIT(&cfg, KeysAdd);
    return WdfDriverCreate(DriverObject, RegistryPath,
                           WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}

void *volatile MojitoKeysRelocAnchor = (void *)DriverEntry;
