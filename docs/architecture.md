# Architecture

PocketNT is one program, `pocketnt`, that plays the part of the Windows kernel for the
Windows code it loads. This page follows a program from start to its first window.

## One Windows process, one host process

Each Windows process is a Linux process running its own copy of `pocketnt`. Windows code
and the kernel share that process's address space. `AddressSpace` (`vm.hpp`) keeps the
Windows view of it: every range Windows code can see was reserved through it, with its
allocation base, state, protection and type, and those are applied to the host mapping.

Child processes come from the session's zygote (`spawn.hpp`): a copy of the kernel forked at the very
start, before the seccomp filter and any thread exist. On request it forks and runs a fresh
kernel. There is one for all processes, because Android lets the apps of a phone have few
child processes. The parent describes the new process in a `BootSpec` and sends it over a control
socket with the file descriptors behind inherited handles. The socket then carries the child's "ready" report, the parent's "resume" and, at the end, the exit status.

What processes have in common is in the *session*: shared memory mapped at the same address in
each of them, with a heap (`win32k/session.cpp`). Windows, GDI objects, the registry's changes,
and the state of kernel objects that more than one process uses (`ke.hpp`) are there.

## Start

`boot.cpp` maps `ntdll.dll` and the program, then builds the PEB, the TEB of the first
thread, KUSER_SHARED_DATA, the process parameters, the
API set schema and the NLS tables. The thread enters `LdrInitializeThunk`, and the
Windows loader in `ntdll` takes over: it loads DLLs, runs their initializers and calls the
program's entry point. PocketNT only answers its system calls.

The page with the time that programs read (KUSER_SHARED_DATA) is one for the session. The host keeps it: 250 times a
second while something is drawn, 64 times when nothing happens.

**Shared images.** Sections in Windows' files are not aligned to pages, so the files cannot be mapped as they
are. For everything in `C:\Windows` and `C:\Program Files`, `image.cpp` keeps a copy next to the root
(`rootfs.images`) that can be: laid out as in memory, and relocated to an address of its own, the same in every
process. The pages of a DLL are then in memory once, and the phone can drop them and read them again. On the
Pixel the desktop's 13 processes take about 255 MB this way and 620 MB without. A copy is made when an image is first
used, and again when its file has changed. This also covers installed programs under the user's `AppData`; daily cleanup removes stale entries and trims
the cache to 1 GiB. Verbose logs report the time spent mapping each image. Android does not
let an app run pages of a file that were written to, so code that a program patches becomes memory of its own
(`vm.cpp`).

## System calls

ARM64 Windows enters the kernel with `svc #0`, with the service number in `x8`.
`trap.cpp` installs a seccomp filter that lets `svc` from the kernel's own code (and
libc's) through and makes every other `svc` raise `SIGSYS`. The handler saves the
Windows registers, switches `x18` (Windows keeps the TEB there; host code gets its own
value), and dispatches by number.

Numbers differ between Windows builds, so none are written down. At start
`bind_syscalls` (`syscall.hpp`) reads the `svc` immediate of each `Nt*` stub `ntdll`
exports, and later those of `win32u`, and binds them to handlers registered by name with
`NTSYS(NtSomething)`. A call with no handler is logged with its first arguments.

The same handler deals with what Linux keeps from user mode but Windows allows, such as
reading some system registers with `MRS`.

Windows 11 uses the atomic instructions of ARMv8.1 everywhere, and processors of ARMv8.0 do not have them. There
`oldcpu.cpp` changes the shared images as they are made: a jump stands in the place of each such instruction, to a piece of code
behind the image that does the same with load-exclusive and store-exclusive. Only what is reached from the start of a function counts
as code, since constants can look like instructions. A signal that finds a thread in such a piece takes it back to where the program believes
to be. What was not replaced traps, and the handler does its work.

## The NT side

