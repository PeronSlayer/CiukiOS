# CiukiOS overview

This page describes the two code lines, the development steps, the
1.0.0-beta.1 implementation and earlier screenshots. The first beta ISO is
planned for 25 December 2026, following the owner's decision of 14 December.
The ISO targets ordinary BIOS PCs of 1998–2004 and QEMU, VirtualBox and VMware.
It uses the VESA framebuffer and software OpenGL where a family driver is
not qualified. The [Changelog](../CHANGELOG.md) records the integrated changes.

## What CiukiOS wants to be

CiukiOS is for people who own a late-1990s PC or laptop and want to play on
it with a system that is open, understandable and still maintained.

CiukiOS focuses on period games, their installers and the applications needed
to use them. The project aims to provide:

- a system that boots quickly, plays reliably, and whose source you can read;
- **DOS games** running natively, with sound, full screen or in a window;
- the **Windows games** of those years, together with their original
  installers and the Windows applications of the period, installed and
  started as on Windows through a compatible Win32 API; the game data stays
  the player's own copy;
- **LAN play**, for DOS and Windows games alike, with the network cards
  those machines have;
- **3D acceleration** on the graphics chips of those years, through complete
  upstream Mesa and Linux DRM driver ports, with software rendering as the
  fallback, and, only where it adds value, optional native ports of engines
  with public source.

The kernel owns the hardware and isolates processes. Automated tests and
recorded trials establish what works on QEMU and on the supported
machines (laptops and assembled desktop PCs of 1998–2004, all from one
image); unfinished work stays clearly marked
as such.

The project is small and is meant to stay active for years. Each step of
the plan adds capabilities that can be tested and shown, so there is
always something concrete to bring to a retro computing fair.

## Where the project is (1.0.0-beta.1)

There are two lines of code:

