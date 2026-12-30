# Run dockerNT on x64

The package has our own programs only, once as a container image and once to run directly. Windows comes from one of two places the
first time, and is kept in a Docker volume, `webnt-data`, or directly in `~/.local/share/webnt`:

| Source | Where | What happens |
| --- | --- | --- |
| `download` | Linux, WSL, Windows | downloads the 6.2 GB image Microsoft publishes, checks its SHA-256, takes what is needed, deletes it |
| `local` | Windows, WSL | copies the files of the Windows this computer runs |
| a file | everywhere | takes them from an ISO, ESD or WIM file of Windows 11 Pro for x64 |

All of them need a license for Windows 11.

The kernel and the shell have what PocketNT changed up to 0.2.12 (CHANGELOG.md).
What Windows shows of them has the name dockerNT: PocketNT keeps its name and icon for itself (ADDITIONAL-TERMS.md).

## Start

|  | With Docker | Directly |
| --- | --- | --- |
| Windows | [Docker Desktop](https://www.docker.com/products/docker-desktop/), then `dockernt.cmd` | WSL 2 with Ubuntu 24.04 (`wsl --install -d Ubuntu-24.04`), then `dockernt.cmd -Direct` |
| Linux or WSL | `./dockernt.sh` | `./dockernt.sh --direct` |

Without an option they take Docker where it is there. The first time, their page asks where Windows
comes from. Running directly needs Python 3; the
kernel is built for Ubuntu 24.04, and looks up names on the network with that system's C library.

They show the address and the password of the page. `stop`, `reinstall` and `uninstall` are the other commands;
`--source`, `--port` and `--language` (`-Source`, `-Port`) the options. On a server the port is not open to others: reach it with
`ssh -L 8080:127.0.0.1:8080 SERVER`.

## 32-bit programs

They run like the others. Windows' part for them, about 1.5 GB, is installed with the rest. A Windows that was installed before 1.1 does not
have it: after the update the page asks where to take it from, before there is a desktop again. Programs and files stay. The choices are
those of the installation: this computer's Windows, Microsoft (6.2 GB, and that much room for a while) or an image. It has to be the same
Windows as the installed one; if that is from elsewhere, or was updated since, the page can install Windows anew, which deletes what is in
the old one. `dockernt.cmd x86` or `./dockernt.sh x86`, with `--source` (`-Source`) as above, does the same without the page.
On a platform that runs images, allow 15 GB of storage for it, and keep `/data`: that is where the old installation is.

## A tab for each program

Open `/apps`; the ball over the desktop leads there, too. It lists what the Start menu has; each
program opens in a tab of the browser, which has its title and icon, with its menus and dialogs inside. The way back is *Whole desktop*:
the windows are on it as they were. Behind the list is the desktop's wallpaper, which changes with it. There is either the desktop or the tabs, whichever was opened last.

- Closing a tab leaves its program running: `/apps` lists it and can close it. Closing the program closes its tab.
- The browser can install the list and each program as apps of their own (in Chrome and Edge: the icon in the address bar, or *Add to home
  screen* in the menu on a phone). They have the program's name and icon, and a window without the browser's bars. That needs HTTPS or 127.0.0.1.
- When a program opens another window by itself, the browser may not allow another tab for it. The tab then says so and has a button.
  Allow pop-ups for this address to have them open at once.
- Programs draw with your graphics card there, too (see below). One tab draws for all the windows of a program, and the others get their
  pictures from it. When that tab is closed another one takes over, which takes a moment.

A touch screen is a touch screen to Windows too: programs get up to ten fingers. Older programs that ask for WM_TOUCH or WM_GESTURE
get clicks and the wheel.

Where a browser loses pixels when the page moves its own picture, as at a scroll, the page asks for all of it again and moves
it pixel by pixel from then on.

On a slow line a page that is moved with a finger moves at once, and rolls on; the server's picture takes over when it comes.

Sound keeps its pitch where the network is uneven.

Ctrl with the wheel does not enlarge the page: over the desktop it goes to Windows.

Pictures go over TCP, or over UDP where they would come late otherwise. Sound and input go over UDP where this device and the server reach each other that way, which waits less for lost packets, and over
TCP otherwise; the floating ball says which it is. For that both ask Cloudflare's and Google's public STUN servers for their own address. `?udp=0` at the end of
the page's address, `DOCKERNT_UDP=0` in the server's environment, or the page of the settings, turns it off. In Docker's own network only TCP is let in, so from other devices it is mostly TCP there; `--network host`, or running directly, lets UDP through in a local network. *Settings*, *Display & connection* can test whether UDP gets through.

Restart in the Start menu starts Windows again; after Shut down the page offers to start it.

The ball at the side of the page says whether pictures, sound, and the mouse and keyboard, go over UDP or TCP, and there one can choose for each by itself: automatic, UDP direct, UDP relayed, TCP.
Through a relay, pictures count towards its limit, and are most of it.
A page whose pictures stand still for 15 seconds connects again, though UDP goes on.

Inside Windows the names that were PocketNT's, such as the card's, are dockerNT's since 1.0.1.

A copy with a wildcard in `cmd.exe`, such as `copy *1.txt folder`, finds no file; by its whole name a file is copied.

## The shared folder

*Shared folder* in the ball lists the user's Downloads folder in Windows. What programs save there, or what you drag there in Explorer, can be
downloaded from the list; *Upload files*, or dropping files on the page, puts them there. Folders can be opened, not downloaded as a whole.

- Downloads go over TCP, by the browser itself, or over UDP if you choose that in the list. Where there is no way over UDP, TCP takes over. The relay is only
  used for files when it is what you have chosen in the ball, since its month has a limit.
- An upload goes on where it was after the connection was lost, as long as the page is open. A file that is there already stays: the new one gets a number.
- Files give way to the desktop: they slow down when the line begins to answer later.
- In a public desktop the files go with everything else when it goes back to what it was.

## Settings

*Settings* in the ball, and the gear over the list of programs, open `/settings`: whether to try UDP, whether programs draw with the graphics card,
Windows' time zone, which counts from its next start on, and a button for that. These are of the server, for everybody, and are kept in
`settings.json` beside Windows. *Save mobile data* is of the browser alone. *Send drawing commands* is an experiment and off at first: text, colours and what moves in ordinary windows then go to the browser as commands where that is less than pictures. What `DOCKERNT_UDP=0`, `DOCKERNT_GPU=0` or `DOCKERNT_COMMANDS=0` turns off cannot be turned on there.

Under *Administrator* the desktop is made public, see below, with the minutes until it goes back and whether visitors need the password. This takes the password
of the desktop once more, or the administrator's, `DOCKERNT_ADMIN_PASSWORD`, if there is one; there has to be one when visitors are given that of the
desktop. It is only set where dockerNT is started, not on the page, and opens the login page, too. One that was set on the page, up to 1.0.3, is not taken any more. While the desktop is
public, nothing on the page is changed without it. *Apply* starts Windows again. What is set there counts from then on, whatever the environment says, but
`DOCKERNT_PUBLIC=0` always turns it off.

The same page lists the devices that have logged in, or tried to, for 90 days: the browser, its address, where that is, and when. The server gives the
list only for that password, and keeps it in `logins.json` beside Windows, where going back to what it was does not reach it. Tell your visitors, where the law asks for that.
Behind a proxy the address is the last one in `X-Forwarded-For` that is neither near nor Cloudflare's, for which its `CF-Connecting-IP` counts.
Where it is comes from the files of [ip2region](https://github.com/lionsoul2014/ip2region) in the package. Nobody else is asked.

## The graphics card

Programs that use Direct3D 11, such as Edge and Chrome, draw with the graphics card of the computer whose browser shows the desktop,
if that browser has WebGPU. Otherwise the processor draws, as it does with `?gpu=0` at the end of the page's address. Programs decide
that when they start: close them and open them again after changing it. The ball at the side of the page opens what says whether the card draws,
and if not, why.
On the desktop the ball keeps above the taskbar, which the page draws itself, with Start, as Windows 11 has them.
A button of the taskbar shows what its window looks like, also while it is minimized.

## How the page gets the files of this computer

A browser cannot give a page `C:\Windows`, and a container gets no more folders once it runs. So the first time the starting
script gives the folders below to a container that only asks and installs (`web/desktop/setup.py`), and stays to have Windows write
the copy of its registry when the page wants it. When Windows is installed that container ends, and the desktop's takes its place.

## What `local` reads

- The containers see `C:\Windows`, `C:\Users\Default`, the common Start menu, Edge's program folder and the copy of the registry, all read-only, and only
  while the files are copied. The desktop itself runs without any folder of the computer.
- A running Windows keeps its registry locked. An administrator can have it write a copy (`reg save`), so Windows asks for
  permission once. `SYSTEM`, `SOFTWARE` and `DEFAULT` are copied to a temporary folder and deleted when they are in the volume.
- `SAM` and `SECURITY`, with the accounts and passwords, are not read. lsass makes new ones.
- Installed programs do not come along, nor their shortcuts, and no personal folder.
- Nothing older than Windows 11 24H2 has been tried.

## What the programs may do

Directly, Windows programs can do whatever the user who started them can, and reach that user's files as drive Z:; in WSL that
includes `/mnt/c`. In a container they see the container only:

`--cap-drop ALL --security-opt no-new-privileges`, as user 1000, under Docker's own seccomp filter: the kernel needs no more. The
port is published on 127.0.0.1 only.

## On a platform that runs images

`ghcr.io/mchypercubedev/dockernt` is the same image, with nothing of Windows in it; `scripts/check_image.py` looks for that, and for
passwords and tokens, before it is published. Its own command, `serve`, shows the setup page until Windows is there and the desktop from
then on. Of the sources a platform has `download` and an uploaded file.

| | |
| --- | --- |
| Port | 8080, or what `PORT` says; HTTP and WebSocket |
| Storage | `/data`, 15 GB: 12 GB while it installs, 7 GB afterwards |
| Memory | 4 GB |
| `DOCKERNT_PASSWORD` | the page's password: 12 characters or more, not only digits, 6 different ones; without it one is made up and written to the log |
| `DOCKERNT_ADMIN_PASSWORD` | the administrator's, for the page of the settings: 8 characters or more, and not the one above. Needed for a public desktop that asks for the password |
| `TZ` | the time zone, such as `Asia/Shanghai`; without it UTC |
| `DOCKERNT_GPU` | `0`: the processor always draws |
| `DOCKERNT_UDP` | `0`: the desktop goes over TCP only |
| `DOCKERNT_COMMANDS` | `1`: drawing commands are sent from the beginning, an experiment; `0`: never |
| `DOCKERNT_PUBLIC` | `1`: Windows goes back to what it was when everybody has gone, see below; `0`: never, whatever the page of the settings says. This and the next two are easier set on that page |
| `DOCKERNT_PUBLIC_MINUTES` | after how many minutes, 5 if nothing is said |
| `DOCKERNT_NO_PASSWORD` | `1`, only with `DOCKERNT_PUBLIC`: the desktop needs no password |
| `DOCKERNT_TURN_KEY_ID`, `DOCKERNT_TURN_KEY` | a TURN key of Cloudflare Realtime: a relay for UDP, see below |
| `DOCKERNT_TURN` | or any other TURN server: `HOST:PORT USER PASSWORD` |
| `DOCKERNT_TURN_GB` | after how many GB in a month the relay is not used any more, 950 if nothing is said |
| `DOCKERNT_ADDRESS` | the page's address, only if the log says that a proxy hides it |

`dockernt.sh` and `dockernt.cmd` hand on `DOCKERNT_ADMIN_PASSWORD`, `DOCKERNT_GPU`, `DOCKERNT_UDP`, `DOCKERNT_COMMANDS`, `DOCKERNT_PUBLIC`, `DOCKERNT_PUBLIC_MINUTES`,
`DOCKERNT_NO_PASSWORD` and those of the relay from where they are started: `DOCKERNT_PUBLIC=1 ./dockernt.sh`, or `set DOCKERNT_PUBLIC=1` and then `dockernt.cmd` in the same window.

From many mobile networks UDP only gets through with a relay. Without one the desktop goes over TCP there. Cloudflare's is free up to 1000 GB a month and
costs $0.05 for each GB more: in its dashboard, Realtime, TURN Server, make a key, and give its ID and its secret as above. It is only used where there is no direct way. dockerNT counts what
goes through it in both directions, in `/data/relayed.json`, and takes TCP for the rest of the month (UTC) at the limit. It cannot count what else uses the
account, and begins at 0 when that file is gone.

The project was WebNT before 1.0: the settings are also taken as `WEBNT_PASSWORD` and so on, and the container, the volume and the
folder keep that name, so that an installed Windows stays.

Before it asks for Windows, it looks whether Windows programs can run there at all (`pocketnt --check DIR`), and says in the log and on
the page what is missing. Nothing but the login page can be reached without the password; a login lasts 30 days or until one logs out,
and one password a second can be tried.

It needs no rights: as root it only takes over `/data`, then goes on as user 1000. Sandboxes that emulate Linux, such as gVisor, have
not been tried with Windows.

## A public desktop

When this is turned on, on the page of the settings under *Administrator* or with `DOCKERNT_PUBLIC=1` among the platform's settings, whatever visitors do is undone when nobody has had the
desktop, a program's tab or the list of programs open for 5 minutes: files, settings, installed programs. It is also undone whenever the
container starts.

- What it goes back to is Windows as it is when this is turned on. So first install and set up what visitors are to find, before
  it is turned on, and leave nothing private there, such as a browser that is logged in somewhere. A Windows that has never run is started once
  before the page comes.
- To change it, turn it off, where it was turned on: what visitors have done is undone, and from then on everything stays. Then turn
  it on again.
- Nothing is downloaded or installed again for that. Only the files that programs write to are kept a second time, so it takes
  little room, and as long as looking through the names of all files; then the desktop starts. The storage has to have hard links.
- Who comes back within the 5 minutes, or comes while somebody else is there, finds what the last one has left.
- Without the password (`DOCKERNT_NO_PASSWORD=1`) everybody gets in who finds the address, and can run any program, with the network of the server. The setup
  page asks for the password all the same.
- This is for tidiness. It is no protection from programs that attack the kernel itself: those can change what it goes back to.

## Build

`scripts/build_package.sh` on Ubuntu 24.04 makes `build/package/dockernt-VERSION-x64.zip`. `.github/workflows/webnt-package.yml` runs both ways.

The pages (password, setup, the full-screen button) are in `web/ui`, made with Vue and
[WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb) (MIT). `scripts/build_pages.sh` builds them into `web/desktop/ui`, with the
licenses in `LICENSES.txt`; nothing is loaded from elsewhere when they run.
