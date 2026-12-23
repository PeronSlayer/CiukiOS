# fx-relbeta: beta distribution readiness for testers

Directive: [`docs/directives/fx-relbeta.md`](../directives/fx-relbeta.md) (owner
decisions 2026-11-25: the 1.0 beta goes to testers who install it on their own
1998–2004 PCs and send the logs of the Collect logs tool, lane fx-testerlogs).
Worktree `wt/relbeta`, base `f9b6527e9`. Host evidence only: no QEMU, no image or
CD build, nothing published; `config/release-policy.json` stays suspended.
Exact commands and exit codes: `build/codex/fx-relbeta-report.md`.

The earlier packaging record of this directive name (Games edition builder,
2026-11) is kept unchanged at the end of this file.

## Research

| Source | What it establishes | Decision |
| --- | --- | --- |
| GNU GPL version 2, section 3 (<https://www.gnu.org/licenses/old-licenses/gpl-2.0.txt>, fetched 2026-11-25) | "complete source code means all the source code for all modules it contains, plus any associated interface definition files, plus the scripts used to control compilation and installation"; 3(a) accompany the object code with it "on a medium customarily used for software interchange"; the system-component exception does not apply when "that component itself accompanies the executable" | CiukiOS is GPL-2.0 (`LICENSE`), so a shipped binary's corresponding source includes every import compiled into it whatever the import's own licence (MIT DDX drivers, Mesa, libdrm, newlib, FreeType, lwIP...). The Setup CD's `\SOURCES` (reused by every group's `sources.zip`) must carry them. |
| GNU LGPL version 2.1, section 6 (<https://www.gnu.org/licenses/old-licenses/lgpl-2.1.txt>) | a work combined with the Library must accompany it with the complete machine-readable source of the Library and allow modification and relinking | The Wine 9.0 Direct3D lane (wined3d, d3d8, d3d9, ddraw) needs its release archive beside Wine 10.0 (`WINE90.TXZ`), not only the vendored subset. |
| GNU GPL version 3, section 6 (<https://www.gnu.org/licenses/gpl-3.0.txt>) | object code is conveyed together with the machine-readable Corresponding Source | GNU parted 3.6's FAT resizer (GPL-3.0-or-later, in `VMM.ELF`) is carried in `CIUKIOS.ZIP` and its NOTICE and GPL-3 text are installed. Compatibility with GPL-2.0-only code stays the owner's recorded decision ([video-driver-families.md](../design/video-driver-families.md), "integra tutte le licenze"); the dry run reports the row, it does not decide it. |
| MIT/X11 terms as vendored (for example `third_party/xorg-server-headers/COPYING`, `third_party/libdrm-nouveau/NOTICE.txt`) | "The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software" | Every shipped MIT import has its notice installed byte for byte; missing ones (libdrm-nouveau, libtxc_dxtn, exfatprogs, parted-fatresize, vsbhda) are added to the image builder. |
| Windows 98 Resource Kit, chapter 2 "Preparing to Run Setup", Table 2.3 "Hardware requirements" (local read-only `build/rskt/wrkc02_3.htm`) | Setup documentation states a minimum and a recommended value per component (disk, processor, memory, monitor, drive) and the optional hardware separately (Table 2.4) | The tester guide's "Minimum hardware" table follows that form with the CiukiOS baseline of [hardware-baseline.md](../design/hardware-baseline.md) and Setup's 128 MB memory gate (`SETUP_MIN_USABLE_KIB`, `setup_mode.h`). The copyrighted text is not redistributed. |
| Windows 98 Resource Kit, chapter 27 "Troubleshooting Tools" (`build/rskt/wrkc27_2.htm`, as cited by [fx-testerlogs](fx-testerlogs.md) on its branch) | Windows Report Tool gathers system information for a support provider | The tester guide's send step uses the fx-testerlogs collector and its `CIUKILOG.ZIP`; nothing is uploaded automatically. The manual form destination is specified by [fx-reportdest](fx-reportdest.md). |
| [cd-setup-plan.md](../design/cd-setup-plan.md) sections 8 and 12 (f9-06 list) | Setup is interactive unless an answer file is present; an answer file cannot carry the passwords yet (`SETUPINF.TXT` sample: Setup stops with `missing_answer key=UserPassword`); acceptance 1–3 are a CD boot with a blank disk 0, installation, cold boot of the destination and First boot on the desktop profiles | The lead's checklist below drives Setup interactively on the four profiles and records the existing serial markers. |
| [release-process.md](../release-process.md) research (QEMU `qemu-img`, DMTF OVF, GitHub CLI) | VM conversions, launchers and OVA rules | Unchanged; the candidate dry run reuses them and can run the conversions (`--with-conversions`). |

## Edition matrix of the 1.0 beta

All artifacts come from one clean source commit: the canonical Base disk and
Setup CD of `make build-full`, the Games variant of `scripts/build_games_edition.py`.
Prefix `ciukios-<version>-<group>-`; every group also has `sources.zip`,
`notices.zip`, `NOTES.md`, `TESTERS.md` and `SHA256SUMS`.

| Artifact | Group | Content | Tester route | Dry-run check | Lead QEMU check |
| --- | --- | --- | --- | --- | --- |
| `setup.iso` | base | Setup CD (El Torito hard-disk emulation, not hybrid USB), `\SOURCES`, `\LICENSES`, sample answer file | Burn, boot, install on a blank or erasable disk | ISO = cd-manifest, boot image = disk payloads, every source archive pin, notices, private data | C1–C3 on all four profiles |
| `disk.zip` | base | `ciukios.img` (512 MiB FAT32, 128 MiB managed DOS C:) + README | Rufus DD, balenaEtcher or dd to a whole disk | Image hash = manifest, FAT payloads = manifest, nested DOS image, private data | R1 (first boot, Collect logs) |
| `disk.zip` | games | Games variant (Base + twenty pinned shareware/demo installations, 256 MiB managed C:) | As Base; larger destination | Games/Base binding, catalogue pins, twenty title notices, no base payload changed, private data | R1 with the Games image |
| `qemu.zip` | vm | qcow2 of Base + `run-qemu.sh/.cmd` | Launcher | Conversion commands; with `--with-conversions` qcow2 = Base sector for sector | V1 (launcher boot) |
| `virtualbox.zip`, `appliance.ova` | vm | VDI + create-vm scripts; OVF 1.0 appliance | VBoxManage script or OVA import | Conversions, OVF descriptor rules (existing host tests) | Not available on the lead host: tester/owner runtime report |
| `vmware.zip` | vm | monolithicSparse VMDK + VMX | Open the VMX | Conversions | Not available on the lead host |

Base and Games carry only redistributable content: the existing audits refuse
registered game data, unpinned game members, private roots and private
payloads (`docs/design/private-payloads.md`); Games adds the original terms of
all twenty titles. VM packages are Base only (existing owner-approved scheme);
a Games VM package is not produced (decision item below).

## What the dry run now checks (scripts/release_stable.py)

`python3 scripts/release_stable.py --version 1.0.0-beta.1 --dry-run
--manifest-out build/codex/relbeta-manifest.json [--with-conversions]`

- **Candidate mode.** Without the two `--approved-*` hashes nothing is read from
  the policy's approval fields; the candidate hashes are the build manifests'
  own, and every binding between the Base disk, CD, Games disk, versions and
  source commit still holds. Publication without approval is refused; the
  approved mode is unchanged. Passing only one hash is a usage error.
- **Artifact manifest.** One row per artifact of the three groups: final
  SHA-256 and size of copied files (ISO, manifests, `TESTERS.md`), the members
  of each ZIP/OVA with their fixed hashes (disk image, generated launchers and
  READMEs, every `\SOURCES` archive and notice), the converted VM disks when
  `--with-conversions` ran, and the tester-guide section that installs it.
  Containers and `SHA256SUMS` are written only at packaging.
- **Corresponding source** (`config/release-sources.json`, read at the built
  commit). Every tracked `third_party/` directory and every local
  `build/downloads/` entry must be classified (`binary`, `data`, `no`,
  `reference`, with a reason when not shipped). A `binary` import needs a
  verified `\SOURCES` archive: `CIUKIOS.ZIP` through a `source_tree` include of
  `config/cd-components.json`, or the exact pinned archive of the CD catalogue
  (pin file and key equal). The named imports: **Linux v6.1.100** agpgart,
  DRI1 DRM and savage DRM, and the **X.Org** DDX drivers (mach64, s3virge,
  savage, tdfx, vesa) and xorg-server 1.7.7 headers are `binary` in
  `CIUKIOS.ZIP`; **Mesa 21.3.9** is `no` today because `sdk/gallium/build.py`
  builds only the host oracle profile and no image payload links it (flip the
  row when an i686 profile ships; the dry run then requires its source and
  `NOTICE.txt`).
- **Notices.** Each shipped row's notice files must be installed byte for byte
  (Base disk, Games disk or the CD `\LICENSES`), or the named installed paths
  must exist.
- **Private data.** Besides the existing guards, the bytes of every installed
  file (disk, nested DOS image, Games disk, ISO except `\SOURCES`) are scanned
  for private keys (PEM `PRIVATE KEY`, PuTTY key files, key file names), the
  owner's logs (BOOT*.LOG, SELFTEST.LOG, CRASHn.TXT, CIUKILOG.ZIP, ... unless
  blank) and build-host home paths (`/home/<name>/`). Pinned shareware members
  and inventory-allowed hashes are exempt. The inventory adds `build/rskt`
  (Resource Kit extract), the Win32 workloads and the web-site snapshots to the
  private roots whose content must not appear on any medium.
- **Tester guide** ([beta-testers.md](../beta-testers.md), shipped as
  `TESTERS.md` in each group): sections for minimum hardware, Setup CD, raw
  disk, virtual machines, Games edition, Collect logs and sending; every
  installable artifact suffix; the baseline terms; `CIUKILOG.ZIP` and "Collect
  logs for CiukiOS"; the manual form destination and no unresolved placeholder or
  e-mail address; no specific PC model name.
- Findings are listed together after the manifest is printed and refuse the run.

Source-set changes made so the check can pass on the next canonical build:
`config/cd-components.json` adds 30 vendored import directories to
`CIUKIOS.ZIP` (measured 13,759,007 bytes compressed, 2,715 files) and eleven
pinned archives to `\SOURCES` (`WINE90.TXZ`, `NEWLIB.TGZ`, `LUA548.TGZ`,
`FTYPE.TXZ`, `DROPBEAR.TBZ`, `LWIP221.ZIP`, `ZLIB131.TGZ`, `LIBPNG.TXZ`,
`LIBJPEG.TGZ`, `EXPAT290.TXZ`, `LIBWEBP.TGZ`: 59,501,567 bytes, every pin
verified against this workstation's downloads). The image builder installs the
notices of exfatprogs, parted-fatresize, libdrm-nouveau, libtxc_dxtn (new
`third_party/libtxc_dxtn/NOTICE.txt`, the header's original block) and the
vsbhda DBOPL GPL-2 text.

Probe on real bytes (read-only, the main checkout's 2026-10-29 image, too old
and dirty for a dry run): the new private-data scan read all 2,088 files of the
Base disk and its nested DOS image and reported one finding,
`System/sdk/lib/libtcc1.a` (TCC compiles libtcc1 with absolute source paths,
so the object file names carry the build host's home directory). The same
build's `build-manifest.json`, published in the Base and Games groups, holds 49
absolute paths under the build host's home directory.

## Lead checklist: QEMU checks per artifact

Rules: AGENTS.md QEMU rules apply (owner decisions 2026-10-19/2026-10-20/2026-10-27):
one QEMU at a time under the scope below, check free memory first, overlays and
fixtures under `build/test-runs/`, deleted after a pass, no RAM dumps. Every
result is evidence only for the image and ISO SHA-256 it ran on. Collect logs
needs fx-testerlogs merged into the build.

Common preparation, once per candidate build:

```bash
free -m; pgrep -a qemu-system || true
IMG=build/f0/ciukios.img; ISO=build/f0/ciukios-setup.iso; GAMES=build/games-edition/ciukios.img
sha256sum "$IMG" "$ISO" "$GAMES" /usr/share/qemu/bios-256k.bin
nice -n 19 python3 scripts/release_stable.py --version 1.0.0-beta.1 --dry-run \
  --manifest-out build/codex/relbeta-manifest.json          # exit 0 required before QEMU
QEMU_SCOPE="systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 --"
```

Profiles (from `tests/profiles/*.json`; machine `pc-i440fx-9.2`, TCG, one CPU,
PIIX IDE, i8042, `-icount shift=1,sleep=on`, `-d nochain` as the runner sets):

| Profile | CPU | RAM | VGA | Extra |
| --- | --- | --- | --- | --- |
| qemu-desktop-1998 | pentium2 | 128 | cirrus | — |
| qemu-desktop-2002 | athlon | 512 | std | — |
| qemu-e500 | pentium3 | 256 | std | the platform override travels only in a test request, so a normal boot runs without it (runner refusal "normal boot has no fw_cfg request") |
| qemu-t23 | pentium3 | 512 | std | `-audiodev none,id=silent -device AC97,audiodev=silent` |

Per profile (example values for qemu-desktop-1998; replace P, CPU, RAM, VGA, EXTRA):

```bash
P=qemu-desktop-1998 CPU=pentium2 RAM=128 VGA=cirrus EXTRA=""
R=build/test-runs/relbeta-$P; rm -rf "$R"; mkdir -p "$R"
BASE=(-machine pc-i440fx-9.2 -accel tcg -cpu $CPU -m $RAM -smp 1 -vga $VGA
      -icount shift=1,sleep=on -d nochain -nic none $EXTRA)
USB=(-device piix3-usb-uhci,id=uhci -drive file=$R/usb.img,format=raw,if=none,id=stick
     -device usb-storage,bus=uhci.0,drive=stick)
# Blank 2 GiB destination (the f9-cd-smoke 'blank' fixture size) and a FAT USB stick for CIUKILOG.ZIP.
qemu-img create -q -f qcow2 "$R/disk0.qcow2" 2G
truncate -s 64M "$R/usb.img"
printf 'label: dos\nstart=2048, type=0e\n' | sfdisk -q "$R/usb.img"
mkfs.fat -F 16 -n LOGS --offset 2048 "$R/usb.img" $(( (64 * 1024 - 1024) ))   # FAT16 in partition 1
```

**C1 — Setup from the ISO on a blank disk** (interactive; display window):

```bash
$QEMU_SCOPE qemu-system-i386 "${BASE[@]}" \
  -drive file=$R/disk0.qcow2,format=qcow2,if=ide,index=0,media=disk \
  -drive file=$ISO,format=raw,if=ide,index=2,media=cdrom,readonly=on \
  -boot d -serial file:$R/setup-serial.log -display gtk
```

Walk Setup: hardware page (photo), disk 0, components default, administrator
and recovery passwords, summary, Install; on the eject prompt close QEMU.
Required in `setup-serial.log`: `[setup] start version=1`,
`[setup] mode=interactive answers=none hardware=supported`, `[setup] media ok iso=<cd-manifest content_digest> image=<Base image_sha256>`,
`[setup] install disk=0 components=0x`, `[setup] status=complete release=1.0.0-beta.1 disk=0 letter=C`;
absent: `[setup] status=stopped`, `[setup] refused`.

**C2 — first boot of the installed disk, then Collect logs**:

```bash
$QEMU_SCOPE qemu-system-i386 "${BASE[@]}" \
  -drive file=$R/disk0.qcow2,format=qcow2,if=ide,index=0,media=disk "${USB[@]}" \
  -boot c -serial file:$R/firstboot-serial.log -display gtk
```

First-boot wizard to the desktop (`[firstboot] step=<name> result=ok` lines, no
`result=failed`); then Start > Programs > Accessories > System Tools > Collect
logs for CiukiOS, destination the USB stick, Save; shut down from the Start
menu. On the host:

```bash
mdir -i "$R/usb.img@@1M" ::/ | grep -i CIUKILOG
mcopy -n -i "$R/usb.img@@1M" ::/CIUKILOG.ZIP "$R/CIUKILOG.ZIP"
unzip -t "$R/CIUKILOG.ZIP" && unzip -p "$R/CIUKILOG.ZIP" MANIFEST.TXT | head -40
```

Required: archive test OK, `MANIFEST.TXT` lists the parts and the
not-collected ones with reasons. Spot-check that no user name, computer name or
IP address of the run appears (`unzip -p "$R/CIUKILOG.ZIP" | grep -a -c '<the name you typed>'` is 0).

**C3 — Setup CD Rescue path** (once, on qemu-t23): boot the ISO with the
installed `disk0.qcow2` and the USB stick, open Rescue, "Collect logs to USB";
check `CIUKILOG.ZIP` on the stick as in C2.

**R1 — ready raw disk images (Base and Games), first boot and Collect logs**
(on qemu-desktop-2002 and qemu-t23; Base also on qemu-desktop-1998):

```bash
qemu-img create -q -f qcow2 -b "$(realpath $IMG)" -F raw "$R/ready.qcow2"     # Games: -b "$(realpath $GAMES)"
$QEMU_SCOPE qemu-system-i386 "${BASE[@]}" \
  -drive file=$R/ready.qcow2,format=qcow2,if=ide,index=0,media=disk "${USB[@]}" \
  -boot c -serial file:$R/ready-serial.log -display gtk
```

Required: automatic logon as CiukiUser to the desktop, Collect logs as in C2;
Games: one Games edition shortcut starts its title. Where the runner has the
case, the automated boot smoke is equivalent for the boot part:
`python3 scripts/test/run.py f0-smoke --case normal-boot-qemu-t23 --case normal-boot-qemu-desktop-2002`
(Games: add `--image $GAMES`).

**V1 — QEMU VM package launcher** (once): convert as packaging does and boot
with the shipped launcher text.

```bash
qemu-img convert -f raw -O qcow2 -o compat=1.1 "$IMG" "$R/ciukios.qcow2"
python3 -c "import sys; sys.path.insert(0, 'scripts'); import release_stable as r; open('$R/run-qemu.sh', 'w').write(r.qemu_launchers()[0])"
(cd "$R" && $QEMU_SCOPE env QEMU=qemu-system-x86_64 sh ./run-qemu.sh -serial file:vm-serial.log)
```

Required: desktop reached (KVM or TCG fallback message), shut down cleanly.
VirtualBox and VMware imports cannot run on the lead host: record them as
tester/owner reports.

> Note 2026-12-23 (fx-vmgate): the statement above is no longer true. The
> lead host now has VirtualBox 7.2.22 and VMware Workstation (vmrun 1.17).
> The six CD gates (`qemu`, `virtualbox` and `vmware`, each `cd-boot` and
> `cd-install`) are run with `scripts/vm/qualify_cd.py`; see
> [CD gates on VirtualBox, VMware and QEMU](../release-process.md#cd-gates-on-virtualbox-vmware-and-qemu).
> The decisions in this document are unchanged.

After each pass: `rm -rf "$R"`; keep only the serial excerpts, hashes and
outcome per profile in the release record.

## Decisions for the lead and the owner

1. Accept the source-set extension (`config/cd-components.json`): about 73 MB
   more in `\SOURCES` and every `sources.zip`; the next CD build reports the new
   headroom against the 360,000-sector limit.
2. Build-host home paths in shipped bytes (probe above): `libtcc1.a` (proposed
   fix in the TCC lane: compile the three runtime units from `work` with
   relative paths, `cwd=work`, `lib/libtcc1.c`) and the absolute paths that
   `build-manifest.json` records (49 in the 2026-10-29 manifest, for example
   `"kernel"`; proposed fix: repository-relative paths in `write_manifest`,
   after checking the runner and acceptance readers). The manifests are
   distributed artifacts, so the dry run refuses them too. An
   `allowed_host_text` exemption is possible but would publish the user name.
3. GPL-3.0-or-later parted code in the GPL-2.0-only kernel: already the owner's
   recorded choice; confirm it applies to public beta distribution.
4. Games edition VM package: not produced (VM groups are Base only); confirm.
5. Report destination: resolved by [fx-reportdest](fx-reportdest.md). Testers
   upload the ZIP and problem description manually through the website form;
   its page is linked from the home page until the final URL is supplied.

## Remaining gaps

- No canonical build output exists in this worktree; the candidate dry run on
  real outputs, its manifest and the QEMU checklist are the lead's next steps.
- VirtualBox/VMware runtime and physical tester hardware are outside host
  evidence; Collect logs depends on the fx-testerlogs merge.
- The notices of imports staged by other builders (NetSurf, FreeType, newlib,
  Dropbear, Lua) are checked by installed path, not by bytes.

---

## Earlier record: beta edition packaging (2026-11, superseded in part)

The DOS capacity limit and single-tag publication decision below are superseded
by [fx-relbeta2](fx-relbeta2.md) and the current [release procedure](../release-process.md).
The original packaging audits and payload guards continue to apply.

The owner-approved release variant of the earlier fx-relbeta directive (its text is in Git history) adds the
twenty calibrated DOS installations to a separate copy of the canonical disk.
The base build, Setup CD and acceptance input remain canonical. Packaging
requires both disk hashes, one clean source commit and one owner approval record.
No publication approval is granted by this document.

Research and implementation decisions:

- [SemVer 2.0.0, sections 9–11](https://semver.org/spec/v2.0.0.html): keep one
  version/tag, `v1.0.0-beta.1`. Edition names belong to asset groups; separate
  edition prerelease identifiers would introduce artificial version ordering.
  Such identifiers are syntactically valid SemVer, but are not parallel editions
  of the same version. The lead confirms the single-tag scheme before publishing.
- [GitHub CLI release create](https://cli.github.com/manual/gh_release_create):
  one release accepts multiple assets, an explicit target commit, notes file and
  prerelease flag. Each edition gets its own notes, sources, notices and checksums;
  a common notes file and checksum inventory cover the complete release.
  Offline previews retain the existing prohibition on network calls.
- [GNU mtools manual](https://www.gnu.org/software/mtools/manual/mtools.html),
  sections 2.2, 4.8 and 4.10: use explicit image offsets, binary copies (no text
  conversion), byte readback through standard output, and a full FAT free-space
  scan for capacity. Do not infer available space from compressed archive sizes.
- [Wine 10.0 LGPL 2.1, sections 4 and 6](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/COPYING.LIB):
  retain the existing corresponding-source checks and carry the audited sources
  and notices with every edition, including VM packages made only from Base.
- Windows 98 Resource Kit, chapter 25, local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc25_2.htm`, “Installing
  Applications Locally”: installation persists files, Programs-menu shortcuts
  and removal information. CiukiOS uses its existing CIUKLNK3 records and
  Add/Remove inventory, rather than introducing a second registration format.
  The copyrighted Resource Kit text is not redistributed.

The pinned installed trees total 149,527,048 bytes before filesystem overhead.
This is larger than the current DOS Box's 128 MiB managed C: disk. The outer
image remains 512 MiB with its existing FAT32 layout. Any change to the nested
DOS geometry requires a separate runtime decision; packaging must never silently
enlarge it or replace the calibrated installations with extracted approximations.

The builder installs exact trees under `C:\GAME\<target>` in a private
copy of `UNIFIED.IMG`, updates its sidecar digest, and emits CIUKLNK3 Games links
to `/Programs/dosbox`. Existing DOSC inventory supplies Add/Remove registration;
its existing removal transaction deletes a title and its shortcut. Canonical
inputs and unrelated outer payloads remain unchanged. Small host fixtures cover
this route, including production Add/Remove code.

**Full twenty-title build currently blocked:** the files alone exceed the
entire nested disk. The tool measures actual FAT free bytes, accounts for
cluster/directory overhead and refuses before installing a file. Proposed
follow-up: a Games-only larger DOS volume (likely 256 MiB, subject to measuring
the complete base and FAT overhead), with corresponding VMM geometry/overlay
contracts separately reviewed and host-tested. This directive does not authorize
silently changing the runtime's fixed geometry. The lead must also measure free
space in the 512 MiB outer Base image. No production build or resize was attempted.
A first-use copy design changes installation/removal semantics and needs an
explicit lead decision.

Host verification and the outstanding lead build/qualification steps are recorded
in `build/codex/fx-relbeta-report.md`. Host fixtures are not release-image or guest
runtime qualification.
