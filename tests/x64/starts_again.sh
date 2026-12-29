#!/usr/bin/env bash
# What launch/entry.sh does when who may come in is changed on the page of the settings: all ends, and starts again as it was said there,
# and what visitors have done is undone when it is not public any more. The desktop is a stand-in; no Windows.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
to=$(mktemp -d)
trap 'rm -rf "$to"' EXIT
app=$to/app data=$to/data windows=$to/data/rootfs/Windows
mkdir -p "$app/scripts" "$app/web/desktop" "$windows/System32/config" "$windows/SysWOW64"
cp "$repo"/launch/{entry.sh,public.py} "$app/"
cp "$repo"/web/desktop/*.py "$app/web/desktop/"
touch "$app"/{pntshell.exe,pocketnt,pntgpu} "$app"/pnt{audio,d3d,sxs,ui}{,32}.dll "$windows/SysWOW64/ntdll.dll" "$windows/System32/config/POCKETNT.JOURNAL"
echo first > "$windows/file"
# Each start says how it was started, leaves a program behind that does not want to end, and does the next line of what there is to do.
cat > "$app/scripts/run_desktop_x64.sh" <<'S'
#!/usr/bin/env bash
data=$1
[[ ! -f $data/left ]] || ! kill -0 "$(cat "$data/left")" 2>/dev/null || echo "a program of the last time still runs" >> "$data/starts"
echo "${*:2} | $(cat "$data/rootfs/Windows/file") | ${WEBNT_COOKIE:0:9}" >> "$data/starts"
(trap '' TERM; exec sleep 60) & echo $! > "$data/left"
next=$(head -1 "$data/next"); sed -i 1d "$data/next"
[[ $next ]] || exit 0
echo "$next" > "$data/settings.json"
rm "$data/rootfs/Windows/file"; echo "of $(wc -l < "$data/starts")" > "$data/rootfs/Windows/file"
exit 77
S
chmod +x "$app/scripts/run_desktop_x64.sh"
check() {  # WHAT, and then the lines there should be
    local what=$1; shift
    diff <(printf '%s\n' "$@") <(sed 's/ | [^|]*$//' "$data/starts") || { cat "$to/log"; echo "failed  $what"; exit 1; }
    [[ $(sed 's/.*| //' "$data/starts" | sort -u | wc -l) == 1 ]] || { echo "failed  $what: who was logged in has to do it again"; exit 1; }
    echo "ok      $what"
    rm -f "$data/starts" "$data/settings.json" "$data/left"
}
start() { env WEBNT_DATA="$data" WEBNT_SERVED=1 WEBNT_PASSWORD='of the platform' PORT=1 "$@" timeout 50 bash "$app/entry.sh" run > "$to/log" 2>&1 || true; }

cat > "$data/next" <<'S'
{"public": true, "minutes": 7, "open": true}
{"public": true, "minutes": 2, "open": false}
{"public": false, "minutes": 2, "open": false}

S
start
check 'public, in another way, and not any more' '--container --port 1 | first' '--container --port 1 --public 420 --no-password | of 1' \
    '--container --port 1 --public 120 | of 1' '--container --port 1 | of 1'

echo > "$data/next"
echo '{"public": true, "minutes": 7, "open": true}' > "$data/settings.json"
start WEBNT_PUBLIC=0
check 'DOCKERNT_PUBLIC=0 has the last word' '--container --port 1 | of 1'

echo > "$data/next"
start WEBNT_PUBLIC=1 WEBNT_NO_PASSWORD=1 WEBNT_PUBLIC_MINUTES=3
check 'the environment is the beginning' '--container --port 1 --public 180 --no-password | of 1'
