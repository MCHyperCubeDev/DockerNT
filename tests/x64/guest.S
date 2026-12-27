// A self-contained PE32+ fixture; no proprietary DLLs or import table.
// Entry is called with the Microsoft x64 ABI by native_probe.cpp.
.text
.globl entry
.globl NtWebNTProbe
entry:
    subq $0x38, %rsp
    // Read the TEB self-pointer via GS, and then its test marker.
    movq %gs:0x30, %rax
    cmpq $0x7135, 0x58(%rax)
    jne .Lbad
    movq $11, %rcx
    movq $22, %rdx
    movq $33, %r8
    movq $44, %r9
    movq $55, 0x20(%rsp)
    movq $66, 0x28(%rsp)
    call NtWebNTProbe
    cmpq $231, %rax
    jne .Lbad
    call NtWebNTUnknown
    movl $0xc0000002, %edx
    cmpq %rdx, %rax
    jne .Lbad
    movl $0x7135, %eax
    addq $0x38, %rsp
    ret
.Lbad:
    xorl %eax, %eax
    addq $0x38, %rsp
    ret
NtWebNTProbe:
    .byte 0x4c, 0x8b, 0xd1
    movl $0x4321, %eax
    syscall
    ret
.globl NtWebNTUnknown
NtWebNTUnknown:
    .byte 0x4c, 0x8b, 0xd1
    movl $0x4322, %eax
    syscall
    ret
