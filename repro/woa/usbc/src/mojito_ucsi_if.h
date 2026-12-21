/* SPDX-License-Identifier: MIT
 *
 * Shared interface between mojito_batt (owner of the ADSP PMIC GLINK channel)
 * and mojito_ucsi (UcmUcsiCx PPM client), adapted for TB522FU from
 * nx789j-woa ui/usbc/nxucsi_if.h (MIT, Copyright (c) 2026 nx789j-woa
 * contributors).
 *
 * Transport: kernel callback object \Callback\MojitoUcsi (AllowMultipleCallbacks).
 *   mojito_ucsi -> mojito_batt : ExNotifyCallback(obj, MOJITO_UCSI_SUBMIT, &req)
 *   mojito_batt -> mojito_ucsi : ExNotifyCallback(obj, MOJITO_UCSI_NOTIFY, cci)
 *
 * The UCSI data block is the 48-byte UCSI v1 data structure
 * (VERSION, CCI, CONTROL, MESSAGE_IN, MESSAGE_OUT), matching the ADSP PPM
 * exposed over pmic_glink (Linux ucsi_glink: owner 0x800B, READ_BUF 0x11,
 * WRITE_BUF 0x12, NOTIFY 0x13).
 */
#pragma once

#define MOJITO_UCSI_CALLBACK_NAME L"\\Callback\\MojitoUcsi"
#define MOJITO_UCSI_SUBMIT ((PVOID)(ULONG_PTR)1)
#define MOJITO_UCSI_NOTIFY ((PVOID)(ULONG_PTR)2)
#define MOJITO_UCSI_OP_WRITE 1
#define MOJITO_UCSI_OP_READ  2
#define MOJITO_UCSI_BLOCK    48

typedef struct _MOJITO_UCSI_REQ {
    ULONG Op;                      /* MOJITO_UCSI_OP_* */
    UCHAR Block[MOJITO_UCSI_BLOCK]; /* write: request block; read: response block */
    volatile LONG Accepted;        /* set by mojito_batt when it owns the request */
    NTSTATUS Status;
    ULONG RetCode;                 /* ADSP UCSI ret_code */
    KEVENT Done;
} MOJITO_UCSI_REQ;
