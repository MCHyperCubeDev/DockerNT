# WebNT AMD64 — experimental Linux runtime

This branch extends PocketNT's original NT compatibility kernel to native AMD64 Linux.
It is **not** a Windows virtual machine, an OS installation or Wine/QEMU.

## Verified milestones

- [Native kernel boot, real Microsoft cmd.exe, About dialog and WebGPU presentation](https://github.com/MCHyperCubeDev/DockerNT/actions/runs/52127871201)
- [Live HTTP frame delivery and browser click dismissing real winver.exe](https://github.com/MCHyperCubeDev/DockerNT/actions/runs/52129021601)

Windows 11 26H2, OS build 26300.9457, was imported from verified Microsoft media;
the genuine x64 command interpreter and Win32 About dialog ran on Linux.
The browser click was delivered to the NT mouse input path and the process exited 0.
The separate capture renderer compared browser screenshot pixels to the original framebuffer.

## Run locally on an isolated x86-64 Linux server

Use an unprivileged account, an appropriate Windows license and a disposable test environment.
Do not expose the experimental NT kernel or its bridge directly to the public internet.
The compatibility layer is not a security boundary; guest applications must be trusted.
Do not distribute Microsoft executables or media with this repository.

Build and import the official, pinned x64 test image (more than 6 GB download):

```sh
sudo apt-get install -y cmake ninja-build g++ gcc-mingw-w64-x86-64 python3 wimtools curl   # and zig 0.17
scripts/build_kernel_x64.sh && scripts/build_shell.sh x86_64 && scripts/build_driver.sh
scripts/install_x64.sh "$(python3 scripts/test_x64_media.py --fetch-only | tail -1)" pnt
```

Launch the live session:

```sh
scripts/run_webnt_live.sh pnt/rootfs winver.exe
```

The HTTP bridge listens only on `127.0.0.1:8765` and the terminal reports the
directory containing the raw kernel BMP frame and log. To access a remote
server from your computer, use an authenticated SSH tunnel rather than opening
the bridge to the public internet:

```sh
ssh -L 8765:127.0.0.1:8765 USER@YOUR_SERVER
```

Then visit `http://127.0.0.1:8765/` locally. The experimental browser client
polls changed native framebuffer PNGs and relays validated pointer/key input;
it attempts WebGPU offscreen rendering and uses Canvas2D presentation.
This is framebuffer transport, not Direct3D command remoting or a high-rate video codec.

The whole desktop, with a password and sound, is `scripts/run_desktop_x64.sh pnt`.

## Remaining work

Broader app compatibility, full exception/APC support, missing branding resources,
high-rate dirty rectangle transport, GPU acceleration beyond the software adapter
used in CI, session isolation/authentication and safe production deployment remain
unverified. No publicly accessible VPS is provisioned by the current CI.
