# ISO virtual-machine qualification (fx-isovm)

Prepared 2026-12-15. **Guest qualification is pending.** Host tests validate
configuration generation and runner controls; they do not prove installation.
Use the same canonical ISO in all machines. No download, image copy, rebuilt
variant, Guest Additions or VMware Tools is required by these configurations.
Updated 2026-12-23 (fx-vmpack): the QEMU column, its gate commands and the
release VM packages, which now select these same devices.

## Research and implementation decisions

The audit's B1 requires independent BIOS/hypervisor installation evidence. B2
requires a native SATA destination through publication and installed boot, and
distinguishes SATA disks from SATA optical media. The code at this checkout
assigns native controllers channels from 2 (`ata_bind_resources`, `ata.c`),
so AHCI port 0/unit 0 is disk 4. The new case pins that identity rather than
accepting any disk number. It needs the fx-isosata implementation to pass.

QEMU's [ICH9 source, pinned to 9.2.0](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/ide/ich.c)
defines a six-port PCI AHCI controller. Add `ich9-ahci` to the canonical i440fx
machine instead of changing the runner's pinned machine to q35. Its named
port 0 holds the disk and port 1 can hold the optical frontend. Explicit
frontends prevent an implicit IDE CD from hiding missing SATA optical support.
[QEMU boot order documentation](https://www.qemu.org/docs/master/system/bootindex.html)
distinguishes firmware boot order from individual devices' boot indices. These
cases use the existing runner's `order=d` then `order=c`, without mixing those
mechanisms; the lead must verify firmware actually boots the intended medium.

Native SATA ATAPI is currently skipped at `SATA_PACKET` in
`src/kernel/drivers/sata_native.c`. `storage_setup_finish` records
`[setup] media missing`; `setup_bootstrap` in `proc/supervisor.c` then displays
`Insert the CiukiOS Setup CD and restart`. Therefore the all-SATA case currently
requires those exact records and an unchanged blank disk. A passing result is
**expected refusal**, not successful optical installation. IDE CD plus SATA HDD
is the nearest installation configuration. When native ATAPI is implemented,
replace the refusal oracle with the full install/two-cold-boot oracle; do not
accept either outcome opportunistically.

Round 2 keeps the refusal separate from a writable installation. The case
declares `drain_policy: no-destination-publication`: Setup without bound media
never starts its writer (`storage_start_policy` in `ciuki/storage.h`), while
`disklease.c` logs every destination-publication attempt as `[disk] publish`.
The runner must observe none of those records, even failed attempts, rather
than wait for a writeback-drained record from a writer that never started.
It still verifies teardown and every logical byte of the blank disk.
The [QEMU QMP reference](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html)
describes `quit` as process termination; it cannot supply a missing guest
writeback record. Ordinary installation and persistence boots retain their
existing drain/shutdown policy.

Round 3 confines this exemption globally to `kind: setup-install`,
`variant: sata-cd` and the exact declared policy value. The runner validates
every loaded case, including prerequisites, before case selection or boot;
ordinary probes cannot declare `drain_policy`, even with a null or unknown
value. `Drain` also enforces this restriction when constructed directly.
This follows the QMP termination semantics above: an ordinary disk consumer
still needs its guest writeback/shutdown evidence before offline inspection.

Before accepting missing optical media, require the successful native bind
and IDENTIFY record emitted by `sata_native_bind`: `[ata2] transport=ahci
pci=8086:2922 port=0 unit=0 capacity=8388608 dma=... raid=plain`. This combined
record identifies both the ICH9 controller and its enumerated 4 GiB disk
(disk 4), and follows host configuration, IDENTIFY and transfer-mode selection.
Also require `[init] ata result=ready error=0` and the separate storage
enumeration record `[storage] kind=1 disk=4 part=0 mode=ro error=-22 writes=0
qualified=0 reason=disk_scan ...` from `core/init.c` and `fs/mount.c`.
`-22` is the expected missing MBR signature on the explicitly zero-filled
fixture (`partition_scan`), not an accepted transport or controller error.
Reject SATA controller/port errors, resource failures, quarantine and fixed
enumeration failures throughout the observation, including after the refusal.
Missing native evidence must fail, even if the refusal and zero disk match.

VMware's [Workstation User's Manual, Virtual Machine Specifications](https://www.manuallib.com/download/pdf1/WORKSTATION-6.0-USER-MANUAL.PDF)
describes the 440BX motherboard, IDE disks, IDE optical media, SVGA and virtual
sound hardware. It is an older vendor manual, not proof of a current Workstation
run. The template pins hardware version 10 and BIOS; record the actual installed
Workstation version and enumerated chipset in the evidence. The template pins
`chipset.motherboardLayout = "i440bx"`, following VMware's
[motherboard-layout guidance](https://knowledge.broadcom.com/external/article/396781/chipsetmotherboardlayout-is-automaticall.html).
Its [boot-order guidance](https://knowledge.broadcom.com/external/article/326326/changing-the-boot-order-of-a-virtual-mac.html)
defines `bios.bootOrder` and `bios.hddOrder`; the latter names `ide0:0`.
VMware's
[IDE slot guidance](https://knowledge.broadcom.com/external/article/344488)
explains why each populated channel has a master. The
[upstream libvirt VMX parser/formatter](https://raw.githubusercontent.com/libvirt/libvirt/master/src/vmx/vmx.c)
documents the VMX `ata-hardDisk`, `cdrom-image`, `e1000` and file serial
keys used here. VMware's [ES1371 explanation](https://community.broadcom.com/vmware-cloud-foundation/discussion/sound-breaking-really-bad-after-update-but-video-is-better)
includes a vendor employee's description of the emulated sound device. VMX
parsing by Workstation and audible playback remain lead checks.

The upstream VMX parser treats device `present` and `startConnected` values
as gates; Oracle separately documents `--audio-enabled` and `--audio-out`.
Round 2 host checks therefore parse the hardware table below and compare its
actual cells with generated VMX values and captured VBoxManage arguments,
including enablement, RAM and VRAM. Device models resolve to the PCI/codec
identities in `config/hardware-support.json`; descriptive words in research
paragraphs cannot satisfy those comparisons. Vendor VMX parser/startup and
live PCI enumeration remain guest qualification requirements.

Oracle's [virtual hardware guide](https://docs.oracle.com/en/virtualization/virtualbox/7.1/user/BasicConcepts.html)
describes VMSVGA as VMware SVGA emulation; the repository has `display.vmware.svga`
(15ad:0405), with partial 2D/GL support and an initial-mode constraint of at
least 800x600. Keep that device's features available and record actual provider
admission; software rendering is an allowed desktop result, not accelerated-GL
qualification. The [VBoxManage reference](https://docs.oracle.com/en/virtualization/virtualbox/7.1/user/vboxmanage.html)
specifies the chipset, BIOS, memory, graphics, network, audio, storage and serial
options used by the script. It targets VirtualBox 7.1's option spellings.

`config/hardware-support.json` supplies the implemented PIIX IDE, ES1371,
ICH AC'97, e1000 (8086:100e/100f) and VMware SVGA identities. The oldest
`docs/design/hardware-baseline.md` profile supplies the low-memory settings;
its historical F1 AHCI exclusion is not a statement about today's SATA driver.
No memory threshold, driver admission policy or kernel path is changed here.

## Exact hardware

| Setting | VMware Workstation BIOS | VirtualBox 7.1 BIOS | QEMU 9.2 published launcher |
|---|---|---|---|
| Chipset / virtual hardware | 440BX-compatible legacy PC, VM hardware 10 | PIIX3, ACPI on, IOAPIC off | i440FX/PIIX3 pc-i440fx-9.2, ACPI on |
| CPU / RAM | 1 virtual CPU, 512 MiB | 1 virtual CPU, 512 MiB | 1 virtual CPU (pentium3), 512 MiB |
| Firmware | BIOS (not EFI) | BIOS (not EFI) | BIOS (not EFI) |
| Disk | New sparse 4 GiB VMDK, PIIX4 IDE (8086:7111) primary master `ide0:0`, enabled | New dynamic 4096 MiB VDI, PIIX4 IDE (8086:7111) port 0/device 0, enabled | New 4 GiB qcow2, PIIX3 IDE (8086:7010) primary master index 0, enabled |
| CD | ISO, PIIX4 IDE (8086:7111) secondary master `ide1:0`, enabled and connected | ISO, PIIX4 IDE (8086:7111) port 1/device 0, enabled | ISO, PIIX3 IDE (8086:7010) secondary master index 2, enabled |
| NIC | e1000 (8086:100f), NAT, enabled and connected | Intel 82540EM e1000 (8086:100e), NAT, enabled and connected | e1000 82540EM (8086:100e), user-mode NAT, enabled and connected |
| Sound | ES1371 (1274:1371), enabled, host default output | ICH AC'97 (8086:2415) / STAC9700 (83847600), enabled, host default output | ICH AC'97 (8086:2415) / STAC9700 (83847600), enabled, host default output |
| Video | VMware SVGA (15ad:0405), 32 MiB VRAM, 3D enabled | VMSVGA (15ad:0405), 32 MiB VRAM, 3D enabled | Standard VGA (1234:1111), VBE through display.vesa, 16 MiB VRAM, no 3D |
| Input | PS/2 keyboard and mouse | PS/2 keyboard and mouse | PS/2 keyboard and mouse |
| Serial | COM1 file `serial.log` in VM directory | 16550A COM1 0x3f8 IRQ4, absolute `serial.log` in VM directory | 16550A COM1 0x3f8 IRQ4, file serial.log in the run directory |
| First boot order | CD, HDD | DVD, disk | CD, HDD |

Both creation helpers refuse an existing destination and create only a new
blank virtual disk. Neither starts a guest. VMware paths containing quotes,
backslashes, pipes or control characters are refused before disk creation;
spaces and shell metacharacters are passed as data. NAT requires the host's
hypervisor NAT service; failure is recorded, not silently switched to another
NIC. If SVGA admission fails, retain serial/video diagnostics and try the
normal VBE/software path, then Safe mode. If needed, a separate VirtualBox
VBoxVGA/3D-off run is a documented VBE alternative, not a replacement for the
named VMSVGA run. Keep sound and network tests even if those devices fail.

The QEMU column is the published `run-qemu.sh` launcher (`QEMU_OPTIONS` in
`scripts/release_stable.py`) with a new blank disk and the ISO: the
`qemu-cd-boot` and `qemu-cd-install` gates of `config/release-gates.json`
name it "the published VM configuration". It is not the automated runner
matrix below, whose `qemu-desktop-2002` profile uses the Athlon CPU model,
`-nic none` and no sound device; that install evidence does not qualify the
published QEMU NIC or sound. In [QEMU 9.2.0](https://github.com/qemu/qemu/tree/v9.2.0)
`AC97` is the 82801AA (8086:2415) and reports the codec ID 0x8384/0x7600
(`hw/audio/ac97.c`, `mixer_reset`), `e1000` is the 82540EM
(`hw/net/e1000.c`), the i440FX IDE function is the PIIX3 (8086:7010,
`hw/ide/piix.c`), `-vga std` has 16 MiB of video memory
(`hw/display/vga-pci.c`), and an empty CD-ROM is added on IDE index 2,
the secondary master, unless a drive takes it (`system/vl.c`,
`default_drive`). `-boot` options merge and the last `order` wins
(`qemu_boot_opts.merge_lists`, `util/qemu-option.c`, `qemu_opt_find`).

## Release VM packages (fx-vmpack)

Researched on 2026-12-23. The VM edition of a release
(`scripts/release_stable.py`: `-vm-qemu.zip`, `-vm-vmware.zip`,
`-vm-virtualbox.zip`, `-vm-appliance.ova`) holds the installed canonical
disk, not the ISO. Each ZIP selects the devices of its column above: every
row except Disk, CD, Serial and First boot order applies unchanged, and those
four rows are the documented post-install state of the same machines (VMware:
`ide1:0` disconnected and `bios.bootOrder = "hdd"`; VirtualBox: an empty
optical drive and `--boot1 disk`; QEMU: no `-cdrom`, so the default empty
CD-ROM). `tests/host/test_release_stable.py` (`VMPackageDevices`) derives
each cell below and in the table above from the generated VMX, VBoxManage
command lines and QEMU options and compares them with this document; the
same test rejects the former package devices.

| Setting | VMware ZIP | VirtualBox ZIP | QEMU ZIP |
|---|---|---|---|
| Disk | Packaged monolithicSparse VMDK `ciukios.vmdk`, PIIX4 IDE (8086:7111) primary master `ide0:0`, enabled | Packaged VDI `ciukios.vdi`, PIIX4 IDE (8086:7111) port 0/device 0, enabled | Packaged qcow2 `ciukios.qcow2`, PIIX3 IDE (8086:7010) primary master index 0, enabled |
| CD | Empty, PIIX4 IDE (8086:7111) secondary master `ide1:0`, present, not connected at power on | Empty, PIIX4 IDE (8086:7111) port 1/device 0, enabled | Empty default CD-ROM, PIIX3 IDE (8086:7010) secondary master index 2 |
| Serial | COM1 file `serial.log` in VM directory | 16550A COM1 0x3f8 IRQ4, absolute `serial.log` in the package folder | 16550A COM1 0x3f8 IRQ4, QEMU default backend |
| First boot order | HDD | disk | HDD |

The VMware VMX is rendered from `scripts/vm/ciukios-vmware.vmx.in`, the
qualified template, with only the keys of `VMX_PACKAGE` changed. An empty
host optical drive uses the `atapi-cdrom`/`auto detect` form that the
[libvirt v11.0.0 VMX parser and formatter](https://raw.githubusercontent.com/libvirt/libvirt/v11.0.0/src/vmx/vmx.c)
read and write. The former package set `rtc.diffFromUTC = "0"`; VMware's
[Timekeeping in VMware Virtual Machines](https://www.vmware.com/docs/vmware_timekeeping)
("Virtual CMOS RTC", page 7) states that this starts the CMOS clock in UTC,
while the default offset is the host's local time zone. The qualified
template does not set it, so the package now keeps the local-time CMOS clock
that the QEMU (`-rtc base=localtime`) and VirtualBox (`--rtc-use-utc off`)
packages use.

The VirtualBox scripts run the options of `scripts/vm/ciukios-virtualbox.sh`
in the [VBoxManage 7.1](https://github.com/VirtualBox/virtualbox/blob/v7.1.18/src/VBox/Frontends/VBoxManage/VBoxManageModifyVM.cpp)
spellings; `--audio-enabled` and `--audio-driver` do not exist in 7.0.0, so
the package needs 7.1 or later (7.2.4 accepts the same options). Besides the
four rows above, the package differs from the helper only in
`--audio-in off` (host capture stays off, VirtualBox's own default) and an
explicit `--rtc-use-utc off` (the "Other" type's default). VBoxManage makes a
relative medium path absolute (`openMedium`, `VBoxManageDisk.cpp`) but not a
serial file path, so the scripts pass `"$PWD/serial.log"` and
`"%~dp0serial.log"`.

Drivers in this tree for the devices that were and are packaged:

| Device | Identity | CiukiOS driver | Packaged |
|---|---|---|---|
| Intel 82540EM / 82545EM | 8086:100e / 8086:100f | `e1000` (`src/kernel/drivers/net_e1000.c`, `e1_match`) | VirtualBox and QEMU 82540EM; VMware 82545EM |
| AMD PCnet-FAST III Am79C973 | 1022:2000 | `pcnet` (`net_pcnet.c`, `pc_match`) | no longer (former VirtualBox package) |
| ICH AC'97 with STAC9700 or AD1980 | 8086:2415, codecs 83847600 / 41445370 | `ac97` (`ac97.c`, `supported`; `ac97_codec.c`) | VirtualBox and QEMU, STAC9700 |
| Ensoniq ES1371 | 1274:1371 | `es137x` (Linux v6.12 `ens1371.c`) | VMware |
| VMware SVGA II (VMware SVGA, VirtualBox VMSVGA) | 15ad:0405 | `vmwaresvga` (`video/vmwaresvga/driver.c`, partial 2D/GL; 800x600 or larger initial mode) | VMware and VirtualBox |
| VirtualBox VBoxVGA, QEMU standard VGA | 80ee:beef, 1234:1111 | none; VBE linear framebuffer (`display.vesa`) | QEMU only |

So the former VirtualBox devices (VBoxVGA, PCnet, AD1980) were drivable, but
VBoxVGA reaches only the VESA path and none of the three was the qualified
machine; the qualified VMSVGA has a native driver. No qualified device is
replaced by a better-supported one here. QEMU's standard VGA remains VESA-only
because the published launcher and the runner both use it.

### OVA descriptor and VirtualBox's importer

The OVA keeps the restricted DSP0243 1.0.0 descriptor of
`docs/release-process.md`, which cannot carry VMX keys or VirtualBox's
`vbox:Machine` extension. It declares one CPU, 512 MiB, two PIIX4 IDE
controllers (Address 0 and 1, one per channel), the disk on the primary
master, an empty CD on the secondary master, E1000 on NAT, a sound card with
subtype `ensoniq1371`, a display, and `VirtualSystemType` `vmx-10`.
[DSP0243 1.0.0](https://www.dmtf.org/sites/default/files/standards/documents/DSP0243_1.0.0.pdf)
section 8.2 makes `ovf:required` default to TRUE and requires an importer to
fail an Item it does not know; the CD, sound and display Items are therefore
`ovf:required="false"`. VirtualBox's own export
(`ApplianceImplExport.cpp`) writes `ensoniq1371`, "what OVFTool writes and
VMware supports". VirtualBox 7.1.18 generic import (no `vbox:Machine`),
checked in the official sources
([`ApplianceImplImport.cpp`](https://github.com/VirtualBox/virtualbox/blob/v7.1.18/src/VBox/Main/src-server/ApplianceImplImport.cpp),
[`ovfreader.cpp`](https://github.com/VirtualBox/virtualbox/blob/v7.1.18/src/VBox/Main/xml/ovfreader.cpp),
`AudioAdapterImpl.cpp`, `MachineImpl.cpp`, `Global.cpp`, `xml/Settings.cpp`)
and unchanged in 7.2.4:

| OVF Item | VirtualBox 7.1 result | Qualified VirtualBox setting |
|---|---|---|
| CPU, RAM, OS type 1 | 1 CPU, 512 MiB, type Other: PIIX3, BIOS, IOAPIC off, ACPI on, local RTC (`Machine::init` platform/firmware defaults, `Global.cpp`) | same |
| IDE Address 0/1, PIIX4 | one PIIX4 controller "IDE" (`i_importMachineGeneric`) | same |
| Disk, AddressOnParent 0 of Address 0 | port 0/device 0 (`i_convertDiskAttachmentValues`) | same |
| CD (`ovf:required="false"`) | listed, but the generic path attaches no optical drive | empty drive, port 1/device 0 |
| E1000, NAT | Intel PRO/1000 MT Server 82545EM (8086:100f): `E1000` maps to it unless `VirtualSystemType` contains "virtualbox" (`interpret`); NAT attachment | 82540EM (8086:100e) |
| Sound `ensoniq1371` | AC'97 always ("Set the AC97 always for the simple OVF case"), codec STAC9700 (settings default, unchanged by `setAudioController` for AC'97), enabled, output **off** (`AudioAdapter::init`), input off | output on |
| Display (ResourceType 24) | ignored; an unmarked Item would fail the import ("Unknown resource type") in `ovfreader.cpp`; VBoxVGA (settings default) with the Other type's 4 MiB (`RecommendedVRAM`), 3D off | VMSVGA, 32 MiB, 3D on |
| (none) | no serial port | COM1 file |

The OVA therefore imports into VirtualBox with a supported but unqualified
NIC (the e1000 driver matches 8086:100f, the VMware identity), VBoxVGA and no
audio output. The VirtualBox ZIP is the explicit route; an OVA import needs
the VMSVGA/32 MiB/3D, 82540EM, audio output, optical drive and COM1 changes,
which the release notes list. VMware imports of the OVA are lead checks; the
descriptor cannot pin the 440BX layout, SVGA memory, 3D, serial file or boot
order, which `ciukios.vmx` in the VMware ZIP pins.

## QEMU matrix and commands for the lead

| Case | Runtime hardware | Required result |
|---|---|---|
| `setup-install-ahci` | qemu-desktop-2002, ICH9 AHCI disk on port 0, IDE CD | Install to disk 4, two cold boots from that SATA disk, profile/settings persistence |
| `setup-install-sata-cd` | Same, CD on AHCI port 1 | Successful native ICH9 AHCI bind/IDENTIFY of disk 4, no initialization failure or destination publication, exact media-missing/refusal records, blank disk unchanged; limitation only |
| `setup-install-lowmem` | qemu-desktop-1998: Pentium II, 128 MiB, Cirrus, PIIX IDE | Install, first boot and second cold persistence boot; desktop in VESA/Cirrus mode |

The installing cases (`ahci`, `lowmem`) each have one 5,400-second wall-clock
budget shared by installation, both cold boots and offline checks. The SATA-CD
refusal retains its 900-second shared budget. Resource teardown may extend
these by the runner's bounded cleanup grace; expiry still fails the case.

Budget evidence (2026-12-16, lead's isobuild10 run, ISO SHA-256 prefix
`a2a4919fa8bfe343`): `f9-setup-install` passed all three cases. Its default
installation boot took 2,379 seconds to copy 391,944,270 bytes within the
existing 7,200-second install-suite limit. The matrix AHCI case expired at
899 seconds while normally copying phase 3, at 319,850,486 bytes (82%).
The new matrix allowance is `ceil((2379 * 1.5 + 1800) / 100) * 100 = 5400`
seconds: a 50% installation margin plus 1,800 seconds reserved for the two
cold boots and offline checks, rounded up to 100 seconds. The boot/check
allowance and margin are planning allowances, not measured low-memory boot
times; complete AHCI and low-memory qualification remains pending. The limit
stays below 7,200 seconds and is never reset between launches.
[QEMU's accelerator documentation](https://www.qemu.org/docs/master/system/introduction.html#virtualisation-accelerators)
identifies TCG as CPU emulation; the timing basis here is the lead's actual
TCG run, not a hardware-virtualization estimate. `setup_install.run_case` uses
one host monotonic deadline for matrix launches and offline checks; validation
now admits the measured budget only for the two installing matrix variants.
These are real normal boots: the existing install runner deliberately sends
**no fw_cfg test selector**. Adding one would select a probe rather than the
interactive Setup/account/wizard paths under qualification. All selection is
host-side runtime configuration; no build flags or kernel variants are used.
Writable installation disks are disposable qcow2 files under `build/test-runs/`;
no raw image is copied. The canonical disk/ISO are immutable inputs.

Run sequentially on the lead host, after host tests and a canonical build:

```bash
sha256sum build/f0/ciukios.img build/f0/ciukios-setup.iso
python3 scripts/test/run.py --suite f9-setup-matrix --case setup-install-ahci
python3 scripts/test/run.py --suite f9-setup-matrix --case setup-install-sata-cd
python3 scripts/test/run.py --suite f9-setup-matrix --case setup-install-lowmem
```

The canonical runner owns its memory-capped scope, lock, preflight and teardown.
It also runs the smoke prerequisite. Do not start another guest during a case.
Keep `build/test-runs/f9-setup-matrix/<run-id>/result.json` and each
`boot-N/{result.json,serial.log}` plus screenshots listed by `result.json`.
The exact command and scope arguments are in each boot's `qemu` record.
Passing runs remove their qcow2 disks.

## VMware and VirtualBox commands for the lead

Use new directories on disk, not a RAM-backed temporary directory:

```bash
python3 scripts/vm/ciukios-vmware.py build/f0/ciukios-setup.iso build/vm-qualification/vmware
vmrun -T ws start "$PWD/build/vm-qualification/vmware/ciukios.vmx" gui
bash scripts/vm/ciukios-virtualbox.sh build/f0/ciukios-setup.iso CiukiOS-ISO "$PWD/build/vm-qualification/virtualbox"
VBoxManage startvm CiukiOS-ISO --type gui
```

Run the hypervisors sequentially and monitor host memory; these manual commands
are lead-only. For VMware, shut down, disconnect `ide1:0` in the UI (or set
`ide1:0.startConnected = "FALSE"` while powered off), set `bios.bootOrder` to
`hdd`, then cold start. For VirtualBox, after power off:

```bash
VBoxManage storageattach CiukiOS-ISO --storagectl IDE --port 1 --device 0 --type dvddrive --medium emptydrive
VBoxManage modifyvm CiukiOS-ISO --boot1 disk --boot2 none
VBoxManage startvm CiukiOS-ISO --type gui
```

For `qemu-cd-boot` and `qemu-cd-install`, generate the published launcher
beside a new blank 4 GiB disk and run it in the memory-capped scope. The
launcher changes to its own directory and appends these arguments to the
packaged options: the ISO on IDE index 2, the boot order CD then hard disk
(the last `-boot order` wins) and COM1 to `serial.log` there.

```bash
mkdir build/vm-qualification/qemu
python3 -c "import sys; sys.path.insert(0, 'scripts'); import release_stable as r; open('build/vm-qualification/qemu/run-qemu.sh', 'w').write(r.qemu_launchers()[0])"
qemu-img create -f qcow2 build/vm-qualification/qemu/ciukios.qcow2 4G
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- sh build/vm-qualification/qemu/run-qemu.sh -cdrom "$PWD/build/f0/ciukios-setup.iso" -boot order=dc -serial file:serial.log
```

For each installed cold boot omit `-cdrom` and `-boot order=dc` (the launcher's
`-boot c` and default empty CD-ROM remain) and archive `serial.log` first.
Record the accelerator the launcher selected (KVM, or TCG after its retry).

Observe and retain screenshots/serial for: Setup Welcome with working keyboard
and mouse; hardware inventory and selected blank target; default components,
both fixture passwords, completed copy/verify/configuration/publication; CD
disconnected; first HDD boot with account provisioning, authenticated user and
Finish wizard; usable desktop; create a file and personal setting; orderly
shutdown and second **cold** boot with those bytes/settings unchanged and no
repeated wizard. Play a known local WAV and record audible output and device;
record NIC enumeration, link, DHCP address/gateway/DNS and successful access to
a lead-controlled endpoint. Missing sound/NIC is a failed functional item with
its diagnostic, even when installation reaches desktop. No network download is
needed to create either machine.

COM1 goes to each VM's `serial.log`. Between powered-off boots archive it as
`install-serial.log`, `firstboot-serial.log`, `persisted-serial.log` before the
next start, since hypervisors may truncate it. Retain `vmware.log` or
`Logs/VBox.log`, generated VMX or `VBoxManage showvminfo CiukiOS-ISO
--machinereadable`, hypervisor version, BIOS identity, controller PCI IDs, video
mode/provider, input backend, exact boot order and test durations. Record
SHA-256 of both canonical image and ISO before/after, generated configuration,
and the final installed VMDK/VDI while powered off (container hash, not a claim
about raw logical bytes). Bind all artifacts to those hashes. Record each item
as PASS/FAIL/NOT RUN and include error text; do not turn Welcome-only or expected
SATA optical refusal into a completed-installation claim. Physical early/late
baseline BIOS qualification remains a separate B1 requirement.
