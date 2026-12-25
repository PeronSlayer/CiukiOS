# CiukiOS documentation

`main` is the Ciuki VMM line. **1.0.0-beta.1**, the first beta, came out on
25 December 2026 as three GitHub prereleases (Base, Games edition, virtual
machines); see the [release notes](release-notes-1.0-beta.md). Website: [ciukios.com](https://ciukios.com). The 32-bit kernel, Windows 98/ME-class resource
management, native programs, unified DOS kernel, Win32 and Win16 personalities,
networking, OpenGL and Direct3D have implemented paths; image acceptance and
hardware qualification continue. Graphics, audio, network and storage drivers
cover PC hardware from 1998–2004. The 0.8 line lives on `legacy-0.8`.
See the [README](../README.md), [overview](overview.md) and
[Roadmap](roadmap.md) for scope and qualification status.

## Folders

| Folder | Holds |
| --- | --- |
| [`design/`](design/README.md) | Binding contracts and design records: research, decisions and interfaces, written before the code. Its README lists the step contracts first, then every record by area. |
| [`validation/`](validation/README.md) | Evidence: test runs, image SHA-256s, hardware log analyses, one record per directive or investigation. |
| [`directives/`](directives/README.md) | The directives still cited as contracts; finished ones are in git history. |
| [`licenses/`](licenses/) | Licence texts and third-party notices installed into the image under `/system/licenses/`. |
| [`screenshots/`](screenshots/) | Captures per release: [1.0 beta](screenshots/1.0-beta/README.md), [1.0.0-alpha.2](screenshots/1.0.1-alpha/README.md), [1.0 alpha](screenshots/1.0-alpha/README.md), [0.9.2](screenshots/0.9.2/README.md), [0.9.0](screenshots/0.9.0/README.md), [0.8.3](screenshots/0.8.3/README.md). |

The development diary is in [`dev_diary/`](../dev_diary/README.md). Earlier
design notes, validation records and history are archived in
[`legacy/CiukiOS-docs-legacy-2026-10-09.zip`](../legacy/).

## Build, run and test

- [Build and run](build-and-run.md)
- [Boot modes and what the screen shows](boot.md)
- [Test architecture](design/test-architecture.md)
- [Generic PC hardware baseline, compatibility matrix and hardware evidence ledger](design/hardware-baseline.md) (the per-ID support list is [`config/hardware-support.json`](../config/hardware-support.json))
- [Private payloads](design/private-payloads.md): local programs that the image build installs only when a local manifest exists; they never go into a release

## Using CiukiOS

- [Overview](overview.md)
- [Desktop, window protocol and applications](desktop.md)
- [Terminal](terminal.md)
- [Beta tester guide](beta-testers.md) (shipped as `TESTERS.md` in every beta download group)

## Developing for CiukiOS

- [SDK and libc](sdk.md) · [Developing native applications](developer-guide.md) · [API reference](developer-api.md)

## Releases and procedures

- [Stable image release procedure](release-process.md)
- Release notes: [1.0 beta](release-notes-1.0-beta.md), [1.0 release candidate template](release-notes-1.0-rc.md), [1.0 alpha](release-notes-1.0-alpha.md)
- [Windows portable release](windows-portable-release.md) (0.8 line)
- [Roadmap](roadmap.md) · [Credits](credits.md) · [Support the project](donations.md)

## Foundation contracts

The seven Ciuki VMM foundation contracts approved on 2026-10-09 are
[foundations transition](design/foundations-transition.md),
[boot and memory](design/boot-memory.md), [execution and ABI](design/execution-abi.md),
[VFS and storage](design/vfs-storage-contract.md),
[DOS VMs and DPMI](design/dos-dpmi-contract.md),
[device and firmware ownership](design/device-firmware-ownership.md) and
[F0 acceptance](design/f0-acceptance.md). The step contracts F1–F9, the
[Windows 98/ME-class resource management contract](design/win98-class-resource-management.md)
and the [unified CiukiDOS contract](design/unified-dos-contract.md) are listed in the
[design index](design/README.md).

CiukiOS is dedicated to Ciuki. The approved portrait and its provenance are in
`assets/brand/`; the photograph remains the boot splash. Icon and sound licenses
are preserved in `assets/icons/` and `assets/sounds/`.
