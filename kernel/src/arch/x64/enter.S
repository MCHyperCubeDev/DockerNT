// Prototype native x64 entry bridge. System V arguments: RDI = entry address,
// RSI = top of an owned guest stack. Windows ABI: 16-byte call alignment and
// 32-byte home space. The guest obeys the Microsoft nonvolatile-register ABI.
// This callable test entry is not yet the Windows LdrInitializeThunk path.
.text
.globl pn_x64_call_entry
.type pn_x64_call_entry,@function
pn_x64_call_entry:
    push %r12
    mov %rsp, %r12
    mov %rsi, %rsp
    and $-16, %rsp
    sub $32, %rsp
    call *%rdi
    mov %r12, %rsp
    pop %r12
    ret
.size pn_x64_call_entry, .-pn_x64_call_entry
.section .note.GNU-stack,"",@progbits

// System V input: RDI entry, RSI guest stack, RDX/RCX/R8/R9 arguments.
// Enter a native Windows function with up to four integer/pointer arguments.
.text
.globl pn_x64_call4
.type pn_x64_call4,@function
pn_x64_call4:
    push %r12
    mov %rsp,%r12
    mov %rsi,%rsp
    and $-16,%rsp
    sub $32,%rsp
    mov %rdi,%r11
    mov %rcx,%r10
    mov %rdx,%rcx
    mov %r10,%rdx
    call *%r11
    mov %r12,%rsp
    pop %r12
    ret
.size pn_x64_call4,.-pn_x64_call4
