#!/usr/bin/env bash
# Runs the desktop in Docker, on Linux or in WSL.
#   ./webnt.sh [start|stop|reinstall|uninstall] [--source download|local|FILE] [--port 8080] [--language zh-CN]
# Where Windows comes from the first time: download, the default on Linux, is 6 GB from Microsoft; local, in WSL, takes the files
# of the Windows around it, read-only; FILE is an ISO, ESD or WIM file.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
image=webnt volume=webnt-data name=webnt
# Nothing the containers do needs a privilege. Docker's own filter of system calls stays on.
limits=(--cap-drop ALL --security-opt no-new-privileges)
command=start source='' port=8080 language=${LC_ALL:-${LC_MESSAGES:-${LANG:-en_US}}}
usage() { sed -n '3,5s/^# *//p' "$0"; exit "$1"; }
while (($#)); do
    case $1 in
    start | stop | reinstall | uninstall) command=$1 ;;
    --source | --port | --language)
        [[ $# -ge 2 ]] || usage 2
        printf -v "${1#--}" %s "$2"
        shift
        ;;
    -h | --help | help) usage 0 ;;
    *) usage 2 ;;
    esac
    shift
done
language=${language%%.*} language=${language/_/-}
[[ $language == ??-* ]] || language=en-US
zh=''; [[ $language == zh* ]] && zh=1
say() { if [[ $zh ]]; then echo "$2"; else echo "$1"; fi; }
die() { say "$@" >&2; exit 1; }

check_docker() {
    command -v docker >/dev/null || die 'Docker is missing: https://docs.docker.com/engine/install/' '没有找到 Docker，请先安装：https://docs.docker.com/engine/install/'
    local os
    os=$(docker info -f '{{.OSType}}/{{.Architecture}}' 2>&1) || die "Docker does not answer: $os" "Docker 没有响应：$os"
    [[ $os == linux/x86_64 ]] || die "This takes x64 Linux; Docker is on $os." "需要 x64 Linux，当前 Docker 是 $os。"
}

load_image() {
    if [[ -f $here/webnt-image.tar.gz ]]; then docker load -q -i "$here/webnt-image.tar.gz" >/dev/null
    else docker image inspect "$image" >/dev/null 2>&1 || die "$here/webnt-image.tar.gz is missing." "缺少文件：$here/webnt-image.tar.gz"
    fi
}

confirm_loss() {
    local answer
    say 'The Windows in Docker and all files in it will be deleted. Type yes to go on:' '容器里的 Windows 和其中的所有文件会被删除。输入 yes 继续：'
    read -r answer
    [[ $answer == yes ]] || exit 0
}

from_wsl() {
    command -v powershell.exe >/dev/null || die 'Only WSL has a Windows to take the files of.' '只有在 WSL 里才能提取本机 Windows 的文件。'
    # The rest of PATH and the current directory are no concern of these programs.
    windows() { (cd /mnt/c && powershell.exe -NoProfile -ExecutionPolicy Bypass "$@" < /dev/null | tr -d '\r'); }
    local all system public temp programs hives status=0
    # shellcheck disable=SC2016  # PowerShell expands these
    all=$(windows -Command '$env:SystemRoot; $env:PUBLIC; [IO.Path]::GetTempPath(); (Get-UICulture).Name; $env:ProgramData')
    { read -r system; read -r public; read -r temp; read -r language; read -r programs; } <<< "$all"
    hives=$(mktemp -d "$(wslpath "$temp")/webnt-XXXXXXXX") || die "There is no temporary folder." "无法建立临时文件夹。"
    # shellcheck disable=SC2064  # as it is now
    trap "rm -rf '$hives'" EXIT
    windows -File "$(wslpath -w "$here/webnt.ps1")" hives -Folder "$(wslpath -w "$hives")" || die 'Windows did not write the copy of its registry.' '导出注册表副本失败。'
    say 'Copying the files. This takes some minutes.' '正在复制系统文件，需要几分钟。'
    docker run --rm "${limits[@]}" --network none -v "$volume:/data" \
        --mount "type=bind,source=$(wslpath "$system"),target=/host/Windows,readonly" \
        --mount "type=bind,source=$(dirname "$(wslpath "$public")")/Default,target=/host/Users/Default,readonly" \
        --mount "type=bind,source=$(wslpath "$programs")/Microsoft/Windows/Start Menu,target=/host/ProgramData/Microsoft/Windows/Start Menu,readonly" \
        --mount "type=bind,source=$hives,target=/host/hives,readonly" \
        "$image" local "$language" || status=$?
    rm -rf "$hives"
    return $status
}

install() {
    if [[ -z $source && -t 0 ]] && command -v powershell.exe >/dev/null; then
        say 'Where should Windows come from?  1) the files of this computer  2) a download from Microsoft, 6 GB' \
            '系统文件从哪里来？  1) 提取本机的 Windows  2) 从微软下载（约 6 GB）'
        read -r source
        [[ $source == 1 ]] && source=local
        [[ $source == 2 ]] && source=download
    fi
    docker rm -f "$name" >/dev/null 2>&1 || true
    case ${source:-download} in
    local) from_wsl ;;
    download)
        say 'By downloading Windows you accept its license terms. You need a license for Windows 11.' '下载 Windows 即表示接受微软的许可条款，你需要有 Windows 11 许可证。'
        docker run --rm "${limits[@]}" -v "$volume:/data" "$image" download "$language"
        ;;
    *)
        [[ -r $source ]] || die "There is no file $source." "找不到文件：$source"
        docker run --rm "${limits[@]}" --network none -v "$volume:/data" --mount "type=bind,source=$(realpath "$source"),target=/image,readonly" "$image" image
        ;;
    esac || die 'Windows could not be installed.' '安装 Windows 失败。'
}

start() {
    docker rm -f "$name" >/dev/null 2>&1 || true
    docker run -d --init --name "$name" "${limits[@]}" -p "127.0.0.1:$port:8080" -v "$volume:/data" "$image" run >/dev/null ||
        die "The desktop did not start. Is port $port in use? Try --port 8090" "桌面没有启动。端口 $port 可能被占用，可以试试 --port 8090"
    # Asked inside: this computer may have a proxy, or no curl.
    local i=0
    until docker exec "$name" python3 -c 'import urllib.request as u; u.build_opener(u.ProxyHandler({})).open("http://127.0.0.1:8080/")' 2>/dev/null; do
        ((++i < 60)) || { docker logs --tail 30 "$name"; die 'The desktop does not answer.' '桌面没有响应。'; }
        sleep 0.5
    done
    local password
    password=$(docker exec "$name" cat /data/password)
    say "The desktop is at http://127.0.0.1:$port/  password: $password" "桌面地址：http://127.0.0.1:$port/  密码：$password"
    say "On a server, first run on your own computer: ssh -L $port:127.0.0.1:$port SERVER" "如果这是远程服务器，先在自己电脑上运行：ssh -L $port:127.0.0.1:$port 服务器"
}

check_docker
case $command in
start)
    load_image
    docker run --rm "${limits[@]}" --network none -v "$volume:/data" "$image" installed || install
    start
    ;;
reinstall)
    confirm_loss
    load_image
    install
    start
    ;;
stop) docker rm -f "$name" >/dev/null ;;
uninstall)
    confirm_loss
    docker rm -f "$name" >/dev/null 2>&1 || true
    docker volume rm "$volume" >/dev/null
    docker image rm "$image" >/dev/null
    ;;
esac
