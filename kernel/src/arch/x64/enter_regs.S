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
// pn_fs_mode and of the offsets from GS. A signal may come in the middle of this: it finds FS the program's or not, and leaves it so.
    .globl pn_signal
    .type pn_signal, @function
pn_signal:
    leaq    pn_handlers(%rip), %rax
    movslq  %edi, %rcx
    movq    (%rax,%rcx,8), %rax
    cmpb    $0, pn_fs_mode(%rip)
    jne     1f
0:  jmp     *%rax
1:  movl    %fs, %ecx
    testw   %cx, %cx
    jz      0b                      // a thread without Windows code, or before and after it
    testb   $2, pn_fs_mode(%rip)
    jz      2f
    rdfsbase %r8
    cmpq    %gs:0x3FF0, %r8
    je      0b                      // it came while a handler ran, which has FS already
2:  pushq   %rbx
    movl    %ecx, %ebx
    testb   $2, pn_fs_mode(%rip)
    jz      3f
    movq    %gs:0x3FF0, %rcx
    wrfsbase %rcx
    call    *%rax
    jmp     4f
3:  pushq   %rdi                    // Linux sets the base, and the selector to 0
    pushq   %rsi
    pushq   %rdx
    pushq   %rax
    movl    $0x1002, %edi           // ARCH_SET_FS
    movq    %gs:0x3FF0, %rsi
    movl    $158, %eax              // arch_prctl
    syscall
    popq    %rax
    popq    %rdx
    popq    %rsi
    popq    %rdi
    call    *%rax
4:  movl    %ebx, %fs
    testb   $4, pn_fs_mode(%rip)
    jz      5f
    movq    %gs:0x3FE0, %rcx
    wrfsbase %rcx
5:  popq    %rbx
    ret
    .size pn_signal, .-pn_signal

    .section .note.GNU-stack,"",@progbits
