#!/usr/bin/env bash
# Installs Windows and runs the desktop: what the container does, and what dockernt.sh starts where there is none. WEBNT_DATA is the
# folder for the root filesystem, the password of the page and the logs; in the container it is a volume, /data.
#   serve              what a platform that runs images needs: setup until there is a root, then run. Settings, all optional
#                      (for each WEBNT_NAME also DOCKERNT_NAME, which is what people are told):
#                      WEBNT_PASSWORD, or else one is made up and written to the log; PORT, 8080; WEBNT_DATA, /data
#                      WEBNT_PUBLIC=1: when everybody has been gone for WEBNT_PUBLIC_MINUTES, 5, Windows goes back to what it was when
#                      this was turned on (public.py). WEBNT_NO_PASSWORD=1: and the desktop, not the setup, needs no password
#                      WEBNT_TURN_KEY_ID, WEBNT_TURN_KEY, WEBNT_TURN, WEBNT_TURN_GB: a relay for UDP (web/desktop/relay.py)
#   run                shows the desktop at port WEBNT_PORT, 8080 in the container
#   local LANGUAGE     makes the root from the Windows below WEBNT_HOST (setup/live.hpp)
#   download LANGUAGE  makes it from the image Microsoft offers for download
#   image              makes it from the ISO, ESD or WIM file WEBNT_IMAGE
#   setup              asks for one of these three in the browser, at the same port as run (web/desktop/setup.py)
#   edge               adds Edge to the root, from the Windows below WEBNT_HOST
#   x86 [SOURCE]       adds what 32-bit programs need to a root made before 1.1, without which there is no desktop: SOURCE is "local", "image"
#                      or "download", as above, or the first of them there is
#   setup-x86          asks for SOURCE in the browser
#   installed          whether there is a root with all its parts
#   windows            whether there is a root
# With WEBNT_RAW, for setup.py, the progress is written as it comes: "step NAME", "total N", "done N", "error TEXT".
# A root that is there is replaced when the new one is complete.
set -euo pipefail
for its in PASSWORD ADMIN_PASSWORD DATA GPU COMMANDS ADDRESS PUBLIC PUBLIC_MINUTES NO_PASSWORD TURN_KEY_ID TURN_KEY TURN TURN_GB UDP; do  # the settings had another name before 1.0, which stays good
    its_name=DOCKERNT_$its
    [[ ! ${!its_name:-} ]] || export "WEBNT_$its=${!its_name}"
done
# Some platforms only have their log to look at, and some lose what is written there: it always says that we were started and why
# we end, and so does start.txt in the data folder. Before anything else, and with nothing but the shell.
note() {
    echo "$1"
    { echo "$1" >> "${WEBNT_DATA:-/data}/start.txt"; } 2>/dev/null || true
}
if [[ ${1:-serve} == serve ]]; then
    { : > "${WEBNT_DATA:-/data}/start.txt"; } 2>/dev/null || true
    note "dockerNT starts as user $UID, port ${PORT:-8080}, data in ${WEBNT_DATA:-/data}"
fi
here=$(cd "$(dirname "$0")" && pwd)
data=${WEBNT_DATA:-/data}
root=$data/rootfs log=$data/install.txt
# "x86" puts this file there last.
complete() { [[ -f $root/Windows/SysWOW64/ntdll.dll ]]; }

on() { [[ ${!1:-} =~ ^(1|[yY]es|[tT]rue|[oO]n|YES|TRUE|ON)$ ]]; }

off() { [[ ${!1:-} =~ ^(0|[nN]o|[fF]alse|[oO]ff|NO|FALSE|OFF)$ ]]; }

# Before something is added to Windows for good, or when it is no longer public: what others have left goes, and what it goes back to.
end_public() {
    [[ -d $root.pristine ]] || return 0
    if [[ -f $root.pristine/manifest ]]; then python3 "$here/public.py" restore "$root" || return 1; fi
    rm -rf "$root.pristine"
}

