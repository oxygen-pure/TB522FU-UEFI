// ARM64 MSVC /GS and interlocked helpers for linking vhfkm.lib with clang-19
.text
.global __security_push_cookie
.global __security_pop_cookie
.global _InterlockedCompareExchange
.global _InterlockedDecrement
.global _InterlockedExchange

__security_push_cookie:
    adrp x16, __security_cookie
    ldr  x16, [x16, :lo12:__security_cookie]
    mov  x17, sp
    eor  x16, x16, x17
    str  x16, [sp, #-16]!
    ret

__security_pop_cookie:
    ldr  x16, [sp], #16
    mov  x17, sp
    eor  x16, x16, x17
    adrp x17, __security_cookie
    ldr  x17, [x17, :lo12:__security_cookie]
    cmp  x16, x17
    b.ne 1f
    ret
1:
    mov  x0, #2 // FAST_FAIL_STACK_COOKIE_CHECK_FAILURE
    brk  #0xF003

// LONG _InterlockedCompareExchange(LONG volatile *Dest [x0], LONG Exch [w1], LONG Comp [w2])
_InterlockedCompareExchange:
1:
    ldaxr w3, [x0]
    cmp   w3, w2
    b.ne  2f
    stlxr w4, w1, [x0]
    cbnz  w4, 1b
    mov   w0, w3
    ret
2:
    clrex
    mov   w0, w3
    ret

// LONG _InterlockedDecrement(LONG volatile *Addend [x0])
_InterlockedDecrement:
1:
    ldaxr w1, [x0]
    sub   w1, w1, #1
    stlxr w2, w1, [x0]
    cbnz  w2, 1b
    mov   w0, w1
    ret

// LONG _InterlockedExchange(LONG volatile *Target [x0], LONG Value [w1])
_InterlockedExchange:
1:
    ldaxr w2, [x0]
    stlxr w3, w1, [x0]
    cbnz  w3, 1b
    mov   w0, w2
    ret

.global _byteswap_ulong
.global _byteswap_ushort
_byteswap_ulong:
    rev w0, w0
    ret
_byteswap_ushort:
    rev16 w0, w0
    ret
