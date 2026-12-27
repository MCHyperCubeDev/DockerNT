#!/usr/bin/env bash
# Puts Google's Chrome for x64 on the Windows whose desktop scripts/test_x64_desktop.sh left running, and opens pages in it.
#   scripts/test_x64_chrome.sh DIR
# Chrome comes from Google's installer for companies. It is unpacked, not installed: no updater, nothing in the registry.
set -uo pipefail
cd "$(dirname "$0")/.."
dir=$1 failed=0
. scripts/lib_x64_pictures.sh
to="$dir/rootfs/Program Files/Google/Chrome/Application"
if [[ ! -f $to/chrome.exe ]]; then
    work=$(mktemp -d)
    curl -fsSL --retry 3 -o "$work/chrome.msi" https://dl.google.com/chrome/install/googlechromestandaloneenterprise64.msi || exit 1
    # Archives in archives, down to the one that has the program.
    for _ in 1 2 3 4 5 6; do
        exe=$(find "$work" -name chrome.exe -path '*Chrome-bin*' | head -1)
        [[ -n $exe ]] && break
        while IFS= read -r -d '' f; do
            7z x -y -bd -o"$f.d" "$f" >/dev/null 2>&1
            rm -f "$f"
        done < <(find "$work" -type f -size +20M -print0)
    done
    [[ -n $exe ]] || { echo 'no chrome.exe in the installer'; find "$work" -type f -size +1M | head -30; exit 1; }
    mkdir -p "$to"
    cp -r "$(dirname "$exe")/." "$to/"
    rm -rf "$work"
fi
echo "Chrome $(cd "$to" && ls -d [0-9]*.*/ | tr -d /)"
chrome='C:\Program Files\Google\Chrome\Application\chrome.exe'
common=$'--no-first-run\t--no-default-browser-check\t--enable-logging'
begin=$(wc -l < "$dir/out/desktop.log")
# A process that Linux ends without asking its handlers leaves no word in our log.
died=$(realpath "$dir/out")/died.txt
: > "$died"
sudo sysctl -q kernel.print-fatal-signals=1 kernel.core_pattern="|$(realpath scripts/died_x64.py) $died %p"
picture chrome --run "$chrome"$'\t'"$common"$'\thttps://example.com/' --title 'Example Domain' --wait 90 --settle 6
if [[ $failed == 0 ]]; then
    # Not Wikipedia: it often answers GitHub's runners with "429, too many requests".
    picture chrome_site --run "$chrome"$'\thttps://www.python.org/' --title 'Python.org' --wait 60 --settle 8
fi
hung=$failed  # then it stays as it is, to be looked at
if [[ $failed == 0 ]]; then
    # Typed into the address bar of a new tab, as a user does: Ctrl+T, the address, Enter. The page gets Ctrl+T first and
    # Chrome only afterwards, so what comes at once is still typed into the old page.
    picture chrome_typed --run "$chrome"$'\thttps://example.com/' --title 'Example Domain' --wait 40 --settle 4 \
        --input 'k 162 1' --input 'k 84 1' --input 'k 84 0' --input 'k 162 0' --input 'wait 3' --input 't chrome://version' \
        --input 'k 13 1' --input 'k 13 0' --then 'About Version'
