# FreeDOS 1.3 reference packages (conformance battery f3-48/f3-51)

Official FreeDOS 1.3 release material, used only as the conformance reference
guest of the DOS battery (`tests/suites/f3-dos-conformance.json`); CiukiDOS
stays the DOS of CiukiOS (dev diary 2026-10-19-06). Nothing here is compiled
from master sources.

| Role | Archive (not tracked; re-download) | Member | Version | SHA-256 of the member |
| --- | --- | --- | --- | --- |
| kernel | `kernel.zip` from `repositories/1.3/base/` | `BIN/KERNL386.SYS` | 2043 | `932c0c155701eddb7b902f7269a1b2ce31f5c82a6dc195172f2336d18a74e1fb` |
| shell | `freecom.zip` from `repositories/1.3/base/` | `BIN/COMMAND.COM` | 0.85a | `93ed257d3aa2454821aa305b731544550dcccff898865b590deb972c47b48610` |
| share | `share.zip` from `repositories/1.3/base/` | `BIN/SHARE.COM` | 08/2006a | `b51a1af2188d41096e7983b2eef7a7bff8ef9fccffbbb3db93d4e49eb10b6e55` |
| boot | `FD13-FloppyEdition.zip` from `distributions/1.3/official/` | `144m/x86BOOT.img`, sector 0 | 1.3 | see `UPSTREAM.json` |

`UPSTREAM.json` pins every archive, member and licence text by SHA-256;
`scripts/dos_conformance.py` refuses anything that does not match. The zip
archives are ignored by git: stage them from the URLs in `UPSTREAM.json`
(`https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/`), verify the
`package_sha256` values, and keep them in this directory. Licences: GNU GPL
(kernel `DOC/KERNEL/COPYING`, FreeCOM `BIN/FREECOM/LICENSE.TXT`, SHARE's
copying policy in `APPINFO/SHARE.LSM`); the reference image carries them as
`/D48/*.LIC`. Provisioned by the lead on 2026-10-19 from the ibiblio mirror.

Amendment 1 continuation: the floppy sector above is a **FAT12** loader. Its
executable code cannot boot the private FAT16 disk by changing BPB fields.
The installed reference uses the exact FAT16 template embedded in the same
official package's `BIN/SYS.COM`, without rebuilding a FreeDOS component.
`boot16.bin` is that 512-byte template (SHA-256
`39586cd0f55f7732791a990770163d4af9827623e418203921d6f23819b94cb5`).
`UPSTREAM.json::boot_fat16` records the package, compressed SYS member and
extraction stop/address. `tests/host/dos/reference_boot_test.c` reproduces
these bytes with the existing host CPU emulator, stopping at the unpacker's
first INT21, before SYS's installation logic or any DOS/block services run.
The original floppy pin is retained as provenance, not used as a FAT16 VBR.

The template is GPL-2.0-or-later, copyright Svante Frey (1997) and the FreeDOS
contributors. `COPYING` is the exact kernel package license. Corresponding
source is `SOURCE/KERNEL/SOURCES.ZIP::boot/boot.asm` in the pinned official
`kernel.zip` at the URL above; `sys/sys.c::put_boot` selects the FAT16 template.
The canonical builder changes only its OEM/BPB/volume-label fields, and wraps
it in a deterministic MBR with one partition at LBA 63. The kernel, shell and
SHARE binaries retain the original pinned hashes. Actual boot qualification
remains lead-owned.


The runtime-created CiukiOS Startup Disk also uses `boot12.bin`: the exact
512-byte FAT12 sector identified by `UPSTREAM.json::boot` (SHA-256
`f8c60bba305fb128a51dd56ed33ab214bf0afabbee0b12e5cbfb98d3c4f6267d`).
This is the release sector, extracted without code changes. The applet changes
only OEM/BPB/volume metadata for the detected diskette geometry. Its kernel and
shell are extracted from the same qualified unified CiukiDOS payload as the
canonical image. GPL, FreeCOM and SUPPL notices are copied onto the disk.
This does not build or revive the historical CiukiOS floppy profile.


The `rescue/` packages are unmodified FreeDOS 1.3 FDISK, FORMAT and CHKDSK
packages extracted from the official FD13-LiteUSB distribution. Each keeps
its embedded corresponding sources and license notices. `rescue/sys.com`
is BIN/SYS.COM from the same pinned kernel-2043 package; its corresponding
source is `third_party/freedos/unified/kernel-2043-sources.zip`.
`RESCUE-TOOLS.json` pins the full archives and installed members.

`rescue/shsucdx.zip` is the unmodified FreeDOS 1.3 SHSUCDX 3.08a package
(CD-ROM redirector by Jason Hood, derived from John H. McCoy's 1.4b;
freeware, sources in `SOURCE/SHSUCDX/SOURCES.ZIP`), taken from
`packages/base/shsucdx.zip` of the official `FD13-LiteUSB.zip` (SHA-256
`64a934585087ccd91a18c55e20ee01f5f6762be712eeaa5f456be543778f9f7e`, as in the
distribution's `verify.txt`); its own SHA-256
`286350b8dc87f1e6f68bb76ac41a1d1f9accb79bd49590261eca0eb12fb06884` matches the
`SHA:` field of the repository record `packages/pkg-info/shsucdx.lsm` on the
same image. `RESCUE.json` pins it and the XCDROM 2.2 archive
(`third_party/xcdrom-2.2`) for the Startup Disk CD menu entry; nothing from
the private `third_party/drivers` collection is used (fx-relaudit round 2,
lead decision 1, 2026-12-19). The previous SHSUCDX 3.02 binary came from that
private collection.
The canonical payload recipe extracts only the required runtime files and
assembles TOOLS.TXT from the original GPL notices; the unified DOS source
bundle retains every original package/source. These utilities are separate
from the approved unified CiukiDOS boot kernel and do not replace it.

CHKDSK supports FAT12/16 and explicitly refuses FAT32. FDISK/FORMAT/SYS and
shell/CD access are not represented as a standalone FAT32 consistency checker.
The runtime disk's help states that limitation. The complete payload needs
at least 720 KiB; a 360 KiB medium returns ENOSPC before any target write.
Primary command documentation:
[FDISK](https://help.fdos.org/en/hhstndrd/base/fdisk.htm),
[FORMAT](https://help.fdos.org/en/hhstndrd/base/format.htm),
[SYS](https://help.fdos.org/en/hhstndrd/base/sys.htm),
[CHKDSK](https://help.fdos.org/en/hhstndrd/base/chkdsk.htm),
[DOSFSCK](https://help.fdos.org/en/hhstndrd/base/dosfsck.htm).
