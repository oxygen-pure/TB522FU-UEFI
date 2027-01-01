#include <ntifs.h>
#include "wcn7861.h"

#define WCN_FIRMWARE_PATH   L"\\SystemRoot\\System32\\drivers\\wcn7861\\amss.bin"

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD WcnEvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE WcnEvtPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE WcnEvtReleaseHardware;
EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED WcnEvtD0EntryPostInterruptsEnabled;
EVT_WDF_DEVICE_D0_EXIT_PRE_INTERRUPTS_DISABLED WcnEvtD0ExitPreInterruptsDisabled;
EVT_WDF_INTERRUPT_ISR WcnEvtIsr;
EVT_WDF_INTERRUPT_DPC WcnEvtDpc;
KSTART_ROUTINE WcnThread;

LONGLONG
WcnNowMs (
    VOID
    )
{
    return (LONGLONG)(KeQueryInterruptTime () / 10000);
}

VOID
WcnDiagBlob (
    _In_ PCWSTR Name,
    _In_ const VOID *Data,
    _In_ ULONG Length
    )
{
    if (Length > 4096) Length = 4096;
    RtlWriteRegistryValue (RTL_REGISTRY_SERVICES, L"qcom_wlan\\Diag", (PWSTR)Name,
                           REG_BINARY, (PVOID)Data, Length);
}

VOID
WcnDiag (
    _In_ PCWSTR Name,
    _In_ ULONG Value
    )
{
    RtlWriteRegistryValue (RTL_REGISTRY_SERVICES, L"qcom_wlan\\Diag", (PWSTR)Name,
                           REG_DWORD, &Value, sizeof (Value));
}

static
VOID
WcnDiagMsi (
    _In_ PWCN_DEVICE Dev
    )
{
    WcnDiag (L"MsiCap", Dev->MsiCap);
    WcnDiag (L"MsiCtrl", Dev->MsiConfigCtrl);
    WcnDiag (L"MsiAddrLo", Dev->MsiConfigLo);
    WcnDiag (L"MsiAddrHi", Dev->MsiConfigHi);
    WcnDiag (L"MsiData", Dev->MsiConfigData);
    WcnDiag (L"DbMsiLo", Dev->MsiDbLo);
    WcnDiag (L"DbMsiHi", Dev->MsiDbHi);
    WcnDiag (L"MultiMsi", Dev->MultiMsi ? 1 : 0);
    WcnDiag (L"UseInterrupt", Dev->UseInterrupt ? 1 : 0);
    WcnDiag (L"IntVector", Dev->IntVector);
    WcnDiag (L"IntMessage", Dev->IntMessage);
    WcnDiag (L"IntMsgSig", Dev->IntMsgSig);
    WcnDiag (L"IntMode", Dev->IntMode);
}

static
VOID
WcnDiagCounters (
    _In_ PWCN_DEVICE Dev
    )
{
    WcnDiag (L"IrqCount", Dev->IrqCount);
    WcnDiag (L"DpcCount", Dev->DpcCount);
    WcnDiag (L"WakeCount", Dev->WakeCount);
    WcnDiag (L"TimeoutCount", Dev->TimeoutCount);
    WcnDiag (L"IsrSpurious", Dev->IsrSpurious);
    WcnDiag (L"JoinStarted", Dev->Join.Started ? 1 : 0);
    WcnDiag (L"JoinAssociated", Dev->Join.Associated ? 1 : 0);
    WcnDiag (L"JoinAuthorized", Dev->Join.Authorized ? 1 : 0);
}

VOID
WcnSleep (
    _In_ ULONG Milliseconds
    )
{
    LARGE_INTEGER Interval;

    Interval.QuadPart = -10000LL * Milliseconds;
    KeDelayExecutionThread (KernelMode, FALSE, &Interval);
}

BOOLEAN
WcnWait (
    _In_ PWCN_DEVICE Dev,
    _In_ ULONG Milliseconds
    )
{
    LARGE_INTEGER Timeout;

    Timeout.QuadPart = -10000LL * Milliseconds;
    return KeWaitForSingleObject (&Dev->WorkEvent, Executive, KernelMode, FALSE, &Timeout) == STATUS_SUCCESS;
}

