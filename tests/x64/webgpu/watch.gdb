# What ends a process that ends without a word: sudo gdb -q -nx -batch -p PID -x watch.gdb
set pagination off
set confirm off
set print frame-arguments scalars
handle all nostop noprint pass
handle SIGSEGV SIGABRT SIGBUS SIGILL SIGFPE SIGPIPE SIGTERM stop print pass
catch syscall exit_group
set $n = 0
while $n < 40
  continue
  bt 30
  info registers rip rsp rax rdi rsi rdx rcx
  x/3i $rip
  set $n = $n + 1
end
