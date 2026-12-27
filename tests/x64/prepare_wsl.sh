#!/usr/bin/env bash
# Docker in the WSL of a runner, and what there is to know about it.
set -euo pipefail
uname -r
echo "ptrace_scope $(cat /proc/sys/kernel/yama/ptrace_scope)"
free -m
mount | grep /mnt/c
apt-get update -q >/dev/null
apt-get install -y -q docker.io python3-pil >/dev/null
for _ in $(seq 60); do
    docker info -f '{{.OSType}} {{.Architecture}} {{.SecurityOptions}}' && exit
    sleep 1
done
exit 1
