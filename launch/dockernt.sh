#!/usr/bin/env bash
# Runs the desktop on x64 Linux or in WSL, in Docker or directly.
#   ./dockernt.sh [start|stop|edge|x86|reinstall|uninstall] [--docker|--direct] [--source download|local|FILE] [--port 8080] [--language zh-CN]
# Without --docker or --direct it takes Docker if that runs. Directly, everything is in ~/.local/share/webnt (DOCKERNT_DATA).
# Where Windows comes from is asked in the browser the first time, or said with --source: download is 6 GB from Microsoft; local,
# in WSL, takes the files of the Windows around it, read-only; FILE is an ISO, ESD or WIM file.
# edge, in WSL, adds the Edge of the Windows around it to a Windows that was installed without.
# A Windows that was installed with a dockerNT before 1.1 has no part for 32-bit programs. start asks for it in the same way before the
# desktop comes, and x86 adds it without a question. It has to be the same Windows.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
image=webnt volume=webnt-data name=webnt
# Nothing the containers do needs a privilege. Docker's own filter of system calls stays on.
limits=(--user 1000:1000 --cap-drop ALL --security-opt no-new-privileges)
# What entry.sh takes from the environment, where it is set in ours: DOCKERNT_PUBLIC=1 ./dockernt.sh. Directly it has all of ours.
settings=(-e DOCKERNT_ADMIN_PASSWORD -e DOCKERNT_PUBLIC -e DOCKERNT_PUBLIC_MINUTES -e DOCKERNT_NO_PASSWORD -e DOCKERNT_GPU -e DOCKERNT_UDP -e DOCKERNT_COMMANDS
          -e DOCKERNT_TURN_KEY_ID -e DOCKERNT_TURN_KEY -e DOCKERNT_TURN -e DOCKERNT_TURN_GB)
