// SPDX-License-Identifier: GPL-2.0
// mojito (Lenovo Y900 13 / TB522FU) Novatek NT36536 touchscreen driver for
// Windows 11 ARM64.  Bit-bangs SPI on QUP1 SE4 pins (GPIO48-51) through the
// SM8750 TLMM and exposes a VHF HID multi-touch digitizer.
//
// The touch IC can enter a firmware WDT state (0xFD frames) after Windows
// boot, so this driver pulses GPIO161 reset and re-downloads the mojito
// touch firmware (ported from the UEFI Mojito TouchProbe) on startup and on
// WDT detection, then polls EVENT_BUF 0x130900 and exports contacts to
// user-mode through IOCTL_MOJITO_GET_TOUCH for WinPE mouse injection.

#include <ntddk.h>
#include <vhf.h>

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

#define IOCTL_MOJITO_GET_TOUCH \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, 0)

typedef struct _MOJITO_DEV {
    PDEVICE_OBJECT DeviceObject;
    VHFHANDLE Vhf;
    PETHREAD  Thread;
    KEVENT    StopEvent;

    volatile UCHAR *Pin[6];
    ULONG OrigCfg[6];
    ULONG OrigIo[6];
    ULONG OrigIntr[6];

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
} MOJITO_DEV;

static VOID RegWriteDword(PCWSTR Name, ULONG Value)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_touch\\Status",
                          Name, REG_DWORD, &Value, sizeof(Value));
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

// ---- NT36536 firmware download (ported from Mojito UEFI TouchProbe) ------

