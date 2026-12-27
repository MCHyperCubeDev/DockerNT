.text
.globl fixture_entry
.globl RelocatedRead
fixture_entry:
    ret
RelocatedRead:
    movq pointer(%rip),%rax
    movq (%rax),%rax
    ret
.data
value:
    .quad 0x123456789abcdef0
pointer:
    .quad value
