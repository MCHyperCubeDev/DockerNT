# WebNT development roadmap

## Goal

Run unmodified Windows x64 applications natively in user-mode processes on an x86-64 Linux host, without relying on ARM64 or Prism. Provide a browser desktop; progressively offload compatible Direct3D 11 rendering to the client's WebGPU device.

## Baseline

PocketNT main at `c96833d2731c2c4acab928bc59437e24150b1d52`. The existing implementation and Android targets are retained until replacement paths are tested. The original project is GPL-3.0. Windows images and Microsoft binaries are not part of this repository.

## Milestone 1: native x86-64 kernel

- Introduce architecture-specific register context, Windows x64 ABI entry/return and callback assembly in place of ARM64 registers and `enter.S`.
- Implement x64 NT syscall dispatch from Windows ntdll stubs: distinguish guest syscall instructions from host Linux calls, preserve Windows register/stack conventions, and handle SIGSYS, exceptions, APCs and thread contexts.
- Set up Windows x64 GS-based TEB access, PEB, loader state and KUSER_SHARED_DATA using x64 layouts; protect Linux host TLS and ABI separately.
- Load AMD64 PE32+ binaries natively; handle AMD64 relocation/import/unwind metadata, and keep ARM64EC/Prism logic out of the x64 path.
- Adapt process creation, memory mapping, shared sessions, host page size, time and CPU feature reporting. Audit architecture-specific code in kernel/src/nt and win32k.
- Build x64 pntshell and drivers; adapt setup/rootfs tooling to a legitimately obtained x64 Windows image. Do not check Windows binaries into Git.
- Establish x86-64 native Linux CI. Start with an owned test PE and then a minimal ntdll-backed console program. Verify syscall handling, exit status, memory, and thread/process creation. Only claim Windows app compatibility after tests pass.

## Milestone 2: browser desktop, CPU rendering

- Reuse the session host socket (kernel/src/win32k/host.cpp), framebuffer, dirty rectangles, and input protocol; adapt to authenticated HTTPS/WebSocket.
- Stream initial frames and changed rectangles to a browser Canvas; forward keyboard, pointer, resize and clipboard events within the user's session.
- Start with single-user Linux VPS operation and WARP/CPU rendering. Validate a console, Notepad and Explorer before broader compatibility.

## Milestone 3: client-side WebGPU

- Extend driver/common/protocol.hpp through a versioned, network-safe command and resource bridge; local ring and shared memory are not network transports.
- Build a browser renderer for buffers, textures, shaders, pipelines, drawing and presentation. Test DXBC-to-SPIR-V-to-WGSL conversion and implement capability negotiation; unsupported graphics features need an explicit fallback.
- Batch updates and cache resources. Correctly implement GPU queries/readback, submission fences, reconnect and window composition; avoid a full framebuffer round trip for each 3D frame.
- Use the existing guest GPU tests as a correctness reference, starting with the simplest scenes.

## Deployment and safety

Target ordinary amd64 Linux VPS with a separately isolated session per user. Confirm required seccomp, ptrace/process-memory and namespace behavior on the chosen host before claiming container support. Do not expose PocketNT's internal socket directly over the Internet or expose the host filesystem as the guest Z: drive. Require authentication, enforce CPU/memory/storage quotas, isolate guest processes and restrict external access. PocketNT does not itself enforce all Windows security boundaries.

Keep user-provided Windows files and data out of Git; the Windows license is independent of GPL-3.0.

## Status

**Native x64 milestone 1A:** `scripts/test_x64.sh` runs a real, self-authored AMD64 PE32+ fixture directly on Linux. The probe validates a separate guarded guest stack, GS-based TEB access, x64 NT-stub decoding, seccomp/SIGSYS dispatch, register and stack arguments and a 64-bit result. Unknown calls return `STATUS_NOT_IMPLEMENTED`. The original ARM64 stub decoder is also covered. This is a fixture-only execution environment, not a complete Windows loader or security sandbox.

**Windows media integration:** `scripts/test_x64_media.py` automatically fetches and validates the pinned Windows 11 26H2 Professional x64 ESD published in Microsoft's official [products.xml](https://www.microsoft.com/en-us/download/details.aspx?id=108844). Microsoft’s catalog publishes an HTTP CDN URL; the pinned SHA-256 and exact byte length authenticate the downloaded media before extraction, and HTTPS certificate verification is not disabled. It selects an AMD64 Professional image using the WIM metadata, imports selected System32 files into `build/x64/media/rootfs` and inspects real ntdll/win32u exports. The image is ~6.2 GB; CI downloads it only on media-specific changes or manual workflow dispatch. Use only with an appropriate Windows license. Media and extracted DLLs are never committed, cached or uploaded as artifacts.

### Run the current milestone

```bash
scripts/test_x64.sh
# Optional: install wimtools, then fetch/import/inspect Windows media.
python3 scripts/test_x64_media.py
```

The synthetic fixture and metadata/integrity tests run without Microsoft binaries. GitHub Actions runs them on x64 Linux. A genuine Windows program through ntdll, loader relocations/imports, thread/process support and the browser/WebGPU frontend still need implementation. Do not run untrusted programs or interpret the fixture as Windows application compatibility.


## Browser graphics prototype (WNT1)

The x64 fixture calls a custom test-only rectangle service, producing an actual 116-command binary packet on Linux. `web/prototype/bridge.wat` validates the packet in WebAssembly; `render.js` creates the client-side WebGPU vertex pipeline (Canvas fallback), verifies drawn pixels, and labels the renderer. There is no server-side image rendering. This is a graphics bridge experiment, not D3D11 or a Windows desktop.

Run `scripts/build_web_prototype.sh` (GNU binutils, g++, Node.js, Python 3, WABT) and serve `build/web-prototype/` locally, e.g. `python3 -m http.server 8765 --bind 127.0.0.1 --directory build/web-prototype`. The self-contained `WebNT-graphics-demo.html` is a replay of the exact captured guest command stream and WASM module; it does not connect to a VPS. Never expose the fixture runner to arbitrary executable uploads. CI captures the real browser output and validates WebGPU readback using a software adapter if necessary. Actual physical GPU performance is not measured by this test.

### Actual AMD64 ntdll execution (next milestone under test)

`kernel/src/arch/x64/loaded_pe.hpp` implements an import-free PE mapper, DIR64 relocation, export lookup and per-section final permissions, and `enter.S` adds an x64 Microsoft ABI call bridge. An owned relocatable DLL fixture proves that code can use a relocated absolute pointer at a non-preferred image base. The media CI additionally attempts to map the verified x64 Microsoft ntdll, invoke a small set of real `Rtl*` functions, and handle real NT syscall instructions through the Linux test dispatcher with name-resolved service numbers and a minimal shared-data page and guest TEB/stack. This is not application startup; the full syscall handlers, PEB/loader initialization, exception/APC and thread/process paths still require porting.

### Full shared kernel port (experimental x64-boot branch)

The architecture-neutral syscall dispatch, existing object/file/registry/Win32 implementations and boot path are being connected to the native AMD64 CONTEXT and Windows register/stack calling convention. A separate native x64 Linux trap backend uses GS for TEB and an architecture-aware seccomp filter, leaving ARM64/Prism unchanged. The root installer can explicitly select AMD64 media (`pntsetup install ... --arch x64 --console`). The `x64-boot` branch runs an isolated real `cmd.exe /c ver` attempt in GitHub CI. Native Windows exception dispatch, APCs and Win32 callbacks are not implemented in this new backend yet; do not use it for untrusted code or public sessions. A build/boot attempt is not a claim that cmd.exe starts successfully.
