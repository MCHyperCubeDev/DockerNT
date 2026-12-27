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

Design and source baseline only. No x86-64 Windows guest, browser desktop or WebGPU backend has been run yet.
