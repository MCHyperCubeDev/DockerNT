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

    .section .note.GNU-stack,"",@progbits
