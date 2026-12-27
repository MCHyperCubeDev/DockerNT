.text
.globl fixture_entry
.globl RelocatedRead
.globl Sum6
fixture_entry:
    ret
RelocatedRead:
    movq pointer(%rip),%rax
    movq (%rax),%rax
    ret
Sum6:
    movq %rcx,%rax
    addq %rdx,%rax
    addq %r8,%rax
    addq %r9,%rax
    addq 0x28(%rsp),%rax
    addq 0x30(%rsp),%rax
    ret
.data
value:
    .quad 0x123456789abcdef0
pointer:
    .quad value
