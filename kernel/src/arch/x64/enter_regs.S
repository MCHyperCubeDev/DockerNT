// void pn_enter(const Start*): loads the registers arch/cpu.hpp's Start names and jumps to Windows code.
    .text
    .globl pn_enter
    .type pn_enter, @function
pn_enter:
    // What Windows gives every thread: all floating point exceptions masked, 53 bits for the x87 unit.
    subq    $8, %rsp
    movl    $0x1F80, (%rsp)
    ldmxcsr (%rsp)
    fninit
    movl    $0x27F, (%rsp)
    fldcw   (%rsp)
    cld
    movq    %rdi, %rax
    cmpb    $0, pn_fs_mode(%rip)
    je      1f
    // 32-bit code needs the data segments, which 64-bit Linux programs start without, and FS for its TEB.
    movl    $0x2B, %ecx
    movl    %ecx, %ds
    movl    %ecx, %es
    movl    %gs:0x3FE8, %ecx
    movl    %ecx, %fs
    testb   $4, pn_fs_mode(%rip)
    jz      1f
    movq    %gs:0x3FE0, %rcx
    wrfsbase %rcx
1:
    movq    0(%rax), %rcx
    movq    8(%rax), %rdx
    movq    16(%rax), %r8
    movq    24(%rax), %r9
    movq    80(%rax), %rbp
    movq    64(%rax), %rsp
    movq    72(%rax), %rax
    xorl    %ebx, %ebx
    xorl    %esi, %esi
    xorl    %edi, %edi
    xorl    %r10d, %r10d
    xorl    %r11d, %r11d
    xorl    %r12d, %r12d
    xorl    %r13d, %r13d
    xorl    %r14d, %r14d
    xorl    %r15d, %r15d
    jmp     *%rax
    .size pn_enter, .-pn_enter

// Every signal's handler: void pn_signal(int, siginfo_t*, void*). In a thread with 32-bit code FS may be the program's when it comes.
// The kernel's own code needs its thread's there, even for the entry of a function. cpu.cpp has the whole story, and the meaning of
// pn_fs_mode and of the offsets from the TEB. Neither FS nor GS can be relied on: Windows code may load both. The thread's signal
// stack knows its TEB (trap.cpp's set_signal_stack). A signal may come in the middle of this: it finds FS the program's or not, and
// leaves it so; Linux says it has no signal stack then, but it runs on it.
    .globl pn_signal
    .type pn_signal, @function
pn_signal:
    leaq    pn_handlers(%rip), %rax
    movslq  %edi, %rcx
    movq    (%rax,%rcx,8), %rax
    cmpb    $0, pn_fs_mode(%rip)
    jne     1f
0:  jmp     *%rax
1:  testb   $2, pn_fs_mode(%rip)
    jz      2f
    rdfsbase %rcx
    testq   %rcx, %rcx
    jz      3f
    cmpq    (%rcx), %rcx            // the thread's data of Linux' libraries begins with its own address, a TEB does not
    je      0b
    jmp     3f
2:  movl    %fs, %ecx
    testw   %cx, %cx
    jz      0b
3:  pushq   %rbx
    movq    16(%rdx), %rbx          // uc_stack.ss_sp
    testq   %rbx, %rbx
    jnz     4f
    movq    %rsp, %rbx
    andq    $-0x80000, %rbx         // kAltStack
4:  movq    (%rbx), %rbx            // the TEB
    testb   $2, pn_fs_mode(%rip)
    jz      6f
    // What the program did to them is for take_over to know.
    leaq    0x2000(%rbx), %r8
    rdfsbase %rcx
    cmpq    %r8, %rcx
    je      5f
    movb    $1, 0x3FF8(%rbx)
5:  movq    0x3FF0(%rbx), %rcx
    wrfsbase %rcx
    rdgsbase %rcx
    cmpq    %rbx, %rcx
    je      8f
    movb    $1, 0x3FF8(%rbx)
    xorl    %ecx, %ecx
    movl    %ecx, %gs
    wrgsbase %rbx
    jmp     8f
6:  pushq   %rdi                    // Linux sets the base, and the selector to 0
    pushq   %rsi
    pushq   %rdx
    pushq   %rax
    movl    %fs, %ecx
    cmpw    0x3FE8(%rbx), %cx
    je      7f
    movb    $1, 0x3FF8(%rbx)
7:  movl    $0x1002, %edi           // ARCH_SET_FS
    movq    0x3FF0(%rbx), %rsi
    movl    $158, %eax              // arch_prctl
    syscall
    movl    %gs, %ecx
    testw   %cx, %cx
    jz      9f
    movb    $1, 0x3FF8(%rbx)
    movl    $0x1001, %edi           // ARCH_SET_GS
    movq    %rbx, %rsi
    movl    $158, %eax
    syscall
9:  popq    %rax
    popq    %rdx
    popq    %rsi
    popq    %rdi
8:  call    *%rax
    movl    0x3FE8(%rbx), %ecx
    movl    %ecx, %fs
    testb   $4, pn_fs_mode(%rip)
    jz      5f
    movq    0x3FE0(%rbx), %rcx
    wrfsbase %rcx
5:  popq    %rbx
    ret
    .size pn_signal, .-pn_signal

    .section .note.GNU-stack,"",@progbits