| Area | Where |
| --- | --- |
| Virtual memory, sections, images | `vm.cpp`, `image.cpp`, `nt/vm.cpp` |
| Objects, handles, the object namespace | `object.cpp` |
| Files: drive C: is the root, Z: is the host's `/`, others by `--drive`; case-insensitive lookups. The names in large directories are kept, and watched with inotify | `fs.cpp`, `nt/file.cpp` |
| Registry: hives read in place, changes journaled next to them | `registry.cpp`, `nt/registry.cpp` |
| Events, mutants, semaphores, timers, waits | `object.cpp`, `nt/sync.cpp` |
| Directory change notifications, over inotify | `nt/notify.cpp` |
| I/O completion, named pipes | `nt/iocp.cpp`, `nt/pipe.cpp` |
| Processes and threads | `nt/process.cpp`, `nt/spawn.cpp`, `spawn.cpp` |
| Consoles: on the terminal, or in a window of Windows' own console host | `console.cpp`, `nt/condrv.cpp` |
| CSRSS, answered in place by the calling thread | `nt/csr.cpp` |
| System information, performance counters | `nt/system.cpp`, `nt/pcw.cpp` |
| ALPC, the ports under local RPC and COM | `nt/alpc.cpp` |
| Sockets, network interfaces, DNS, ping | `nt/afd.cpp`, `nt/nsi.cpp`, `nt/dns.cpp`, `nt/icmp.cpp` |
| Tokens, access checks, the security driver | `nt/token.cpp`, `nt/ksec.cpp` |
| Sound streams, the multimedia class scheduler | `nt/sound.cpp`, `nt/mmcss.cpp` |
| The user's account | `nt/accounts.cpp` |
| The time zone | `timezone.cpp` |
| Security descriptors: kept with files, not enforced | `nt/security.cpp` |
| Windows Notification Facility | `nt/wnf.cpp` |
| File locks, share modes | `nt/lock.cpp` |
| The mount manager | `nt/mount.cpp` |

**Waits.** One lock guards all signal states of a process. A thread that blocks registers a
`Waiter` that says what for: objects, a completion port, or an alert to itself. A signal wakes
only those it concerns. State shared with other processes is in the session, and a change there
also wakes the threads of other processes that wait for a shared object, and only those.

**Calls between processes.** Every ALPC port has a futex in the session. The sender of a message rings
it, and the thread that reads the port wakes without a detour through anything else. A call to a
service and back takes 0.7 to 1.7 ms on the Pixel.

**Counting messages.** `rpcrt4` frees what it has for a port when it has handled as many messages as
`NtAlpcQueryInformation` says came. So the count has to include every message, also the answers that a
thread was waiting for, or a server frees a connection that another thread still works on.

**Files that others have open.** Share modes, and the rules about deleting or replacing a file that
is mapped or runs, hold between all processes. Each open file has locks on bytes far behind any
real end of the file, one for each kind of access it uses or denies. The host's kernel keeps them
and drops them when a process dies, however it ends.

**Suspending threads.** A thread is stopped by a signal and reports the registers of its Windows
code, also from within a system call. This is what debuggers, garbage collectors and crash
handlers build on.

**The registry's journal.** Every process reads it at its start. The first one of a session writes it anew when it has
doubled, without what later records replace. A record that cannot be written whole, because the storage is full, is taken back:
half a one would hide all that follow.

**Address space.** Windows gives programs 47 bits of addresses, the phone's kernel 39. Programs are told
the Windows limits, since some check them, and what they reserve at an address of their own choosing
beyond the phone's range is refused; those tested then take what they get. Placeholders, which
Chromium and .NET use to split and replace reservations, are kept by `AddressSpace`.

**Thread-local storage.** When a slot is given to a new owner, it is cleared in all threads of the process.

**Images for two processors.** Many System32 DLLs contain two views of themselves (ARM64X): one for ARM64 programs, and one for
x64 programs. What differs is listed in the file, and `image.cpp` applies it when the process needs the other view.

**Several versions of one DLL.** Windows makes an activation context from a program's manifest and the
assemblies in WinSxS. Here (`sxs.cpp`) it says two things: common controls are always version 6, and
where the DLLs of assemblies are. Private assemblies are directories next to the program. Shared ones, such as the libraries
of Visual C++ 2005 and 2008, are put into WinSxS by installers, through `sxs.dll`. Windows' own leaves that to its servicing service,
which PocketNT does not have, so programs get `pntsxs.dll` (`driver/sxs`): it keeps shared assemblies as files, and passes the rest on to
Windows' `sxs.dll`. Of several versions of a shared DLL, programs get the newest.