data=${DOCKERNT_DATA:-${WEBNT_DATA:-${XDG_DATA_HOME:-$HOME/.local/share}/webnt}}
command=start how='' source='' port=8080 language=${LC_ALL:-${LC_MESSAGES:-${LANG:-en_US}}}
usage() { sed -n '3,9s/^# *//p' "$0"; exit "$1"; }
while (($#)); do
    case $1 in
    start | stop | edge | x86 | reinstall | uninstall | wait) command=$1 ;;
    --docker | --direct) how=${1#--} ;;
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

choose_how() {
    local os
    os=$(docker info -f '{{.OSType}}/{{.Architecture}}' 2>&1) || os="? $os"
    [[ $how ]] || { [[ $os == linux/x86_64 ]] && how=docker || how=direct; }
    if [[ $how == docker ]]; then
        [[ $os == linux/x86_64 ]] || die "Docker for x64 Linux does not answer: $os" "没有可用的 x64 Linux 版 Docker：$os"
        return
    fi
    [[ $(uname -sm) == 'Linux x86_64' ]] || die "This takes x64 Linux, not $(uname -sm)." "需要 x64 Linux，当前是 $(uname -sm)。"
    [[ $(uname -r) != *-Microsoft ]] || die 'This is WSL 1. It takes WSL 2: wsl --set-version NAME 2' '当前是 WSL 1，需要 WSL 2：wsl --set-version 发行版名称 2'
    command -v python3 >/dev/null || die 'Python 3 is missing: sudo apt install python3' '缺少 Python 3：sudo apt install python3'
}

load_image() {
    if [[ $how == direct ]]; then  # on Linux's own disk, whatever unpacked this and wherever
        stop
        mkdir -p "$data"
        rm -rf "$data/app"
        cp -r "$here/app" "$data/app"
        chmod +x "$data/app/"{entry.sh,pocketnt,pntsound,pntsetup,scripts/run_desktop_x64.sh}
    elif [[ -f $here/webnt-image.tar.gz ]]; then docker load -q -i "$here/webnt-image.tar.gz" >/dev/null
    else docker image inspect "$image" >/dev/null 2>&1 || die "$here/webnt-image.tar.gz is missing." "缺少文件：$here/webnt-image.tar.gz"
    fi
}

# Runs a command of entry.sh. Before it come options for docker, up to "--"; directly, the environment has what they say.
entry() {
    local options=()
    while [[ $1 != -- ]]; do options+=("$1"); shift; done
    shift
    if [[ $how == docker ]]; then docker run --rm "${limits[@]}" "${options[@]}" -v "$volume:/data" "$image" "$@"
    else
        WEBNT_DATA=$data "$data/app/entry.sh" "$@"
    fi
}

running() {  # directly: whether the desktop runs, and its process
    pid=$(cat "$data/pid" 2>/dev/null) && [[ $(tr '\0' ' ' 2>/dev/null < "/proc/$pid/cmdline") =~ /entry.sh\ |/setup.py\  ]]
}

stop() {
    if [[ $how == docker ]]; then
        docker rm -f "$name" >/dev/null 2>&1 || true
    elif running; then
        kill -- "-$pid"  # and what it started
        while running; do sleep 0.1; done
        rm -f "$data/pid"
    fi
}

confirm_loss() {
    local answer
    say 'The Windows of dockerNT and all files in it will be deleted. Type yes to go on:' 'dockerNT 里的 Windows 和其中的所有文件会被删除。输入 yes 继续：'
    read -r answer
    [[ $answer == yes ]] || exit 0
}

# The current directory is no concern of these programs.
windows() { (cd /mnt/c && powershell.exe -NoProfile -ExecutionPolicy Bypass "$@" < /dev/null | tr -d '\r'); }

# Finds the Windows around WSL. Then `mounts` are its folders for docker, and `host` a folder with links to them.
find_windows() {
    local all system public temp programs edge
    # shellcheck disable=SC2016  # PowerShell expands these
    all=$(windows -Command '$env:SystemRoot; $env:PUBLIC; [IO.Path]::GetTempPath(); (Get-UICulture).Name; $env:ProgramData; ${env:ProgramFiles(x86)}')
    { read -r system; read -r public; read -r temp; read -r language; read -r programs; read -r edge; } <<< "$all"
    system=$(wslpath "$system") public=$(dirname "$(wslpath "$public")") programs=$(wslpath "$programs")/Microsoft edge=$(wslpath "$edge")/Microsoft
    hives=$(mktemp -d "$(wslpath "$temp")/webnt-XXXXXXXX") || die 'There is no temporary folder.' '无法建立临时文件夹。'
    host=$(mktemp -d) || die 'There is no temporary folder.' '无法建立临时文件夹。'
    trap forget_windows EXIT
    trap 'exit 130' INT TERM
    mkdir "$host/Users" "$host/ProgramData" "$host/Program Files (x86)"
    ln -s "$system" "$host/Windows"
    ln -s "$public/Default" "$host/Users/Default"
    ln -s "$programs" "$host/ProgramData/Microsoft"
    ln -s "$edge" "$host/Program Files (x86)/Microsoft"
    ln -s "$hives" "$host/hives"
    # The container writes into hives only to ask for the registry. It is another user there.
    chmod 777 "$hives" 2>/dev/null || true
    mounts=(--mount "type=bind,source=$system,target=/host/Windows,readonly"
            --mount "type=bind,source=$public/Default,target=/host/Users/Default,readonly"
            --mount "type=bind,source=$programs/Windows/Start Menu,target=/host/ProgramData/Microsoft/Windows/Start Menu,readonly"
            --mount "type=bind,source=$hives,target=/host/hives")
    if [[ -d $edge/Edge/Application ]]; then
        mounts+=(--mount "type=bind,source=$edge/Edge/Application,target=/host/Program Files (x86)/Microsoft/Edge/Application,readonly")
    fi
}

forget_windows() {
    rm -rf "${hives:-/nonexistent}" "${host:-/nonexistent}"
}

save_hives() { windows -File "$(wslpath -w "$here/dockernt.ps1")" hives -Folder "$(wslpath -w "$hives")"; }

install() {
    stop  # not while it uses the old files
    case $source in
    local)
        command -v powershell.exe >/dev/null || die 'Only WSL has a Windows to take the files of.' '只有在 WSL 里才能提取本机 Windows 的文件。'
        find_windows
        save_hives || die 'Windows did not write the copy of its registry.' '导出注册表副本失败。'
        say 'Copying the files. This takes some minutes.' '正在复制系统文件，需要几分钟。'
        WEBNT_HOST=$host entry --network none "${mounts[@]}" -- local "$language"
        ;;
    download)
        say 'By downloading Windows you accept its license terms. You need a license for Windows 11.' '下载 Windows 即表示接受微软的许可条款，你需要有 Windows 11 许可证。'
        entry -- download "$language"
        ;;
    *)
        [[ -r $source ]] || die "There is no file $source." "找不到文件：$source"
        source=$(realpath "$source")
        WEBNT_IMAGE=$source entry --network none --mount "type=bind,source=$source,target=/image,readonly" -- image
        ;;
    esac || die 'Windows could not be installed.' '安装 Windows 失败。'
    forget_windows
}

