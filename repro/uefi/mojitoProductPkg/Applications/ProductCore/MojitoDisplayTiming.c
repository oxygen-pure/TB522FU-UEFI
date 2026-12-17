// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// SM8750 (mojito) MDSS timing switch: 3840x2560 @ 144 Hz.
//
// Timings come from the proven y900-linux backport (seamless-refresh.patch)
// and the vendor panel DFPS entry: per bonded-DSI link
//   htotal 4048/2=2024 -> DSC compressed 616, vtotal 2640,
//   hfp 40, hsa 16, hbp 48, vfp 26, vsa 2, vbp 52.
// The inherited 120 Hz timing is identical to Linux's 120 Hz mode, so the
// DSI/DPU register encodings below are the same Linux formulas evaluated at
// the 144 Hz mode.  Clocks only move by ~0.05%: the DISPCC pclk/byte RCG
// dividers stay untouched and only the master DSI PLL fractional word moves
// from 0x2ab07 to 0x2b8d5:
//   VCO   = 26 * 38.4 MHz + frac/2^18 * 38.4 MHz = 1,024,531,201 Hz
//   dsiclk= VCO/2 = 512,265,600 Hz
//   pclk  = dsiclk * 16/35 = 234,178,560 Hz
//   frame = pclk / (616 * 2640) = 144.000000 Hz
// The DSI PLL stays locked while the fractional word is rewritten (verified
// on-device), so the panel link is never power cycled.
#include "MojitoDisplayTiming.h"
#include <Library/IoLib.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

#define MDSS_DSI0_BASE        0x0AE94000ULL
#define MDSS_DSI1_BASE        0x0AE96000ULL
#define MDSS_DSI_PHY0_BASE    0x0AE95000ULL
#define MDSS_DSI_PLL0_BASE    (MDSS_DSI_PHY0_BASE + 0x500ULL)
#define MDSS_INTF1_BASE       0x0AE36000ULL
#define MDSS_INTF2_BASE       0x0AE37000ULL

// DSI 6G registers use a +4 byte header shift (Linux DSI_6G_REG_SHIFT=4),
// so the addresses below are the physical controller offsets already
// including that shift.
#define DSI_ACTIVE_H          0x024U
#define DSI_ACTIVE_V          0x028U
#define DSI_TOTAL             0x02CU
#define DSI_ACTIVE_HSYNC      0x030U
#define DSI_ACTIVE_VSYNC_HPOS 0x034U
#define DSI_ACTIVE_VSYNC_VPOS 0x038U
#define DSI_MISR_VIDEO_CTRL   0x0A4U
#define DSI_HS_TIMER_CTRL     0x0BCU
#define DSI_TIMING_FLUSH      0x1E4U

#define INTF_TIMING_ENGINE_EN 0x000U
#define INTF_HSYNC_CTL        0x008U
#define INTF_VSYNC_PERIOD_F0  0x00CU
#define INTF_VSYNC_PULSE_F0   0x014U
#define INTF_DISPLAY_V_START  0x01CU
#define INTF_DISPLAY_V_END    0x024U
#define INTF_DISPLAY_HCTL     0x03CU
#define INTF_DISPLAY_DATA_HCTL 0x064U
#define INTF_PROG_FETCH_START 0x170U

#define DSI_PLL_CORE_INPUT_OVERRIDE  0x0BCU
#define DSI_PLL_DECIMAL_DIV_START    0x0E0U
#define DSI_PLL_FRAC_DIV_LOW         0x0E4U
#define DSI_PLL_FRAC_DIV_MID         0x0E8U
#define DSI_PLL_FRAC_DIV_HIGH        0x0ECU
#define DSI_PLL_LOCKDET_RATE         0x158U
#define DSI_PLL_LOCK_DELAY           0x194U
#define DSI_PLL_COMMON_STATUS_ONE    0x1B0U
#define DSI_PLL_CMODE                0x250U

// 144 Hz DSC-compressed per-link timing (616 x 2640).
#define DSI144_ACTIVE_H        0x02400040U
#define DSI144_ACTIVE_V        0x0A360036U
#define DSI144_TOTAL           0x0A4F0267U
#define DSI144_ACTIVE_HSYNC    0x00100000U
#define DSI144_ACTIVE_VSYNC    0x00020000U

#define INTF144_HSYNC_CTL      0x02680010U
#define INTF144_VSYNC_PERIOD   0x0018D080U
#define INTF144_VSYNC_PULSE    0x000004D0U
#define INTF144_V_START        0x000081F0U
#define INTF144_V_END          0x001891EFU
#define INTF144_DISPLAY_HCTL   0x023F0040U
#define INTF144_DATA_HCTL      0x017F0040U
#define INTF144_FETCH_START    0x0018CD19U

#define DSI_PLL_LOCKED         BIT0

STATIC BOOLEAN mMojitoDisplayTimingDone;

