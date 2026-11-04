![CiukiOS boot splash](misc/CiukiOS_SplashScreen.png)

# CiukiOS

**Classic computing, one woof at a time.**

An open-source operating system for playing the games of the 1990s on the
computers of the 1990s. Dedicated to **Ciuki**, the dog in the boot splash.
Released under the [GNU GPLv2](LICENSE).

<table>
<tr>
<td><a href="docs/screenshots/1.0.1-alpha/01-desktop.png"><img src="docs/screenshots/1.0.1-alpha/01-desktop.png" width="320" alt="Desktop"></a><br><sub>Desktop</sub></td>
<td><a href="docs/screenshots/1.0.1-alpha/02-start-menu-classic-games.png"><img src="docs/screenshots/1.0.1-alpha/02-start-menu-classic-games.png" width="320" alt="Start menu, Classic Games"></a><br><sub>Start menu, Classic Games</sub></td>
<td><a href="docs/screenshots/1.0.1-alpha/03-doom.png"><img src="docs/screenshots/1.0.1-alpha/03-doom.png" width="320" alt="DOOM in a window"></a><br><sub>DOOM in a window</sub></td>
</tr>
<tr>
<td><a href="docs/screenshots/1.0.1-alpha/04-quake.png"><img src="docs/screenshots/1.0.1-alpha/04-quake.png" width="320" alt="Quake"></a><br><sub>Quake</sub></td>
<td><a href="docs/screenshots/1.0.1-alpha/05-warcraft-ii.png"><img src="docs/screenshots/1.0.1-alpha/05-warcraft-ii.png" width="320" alt="Warcraft II demo (VESA)"></a><br><sub>Warcraft II demo (VESA)</sub></td>
<td><a href="docs/screenshots/1.0.1-alpha/06-wolfenstein-3d.png"><img src="docs/screenshots/1.0.1-alpha/06-wolfenstein-3d.png" width="320" alt="Wolfenstein 3-D"></a><br><sub>Wolfenstein 3-D</sub></td>
</tr>
<tr>
<td><a href="docs/screenshots/1.0.1-alpha/07-netsurf-google.png"><img src="docs/screenshots/1.0.1-alpha/07-netsurf-google.png" width="320" alt="NetSurf browser"></a><br><sub>NetSurf browser</sub></td>
<td><a href="docs/screenshots/1.0.1-alpha/08-control-panel.png"><img src="docs/screenshots/1.0.1-alpha/08-control-panel.png" width="320" alt="Control Panel"></a><br><sub>Control Panel</sub></td>
<td><a href="docs/screenshots/1.0.1-alpha/10-dos-box.png"><img src="docs/screenshots/1.0.1-alpha/10-dos-box.png" width="320" alt="DOS Box"></a><br><sub>DOS Box</sub></td>
</tr>
</table>

QEMU captures of the 1.0.0-alpha.2 ([details](docs/screenshots/1.0.1-alpha/README.md)).

## Highlights

- DOS games in a window or full screen, with Sound Blaster 16, AdLib/OPL3,
  DPMI, XMS/EMS and a unified FreeDOS-based CiukiDOS kernel.
- A Windows 98-class desktop with Files, Control Panel, Task Manager,
  WordPad, CiukPaint, Music, Classic Games and CiukIDE with a C compiler.
- A growing Win32 compatibility layer with original installers, DirectDraw,
  DirectSound, DirectInput and OpenGL. Compatibility varies by program.
- TCP/IP, DHCP, DNS, HTTPS and NetSurf; DOS and Windows IPX LAN support.
- Kernel-enforced user accounts and private profiles, FAT32 storage, USB
  input and sticks, CD-ROM and supported legacy audio and network devices.

One image targets late-1990s and early-2000s BIOS PCs with an i686 CPU with
CMOV, VBE 2.0+, PS/2 input and parallel ATA. Hardware qualification continues.

## Downloads — 1.0.0-beta.1

The beta is unreleased pending release-image approval. Its three releases
share version **1.0.0-beta.1**:

| Download | Contents |
| --- | --- |
| [Base](https://github.com/PeronSlayer/CiukiOS/releases) | Ready disk image and Setup CD ISO, desktop applications and the existing bundled demos/shareware |
| [Games edition](https://github.com/PeronSlayer/CiukiOS/releases) | Base plus twenty installed DOS shareware/demo titles |
| [VM](https://github.com/PeronSlayer/CiukiOS/releases) | Base packaged for QEMU, VMware and VirtualBox, plus OVA; install the VM software separately |

Read the [release notes](docs/release-notes-1.0-beta.md) for the game list,
installation instructions and known limits. Verify the download checksums.
**Writing a disk image erases the selected destination disk.**

The screenshots above are from 1.0.0-alpha.2; they are not beta captures.
The frozen 0.8 line remains on
[`legacy-0.8`](https://github.com/PeronSlayer/CiukiOS/tree/legacy-0.8).

## Links

- [Build and run](docs/build-and-run.md)
- [Desktop guide](docs/desktop.md)
- [Developer guide](docs/developer-guide.md) and [SDK](docs/sdk.md)
- [Credits and licences](docs/credits.md)
- [Changelog](CHANGELOG.md) and [Roadmap](Roadmap.md)
- [Overview and plan](docs/overview.md)
- [Design contracts](docs/README.md)
- [Development diary](dev_diary/README.md) (Italian)
- [Support the project](DONATIONS.md)

Developed by its owner with AI agents; see [AGENTS.md](AGENTS.md).

Versions follow [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html); see [the version mapping](CHANGELOG.md#versioning).
