/* mojito combined-boot BootShim: same handoff ABI as the product shim, plus
 * a SUNUEFI-EMBEDv1 record so the product core can load the APPv1 payload
 * carried inside the combined kernel image (v4 ignores the boot ramdisk).
 *
 * Layout assumptions (the assembler patches the four zero quads):
 *   0x18  SHIM_KERNEL_OFF  _Head offset inside the kernel image
 *   0x20  APP_DELTA        AppStart - _Head
 *   0x28  APP_SPAN         sizeof(APP_HEADER)+app bytes
 *   0x30  EMBED_FLAG       1 = write the EMBEDv1 record
 *
 * The EMBED record lives at 0xA7FFF100 and is read by
 * PianoProductPayload.c Embedded() (version 2, BootTarget 0).
 */
/* SPDX-License-Identifier: BSD-2-Clause-Patent */
_Head:
  adr x1, _Payload
  b _Start
  .quad FD_BASE
  .quad FD_SIZE
  .quad 0
  .quad 0
  .quad 0
  .quad 0
  .ascii "ARM\x64"
  .long 0
_Start:
  // --- SUNUEFI-EMBEDv1 record -------------------------------------------
  adr x20, _Head
  ldr x21, [x20, #48]        // EMBED_FLAG (last zero quad)
  cbz x21, .Lclear_embed
  ldr x22, [x20, #24]        // SHIM_KERNEL_OFF
  ldr x23, [x20, #32]        // APP_DELTA
  ldr x24, [x20, #40]        // APP_SPAN
  sub x25, x20, x22          // ImageBase = _Head - SHIM_KERNEL_OFF
  add x26, x20, x23          // AppStart  = _Head + APP_DELTA
  ldr x27, =0xA7FFF100
  ldr x28, =0x2D494645554E5553
  str x28, [x27]             // "SUNUEFI-"
  ldr x28, =0x0031764445424D45
  str x28, [x27, #8]         // "MBEDv1\0"
  mov w28, #1
  str w28, [x27, #16]        // Version = 1 (v1 requires BootTarget == 0)
  mov w28, #64
  str w28, [x27, #20]        // HeaderBytes = 64
  str x26, [x27, #24]        // AppStart
  str x24, [x27, #32]        // AppSpan
  str x25, [x27, #40]        // ImageBase
  add x28, x23, x24          // ImageBytes = APP_DELTA + APP_SPAN + SHIM_KERNEL_OFF
  add x28, x28, x22
  str x28, [x27, #48]
  str xzr, [x27, #56]        // BootTarget = 0 (SimpleInit)
  b .Lembed_done
.Lclear_embed:
  // Product-only entry: invalidate any record from an earlier boot.
  ldr x10, =0xA7FFF100
  cmp x3, x10
  b.eq .Lembed_done
  stp xzr, xzr, [x10]
  stp xzr, xzr, [x10, #16]
  stp xzr, xzr, [x10, #32]
  stp xzr, xzr, [x10, #48]
.Lembed_done:
  // --- original handoff record ------------------------------------------
  ldr x7, =0xA7FFF000
  ldr x8, =0x534E554546494448
  stp x8, x0, [x7]
  mrs x9, CurrentEL
  str x9, [x7, #16]
  ldr x8, =0x314A424F544F4F42
  str x8, [x7, #24]
  mov w8, #1
  str w8, [x7, #32]
  mov w8, #144
  str w8, [x7, #36]
  stp xzr, xzr, [x7, #40]
  stp xzr, xzr, [x7, #56]
  stp xzr, xzr, [x7, #72]
  stp xzr, xzr, [x7, #88]
  stp xzr, xzr, [x7, #104]
  stp xzr, xzr, [x7, #120]
  str xzr, [x7, #136]
  mov x10, sp
  str x10, [x7, #96]
  adr x10, _Head
  str x10, [x7, #56]
  adr x11, _Payload
  sub x11, x11, x10
  str x11, [x7, #64]
  str x1, [x7, #72]
  ldr x10, =FD_BASE
  str x10, [x7, #80]
  ldr x10, =FD_SIZE
  str x10, [x7, #88]
  adr x10, _Start
  str x10, [x7, #136]
  mov x11, #12
  cmp x9, #4
  b.ne .Lmetadata_done
  // Only the already-established EL1 path reads EL1 system registers.
  mrs x10, cntvct_el0
  str x10, [x7, #40]
  mrs x10, cntfrq_el0
  str x10, [x7, #48]
  mrs x10, vbar_el1
  str x10, [x7, #104]
  mrs x10, sctlr_el1
  str x10, [x7, #112]
  mov x11, #62
.Lmetadata_done:
  str x11, [x7, #120]
  mov x4, x1
  ldr x5, =FD_BASE
  cmp x4, x5
  b.eq .Lcopy_done
  orr x11, x11, #64
  str x11, [x7, #120]
  ldr x6, =FD_SIZE
.Lcopy:
  ldp x2, x3, [x4], #16
  stp x2, x3, [x5], #16
  subs x6, x6, #16
  b.ne .Lcopy
.Lcopy_done:
  ldr x11, [x7, #120]
  orr x11, x11, #1
  str x11, [x7, #120]
  // Same CRC32 layout as PianoColdHandoffCrc; CRC/reserved words remain zero
  // until this loop completes. No permission or randomness is claimed.
  mov x12, x7
  mov x13, #144
  mov w10, #-1
  mov w16, #0x8320
  movk w16, #0xedb8, lsl #16
.Lcrc_byte:
  ldrb w14, [x12], #1
  eor w10, w10, w14
  mov w15, #8
.Lcrc_bit:
  tst w10, #1
  lsr w10, w10, #1
  b.eq .Lcrc_next
  eor w10, w10, w16
.Lcrc_next:
  subs w15, w15, #1
  b.ne .Lcrc_bit
  subs x13, x13, #1
  b.ne .Lcrc_byte
  mvn w10, w10
  str w10, [x7, #128]
  dsb sy
  ldr x5, =FD_BASE
  br x5
.text
.ltorg
.align 4
_Payload:
