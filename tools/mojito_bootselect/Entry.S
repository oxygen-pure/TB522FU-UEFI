/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* mojito boot selector entry.
 *
 * Entered from the patched stock kernel code1 branch (EL1, MMU off).  Keeps
 * x0-x3 (FDT/DTB handoff) and DAIF intact, runs the picker on a private stack,
 * then jumps to the original Android stext or to the combined BootShim.
 *
 * Build-time constants (kernel-relative):
 *   MOJITO_SEL_KREL   offset of _Start inside the kernel image
 *   MOJITO_STEXT      original kernel text entry
 *   MOJITO_SHIM_KREL  combined BootShim offset
 */
.section .text.entry,"ax",%progbits
.global _Start
.type _Start,%function
_Start:
  mov x19, x0
  mov x20, x1
  mov x21, x2
  mov x22, x3
  mov x23, sp
  mrs x24, daif
  msr daifset, #15
  adr x9, __stack_end
  mov sp, x9
  adr x0, _Start
  ldr x1, =MOJITO_SEL_KREL
  sub x0, x0, x1
  mov x1, x0
  mov x0, x19
  bl MojitoSelectEntry
  mov x9, x0
  msr daif, x24
  mov sp, x23
  mov x0, x19
  mov x1, x20
  mov x2, x21
  mov x3, x22
  adr x10, _Start
  ldr x11, =MOJITO_SEL_KREL
  sub x10, x10, x11
  cbnz x9, .Luefi
  ldr x11, =MOJITO_STEXT
  add x10, x10, x11
  br x10
.Luefi:
  ldr x11, =MOJITO_SHIM_KREL
  add x10, x10, x11
  br x10
1:
  wfe
  b 1b
.size _Start, .-_Start

/* ProductSplash uses these through the freestanding renderer. */
.section .note.GNU-stack,"",%progbits