**x64 programs.** PocketNT has no translator. Windows 11 for Arm brings one, Prism (`xtajit64.dll`), an ordinary DLL that `ntdll` loads
into the process of an x64 program. System DLLs run in their x64 view, whose code is still ARM64 (Microsoft calls it
[ARM64EC](https://learn.microsoft.com/en-us/windows/arm/arm64ec)), so only the program's own code is translated. What the kernel does for it:

- a map with a bit for each page (`EcCodeBitMap` in the PEB) says which code is native; the metadata of each image has the ranges;
- each thread gets a `CHPEV2_CPUAREA_INFO` and a second stack, for the translator;
- where a thread is to go on at an x64 address, after an exception, for instance, it goes to `KiUserEmulationDispatcher`;
- a thread in translated code is not stopped where it is: the kernel rings the translator's doorbell, and the thread stops at the
  next x64 instruction where its registers are known;
- the translator marks pages whose code it has translated as clean (`NtSetInformationVirtualMemory`). A write to one, by the program or by
  the kernel for it, raises an exception that the translator handles: it forgets that code, and the write is done again. Without this
  it would translate code beside data anew each time it runs;
- x64 programs may read and write at any address in an order that ARM64 only guarantees at aligned ones: such an access
  faults, and the kernel does it;
- the drivers for graphics and sound are also built for x64 (`pntd3d64.dll`, `pntaudio64.dll`), and so are `pntsxs64.dll` and `pntui64.dll`.

**32-bit programs.** They run with Microsoft's `wow64.dll`, `wow64win.dll` and `xtajit.dll`, over the 32-bit DLLs in `SysWOW64`. A process
has both: the 32-bit side below 4 GB, the 64-bit one above, but for `xtajit.dll` at the end of the 4 GB.
`wow64.dll` turns most system calls into those of 64 bits; what it passes on as it is, the
kernel reads and writes in the 32-bit layout (`g_wow`): the parameters of window messages and hooks, requests to devices
such as sockets, attributes and headers of messages between ports. The drivers for graphics and sound are also built
for x86 (`pntd3d32.dll`, `pntaudio32.dll`), as are `pntsxs32.dll` and `pntui32.dll`.

On x64 the processor runs their code itself, and Microsoft's `wow64cpu.dll` takes the place of `xtajit.dll`: it jumps from the 64-bit code segment to
the 32-bit one and back. Linux has both with the same selectors as Windows. What the kernel does for it (`arch/x64/cpu.cpp`):

- 32-bit code finds its TEB through FS, where Linux' libraries have their own data. Each thread gets a segment of its own in the LDT, and FS is that
  while the thread is in Windows code. The first instructions of every signal's handler give FS back to Linux, the last to the program;
- an exception in 32-bit code goes to the 64-bit `ntdll` on the thread's 64-bit stack, with the numbers `wow64.dll` expects;
- a thread that is stopped in 32-bit code has its registers in the processor, not where `wow64.dll` keeps them after a call.

**Job objects.** Processes can be put into jobs, with their limits and notifications. The limit on the
number of processes and ending with the job are enforced; memory and time limits are only kept (`nt/job.cpp`).

**Services.** Microsoft's `services.exe`, `lsass.exe` and `svchost.exe` run as they are. The
kernel starts the service control manager when a program first looks for one of its ports, and
the programs of `--system` run with the system's token.

**Windows sessions.** System launches and service accounts start in session 0,
interactive programs in session 1. A child takes its primary token's session.
CSR uses `\Windows` in session 0 and `\Sessions\1\Windows` in session 1.
The default directories for events, mutants, semaphores and sections are
`\BaseNamedObjects` and `\Sessions\1\BaseNamedObjects`, respectively.
`Local\` selects the default directory and `Global\` selects the first.
Both sessions still share desktop state.
See the [session tests and limits](user-boot.md).

**The user.** Programs run as a user that Windows itself knows. On a new root the host starts
`lsass.exe` once as Windows Setup would, since only then does it create its policy and accounts.
Then `pntshell.exe logon` adds the account `user`, an administrator without a password, and logs it
on; the kernel takes the token that comes out for the programs of the session. Later starts only log
on. Programs that ask `lsass.exe` for something before that is done wait for it.

**Time zone.** Android names zones as the tz database does, Windows in its own way. A table leads from
one to the other. The result is checked against the phone's offsets in January and July; if they
differ, any zone with the same offsets is used. The rules for daylight saving time are Windows' own.

**Consoles.** A console program talks to the console driver, `\Device\ConDrv`. Started from a
terminal, it finds `console.cpp` there, which is both the driver and the console host and draws
with escape sequences. Started from the desktop, it gets a window as in Windows: `nt/condrv.cpp`
is only the driver, and starts Microsoft's `conhost.exe`, which shows the window. Requests travel
between the two processes over a socket with all their input and output. Each handle to a console
keeps its own connection, so conhost hears when a program is gone, however it ended. Ctrl+C and
the close button run the control handlers of the programs in the window.

## win32k

`user32`, `gdi32` and `win32u` expect win32k, the kernel half of the window manager and
GDI. It lives in `kernel/src/win32k`.

- **Connection** (`shared.cpp`, `thread.cpp`). When `user32` connects, the kernel maps the
  data it reads without asking: SHAREDINFO, the server info with system metrics, colours
  and brushes, the handle table, and the desktop heap where window and menu objects live
  in the layout `user32` reads them in.
- **Windows and messages** (`window.cpp`, `class.cpp`, `message.cpp`, `defwnd.cpp`).
  Sending a message to a window procedure is a *user-mode callback*: the kernel calls into
  `user32` on the thread's stack and gets the result back through `NtCallbackReturn`
  (`trap.cpp`, `user_callback`). Posted and input messages wait in per-thread queues.
  System classes (Edit, Button, ...) are registered by the server; common controls are
  registered on first use by calling `comctl32`.
- **Hooks** (`hook.cpp`, `events.cpp`). A hook for one thread is called in that thread, one for
  all threads only in those of the program that set it: no DLL is carried into other programs.
  DirectUI, on which Explorer is built, also hooks the message loop itself to bring in work from
  other threads (`message.cpp`).
- **Painting** (`paint.cpp`, `dc.cpp`, `draw.cpp`, `gdi.cpp`). Every top-level window has a
  surface in the session that programs draw into through DCs; the kernel draws the non-client
  area (frame, caption, menu bar, scroll bars) unless a theme does.
- **The session host** (`host.cpp`). A process without Windows code. It composes the surfaces into
  the frame buffer, takes input in, has the visual style loaded, and cleans up after processes
  that died. When the session ends it asks every program first (`WM_QUERYENDSESSION`), and waits
  for answers but not for programs that hang. The display goes to the app through shared memory,
  or to a BMP file. A comment in the file describes what app and host say to each other.
- **Views** (`view.cpp`). The desktop can change its size at any time. A program's main window can leave it
  for a view: a screen of its own, which the window fills and where its menus and dialogs open. The app shows each
  view as an Android window.
- **Menus, moving and sizing, clipboard** (`popup.cpp`, `sizing.cpp`, `clipboard.cpp`). These
  loops run on the owner's thread as on Windows. Text is exchanged with Android's clipboard.
- **Text** (`font.cpp`). A TrueType reader (character maps, glyph outlines, metrics) and a
  scanline rasterizer that subsamples for smooth edges. Text falls back to Microsoft YaHei for
  characters the chosen font lacks.
- **Input** (`input.cpp`). Pointer, key and character events come from the app, or as lines from
  `POCKETNT_INPUT`. `TranslateMessage` maps a US layout; text from the phone's keyboard
  arrives as characters. The host also tells the app where the pointer is and its shape; with the
  mouse of the app on, the app draws that pointer itself and sends it through the same lines.

- **DPI** (`sysparams.cpp`, `dp()` in `view.cpp`). The session has one DPI, which every program is told. Metrics, frames, menus
  and system fonts follow it. The app chooses it so that a pixel of Windows is one of the screen.
- **Carets that programs draw** (`drawncaret.cpp`). Browsers and many toolkits tell nobody where their caret is, and the
  phone's keyboard has to know. After a click the host looks at what changes in the picture: an upright bar of one colour
  that comes and goes, or a band of the colour for a selection, where the pointer is the one for text.

## The shell

`shell/` is a Windows program, `pntshell.exe`, built with zig and written against public interfaces. It
asks `shell32` for the desktop, which brings the icons, their menus and drag and drop, and draws the
rest itself:

| Part | Where |
| --- | --- |
| Start: pinned and all programs, search, power | `start.cpp`, `programs.cpp` |
| The taskbar, hot keys, snapping, the clock | `taskbar.cpp` |
| The window switcher, with live thumbnails | `switcher.cpp` |
| Notification area icons and notifications | `tray.cpp` |
| The wallpaper | `wallpaper.cpp` |
| Which program opens a file, Open with, the links to Settings | `files.cpp` |
| The picture viewer | `viewer.cpp` |
| Making and logging on the user | `logon.cpp` |

In a browser (x64) the taskbar and Start are the page's: `web/ui/Taskbar.vue`, `Start.vue` and `Preview.vue`, made of WinUIOnWeb and
as large as those of Windows 11 (`tests/win11/measure.ps1` reads that from a real one). `taskbar.cpp` keeps the place free for them,
tells them what is pinned and in the notification area, and does what they ask for; `web/desktop/bar.py` is between the two. Icons and
pictures of the windows come from the session. With `kPage = false` in `taskbar.hpp` the shell draws its own again.

Some time after the desktop first came, it has Windows' own `ngen.exe` compile the libraries that PowerShell, the management
console, Windows Forms and WPF load (`shell/native.cpp`), as Windows does after its setup. The images it is
installed from have native code of three libraries only, and .NET would compile the others at every start. The programs run in the
idle class, which the kernel makes a nice value of 15. `pntshell.exe native` does it at once.

It learns about other programs' windows as any shell does, through a shell hook. Start lists the
shortcuts of the Start menu's folders and leaves out those whose programs cannot run here yet
(`programs.cpp` has the list). Folder windows and the Control Panel are `explorer.exe`'s; it runs
beside the shell and not as the shell, because its taskbar is an app package.

## Sound

The audio library that Windows programs load, `pntaudio.dll`, is our own (`driver/audio`). It has WASAPI and
the wave functions; DirectSound, XAudio2, Media Foundation, DirectShow and MCI are Microsoft's and work
on top of them. A stream is a ring in the session's memory. `pntsound` (`driver/sound/<name>`), an Android
program that the session's host starts when there is something to hear, mixes the rings into an AAudio
stream and fills the rings of those that record. A program's event for a stream is set as its buffers run
down, so nothing goes through system calls while it plays. The services Windows Audio and Windows Audio Endpoint Builder are the
same library: they have nothing to do, but programs and the Control Panel want to see them run. The volume mixer (`SndVol.exe`) works; the Sound page of the Control Panel opens, but lists no
devices, because it asks a device for an interface that is not documented.

On a Linux computer there is no AAudio. There `pntsound` leaves the mix in the session's memory, at the speed of
the sound, and who shows the session asks the host for it (`S` in `win32k/host.cpp`): `web/desktop/gateway.py` sends
it to the browser over connections of their own (`/sound/<name>`), so that it does not wait behind pictures. `pntopus`
(`web/native/sounds.cpp`) packs it to 32 to 96 kbit/s; without that program, or for a browser without WebCodecs, it goes as plain
samples, 1.5 Mbit/s. `sound.js` keeps as much as the line's unevenness asks for. To have more or less of it, it repeats or
leaves out a few milliseconds where the sound is like itself, so that the pitch stays. Where that is much, a second connection carries the
same sound, and what comes first is played. Programs that record get silence there.

On TCP one lost packet holds up what comes after it. So the page and the gateway also try to reach each other with UDP, by
WebRTC data channels: `pntudp` (`web/udp`, with [pion](https://github.com/pion/webrtc)) is the server's end, which `udp.py` starts for each page,
and `udp.js` the browser's. There are three such ways, each with a `pntudp`: one for input and small messages, one for sound, and one for pictures. Both only send outwards and ask a public STUN server for their own address, so that no port has to be open. TCP
stays, and carries everything until there is a way over UDP, and again when it ends:

- Keys, the mouse, touches and small messages go both ways at once. They are numbered, and what comes first counts.
- Sound goes over UDP, each packet with the one or two before it, so that a lost one is not missed. It goes on over TCP all the
  same, and the page plays what comes first: only the page could know that nothing gets through, and it cannot tell that from programs that are
  quiet. Until 1.0.2 the page had TCP stopped meanwhile, and there was no sound at all when UDP failed without a word.
- Pictures can go over UDP. SCTP, which WebRTC sends data with, gives up half of its speed for each lost packet: 1.0.1 left it to that, and
  showed 4 to 8 pictures a second of a video instead of 22 to 30. Now `pictures.go` finds out itself how much the line takes, as BBR does, sends
  pieces that make up for lost ones, and sends again what is missing after that. The gateway keeps each picture until it has arrived; when
  nothing arrives any more, they go over TCP after all.
- What programs draw with the browser's graphics card (`/gpu`), videos among it, goes the way of the pictures. `pntgpu` numbers its messages once
  the page asks for that, and `gpu.js` puts them in their order: none may be missing.

Many mobile networks give each connection another port, so that the two do not find each other. For them `pntudp` can use a relay (TURN), if there is
one: `relay.py`. Only the server knows how to get into it; the browser sends to its address as it would to the server's. What goes through it is
counted in both directions, and at the month's limit it is given up for TCP.

The second connection over TCP stays as well. What comes over UDP does not count as a sign that TCP is alive: when nothing has come for 15 s
over the connection that brings the pictures, the page connects again. The server sends no sound over UDP while that takes much longer, also
where the user has chosen UDP.

The user can choose in the ball, for pictures, for sound and for input by itself: automatic, UDP without the relay, UDP only through it, or TCP. Each browser keeps its choice. `pntudp` is started
anew for another one; until that way is there, or where it does not come, all of it goes over TCP.

The shared folder is the user's Downloads (`files.py`, `web/ui/files.js`; `WEBNT_FILES`). Downloads are plain HTTP with ranges, or a connection by WebRTC
of their own, for which `pntudp` runs once more and reads the file itself. Uploads come over a WebSocket, whose server says of each piece that
it is there, and are kept in `uploads/`, beside Windows, until they are whole. So that keys and pictures do not wait behind files, the way
there and back is timed while one goes: `Pace` in `files.py` slows downloads down, and the page has less of an upload on the way. While something is under way a
page that has lost its connection does not begin anew by itself. Links are not followed: a program could make one that leads out of Windows.

Automatic means TCP for pictures, until they come late there and UDP takes no longer; and back again when they come later over UDP (`Twin.judge`). The test in the page of the settings (`direct.py`, `web/ui/direct.js`) shows whether
there can be a way over UDP, and how fast and even it is.

## Graphics

Direct3D, DXGI, Direct2D, DirectWrite and DirectComposition are Microsoft's DLLs. What they
need from the kernel is DXGK, the `D3DKMT*` calls (`win32k/dxgk.cpp`): adapters, contexts,
allocations, presents. Two adapters are listed.

- **WARP.** `d3d10warp.dll` draws on the processor, inside the program. The kernel gives it
  memory and shows its frames.
- **The GPU.** Windows' Direct3D runtime loads our display driver, which draws with Vulkan:

```text
program → d3d11.dll → pntd3d.dll ──ring and arenas──► pntgpu → Vulkan driver of the phone
          Microsoft   driver/umd     shared memory     driver/gpu, an Android program
```

  `pntgpu` is a program of its own because the phone's Vulkan driver needs Android's C library,
  which cannot live in a process laid out for Windows. The zygote starts one for each program
  that uses the GPU. The driver writes commands into a ring; vertices, constants and textures
  on their way are in Vulkan memory mapped in both. Shaders come as DXBC (shader models 4 and
  5) and are translated to SPIR-V once (`dxbc.cpp`). This translates a graphics language for
  the GPU, not processor instructions.

  The driver speaks the interface of WDDM 2.0, which gives programs fences: one device signals what it
  has drawn, and another, or the program, waits for it. New programs, browsers above all, pass textures
  from device to device that way (`dxgk_share.cpp`). It works inside one program, not between two.

On x64 the GPU is that of the computer whose browser shows the desktop, and `pntgpu` is another program (`driver/webgpu`):

```text
program → d3d11.dll → pntd3d.dll ──ring and arenas──► pntgpu ──socket──► gateway.py ──WebSocket──► gpu.js, a worker → WebGPU
```

It turns the driver's commands into lists of WebGPU's, and DXBC into WGSL (`wgsl.cpp`); the worker only carries them out. Of the
shared memory it sends what changed. The gateway has the socket only while there is a browser with a real GPU; without it there is
no GPU adapter, and programs get WARP. When the browser goes, programs lose their device, as after a GPU reset, and make a new one.
A present stays in the browser as it was until the page has heard of it from the kernel, which takes another way and longer.

**The desktop's own picture** is packed by `pntpicture` (`web/native/pictures.cpp`), of which `gateway.py` starts one for each
viewer. It remembers what the browser shows. What has only moved up or down is moved by the browser; of the rest the tiles of 64 x 64
pixels that differ are sent, with a palette where they have few colors. When answers take longer than 30 ms, photographs come as JPEG
first, and better when nothing else has changed for a while. Without that program the gateway sends what has changed as it is.

**Drawing commands**, an experiment that is off unless `/settings` or `WEBNT_COMMANDS=1` turns it on. win32k writes down the text, fills
and copies that programs draw, also those that reach the window through a bitmap (`win32k/commands.cpp`), and with each picture
says which of them are seen in it, in a ring that the gateway reads together with the pixels. They are only hints: `pntpicture` does them in
what the browser shows, exactly as the browser will, and sends them for the tiles where they help and are less than the pixels. What is
still different then goes as pixels, like all else. So a program that draws what no command says, or a command that is wrong, costs bytes
but never shows anything wrong.

**Lines that are slow or lose packets.** Everything goes over TCP, because hosters pass nothing else on, and TCP stops for each lost
packet. The gateway measures what the line carries (`Line`) and keeps only so much on the way that an answer to the mouse does not wait
behind old pictures. When pictures have to wait for that, photographs and what moves like a film become rougher, step by step: a lower
JPEG quality, then half as many pixels across and down. Only at the end of that there are fewer pictures. They become better again when
the line has room, and what no longer moves is sent well. Messages of up to 4 KB, the keyboard's and the mouse's too, go
over a second connection as well when the server is far away (`Twin`). When the connection is lost, the page comes back by itself.

**Pictures a second.** Programs are told the refresh rate of the user's screen, 60 to 120 (`H` in `win32k/host.cpp`), and `pntgpu`
lets as many pictures be on the way as the distance needs, and fewer when the browser falls behind. It stays at 60 when data costs
money or the server's processor is busy.

**Direct3D 12** runs on WARP with display driver model 2: programs submit command lists to queues, wait
for fences in shared memory, and use the GPU's addresses, which for WARP are those of the process
(`dxgk_work.cpp`). The kernel keeps the order of submissions, waits and signals; WARP's threads draw.
**Direct3D 9** is WARP's too, which has that driver interface itself.

The GPU adapter is there when `pntgpu` is next to the kernel and `pntd3d.dll` in System32;
otherwise programs get WARP. The app first runs `pntgpu --probe`, which opens the driver, looks for what
is needed and draws a picture into shared memory. If that fails, crashes or hangs, it starts Windows with
`POCKETNT_GPU=0`.

GPUs differ, and `pntgpu` makes up for it (`server.cpp`):

- **Memory** has to be the GPU's and the program's at once. There are four ways, and the first that works is taken: Vulkan exports it
  (PowerVR, Adreno); the same for a buffer that is not told of it (Xclipse); as a dma-buf; or Linux allocates it, from
  `/dev/dma_heap` or the older `/dev/ion`, and Vulkan imports it (Mali). Each is tried by writing on one side and reading on the other.
- **Vulkan 1.1** (`g_old`): render passes and framebuffers stand in for dynamic rendering, and all state is part of the pipelines.
- **What is missing** is done otherwise: buffers and images of zeros for null descriptors, copies for instance steps, two
  passes for blending with two sources, 32 bits of depth for 24, and block formats are unpacked on upload.

**Presenting.** There is no DWM. A frame is copied into the window's surface, for both the blt
and the flip model. Trees of DirectComposition visuals are drawn by the process that made them
into an overlay of its window (`dcomp.cpp`). This happens on a thread of its own, so that a present does not wait for it, and
  only what has changed goes to the screen. A visual can also belong to another process than the
window, as in Chromium, whose GPU process draws for the browser's windows.

When the browser goes (the page is loaded again, the connection breaks), what programs had on its GPU is gone with it. While nobody
looks, `pntgpu` says at once that everything is done, so programs go on. Once somebody looks again, the driver reports the device
as removed, and the host has the windows drawn again (`G`), by which their programs notice. Chrome and Edge start their GPU process
anew then: on the new browser's GPU, or with the processor when it has none. They would count each such end as a crash, and give the
GPU up after three, so the kernel says that their GPU process has ended well (`NtTerminateProcess`). A program that wants to read
what was drawn while nobody looks waits for up to eight seconds, and then loses its device.

What the browser's GPU has drawn stays in the browser. `pntgpu` puts a mark (`KeptPicture`) where the pixels of a present would be.
For the kernel such a frame has no pixels: the window, or the part of the overlay where the visual is, becomes a hole in the
desktop's picture, whose fourth byte says how much is seen of what is behind. The host tells the page which picture went to which
surface (`k` lines) and where the surfaces are (`b` lines); the page has canvases there, behind the desktop's (`desktop.js`).
A line brings pictures in bunches that were presented evenly. A `k` line ends with when that was, and while one picture comes after
another the worker shows each as much later as the late ones lately needed, at most a quarter of a second (`pace.js`). When
something is pressed, typed or scrolled, nothing waits.

A window that is dragged is not sent again and again. The host takes it out of the desktop's picture and gives it one of its own,
with its shadow (`Lift` in `win32k/host.cpp`; `L`, `D`, `B` and `M` lines), and from then on tells only where it is. The page keeps
that picture on top of the desktop's and puts it where the pointer is before the server knows, however long the connection is. When
it is let go it is part of the desktop's picture again. Both changes come with a picture: the frame's header says which window is not
in it, so that nothing is missing or there twice for a moment. A window that is mixed with what is behind it stays in the desktop's
picture, as does everything for a display that has not said that it can do this (`L`).

Each finger on a touch screen goes to the kernel by itself (`win32k/touch.cpp`), and is a pointer to the program under it
(`WM_POINTER*`). What a program leaves to `DefWindowProc` becomes the mouse: a tap is a click, a finger that is held a right
click, one that moves scrolls, two enlarge with Ctrl and the wheel, and one that is held first, or is on something to take hold
of, drags. On a window's frame and in menus a finger is the mouse at once. Programs are told of a touch screen (`SM_DIGITIZER`)
from when a browser with one has connected; those that were open before may only find out when they start again. There are no
`WM_NCPOINTER*` messages, no `WM_TOUCH` and `WM_GESTURE` (`RegisterTouchWindow` fails, and such a program goes on with the
mouse), and no pens.

What the mouse does is shown before the server has done it (`web/desktop/ahead.js`). The host tells the page where the windows are,
their order, and where each can be dragged by (`W`); for a caption of the program's own it asks the program, with `WM_NCHITTEST`, as
soon as the pointer is over the window. The page keeps the pictures of the windows as it has seen them, in memory only. So a window
goes with the pointer at once, over what was behind it, and one that is clicked comes to the front at once. The wheel moves the
page under the pointer at once too (`scroll.js`): how far a turn goes is learned from the first one in each place, and what comes
into view is empty until it is there. For windows drawn with the GPU the worker does that, which compares each picture with the
one before. A window that was put away is shown as it was when its button on the taskbar is pressed; the shell tells where the buttons
are (the window property `PntButton`). All of this is a guess, which the server's picture replaces when it comes. The page asks
the server something right after the mouse, and gives the guess up only when that was answered and nothing has happened for a while: on a
busy line the answer comes as late as all else, and a window that was dragged must not jump back meanwhile.

The same is done for a finger that scrolls, and for what rolls on after it was let go (`ahead.js`: finger). The page does what
the kernel will make of the finger, from the same numbers. How far a program scrolls is learned apart from the wheel, and
guessed until then. A program that scrolls with the finger by itself, as browsers do, goes exactly as far as the finger; the
host says which do (`W`), as it sees whether they leave the finger to `DefWindowProc`. How far these roll on is learned. While a
finger scrolls the page asks the server every 300 ms how far it is, so that a line that stops for a moment does not pull the
page back.

Tiles of the desktop's picture that go away after a while are kept by the page, up to 32 MB of them, in memory. When the same tile comes
again, as with a menu or a window that was behind another one, `pntpicture` only says where it is kept.

`Windows.UI.Composition`, with which Office draws its pages, makes the same visuals and more: brushes with colours and pictures,
clips, and expressions that move one thing by another. What a program scrolls is an `InteractionTracker`, and the window manager
tells it where that is. `pntui.dll` (`driver/ui`) does so instead: programs get it for this one class, and it passes all else on to Windows' own.
Shadows, effects and animations by key frames are not drawn.

Known limits:

- With WebGPU there is no tessellation, stream output, wireframe or LOD bias, and there are 4 samples at most. Of geometry shaders there
  are those of points, which run in the vertex shader, and those that only pass lines and triangles on: browsers have no others. What a
  program draws with the rest is left out. A picture of the screen that a program or the kernel takes is black where the holes are, and
  what is half transparent has nothing of the desktop behind it.
- There is no Direct3D 12 on the GPU, and none of 9: both draw on the processor.
- The GPU driver does not share textures between processes, has no pipeline statistics, counts
  stream output for stream 0 only, does not copy the stencil half of a depth buffer, and cannot
  read block formats back that the GPU lacks and that are unpacked on upload: BC6H and BC7 on PowerVR, also BC4 and BC5 on Xclipse,
  all of them on Mali.
- Where a driver does not count what is streamed out (Mali-G76), `DrawAuto` draws nothing.

## The Android app

`app/` is a small Java app built without Gradle (`scripts/build_apk.sh`). The kernel ships
as `lib/arm64-v8a/libpocketnt.so`, since an app may only execute files from its native
library directory; `libpntgpu.so` next to it is `pntgpu`. The app imports a root into its
private files, or makes one on the phone (below). `libpntsound.so` is `pntsound`. The APK also carries
`pntshell.exe`, `pntd3d.dll`, `pntaudio.dll`, `pntsxs.dll` and `pntui.dll` and replaces those in the root when they differ.

`Session` starts the kernel (`--session`) and lives as long as the app, kept alive by a foreground service.
`MainActivity` shows the desktop, `ProgramActivity` one program's window. Each connects to the host's socket on its
own, gets a frame buffer as shared memory with the rectangles that changed, and sends input (`Link`, `PanelView`).
The desktop's connection also carries clipboard text, the list of windows, and requests to start programs.

**Setup.** `setup/` is `pntsetup`, an Android program that reads Windows images: UDF in ISO files, and WIM with
its compressions LZX and LZMS. It makes the same root as `scripts/make_rootfs.py`, with one thread for each
processor, and checks what it unpacks against the image's checksums.
In the app, `WindowsImage` knows the files on Microsoft's server with their sizes and SHA-256 sums, and downloads them;
`Setup` has the pages, and gives the checked file to `pntsetup`. A new root takes the old one's place only when it is
complete, and then the user's folders move over (`Kernel.replaceRoot`).

**Files.** With Android's permission the phone's storage is drive D:. Files that other apps open or share go to
`Downloads` in Windows, unless they are on D: already. *Open in Android* and *Share with Android* in Explorer's menu
hand a file to Android.

**Discs.** Opening an `.iso` starts `pntshell.exe mount`, which has the kernel mount it (`nt/disc.cpp`). The readers for UDF and ISO 9660 with
Joliet run only then: they make the tree of the disc beside the root, in `rootfs.disc`, with files of the right size that take no space, and note at each
file where on the disc its contents are. So names, sizes and lists are those of ordinary files. Reading reads from the image; a file that is mapped, as
programs are, is copied first, once. Drive E: is there for every process while a disc is in it, and refuses to be written to.