# Asks in the browser instead, with "setup" or "setup-x86" of entry.sh, and stays until Windows is installed.
install_in_browser() {
    local options=()
    stop
    if command -v powershell.exe >/dev/null; then
        find_windows
        options=(-e WEBNT_LOCAL=1 "${mounts[@]}")
        export WEBNT_LOCAL=1 WEBNT_HOST=$host
    fi
    launch "$1" "${options[@]}"
    say 'Open the page and choose there where Windows comes from. Leave this running until the desktop is there.' '请打开网页，在里面选择系统文件来源。桌面出现之前不要关闭这里。'
    local told=0 failed
    while alive; do
        failed=$(all_log | grep '^failed: ' | tail -n "+$((told + 1))") || true
        if [[ $failed ]]; then
            told=$((told + $(wc -l <<< "$failed")))
            all_log | tail -n 9
            say 'That did not work. The page says why, and you can choose again there.' '安装没有成功，原因见上面和网页。可以在网页里重新选择。'
        fi
        if [[ ${hives:-} && -e $hives/request ]]; then
            rm -f "$hives/request"
            if save_hives; then echo "ok $language" > "$hives/answer"; else echo refused > "$hives/answer"; fi
        fi
        sleep 0.5
    done
    forget_windows
    entry --network none -- installed || { show_log; die 'Windows was not installed.' 'Windows 没有安装完成。'; }
}

alive() {
    if [[ $how == docker ]]; then [[ $(docker inspect -f '{{.State.Running}}' "$name" 2>/dev/null) == true ]]; else running; fi
}

all_log() { if [[ $how == docker ]]; then docker logs "$name" 2>&1; else cat "$data/desktop.txt"; fi; }
show_log() { if [[ $how == docker ]]; then docker logs --tail 30 "$name"; else tail -30 "$data/desktop.txt"; fi; }

answers() {
    local ask='import sys, urllib.request as u; u.build_opener(u.ProxyHandler({})).open("http://127.0.0.1:" + sys.argv[1] + "/")'
    if [[ $how == docker ]]; then docker exec "$name" python3 -c "$ask" 8080 2>/dev/null
    else running && python3 -c "$ask" "$port" 2>/dev/null
    fi
}

# Starts "run" or "setup" of entry.sh, waits for its page and says where it is. Options for docker may follow.
launch() {
    local what=$1 i=0 password
    shift
    stop
    if [[ $how == docker ]]; then
        docker run -d --init --name "$name" "${limits[@]}" -p "127.0.0.1:$port:8080" "$@" -v "$volume:/data" "$image" "$what" >/dev/null ||
            die "dockerNT did not start. Is port $port in use? Try --port 8090" "dockerNT 没有启动。端口 $port 可能被占用，可以试试 --port 8090"
    else
        # Not of this terminal: it goes on when that is closed.
        WEBNT_DATA=$data WEBNT_PORT=$port setsid "$data/app/entry.sh" "$what" > "$data/desktop.txt" 2>&1 < /dev/null &
        echo $! > "$data/pid"
    fi
    until answers; do
        if ((++i >= 60)); then
            show_log
            stop
            die "The page does not answer. If port $port is in use, try --port 8090" "网页没有响应。如果端口 $port 被占用，可以试试 --port 8090"
        fi
        sleep 0.5
    done
    if [[ $how == docker ]]; then password=$(docker exec "$name" cat /data/password); else password=$(cat "$data/password"); fi
    say "Address: http://127.0.0.1:$port/  password: $password" "地址：http://127.0.0.1:$port/  密码：$password"
    if ! command -v powershell.exe >/dev/null; then
        say "On a server, first run on your own computer: ssh -L $port:127.0.0.1:$port SERVER" "如果这是远程服务器，先在自己电脑上运行：ssh -L $port:127.0.0.1:$port 服务器"
    fi
}

