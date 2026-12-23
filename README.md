![CiukiOS boot splash](misc/CiukiOS_SplashScreen.png)

# CiukiOS

**Classic computing, one woof at a time.**

An open-source operating system that runs DOS and Windows 9x games and
programs on the PCs of 1998–2004. Dedicated to **Ciuki**, the dog in the boot
splash. Released under the [GNU GPLv2](LICENSE).

Website: [ciukios.com](https://ciukios.com) (English and Italian, with a
classic edition for period browsers).

<table>
<tr>
<td><a href="docs/screenshots/1.0-beta/01-desktop.png"><img src="docs/screenshots/1.0-beta/01-desktop.png" width="320" alt="Desktop"></a><br><sub>Desktop</sub></td>
<td><a href="docs/screenshots/1.0-beta/02-start-menu.png"><img src="docs/screenshots/1.0-beta/02-start-menu.png" width="320" alt="Start menu"></a><br><sub>Start menu</sub></td>
<td><a href="docs/screenshots/1.0-beta/03-control-panel-display.png"><img src="docs/screenshots/1.0-beta/03-control-panel-display.png" width="320" alt="Control Panel, Display"></a><br><sub>Control Panel, Display</sub></td>
</tr>
<tr>
<td><a href="docs/screenshots/1.0-beta/04-control-panel-mouse.png"><img src="docs/screenshots/1.0-beta/04-control-panel-mouse.png" width="320" alt="Control Panel, Mouse"></a><br><sub>Control Panel, Mouse</sub></td>
<td><a href="docs/screenshots/1.0-beta/05-device-manager.png"><img src="docs/screenshots/1.0-beta/05-device-manager.png" width="320" alt="Device Manager"></a><br><sub>Device Manager</sub></td>
<td><a href="docs/screenshots/1.0-beta/06-collect-logs.png"><img src="docs/screenshots/1.0-beta/06-collect-logs.png" width="320" alt="Collect logs for testers"></a><br><sub>Collect logs for testers</sub></td>
</tr>
<tr>
<td><a href="docs/screenshots/1.0-beta/07-files.png"><img src="docs/screenshots/1.0-beta/07-files.png" width="320" alt="Files"></a><br><sub>Files</sub></td>
<td><a href="docs/screenshots/1.0-beta/08-netsurf.png"><img src="docs/screenshots/1.0-beta/08-netsurf.png" width="320" alt="NetSurf browser"></a><br><sub>NetSurf browser</sub></td>
<td><a href="docs/screenshots/1.0-beta/09-terminal.png"><img src="docs/screenshots/1.0-beta/09-terminal.png" width="320" alt="Terminal"></a><br><sub>Terminal</sub></td>
</tr>
<tr>
<td colspan="3" align="center"><a href="docs/screenshots/1.0-beta/10-dos-game.png"><img src="docs/screenshots/1.0-beta/10-dos-game.png" width="320" alt="DOS game in a window"></a><br><sub>DOS game in a window</sub></td>
</tr>
</table>

QEMU captures of the 1.0 beta line ([details](docs/screenshots/1.0-beta/README.md)).

## Highlights

- DOS games in a window or full screen, with Sound Blaster 16, AdLib/OPL3,
  General MIDI through a SoundFont synthesizer, DPMI, XMS/EMS and a unified
  FreeDOS-based CiukiDOS kernel.
- A Windows 98-class desktop with Files, Control Panel, Device Manager, Task
  Manager, WordPad, CiukPaint, Music, Mail, Classic Games and CiukIDE with a
  C compiler; per-user accounts and profiles enforced by the kernel.
- A Win32 compatibility layer with original installers, DirectDraw,
  DirectSound, DirectInput, OpenGL and Direct3D, and a Win16 subsystem.
  Compatibility varies by program.
- One image for the PCs of roughly 1998–2004, detected at boot rather than
  built per machine. Drivers come from complete upstream ports (Linux, Mesa,
  X.Org): graphics and 3D for the S3, ATI, NVIDIA, Intel, Matrox, 3dfx, SiS and
  VIA chips of the era, AC'97 and classic PCI sound cards, Ethernet
  adapters, IDE and selected SATA controllers, USB and PS/2 input. Graphics
  drivers load as one kernel module per family for the hardware present;
  Device Manager offers Disable for each device. The per-ID support list with
  evidence is [`config/hardware-support.json`](config/hardware-support.json).
- TCP/IP, DHCP, DNS, HTTPS and NetSurf with automatic proxy configuration,
  automatic dial-up and offline cached pages; mail, SSH administration, SMB
  and Windows NT domain logon; DOS and Windows IPX LAN support.
- FAT32, NTFS (clean volumes), exFAT sticks, USB storage and CD-ROM.
- Setup CD with Rescue, and **Collect logs for CiukiOS**: one privacy-filtered
  `CIUKILOG.ZIP` with the hardware report and driver states, so a tester's
  machine can be added to the support list.

Requirements: i686 CPU with CMOV, BIOS with an E820 map and VBE 2.0+, PS/2
input (or USB with BIOS legacy emulation), a supported disk controller
and 128 MB of RAM. Parallel ATA, legacy IDE-mode SATA and selected native
SATA/AHCI controllers are implemented; check the per-ID list before installing.
UEFI-only and Pentium/K6 class machines are not supported. Hardware qualification continues: supported does not mean tested on
your board, so please report what you try.

## Downloads — 1.0.0-beta.1

The first beta ISO came out on **25 December 2026**. It targets ordinary BIOS
PCs of the period and the common virtual machines; graphics cards use
hardware OpenGL when their driver starts at boot and software OpenGL
otherwise. Its three releases share version **1.0.0-beta.1**:

| Download | Contents |
| --- | --- |
| [Base](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1) | Setup CD ISO and ready disk image, desktop applications and the bundled demos/shareware |
| [Games edition](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-games) | Base plus twenty installed DOS shareware/demo titles |
| [VM](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-vm) | Base packaged for QEMU, VMware and VirtualBox, plus OVA; install the VM software separately |

Read the [release notes](docs/release-notes-1.0-beta.md) for the game list,
installation instructions and known limits, and the
[tester guide](docs/beta-testers.md) for how to install, collect logs and
report a problem. Verify the signed checksums first: the release key and its
fingerprint are in [`docs/keys`](docs/keys/README.md).
**Writing a disk image erases the selected destination disk.**

## Build and run

Linux host; the tools are listed in [Build and run](docs/build-and-run.md).

```bash
systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G -- make build-full   # kernel, applications, image build/f0/ciukios.img and Setup CD
make test-host          # host test suites
make qemu-run-full      # boot the image in QEMU
```

The frozen 0.8 line remains on
[`legacy-0.8`](https://github.com/PeronSlayer/CiukiOS/tree/legacy-0.8).

## Links

- [Build and run](docs/build-and-run.md)
- [Desktop guide](docs/desktop.md)
- [Developer guide](docs/developer-guide.md) and [SDK](docs/sdk.md)
- [Credits and licences](docs/credits.md)
- [Changelog](CHANGELOG.md) and [Roadmap](docs/roadmap.md)
- [Overview and plan](docs/overview.md)
- [Beta tester guide](docs/beta-testers.md) and [release notes](docs/release-notes-1.0-beta.md)
- [Design contracts](docs/design/README.md)
- [Development diary](dev_diary/README.md) (Italian)
- [Support the project](docs/donations.md)

Contributor workflow: [AGENTS.md](AGENTS.md).

Versions follow [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html); see [the version mapping](CHANGELOG.md#versioning).
