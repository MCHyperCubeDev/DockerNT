# dockerNT

**English** · [简体中文](docs/readme/zh-CN.md) · [繁體中文](docs/readme/zh-TW.md) · [日本語](docs/readme/ja.md) · [한국어](docs/readme/ko.md) · [Español](docs/readme/es.md) · [Русский](docs/readme/ru.md)

**Windows 11 programs on x64 Linux, without a virtual machine, with the desktop in your browser.**

A user-mode NT kernel answers the system calls of Windows' own DLLs, and unmodified x64 programs run directly on the processor.

![Taskbar and Start](docs/images/desktop.jpg)

## Features

- **No virtual machine.** No KVM, no `--privileged`, no root: an ordinary container is enough. 64-bit and 32-bit programs run.
- **Three ways to run it.** In Docker, directly on Linux or in WSL 2, or on a cloud platform that takes a container image.
- **Windows 11 taskbar and Start** in the page, with window previews. Sound, full screen, and a desktop that follows the size and sharpness of your screen.
- **A tab for each program.** Each program can have a browser tab of its own, and be installed from the browser as an app.
- **Phones and tablets.** Up to ten fingers of multi-touch, and a floating ball with the touch keyboard, connection, GPU and data use.
- **Made for slow lines.** Video is decoded and dragged windows are composed by the browser; sound and input have their own connection, over UDP where it gets through.
- **Your graphics card draws.** Programs that use Direct3D 11, such as Edge and Chrome, can draw through WebGPU with the card of the device whose browser is open.
- **Public mode.** Off at first: when everybody has gone, Windows goes back to what it was.
- **Three sources of Windows.** Microsoft's download, the Windows on your computer (only read), or your own ISO, ESD or WIM file.
- **None of Microsoft's files included.** You need a license for Windows 11.

**In the development version, for the next release:** a settings page, a TURN relay and a choice of UDP or TCP, lower picture quality instead of fewer frames on a weak network, and drawing commands as an experiment.

| A tab for each program | Settings (next release) |
| --- | --- |
| ![A tab for each program](docs/images/programs.jpg) | ![Settings (next release)](docs/images/settings.jpg) |

| Edge | Floating ball |
| --- | --- |
| ![Edge](docs/images/edge.jpg) | <img src="docs/images/ball.jpg" alt="Floating ball" width="220"> |

Tried so far: Edge, Chrome, Explorer, Notepad, Task Manager, `cmd.exe`

## Install

You need an x64 processor, 4 GB of memory and about 15 GB of free space. Get `dockernt-1.0.1-x64.zip` from the [releases](https://github.com/MCHyperCubeDev/DockerNT/releases) and unpack it.

### Windows

1. Start [Docker Desktop](https://www.docker.com/products/docker-desktop/). Without Docker, run `wsl --install -d Ubuntu-24.04` as an administrator.
2. Double-click `dockernt.cmd`. The browser opens; the password is in the window.
3. Choose where Windows comes from. The desktop appears by itself when it is installed.

### Linux (Ubuntu 24.04)

```sh
bash dockernt.sh            # takes Docker if it runs
bash dockernt.sh --direct   # does without Docker
```

### Docker, without the zip

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.1
```

Then open <http://127.0.0.1:8080>.

### Cloud platforms, such as Altare

| Field | Value |
| --- | --- |
| Image | `ghcr.io/mchypercubedev/dockernt:1.0.1` |
| Port | `8080` (HTTP and WebSocket) |
| Data folder | `/data`, 15 GB |
| Memory | 4 GB |
| Start command | leave empty |
| `DOCKERNT_PASSWORD` | 12 characters or more, not only digits, at least 6 different ones |
| `TZ` | your time zone, such as `Europe/Berlin`; otherwise UTC |

Open the address of the app, log in and choose the download. If the start fails, the page says why. Only offer the page over HTTPS.

## Use

- `stop`, `reinstall` and `uninstall` are the other commands, for example `dockernt.cmd stop`.
- **Update:** close the starting window, unpack the new version over the old folder and start it again. On a platform, change the image's tag. Your Windows stays.
- **Is the GPU used?** Click the ball at the side of the page: what it opens says it. Or open `edge://gpu` in the desktop's Edge: `dockerNT Graphics` is your card, `Microsoft Basic Render Driver` or "Software only" the processor. Restart Edge after a change; `?gpu=0` at the end of the address turns it off.

[All the details](docs/run-x64.md)

## Limits

- No Direct3D 12 on the graphics card, no Store apps; recording is silent.
- Drawing through WebGPU is tested with a software adapter; on real cards and phones it has had little testing.
- In 1.0.1, video can stutter while the desktop goes over UDP: add `?udp=0` to the address.
- Windows' own boundaries, such as file permissions, are not enforced inside. Do not open what you do not trust. Run directly, programs can reach your files; in Docker only the container's.

## Recommended: WinUIonWeb

The pages of dockerNT (login, setup, settings and the floating ball) are built with [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb) by Furry-Xiyi: WinUI 3 controls, with acrylic, for Vue on the web, under the MIT license. If you want your web app to look and behave like Windows 11, try it and give it a star.

## More

[Build and details](docs/run-x64.md) · [Architecture](docs/architecture.md) · [Roadmap](docs/webnt-roadmap.md) · [Report a problem](https://github.com/MCHyperCubeDev/DockerNT/issues)

dockerNT, called WebNT before 1.0, is a changed version of [PocketNT](docs/pocketnt.md), which runs Windows programs on Android. License: [GPL-3.0](LICENSE), with PocketNT's [additional terms](ADDITIONAL-TERMS.md) for its name and icon. It is an independent project, not affiliated with PocketNT, Docker, Inc. or Microsoft.