progress() {  # shows the lines pntsetup and fetch.py write
    if [[ ${WEBNT_RAW:-} ]]; then
        tee -a "$log"
        return
    fi
    tee -a "$log" | awk -v list="$log" '
        $1 == "total" { total = $2; step = 0; printf "%d MB\n", total / 1e6; fflush(); next }
        $1 == "done" { if (total && int($2 * 20 / total) > step) { step = int($2 * 20 / total); printf "%3d %%\n", step * 5; fflush() }; next }
        $1 == "skipped" { if (++n <= 5) print; next }
        $1 == "ok" || $1 == "step" { next }
        { print; fflush() }
        END { if (n) printf "%d skipped, listed in %s\n", n, list }'
}

# Before the port is opened: who may use the page, now and when this is started again.
secrets_of_page() {
    local name
    for name in password cookie; do
        [[ -s $data/$name ]] || (umask 077; python3 -c 'import secrets, sys; print(secrets.token_urlsafe(int(sys.argv[1])))' "$([[ $name == cookie ]] && echo 32 || echo 12)" > "$data/$name")
    done
    WEBNT_COOKIE=$(cat "$data/cookie")
    if [[ ${WEBNT_SERVED:-} && ${WEBNT_PASSWORD:-} ]]; then
        # Who logged in with another password has to do it again.
        WEBNT_COOKIE=$(sha256sum <<< "$WEBNT_COOKIE $WEBNT_PASSWORD" | cut -d' ' -f1)
    else
        WEBNT_PASSWORD=$(cat "$data/password")
    fi
    export WEBNT_PASSWORD WEBNT_COOKIE
    port=(--container --port 8080)
    if [[ ${WEBNT_SERVED:-} ]]; then port=(--container --port "${PORT:-8080}")
    elif [[ -n ${WEBNT_PORT:-} ]]; then port=(--port "$WEBNT_PORT"); fi
}

# Whether Windows programs can run here at all. To the log, and to the page of the setup.
look_at_system() {
    WEBNT_CHECK=$("$here/pocketnt" --check "$data" 2>&1) || true
    [[ $WEBNT_CHECK == *"ok "* ]] || WEBNT_CHECK="missing kernel $(tail -1 <<< "$WEBNT_CHECK")"
    export WEBNT_CHECK
    if grep -q '^missing' <<< "$WEBNT_CHECK"; then
        echo "failed: Windows programs cannot run here. This system does not allow what is missing:"
    else
        echo "Windows programs can run here."
    fi
    grep -v '^ok' <<< "$WEBNT_CHECK" || true
}

pro_edition() {  # FILE: sets edition
    local list
    list=$("$here/pntsetup" list "$1") || { echo "$list" | progress; exit 1; }
    edition=$(awk -F'\t' '$2 == "Professional" && $5 == "9" && $7 == "Client" && !n++ { print $1 }' <<< "$list")
    [[ -n $edition ]] || { echo "error The image has no Windows 11 Pro for x64." | progress; exit 1; }
}

from_image() {  # FILE
    echo "step install" | progress
    pro_edition "$1"
    "$here/pntsetup" install "$1" "$edition" "$data/new" --edge | progress
}

# For the log, and for the page: it stays there, since the log may not be shown and a platform would only start this again.
cannot_start() {  # ENGLISH CHINESE
    note "failed: $1"
    exec python3 "$here/web/desktop/notice.py" "${PORT:-8080}" "dockerNT cannot start. $1" "dockerNT 无法启动。$2"
}

