# CiukiOS documentation

`main` is the Ciuki VMM line, preparing **1.0.0-beta.1**; the first beta ISO
is planned for 25 December 2026 and is published only after release-image
approval. Website: [ciukios.com](https://ciukios.com). The 32-bit kernel, Windows 98/ME-class resource
management, native programs, unified DOS kernel, Win32 and Win16 personalities,
networking, OpenGL and Direct3D have implemented paths; image acceptance and
hardware qualification continue. Graphics, audio, network and storage drivers
cover PC hardware from 1998–2004. The 0.8 line lives on `legacy-0.8`.
See the [README](../README.md), [overview](overview.md) and
[Roadmap](../Roadmap.md) for scope and qualification status.

- [Build and run](build-and-run.md)
- [Boot modes and what the screen shows](boot.md)
- [Desktop, window protocol and applications](desktop.md)
- [Terminal](terminal.md)
- [SDK and libc](sdk.md) · [Developing native applications](developer-guide.md) · [API reference](developer-api.md)
- [Windows portable release](windows-portable-release.md) (0.8 line)
- [Stable image release procedure](release-process.md) · [Beta tester guide](beta-testers.md) (shipped as `TESTERS.md` in every beta download group)
- [Private payloads](design/private-payloads.md): local programs that the image build installs only when a local manifest exists; they never go into a release
- [1.0 beta screenshots](screenshots/1.0-beta/README.md)
- [1.0.0-alpha.2 screenshots](screenshots/1.0.1-alpha/README.md)
- [0.9.2 screenshots](screenshots/0.9.2/README.md)
- [0.9.0 screenshots](screenshots/0.9.0/README.md)
- [0.8.3 screenshots](screenshots/0.8.3/README.md)
- [Directives](directives/README.md) — implementation specifications
- [Test architecture](design/test-architecture.md)
- [Generic PC hardware baseline, compatibility matrix and hardware evidence ledger](design/hardware-baseline.md) (the per-ID support list is [`config/hardware-support.json`](../config/hardware-support.json))
- [Release notes (1.0 beta)](release-notes-1.0-beta.md)

Ciuki VMM foundation contracts (approved 2026-10-09):

1. [Foundations transition](design/foundations-transition.md)
2. [Boot and memory](design/boot-memory.md)
3. [Execution and ABI](design/execution-abi.md)
4. [VFS and storage](design/vfs-storage-contract.md)
5. [DOS VMs and DPMI](design/dos-dpmi-contract.md)
6. [Device and firmware ownership](design/device-firmware-ownership.md)
7. [F0 acceptance](design/f0-acceptance.md)
8. [F1 acceptance](design/f1-acceptance.md) — drivers and disk
9. [Network foundations (F6)](design/network-foundations.md) — decision record

Windows 98/ME-class resource management:

- [Resource management contract](design/win98-class-resource-management.md) — disk cache, asynchronous I/O, FAT publication, memory ledger, memory objects, page replacement, swap file, priorities, interrupts and timers, DOS VM memory; accepted after cross-review 2026-10-19 ([audit](validation/f0-42-resource-management-audit.md))

F0 and F1 design records:

- [Boot hardware check](design/hardware-check.md) — the H boot entry
- [Boot log publication and throughput](design/boot-log-publication.md)
- [USB host, HID and mass storage](design/usb-contract.md)
- [Optical drive binding](design/optical-drive-binding.md)
- [Framebuffer write combining](design/framebuffer-write-combining.md)
- [Universal display driver model](design/display-driver-model.md)
- [Savage 2D presentation](design/savage-2d.md)
- [Hardware ID database coverage](design/hardware-id-coverage.md)
- [Kernel latency research](design/research/kernel-latency-2026-10-14.md)

F2 contracts (approved 2026-10-10, dev diary 2026-10-10-05) and desktop records:

- [Execution and ABI — F2 extension](design/execution-abi.md#f2-extension-native-abi-version-1) — syscall numbers, binary layouts and process model
- [POSIX subset, libc and SDK](design/posix-subset.md) — newlib decision, paths, supported interfaces and application gate
- [F2 acceptance](design/f2-acceptance.md) — native-process, desktop and upstream-application evidence
- [Desktop shell bars and the Start orb](design/desktop-shell.md), [desktop folder](design/desktop-folder.md), [interaction audit](design/desktop-interaction-audit.md), [transient UI](design/ui-transients.md)
- [Desktop redraw pipeline](design/desktop-redraw-performance.md) and [rendering architecture](design/desktop-rendering-architecture.md)
- [Scalable fonts](design/fonts-contract.md), [system registry](design/registry-contract.md), [Terminal](design/terminal-contract.md), [Device Manager](design/device-manager.md)
- [CiukPaint](design/ciukpaint-native.md), [Graphics Demo](design/graphics-demo.md), [legacy 0.8 feature inventory](design/legacy-0.8-feature-inventory.md)
- [Operating-system feature inventory](design/os-feature-inventory.md) — the Windows 98-class feature set (cited), the CiukiOS status of each feature, and the prioritised gap list

F3 and F4 documents:

- [F3 acceptance](design/f3-acceptance.md) — DOS virtual machines, DPMI, video, audio state and workloads
- [Native SuperSavage DOS display provider](design/supersavage-fullscreen.md), [Quake shareware](design/quake-shareware.md), [DOS VM video research](design/research/dos-vm-video-2026-10-14.md)
- [F4 audio, media and shared volumes](design/f4-audio-media-contract.md) and [F4 acceptance](design/f4-acceptance.md)
- [Second audio transport set](design/f4-audio-second-set.md), [audio levels and hardware volume controls](design/f4-18-audio-levels.md), [system sounds](design/system-sounds.md), [system event sounds](design/f4-ui-sounds.md), [Music Player](design/music-player.md)

F5 documents (implemented Win32 paths; release-image compatibility qualification continues):

- [Win32 personality](design/win32-personality-contract.md) — Windows programs of 1996–2004: PE loader, kernel objects, memory, registry, DirectX, installers and compatibility tests
- [Win16 subsystem](design/win16-subsystem-contract.md) — implemented NE programs and installers; compatibility remains program-specific
- [Loadable graphics driver modules](design/kernel-modules.md) — one module per family, selected for present hardware, with per-device Disable
- [Browser and Microsoft Networks](design/network-gaps.md) — PAC, automatic dial-up, offline cache and Windows NT domain logon
- [Cross-process input and multimedia](design/win32-input-attachment.md) — input attachment, MIDI input/thru and DDE
- [Direct3D integration](design/direct3d-savage-qualification.md) — includes queries with live DirectDraw objects
- [Win32 layer research](design/research/win32-layer-2026-10-14.md), [PE tools and host evidence](design/win32-pe-host-evidence.md), [provisional compatibility matrix](design/win32-compatibility-matrix.md), [census](design/win32-census/README.md), [Wine 10.0 dependency audit](design/win32-wine-dependency-audit.md)
- [Presenter and display lease](design/f5-presenter-display.md), [user32 continuation boundary](design/f5-user32-continuation.md), [GDI engine](design/f5-gdi32-engine.md), [DirectDraw](design/f5-directdraw.md), [compatibility and diagnostics](design/f5-16-diagnostics.md), [acceptance tooling](design/f5-17-acceptance-tooling.md)

F6 and F7 contracts and early design records (current implementation and qualification in the overview):

- [F6 network contract](design/network-contract.md) and [NDIS miniport host](design/ndis-miniport-host-contract.md) (shelved)
- [F7 native Savage 3D](design/f7-3d-acceleration-contract.md) and [software OpenGL subset](design/opengl-software.md)

Validation records: [F0 kernel, loader and runner on QEMU](validation/2026-10-09-f0/README.md),
[F0 runner implementation](validation/f0-runner.md), [F0 loader](validation/2026-10-09-f0-loader.md),
[integrated images, one section per image SHA-256](validation/2026-10-11-integrated-image-f0-regression.md),
[reliability audit](validation/f0-40-reliability-audit.md); the other
records, one per directive, are in [`validation/`](validation/).

The development diary is in [`dev_diary/`](../dev_diary/). Earlier design
notes, validation records and history are archived in
[`legacy/CiukiOS-docs-legacy-2026-10-09.zip`](../legacy/).

CiukiOS is dedicated to Ciuki. The approved portrait and its provenance are in
`assets/brand/`; the photograph remains the boot splash. Icon and sound licenses
are preserved in `assets/icons/` and `assets/sounds/`.
