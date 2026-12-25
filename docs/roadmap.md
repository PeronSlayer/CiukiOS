# CiukiOS roadmap

**Current line: Ciuki VMM on `main`. The first beta, 1.0.0-beta.1, came out
on 25 December 2026.** Its scope is generic hardware: one Setup ISO that
boots, installs and runs on the ordinary PCs of 1998–2004 and on QEMU,
VirtualBox and VMware, with the VESA framebuffer and software OpenGL where no
family driver starts on the card.
Foundations, native applications,
DOS, media, Win32, networking and OpenGL have implemented paths and test
evidence. Compatibility and hardware qualification remain open; implementation
does not qualify every program or device. The 0.8 line is frozen on
`legacy-0.8` (last preserved release: 0.8.3 build 849).

The [overview](overview.md), [release notes](release-notes-1.0-beta.md),
[design contracts](design/README.md) and [development diary](../dev_diary/README.md)
record the scope and evidence. Versions follow Semantic Versioning; the beta
line is `1.0.0-beta.N`.

## Goal

A modern operating system for retro gaming on late-1990s and early-2000s
BIOS PCs, using one image across supported configurations. CiukiOS runs DOS
games, Windows games with their original installers, period applications and
LAN games, with a desktop dedicated to Ciuki. *Classic computing, one woof at
a time.*

## Principles

- Keep the Windows 98/ME model for disk, memory, cache and real-time
  management ([contract](design/win98-class-resource-management.md)).
- Write and review a contract before implementing a development step.
- Reuse upstream code with its licence, authors, notices and corresponding
  sources. CiukiDOS uses one unified FreeDOS-based kernel; Win32 combines
  CiukiOS services with selected Wine components.
- Use one canonical build per source state. Host tests and the canonical
  build are integration requirements; acceptance and self-test evidence
  identify the exact image SHA-256. Hardware qualification requires trials
  on the actual configuration.
- Keep commercial programs and owner-local payloads private. Public media
  carry only the selected redistributable games and their notices.

## Steps and qualification

| Step | Implemented capabilities | Remaining qualification or scope |
| --- | --- | --- |
| **F0 Foundations** | Protected-mode kernel, isolated native processes, paging, scheduler, memory objects, replacement and pagefile, resource accounting, interrupts and timers | Host and earlier runtime evidence exist; final hardware qualification continues |
| **F1 Drivers and disk** | PS/2, framebuffer and native display drivers, ATA, FAT32 with long names, FAT12/16, USB input and mass storage, optical media, asynchronous I/O and cache | Controller, firmware and recovery behaviour need configuration-specific qualification |
| **F2 Native programs** | POSIX-subset API, newlib, ELF loader, desktop and compositor, Files, Control Panel, Terminal, WordPad, CiukPaint, Music, Classic Games and CiukIDE; accounts and private profiles | Application, desktop and crash-isolation regressions remain part of image acceptance |
| **F3 DOS** | Unified CiukiDOS kernel, V86, DPMI, XMS/EMS/UMB, virtual VGA, Sound Blaster/OPL, persistent private disks and VFS file services; windowed and full-screen games | Games edition has twenty titles; reviewed beta history records sixteen promoted gameplay calibrations, with four still incomplete |
| **F4 Sound and media** | Native PCI audio, DOS sound, music and system sounds, CD/ISO9660, exFAT, and NTFS with writes on clean volumes and after journal replay | Physical audio and device qualification continues; support varies by controller |
| **F5 Windows games** | PE loader, Win32 services, registry, dialogs and controls, shell integration, DirectDraw, DirectSound, DirectInput and original installer paths; reused Wine 10.0 libraries | Original installers, InstallShield 5 and 6, the DirectX 8.1 runtime and the Win16 subsystem are in the beta line; compatibility is limited to the programs tested. Release-image play and application qualification remain open |
| **F6 Network** | lwIP TCP/IP, DHCP, DNS, native sockets, HTTPS through NetSurf/BearSSL, DOS and Windows IPX/SPX and DirectPlay | Host and focused runtime tests exist; LAN games, NICs and live websites need workload-specific evidence |
| **F7 3D** | OpenGL software rendering and guarded device backends, resource validation and fallback | Acceleration is admitted per adapter, mode and state, with software OpenGL elsewhere. Direct3D 8 and 9 run through wined3d. Hardware qualification of each family continues after the ISO |
| **F8 Native ports (optional)** | Native ports where they add value | Optional later work |

The [feature inventory](design/os-feature-inventory.md) tracks the wider
Windows 98-class feature set. Implemented account controls and Setup are also
part of the beta: Administrator, Standard user and Guest roles, ownership,
private profiles, logon/logoff, recovery credentials and installation from CD.

## Beta releases

The order below governs each beta ISO, starting with 1.0.0-beta.1 on
25 December 2026; work that does not serve generic hardware comes after it.

1. Finish the outstanding gameplay calibrations, installer and application
   checks, LAN trials and device regressions. Keep host-harness results
   distinct from release-image and physical-machine evidence.
2. Run automated acceptance and the unattended self-test on the proposed
   release image. A failing required item blocks that image. A hardware
   defect triggers an audit of the affected class.
3. Verify the Base disk and Setup CD, Games edition and VM packages, including
   source archives, licences, checksums and exclusion of private payloads.
4. Publish only the approved image and its matching evidence. The owner's
   beta policy permits publication after automated acceptance and self-test,
   before final hardware qualification; the beta remains a prerelease.

## After the beta

3D acceleration for the graphics families not qualified for the ISO, wider
Win16 and Direct3D compatibility, more hardware and programs, optional native
ports and power management continue through separately reviewed work and
signed updates. Each compatibility
claim needs named workloads and evidence for the configuration tested.