start() {
    local all options=()
    if command -v powershell.exe >/dev/null; then  # as large and with the same time as the Windows around
        # shellcheck disable=SC2016  # PowerShell expands these
        all=$(windows -Command '[TimeZoneInfo]::Local.Id; (Get-ItemProperty "HKCU:\Control Panel\Desktop\WindowMetrics").AppliedDPI')
        { read -r POCKETNT_ZONE; read -r POCKETNT_DPI; } <<< "$all" || true
    else
        POCKETNT_ZONE='' POCKETNT_DPI=${POCKETNT_DPI:-96}
        [[ $how == direct || ! -L /etc/localtime ]] || options=(-e "TZ=$(readlink -f /etc/localtime | sed 's|.*/zoneinfo/||')")
    fi
    [[ $POCKETNT_DPI =~ ^[0-9]+$ ]] || POCKETNT_DPI=96
    if [[ $POCKETNT_ZONE ]]; then export POCKETNT_ZONE; options+=(-e POCKETNT_ZONE); else unset POCKETNT_ZONE; fi
    export POCKETNT_DPI
    launch run "${options[@]}" "${settings[@]}" -e POCKETNT_DPI
    if [[ $how == direct ]] && command -v powershell.exe >/dev/null; then
        say 'WSL ends with its last window: leave one open.' '关闭所有 WSL 窗口后 WSL 会停止，请保留一个窗口。'
    fi
}

get_windows() { if [[ $source ]]; then install; else install_in_browser setup; fi; }

add_x86() {
    stop
    [[ $source ]] || { command -v powershell.exe >/dev/null && source=local || source=download; }
    say 'Adding what 32-bit programs need.' '正在补装 32 位程序需要的文件。'
    case $source in
    local)
        command -v powershell.exe >/dev/null || die 'Only WSL has a Windows to take the files of.' '只有在 WSL 里才能提取本机 Windows 的文件。'
        find_windows
        WEBNT_HOST=$host entry --network none "${mounts[@]}" -- x86 local
        ;;
    download) entry -- x86 download ;;
    *)
        [[ -r $source ]] || die "There is no file $source." "找不到文件：$source"
        source=$(realpath "$source")
        WEBNT_IMAGE=$source entry --network none --mount "type=bind,source=$source,target=/image,readonly" -- x86 image
        ;;
    esac || die 'It could not be added. With another --source it may work: it has to be the Windows that is installed.' '补装失败。可以换一个 --source 再试：必须和已安装的 Windows 是同一版本。'
    forget_windows
}

# Whatever is missing comes before the desktop.
get_what_is_missing() {
    if entry --network none -- installed; then return; fi
    if ! entry --network none -- windows; then get_windows
    elif [[ $source ]]; then add_x86
    else install_in_browser setup-x86
    fi
}

choose_how
if [[ $command == start || $command == reinstall ]]; then
    if [[ $how == docker ]]; then say 'Runs in Docker.' '运行方式：Docker'; else say 'Runs directly, without Docker.' '运行方式：直接运行，不用 Docker'; fi
fi
case $command in
start)
    load_image
    get_what_is_missing
    start
    ;;
reinstall)
    confirm_loss
    load_image
    get_windows
    start
    ;;
stop) stop ;;
edge)
    command -v powershell.exe >/dev/null || die 'Only WSL has a Windows to take Edge from.' '只有在 WSL 里才能提取本机的 Edge。'
    load_image
    find_windows
    say 'Copying Edge.' '正在复制 Edge。'
    WEBNT_HOST=$host entry --network none "${mounts[@]}" -- edge || die 'Edge could not be added.' '添加 Edge 失败。'
    forget_windows
    get_what_is_missing
    start
    ;;
x86)
    load_image
    entry --network none -- windows || die 'Install Windows first: dockernt.sh start' '请先安装 Windows：dockernt.sh start'
    add_x86
    start
    ;;
wait) while [[ $how == direct ]] && running; do sleep 2; done ;;  # for dockernt.ps1: keeps WSL up
uninstall)
    confirm_loss
    stop
    if [[ $how == docker ]]; then
        docker volume rm "$volume" >/dev/null
        docker image rm "$image" >/dev/null
    else
        # What entry.sh made, and nothing else that may be in this folder.
        for made in app rootfs rootfs.pristine rootfs.images new old x86 ntdll32 out password cookie lock image pid pocketnt desktop.txt install.txt windows.esd windows.esd.part; do rm -rf "${data:?}/$made"; done
        rmdir "$data" 2>/dev/null || true
    fi
    ;;
esac
