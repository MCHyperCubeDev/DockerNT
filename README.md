<img src="web/desktop/apps-512.png" width="96" height="96" alt="The dockerNT icon">

# dockerNT

**English** · [简体中文](docs/readme/zh-CN.md) · [繁體中文](docs/readme/zh-TW.md) · [日本語](docs/readme/ja.md) · [한국어](docs/readme/ko.md) · [Español](docs/readme/es.md) · [Русский](docs/readme/ru.md)

**Run Windows 11 programs on x64 Linux, without a virtual machine, and use the desktop in your browser.**

dockerNT is a user-mode NT kernel. It loads unmodified Windows programs and Microsoft's own DLLs into ordinary Linux processes, where x64 code runs directly on the processor, and it answers the system calls they make. There is no virtual machine. 32-bit programs run too.

**New in 1.0.3**: a shared folder in the floating ball, the mouse in 3D games, and sound over its own UDP way; it repairs silence through a relay, black pages and tearing while scrolling. Coming after it, and already in the `trial` image and in these pictures: a choice of way for the pictures too, Google Maps drawing, and more even pictures on an uneven line.

![The Start menu and the taskbar](docs/images/desktop.jpg)

| Where Windows comes from | The floating ball |
| --- | --- |
| ![Where Windows comes from](docs/images/setup.jpg) | <img src="docs/images/ball.jpg" alt="The floating ball" width="260"> |

| The list of programs | A program in a tab of its own |
| --- | --- |
| ![The list of programs](docs/images/programs.jpg) | ![A program in a tab of its own](docs/images/tab.jpg) |

| Settings | Login |
| --- | --- |
| ![Settings](docs/images/settings.jpg) | ![Login](docs/images/login.jpg) |

| Window previews | Task Manager |
| --- | --- |
| ![Window previews](docs/images/preview.jpg) | ![Task Manager](docs/images/taskmgr.jpg) |

| The shared folder | Google Chrome |
| --- | --- |
| ![The shared folder](docs/images/files.jpg) | ![Google Chrome](docs/images/chrome.jpg) |

<img src="docs/images/phone.jpg" alt="The desktop on a phone" width="300">

