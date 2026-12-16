# ISO virtual-machine qualification (fx-isovm)

Prepared 2026-12-15. **Guest qualification is pending.** Host tests validate
configuration generation and runner controls; they do not prove installation.
Use the same canonical ISO in all machines. No download, image copy, rebuilt
variant, Guest Additions or VMware Tools is required by these configurations.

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

| Setting | VMware Workstation BIOS | VirtualBox 7.1 BIOS |
|---|---|---|
| Chipset / virtual hardware | 440BX-compatible legacy PC, VM hardware 10 | PIIX3, ACPI on, IOAPIC off |
| CPU / RAM | 1 virtual CPU, 512 MiB | 1 virtual CPU, 512 MiB |
| Firmware | BIOS (not EFI) | BIOS (not EFI) |
| Disk | New sparse 4 GiB VMDK, PIIX4 IDE (8086:7111) primary master `ide0:0`, enabled | New dynamic 4096 MiB VDI, PIIX4 IDE (8086:7111) port 0/device 0, enabled |
| CD | ISO, PIIX4 IDE (8086:7111) secondary master `ide1:0`, enabled and connected | ISO, PIIX4 IDE (8086:7111) port 1/device 0, enabled |
| NIC | e1000 (8086:100f), NAT, enabled and connected | Intel 82540EM e1000 (8086:100e), NAT, enabled and connected |
| Sound | ES1371 (1274:1371), enabled, host default output | ICH AC'97 (8086:2415) / STAC9700 (83847600), enabled, host default output |
| Video | VMware SVGA (15ad:0405), 32 MiB VRAM, 3D enabled | VMSVGA (15ad:0405), 32 MiB VRAM, 3D enabled |
| Input | PS/2 keyboard and mouse | PS/2 keyboard and mouse |
| Serial | COM1 file `serial.log` in VM directory | 16550A COM1 0x3f8 IRQ4, absolute `serial.log` in VM directory |
| First boot order | CD, HDD | DVD, disk |

Both creation helpers refuse an existing destination and create only a new
blank virtual disk. Neither starts a guest. VMware paths containing quotes,
backslashes, pipes or control characters are refused before disk creation;
spaces and shell metacharacters are passed as data. NAT requires the host's
hypervisor NAT service; failure is recorded, not silently switched to another
NIC. If SVGA admission fails, retain serial/video diagnostics and try the
normal VBE/software path, then Safe mode. If needed, a separate VirtualBox
VBoxVGA/3D-off run is a documented VBE alternative, not a replacement for the
named VMSVGA run. Keep sound and network tests even if those devices fail.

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
