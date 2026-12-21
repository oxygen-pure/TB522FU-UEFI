#pragma once
#include <ntddk.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MJAD_PERIOD_BYTES 1920
#define MJAD_PCM_BYTES    65536
#define MJAD_SLOTS        8
#define MJAD_CAP_PERIOD_BYTES 1920
#define MJAD_CAP_SLOTS        8
#define MJAD_CAP_BUF_BYTES    65536
#define MJAD_CAP_SLOT_STRIDE  8192

VOID     MojitoDspInit(VOID);
VOID     MojitoDspShutdown(VOID);
NTSTATUS MojitoDspReady(PULONG PhysLo, PULONG MapHandle);
NTSTATUS MojitoDspSubmit(ULONG Slot, const UCHAR *Data, ULONG Len);
VOID     MojitoDspSetSpeakerVolume(LONG VolumeDbQ16);
VOID     MojitoDspSetSpeakerMute(BOOLEAN Mute);
NTSTATUS MojitoDspRecvCtrl(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs);
NTSTATUS MojitoDspRecvWriteDone(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs);
NTSTATUS MojitoDspRecvReadDone(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs);
VOID     MojitoDspFlushWriteDone(VOID);
VOID     MojitoDspFlushReadDone(VOID);
VOID     MojitoDspDrainCtrl(VOID);
VOID     MojitoDspFlush(VOID);
BOOLEAN  MojitoDspParseDone(const UCHAR *Pkt, ULONG Len, ULONG *AddrLo, ULONG *Status);
ULONG    MojitoDspGetDword(PCWSTR Name, ULONG Default);
NTSTATUS MojitoDspCaptureOpen(VOID);
VOID     MojitoDspCaptureClose(VOID);
VOID     MojitoDspCaptureFlush(VOID);
ULONG    MojitoDspCaptureRead(UCHAR *Dst, ULONG Len);

#ifdef __cplusplus
}
#endif
