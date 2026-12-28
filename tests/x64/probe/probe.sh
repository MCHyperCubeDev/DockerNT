#!/bin/sh
# Each step is a process of its own, and its end is said: one that is killed does not take the others with it.
echo "probe 1"
echo "user $(id -u), linux $(uname -r), $(grep -c ^processor /proc/cpuinfo) processors"
grep -E '^(Name|Uid|Gid|TracerPid|NoNewPrivs|Seccomp|Seccomp_filters|CapEff|CapBnd):' /proc/self/status | tr '\t\n' ' ;'; echo
echo "variables: $(env | sed -n 's/^\([A-Za-z_][A-Za-z0-9_]*\)=.*/\1/p' | tr '\n' ' ')"  # their names only: one is the password
echo "preloaded: ${LD_PRELOAD:-nothing}, libraries: ${LD_LIBRARY_PATH:-as usual}"
echo "first process: $(tr '\0' ' ' < /proc/1/cmdline 2>/dev/null | cut -c1-100)"
grep -E ' (/|/data|/tmp|/proc|/dev/shm|/home/container) ' /proc/mounts | cut -c1-160
ls -ld / /data /tmp /dev/shm 2>&1
: > /data/probe.txt && echo "/data can be written" && rm /data/probe.txt

step() {
    name=$1
    shift
    echo "-- $name"
    timeout 60 "$@" 2>&1 < /dev/null
    status=$?
    [ $status = 0 ] && echo "   works" || echo "   FAILED with $status"
}
libraries=/ubuntu/usr/lib/x86_64-linux-gnu
loader=$libraries/ld-linux-x86-64.so.2
step "Ubuntu's loader" $loader --version
step "Ubuntu's bash by its loader" $loader --library-path $libraries /ubuntu/usr/bin/bash -c 'echo "   bash $BASH_VERSION"'
step "Ubuntu's bash" env LD_LIBRARY_PATH=$libraries /ubuntu/usr/bin/bash -c 'echo "   bash $BASH_VERSION"'
step "Ubuntu's bash without rseq" env GLIBC_TUNABLES=glibc.pthread.rseq=0 LD_LIBRARY_PATH=$libraries /ubuntu/usr/bin/bash -c 'echo "   bash $BASH_VERSION"'
step "Ubuntu's bash in a folder as root" chroot /ubuntu /bin/bash -c 'echo "   bash $BASH_VERSION"'
step "a static program, and what Windows programs need" /opt/webnt/pocketnt --check /data
echo "The probe has ended. Copy all of this."
sleep 3600
