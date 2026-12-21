#pragma once
#include <ntddk.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MJAD_PERIOD_BYTES 1920
#define MJAD_PCM_BYTES    65536
#define MJAD_SLOTS        8

NTSTATUS MojitoDspReady(PULONG PhysLo, PULONG MapHandle);
NTSTATUS MojitoDspSubmit(ULONG Slot, const UCHAR *Data, ULONG Len);
NTSTATUS MojitoDspRecv(VOID *Buf, ULONG Cap, ULONG *Len, ULONG TimeoutMs);
VOID     MojitoDspFlush(VOID);
BOOLEAN  MojitoDspParseDone(const UCHAR *Pkt, ULONG Len, ULONG *AddrLo, ULONG *Status);
ULONG    MojitoDspGetDword(PCWSTR Name, ULONG Default);

#ifdef __cplusplus
}
#endif