command=${1:-serve}
case $command in
serve)
    set -E
    trap 'note "failed: line $LINENO of entry.sh ended with $?: $BASH_COMMAND"' ERR
    note "Made from $(sed -n 's|.*/tree/||p' "$here/SOURCE.txt")"
    # Who Linux says we are: a platform that is not root itself may only tell the image that it is.
    user=$(id -u)
    while read -r name value _; do [[ $name != Uid: ]] || user=$value; done < /proc/self/status || true
    if [[ $user == 0 ]]; then
        mkdir -p "$data"
        [[ $(stat -c %u "$data") == 1000 ]] || chown 1000:1000 "$data" || true
        rm -f "$data/start.txt"  # root's
        # Where that is not allowed we stay who we are: this is the platform's sandbox then.
        if setpriv --reuid 1000 --regid 1000 --clear-groups true 2>/dev/null && setpriv --reuid 1000 --regid 1000 --clear-groups test -w "$data"; then
            exec setpriv --reuid 1000 --regid 1000 --clear-groups --no-new-privs "$0" serve
        fi
    fi
    [[ -w $data ]] || cannot_start "$data cannot be written by user $(id -u). Mount the platform's storage there." "用户 $(id -u) 不能写入 $data，请把平台的存储挂载到那里。"
    # The page can be reached from everywhere, and one can try a password a second.
    if [[ ${WEBNT_PASSWORD:-} ]] && ! python3 -c 'import os; p = os.environ["WEBNT_PASSWORD"]; exit(len(p) < 12 or len(set(p)) < 6 or p.isdigit())'; then
        cannot_start "DOCKERNT_PASSWORD is too easy to guess. It has to have 12 characters or more, not only digits, and 6 different ones. Change it and deploy again." \
            "DOCKERNT_PASSWORD 太容易被猜到。它至少要有 12 个字符，不能全是数字，并且至少有 6 种不同的字符。请修改后重新部署。"
    fi
    export HOME=$data WEBNT_SERVED=1
    if [[ ! ${WEBNT_PASSWORD:-} ]]; then
        secrets_of_page
        echo "The password of the page: $WEBNT_PASSWORD"
        unset WEBNT_PASSWORD
    fi
    # A platform may start the new one before it ends the old one: two desktops must not write to the same Windows.
    exec 9> "$data/lock"
    taken=0
    flock -n -E 75 9 || taken=$?
    if ((taken == 75)); then
        echo "Another dockerNT uses this storage. Waiting until it ends."
        flock 9
    fi
    if complete; then
        look_at_system
    else
        if [[ -d $root ]]; then echo "The installed Windows has no part for 32-bit programs: open the page and add it."
        else echo "There is no Windows yet: open the page and choose one."; fi
        "$0" "$([[ -d $root ]] && echo setup-x86 || echo setup)" &
        page=$!
        trap 'kill $page 2>/dev/null; exit 143' TERM INT
        wait $page
        trap - TERM INT
    fi
    exec "$0" run
    ;;
installed)
    complete
    ;;
windows)
    [[ -d $root ]]
    ;;
local | download | image)
    : > "$log"
    rm -rf "$data/new"
    mkdir "$data/new"
    case $command in
    local)
        echo "step copy" | progress
        "$here/pntsetup" live "${WEBNT_HOST:-/host}" "${2:-en-US}" "$data/new" | progress
        ;;
    image) from_image "${WEBNT_IMAGE:-/image}" ;;
    download)
        echo "step download" | progress
        python3 "$here/fetch.py" "${2:-en-US}" "$data/windows.esd" | progress
        from_image "$data/windows.esd"
        rm "$data/windows.esd"
        ;;
    esac
    rm -rf "$data/old" "$root.pristine"
    if [[ -d $root ]]; then mv "$root" "$data/old"; fi
    mv "$data/new" "$root"
    rm -rf "$data/old" "$data/rootfs.images"  # what the kernel prepared of the old one's DLLs
    du -sm "$root" | awk '{ print "Windows takes " $1 " MB" }'
    ;;
