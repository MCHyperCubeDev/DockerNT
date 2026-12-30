#!/usr/bin/env bash
# Installs Ubuntu's packages on a computer of GitHub Actions: scripts/ci_packages.sh PACKAGE...
# The mirror there sometimes gives 100 kB/s, which has cost whole runs their time: then Ubuntu's own server is asked.
set -euo pipefail
get() {
    sudo timeout -k 5 "$1" apt-get update -q -o Acquire::http::Timeout=15 -o Acquire::Retries=2 &&
        sudo timeout -k 5 "$2" apt-get install -y -q --download-only -o Acquire::http::Timeout=15 -o Acquire::Retries=2 "${packages[@]}"
}
packages=("$@")
if ! get 60 120; then
    echo "the mirror is too slow: from archive.ubuntu.com"
    if [ -f /etc/apt/apt-mirrors.txt ]; then
        printf 'http://archive.ubuntu.com/ubuntu/\tpriority:1\nhttp://security.ubuntu.com/ubuntu/\tpriority:2\n' | sudo tee /etc/apt/apt-mirrors.txt > /dev/null
    fi
    get 180 420 || get 180 420
fi
sudo apt-get install -y -q "${packages[@]}"  # they are here already: this is not to be stopped halfway