[Releases](https://github.com/MCHyperCubeDev/DockerNT/releases) · [Container image](https://github.com/MCHyperCubeDev/DockerNT/pkgs/container/dockernt) · [All the details](docs/run-x64.md) · [Report a problem](https://github.com/MCHyperCubeDev/DockerNT/issues)

These pictures are of the latest code: the desktop is a real Windows 11 26H2 in English on a GitHub test machine; login, setup, settings and the floating ball are the pages themselves, shown with a stand-in desktop.

## Status

dockerNT is young, and many programs will not start yet. Every version is tested automatically with a real Windows 11 26H2 in English and Chinese. Real phones and graphics cards have had little testing, so this is where [your report](https://github.com/MCHyperCubeDev/DockerNT/issues) helps most.

| Area | Works today |
| --- | --- |
| Ways to run | Docker, directly on Linux or WSL 2, or a cloud platform that takes a container image |
| Windows | Downloaded from Microsoft, taken from the computer's own Windows (only read), or from your ISO, ESD or WIM file |
| Desktop | Icons, wallpaper, windows, a clipboard, and a size and sharpness that follow your screen |
| Shell | A Windows 11 taskbar and Start in the page with search and window previews, built with WinUIonWeb |
| Tabs | A browser tab for each program, which can be installed as an app |
| Phones | Ten fingers of multi-touch, the touch keyboard, a floating ball for connection, GPU and data use |
| Files | A shared folder: upload in the page, or drag into Downloads in Windows and take it from the page |
| Programs | Microsoft Edge, Google Chrome, Explorer, Notepad, Task Manager, Registry Editor, `cmd.exe` |
| 32-bit programs | Through the 32-bit part of Windows, set up by itself |
| Graphics | Direct3D 11 on the graphics card of the device with the browser, through WebGPU; otherwise on the processor |
| Sound | Programs play in the browser; recording is silent |
| Network | UDP direct or through a TURN relay, else TCP; picture quality goes down before frames do on a weak line |
| Sharing | A password, and a public mode (off at first) that puts Windows back when everybody has gone |

dockerNT runs x64 and 32-bit x86 programs. ARM64 programs do not run on it.

Not supported: Store and other packaged apps, Direct3D 12 on the graphics card, printing and recording.

**On security.** Windows' own boundaries, such as file permissions, are kept but not enforced inside. Do not use dockerNT to open what you do not trust. Run directly, programs can reach your files; in Docker only the container's. Offer the page only over HTTPS.

## Install

You need an x64 processor, 4 GB of memory, about 15 GB of free space and a license for Windows 11. No virtual machine, no `--privileged`.

1. Download `dockernt-1.0.3-x64.zip` from the [releases](https://github.com/MCHyperCubeDev/DockerNT/releases) and unpack it.
2. On Windows start [Docker Desktop](https://www.docker.com/products/docker-desktop/) (or run `wsl --install -d Ubuntu-24.04` as an administrator) and double-click `dockernt.cmd`. The browser opens; the password is in the window.
3. Choose where Windows comes from and accept Microsoft's terms. The zip and the image contain no Windows files. The desktop appears by itself.

On Linux (Ubuntu 24.04):

```sh
bash dockernt.sh            # takes Docker if it runs
bash dockernt.sh --direct   # does without Docker
```

With Docker alone, then open <http://127.0.0.1:8080>:

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.3
```

On a cloud platform such as Altare: image `ghcr.io/mchypercubedev/dockernt:1.0.3`, port `8080` (HTTP and WebSocket), data folder `/data` (15 GB), 4 GB of memory, no start command. Set `DOCKERNT_PASSWORD` (12 characters or more, not only digits, at least 6 different ones), `DOCKERNT_ADMIN_PASSWORD` (another one, for changing the settings of a public desktop) and `TZ`, such as `Europe/Berlin`.

[Install in detail](docs/run-x64.md)

## Use

A tap is a click, a long press a right click, one finger scrolls and two zoom. The ball at the side of the page opens what there is besides: frames per second, ping, the ways of pictures, sound and input, data use, whether the graphics card draws, the touch keyboard, the shared folder, full screen, tabs mode and the settings.

`stop`, `reinstall` and `uninstall` are the other commands, for example `dockernt.cmd stop`. To update, unpack the new version over the old folder, or change the tag of the image; your Windows stays.

## How it works

![dockerNT's architecture, from top to bottom: unmodified programs; Windows' own DLLs; system calls, caught with seccomp; dockerNT with its kernel, drivers and shell; Linux and the browser](docs/images/dockernt-architecture.svg)

- **Loading.** dockerNT maps `ntdll.dll` and the program, sets up what Windows would, and lets Microsoft's own loader do the rest.
- **System calls.** A seccomp filter catches the system calls of Windows code, and dockerNT serves them. The call numbers are read from the DLLs at start, so it is not tied to one Windows build.
- **Processes.** Every Windows process is a Linux process. Windows, registry changes and shared kernel objects live in memory that all of them map.
- **Shell.** The desktop's icons and folder windows are Microsoft's code. The taskbar and Start are a web page of dockerNT's own.
- **Graphics.** Microsoft's Direct3D runtime loads dockerNT's display driver, which sends the drawing to the browser's WebGPU. Without it, Microsoft's software renderer draws.
- **Picture and sound.** The browser shows what changed, decodes video itself and moves dragged windows.

[Architecture](docs/architecture.md)

## Documentation

- [All the details](docs/run-x64.md): every way to run it, settings and troubleshooting
- [Architecture](docs/architecture.md): how each part works
- [Development](docs/run-x64.md#build): build, run from a shell, debug, test
- [Roadmap](docs/webnt-roadmap.md): what is done and what comes next
- [Versions](docs/releases/): what each version brought
- [PocketNT](docs/pocketnt.md): the project dockerNT comes from

## Clean room

dockerNT is PocketNT's original work and our changes to it, written from public documentation, public structure layouts, and observation of what Windows programs ask for at run time. It contains no Microsoft code and none of Microsoft's files.

## Thanks

To [PocketNT](https://github.com/everettjf/PocketNT) by everettjf, which runs Windows programs on Android. dockerNT is built on it.

To [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb) by Furry-Xiyi: WinUI 3 controls with acrylic for Vue on the web, under the MIT license. The pages of dockerNT are made with it. If you want your web app to look and behave like Windows 11, we recommend it: try it and give it a star.

## License

[GPL-3.0](LICENSE), with PocketNT's [additional terms](ADDITIONAL-TERMS.md) for its name and icon. You may use, study, change and share dockerNT; what you distribute that is built on it has to be under the same license, with its source. The license covers dockerNT only. Windows and the programs you run have their own.

### Name and icon

dockerNT, called WebNT before 1.0, is a changed version of PocketNT, under a name and an icon of its own. It is an independent project, not affiliated with PocketNT, Docker, Inc. or Microsoft. Windows is a trademark of Microsoft.