edge)
    [[ -d $root ]] || { echo "There is no Windows yet." >&2; exit 1; }
    from="${WEBNT_HOST:-/host}/Program Files (x86)/Microsoft/Edge/Application" to="$root/Program Files (x86)/Microsoft/Edge"
    [[ -f $from/msedge.exe ]] || { echo "This computer's Windows has no Edge." >&2; exit 1; }
    end_public
    rm -rf "$to.new"
    mkdir -p "$to.new/Application"
    # Without the packed copy it keeps for repairs.
    tar -C "$from" --exclude='./*/Installer' -cf - . | tar -C "$to.new/Application" --no-same-permissions -xf -
    rm -rf "$to"
    mv "$to.new" "$to"
    ;;
x86)
    [[ -d $root ]] || { echo "There is no Windows yet." >&2; exit 1; }
    if complete; then echo "32-bit programs can run already."; exit 0; fi
    end_public
    : > "$log"
    language=en-US
    for its in "$root"/Windows/System32/??-*/user32.dll.mui; do  # that of the root; English is always there beside it
        its=$(basename "$(dirname "$its")")
        [[ $its == [eE][nN]-* ]] || language=$its
    done
    to=$data/x86
    rm -rf "$to"
    mkdir "$to"
    source=${2:-}
    if [[ $source ]]; then :
    elif [[ -d ${WEBNT_HOST:-/host}/Windows ]]; then source=local
    elif [[ -f ${WEBNT_IMAGE:-/image} ]]; then source=image
    else source=download; fi
    if [[ $source == local ]]; then
        echo "step copy" | progress
        "$here/pntsetup" live-x86 "${WEBNT_HOST:-/host}" "$language" "$to" "$root" | progress
    else
        from=${WEBNT_IMAGE:-/image}
        if [[ $source == download ]]; then
            echo "step download" | progress
            from=$data/windows.esd
            python3 "$here/fetch.py" "$language" "$from" | progress
        fi
        echo "step install" | progress
        pro_edition "$from"
        "$here/pntsetup" add "$from" "$edition" "$to" x86 "$root" | progress || { rm -f "$data/windows.esd"; exit 1; }
        rm -f "$data/windows.esd"
    fi
    # The kernel looks for ntdll.dll: that comes when all the rest is there.
    mv "$to/Windows/SysWOW64/ntdll.dll" "$data/ntdll32"
    cp -af "$to/." "$root/"
    mv "$data/ntdll32" "$root/Windows/SysWOW64/ntdll.dll"
    rm -rf "$to"
    echo "32-bit programs can run now."
    ;;
setup | setup-x86)
    secrets_of_page
    look_at_system
    options=()
    if [[ ${WEBNT_LOCAL:-} ]]; then options=(--host-folder "${WEBNT_HOST:-/host}"); fi
    [[ $command != setup-x86 ]] || options+=(--add-x86)
    exec python3 "$here/web/desktop/setup.py" "$data" --entry "$here/entry.sh" "${port[@]}" "${options[@]}"
    ;;
