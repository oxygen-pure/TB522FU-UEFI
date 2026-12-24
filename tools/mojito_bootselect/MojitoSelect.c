// SPDX-License-Identifier: BSD-2-Clause-Patent
// mojito early startup picker: persisted request page + per-boot key choice.
// Freestanding (EL1, MMU off); no EDK2, no libc, no PMIC writes.
#include <stdint.h>

#define PIANO_BOOT_REQUEST_NONE 0U
#define PIANO_BOOT_REQUEST_LINUX 2U

#ifndef MOJITO_SPAN
#define MOJITO_SPAN 37552128ULL
#endif

unsigned PianoEarlyChoose(const void *Fdt, unsigned DefaultTarget);

#ifdef MOJITO_UEFI_ONLY
// Reference plan B (WOA-only): boot straight to UEFI on every power-on.
// No Android fallback, no request page dependency, no startup picker screen.
int MojitoSelectEntry(const void *Fdt, uint64_t Base) {
  (void)Fdt;
  (void)Base;
  return 1;
}
#else
static int RequestUefi(uint64_t Base) {
  const volatile uint8_t *Page;
  uint32_t Target;
  static const char Magic[8] = { 'M', 'O', 'J', 'R', 'E', 'Q', '1', 0 };
  Page = (const volatile uint8_t *)(uintptr_t)(Base + MOJITO_SPAN);
  for (unsigned I = 0; I < 8; ++I) {
    if (Page[I] != (uint8_t)Magic[I]) {
      return 0;
    }
  }
  Target = (uint32_t)Page[8] | ((uint32_t)Page[9] << 8) |
           ((uint32_t)Page[10] << 16) | ((uint32_t)Page[11] << 24);
  return Target == 1U;
}

// Returns 0 = Android, 1 = UEFI.
int MojitoSelectEntry(const void *Fdt, uint64_t Base) {
  unsigned DefaultTarget = RequestUefi(Base) ? PIANO_BOOT_REQUEST_LINUX
                                             : PIANO_BOOT_REQUEST_NONE;
  unsigned Selected = PianoEarlyChoose(Fdt, DefaultTarget);
  return Selected != PIANO_BOOT_REQUEST_NONE;
}
#endif

// No piano trace ring on mojito (0xA3500000 is the display demura region).
void PianoBootSelectTrace(unsigned Stage, uint64_t Base, uint64_t Dtb) {
  (void)Stage;
  (void)Base;
  (void)Dtb;
}