static
VOID
WcnStopWorker (
    _In_ PWCN_DEVICE Dev,
    _In_ ULONG TimeoutMs
    )
{
    LARGE_INTEGER Timeout;
    NTSTATUS Waited;

    Dev->Stop = TRUE;
    KeMemoryBarrier ();
    KeSetEvent (&Dev->WorkEvent, IO_NO_INCREMENT, FALSE);
    if (Dev->Thread == NULL) {
        return;
    }
    Timeout.QuadPart = -10000LL * TimeoutMs;
    Waited = KeWaitForSingleObject (Dev->Thread, Executive, KernelMode, FALSE, &Timeout);
    WcnDiag (L"StopWait", (ULONG)Waited);
    if (Waited == STATUS_SUCCESS) {
        ObDereferenceObject (Dev->Thread);
        Dev->Thread = NULL;
    } else {
        /* Never block PnP shutdown forever on a wedged worker. Keep the
           worker's WDF device reference and skip resource teardown in
           ReleaseHardware; the worker owns the reference until it exits. */
        Dev->StopAbandoned = TRUE;
        WcnDiag (L"StopAbandoned", 1);
    }
}

NTSTATUS
WcnReadFile (
    _In_ PCWSTR Path,
    _Outptr_ PUCHAR *Data,
    _Out_ SIZE_T *Size
    )
{
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Name;
    IO_STATUS_BLOCK Iosb;
    FILE_STANDARD_INFORMATION Info;
    HANDLE File;
    PUCHAR Buffer;
    NTSTATUS Status;

    *Data = NULL;
    *Size = 0;

    RtlInitUnicodeString (&Name, Path);
    InitializeObjectAttributes (&Attributes, &Name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = ZwCreateFile (&File, GENERIC_READ | SYNCHRONIZE, &Attributes, &Iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                           FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS (Status)) {
        return Status;
    }

    Status = ZwQueryInformationFile (File, &Iosb, &Info, sizeof (Info), FileStandardInformation);
    if (NT_SUCCESS (Status) && (Info.EndOfFile.QuadPart == 0 || Info.EndOfFile.QuadPart > 64 * 1024 * 1024)) {
        Status = STATUS_INVALID_IMAGE_FORMAT;
    }
    if (NT_SUCCESS (Status)) {
        Buffer = ExAllocatePool2 (POOL_FLAG_PAGED, (SIZE_T)Info.EndOfFile.QuadPart, WCN_TAG);
        if (Buffer == NULL) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        } else {
            Status = ZwReadFile (File, NULL, NULL, NULL, &Iosb, Buffer, Info.EndOfFile.LowPart, NULL, NULL);
            if (NT_SUCCESS (Status) && Iosb.Information != Info.EndOfFile.LowPart) {
                Status = STATUS_END_OF_FILE;
            }
            if (NT_SUCCESS (Status)) {
                *Data = Buffer;
                *Size = Info.EndOfFile.LowPart;
            } else {
                ExFreePoolWithTag (Buffer, WCN_TAG);
            }
        }
    }

    ZwClose (File);
    return Status;
}