run)
    [[ -d $root ]] || { echo "There is no Windows yet." >&2; exit 1; }
    complete || { echo "The installed Windows has no part for 32-bit programs: setup-x86 or x86 adds it." >&2; exit 1; }
    minutes=${WEBNT_PUBLIC_MINUTES:-5} public='' open=''
    if on WEBNT_PUBLIC; then public=1; fi
    if on WEBNT_NO_PASSWORD; then open=1; fi
    # What was set on the page counts, unless DOCKERNT_PUBLIC=0 says that it is not public.
    if ! off WEBNT_PUBLIC && set_there=$(python3 "$here/web/desktop/settings.py" "$data/settings.json" access) && [[ $set_there ]]; then
        read -r public minutes open <<< "$set_there"
        public=${public#0} open=${open#0}
    fi
    if [[ $public ]]; then
        [[ $minutes =~ ^[0-9]{1,4}(\.[0-9]{1,2})?$ && $minutes =~ [1-9] ]] || { note "DOCKERNT_PUBLIC_MINUTES is no number of minutes: 5 are taken."; minutes=5; }
        # What was done before this was ended goes as well: files are only put back while nothing runs.
        [[ ! -f $root.pristine/manifest ]] || python3 "$here/public.py" restore "$root" ||
            cannot_start "Windows cannot go back to what it was. With DOCKERNT_PUBLIC=0 it is left as it is." "无法把 Windows 还原到初始状态。设置 DOCKERNT_PUBLIC=0 后会保持现状。"
    else
        end_public || { note "What was done while this was public could not be undone. It stays."; rm -rf "$root.pristine"; }
    fi
    system=$root/Windows/System32
    cp --preserve=timestamps "$here/pntshell.exe" "$here/pntaudio.dll" "$here/pntd3d.dll" "$here/pntsxs.dll" "$here/pntui.dll" "$system/"  # those of this version
    narrow=$root/Windows/SysWOW64
    cp --preserve=timestamps "$here/pntshell.exe" "$narrow/"
    cp --preserve=timestamps "$here/pntaudio32.dll" "$narrow/pntaudio.dll"
    cp --preserve=timestamps "$here/pntd3d32.dll" "$narrow/pntd3d.dll"
    cp --preserve=timestamps "$here/pntsxs32.dll" "$narrow/pntsxs.dll"
    cp --preserve=timestamps "$here/pntui32.dll" "$narrow/pntui.dll"
    ln -sfn "$here/pocketnt" "$data/pocketnt"
    ln -sfn "$here/pntgpu" "$data/pntgpu"
    given=${WEBNT_PASSWORD:-}
    secrets_of_page
    export WEBNT_SESSION=webnt WEBNT_RELAYED=$data/relayed.json
    show=("$here/scripts/run_desktop_x64.sh" "$data" "${port[@]}")
    if [[ $public ]]; then
        # shellcheck disable=SC2015  # it is one or the other
        : > "$data/link" && ln -f "$data/link" "$data/link.2" 2>/dev/null && rm -f "$data/link" "$data/link.2" ||
            cannot_start "The storage for $data has no hard links, which a public desktop needs. Set DOCKERNT_PUBLIC=0." "$data 所在的存储不支持硬链接，无法使用公共模式。请设置 DOCKERNT_PUBLIC=0。"
        show=(python3 "$here/public.py" run "$root" "${show[@]}" --public "$(awk -v m="$minutes" 'BEGIN { print m * 60 }')")
        if [[ $open ]]; then
            show+=(--no-password)
            note "Public, without a password: whoever finds the address can use this Windows and its network."
        fi
    elif [[ $open ]] && on WEBNT_NO_PASSWORD; then
        note "DOCKERNT_NO_PASSWORD is only for DOCKERNT_PUBLIC: the password is asked for."
    fi
    set -m  # the desktop and all it starts are a group of their own, which ends with this
    "${show[@]}" &
    desktop=$!
    trap 'kill -TERM -- -$desktop 2>/dev/null || true' TERM INT
    ended=0
    wait $desktop || ended=$?
    if ((ended == 77)); then
        echo "Who may come in was changed on the page: all starts again."
        trap 'kill -KILL -- -$desktop 2>/dev/null; exit 143' TERM INT
        kill -TERM -- -$desktop 2>/dev/null || true
        for i in $(seq 100); do  # files are only put back while nothing runs
            kill -0 -- -$desktop 2>/dev/null || break
            ((i < 50)) || kill -KILL -- -$desktop 2>/dev/null || true
            sleep 0.1
        done
        # As it was when this began, or who has logged in would have to do it again.
        if [[ $given ]]; then export WEBNT_PASSWORD=$given; else unset WEBNT_PASSWORD; fi
        exec "$0" run
    fi
    case $ended in
    130 | 143) echo "dockerNT was stopped from outside: a restart, a new deployment or the stop button ($ended)." ;;
    *) echo "The desktop has ended ($ended)." ;;
    esac
    ;;
*)
    echo "usage: serve | run | setup | local LANGUAGE | download LANGUAGE | image | edge | x86 [SOURCE] | setup-x86 | installed | windows" >&2
    exit 2
    ;;
esac
