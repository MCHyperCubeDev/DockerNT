#!/usr/bin/env bash
# What became of WSL and the container, when a test in it failed.
uptime -s; uptime
free -m
df -h / /mnt/c
docker ps -a
docker inspect -f '{{json .State}}' webnt
docker exec webnt tail -c 1500 /data/install.txt || docker run --rm --entrypoint tail -v webnt-data:/data webnt -c 1500 /data/install.txt
dmesg | tail -60
journalctl --list-boots | tail -4
journalctl -b -1 -n 60 --no-pager
exit 0