NTSTATUS
WcnDmaAllocAligned (
    _In_ PWCN_DEVICE Dev,
    _In_ SIZE_T Length,
    _In_ ULONG AlignmentMask,
    _Out_ PWCN_DMA Dma
    )
{
    NTSTATUS Status;
    WDF_COMMON_BUFFER_CONFIG Config;

    RtlZeroMemory (Dma, sizeof (*Dma));
    WDF_COMMON_BUFFER_CONFIG_INIT (&Config, AlignmentMask);
    Status = WdfCommonBufferCreateWithConfig (Dev->DmaEnabler, Length, &Config,
                                             WDF_NO_OBJECT_ATTRIBUTES, &Dma->Buffer);
    if (!NT_SUCCESS (Status)) {
        return Status;
    }
    Dma->Va = WdfCommonBufferGetAlignedVirtualAddress (Dma->Buffer);
    Dma->La = (ULONG64)WdfCommonBufferGetAlignedLogicalAddress (Dma->Buffer).QuadPart;
    Dma->Length = Length;

    if (!Length || Dma->La > MAXULONG || Length - 1 > MAXULONG - Dma->La ||
        (Dma->La & AlignmentMask) != 0 ||
        (AlignmentMask < PAGE_SIZE && ((ULONG_PTR)Dma->Va & AlignmentMask) != 0)) {

        WdfObjectDelete (Dma->Buffer);
        RtlZeroMemory (Dma, sizeof (*Dma));
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory (Dma->Va, Length);
    return STATUS_SUCCESS;
}

NTSTATUS
WcnDmaAlloc (
    _In_ PWCN_DEVICE Dev,
    _In_ SIZE_T Length,
    _Out_ PWCN_DMA Dma
    )
{
    return WcnDmaAllocAligned (Dev, Length, FILE_OCTA_ALIGNMENT, Dma);
}

VOID
WcnThread (
    _In_ PVOID Context
    )
{
    PWCN_DEVICE Dev = Context;
    NTSTATUS Status;

    Status = WcnPcieSetup (Dev);
    if (NT_SUCCESS (Status)) {
        Status = WcnPcieConfigSid (Dev);
    }
    if (NT_SUCCESS (Status)) {
        WcnDiagMsi (Dev);
    }
    if (NT_SUCCESS (Status)) {
        Status = WcnSmmuSetup ();
    }
    if (NT_SUCCESS (Status)) {
        Status = WcnReadFile (WCN_FIRMWARE_PATH, &Dev->Firmware, &Dev->FirmwareSize);
    }
    if (NT_SUCCESS (Status)) {
        WcnPcieSwReset (Dev, TRUE);
        WcnPcieMsiEnable (Dev, TRUE);
        Status = WcnMhiPrepare (Dev);
    }
    if (NT_SUCCESS (Status)) {
        Status = WcnMhiPowerUp (Dev);
    }
    if (NT_SUCCESS (Status)) {
        Status = WcnMhiStartChannels (Dev);
    }

    if (Dev->Firmware != NULL) {
        ExFreePoolWithTag (Dev->Firmware, WCN_TAG);
        Dev->Firmware = NULL;
    }

    while (NT_SUCCESS (Status) && !Dev->Stop) {
        BOOLEAN Woken;
        ULONG WaitMs;

        /* ACPI WCN0 carries the PCIe0 iMSI bank-0 line (GIC_SPI 141 -> GSIV
           173); WcnEvtIsr clears DBI+0x830 and queues WcnEvtDpc, which sets
           WorkEvent. While scanning/associating (not yet Authorized) the
           firmware control path still needs a short 10 ms watchdog; once a
           station is Authorized the interrupt drives data/service wakes and
           1000 ms is only a safety net. Older SSDTs without an interrupt
           resource keep the legacy 1 ms poll fallback (UseInterrupt=0). */
        WaitMs = Dev->UseInterrupt ? 10 : 1;
        if (Dev->UseInterrupt &&
            (Dev->Join.Authorized || Dev->Secondary.Authorized || Dev->P2pJoin.Authorized)) {
            WaitMs = 1000;
        }
        Woken = WcnWait (Dev, WaitMs);
        if (Woken) {
            InterlockedIncrement ((LONG *)&Dev->WakeCount);
        } else {
            InterlockedIncrement ((LONG *)&Dev->TimeoutCount);
        }
        if (Dev->Stop) {
            break;
        }
        if (WcnNowMs () - Dev->LastDiagMs >= 1000) {
            WcnDiagCounters (Dev);
            Dev->LastDiagMs = WcnNowMs ();
        }
        WcnMhiService (Dev);
        WcnCeService (Dev);

        WcnStage6Service (Dev);
        WcnStage7DpPoll (Dev);
        WcnStage8Service (Dev);
        WcnStage7Service (Dev);
        WcnTdlsService (Dev);
        if (Dev->Mhi.SysErr || Dev->Mhi.RddmFailed || Dev->Ce.SourceFailed ||
            Dev->Dp.Failed || Dev->Runtime.Failed) Status = STATUS_DEVICE_HARDWARE_ERROR;
    }

    if (!Dev->Stop && !NT_SUCCESS (Status)) WdfDeviceSetFailed (Dev->Device, WdfDeviceFailedAttemptRestart);
    /* Reference acquired in D0Entry before the thread was created. */
    WdfObjectDereference (Dev->Device);
    PsTerminateSystemThread (STATUS_SUCCESS);
}

BOOLEAN
WcnEvtIsr (
    _In_ WDFINTERRUPT Interrupt,
    _In_ ULONG MessageID
    )
{
    PWCN_DEVICE Dev = WcnGetDevice (WdfInterruptGetDevice (Interrupt));
    ULONG Pending;

    UNREFERENCED_PARAMETER (MessageID);

    InterlockedIncrement ((LONG *)&Dev->IrqCount);
    if (Dev->Dbi == NULL) {
        InterlockedIncrement ((LONG *)&Dev->IsrSpurious);
        return FALSE;
    }
    Pending = WcnDbiRead (Dev, DBI_MSI_INTR0_STATUS);
    if (Pending == 0 || Pending == MAXULONG) {
        InterlockedIncrement ((LONG *)&Dev->IsrSpurious);
        return FALSE;
    }
    WcnDbiWrite (Dev, DBI_MSI_INTR0_STATUS, Pending);
    WdfInterruptQueueDpcForIsr (Interrupt);
    return TRUE;
}

VOID
WcnEvtDpc (
    _In_ WDFINTERRUPT Interrupt,
    _In_ WDFOBJECT AssociatedObject
    )
{
    PWCN_DEVICE Dev = WcnGetDevice (WdfInterruptGetDevice (Interrupt));

    UNREFERENCED_PARAMETER (AssociatedObject);
    InterlockedIncrement ((LONG *)&Dev->DpcCount);
    KeSetEvent (&Dev->WorkEvent, IO_NO_INCREMENT, FALSE);
}

NTSTATUS
WcnEvtPrepareHardware (
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
    )
{
    PWCN_DEVICE Dev = WcnGetDevice (Device);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR Desc;
    ULONG Index;
    ULONG Count;
    PVOID Mapped;

    UNREFERENCED_PARAMETER (ResourcesRaw);

    WcnDiag (L"PrepStage", 1);
    Count = WdfCmResourceListGetCount (ResourcesTranslated);
    for (Index = 0; Index < Count; Index++) {
        Desc = WdfCmResourceListGetDescriptor (ResourcesTranslated, Index);
        if (Desc == NULL || Desc->Type != CmResourceTypeMemory) {
            continue;
        }
        Mapped = MmMapIoSpaceEx (Desc->u.Memory.Start, Desc->u.Memory.Length, PAGE_READWRITE | PAGE_NOCACHE);
        if (Mapped == NULL) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        switch (Desc->u.Memory.Start.QuadPart) {
        case 0x40400000:
            Dev->Bar = Mapped;
            Dev->BarLength = Desc->u.Memory.Length;
            break;
        case 0x40100000:
            Dev->Config = Mapped;
            Dev->ConfigLength = Desc->u.Memory.Length;
            break;
        case 0x40000000:
            Dev->Dbi = Mapped;
            Dev->DbiLength = Desc->u.Memory.Length;
            break;
        case 0x01C00000:
            Dev->Parf = Mapped;
            Dev->ParfLength = Desc->u.Memory.Length;
            break;
        default:
            MmUnmapIoSpace (Mapped, Desc->u.Memory.Length);
            break;
        }
    }

    if (Dev->Bar == NULL || Dev->Config == NULL || Dev->Dbi == NULL) {
        WcnDiag (L"PrepStage", 0x100);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    WcnDiag (L"PrepStage", 2);
    return STATUS_SUCCESS;
}

NTSTATUS
WcnEvtReleaseHardware (
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesTranslated
    )
{
    PWCN_DEVICE Dev = WcnGetDevice (Device);

    UNREFERENCED_PARAMETER (ResourcesTranslated);

    WcnDiag (L"RelStage", 1);
    if (Dev->StopAbandoned) {
        /* Worker still owns a WDF device reference. Do not free DMA/MMIO or
           the runtime while it may still be executing; WDF object cleanup
           runs after the worker drops its reference. */
        WcnDiag (L"ReleaseSkipped", 1);
        WcnDiag (L"RelStage", 0x100);
        return STATUS_SUCCESS;
    }

    WcnDiag (L"RelStage", 2);
    WcnStage7Cleanup (Dev);
    WcnDiag (L"RelStage", 3);
    WcnDpCleanup (Dev);
    WcnDiag (L"RelStage", 4);
    if (Dev->Bar != NULL) {
        MmUnmapIoSpace (Dev->Bar, Dev->BarLength);
        Dev->Bar = NULL;
    }
    if (Dev->Config != NULL) {
        MmUnmapIoSpace (Dev->Config, Dev->ConfigLength);
        Dev->Config = NULL;
    }
    if (Dev->Dbi != NULL) {
        MmUnmapIoSpace (Dev->Dbi, Dev->DbiLength);
        Dev->Dbi = NULL;
    }
    if (Dev->Parf != NULL) {
        MmUnmapIoSpace (Dev->Parf, Dev->ParfLength);
        Dev->Parf = NULL;
    }
    WcnDiag (L"RelStage", 5);
    return STATUS_SUCCESS;
}

NTSTATUS
WcnEvtD0EntryPostInterruptsEnabled (
    _In_ WDFDEVICE Device,
    _In_ WDF_POWER_DEVICE_STATE PreviousState
    )
{
    PWCN_DEVICE Dev = WcnGetDevice (Device);
    HANDLE Thread;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER (PreviousState);

    WcnDiag (L"D0EntStage", 1);
    {
        WDF_INTERRUPT_INFO Info;
        WDF_INTERRUPT_INFO_INIT (&Info);
        WdfInterruptGetInfo (Dev->Interrupt, &Info);
        Dev->IntVector = Info.Vector;
        Dev->IntMessage = Info.MessageNumber;
        Dev->IntMsgSig = Info.MessageSignaled ? 1 : 0;
        Dev->IntMode = (ULONG)Info.Mode;
        Dev->UseInterrupt = (Info.Vector != 0) ? TRUE : FALSE;
        WcnDiag (L"UseInterrupt", Dev->UseInterrupt ? 1 : 0);
    }

    if (Dev->Thread != NULL || Dev->StopAbandoned) {
        return STATUS_DEVICE_BUSY;
    }
    Dev->Stop = FALSE;
    Dev->StopAbandoned = FALSE;
    /* Hold a device reference for the worker until it terminates; this makes
       a bounded D0Exit safe even if the worker fails to stop in time. */
    WdfObjectReference (Device);
    Status = PsCreateSystemThread (&Thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, WcnThread, Dev);
    if (!NT_SUCCESS (Status)) {
        WdfObjectDereference (Device);
        return Status;
    }
    Status = ObReferenceObjectByHandle (Thread, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&Dev->Thread, NULL);
    if (!NT_SUCCESS (Status)) {
        LARGE_INTEGER Timeout;
        NTSTATUS Waited;
        Dev->Stop = TRUE;
        KeMemoryBarrier ();
        KeSetEvent (&Dev->WorkEvent, IO_NO_INCREMENT, FALSE);
        Timeout.QuadPart = -10000LL * 3000;
        Waited = ZwWaitForSingleObject (Thread, FALSE, &Timeout);
        if (Waited != STATUS_SUCCESS) {
            Dev->StopAbandoned = TRUE;
            WcnDiag (L"StopAbandoned", 2);
        }
        ZwClose (Thread);
        if (!Dev->StopAbandoned) {
            WcnMhiPowerDown (Dev);
            WcnTdlsPowerDown (Dev);
        }
        return Status;
    }
    ZwClose (Thread);
    WcnDiag (L"D0EntStage", 2);
    Status = WcnStage8Ready (Dev);
    WcnDiag (L"D0EntStage", NT_SUCCESS (Status) ? 3 : 0x83);
    if (!NT_SUCCESS (Status)) {
        WcnStopWorker (Dev, 3000);
        if (!Dev->StopAbandoned) {
            WcnStage8Stop (Dev);
            WcnMhiPowerDown (Dev);
            WcnTdlsPowerDown (Dev);
        }
    }
    return Status;
}

NTSTATUS
WcnEvtD0ExitPreInterruptsDisabled (
    _In_ WDFDEVICE Device,
    _In_ WDF_POWER_DEVICE_STATE TargetState
    )
{
    PWCN_DEVICE Dev = WcnGetDevice (Device);
    UNREFERENCED_PARAMETER(TargetState);

    WcnDiag (L"D0ExitStage", 1);
    if (Dev->Thread != NULL) {
        WcnStopWorker (Dev, 3000);
    } else {
        Dev->Stop = TRUE;
        KeMemoryBarrier ();
        KeSetEvent (&Dev->WorkEvent, IO_NO_INCREMENT, FALSE);
    }
    WcnDiag (L"D0ExitStage", 2);
    if (Dev->StopAbandoned) {
        /* The worker still owns the device reference; do not touch hardware
           or NetAdapterCx state concurrently with it. PnP stop proceeds and
           ReleaseHardware defers resource teardown until the worker exits. */
        WcnDiag (L"D0ExitStage", 0x100);
        return STATUS_SUCCESS;
    }

    WcnStage8Stop (Dev);
    WcnDiag (L"D0ExitStage", 3);
    WcnMhiPowerDown (Dev);
    WcnDiag (L"D0ExitStage", 4);
    WcnTdlsPowerDown (Dev);
    WcnDiag (L"D0ExitStage", 5);

    return STATUS_SUCCESS;
}

NTSTATUS
WcnEvtDeviceAdd (
    _In_ WDFDRIVER Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
    )
{
    WDF_PNPPOWER_EVENT_CALLBACKS PnpPower;
    WDF_OBJECT_ATTRIBUTES Attributes;
    WDF_INTERRUPT_CONFIG InterruptConfig;
    WDF_DMA_ENABLER_CONFIG DmaConfig;
    WDFDEVICE Device;
    PWCN_DEVICE Dev;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER (Driver);

    Status = WcnStage8Init (DeviceInit);
    if (!NT_SUCCESS (Status)) return Status;

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT (&PnpPower);
    PnpPower.EvtDevicePrepareHardware = WcnEvtPrepareHardware;
    PnpPower.EvtDeviceReleaseHardware = WcnEvtReleaseHardware;
    PnpPower.EvtDeviceD0EntryPostInterruptsEnabled = WcnEvtD0EntryPostInterruptsEnabled;
    PnpPower.EvtDeviceD0ExitPreInterruptsDisabled = WcnEvtD0ExitPreInterruptsDisabled;
    WdfDeviceInitSetPnpPowerEventCallbacks (DeviceInit, &PnpPower);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE (&Attributes, WCN_DEVICE);
    Status = WdfDeviceCreate (&DeviceInit, &Attributes, &Device);
    if (!NT_SUCCESS (Status)) {
        return Status;
    }

    Dev = WcnGetDevice (Device);
    Dev->Device = Device;
    KeInitializeSpinLock (&Dev->WindowLock);
    KeInitializeEvent (&Dev->WorkEvent, SynchronizationEvent, FALSE);
    Status = WcnStage8Create (Dev);
    if (!NT_SUCCESS (Status)) return Status;

    WDF_INTERRUPT_CONFIG_INIT (&InterruptConfig, WcnEvtIsr, WcnEvtDpc);
    Status = WdfInterruptCreate (Device, &InterruptConfig, WDF_NO_OBJECT_ATTRIBUTES, &Dev->Interrupt);
    if (!NT_SUCCESS (Status)) {
        return Status;
    }

    WdfDeviceSetAlignmentRequirement (Device, FILE_OCTA_ALIGNMENT);
    WDF_DMA_ENABLER_CONFIG_INIT (&DmaConfig, WdfDmaProfileScatterGather64, MHI_SEG_LEN);

    DmaConfig.AddressWidthOverride = 32;
    return WdfDmaEnablerCreate (Device, &DmaConfig, WDF_NO_OBJECT_ATTRIBUTES, &Dev->DmaEnabler);
}

NTSTATUS
DriverEntry (
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    WDF_DRIVER_CONFIG Config;
    WDF_DRIVER_CONFIG_INIT (&Config, WcnEvtDeviceAdd);
    return WdfDriverCreate (DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
}
