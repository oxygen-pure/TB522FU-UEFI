/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* mojito boot selector image: fully position-relative blob.
 * NOLOAD .bss/.stack live inside the zero-filled slot the assembler reserves,
 * so no file bytes are needed for them. */
ENTRY(_Start)
SECTIONS {
  . = 0;
  .text : { KEEP(*(.text.entry)) *(.text*) }
  .rodata : ALIGN(16) { *(.rodata*) }
  .data : ALIGN(16) { *(.data*) }
  .bss (NOLOAD) : ALIGN(16) { *(.bss*) *(COMMON) }
  . = ALIGN(16);
  .stack (NOLOAD) : {
    __stack_start = .;
    . += 8192;
    __stack_end = .;
  }
  __image_end = .;
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
