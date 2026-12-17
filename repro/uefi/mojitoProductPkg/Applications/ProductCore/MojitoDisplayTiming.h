// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <Uefi.h>

// Reprogram the inherited ABL/UEFI MDSS chain from its stock 120 Hz DSC
// timing to 3840x2560 @ 144 Hz.  Windows' qcom_gpu takes over the GPU but
// never touches DSI/DPU timing, so the mode selected here is the one the
// panel actually runs at in Windows.
EFI_STATUS EFIAPI MojitoDisplayTimingInit(VOID);