STATIC
VOID
MojitoDsiTiming144 (
  IN UINT64  Base
  )
{
  MmioWrite32 ((UINTN)Base + DSI_ACTIVE_H,          DSI144_ACTIVE_H);
  MmioWrite32 ((UINTN)Base + DSI_ACTIVE_V,          DSI144_ACTIVE_V);
  MmioWrite32 ((UINTN)Base + DSI_TOTAL,             DSI144_TOTAL);
  MmioWrite32 ((UINTN)Base + DSI_ACTIVE_HSYNC,      DSI144_ACTIVE_HSYNC);
  MmioWrite32 ((UINTN)Base + DSI_ACTIVE_VSYNC_HPOS, 0);
  MmioWrite32 ((UINTN)Base + DSI_ACTIVE_VSYNC_VPOS, DSI144_ACTIVE_VSYNC);
  // Vendor sequence after every video timing update.
  MmioWrite32 ((UINTN)Base + DSI_HS_TIMER_CTRL, 0x0003FD08U);
  MmioWrite32 ((UINTN)Base + DSI_MISR_VIDEO_CTRL, 0x00010100U);
  MmioWrite32 ((UINTN)Base + DSI_TIMING_FLUSH, 1);
  MemoryFence ();
}

STATIC
VOID
MojitoIntfTiming144 (
  IN UINT64  Base
  )
{
  // Keep INTF_CONFIG (programmable fetch enable) and INTF_CONFIG2
  // (widebus + DSC + data HCTL) as inherited; only rewrite geometry.
  MmioWrite32 ((UINTN)Base + INTF_HSYNC_CTL,        INTF144_HSYNC_CTL);
  MmioWrite32 ((UINTN)Base + INTF_VSYNC_PERIOD_F0,  INTF144_VSYNC_PERIOD);
  MmioWrite32 ((UINTN)Base + INTF_VSYNC_PULSE_F0,   INTF144_VSYNC_PULSE);
  MmioWrite32 ((UINTN)Base + INTF_DISPLAY_V_START,  INTF144_V_START);
  MmioWrite32 ((UINTN)Base + INTF_DISPLAY_V_END,    INTF144_V_END);
  MmioWrite32 ((UINTN)Base + INTF_DISPLAY_HCTL,     INTF144_DISPLAY_HCTL);
  MmioWrite32 ((UINTN)Base + INTF_DISPLAY_DATA_HCTL, INTF144_DATA_HCTL);
  MmioWrite32 ((UINTN)Base + INTF_PROG_FETCH_START, INTF144_FETCH_START);
  MemoryFence ();
}

EFI_STATUS
EFIAPI
MojitoDisplayTimingInit (
  VOID
  )
{
  UINT32  StatusWord;

  if (mMojitoDisplayTimingDone) {
    return EFI_SUCCESS;
  }
  mMojitoDisplayTimingDone = TRUE;

  // Stop both DPU video timing engines so the new shadow timing values latch
  // when they are re-enabled.  The DSI links and panel stay powered.
  MmioWrite32 ((UINTN)MDSS_INTF1_BASE + INTF_TIMING_ENGINE_EN, 0);
  MmioWrite32 ((UINTN)MDSS_INTF2_BASE + INTF_TIMING_ENGINE_EN, 0);
  MemoryFence ();
  gBS->Stall (2000);

  MojitoDsiTiming144 (MDSS_DSI0_BASE);
  MojitoDsiTiming144 (MDSS_DSI1_BASE);
  MojitoIntfTiming144 (MDSS_INTF1_BASE);
  MojitoIntfTiming144 (MDSS_INTF2_BASE);
  gBS->Stall (1000);

  MmioWrite32 ((UINTN)MDSS_INTF1_BASE + INTF_TIMING_ENGINE_EN, 1);
  MmioWrite32 ((UINTN)MDSS_INTF2_BASE + INTF_TIMING_ENGINE_EN, 1);
  MemoryFence ();
  gBS->Stall (5000);

  // Retune the master DSI PHY PLL (PHY1 uses the external master PLL path).
  // Same sequence as dsi_pll_commit(); the PLL stays locked.
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_CORE_INPUT_OVERRIDE, 0x12);
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_DECIMAL_DIV_START, 0x1A);
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_FRAC_DIV_LOW, 0xD5);
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_FRAC_DIV_MID, 0xB8);
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_FRAC_DIV_HIGH, 0x02);
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_LOCKDET_RATE, 0x40);
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_LOCK_DELAY, 0x06);
  MmioWrite32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_CMODE, 0x00);
  MemoryFence ();
  gBS->Stall (2000);

  StatusWord = MmioRead32 ((UINTN)MDSS_DSI_PLL0_BASE + DSI_PLL_COMMON_STATUS_ONE);
  DEBUG ((
    DEBUG_WARN,
    "MOJITO_DISPLAY_TIMING 3840x2560@144Hz pll_status=0x%x active_lines=%u\n",
    StatusWord,
    2640U
    ));
  return (StatusWord & DSI_PLL_LOCKED) != 0 ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}