| Line | Branch | What it is | State |
| --- | --- | --- | --- |
| **0.8** | [`legacy-0.8`](https://github.com/PeronSlayer/CiukiOS/tree/legacy-0.8) | The DOS-based system in the screenshots below: CiukiDOS kernel, graphical desktop, DOS games in windows, CiukWeb browser. | Frozen. Last release: prerelease **0.8.3 build 849** with a [Windows portable bundle](windows-portable-release.md). |
| **Ciuki VMM** | `main` | **1.0.0-beta.1.** Protected-mode kernel, Windows 98-class resource management, native desktop, unified CiukiDOS, Win32 and Win16 compatibility, TCP/IP, NetSurf, OpenGL and Direct3D. Kernel-enforced accounts and private profiles apply across native, DOS and Windows programs. | First beta ISO planned for 25 December 2026, pending the release gates. Base supplies disk/Setup media, Games edition adds twenty DOS titles, and VM packages derive from Base. Physical and VM-host qualification remain incomplete. See the [release notes](release-notes-1.0-beta.md). |

**Regressions of 20 October 2026, fixed.** The first QEMU boot of the
integrated image found three regressions (application windows, wallpaper, DOS
games stuck at "Preparing..."); all three were bisected and fixed the same
day (see the [changelog](../CHANGELOG.md)). A DOS game reaches its
start-up screen within 15 s under QEMU TCG, and a relaunch skips the disk hash.

The 0.8 line ran a real-mode DOS kernel under a third-party V86 monitor and
a 16-bit desktop. It worked on emulators but not reliably on the real
laptops it targets. The 32-bit rebuild began on 9 October 2026, with a kernel
that owns the machine and runs DOS as a guest. The design records are in the
[development diary](../dev_diary/README.md) and in [`docs/design/`](README.md).

## The plan, one step at a time

Nine steps, F0 to F8, define the programme. Merged functionality is separate
from qualification of a particular image and physical machine. Host suites
and the canonical build remain integration requirements. Automated acceptance
and the unattended self-test are required before a hardware image; authorised
network, 3D and DOS campaigns provide additional image-specific evidence.

| Step | What you get | Beta status |
| --- | --- | --- |
| F0 Foundations | Isolated processes, memory and real-time management | Implemented with host and earlier runtime evidence; final hardware qualification continues |
| F1 Drivers and disk | Input, framebuffer, FAT32, ATA, USB and optical storage | Implemented; supported controllers and firmware need configuration-specific qualification |
| F2 Native programs | POSIX-subset libc, desktop and applications | Implemented, with accounts, private profiles, resident Files with writable ZIP folders, and shared window resizing |
| F3 DOS | Unified FreeDOS-based kernel, V86, DPMI, XMS/EMS, sound and persistent files | Twenty-title catalogue; sixteen promoted gameplay calibrations in the reviewed beta history, four still incomplete |
| F4 Sound and media | Native and DOS sound, CD, music, exFAT, NTFS writes on clean volumes | Implemented paths and host evidence, including the PCI sound-card families of 1998–2004; physical sound/device qualification continues |
| F5 Windows games | Win32, installers, DirectDraw, DirectSound and DirectInput | InstallShield 6 COM servers and 21 Wine 10.0 DLLs for the DirectX 8.1 runtime are integrated. Win16 uses a protected-mode subsystem. Compatibility and release-image play qualification remain limited to tested programs |
| F6 Network | TCP/IP, DHCP, DNS, HTTPS, NetSurf, DOS/Windows IPX and DirectPlay | Implemented with host and focused runtime tests; LAN and live-site compatibility require their own evidence |
| F7 3D | OpenGL with software fallback and guarded device backends; Direct3D through wined3d | Software OpenGL and the Mesa/DRM ports of the families listed in the hardware support list are implemented; functional bring-up and supported states determine acceleration, with configuration-specific qualification still required |
| F8 Native ports (optional) | Native ports where useful | Optional later work |

Details and gates: [Roadmap](roadmap.md).

Before the ISO, the lead must finish the required acceptance and self-test
evidence, CD installation trials and release packaging checks. The release
gate inventory also requires VM and early/late BIOS-PC records. After the
ISO, reviewed updates continue graphics-family acceleration, Win16 and
Direct3D compatibility, hardware coverage, optional native ports and power
management. The [release process](release-process.md) describes the gates;
the [roadmap](roadmap.md#after-the-beta) records the later work.

## What the 1.0.0 beta implements

- **Boot and hardware:** BIOS/E820, i686 with CMOV, VBE 2.0+ linear framebuffer,
  PS/2 and parallel ATA form the baseline for late-1990s/early-2000s PCs,
  with one image for every machine. Current acceptance requires at least
  128 MiB RAM; VM packages use 512 MiB. Graphics, audio, network, IDE,
  selected native SATA/AHCI and USB drivers cover the common chips of 1998–2004; the per-ID support tiers and
  evidence are in [`config/hardware-support.json`](../config/hardware-support.json)
  (see [the hardware baseline](design/hardware-baseline.md#hardware-evidence)).
  The original Ciuki photograph remains the splash; Safe Mode, diagnostics,
  an unattended self-test and **Collect logs for CiukiOS** (a privacy-filtered
  `CIUKILOG.ZIP` for tester reports) support recovery and hardware trials.
- **Desktop:** the Ciuki portrait, Tango icons, themes, FreeType fonts,
  Start menu, taskbar, Control Panel, Files, Trash, Terminal, Registry Editor,
  WordPad, CiukPaint, Music, Task Manager, Classic Games and CiukIDE.
  Launch feedback, wrapped icon labels and buffered menu input improve use
  during disk activity. Account settings and desktop preferences follow the
  active profile. Files stays resident across folder windows and edits ZIP
  folders as in Windows XP. Resizable windows lay out their contents through
  the shared toolkit; Disk Management shows labelled partition blocks per
  disk. Shut Down, Restart and Log Off notify Windows programs,
  respect refusals and offer End Task for unresponsive windows, following
  the Windows 98 end-session protocol.
- **Resources and storage:** Windows 98/ME-class memory and scheduling,
  asynchronous disk queues, a dynamic cache, transactional FAT32, pagefile,
  USB sticks, CD-ROM, exFAT and NTFS (written only on clean volumes). Faster FAT chain walks and bounded
  DOS save commits reduce installer overhead and improve recovery.
- **DOS:** one CiukiDOS kernel for the prompt and games, native IFS binding,
  long-file-name calls, private persistent C: volumes, DPMI, XMS/EMS/UMB,
  Sound Blaster 16, OPL3, mouse and virtual networking. Graphics games start
  full screen by default; Alt+Enter returns to a window, with remembered
  per-program choices. Close-on-exit batch windows remain open for PAUSE
  and other key waits until the command has finished. Base retains five DOS shareware/demo games; Games
  edition adds the twenty-title catalogue with its notices and shortcuts.
- **Windows programs:** PE loader, Wine 10.0 components, dialogs, controls,
  registry and file APIs, shell integration, DirectDraw, DirectSound,
  DirectInput and OpenGL. Original installers and the menu and first map of
  a commercial 3D game have host-harness evidence. Win16 programs and
  installers use the protected-mode Win16 subsystem. Win32 adds cross-process
  input attachment, DDEML and raw DDE, MIDI input/thru and right-to-left GDI
  layout. DirectX 8.1 adds 21 Wine DLLs, including DirectPlay 8 and DirectMusic.
  Direct3D 8 and 9 report the real adapter and video memory. Direct3D queries
  preserve live DirectDraw surfaces and other objects. Commercial game data is not included, and
  a working harness is not release-image or hardware qualification.
- **Network and browser:** lwIP TCP/IP, DHCP and DNS; NetSurf 3.11 with
  BearSSL TLS 1.2, Duktape JavaScript and improved modern CSS support.
  DOS and Windows IPX/SPX share the kernel hub; DirectPlay providers support
  TCP/IP and IPX. Internet Options supplies explicit PAC proxy configuration,
  optional automatic dial-up and persistent Temporary Internet Files for
  Work Offline. Client for Microsoft Networks supports Windows NT domain
  validation, NETLOGON batch scripts and remembered drive mappings, with
  local logon fallback unless policy requires validation. Current websites,
  domain servers and LAN games need configuration-specific qualification.
- **Graphics:** one loadable kernel module per graphics family, loaded for
  detected hardware; Device Manager offers Disable per device. NVIDIA 2D
  uses X.Org nouveau with Linux 6.1.100 nouveau; Intel i915 and VIA
  DRM/OpenChrome run in their family modules. Upstream Mesa supplies OpenGL,
  with Direct3D through wined3d. Radeon R300/R400, Intel gen3 and NVIDIA
  GeForce FX/6/7 have linked implementations with partial support. Voodoo
  Graphics/Voodoo2 add-in boards provide Glide, fxMesa OpenGL and a secondary
  Direct3D adapter. Check the per-ID/function support list; software fallback
  can be slow and merged code does not establish board qualification.
- **Accounts and Setup:** Administrator, Standard and Guest roles, private
  profiles, ownership checks, logon/logoff and locks. Ready images start as
  password-less administrator CiukiUser; set a password in User Accounts.
  Setup creates the first administrator and requires a recovery password.
  The Setup CD fits a CD-R and offers Rescue, including log collection to a
  USB stick.

The [release notes](release-notes-1.0-beta.md) contain the three download
choices, exact bundled-game list, installation steps and known limits.
Evidence remains tied to the image SHA-256 that produced it; hardware and
VM-host qualification are still incomplete.

## 0.9.0 pre-alpha in pictures (2026-10-12)

QEMU captures (Pentium III profile, TCG) of the integration image `8435a16a…`
of 2026-10-12 ([capture details](screenshots/0.9.0/README.md)). The two
game frames show the games starting up, not play.

| Desktop | Ciuki menu |
| --- | --- |
| ![Desktop](screenshots/0.9.0/01-desktop.png) | ![Ciuki menu](screenshots/0.9.0/02-ciuki-menu.png) |

| Programs | Files, Computer view |
| --- | --- |
| ![Programs](screenshots/0.9.0/03-programs.png) | ![Files, Computer view](screenshots/0.9.0/04-files-computer.png) |

| CiukNote | Task Manager |
| --- | --- |
| ![CiukNote](screenshots/0.9.0/05-ciuknote.png) | ![Task Manager](screenshots/0.9.0/06-task-manager.png) |

| Control Panel and Calculator | Games menu |
| --- | --- |
| ![Control Panel and Calculator](screenshots/0.9.0/07-control-panel-calculator.png) | ![Games menu](screenshots/0.9.0/08-games-menu.png) |

| DOS shareware screenshot 1 | DOS shareware screenshot 2 |
| --- | --- |
| ![DOS shareware screenshot 1](screenshots/0.9.0/09-wolfenstein-3d.png) | ![DOS shareware screenshot 2](screenshots/0.9.0/10-doom.png) |

## The 0.8 line in pictures

Actual Linux QEMU captures of 0.8.3 ([capture details](screenshots/0.8.3/README.md)).

| Desktop | DOS game in its own window |
| --- | --- |
| ![CiukiOS 0.8.3 desktop](screenshots/0.8.3/desktop.png) | ![DOS shareware in a window](screenshots/0.8.3/doom.png) |

| CiukWeb over HTTPS | Display and monitor settings |
| --- | --- |
| ![CiukWeb](screenshots/0.8.3/web.png) | ![Display Properties](screenshots/0.8.3/display.png) |


## How it is made

The [contributor workflow](../AGENTS.md) describes implementation, review
and validation responsibilities. Recorded tests distinguish host behaviour,
QEMU results and real hardware; a QEMU result never qualifies a physical PC.

The 1.0 beta captures are in [screenshots/1.0-beta](screenshots/1.0-beta/README.md); the 1.0.0 alpha screenshots taken on the 0.9.2 pre-alpha desktop are in [screenshots/0.9.2](screenshots/0.9.2/README.md).
