#!/usr/bin/env bash
# [for now] Why a 32-bit program cannot create a service.
cd "$1"
go() {  # name, program...
    local n=$1; shift
    POCKETNT_HRTRACE=services.exe,sechost.dll timeout -s KILL 60 ./pocketnt --root rootfs --log out/$n.log -vv --no-console "$@" > out/$n.txt 2>&1 < /dev/null
    echo "=== $n: exit $?"; tr -d '\0\r' < out/$n.txt | head -20
}
narrow='C:\Windows\SysWOW64\sc.exe'
go native sc.exe create n64 binPath= 'C:\Windows\System32\cmd.exe'
go narrow "$narrow" create n32 binPath= 'C:\Windows\SysWOW64\cmd.exe'
go narrowquery "$narrow" qc rpcss
for n in native narrow; do
    echo "######## $n"
    wc -l out/$n.log
    svc=$(grep -m1 -oE '^<[0-9]+> \[boot\] C:\\Windows\\[Ss]ystem32\\services.exe mapped' out/$n.log | grep -oE '^<[0-9]+>'); echo "services.exe is $svc"
    sc=$(grep -m1 -oE '^<[0-9]+> \[boot\] C:\\Windows\\[A-Za-z0-9]+\\sc.exe mapped' out/$n.log | grep -oE '^<[0-9]+>'); echo "sc.exe is $sc"
    grep -nE 'c00000bb|80070032|\[hr\]' out/$n.log | cut -c1-220 | tail -60
    echo "-- the end of both"
    grep -E "^($svc|$sc)" out/$n.log | tail -700 | cut -c1-240
done
