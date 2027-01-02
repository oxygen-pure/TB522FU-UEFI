/* SPDX-License-Identifier: GPL-2.0 */
/* Shared user/kernel ABI for the mojito_touch KMDF control interface.
 *
 * This header intentionally uses only plain C types (unsigned long is 32-bit
 * in the Windows ABI on both user and kernel side) so the freestanding helper
 * and the kernel driver can share it without pulling in Windows headers.
 */
#ifndef MOJITO_TOUCH_API_H
#define MOJITO_TOUCH_API_H

#define MOJITO_TOUCH_DEVICE_PATH L"\\\\.\\MojitoTouch"
#define MOJITO_TOUCH_API_VERSION 1UL

/* CTL_CODE(0x22, function, METHOD_BUFFERED=0, FILE_ANY_ACCESS=0). */
#define MOJITO_TOUCH_IOCTL_QUERY     0x222400UL
#define MOJITO_TOUCH_IOCTL_BUMP_MODE 0x222404UL
#define MOJITO_TOUCH_IOCTL_SET_PEN   0x222408UL

typedef struct _MOJITO_TOUCH_QUERY {
    unsigned long Size;
    unsigned long Version;
    unsigned long ModeSwitchSeq;
    unsigned long WorkerSeq;
    unsigned long PenWant;
    unsigned long PenArm;
    unsigned long PenArmAck;
    unsigned long PenEnableStatus;
    unsigned long PenScanStatus;
    unsigned long PenDeferredDone;
    unsigned long PenCmdAck;
    unsigned long PenFrames;
    unsigned long PenTailFrames;
    unsigned long PenTailReports;
    unsigned long PenIdSeen;
    unsigned long PenOtherCount;
    unsigned long PenNonFF;
    unsigned long PenReports;
    unsigned long PenFormatByte;
    unsigned long PenBattery;
    unsigned long PenByte77;
    unsigned long PenTouchInfo;
    unsigned long PenPressure;
    unsigned long PenDistance;
    unsigned long PenRawX;
    unsigned long PenRawY;
    long PenTiltX;
    long PenTiltY;
    unsigned long PenIdValid;
    unsigned long PenIdType;
    unsigned long PenIdVid;
    unsigned long PenIdPid;
    unsigned long PenIdSn;
    unsigned long FrameCount;
    unsigned long FrameOk;
    unsigned long FrameBad;
    unsigned long TouchFrames;
    unsigned long VhfReports;
    unsigned long FwRecoveryCount;
    unsigned long ControlQueries;
    unsigned long ControlBumps;
    unsigned long ControlSetPen;
    unsigned long Reserved[5];
} MOJITO_TOUCH_QUERY;

typedef struct _MOJITO_TOUCH_PEN_CTL {
    unsigned long Want;       /* in: 0/1 */
    unsigned long Arm;        /* in: nonzero => increment PenArm request */
    unsigned long PenArm;     /* out: current PenArm request value */
    unsigned long PenArmAck;  /* out: last completed arm value */
} MOJITO_TOUCH_PEN_CTL;

#endif /* MOJITO_TOUCH_API_H */
