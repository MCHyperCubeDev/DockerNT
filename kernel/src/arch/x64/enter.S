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

// System V: entry and stack in RDI/RSI, a1..a4 in registers, a5/a6 on host stack.
// Microsoft x64: a1..a4 in RCX/RDX/R8/R9, a5/a6 above the 32-byte home space.
.globl pn_x64_call6
.type pn_x64_call6,@function
pn_x64_call6:
    mov 8(%rsp),%rax
    mov 16(%rsp),%r11
    push %r12
    mov %rsp,%r12
    mov %rsi,%rsp
    and $-16,%rsp
    sub $48,%rsp
    mov %rax,32(%rsp)
    mov %r11,40(%rsp)
    mov %rdi,%r11
    mov %rcx,%r10
    mov %rdx,%rcx
    mov %r10,%rdx
    call *%r11
    mov %r12,%rsp
    pop %r12
    ret
.size pn_x64_call6,.-pn_x64_call6

// Production initial-thread bridge: restore Windows AMD64 CONTEXT integer
// registers onto the guest stack; GS is already the thread's TEB.
// The context is from our kernel, not a host ucontext_t.
.globl pn_x64_enter_context
.type pn_x64_enter_context,@function
pn_x64_enter_context:
    mov %rdi,%r11
    mov 0x98(%r11),%rsp
    pushq 0xf8(%r11)
    mov 0x78(%r11),%rax
    mov 0x80(%r11),%rcx
    mov 0x88(%r11),%rdx
    mov 0x90(%r11),%rbx
    mov 0xa0(%r11),%rbp
    mov 0xa8(%r11),%rsi
    mov 0xb0(%r11),%rdi
    mov 0xb8(%r11),%r8
    mov 0xc0(%r11),%r9
    mov 0xc8(%r11),%r10
    mov 0xd8(%r11),%r12
    mov 0xe0(%r11),%r13
    mov 0xe8(%r11),%r14
    mov 0xf0(%r11),%r15
    mov 0xd0(%r11),%r11
    ret
.size pn_x64_enter_context,.-pn_x64_enter_context
