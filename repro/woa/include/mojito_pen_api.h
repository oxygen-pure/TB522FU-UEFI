/* SPDX-License-Identifier: GPL-2.0 */
/* Shared user/kernel ABI for the mojito_pen WDM control interface. */
#ifndef MOJITO_PEN_API_H
#define MOJITO_PEN_API_H

#define MOJITO_PEN_DEVICE_PATH L"\\\\.\\MojitoPen"
#define MOJITO_PEN_API_VERSION 1UL

/* CTL_CODE(0x22, function, METHOD_BUFFERED=0, FILE_ANY_ACCESS=0). */
#define MOJITO_PEN_IOCTL_QUERY    0x222500UL
#define MOJITO_PEN_IOCTL_ACTIVITY 0x222504UL

typedef struct _MOJITO_PEN_QUERY {
    unsigned long Size;
    unsigned long Version;
    unsigned long DriverVersion;
    unsigned long Present;
    unsigned long Docked;
    unsigned long Charging;
    unsigned long Soc;
    unsigned long ChargeState;
    unsigned long PenType;
    unsigned long QiSeen;
    unsigned long FskSent;
    unsigned long Polls;
    unsigned long I2cErrors;
    unsigned long LastStatus;
    unsigned long LastActivityMs;
    unsigned long Active;
    unsigned long HallNear;
    unsigned long HallOk;
    unsigned long HallStatus;
    unsigned long HallRaw;
    unsigned long CpsAck;
    unsigned long Power;
    unsigned long HidActivity;
    unsigned long HidActivityTime;
    unsigned long SemValid;
    unsigned long SemTimeouts;
    unsigned long ControlQueries;
    unsigned long ControlActivityCalls;
    unsigned long Reserved[8];
} MOJITO_PEN_QUERY;

#endif /* MOJITO_PEN_API_H */
