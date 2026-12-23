# CiukiOS 1.0.0 Beta 1 Release Notes

- **Version:** 1.0.0-beta.1, released on 25 December 2026 as a GitHub prerelease.
- **Documentation updated:** 2026-12-23. Every merged change is in the [changelog](https://github.com/PeronSlayer/CiukiOS/blob/main/CHANGELOG.md).
- **Website:** [ciukios.com](https://ciukios.com), with the same downloads, verification steps and the Report a problem page.
- **Release channel:** beta. Three release tags share version `1.0.0-beta.1` (see below).
- **Hardware:** BIOS PCs of roughly 1998–2004 with an i686 CPU with CMOV, 128 MB of RAM, VBE 2.0+ video, an IDE or supported SATA disk of 1 GB or more and PS/2 input; QEMU, VirtualBox and VMware virtual machines.
- **Media:** a Setup CD ISO and a 512 MB ready disk image (Base), a larger ready disk image (Games edition), and QEMU, VirtualBox, VMware and OVA packages of Base (VM).

CiukiOS 1.0.0 Beta 1 is the first public beta of CiukiOS, a retro gaming
operating system dedicated to Ciuki. *Classic computing, one woof at a time.*
One Setup CD installs it on ordinary BIOS PCs of roughly 1998–2004; the same
system also comes as ready disk images and as virtual machine packages. It is
a prerelease: install it on a computer or a disk whose contents you can lose,
and send the logs when something goes wrong (see *How to report a problem*).

## Three releases, one version

All three releases use version **1.0.0-beta.1** and are on the
[GitHub releases page](https://github.com/PeronSlayer/CiukiOS/releases):

| Release | Files | Contents |
| --- | --- | --- |
| [`v1.0.0-beta.1`](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1), Base | `ciukios-1.0.0-beta.1-base-setup.iso`, `ciukios-1.0.0-beta.1-base-disk.zip` | Setup CD and ready disk image; native desktop applications, Classic Games, and the shareware/demo versions of DOOM, Quake, Wolfenstein 3D, Duke Nukem 3D and the Warcraft II demo |
| [`v1.0.0-beta.1-games`](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-games), Games edition | `ciukios-1.0.0-beta.1-games-disk.zip` | A larger ready disk image: Base plus the twenty installed DOS shareware/demo titles listed below |
| [`v1.0.0-beta.1-vm`](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-vm), VM | `ciukios-1.0.0-beta.1-vm-qemu.zip`, `ciukios-1.0.0-beta.1-vm-virtualbox.zip`, `ciukios-1.0.0-beta.1-vm-vmware.zip`, `ciukios-1.0.0-beta.1-vm-appliance.ova` | Base for QEMU, VirtualBox and VMware, and an OVF appliance |

Each release also carries, with its edition in the name, the corresponding
sources (`-sources.zip`), the licence notices (`-notices.zip`), these notes
(`-NOTES.md`), the tester guide (`-TESTERS.md`), the build manifest of each
disk image (`-build-manifest.json`, and `-cd-manifest.json` for the Setup CD),
and the checksum file `-SHA256SUMS` with its OpenPGP signature
`-SHA256SUMS.asc`. Its `SHA256SUMS` and `SHA256SUMS.asc` cover every file of
that release page, `RELEASE-NOTES.md` included.

The Games edition has no Setup ISO and no VM package. Its larger disk leaves
room for game saves; check the extracted image size before you choose a
destination disk. QEMU, VirtualBox and VMware are not included.

### Games edition: twenty installed DOS titles

These are the shareware and demo distributions recorded in the public game
catalogue, with their original distribution notices; they are not retail
editions. They appear under Programs > Games with shortcuts labelled
"Games edition".

- DOOM
- Quake
- Wolfenstein 3D
- Rise of the Triad
- Commander Keen 4
- Duke Nukem 3D
- Heretic
- Hexen demo
- Descent
- Descent II demo
- Shadow Warrior
- Wacky Wheels
- Cosmo
- Duke Nukem II
- Raptor
- Hocus Pocus
- Bio Menace
- Blake Stone
- Terminal Velocity
- Jazz Jackrabbit

## Requirements

| Component | Minimum | Recommended |
| --- | --- | --- |
| Processor | i686 class with CMOV: Pentium Pro, Pentium II/III/4, Celeron, Athlon/Duron/XP or VIA C3 Nehemiah | Pentium III or Athlon class, 500 MHz or faster |
| Memory | 128 MB (Setup refuses less) | 256 MB or more; 512 MB in a virtual machine |
| Firmware | PC BIOS with an E820 memory map and INT 13h extensions | |
| Display | VBE 2.0 video BIOS with a linear framebuffer, 640×480 | 800×600 or 1024×768 |
| Disk | 1 GB (Setup refuses smaller disks) on IDE, legacy IDE-mode SATA, or a native SATA/AHCI controller in the [per-ID support list](https://github.com/PeronSlayer/CiukiOS/blob/main/config/hardware-support.json); the BIOS must be able to boot it | 2 GB or more |
| Input | PS/2 keyboard and mouse, or USB with BIOS legacy emulation | |
| CD-ROM | An IDE CD-ROM drive the BIOS can boot from, for the Setup CD | |

Sound, network and 3D hardware are optional. CiukiOS detects the hardware at
every start and does not use devices it has no driver for. The per-ID support
list gives the support tier of every device by function (`implemented`,
`partial`, `fallback`, `runtime`, `absent`, `not-applicable`) and the basis
for it; a device that is not in the list is reported as unknown.

### Not supported

- UEFI-only PCs, and processors without CMOV (Pentium, Pentium MMX, AMD K6, VIA C3 models before Nehemiah).
- Installing next to another operating system: Setup erases the whole disk you choose.
- Booting the Setup ISO from a USB stick. The ISO is not a hybrid image; write the raw disk image to the stick instead.
- A CD or DVD drive on a native SATA controller as the Setup drive.
- Hardware 3D on cards whose support-list row says `absent` or `not-applicable`. OpenGL runs in software there. Direct3D has no device there, because CiukiOS has no software Direct3D renderer.
- Windows 98 VxD network drivers (NDIS 3.1). Windows NDIS 5 miniport drivers are a separate path (see *Network*).
- TLS in WinINet (NetSurf has its own TLS 1.2), and scheduled Web subscriptions in Internet Options.
- Writing to NTFS volumes that are hibernated or need a check (see *Known limitations*).

## What is new since 14 December

The earlier notes of this beta were dated 14 December 2026. These changes
landed between then and the release.

### Graphics and 3D

The ports of the upstream graphics drivers landed for the families below;
the support list marks most of them `partial`. At every boot the driver for
the detected card brings the card up and runs its start-up work. If that
succeeds, OpenGL uses the card; if it fails,
hangs or faults, CiukiOS turns that path off for the rest of the boot and
renders OpenGL in software. Cards without a hardware path always use software
OpenGL. Most of these paths are tested against host models of the chips; the
per-ID support list gives each card's support tier and the basis for it.

| Family | Ported drivers |
| --- | --- |
| Intel i810, i815 | Mesa 7.11.2 i810, Linux 6.1.100 DRM, X.Org intel 2.21.15 |
| Intel i830M, i845G, i855GM, i865G | Mesa 7.11.2 classic i915, Linux 6.1.100 i915, X.Org intel 2.21.15 |
| Intel i915G/GM, i945G/GM/GME | Mesa 21.3.9 Gallium i915 (classic i915 on the E7221), Linux 6.1.100 i915, X.Org intel 2.21.15 |
| ATI Radeon R100, R200, IGP RS100–RS300 | Mesa 7.11.2 radeon and r200, Linux 6.1.100 radeon KMS, X.Org ati 6.14.6 |
| ATI Radeon R300, R400 | Mesa 21.3.9 Gallium r300, Linux 6.1.100 radeon KMS, X.Org ati 6.14.6 |
| NVIDIA RIVA TNT to GeForce4 (NV04–NV2x) | Mesa 7.11.2 nouveau_vieux, Linux 3.3 nouveau, X.Org nouveau 1.0.1 |
| NVIDIA GeForce FX, 6 and 7 (NV3x, NV4x, G7x) | Mesa 21.3.9 Gallium nv30, Linux 6.1.100 nouveau, X.Org nouveau 1.0.1 |
| 3dfx Voodoo Banshee, Voodoo3, Voodoo4/5 | Mesa 7.11.2 tdfx and Glide3x, X.Org tdfx 1.5.0 |
| 3dfx Voodoo Graphics, Voodoo2 (add-in boards) | Mesa 6.2.1 fxMesa over Glide, as a second adapter; no SLI |
| S3 Savage | Mesa 7.11.2 savage, Linux savage DRM, X.Org savage 2.3.9 |
| VIA UniChrome, UniChrome Pro | Mesa 7.11.2 unichrome, Linux 6.1.100 via, OpenChrome 0.6.0 |
| VIA Chrome9 HD (VX900, PCI 1106:7122) | A community Linux and Mesa 26.2.2 Gallium driver, back-ported onto Mesa 21.3.9; added on 23 December and not yet in the support list |

NVIDIA cards also gain vblank-paced buffer swaps, standby and resume, and the
shared-memory rule of the nForce integrated chips; Radeon cards gain power
management. Savage texture uploads into a texture still in use are ordered on
the card after the frames that read it, instead of draining the whole engine.
If a graphics driver is missing, refuses the card or fails, the desktop starts
on VESA with software rendering; a failed driver is remembered, and Safe mode says so.

### Direct3D

Direct3D runs on Wine 9.0's WineD3D over the card's OpenGL driver:
DirectDraw with Direct3D 1, 2, 3 and 7, Direct3D 8 and Direct3D 9. A program
sees the capabilities of the OpenGL driver that is running. New since
14 December:

- vertex shaders (vs_1_1) on the Matrox G400 and the ATI Radeon R200;
- Alt+Tab and display mode changes for Direct3D programs on the classic Mesa families; a present refused during the switch still ends the program on Intel i830–i865 and stops its rendering on NVIDIA NV04–NV2x;
- one OpenGL capability probe per program and display change.

On cards without a hardware OpenGL driver, Direct3D has no device: CiukiOS
has no software Direct3D renderer, so a program uses its own software mode if
it has one, or stops with its own message.

### Windows programs

- **Win16.** Every 16-bit program started from Files, Run or a Win32 program
  runs in its own group. 32-bit NE segments (flag 2000h) load as Windows 98
  loads them. OLE1 (OLECLI and OLESVR), COMM, installable drivers and
  TOOLHELP are available, `FormatMessage` comes from Wine, and SHELL.400/401
  open the CiukiOS Format dialog and ScanDisk.
- **Windows XP behaviour** for DOS device names (`NUL`, `AUX`, `PRN`, `COMn`,
  `LPTn`, `CON`) in every Win32 path call, registry name comparison, the
  ntdll export table and process structures, `NtQuerySystemInformation` and
  `SetVolumeLabel`.
- **DirectShow** ends a clip as Windows XP does, and quartz answers window
  messages while it waits, so a movie window can no longer deadlock it.
- **Memory.** The swap file grows ahead of demand in one step instead of many
  short ones, and Win32 waits and file calls need fewer system calls.

### Games

Commercial games are not included; the work below is for owners of the
original discs.

- **Grand Theft Auto III, start-up.** CD reads no longer send a drive
  readiness check with every read (media changes are polled separately, as
  Linux does). ISO directories are indexed once, FAT32 reads use a cluster
  cache with read-ahead, and the exceptions of the copy-protection phase cost
  less.
- **Grand Theft Auto III, textures.** Managed textures, an AGP texture budget,
  compressed mipmaps and BGRA vertex arrays are supported. On cards without
  `texture_env_combine` (Savage, SiS 300, Rage 128, Intel740) the menu sprites
  that came out white now keep their texture.
- **Half-Life, loading.** The swap file grows ahead of a level load instead of
  in many short stalls, Win32 file calls cost less, `config.cfg` is no longer
  saved empty, and a FAT defect that could damage saved games is fixed.
- **Half-Life, frame pacing.** Each frame makes fewer USER32 and system calls
  (`GetCursorPos` reads shared memory), lightmap uploads are ordered on the
  graphics card, and a window that goes full screen stays off the desktop
  until its display mode is answered, as on Windows.

### Network

Network cards without a CiukiOS driver can use their Windows NDIS 5 miniport
driver (a `.SYS` file with its INF), installed with Have Disk. The driver
runs in an isolated host, and native drivers keep priority. No driver files
are included with CiukiOS.

### Disks and files

- **NTFS.** When Windows left a volume with a journal (`$LogFile`) that needs
  replay, CiukiOS replays it before mounting the volume for writing, with
  code ported from Linux 6.12 ntfs3; if the replay fails, the volume stays
  read-only, or is not mounted when its folders cannot be read without the
  replay. Junctions and symbolic links are followed as Windows follows
  them, and delete, rename and volume labels work on NTFS volumes.
- **FAT.** Short names are generated as Windows 98 generates them, also when
  a file replaces another; a name that is already upper-case 8.3 gets no long
  name entry; multi-sector renames are journaled. A stale sector can no longer
  overwrite newer data after a task switch.
- **SATA.** AHCI disks follow Linux libahci for IDENTIFY, port start, hard
  reset and error handling, which fixes a disk that could disappear at first
  boot.

### Setup, updates and logs

- Setup installs CiukiOS on IDE and SATA (AHCI) disks and boots from them.
  It lists every disk and writes only the one you choose.
- FAT resize and move run in FATRESZ, a separate GPL-3 program with the GNU
  parted 3.6 code, instead of inside the kernel.
- Setup finds the network adapter again and writes the network settings only
  for an adapter that is ready. Welcome to CiukiOS no longer has Register Now.
- **CiukiOS Update** checks `https://ciukios.com/updates` (channel `beta`),
  downloads and installs signed updates, and keeps an Update History with
  Restore. Automatic Updates has Windows Me's three choices; the default
  downloads in the background and asks before installing. Computers without
  a connection install the same signed `.cup` packages from the Updates page
  of ciukios.com with Install from File. A feed older than the one already
  seen is refused. Updates change system files only; your documents,
  profiles, registry and settings folders are excluded. Some need a restart.
- **Collect logs for CiukiOS** sends `CIUKILOG.ZIP` to ciukios.com over
  verified HTTPS when the send box is checked (the default) and the computer
  is online. The file is saved in every case.
- The Setup CD carries the complete corresponding sources and still fits an
  80-minute CD-R. Test programs are no longer visible in the installed system.
- The release checksum files are signed with the CiukiOS release key (see
  *Verify the download*).

### Virtual machines

- VMware: the PS/2 mouse is reset with the Linux libps2 timings, and a mouse
  failure no longer disables the keyboard. PIIX4 IDE keeps working in PIO mode
  after a timing refusal, and VMware's bus-master error quirk is handled.
- VirtualBox: VBE modes are read back after they are set, and the linear
  display recovers after a text-mode handoff.
- PIIX/ICH IDE timing readback is diagnostic only, as in Linux `ata_piix`,
  with the best PIO mode as fallback.

## Overview and contents

CiukiOS combines a 32-bit protected-mode kernel, Windows 98/ME-class resource
management, native applications, DOS virtual machines and a compatible Win32
API. It is written for classic PC software; compatibility depends on the
program and the hardware.

### User security and accounts

The beta has kernel-enforced Administrator, Standard user and Guest roles, inherited process credentials, private profiles and file ownership. Native applications, Win32 programs and DOS VMs keep their user's authority. A SYSTEM account service manages password verifiers and account transactions; separate services handle privileged disk tools, machine settings and registry operations.

Ready disk and VM images log on automatically as **CiukiUser**, an administrator without a password. Set its password in Control Panel > User Accounts before you enable another account; setting that password ends the automatic logon for good. Guest is disabled by default. The hidden **CiukiAdministrator** recovery account is used in Safe Mode; on ready images it cannot log on until an administrator sets its password.

Setup installations create a named first administrator instead of CiukiUser and require a recovery password for CiukiAdministrator. Welcome logon, Log Off, Ctrl+Alt+Del, account pictures, password changes, screen-saver locks and resume locks are included. Power timers and logs follow the active profile.

### Windows programs and installers

The Win32 subsystem includes dialogs, controls, file and registry APIs, shell shortcuts, media playback and reused Wine 10.0 components, and the DirectX 8.1 runtime from Wine 10.0. Shut Down, Restart and Log Off follow the Windows 98 end-session protocol: programs can refuse, and unresponsive windows offer End Task with the configured timeout and automatic-end-task policy.

Windows CD AutoPlay entries can start installers. A native bootstrap handles InstallShield 5 NE stubs; other NE programs and installers use the Win16 subsystem. GDI paths and metafiles, serial communication and game-port joysticks are available. The Wine component set includes DirectPlay, oledlg and wininet; WinINet has no TLS. Cross-process AttachThreadInput, DDEML and raw DDE transactions, saved right-to-left GDI layout, MIDI input and MIDI thru are supported.

When an application cancels or times out a storage request on a USB drive, the request now finishes before its buffers are released, and the cancellation alone no longer marks the drive faulty.

### OpenGL and graphics

Graphics drivers load as one kernel module per family for the hardware found at boot, and Device Manager offers Disable per device, as Windows 98 does. Hardware OpenGL comes from ported Mesa and Linux drivers: the families listed in *What is new since 14 December*, plus ATI Rage Pro and Rage 128, Matrox G200 and G400–G550, Intel i740, SiS 300 and SiS 315/330, and VMware SVGA (on a host with SVGA3D). Every other card, and every card whose driver fails its start-up work, renders OpenGL in software. Native SDK OpenGL and Win32 OpenGL share the same engine.

Software rendering uses SSE and MMX span routines on CPUs that have them, with a scalar fallback that produces the same images. CPU SIMD support says nothing about the graphics card: the first-boot hardware acceleration message reports the display driver's state for that boot, and OpenGL uses the hardware path admitted for the current card and mode or falls back to software. BIOS VBE mode setting and palette and state restoration cover full-screen transitions. Matrox cards cannot accelerate every texture and mipmap state.

### Networking and browser

lwIP provides TCP/IP, DHCP and DNS; NetSurf 3.11 provides a graphical browser with TLS 1.2 and JavaScript through Duktape, CSS custom properties, modern colours, sRGB color-mix() and flexbox gaps.

Internet Options has Internet Explorer-style automatic proxy configuration from a PAC URL, optional automatic Dial-Up Networking through a saved connection, and persistent Temporary Internet Files for Work Offline. Offline misses do not dial.

Client for Microsoft Networks supports Windows NT domain validation, NETLOGON batch scripts and remembered drive mappings. Local logon stays available when validation fails unless policy requires network validation, and Log Off clears network credentials.

Win32 IPX/SPX and DOS networking share the kernel IPX hub. A frame-type setting supports legacy LAN framing, and Wine DirectPlay provides TCP/IP and IPX providers and lobby support. Automated tests cover LAN games between two and three virtual machines.

### DOS games, sound and desktop

The unified FreeDOS-based DOS kernel supplies XMS, EMS, upper memory, Sound Blaster/OPL emulation and a virtual network adapter. DOS games start full screen for graphics; Alt+Enter returns to a window, and each program remembers its screen choice. Close-on-exit batch windows stay open at PAUSE and other key waits, then close after the command finishes.

DOS virtual-8086 extensions are on by default on CPUs that report VME. For a program that needs the older software path, open its Properties > Advanced page and select **Compatibility: disable CPU virtual-8086 extensions**; the choice applies to its next session. The focused full-screen DOS program gets foreground scheduling preference, with bounded audio interrupt handling and coalesced timer work.

Administrators can use Disk Management to create FAT32 data partitions in unallocated space, format or delete eligible data partitions, and resize or move FAT16 and FAT32 partitions within the limits it shows; C: keeps its starting sector and is resized at the next boot. It protects system and active partitions from deletion, refuses to format system, active or mounted volumes, and honors the 28-bit LBA limit. Terminal `FDISK` follows the same rules, and `FORMAT d:` formats an eligible unmounted fixed FAT data partition. Back up your data before changing partitions.

The Base edition includes the shareware or demo distributions of DOOM, Quake, Wolfenstein 3D, Warcraft II and Duke Nukem 3D. The Games edition adds all twenty DOS catalogue installations with their original sound settings, Games menu entries and Add/Remove Programs entries; their licence and distribution terms come with its image and notices archive. Sound setup uses the VM's BLASTER configuration, `A220 I5 D1 H5 T6` (see *Upgrading: DOS Sound Blaster on IRQ 5*).

The desktop includes Files, Control Panel, WordPad, Paint, Music, Classic Games, Clock, Task Manager, CiukIDE and System Information. Tango is the official icon family and the approved Ciuki portrait is the system identity. **Commercial game data is not included.**

### Upgrading: DOS Sound Blaster on IRQ 5

The virtual Sound Blaster 16 of the DOS VM now uses **IRQ 5**, Creative's factory setting and the one Windows assigns to a Sound Blaster 16 (before this update it used IRQ 7). The DOS environment variable is `BLASTER=A220 I5 D1 H5 T6`, and the new image installs it in the DOS session's `FDAUTO.BAT`. Nothing of yours is rewritten.

- Games that read `BLASTER`, and the generated sound files that CiukiOS provides (DOOM, Warcraft II, Duke Nukem 3D), work without changes.
- A game that you configured for **IRQ 7** (its Setup, a `.CFG` or `.INI` file, or a `SET BLASTER=` line you added to `FDAUTO.BAT` or to a program's AUTOEXEC lines) now hears no interrupt from the card, as on a real Sound Blaster 16 set to IRQ 5: you get silence, a failed sound test or a game that waits for the sound. Run that game's Setup again and choose Sound Blaster 16, port 220, **IRQ 5**, DMA 1 (high DMA 5), or change the file to 5. Setup programs that list the IRQs (DOOM, Heretic, Hexen and similar) highlight their own default: pick 5.
- LPT2 of the DOS VM has no interrupt line any more (IRQ 5 belongs to the sound card). Printing from DOS is unchanged.

**Aggiornamento: Sound Blaster del DOS su IRQ 5 (italiano).** La Sound Blaster 16 virtuale della VM DOS usa ora l'**IRQ 5**, l'impostazione di fabbrica di Creative e quella che Windows assegna a una Sound Blaster 16 (prima di questo aggiornamento usava l'IRQ 7). La variabile d'ambiente DOS è `BLASTER=A220 I5 D1 H5 T6` e la nuova immagine la installa nel `FDAUTO.BAT` della sessione DOS. Nessun file dell'utente viene riscritto.

- I giochi che leggono `BLASTER` e i file audio generati da CiukiOS (DOOM, Warcraft II, Duke Nukem 3D) funzionano senza modifiche.
- Un gioco che hai configurato per l'**IRQ 7** (dal suo Setup, da un file `.CFG` o `.INI`, o da una riga `SET BLASTER=` aggiunta a `FDAUTO.BAT` o alle righe AUTOEXEC di un programma) non riceve più l'interrupt dalla scheda, come su una vera Sound Blaster 16 impostata sull'IRQ 5: si sente silenzio, il test audio fallisce o il gioco resta in attesa del suono. Esegui di nuovo il Setup del gioco e scegli Sound Blaster 16, porta 220, **IRQ 5**, DMA 1 (DMA alto 5), oppure porta il valore del file a 5. I Setup che elencano gli IRQ (DOOM, Heretic, Hexen e simili) evidenziano il proprio valore predefinito: scegli 5.
- La LPT2 della VM DOS non ha più una linea di interrupt (l'IRQ 5 appartiene alla scheda audio). La stampa da DOS non cambia.

## Install

Verify the download first (next section). Back up any destination disk:
Setup and raw writing erase its contents.

### Setup CD

Burn `ciukios-1.0.0-beta.1-base-setup.iso` to a CD-R as a disc image, or attach it as an IDE CD-ROM in a BIOS virtual machine, then boot the disc and follow Setup. Setup checks the hardware first: a red item means the computer is below the minimum, a yellow one is a warning you can accept. Choose the destination disk (IDE or SATA in AHCI mode), the components, your administrator account and the CiukiAdministrator recovery password. Setup erases the whole destination disk only after you choose Install on the summary page. The CD also has Rescue, which collects logs from a system that does not start, and carries the system services, the default machine registry hives, the corresponding sources and the licence notices.

The ISO uses El Torito hard-disk emulation. It is **not a hybrid USB image**; use the raw disk image for direct USB or disk writing.

### Raw disk image

Extract `ciukios-1.0.0-beta.1-base-disk.zip` or
`ciukios-1.0.0-beta.1-games-disk.zip` to obtain `ciukios.img`.
**Writing it erases every partition and all data on the selected destination.**
Back up the disk, check its identity and capacity, and unmount its partitions first.
Write to the whole disk, never to an existing partition.

- **Rufus (Windows):** choose the destination device, select `ciukios.img`
  under Disk or ISO image, and start the write. Use DD image mode if prompted;
  do not create a new FreeDOS disk. See the [Rufus FAQ](https://github.com/pbatard/rufus/wiki/FAQ).
- **balenaEtcher:** choose Flash from file, select `ciukios.img`, select the
  destination drive, then Flash and let validation finish. See
  [balenaEtcher](https://etcher.balena.io/).
- **Linux with GNU dd:** identify the destination with `lsblk`, unmount each
  mounted partition on that device, then replace `/dev/sdX` below with the
  intended whole disk, never a partition such as `/dev/sdX1`:

  ```bash
  sudo dd if=ciukios.img of=/dev/sdX bs=4M conv=fsync status=progress
  sync
  ```

  Wait for completion before disconnecting. The options follow the
  [GNU dd manual](https://www.gnu.org/software/coreutils/manual/html_node/dd-invocation.html).

Boot the written disk through the machine's legacy BIOS boot menu. Writing
the image to a USB stick does not mean the machine can boot or run CiukiOS
from USB. For readback verification, follow
[the physical-machine procedure](https://github.com/PeronSlayer/CiukiOS/blob/main/docs/build-and-run.md#physical-machines).

The ready image uses the CiukiUser account described above. One image serves desktops and laptops; device support depends on the detected controller.

### Virtual machines

Each ZIP VM package holds the installed Base disk and selects the devices of the
virtual machines used for the CD qualification: BIOS, one CPU, 512 MB, IDE
disk with an optical drive on the secondary master, PS/2 input, NAT
networking, sound and a local-time clock.

- **QEMU:** extract `ciukios-1.0.0-beta.1-vm-qemu.zip` and run `run-qemu.sh` or `run-qemu.cmd`. Install QEMU separately. The launchers prefer host acceleration and retry with TCG when needed; Apple Silicon uses x86 TCG. The launcher selects the i440FX machine with PIIX3 IDE, a Pentium III CPU, standard VGA (VESA), ICH AC97 and an E1000 (82540EM) on user-mode NAT.
- **VirtualBox:** install VirtualBox 7.1 or later, extract `ciukios-1.0.0-beta.1-vm-virtualbox.zip`, run `create-vm.sh` or `create-vm.cmd`, then start the CiukiOS VM in VirtualBox Manager. The script selects BIOS, PIIX3 with the I/O APIC off, IDE PIIX4 with the VDI and an empty optical drive, VMSVGA with 32 MB and 3D acceleration, ICH AC97 with the STAC9700 codec, Intel PRO/1000 MT Desktop (82540EM) on NAT, PS/2 input and COM1 to `serial.log`, with 512 MB and one CPU. Do not turn on EFI.
- **VMware:** extract `ciukios-1.0.0-beta.1-vm-vmware.zip`, open `ciukios.vmx` in VMware and power on the VM. It selects virtual hardware 10 with the 440BX layout, BIOS, an IDE VMDK with a disconnected optical drive, ES1371 sound, E1000 NAT, VMware SVGA with 32 MB and 3D, PS/2 input and COM1 to `serial.log`.
- **OVA:** `ciukios-1.0.0-beta.1-vm-appliance.ova` is an alternative import route with generic hardware (one CPU, 512 MB, PIIX4 IDE disk and CD, E1000, sound card, display). VirtualBox's File > Import Appliance creates it with VBoxVGA (4 MB), the Intel PRO/1000 MT Server (82545EM), AC97 with audio output off and no optical drive or serial port: before starting it, select VMSVGA with 32 MB and 3D acceleration, the Intel PRO/1000 MT Desktop (82540EM) and Enable Audio Output, or use the VirtualBox ZIP instead. In VMware, the OVA cannot set the display memory, 3D, layout, serial file or boot order that `ciukios.vmx` sets.

The VirtualBox and VMware packages write the VM's serial port (COM1) to
`serial.log` in their folder; attach that file to a report when the VM fails
before the desktop.

To try Setup in a virtual machine, attach the Setup ISO as its IDE CD-ROM and give Setup a separate blank virtual disk of 4 GB.

## Verify the download

Each release has a `ciukios-1.0.0-beta.1-<edition>-SHA256SUMS` file and its
OpenPGP signature `ciukios-1.0.0-beta.1-<edition>-SHA256SUMS.asc`, where
`<edition>` is `base`, `games` or `vm`. Check the signature, then the sums,
before you burn the CD or write an image.

1. Download the CiukiOS public key, `ciukios-release-key.asc`, from the
   Download page of [ciukios.com](https://ciukios.com) or from
   [`docs/keys`](https://github.com/PeronSlayer/CiukiOS/tree/main/docs/keys)
   in the repository. Its fingerprint is
   `3ED8 11E6 B0F7 A9A8 629F 05F9 5228 562F 1CA9 E303` (RSA 4096, expires
   13 December 2029). Compare the fingerprint from both places before you
   import the key.
2. Verify the signature and the files. On Linux, for the Base edition:

   ```bash
   gpg --show-keys --with-fingerprint ciukios-release-key.asc
   gpg --import ciukios-release-key.asc
   gpg --verify ciukios-1.0.0-beta.1-base-SHA256SUMS.asc
   sha256sum --ignore-missing -c ciukios-1.0.0-beta.1-base-SHA256SUMS
   ```

   For the other editions, replace `base` with `games` or `vm`. GnuPG must
   report a good signature from that fingerprint, and every file you
   downloaded must report `OK`.
3. On Windows, install [Gpg4win](https://www.gpg4win.org/) and run the same
   `gpg` commands in a Command Prompt. `certutil -hashfile
   ciukios-1.0.0-beta.1-base-setup.iso SHA256` computes the SHA-256 sum of a
   file; compare it with that file's line in the verified `SHA256SUMS` file.
   certutil alone tells you that the file arrived whole, not who published it.

## How to report a problem

This beta is for testers: when something goes wrong on your computer, send
its logs. One action collects everything needed in one file.

1. Open **Start > Programs > Accessories > System Tools > Hardware Report**
   and click **Collect logs for CiukiOS...**. The same window opens from the
   **Help** menu of CiukiOS Help, and from the **Collect logs...** button of a
   program error or of a failed shut down.
2. Read the summary, write a short description if you like, choose where to
   save (a USB stick, a floppy disk, another disk or a mapped network drive,
   or Documents) and click **Save**. The window shows the expected size and
   the progress. On a floppy disk or a nearly full stick it saves a smaller
   collection (the start and the end of each log).
3. **Send to ciukios.com when connected** is checked by default. When the
   computer is online, the window sends the saved file over verified HTTPS and
   shows the report code; **Cancel** stops the upload. Clear the box to save
   only. The saved file is kept either way. (On an NTFS disk or a network
   drive that already holds a CIUKILOG.ZIP the new file is CIUKIL01.ZIP,
   CIUKIL02.ZIP and so on: the window names it; send the newest.)

If the window could not send the file, or you cleared the box, open the
[Report a problem page][report-destination] on ciukios.com and upload
**CIUKILOG.ZIP** through its form, with a description of the problem. You can
use another computer with Internet access. The file can be up to 32 MB; the
page answers with a report code. Say what you did, what you expected, what
happened and whether it happens again. A report from a computer where
everything works helps too.

What the file contains: the hardware report, the installed build, the logs of
this boot, the previous one and the last one that did not end normally, the
black box, crash, hang and startup records, the last self-test report and the
display, 3D, audio and network driver states. `MANIFEST.TXT` inside lists
every part and says what could not be collected and why.

Your privacy: before saving, CiukiOS removes user, computer and network names,
user folders and personal document names, network computer and share names,
IP and MAC addresses, e-mail, IRC and Telegram names, web addresses,
what programs printed and anything typed (window titles, commands, keys
pressed). It keeps only what describes the hardware and the system: numbers,
error and state codes, driver and device names, program, module and symbol
names, and Start-menu and shortcut names, whatever their origin. Personal
accounts and directories in paths are removed. Diagnostic names stay only in
the messages CiukiOS itself writes, in the form each message has; anything
else in a log line is replaced. Your description is sent as you typed it, so
leave personal details out. Nothing is sent at boot or queued for later, and
nothing is sent with the send box cleared. Reading the system logs needs an
administrator account; another account saves the other parts.

When CiukiOS does not start:

- Start it in **Safe mode** (hold Ctrl or press F8 at startup, choose 3) and
  collect the logs there.
- Or start the computer from the **Setup CD**, open **Rescue** and click
  **Collect logs to USB**: it shows what the file will hold and its expected
  size, reads the installed disk without writing to it and saves
  `CIUKILOG.ZIP` on a writable FAT USB stick (only once it is complete), with
  the hardware report, the crash reports of every account and the startup
  records the failed system could not write into its logs. The page shows the
  progress; **Cancel** (or Esc) stops it and saves nothing. Rescue has the same
  send box and description field.
- If the computer stops early during startup, choose **2. Logged (start with
  diagnostic logging)** in the Startup menu once: the most detailed records
  are written to the disk as they happen. Then start normally, in Safe mode or
  from the Setup CD, and collect the logs.

To collect hardware diagnostics without a problem to report, press **T** at
the loader menu and log on when asked: the self-test continues on the
desktop, saves its report in `C:\SYSTEM\LOGS\SELFTEST.LOG`, and Collect logs
for CiukiOS includes it.

## Known limitations

- **Hardware.** A device in the per-ID support list is supported, not
  necessarily tested on your model. Most 3D paths are tested against host
  models of the chips. Please report every computer you try, including the
  ones that work.
- **3D.** Software OpenGL can be slow. NVIDIA nForce integrated chips C61 and
  MCP67/68 have no 3D path, Matrox cards cannot accelerate every texture and
  mipmap state, and the VIA Chrome9 driver covers only the VX900 Chrome9 HD.
- **Direct3D and Win16** work with the programs and installers they were
  tested with; neither is general compatibility. Win16 OLE1 does not start a
  DDE server, COMM refuses XON/XOFF flow control, TOOLHELP sees only its own
  program group, and ScanDisk started through SHELL.401 does not check A: or B:.
- **Win32.** The API and device support are incomplete, and WinINet has no TLS.
- **NetSurf** is an ES5-era browser with partial modern CSS support; many
  current websites do not display well.
- **NTFS.** A volume marked dirty, which Windows would check at boot, stays
  read-only because CiukiOS has no NTFS check tool; so does a volume whose
  journal replay fails, unless its folders cannot be read without the replay,
  in which case it is not mounted. A volume CiukiOS was writing to when the
  computer stopped stays marked dirty, and read-only in CiukiOS, until Windows
  checks it. Hibernated volumes, and volumes Windows left with fast startup, are
  neither replayed nor written. Links to UNC paths are not followed, and
  junctions by volume GUID fail for GPT or removable targets. The USN journal
  and quotas are not maintained. Back up an NTFS volume before you write to it
  from CiukiOS.
- **NDIS 5 drivers** are a new path: original drivers still need validation
  with real cards, and you supply the driver files.
- **Games.** Grand Theft Auto III is not yet confirmed playable. The Games
  edition bundles twenty titles; Jazz Jackrabbit, Raptor, the Descent II demo
  and Wacky Wheels have not completed the automated gameplay test. Inclusion
  is not a compatibility guarantee.
- **Setup.** An interrupted installation leaves a disk that says Setup did
  not complete; run Setup again from the CD. With two network adapters, a
  manual address can be saved to an adapter that failed.
- **Virtual machines.** The VM disks are converted from the Base disk and
  compared with it sector by sector. Include the hypervisor, its version and
  the VM settings in a report.

## Licences and corresponding source

CiukiOS kernel code is GPL-2.0, the unified DOS fork is GPL-2.0-or-later under its recorded grant, and the SDK has its own MIT licence. FATRESZ, with its GNU parted code, is GPL-3.0-or-later. Component versions, licences and notices are listed in [Credits](https://github.com/PeronSlayer/CiukiOS/blob/main/docs/credits.md). Tango 0.8.90 is Public Domain; the Ciuki portrait is a separate project asset.

The Setup CD's `SOURCES` folder and each release's `-sources.zip` hold the
corresponding sources. `CIUKIOS.TXZ` (CiukiOS and vendored code) and
`UNIDOS.TXZ` (the unified CiukiDOS and its build inputs) are tar.xz archives:
extract them with 7-Zip on Windows or `tar -xJf` on Linux and macOS. Other
source archives keep their original upstream formats and bytes. The licence
notices are in the CD's `LICENSES` folder and each release's `-notices.zip`.

### Wine 10.0 LGPL source offer

The reused Wine 10.0 libraries are LGPL-2.1-or-later, without warranty. Recipients may modify, rebuild and replace them under that licence. Complete corresponding source accompanies each asset group in its `ciukios-1.0.0-beta.1-<group>-sources.zip` and the Setup CD's `SOURCES` directory: the exact Wine archive (`WINE100.TXZ`), CiukiOS patches, pins, recipes and helper sources (`CIUKIOS.TXZ`). Rebuild with `make upper`; see `third_party/wine/SOURCE-OFFER.txt` for component-specific recipes. Notices accompany the release in each group’s `ciukios-1.0.0-beta.1-<group>-notices.zip` and the CD's `LICENSES` directory. These sources are available from the same release location; upstream links alone do not replace them. See [Wine 10.0's LGPL text, sections 4 and 6](https://github.com/wine-mirror/wine/blob/wine-10.0/COPYING.LIB).

### Game data policy

**Commercial game data is never included.** Release media contain only approved shareware, demo and freeware distributions with their required notices and redistribution terms. A demo label alone is not permission to redistribute. The Games edition includes the twenty catalogue titles and carries their original terms; this packaging does not change publisher terms. Users supply their own lawfully obtained commercial software; private test media and keys are excluded from public packages and sources.

## Release evidence

Each release page's `RELEASE-NOTES.md` states the source commit, the approved
SHA-256 of the Base and Games disk images and the owner's approval record.
The `-build-manifest.json` of each disk image and the Base `-cd-manifest.json`
describe the images that were packaged.

<!-- Generated from apps/hwreport/report_destination.h; scripts/report_destination.py --update -->
[report-destination]: https://ciukios.com/report.html
