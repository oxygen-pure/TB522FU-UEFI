.text
.global MjtRefreshSetterTrampoline
.align 2
MjtRefreshSetterTrampoline:
    stp x29, x30, [sp, #-32]!
    bl MjtRefreshHook
    ldp x29, x30, [sp], #32
    ret