fi
# From the beginning and with an empty profile, several times: what goes wrong only now and then shows here.
# The first page stays for a while, since Chrome starts more of its processes in the ten seconds after it.
# The second page is from this computer: no site should have to serve a test that often.
mkdir -p "$dir/out/pages"
printf '<!doctype html><title>The second page</title><h1>The second page</h1><script>document.title += " " + 6 * 7</script>' > "$dir/out/pages/second.html"
python3 -m http.server 8099 --bind 127.0.0.1 --directory "$dir/out/pages" >/dev/null 2>&1 &
pages=$!
trap 'kill $pages' EXIT
said="$dir/rootfs/Users/Public/taskkill.txt"
end_chrome() {
    rm -f "$said"
    ./scripts/desktop_picture.py test "$dir/out/end.png" --wait 1 --settle 0 \
        --run $'cmd.exe\t/c\ttaskkill\t/f\t/im\tchrome.exe\t>C:\\Users\\Public\\taskkill.txt\t2>&1' >/dev/null 2>&1  # no window that stays
    for _ in $(seq 40); do
        pgrep -x chrome.exe >/dev/null || return 0
        sleep 0.5
    done
    echo "FAIL  taskkill left $(pgrep -xc chrome.exe) processes of Chrome before time $1, and said:"
    tail -n 30 "$said"
    # It asks services, and has been seen to wait for an answer: what do they do?
    for name in taskkill.exe svchost.exe services.exe; do
        sudo ./scripts/stuck_x64.sh "$name" | cut -c1-900 | head -1500
    done
    return 1
}
for i in $(seq 25); do
    [[ $hung == 0 ]] || break
    end_chrome "$i" || { failed=1 hung=1; break; }
    new="$chrome"$'\t'"$common"$'\t--user-data-dir=C:\\Users\\Public\\chrome'"$i"
    for page in '10|https://example.com/|Example Domain' '1|http://127.0.0.1:8099/second.html|The second page 42'; do
        IFS='|' read -r stay address title <<< "$page"
        ./scripts/desktop_picture.py test "$dir/out/again.png" --run "$new"$'\t'"$address" --title "$title" --wait 45 --settle "$stay" && continue
        echo "FAIL  Chrome, time $i, $address"
        failed=1 hung=1
        break 2
    done
    # A session has room for 256 (ke.hpp): a number that grows from time to time says that something stays behind.
    echo "PASS  Chrome, time $i ($(pgrep -xc chrome.exe) processes of Chrome, $(find /proc -maxdepth 2 -path '/proc/[0-9]*/exe' -lname '*/pocketnt' 2>/dev/null | wc -l) of the kernel in all)"
done
if [[ $hung == 1 ]]; then
    echo '--- where Chrome is'
    ps -eo pid,ppid,lstart,stat,nlwp,comm | grep -E 'PID|chrome|taskkill|zygote|WerFault|pocketnt'
    sudo ./scripts/stuck_x64.sh chrome.exe | tee "$dir/out/stuck.txt" | cut -c1-900 | head -3000
fi
tail -n "+$begin" "$dir/out/desktop.log" > "$dir/out/chrome.log"
./scripts/crashes_x64.sh "$dir/out/chrome.log"
echo '--- what Linux ended'
[[ ! -s $died ]] || { echo 'FAIL  Linux ended a process of the kernel'; failed=1; }
while IFS= read -r line; do
    cut -c1-900 <<< "$line"
    [[ $line != '  in kernel+'* ]] || grep -oE 'kernel\+[0-9a-f]+' <<< "$line" | sed 's/kernel+/0x/' | xargs addr2line -Cfpe build/linux-x64/pocketnt | sed 's/^/      /; s| at .*/kernel/src/| at |' | cut -c1-200
done < "$died"
sudo dmesg | grep -aE 'segfault|bad frame|potentially unexpected|general protection|traps:|chrome' | tail -40
echo '--- how programs ended that did not end well'
grep -aE 'terminating|fastfail|too many processes|no room on the stack|does not stop|\[session\]|\[crash\]' "$dir/out/chrome.log" | tail -60 | cut -c1-700
echo '--- what Chrome reports'
find "$dir/rootfs/Users" -name '*.dmp' -exec ./scripts/minidump.py {} + | cut -c1-3000
echo '--- what Chrome says'
find "$dir/rootfs/Users" -name chrome_debug.log -printf '%T@ %p\n' | sort -n | tail -2 | cut -d' ' -f2- | tr '\n' '\0' | xargs -0 -n1 tail -n 40 | cut -c1-300
echo '--- what the kernel lacks'
grep -aE 'not supported|not handled|not implemented|unknown|exception|terminat|crash' "$dir/out/chrome.log" | sed -E 's/^<[0-9]+> //; s/ \([0-9a-f]+, .*//' | sort | uniq -c | sort -nr | head -60 | cut -c1-260
[[ $failed == 0 ]] || { echo '--- end of the log'; grep -av 'class 0x4d' "$dir/out/chrome.log" | tail -200 | cut -c1-260; }
exit $failed
