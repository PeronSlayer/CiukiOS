# CiukiOS 1.0.0 Beta 1 Release Notes

- **Version:** 1.0.0-beta.1 — unreleased; the ISO is planned for 25 December 2026.
- **Documentation updated:** 2026-12-14. The changes merged since the first notes are in the [changelog](https://github.com/PeronSlayer/CiukiOS/blob/main/CHANGELOG.md).
- **Website:** [ciukios.com](https://ciukios.com).
- **Release channel:** beta; three release tags share version `1.0.0-beta.1` (see below).
- **Architecture:** i686 PCs with CMOV, BIOS/E820, VBE 2.0+ video, supported IDE/SATA storage and PS/2 input; late-1990s and early-2000s desktops and laptops. Current acceptance requires at least 128 MiB RAM; VM packages use 512 MiB.
- **Media:** Base has a 512 MiB FAT32 disk image and Setup CD ISO; Games edition has a larger disk image; VM packages use Base.
- **Qualification:** publication requires the release image to pass automated acceptance and the unattended self-test on the reference QEMU profile. Those results and the approved SHA-256 must be recorded at release time. These notes do not certify an image or completion of hardware qualification.

## Three releases, one version

Download from the [GitHub releases page](https://github.com/PeronSlayer/CiukiOS/releases).
All three releases use version **1.0.0-beta.1**:

| Release tag | Contents |
| --- | --- |
| `v1.0.0-beta.1` — Base | Ready disk ZIP and Setup ISO; native desktop applications, Classic Games, DOOM, Quake, Wolfenstein 3D, Warcraft II demo and Duke Nukem 3D shareware |
| `v1.0.0-beta.1-games` — Games edition | A separate ready disk ZIP containing Base plus the twenty installed DOS shareware/demo titles listed below |
| `v1.0.0-beta.1-vm` — VM | QEMU, VMware and VirtualBox ZIPs and an OVA, all derived from Base |

Each release includes its own checksums, component notices, corresponding
sources and release notes. The Games edition does not provide a separate
Setup ISO or VM package. Its larger disk retains room for game saves; use
the extracted image size when choosing a destination. VM software is not
bundled and must be installed separately.

### Games edition: twenty installed DOS titles

These are the shareware/demo distributions recorded in the public game
catalogue, with their original distribution notices; they are not retail editions.
They appear under Programs > Games with Games edition shortcuts.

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

## Overview and contents

CiukiOS is a modern retro gaming OS dedicated to Ciuki. *Classic computing, one woof at a time.* It combines a 32-bit protected-mode kernel, Windows 98/ME-class resource management, native applications, DOS virtual machines and a compatible Win32 API. It is intended for classic PC software; compatibility depends on the program and hardware.

### User security and accounts

The beta introduces kernel-enforced Administrator, Standard user and Guest roles, inherited process credentials, private profiles and file ownership. Native applications, Win32 programs and DOS VMs retain their user's authority. A SYSTEM account service manages password verifiers and account transactions; separate services mediate privileged disk tools, machine settings and registry operations.

Ready disk and VM images automatically log on as **CiukiUser**, an administrator without a password. Set its password before enabling another account in Control Panel > User Accounts; setting that password permanently retires the bootstrap automatic-logon path. Guest is disabled by default. The hidden **CiukiAdministrator** recovery account is used in Safe Mode; on ready images it cannot authenticate until an administrator sets its password.

Setup installations create a named first administrator instead of CiukiUser and require a recovery password for CiukiAdministrator. Welcome logon, Log Off, Ctrl+Alt+Del, account pictures, password changes, screen-saver locks and resume locks are included. Power timers and logs follow the active profile.

### Windows programs and installers

The Win32 subsystem includes dialogs, controls, file and registry APIs, shell shortcuts, media playback and reused Wine 10.0 components. Installer wizard painting, window lifetime and focus are improved. Shut Down, Restart and Log Off follow the Windows 98 end-session protocol: programs can refuse, and unresponsive windows offer End Task with the configured timeout and automatic-end-task policy.

Supported Windows CD AutoPlay entries can start installers. A native bootstrap handles supported InstallShield 5 NE stubs; other supported NE programs and installers use the implemented Win16 subsystem. GDI paths and metafiles, serial communication and game-port joystick interfaces expand compatibility. The Wine component set includes DirectPlay, oledlg and wininet; WinINet TLS is unavailable. Cross-process AttachThreadInput, DDEML and raw DDE transactions, saved right-to-left GDI layout, MIDI input and MIDI thru expand Windows application support. Installer fixes cover temporary paths, inherited pipe lifetimes, activation, painting, working directories and FAT alias searches.

Win32 startup batches adjacent image pages that need the same protection,
reducing loader work while retaining page permissions and DLL initialization
order. Temporary desktop poll resource errors are retried, keeping the session
active during lengthy installer use. Removing a USB drive after browsing is
more reliable when an application cancels or times out a storage request: the
request is allowed to finish safely before its buffers are released, and does
not by itself mark the drive faulty.

### OpenGL and graphics

Software OpenGL supports a Windows 3D demo rendering path, including multitexturing, depth/stencil and full-screen presentation. Native SDK OpenGL and Win32 OpenGL share the rendering engine.

Software rendering is faster on Pentium III-class CPUs through runtime-selected
SSE/MMX span routines, with a scalar fallback on CPUs without the required
features, producing the same images as the scalar renderer. CPU SIMD support does not mean that a 3D
accelerator was detected or enabled: hardware acceleration remains separately
qualified, and unsupported states continue to use software rendering.

Graphics drivers load as one kernel module per family for detected hardware,
with Windows 98-style Disable per device in Device Manager. NVIDIA desktop
2D uses X.Org nouveau with Linux 6.1.100 nouveau DRM/KMS; Intel i915 and VIA
DRM/OpenChrome run in their own family modules. Mesa classic/Gallium provides
hardware OpenGL on the supported families, including partial Radeon
R300/R400, Intel gen3 and GeForce FX/6/7 paths. Voodoo Graphics/Voodoo2
add-in boards provide Glide 2/3, fxMesa OpenGL and a secondary Direct3D
adapter. Functional bring-up and supported states determine acceleration;
real faults use containment and available fallback. The
[per-ID support list](https://github.com/PeronSlayer/CiukiOS/blob/main/config/hardware-support.json)
records the limits and evidence. Matrox cannot accelerate every tested texture/mipmap state. BIOS VBE and palette/state restoration improve full-screen transitions.

Direct3D through Wine's wined3d is in the beta line. Programs can query
Direct3D while DirectDraw surfaces, palettes and clippers remain alive; the
bridge retains object identity and resource lifetime. Supported formats and
capabilities remain limited to the actual provider; this does not establish
universal Direct3D compatibility.

The first-boot hardware-acceleration message reports the display driver's
acceleration state for that boot. It is not a 3D accelerator qualification;
OpenGL uses the admitted backend for the current adapter and mode, or falls
back to software rendering.

### Networking and browser

lwIP provides TCP/IP, DHCP and DNS; NetSurf 3.11 provides a graphical browser with TLS 1.2 and JavaScript enabled through Duktape. New CSS support includes custom properties, modern colours, sRGB color-mix() and flexbox gaps; image reuse and layout scheduling reduce rendering work.

Internet Options adds Internet Explorer-style automatic proxy configuration
from an explicit PAC URL, optional automatic Dial-Up Networking through a
saved connection, and persistent Temporary Internet Files for Work Offline.
Offline misses do not dial; scheduled Web subscriptions are not implemented.

Client for Microsoft Networks supports Windows NT domain validation, NETLOGON
batch scripts and remembered drive mappings. Local logon remains available
when validation fails unless policy requires network validation. Log Off
clears network credentials. Live domain and modem qualification remains
configuration-specific.

Win32 IPX/SPX and DOS networking share the kernel IPX hub. A frame-type setting supports legacy LAN framing, and Wine DirectPlay provides TCP/IP and IPX providers and lobby support. Multi-guest LAN tests exist; their presence does not certify every game or physical network card.

### DOS games, sound and desktop

The unified FreeDOS-based DOS kernel supplies XMS, EMS, upper memory, Sound Blaster/OPL emulation and a virtual network adapter. DOS games start full screen for graphics by default; Alt+Enter returns to a window, and screen choices are remembered per program. Mouse callbacks, IRQ timing, windowed presentation and full-screen audio paths are improved. Close-on-exit batch windows remain open at PAUSE and other key waits, then close after the command finishes; VESA discovery in a window retains firmware mode data without switching the display.

DOS virtual-8086 extensions are enabled by default on CPUs that report VME.
For a program that needs the older software path, open its Properties >
Advanced page and select **Compatibility: disable CPU virtual-8086
extensions**; the choice applies to its next session. The focused full-screen
DOS program receives foreground scheduling preference, with bounded audio
interrupt handling and coalesced timer work to reduce missed deadlines. Common
DOS time and mouse queries, and eligible protected-mode flag operations, also
use faster paths while preserving the guest's existing hooks and interrupt
handling.

Administrators can use Disk Management to create FAT32 data partitions in
unallocated space, format or delete eligible data partitions, and mount a new
drive when the running kernel supports a rescan. The tool refuses to resize
existing partitions or alter system, active, mounted or busy volumes; it also
honors the 28-bit LBA limit. If a system-disk rescan is unavailable, restart
to use the new drive. Terminal `FDISK` follows the same restrictions, and
`FORMAT d:` can format an eligible unmounted fixed FAT data partition. Back up
data before destructive changes.

The Base edition includes shareware/demo distributions of DOOM, Quake, Wolfenstein 3-D, Warcraft II and Duke Nukem 3D. The larger Windows 3D demo installer is no longer included. The Games edition additionally carries all twenty calibrated DOS catalogue installations with their original sound settings, Games menu entries and Add/Remove Programs inventory. Original licence and distribution terms accompany its image and notices archive. Base and VM retain the smaller bundled set. Bundling does not certify every gameplay or LAN path. Sound setup uses the VM's BLASTER configuration, `A220 I5 D1 H5 T6` (see *Upgrading: DOS Sound Blaster on IRQ 5*).

The desktop includes Files, Control Panel, WordPad, Paint, Music, Classic Games, Clock, Task Manager, CiukIDE and System Information. Application launch feedback, executable and shortcut icons, persistent empty-drive letters, display preference recovery and ACPI soft-off fallback are improved. Tango remains the official icon family and the approved Ciuki portrait remains the system identity.

A commercial game's original installer, main menu and first map run in the host runtime harness through the Win32 libraries with software and OpenGL renderers. This is host evidence; it does not certify the release image on hardware. **Commercial game data is not included.**

### Upgrading: DOS Sound Blaster on IRQ 5

The virtual Sound Blaster 16 of the DOS VM now uses **IRQ 5**, Creative's factory setting and the one Windows assigns to a Sound Blaster 16 (before this update it used IRQ 7). The DOS environment variable is `BLASTER=A220 I5 D1 H5 T6`, and the new image installs it in the DOS session's `FDAUTO.BAT`. Nothing of yours is rewritten.

- Games that read `BLASTER`, and the generated sound files that CiukiOS provides (DOOM, Warcraft II, Duke Nukem 3D), work without changes.
- A game that you configured for **IRQ 7** (its Setup, a `.CFG` or `.INI` file, or a `SET BLASTER=` line you added to `FDAUTO.BAT` or to a program's AUTOEXEC lines) now hears no interrupt from the card, as on a real Sound Blaster 16 set to IRQ 5: you get silence, a failed sound test or a game that waits for the sound. Run that game's Setup again and choose Sound Blaster 16, port 220, **IRQ 5**, DMA 1 (high DMA 5), or change the file to 5. Setup programs that list the IRQs (DOOM, Heretic, Hexen and similar) highlight their own default: pick 5.
- LPT2 of the DOS VM has no interrupt line any more (IRQ 5 belongs to the sound card). Printing from DOS is unchanged.

**Aggiornamento: Sound Blaster del DOS su IRQ 5 (italiano).** La Sound Blaster 16 virtuale della VM DOS usa ora l'**IRQ 5**, l'impostazione di fabbrica di Creative e quella che Windows assegna a una Sound Blaster 16 (prima di questo aggiornamento usava l'IRQ 7). La variabile d'ambiente DOS è `BLASTER=A220 I5 D1 H5 T6` e la nuova immagine la installa nel `FDAUTO.BAT` della sessione DOS. Nessun file dell'utente viene riscritto.

- I giochi che leggono `BLASTER` e i file audio generati da CiukiOS (DOOM, Warcraft II, Duke Nukem 3D) funzionano senza modifiche.
- Un gioco che hai configurato per l'**IRQ 7** (dal suo Setup, da un file `.CFG` o `.INI`, o da una riga `SET BLASTER=` aggiunta a `FDAUTO.BAT` o alle righe AUTOEXEC di un programma) non riceve più l'interrupt dalla scheda, come su una vera Sound Blaster 16 impostata sull'IRQ 5: si sente silenzio, il test audio fallisce o il gioco resta in attesa del suono. Esegui di nuovo il Setup del gioco e scegli Sound Blaster 16, porta 220, **IRQ 5**, DMA 1 (DMA alto 5), oppure porta il valore del file a 5. I Setup che elencano gli IRQ (DOOM, Heretic, Hexen e simili) evidenziano il proprio valore predefinito: scegli 5.
- La LPT2 della VM DOS non ha più una linea di interrupt (l'IRQ 5 appartiene alla scheda audio). La stampa da DOS non cambia.

## Installation and VM packages

Verify `SHA256SUMS` before use. Packages are named `ciukios-1.0.0-beta.1-*`; use the files attached to the same beta tag. Back up any destination disk before installation or raw writing, which can erase its contents.

Three asset groups share this version: **Base** (canonical ready disk and Setup
CD), **Games** (ready disk with twenty calibrated DOS titles), and **VM** (Base
only). Each group has its own sources, notices, notes and checksum file. The
common `SHA256SUMS` covers every asset. The Games disk has a separate approved
SHA-256; the source commit is shared. Both disks need release qualification and approval before publication. Games uses a 256 MiB managed FAT16 C: and
its measured outer-disk capacity; Base remains 512 MiB with a 128 MiB managed
C:.

The full Base contents remain in Games. Choose Games menu entries labelled
“Games edition” for the twenty calibrated installations; existing Base title
entries remain available separately.

### Setup CD

Burn `ciukios-1.0.0-beta.1-base-setup.iso` to a CD, or attach it as an IDE CD-ROM in a BIOS VM, then boot the disc and follow Setup. Select the destination disk and components, and create the required administrator and recovery passwords. The CD carries system services, default machine registry hives, required sources and licence notices.

The ISO uses El Torito hard-disk emulation. It is **not a hybrid USB image**; use the raw disk package for direct USB/disk writing.

### Raw disk image

Extract `ciukios-1.0.0-beta.1-base-disk.zip` or
`ciukios-1.0.0-beta.1-games-disk.zip` to obtain `ciukios.img`.
**Writing it erases every partition and all data on the selected destination.**
Back up the disk, check its identity and capacity, and unmount its partitions first.
Write to the whole disk, never an existing partition.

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
an image to a USB stick does not establish that the machine can boot or run
CiukiOS from USB; parallel ATA remains the baseline system-disk interface.
For readback verification, follow [the physical-machine procedure](https://github.com/PeronSlayer/CiukiOS/blob/main/docs/build-and-run.md#physical-machines).

The ready image uses the CiukiUser account described above. Device support depends on the detected controller; one image serves desktops and laptops.

### Virtual machines

Each ZIP VM package holds the installed Base disk and selects the devices of the
virtual machines used for the CD qualification: BIOS, one CPU, 512 MB, IDE
disk with an optical drive on the secondary master, PS/2 input, NAT
networking, sound and a local-time clock.

- **QEMU:** extract `ciukios-1.0.0-beta.1-vm-qemu.zip` and run `run-qemu.sh` or `run-qemu.cmd`. Install QEMU separately. Launchers prefer host acceleration and retry with TCG when needed; Apple Silicon uses x86 TCG. The launcher selects the i440FX machine with PIIX3 IDE, a Pentium III CPU, standard VGA (VESA), ICH AC97 and an E1000 (82540EM) on user-mode NAT.
- **VirtualBox:** install VirtualBox 7.1 or later, then extract `ciukios-1.0.0-beta.1-vm-virtualbox.zip` and run `create-vm.sh` or `create-vm.cmd`, then start the created CiukiOS VM in VirtualBox Manager. The script selects BIOS, PIIX3 with the I/O APIC off, IDE PIIX4 with the VDI and an empty optical drive, VMSVGA with 32 MB and 3D acceleration, ICH AC97 with the STAC9700 codec, Intel PRO/1000 MT Desktop (82540EM) on NAT, PS/2 input and COM1 to `serial.log`.
- **VMware:** extract `ciukios-1.0.0-beta.1-vm-vmware.zip` and open `ciukios.vmx` in VMware, then power on the VM. It selects virtual hardware 10 with the 440BX layout, BIOS, an IDE VMDK with a disconnected optical drive, ES1371 sound, E1000 NAT, VMware SVGA with 32 MB and 3D, PS/2 input and COM1 to `serial.log`.
- **OVA:** `ciukios-1.0.0-beta.1-vm-appliance.ova` is an alternative import route with generic hardware (one CPU, 512 MiB, PIIX4 IDE disk and CD, E1000, sound card, display). VirtualBox's File > Import Appliance creates it with VBoxVGA (4 MB), the Intel PRO/1000 MT Server (82545EM), AC97 with audio output off, and no optical drive or serial port: before starting it, select VMSVGA with 32 MB and 3D acceleration, the Intel PRO/1000 MT Desktop (82540EM) and Enable Audio Output, or use the VirtualBox ZIP instead. In VMware, the OVA cannot set the display memory, 3D, layout, serial file or boot order that `ciukios.vmx` sets.

Conversion and integrity tests do not establish Windows/macOS launcher or VirtualBox/VMware runtime qualification. Consult the evidence attached to the published release.

## How to report a problem

This beta is for testers: when something goes wrong on your computer, send us
its logs. One action collects everything we need in one file.

1. Open **Start > Programs > Accessories > System Tools > Collect logs for
   CiukiOS**. The same window opens from Hardware Report, from the **Help**
   menu of CiukiOS Help, and from the **Collect logs...** button of a program
   error or of a failed shut down.
2. Read the summary, choose where to save (a USB stick, a floppy disk,
   another disk or a mapped network drive, or Documents) and click **Save**.
   The window shows the expected size and the progress. On a floppy disk or a
   nearly full stick it saves a smaller collection (the start and the end of
   each log).
3. Send the file **CIUKILOG.ZIP** together with a short description: what you
   did, what you expected, what happened, and whether it happens again. (On an
   NTFS disk or a network drive that already holds a CIUKILOG.ZIP the new file
   is CIUKIL01.ZIP, CIUKIL02.ZIP and so on: the window names it; send the
   newest.)

Open the [Report a problem page][report-destination] on ciukios.com and
upload **CIUKILOG.ZIP** through its form, with a description of the problem.
The file can be up to 32 MB; the page answers with a report code. You can
use another computer with Internet access. If the collection window's send
box is checked and the computer is online, CiukiOS sends the file itself over
verified HTTPS and shows the report code; the saved file is kept either way.

What the file contains: the hardware report, the installed build, the logs of
this boot, the previous one and the last one that did not end normally, the
black box, crash, hang and startup records, the last self-test report and the
display, 3D, audio and network driver states. `MANIFEST.TXT` inside lists
every part and says what could not be collected and why.

Your privacy: before saving, CiukiOS removes user, computer and network names,
user folders and personal document names, network computer and share names,
IP and MAC addresses, e-mail, IRC and Telegram names, web addresses,
what programs printed and anything typed (window titles, commands, keys
pressed). It keeps only what describes the hardware and the system: numbers, error and state codes, driver and device
names, program/executable/module and symbol names, and Start-menu/shortcut
names, regardless of installation provenance. Personal accounts and directories
in paths are removed. These diagnostic names stay only in the messages
CiukiOS itself writes, in the form each message has; anything else in a log
line is replaced. Nothing is sent at boot or queued for later, and nothing
is sent with the send box cleared; the saved file stays where you saved it. Reading the system logs needs an administrator
account; another account saves the other parts.

When CiukiOS does not start:

- Start it in **Safe mode** (hold Ctrl or press F8 at startup, choose 3) and
  collect the logs there.
- Or start the computer from the **Setup CD**, open **Rescue** and click
  **Collect logs to USB**: it shows what the file will hold and its expected
  size, reads the installed disk without writing to it and saves
  `CIUKILOG.ZIP` on the USB stick (only once it is complete), with the
  hardware report, the crash reports of every account and the startup records
  the failed system could not write into its logs. The page shows the
  progress; **Cancel** (or Esc) stops it and saves nothing.
- If the computer stops early during startup, choose **2. Logged (start with
  diagnostic logging)** in the Startup menu once: the most detailed records
  are written to the disk as they happen. Then start normally, in Safe mode or
  from the Setup CD, and collect the logs.

## Known limitations

- Twenty titles are bundled in Games edition, but the reviewed beta history records promoted gameplay calibration for sixteen. Jazz Jackrabbit, Raptor, Descent II demo and Wacky Wheels still need completed gameplay qualification; inclusion is not a compatibility guarantee.
- Hardware qualification remains incomplete. The beta is a prerelease; adapter support, installers and applications need qualification on the actual configuration. Use the unattended self-test boot to collect hardware diagnostics, then Collect logs for CiukiOS (see "How to report a problem").
- Accelerated 3D requires successful qualification and supported states. Software fallback may be slow. NVIDIA hardware support varies by chip, and Matrox cannot accelerate every tested texture/mipmap state.
- Direct3D through wined3d (starting with the Savage family) and the Win16 subsystem are in the beta line but limited to the tested programs and installers; neither implies general Direct3D or Win16 compatibility.
- The Win32 API and device support remain incomplete. WinINet has no TLS; NetSurf uses its separate BearSSL TLS 1.2 implementation.
- NetSurf is an ES5-era browser with partial modern CSS support. Modern JavaScript applications and some current websites will not work.
- NTFS volumes are written only when clean; volumes requiring journal replay or with active hibernation are refused or stay read-only. Installation uses FAT32.
- LAN acceptance cases, host runtime harnesses and merged GPU drivers are separate from physical-hardware qualification. No claim of universal game or network compatibility is made.

## Licences and corresponding source

CiukiOS kernel code is GPL-2.0, the unified DOS fork is GPL-2.0-or-later under its recorded grant, and the SDK has its own MIT licence. Component versions, licences and notices are listed in [Credits](https://github.com/PeronSlayer/CiukiOS/blob/main/docs/credits.md). Tango 0.8.90 is Public Domain; the Ciuki portrait is a separate project asset.

### Wine 10.0 LGPL source offer

The reused Wine 10.0 libraries are LGPL-2.1-or-later, without warranty. Recipients may modify, rebuild and replace them under that licence. Complete corresponding source accompanies each asset group in its `ciukios-1.0.0-beta.1-<group>-sources.zip` and the Setup CD's `SOURCES` directory: the exact Wine archive (`WINE100.TXZ`), CiukiOS patches, pins, recipes and helper sources (`CIUKIOS.TXZ`). Rebuild with `make upper`; see `third_party/wine/SOURCE-OFFER.txt` for component-specific recipes. Notices accompany the release in each group’s `ciukios-1.0.0-beta.1-<group>-notices.zip` and the CD's `LICENSES` directory. These sources must be available from the same release location; upstream links alone do not replace them. See [Wine 10.0's LGPL text, sections 4 and 6](https://github.com/wine-mirror/wine/blob/wine-10.0/COPYING.LIB).

### Game data policy

**Commercial game data is never included.** Release media may contain only approved shareware, demo and freeware distributions with their required notices and redistribution terms. A demo label alone is not permission to redistribute. The Games edition includes the twenty catalogue titles and carries their original terms; this packaging selection does not rewrite publisher terms or the historical test-media provenance. Users supply their own lawfully obtained commercial software; private test media and keys are excluded from public packages and sources.

## Release evidence

The release manifest and notes record the approved image SHA-256, source commit and approval record. Acceptance and self-test results must refer to that image before publication. See the published release assets for the final evidence; no beta image is qualified by this document alone.

<!-- Generated from apps/hwreport/report_destination.h; scripts/report_destination.py --update -->
[report-destination]: https://ciukios.com/report.html