static UCHAR g_fwBuf[1100];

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
    UCHAR clear[2] = { 0x60, 0x00 };
    UCHAR crc[2] = { 0x50, 0xAE };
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
    static UCHAR tx[122];
    static UCHAR rx[122];

    NvtSetPage(d, NVT_EVENT_BUF);
    RtlZeroMemory(tx, sizeof(tx));
    tx[0] = 0x00;
    BbXfer(d, tx, rx, sizeof(tx));
    // CTP_SPI_READ(121): point_data[1..120] = rx[2..121]
    RtlZeroMemory(PointData, 121);
    RtlCopyMemory(PointData + 1, rx + 2, 120);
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
    0xC0                    // End Collection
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
    VHF_CONFIG_INIT(&cfg, d->DeviceObject,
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

    d->ScanTime = (USHORT)(d->ScanTime + 80);
    rep.ScanTime = d->ScanTime;
    rep.ContactCount = (UCHAR)active;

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
    ULONG i;

    // Debug status strip in the top-left framebuffer margin.
    {
        ULONGLONG pa64 = FB_BASE_PA + ((ULONGLONG)DBG_Y * FB_W * 4);
        ULONGLONG aligned = pa64 & ~0xFFFULL;
        d->DbgFbOff = (ULONG)(pa64 - aligned);
        pa.QuadPart = aligned;
        d->DbgFb = MmMapIoSpaceEx(pa, DBG_MAP_BYTES,
                                  PAGE_READWRITE | PAGE_NOCACHE);
        if (d->DbgFb) {
            d->Markers[0] = 0x00FFFFFF; // white: FB mapped
            RedrawMarkers(d);
        }
    }
    // The touch firmware only scans while the panel refreshes; keep the
    // bottom-right pixel alternating like Mojito UEFI TouchService does.
    {
        ULONGLONG pa64 = FB_BASE_PA +
            (((ULONGLONG)FB_H - 1) * FB_W + (FB_W - 1)) * 4ULL;
        ULONGLONG aligned = pa64 & ~0xFFFULL;
        d->TickFbOff = (ULONG)(pa64 - aligned);
        pa.QuadPart = aligned;
        d->TickFb = MmMapIoSpaceEx(pa, 0x1000,
                                   PAGE_READWRITE | PAGE_NOCACHE);
    }

    for (i = 0; i < 6; i++) {
        pa.QuadPart = TLMM_PA(pins[i]);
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
    Wr32(d->Pin[PIN_IRQ], TLMM_INTR_CFG, 0);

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

    RegWriteStr(L"Phase", L"worker-start");

    if (!d->Pin[PIN_CS]) {
        if (!NT_SUCCESS(MapAll(d))) {
            RegWriteStr(L"Phase", L"map-failed");
            PsTerminateSystemThread(STATUS_INSUFFICIENT_RESOURCES);
            return;
        }
        ConfigPins(d);
        if (!d->Markers[1]) {
            SetMarker(d, 1, 0x00FFFF00); // yellow: TLMM mapped/configured
        }
        {
            NTSTATUS vst = MojitoVhfCreate(d);
            RegWriteDword(L"VhfCreateStatus", (ULONG)vst);
            if (NT_SUCCESS(vst)) {
                d->VhfStarted = TRUE;
                RegWriteStr(L"Phase", L"vhf-started");
            }
        }
        MojitoResetPulse(d);
        MojitoDownloadFirmware(d);
    }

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

    for (;;) {
        LARGE_INTEGER wait;
        MOJITO_CONTACT contacts[MOJITO_MAX_CONTACTS];
        ULONG count;

        wait.QuadPart = -80000LL; // 8 ms
        if (KeWaitForSingleObject(&d->StopEvent, Executive, KernelMode,
                                  FALSE, &wait) == STATUS_SUCCESS) {
            break;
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

        ReadFrame(d, point);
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
                wdtCount++;
            } else {
                wdtCount = 0;
            }
            if (wdt && wdtCount > 10 &&
                (d->FrameCount - lastRecoverFrame) > 128) {
                lastRecoverFrame = d->FrameCount;
                wdtCount = 0;
                d->FwRecoveryCount++;
                RegWriteDword(L"FwRecoveryCount", d->FwRecoveryCount);
                MojitoResetPulse(d);
                MojitoDownloadFirmware(d);
                d->LatestCount = 0;
                zeroFrames = 0;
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

        if ((d->FrameCount & 127) == 0) {
            RegWriteDword(L"FrameCount", d->FrameCount);
            RegWriteDword(L"FrameOk", d->FrameOk);
            RegWriteDword(L"FrameBad", d->FrameBad);
            RegWriteDword(L"TouchFrames", d->TouchFrames);
            RegWriteDword(L"VhfReports", d->VhfReports);
            RegWriteDword(L"LastX", d->LastX);
            RegWriteDword(L"LastY", d->LastY);
        }
    }

    RegWriteStr(L"Phase", L"worker-exit");
}

static NTSTATUS MojitoIrpDispatch(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PIO_STACK_LOCATION irpSp = IoGetCurrentIrpStackLocation(Irp);
    MOJITO_DEV *d = (MOJITO_DEV *)DeviceObject->DeviceExtension;
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR info = 0;

    if (irpSp->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        ULONG code = irpSp->Parameters.DeviceIoControl.IoControlCode;
        ULONG outLen = irpSp->Parameters.DeviceIoControl.OutputBufferLength;
        if (code == IOCTL_MOJITO_GET_TOUCH) {
            if (outLen < sizeof(MOJITO_TOUCH_STATE) ||
                !Irp->AssociatedIrp.SystemBuffer) {
                status = STATUS_BUFFER_TOO_SMALL;
            } else if (d) {
                MOJITO_TOUCH_STATE *state =
                    (MOJITO_TOUCH_STATE *)Irp->AssociatedIrp.SystemBuffer;
                ULONG cnt, i;
                RtlZeroMemory(state, sizeof(*state));
                if (!d->RelaySeen) {
                    d->RelaySeen = 1;
                    SetMarker(d, 5, 0x00FF00FF); // magenta: relay connected
                }
                cnt = (ULONG)d->LatestCount;
                if (cnt > MOJITO_MAX_CONTACTS) {
                    cnt = MOJITO_MAX_CONTACTS;
                }
                if (cnt > 0) {
                    if (!d->Markers[6]) {
                        SetMarker(d, 6, 0x000000FF); // blue: relay read touch
                    }
                }
                state->Count = cnt;
                state->FrameCount = d->FrameCount;
                state->FrameOk = d->FrameOk;
                state->FrameBad = d->FrameBad;
                state->TouchFrames = d->TouchFrames;
                for (i = 0; i < cnt; i++) {
                    state->Slots[i] = d->Latest[i];
                }
                state->FwFmtByte = d->FwFmtByte;
                state->FwByte13 = d->FwByte13;
                state->Format16 = d->Format16 ? 1 : 0;
                state->LastRawValid = d->LastRawValid;
                for (i = 0; i < 16; i++) {
                    state->LastRaw[i] = d->LastRaw[i];
                }
                state->LastAnyValid = d->LastAnyValid;
                for (i = 0; i < 16; i++) {
                    state->LastAny[i] = d->LastAny[i];
                }
                state->FwDownloadStatus = d->FwDownloadStatus;
                state->FwDownloadAttempts = d->FwDownloadAttempts;
                state->FwRecoveryCount = d->FwRecoveryCount;
                state->FwVer = d->FwVer;
                state->FwResetState = d->FwResetState;
                info = sizeof(*state);
            }
        } else {
            status = STATUS_INVALID_DEVICE_REQUEST;
        }
    }
    Irp->IoStatus.Status = status;
    Irp->IoStatus.Information = info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

// ---- WDM driver plumbing -------------------------------------------------

static VOID MojitoUnload(PDRIVER_OBJECT DriverObject)
{
    PDEVICE_OBJECT devObj = DriverObject->DeviceObject;
    UNICODE_STRING dosName;
    RtlInitUnicodeString(&dosName, L"\\DosDevices\\MojitoTouch");
    IoDeleteSymbolicLink(&dosName);
    if (devObj) {
        MOJITO_DEV *d = (MOJITO_DEV *)devObj->DeviceExtension;
        if (d) {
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
        }
        IoDeleteDevice(devObj);
    }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    UNICODE_STRING devName;
    UNICODE_STRING dosName;
    PDEVICE_OBJECT devObj = NULL;
    MOJITO_DEV *d;
    NTSTATUS st;
    HANDLE h;
    ULONG i;

    UNREFERENCED_PARAMETER(RegistryPath);
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, L"mojito_touch\\Status");
    RegWriteStr(L"Phase", L"driver-entry");

    RtlInitUnicodeString(&devName, L"\\Device\\MojitoTouch");
    st = IoCreateDevice(DriverObject, sizeof(MOJITO_DEV), &devName,
                        FILE_DEVICE_UNKNOWN, 0, FALSE, &devObj);
    if (!NT_SUCCESS(st)) {
        RegWriteDword(L"IoCreateDeviceStatus", (ULONG)st);
        return st;
    }
    devObj->Flags &= ~DO_DEVICE_INITIALIZING;
    d = (MOJITO_DEV *)devObj->DeviceExtension;
    RtlZeroMemory(d, sizeof(*d));
    d->DeviceObject = devObj;
    KeInitializeEvent(&d->StopEvent, NotificationEvent, FALSE);

    RtlInitUnicodeString(&dosName, L"\\DosDevices\\MojitoTouch");
    st = IoCreateSymbolicLink(&dosName, &devName);
    if (!NT_SUCCESS(st)) {
        RegWriteDword(L"SymLinkStatus", (ULONG)st);
    }

    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) {
        DriverObject->MajorFunction[i] = MojitoIrpDispatch;
    }
    DriverObject->DriverUnload = MojitoUnload;

    st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                              MojitoWorker, d);
    if (!NT_SUCCESS(st)) {
        RegWriteDword(L"ThreadStatus", (ULONG)st);
        IoDeleteDevice(devObj);
        return st;
    }
    (void)ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType,
                                    KernelMode, (PVOID *)&d->Thread, NULL);
    ZwClose(h);
    return STATUS_SUCCESS;
}

void *volatile MojitoRelocAnchor = (void *)DriverEntry;
