# CiukiOS 1.0 Beta: tester guide

Thank you for testing CiukiOS, the classic-PC operating system dedicated to
Ciuki. *Classic computing, one woof at a time.* This guide says which file to
download, how to install it on your computer or in a virtual machine, what to
test, and how to collect and send the logs when something goes wrong. It
ships as `TESTERS.md` in every beta download group.

CiukiOS 1.0.0-beta.1, the first beta, came out on 25 December 2026 as three
GitHub prereleases:

- [`v1.0.0-beta.1`](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1):
  the Setup CD and the Base ready disk image;
- [`v1.0.0-beta.1-games`](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-games):
  the Games edition ready disk image;
- [`v1.0.0-beta.1-vm`](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-vm):
  QEMU, VirtualBox, VMware and OVA packages of Base.

It targets BIOS PCs of roughly 1998–2004 and virtual machines. The beta is a
prerelease: install it on a computer or a disk whose contents you can lose,
and keep a backup of anything important. Check the hardware support list for
each device; hardware qualification continues during the beta.

## Minimum hardware

CiukiOS targets the desktop and laptop PCs of roughly 1998–2004 with a
conventional PC BIOS. One image serves every supported machine; hardware is
detected at startup.

| Component | Minimum | Recommended |
| --- | --- | --- |
| Processor | i686 class with CMOV: Pentium Pro, Pentium II/III/4, Celeron, Athlon/Duron/XP or VIA C3 Nehemiah | Pentium III or Athlon class, 500 MHz or faster |
| Memory | 128 MB RAM (Setup refuses less) | 256 MB or more |
| Firmware | PC BIOS with an E820 memory map and INT 13h extensions; UEFI-only systems are not supported | |
| Display | VBE 2.0 video BIOS with a linear framebuffer, 640×480 or better | 800×600 or 1024×768 |
| Disk | 1 GB (Setup refuses smaller disks) on parallel ATA (IDE), legacy IDE-mode SATA, or a selected native SATA/AHCI controller in the [per-ID support list](https://github.com/PeronSlayer/CiukiOS/blob/main/config/hardware-support.json); the BIOS must be able to boot the system disk | 2 GB or more |
| Input | PS/2 keyboard and mouse (or USB with working BIOS legacy emulation) | |
| CD-ROM | IDE CD-ROM drive that the BIOS can boot from (for the Setup CD) | |

Pentium/Pentium MMX, AMD K6 and VIA C3 processors before Nehemiah lack CMOV
and are not supported.
Sound, network and 3D hardware are optional; unsupported devices are simply
not used. Supported does not mean qualified: please report every machine you
try, including the ones that work.

## Which file to download

Every file name starts with `ciukios-1.0.0-beta.1`; the edition and the file
type follow, for example `ciukios-1.0.0-beta.1-base-setup.iso`.

| File (name ends with) | What it is | Use it for |
| --- | --- | --- |
| `-base-setup.iso` | Setup CD (El Torito, hard-disk emulation) | Installing on a PC from a CD; the CD also offers Rescue |
| `-base-disk.zip` | Ready disk image `ciukios.img` (Base edition) | Writing directly to a whole disk or USB-to-IDE adapter |
| `-games-disk.zip` | Ready disk image `ciukios.img` (Games edition: Base plus twenty installed DOS shareware/demo titles) | Writing directly to a whole disk; needs a larger disk than Base |
| `-vm-qemu.zip` | QEMU disk and launchers | QEMU on Linux, Windows or macOS |
| `-vm-virtualbox.zip` | VirtualBox disk (VDI) and a create-vm script | VirtualBox |
| `-vm-vmware.zip` | VMware disk (VMDK) and `ciukios.vmx` | VMware Workstation or Player |
| `-vm-appliance.ova` | OVF appliance | Import into VirtualBox or VMware |
| `-sources.zip`, `-notices.zip` | Corresponding source and licence notices | Not needed for testing; kept with every download |

The Games edition contains only shareware and demo versions with their
original distribution terms. It contains no commercial game data.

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
   downloaded must report `OK`. Missing downloads can be ignored; failed
   checks cannot.
3. On Windows, install [Gpg4win](https://www.gpg4win.org/) and run the same
   `gpg` commands in a Command Prompt. `certutil -hashfile
   ciukios-1.0.0-beta.1-base-setup.iso SHA256` computes the SHA-256 sum of a
   file; compare it with that file's line in the verified `SHA256SUMS` file.
   certutil alone tells you that the file arrived whole, not who published it.

## Install from the Setup CD

1. Burn the `-base-setup.iso` file to a CD-R as a disc image (not as a data
   file). The ISO is **not** a USB image: to use USB, write the raw disk image
   instead (next section).
2. Set the BIOS to start from the CD-ROM drive, insert the CD and restart.
3. Setup checks the hardware first. A red item means the computer does not
   meet the minimum; a yellow one is a warning you can accept.
4. Choose the destination disk. Setup refuses a disk smaller than 1 GB. It
   erases the whole disk you choose after you confirm installation on the
   summary page; it writes no destination data before that confirmation.
5. Choose the components, create your administrator account and set the
   CiukiAdministrator recovery password. Review the summary, then choose
   Install to authorize the disk erase and installation.
6. When Setup finishes it ejects the CD and restarts. Remove the CD and let
   the computer start from the hard disk. The first start runs a short
   welcome wizard.

If Setup stops with a message, take a photo of the screen and collect the
logs from the Setup CD (see "When CiukiOS does not start").

## Install the raw disk image

1. Extract `ciukios.img` from `-base-disk.zip` (or `-games-disk.zip`).
2. Write it to the **whole** destination disk, never to a partition:
   - Windows: Rufus in "DD image" mode, or balenaEtcher;
   - Linux: `sudo dd if=ciukios.img of=/dev/sdX bs=4M conv=fsync status=progress`,
     where `/dev/sdX` is the destination disk, after unmounting its partitions.
3. **Writing erases every partition and all data on the destination.** Check
   the disk's name and size twice.
4. Put the disk in the test PC as the first IDE disk (primary master) and
   start the computer. The ready image logs on automatically as
   **CiukiUser**, an administrator without a password; set a password in
   Control Panel > User Accounts before you add other accounts.

## Run in a virtual machine

All virtual machine packages contain the Base edition. No emulator is
included: install QEMU, VirtualBox or VMware first. Keep the reference
settings: one processor, 512 MB of memory, IDE disk, BIOS (not EFI) firmware.

- **QEMU**: extract `-vm-qemu.zip` and run `run-qemu.sh` (Linux, macOS) or
  `run-qemu.cmd` (Windows). Set the `QEMU` variable to the emulator path if it
  is not on the path.
- **VirtualBox** (7.1 or later): extract `-vm-virtualbox.zip` and run
  `create-vm.sh` or `create-vm.cmd`, or follow its `README.txt`. It selects
  the VMSVGA display with 3D acceleration, Intel PRO/1000 MT Desktop
  (82540EM) networking and AC97 sound; do not enable EFI. Alternatively
  import `-vm-appliance.ova`, then change the imported settings to those
  listed in the release notes: VirtualBox imports it with VBoxVGA, a different network adapter
  and audio output off.
- **VMware**: extract `-vm-vmware.zip` and open `ciukios.vmx`.

The VirtualBox and VMware ZIPs write the VM's serial port (COM1) to
`serial.log` in their folder; attach that file to a report when the VM fails
before the desktop.

To test installation in a VM, attach `-base-setup.iso` as its IDE CD-ROM and
give Setup a separate blank 4 GB virtual disk. Keep the BIOS,
memory and processor settings above. Boot from the CD and follow the Setup
steps, then boot from the installed disk with the ISO removed. Record the
hypervisor version and VM settings in your report.

## Games edition

Write `-games-disk.zip` like the raw Base image; the image is larger than
Base, so check that the destination is big enough. The twenty installed DOS
titles are under Programs > Games, with the shortcuts labelled
"Games edition". Inclusion of a title is not a compatibility guarantee:
please report how each one behaves on your hardware.

## What to test

Start with what you would do with the computer anyway. These areas need the
most reports:

- **Setup** on your disk controller and CD-ROM drive, and the first start
  from the installed disk.
- **3D.** CiukiOS checks the card's 3D driver at every start and uses software
  OpenGL when the driver does not start. Run an OpenGL game or a Direct3D
  program, name it in your report and collect the logs: they record whether
  the 3D driver started.
- **Sound and network**: a DOS game with sound, the NetSurf browser, a
  network drive, or an IPX or TCP/IP LAN game between two computers. Network
  cards without a CiukiOS driver can use their Windows NDIS 5 driver,
  installed with Have Disk; name the card and the driver file.
- **DOS games** in the Games edition, and **Windows programs** and their
  installers. Name the program and its version.
- **NTFS** volumes written by Windows. Back them up before CiukiOS writes to
  them.

Report every machine, including the ones where everything works.

## Run the self-test

Press **T** at the loader menu to run the self-test and save its report in
`C:\SYSTEM\LOGS\SELFTEST.LOG`. Log on when the logon screen appears; the
self-test continues on the desktop.

## Collect logs

When something goes wrong, collect the logs before you restart if you can.

1. Open **Start > Programs > Accessories > System Tools > Hardware Report**
   and click **Collect logs for CiukiOS...**. The same window opens from the
   Help menu of CiukiOS Help, and from the **Collect logs...** button of a
   program error or of a failed shut down.
2. Choose where to save (a USB stick, a floppy disk, another disk, or
   Documents). **Send to ciukios.com when connected** is checked by default;
   clear it to save only. You can enter an optional problem description in
   the window. Click **Save**.
3. The result is one file, **CIUKILOG.ZIP**. Its `MANIFEST.TXT` lists every
   part and what could not be collected. On a destination where CiukiOS
   cannot safely replace an earlier archive, it chooses `CIUKIL01.ZIP` or
   the next free name and shows that name in the window.

Before saving, CiukiOS removes user, computer and network names, user folders
and personal document names, IP and MAC addresses, e-mail addresses, web
addresses and anything typed. Program, module, symbol and shortcut names stay
in diagnostic records, including portable programs; personal accounts and
directories in their paths are removed. Only this open collection window can
send the already scrubbed ZIP, and only with the send box checked. Your optional
description is sent as typed; leave personal details out. After saving, a
computer with an Internet route sends it over verified HTTPS and shows the
server's report code or the failure reason. The saved file is kept in every
case. Nothing is sent at boot or queued for later. Reading the system logs
needs an administrator account.

### When CiukiOS does not start

- Start it in **Safe mode** (hold Ctrl or press F8 at startup, choose 3) and
  collect the logs there.
- Or start the computer from the **Setup CD**, open **Rescue** and click
  **Collect logs to USB**. Insert a writable FAT USB stick. This action reads
  the installed disk without writing to it and saves `CIUKILOG.ZIP` on the
  stick. Rescue shows a size estimate and progress; Cancel or Esc stops the
  collection. The Rescue window offers the same
  checked send box and optional description. If offline, it keeps the USB file
  and shows the configured report link.
- If the computer stops early during startup, choose **2. Logged (start with
  diagnostic logging)** in the Startup menu once, then start normally, in
  Safe mode or from the Setup CD, and collect the logs.

## Send the logs

Open the [Report a problem page][report-destination] on ciukios.com and
upload **CIUKILOG.ZIP** through its form, by hand, with a description of the problem.
The report page is linked above for use from another computer too.
The file can be up to 32 MB; the page answers with a report code. You can
use another computer with Internet access if the upload failed or the send
box was cleared. Automatic upload happens only from the open collection
window with that box checked. If an upload failed, include the failure
message. Include these details with your report:

- which download you used (the file name) and how you installed it;
- the computer: make and model or motherboard, processor, memory, video card,
  sound and network cards, disks;
- what you did, what you expected, what happened, and whether it happens
  again;
- photos of the screen if CiukiOS stopped with a message.

Please also report machines where everything works: a short "it works" with
the hardware list and `CIUKILOG.ZIP` is useful evidence too.

## Licences

CiukiOS is free software. Every download group includes the complete
corresponding source (`-sources.zip`, also in `\SOURCES` on the Setup CD) and
the licence notices (`-notices.zip`, also in `\LICENSES` on the Setup CD).

## Corresponding sources

The `sources.zip` supplied with each download group and the Setup CD's
`SOURCES` folder contain the corresponding sources. `CIUKIOS.TXZ` (CiukiOS
and vendored code) and `UNIDOS.TXZ` (unified CiukiDOS and its build inputs) are
tar.xz archives, compressed with XZ preset 9 extreme. Extract them with 7-Zip
on Windows, or `tar -xJf CIUKIOS.TXZ` / `tar -xJf UNIDOS.TXZ` on Linux/macOS.
Other source archives retain their original upstream formats and bytes.

<!-- Generated from apps/hwreport/report_destination.h; scripts/report_destination.py --update -->
[report-destination]: https://ciukios.com/report.html
