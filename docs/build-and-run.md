# Build and run (Ciuki VMM)

The canonical image is the 512 MiB FAT32 HDD image `build/f0/ciukios.img`
built from the Ciuki VMM kernel (`src/kernel/`) and the F0 loader
(`src/boot/mbr.asm`, `src/boot/ciukldr.asm`). `make build-full` also builds the
Setup CD (`build/f0/ciukios-setup.iso` and `cd-manifest.json`); `make image` and `make cd`
run the two steps separately. The 0.8 image is built only on
branch `legacy-0.8` (`docs/design/foundations-transition.md`).

The Games release edition is an approved variant, separate from
the canonical build and its acceptance image. After a clean Base build,
prepare it sequentially under the normal memory cap:

```bash
systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G -- \
  nice -n 19 python3 scripts/build_games_edition.py
```

It verifies the twenty calibrated trees at
`build/downloads/dos-titles/*-installed` against `tests/dos-titles/games20.json`,
retains sound settings, installs original terms and Games shortcuts, and uses
the existing DOS C: inventory/removal contract. It reads no network resources.
Output is isolated under `build/games-edition`; Base files and hash stay intact.
Games uses a 256 MiB managed FAT16 C: and measures the required outer-disk
capacity, so the twenty-title package is not blocked by Base's 128 MiB C:.
The builder refuses existing output or insufficient DOS/outer-disk space and
never silently changes geometry.
Tests and acceptance continue to use `build/f0/ciukios.img` exclusively.

The canonical build also installs local private payloads, but only when
a manifest is present under `legacy/local/payloads/*/payload.json`. Use
`CIUKI_PRIVATE_PAYLOADS=<directory>` to read another directory, or
`CIUKI_PRIVATE_PAYLOADS=none` to disable them. The Setup CD and update packages
skip them unless they get `--with-private-payloads`, and release assembly
refuses them; see [Private payloads](design/private-payloads.md).

Base, Games and Base-only VM packages share one SemVer identity across three
release tags, with three asset groups and two approved disk hashes; see
[Release process](release-process.md).
## Ready beta downloads

The [three beta releases](release-notes-1.0-beta.md) share version
`1.0.0-beta.1`: Base (512 MiB disk and Setup ISO), Games edition (a larger
ready disk with twenty installed DOS shareware/demo titles), and VM (Base
for QEMU, VMware, VirtualBox and OVA). Each carries its own sources, notices
and checksums. Install the VM software separately; no emulator is bundled.
Publication still requires approved image evidence.

For download checksums, Rufus/balenaEtcher/Linux `dd` writing instructions,
Setup and VM launch steps, use the [release notes](release-notes-1.0-beta.md#installation-and-vm-packages);
the [tester guide](beta-testers.md) covers installation on a PC, collecting
logs with **Collect logs for CiukiOS** and sending them.
**A raw image write erases the entire selected destination disk.**

## Dependencies (Linux host)

| Purpose | Tools |
| --- | --- |
| Kernel and loader | `clang`, `ld.lld`, `llvm-objdump`, `nasm` (majors pinned in `config/toolchain.json`) |
| Image | `python3`, `mkfs.fat`, `fsck.fat`, `mtools`, `qemu-img` |
| DOS image DPMI clients (f3-04) | Open Watcom 2.0 snapshot `2026-06-01-Build` under `/opt/watcom` (version, compiler, linker, headers and runtime SHA-256 pins in `config/openwatcom-v2.json`; the offline recipient rebuild installs its own verified snapshot) |
| Network stack | lwIP 2.2.1 (archive size/hash recorded in [`src/kernel/net/lwip/import.json`](../src/kernel/net/lwip/import.json); offline build, no fallback) |
| Kernel entropy | jitterentropy-library 3.7.0 (archive size/hash and imported units in [`config/jitterentropy.json`](../config/jitterentropy.json); offline extraction under `build/external/`, no fallback) |
| NetSurf browser | NetSurf 3.11, zlib 1.3.1 and libpng 1.6.59 (archive hashes in `config/netsurf.json`; offline build, no fallback) |
| Windows installer fixtures | NSIS 2.51 source and binary archives (hashes in `config/nsis.json`; host fixture tooling, not a guest installer dependency) |
| Optional host guest runner | `libx86emu` (headers and library); skipped when absent |
| Tests | `qemu-system-i386`, `systemd-run` (user scopes with a memory controller) |
| Optical fixtures and independent extraction | `xorriso` |

## Commands

Check available host memory with `free -h` first. Run full builds in a capped
user scope, sequentially with QEMU jobs.

```bash
systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G -- make build-full # kernel (build/f0/VMM.ELF), driver modules, apps, Wine DLLs, disk image and Setup CD with manifests
make upper             # only the reused Wine DLLs (cached; needs make apps first)
make test-host         # T0: every host test as bounded parallel units (scripts/test/host_sweep.py)
python3 scripts/loader_budget.py   # loader bytes per section and free bytes in its fixed 48-sector extent
make qemu-test-full    # T2: f0-smoke through scripts/test/run.py
make qemu-acceptance   # before every hardware image: the owner's trial list (acc-t23), build/test-runs/acc-t23/summary.txt
python3 scripts/test/run.py f0-core    # T3: ten-boot matrix and the nine non-fatal probes
python3 scripts/test/run.py f0-panic   # T3: destructive panic cases
make qemu-run-full     # interactive boot (scripts/run_f0.sh "f0:boot run=00000001" to pass a request)
```

`make test-host` runs `host_kernel_tests.sh`, the loader statics, every module
of `unittest discover -s tests/host` (the long ones as the groups of
`tests/host/suite_groups.json`) and the font discovery as separate units,
`CIUKI_HOST_JOBS` at a time (default `min(12, nproc - 2)`), each bounded by
`CIUKI_HOST_TIMEOUT` seconds (default 900). It prints one line per unit and a
summary, keeps each unit's output under `build/host/sweep/<UTC stamp>/` (the
three newest runs; the units' `TMPDIR` is `build/host/sweep/t`, removed at the end),
and exits 0 only when every unit passed. The script unit runs
`host_kernel_tests.sh --without-suite-groups`, which skips the invocations that
only repeat a sweep unit (its `sweep_unit` lines); run alone, without the flag,
the script runs everything as before. `python3 scripts/test/host_sweep.py
--list` shows the units and their chains (units that must not run at the same
time); rules: [test architecture](design/test-architecture.md#parallel-host-sweep-fx-hostpar-2026-12-23).

`scripts/test/run.py` takes the first free runner slot (`.qemu.slot0`/`.slot1`;
`CIUKI_RUNNER_SLOTS`, default 2, max 4), refuses
when all slots are busy, when a manual QEMU runs outside the runner scopes, or
when memory is short (2 GiB plus 2 GiB per other running slot), runs each
case under `systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0`
on a qcow2 overlay in `build/test-runs/<suite>/<run-id>/`, and writes
`result.json` plus the raw serial log. Profiles are in `tests/profiles/`,
suites in `tests/suites/` (`docs/design/test-architecture.md`,
`docs/design/f0-acceptance.md`).

The repository working rule is **one QEMU at a time**, even though the runner
supports multiple slots. Never rebuild the backing image or run host runner
tests while a suite is using it.

Interactive runs use TCG by default; KVM is only for the `qemu-fast`
developer profile and never for evidence.

The general QEMU smoke and suite tiers are suspended for the current hardware
trial cycle (owner decisions 2026-10-19 and 2026-10-20): a merge needs green
host suites and a canonical `make build-full` of the merged tree; the resulting
image goes to hardware with its SHA-256, serial capture and disk logs as
evidence. Authorized QEMU uses are the DOS conformance battery of f3-48
(`f3:dos-conformance`), F6 network cases, F7 3D API development/tests and the
short boot smoke and the mandatory `acc-t23` acceptance suite before a hardware image
(owner decision 2026-10-27). No intermediate hardware image is prepared unless
the owner asks. Other QEMU evidence resumes on the
owner's request.

### Network QEMU cases (F6)

The `f6-net` runner suite selects one virtual NIC through the case's
`device_exceptions.network` value. For the user-mode backend, the runner adds
`-netdev user,id=ciuknet0,restrict=on` and the selected device with
`netdev=ciuknet0,mac=52:54:00:12:34:56,romfile=`. The user backend is
restricted and has no host port forwards. NIC variants are declared in
`tests/suites/f6-net.json`; the runner owns the QEMU arguments. These cases
currently exercise network-driver/ARP behavior, not browser site acceptance.
Network suites remain subject to the current QEMU authorization policy above.

The kernel's native networking uses the pinned lwIP 2.2.1 stack, DHCP for
primary-interface IPv4 configuration, DNS resolution and the socket API.
The public socket syscalls are implemented by CiukiOS; the [developer API
reference](developer-api.md) lists their numbers, records and limits. lwIP's
upstream BSD socket adapter is not used. The NetSurf browser fetches HTTP and
HTTPS pages (BearSSL TLS 1.2) through that stack. Internet Options includes
automatic proxy configuration from an explicit PAC URL, optional automatic
Dial-Up Networking and persistent Temporary Internet Files for Work Offline.
Client for Microsoft Networks implements Windows NT domain validation,
NETLOGON scripts and remembered mappings, with local logon fallback unless
policy requires validation. See the [browser and network design](design/network-gaps.md).

Graphics-family drivers are built as loadable kernel modules, selected at
boot for present hardware; Device Manager offers Disable per device. NVIDIA
2D uses X.Org nouveau and Linux 6.1.100 nouveau in its family module. Intel
i915 and VIA DRM/OpenChrome are packaged in theirs. These paths, Radeon
R300/R400 and Direct3D are implemented with per-chip/function limits; consult the [support list](../config/hardware-support.json).
Win16 is implemented for supported NE programs and installers. Direct3D
queries preserve live DirectDraw surfaces, palettes and clippers.

Shut Down, Restart and Log Off follow Windows 98 end-session behaviour;
application refusals cancel the operation and unresponsive windows offer
End Task. Close-on-exit DOS batches remain open through PAUSE and other key
waits until the command finishes.

The NetSurf 3.11, zlib 1.3.1 and libpng 1.6.59 archive SHA-256 pins are in
[`config/netsurf.json`](../config/netsurf.json); the apps build verifies them
before extraction. The lwIP 2.2.1 archive hash and imported-file inventory are
in `src/kernel/net/lwip/import.json`. NSIS 2.51 source and binary pins are in
[`config/nsis.json`](../config/nsis.json), for host-side installer fixtures.
No normal build downloads these inputs or falls back to an unpinned version.

### LAN log streaming (netlog)

CiukiOS can stream its kernel log, the SYSTEM logs and its crash records to
the development PC over the LAN as RFC 5424 syslog over UDP (design:
[ciukios-update.md](design/ciukios-update.md), "netlog"). It is off unless
configured; release images carry no configuration. Start the collector
once; it keeps running across any number of boots and writes one file per
boot, never overwriting one:

```bash
# foreground
python3 scripts/netlog_recv.py --port 5514
# or as a long-lived background service of the user session
systemd-run --user --unit=ciuki-netlog -p MemoryMax=256M \
    python3 "$PWD/scripts/netlog_recv.py" --port 5514 --image-sha <image sha256>
journalctl --user -u ciuki-netlog -f      # one line per new boot
systemctl --user stop ciuki-netlog
```

Files: `legacy/local/physical/<image-sha8>/net/boot-<boots>-<identity8>-<boot_id>.log`
(untracked) and `index.tsv` (one row per boot). `<image-sha8>` comes from the
update lane's `[update] identity= base=` record, else `--image-sha`, else
`unknown`; `<boots>` is the persistent boot counter (`[bootstat] bound
boot=`). Lines are the records as in `BOOT.LOG`; `[prevboot] ` lines are
the previous boot's black-box tail (its crash record), `[syslog NAME] `
lines come from `C:\SYSTEM\LOGS`, `# netlog-recv gap:` lines count lost
records. Read the kernel's own counters in `[netlog] sent= dropped=`.

Enable it on the CiukiOS side with one of (first match wins):

| Where | Example | Use |
| --- | --- | --- |
| QEMU fw_cfg item | `-fw_cfg name=opt/it.alcybercloud.ciukios/netlog,string=netlog=10.0.2.2` | QEMU runs, no image change, not a test request |
| `BOOT.CFG` token | `safe=0 serial=1 netlog=192.168.1.20` (or `netlog=<ip>:514`, `netlog=0`) | trial hardware image |
| `C:\SYSTEM\SETTINGS\netlog.cfg` | `enabled=1`, `collector=192.168.1.20`, `port=5514` | trial configuration on an installed system |

Under QEMU user-mode networking the guest reaches the host's loopback at
`10.0.2.2`, so the collector's default bind (all addresses, port 5514)
receives it; the netdev must not use `restrict=on` (the runner's `f6-net`
cases do). On the LAN the collector must be on the same subnet as CiukiOS
(an off-link address is refused), its address must be private (10/8,
172.16/12, 192.168/16) or link-local (169.254/16), and the PC's firewall
must accept UDP 5514. `netlog=broadcast` and `collector=broadcast` work
only under QEMU. Lines of `C:\SYSTEM\LOGS` are streamed only to a
collector named in `BOOT.CFG` or `netlog.cfg`. The boot log records `[netlog] config source= state=`, `[netlog]
start collector=` and, every minute while sending, `[netlog] sent=`.

### Reused Wine DLLs (f5-20D)

`make build-full` runs `make upper` between the apps and the image
(`kernel -> apps -> upper -> image`). The step is
`python3 scripts/win32/wine_upper.py cached-build`; `make apps` does not
depend on it. It keeps the reused Wine 10.0 PEs in `build/win32/upper/pe`,
which `make clean` leaves alone, and `scripts/build_image.py` stages the
nineteen qualified entries of `config/wine-upper.json` in the builtin store
(they replace the census placeholders of comctl32, comdlg32, ole32, shell32
and dplayx). OLEDLG and WININET are built but stay pending qualification.

- The PEs are rebuilt (allow about 1–6 minutes, `scripts/win32/build-wine-dlls.sh
  --upper-build`) only when the cache key changes: the SHA-256 of the pinned
  archive `build/downloads/wine-10.0.tar.xz`, or the patch set and recipe
  (`third_party/wine/patches`, the module list, the compiler flags). The
  reason is logged as `[upper] <reason>: rebuilding ...`. The build never
  downloads: with no cache and no archive it stops and says so. A rebuilt PE
  that differs from the SHA-256 in the record is refused.
- The import audit against the core DLLs reruns only when the core's export
  surface (names, ordinals, forwarders, W21 stub status) changes. A core
  rebuild that only moves PE bytes refreshes `core_pe_sha256` in
  `config/wine-upper.json` by itself; commit that file with the change that
  caused it. A semantic difference (an export gone or new, a decision row
  that changed) fails the build with the list of differences; after review,
  `python3 scripts/win32/wine_upper.py refresh-audit` rewrites the
  audit-derived parts of the record and its generated tables.
- `python3 scripts/win32/wine_upper.py check` validates the record and, when
  the built core and the cache are present, does the same audit and refresh.
- A warm `make upper` costs about 0.2 s.

The guest case `w32-upper-dlls-qemu-t23` (`f5:w32-upper-dlls`) loads the staged
set in one Win32 process (`/System/Win32/Fixtures/upper-exercise.exe`, source
`src/probes/win32_upper`); its host dry-run on the H1 adapter is in
`tests/host/win32/wine/test_wine_upper.py` (`FixtureTests`).

### Normal boot cases in f0-smoke

What a user boot shows on screen (quiet console until the desktop) and which
boots keep the verbose console: [boot modes](boot.md).

After its two probe boots, `f0-smoke` boots the image twice the way a user
does (`normal-boot-qemu-t23`, `normal-boot-qemu-desktop-2002`): QEMU gets no
fw_cfg test request, the loader menu times out (about 3 s) and the kernel
takes the production path up to `/Programs/desktop`. A case passes when
`serial.log` shows, in order and at the start of a line, `L:CPU signature=`,
`L:SELECT_SOURCE=menu`, the `Ciuki VMM F0 build` banner,
`[supervisor] bootstrap: spawning /Programs/desktop` and
`[supervisor] desktop pid=<n> pgid=<n>`, with the screendump within 300 s
of the `L:SELECT_SOURCE=menu` line (the phase before it is bounded at
600 s: under TCG with `-icount` the 3 s menu alone takes about 270 host
seconds), with no panic,
CIUKI_TEST record, `desktop unavailable` or `desktop stopped` line, and the
screendump taken 8 s after the desktop line shows the bottom bar, the Ciuki
orb and the top bar, and a work area free of the kernel console colours
(the default wallpaper is a photograph, so no background colour is required).
The run directory keeps `screen.ppm` also on a pass; `result.json` has
`evidence_kind: "normal-boot"`, `normal_boot` (milestones, desktop PID,
timings) and `screen` (PPM SHA-256, measured colour fractions). A failure
keeps the overlay, `screen.ppm` when taken and `screen-fail.ppm`. Because
`f0-smoke` is the first prerequisite of the other suites, a failed normal
boot stops the campaign there. The case kind and its rules are in
[test architecture](design/test-architecture.md#normal-boot-cases-amendment-2026-10-11).

### Acceptance before a hardware image

`scripts/test/acceptance.sh` (`make qemu-acceptance`; `--case <id>` for one
case) exercises normal boot, desktop, generated CDs, original installers,
DOS and Windows 3D programs, browser fixtures, Safe Mode, Restart and Shut
Down on the configured reference QEMU profile. Installer and site fixtures
are local test inputs; they are not included in release media. The runner
records a verdict and one line per item in its suite directory under
`build/test-runs/`. ACCEPTED is the passing exit status; a failing item
blocks the image. Rules and predicates:
[test architecture](design/test-architecture.md#acceptance-cases-amendment-fx-accept-2026-10-27).

### Release gate chain order

Suites with `"host_tests": true` (and `all`, `f2-all`, `f1-*` to `f6-*`) need
host evidence before their first boot. Run the host sweep once and record it
before the QEMU suites, all from the same clean checkout of the release commit
(no tracked change, no untracked file that git does not ignore):

```bash
H=$(git rev-parse HEAD)
test -z "$(git status --porcelain --untracked-files=normal)" || exit 1   # clean before
nice -n 19 make test-host > "$SWEEP_LOG" 2>&1; echo "exit $?"   # once for the commit
test -z "$(git status --porcelain --untracked-files=normal)" && [ "$(git rev-parse HEAD)" = "$H" ] || exit 1
# after exit 0 and a review of the log:
python3 scripts/release_gates.py record --gate host-sweep --result PASS --by lead \
  --disk-sha256 "$DISK_SHA" --iso-sha256 "$ISO_SHA" \
  --source-commit "$H" --output "$SWEEP_LOG"
python3 scripts/test/run.py f6-net          # then the QEMU suites, one at a time
```

Keep `$SWEEP_LOG` outside the working tree (or under an ignored path), or the
tree is no longer clean.

The runner then names that record as its host evidence (`HOST: host-sweep
record ...`) and does not run `unittest discover` again. Without a usable
record (dirty tree, another commit, a changed `host-sweep` definition, a later
FAIL/INCOMPLETE/NOT RUN record, an invalid record) it runs discovery as before,
bounded to 2400 s, which the current host tests exceed; its timeout refusal
adds one line naming this order. A record is a claim of the recorder: the
commands above check that the tree was clean and HEAD unchanged across the
sweep before recording it. Rules:
[test architecture](design/test-architecture.md#host-test-prerequisite-and-the-one-sweep-rule-fx-hostprereq-2026-12-23).

## SSH access for testing

Trial images carry the SSH service (`/System/Services/sshd`, Dropbear 2026.94
ported in `apps/sshd/`; design `docs/design/ciukios-update.md` 11-13). It is
off on release images: PID 1 starts it only when `C:\SYSTEM\SETTINGS\trial.cfg`
has `ssh=1` or the boot options carry `ssh=1`. It listens on port 22 for LAN
(RFC 1918) peers on the Ethernet interface's own subnet only (never dial-up,
DCC or PPTP peers), accepts enabled administrator accounts with ssh-ed25519
public keys from `/System/Settings/SSH/u<uid hex>/authorized_keys`, generates
its ed25519 host key crash-safely at service start under
`/System/Security/SSH`, allows at most 4 sessions, and logs every session and
command to the kernel log (and its own connection lines to
`C:\SYSTEM\LOGS\SSH.LOG`). After authentication the shell, scp and every
program they start run under the administrator account's own credential
(the kernel's `[security] remote session` line), so the kernel's file
policy applies exactly as at the console.

Provision the owner's and the lead's keys (public files only; the private
keys stay untracked in `legacy/local/ssh/`) into the trial image the chain
produces (never the canonical image, which the script refuses; no image is
copied):

```bash
python3 scripts/ciuki_ssh_setup.py --image build/test-runs/ssh/trial.img --trial-cfg update_confirm=manual
# or into a staging folder the image preparation copies:
python3 scripts/ciuki_ssh_setup.py --stage build/f0/trial-stage
```

The trial hardware image starts in Italian (owner decision 2026-11-09,
`docs/design/localization.md`): set the machine UI language, the Italian
regional formats and the Italian 142 keyboard in the same trial image (the
canonical image stays English and is refused):

```bash
python3 scripts/ciuki_language_setup.py --image build/test-runs/ssh/trial.img --language it
# keep the image's keyboard layout: --keyboard keep; back to English: --language en
python3 scripts/ciuki_language_setup.py --stage build/f0/trial-stage --language it
```

From the development PC (OpenSSH client; replace the address with the
machine's, or use QEMU user-mode networking with
`-netdev user,id=n0,hostfwd=tcp::2222-:22` and `-p 2222`/`-P 2222`):

`scp` needs `-O` (the classic SCP protocol): OpenSSH 9 and later use SFTP by default, and the CiukiOS server has no SFTP subsystem yet.

```bash
ssh -i legacy/local/ssh/owner_ed25519 CiukiUser@192.168.1.23          # interactive shell
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 ciuki-status
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-logs boot' > boot.log
scp -O -i legacy/local/ssh/lead_ed25519 build/f0/update/pkg.cup CiukiUser@192.168.1.23:/Documents/Updates/
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-update stage /Documents/Updates/pkg.cup'
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 reboot
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-screenshot /Documents/shot.bmp'
scp -O -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23:/Documents/shot.bmp .
```

#### 3D hardware-path switches

Five switches in `C:\SYSTEM\SETTINGS\display3d.cfg` (the SETTINGS folder,
`C:\CiukiOS\System\Settings` on a native layout), read at boot
(`[settings] display3d agp= present_overlap= shadow= agp_rate= panel= source=`). `agp` is
`auto` by default: each family's own default, on for the R300/R4xx module
and the Intel740, off for the Savage and the other classic Mesa clients
(for those, off is exactly the behaviour before fx-agpport).
`present_overlap` is off by default; `shadow` is `auto`.

- `agp=1`: Linux agpgart brings up the AGP bridge at the first Mesa client.
  Each Savage client then gets a 16 MiB AGP texture heap. With `agp=0` the
  bridge is never touched (`[agp] switch agp=0`, `[3d] mesa heaps ...
  agp=switch_off`). `agp=auto` follows the family default.
- Intel740 (fx-i740 round 4): with `agp=auto` or `agp=1` the first 3D client
  brings up the bridge with the command Intel's VGARTD.VXD programs (2x
  where the bridge and the card both report it, else 1x; sideband addressing
  where both report it) and gets a texture range of Intel's budget: the
  installed memory less 12 MB, at most the BIOS aperture size, at least
  2 MB (`[3d] i740 agp mode= rate= ... texture_bytes=`). Pages are taken
  1 MB at a time as textures are written and returned when the session
  ends (`[3d] i740 agp release committed= peak=`). With `agp=0` the i740
  draws without textures in hardware (`[3d] i740 session=... agp=switch_off`).
- `agp_rate=auto|1x` (fx-i740 round 5): Intel's `Force1XRate`. `auto` (the
  default, never written to the file) lets the family choose the fastest
  rate both sides report; `1x` forces 1x on a board or bridge that fails at
  2x (`[3d] i740 agp mode=... rate=1x agp_rate=1x`). Set it with
  `ciuki-update display3d agp_rate=1x` or the terminal's
  `DISPLAY3D AGP_RATE=1X`; `agp_rate=auto` removes it.
- `present_overlap=1`: the 3D presentation keeps one frame in flight. With
  `present_overlap=0` it drains the engine every frame, as before.
- `shadow=auto|0|1` (fx-q3cpu round 6): the Savage shadow status page,
  X.Org's `Option "ShadowStatus"`. `auto` (the default, never written to the
  file) and `1` give the first Mesa client of the boot the page, with agp=0
  as with agp=1 (upstream enables it for DRI on a PCI bus too); `0` keeps the
  status registers (`[3d] shadow screen on=0 reason=switch_off`). See
  `docs/validation/fx-q3cpu.md` section 12. `1` also does what X's
  `"on"` does without DRI (fx-q3cpu round 7, section 13): from boot, the
  desktop's 2D engine writes its status words to the last 32 bytes of the
  cursor page, and the 2D waits read them there rather than the status
  register (`[accel] savage shadow area on|refused ...`, `area=` and
  `ddx_shadow=` in `[accel] driver=savage`). Only on the SuperSavage with
  its command overflow buffer; `0` leaves the 2D waits on the registers,
  and `auto` too unless the 3D page is on: then they read the page, as X
  does with DRI (fx-q3cpu round 8, section 14.1).
  Since round 8 the area has its own durable attempt
  (`accel-shadow-area-<vendor>-<device>.cfg` in the settings folder), begun
  once the 2D attempt has ended and ended by the engine's clean stop or a
  clean shutdown. An attempt left by a freeze, a reset or an engine fault
  turns the area off at the next activation and takes `shadow` one notch
  down, `1` to `auto` (a `0` or `auto` already in the file stays), with 2D
  acceleration and the 3D page's own attempt kept (`[accel] savage shadow
  area fallback ...`, `[3d] display3d rewrite op=area-fallback ...`).
  `ciuki-update display3d shadow=1` enables it again.
- `panel=expand|center` (fx-hlshell): a full-screen mode smaller than a
  laptop's flat panel. `expand` (the default, never written to the file)
  stretches it over the panel and centres it, as the Windows 98 S3 driver
  does by default (its Center/Expand choice); `center` keeps the mode 1:1 in
  the middle of the panel, with black borders. Today only the mobile Savage
  (Savage/MX, IX, SuperSavage on an active LCD) uses it
  (`[savage-ddx] step=panel-fit ... policy=`). During a full-screen program
  this setting decides, not the ThinkPad's Fn+F8. Set it with
  `ciuki-update display3d panel=center` or `DISPLAY3D PANEL=CENTER`;
  `panel=expand` removes it.

Set them over SSH as an administrator, with `ciuki-update display3d` or the
command prompt's `DISPLAY3D` (no argument shows the values). Both go
through the SYSTEM setting service. A key you do not name keeps its value.
Changes take effect at the next boot.

AGP fallback (fx-savageagp, `docs/validation/fx-savageagp.md`). Every
`agp=1` Mesa client runs under a durable attempt
(`accel-agp-<vendor>-<device>.cfg` in the SETTINGS folder, `[agp] attempt
begin|end`). It is cleared only by the client's clean close. If a freeze,
an engine reset or a refused close leaves the attempt behind, the next agp=1
client turns AGP off: it plays on the card heap and rewrites `display3d.cfg`
with `agp=0` and a comment line. It logs `[agp] fallback agp=0
reason=previous_attempt ...`. Later boots read `[settings] display3d agp=0
source=display3d.cfg`. To try AGP again, run `ciuki-update display3d agp=1`
and reboot.

Shadow page fallback (fx-q3cpu round 6): every client that uses the shadow
status page runs under its own durable attempt
(`accel-shadow-<vendor>-<device>.cfg`, `[3d] shadow attempt begin|end`), with
the same rules: an attempt left behind turns the page off for the boot and
rewrites `display3d.cfg` with `shadow=0` (the other keys kept), logged as
`[3d] shadow fallback shadow=0 reason=previous_attempt ...`. To use the page
again, run `ciuki-update display3d shadow=auto` and reboot.

The fallbacks read `display3d.cfg` back first and change only their own key
(fx-q3cpu round 7; the area's since round 8), so a `DISPLAY3D` or `ciuki-update display3d` change made
earlier in the same boot keeps its values. `[3d] display3d rewrite
op=agp-fallback|shadow-fallback|area-fallback read=file|empty|invalid|unreadable ...`
names what the file held and the switches written. A file that cannot be
read back or does not parse gets this boot's switches with the fallback's key.

```bash
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-update display3d agp=1'
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-update display3d present_overlap=1'
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-update display3d agp=0 present_overlap=0'   # both off
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-update display3d shadow=0'   # status registers only
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 reboot
ssh -i legacy/local/ssh/lead_ed25519 CiukiUser@192.168.1.23 'ciuki-logs boot' | grep -a 'display3d\|\[agp\]\|\[pci\] master\|mesa heaps\|\[3d\] shadow\|\[accel\] savage shadow\|\[accel\] driver=savage\|\[3d\] feed\|feed-stop'
```

Shell built-ins: `help`, `whoami`, `ciuki-status` (build id, installed
identity, base image, uptime, network), `ciuki-logs [list|boot|boot1|boot2|ssh|name]`,
`dir`, `type`, `exit`, `ciuki-update …`, `ciuki-run <program> [args]`
(console relayed, Ctrl-C ends it), `ciuki-ps`, `ciuki-stop <pid|name>`,
`ciuki-screenshot <file.bmp>`, `ciuki-areatest run|start|wait|report|status`
(the area self-test of every inventory row, trial machines only; report
`/Documents/SelfTest/AREAREPORT.TXT`, see `docs/design/area-selftest.md`),
`reboot` (`ciuki-reboot`), `shutdown`, and any `/Programs/<name>`. Only administrator accounts can log in; the kernel
refuses SECRET system paths and writes to SEALED ones as for that
administrator at the console (system files change only through
`ciuki-update`; `ciuki-logs` reads the logs through the administrator log
service), scp and screenshots write under `/Documents` or a profile only, and
`ciuki-stop` never ends a SYSTEM process (design D2).
Passwords are not accepted (keys only; design D4). `scripts/ciuki_deploy.py`
takes `--user CiukiUser --key legacy/local/ssh/lead_ed25519`.

## Version

`config/version.json` is the single source of the CiukiOS version
(`1.0.0-beta.1`; stage and number are derived). `scripts/ciuki_version.py` validates it and:

- `scripts/build_kernel.py` passes `-DCIUKI_VERSION="1.0.0-beta.1"` to every
  kernel object and records `version` in `build/f0/build-clock.json`. The build record and manifest also carry `version_full` (SemVer plus
  `+build.<build id>.g<short commit>`) and `version_display`. The kernel
  logs `CiukiOS <version_full>` on the line after the `Ciuki VMM F0 build <id> - CiukiOS`
  banner (that banner is parsed by `scripts/test/physical.py` and is unchanged)
  and `uname` returns it in `version` (`release` stays the build ID); the desktop
  About window shows the human name `CiukiOS 1.0.0 Beta 1` and full build metadata (header of the Credits tab and
  the General tab).
- `scripts/build_image.py` refuses a kernel built with another version, passes
  `-dCIUKI_VERSION='...'` to the loader (menu title `CiukiOS <human version>: N Normal /
  ...`) and writes `version` in `build/f0/build-manifest.json` (schema_version
  stays 1).
- `VERSION`, `CHANGELOG.md` and `README.md` are written by hand;
  `tests/host/test_version.py` checks that they agree with the file, and that
  `docs/release-notes-1.0-beta.md` and `docs/credits.md` carry the current
  version and identity.

Bump the version by editing `config/version.json` and those three files, then
`make build-full`. Publication of `main` prereleases stays governed by
`config/release-policy.json`.

## Update packages

`docs/design/ciukios-update.md` is the contract. The signing key pair lives on
the development PC: `legacy/local/update-key/update-private.pem` (untracked,
mode 600) and its public half in `config/update-public-key.pem` and
`src/kernel/include/ciuki/update_key.h` (tracked; a machine verifies only with
the key its kernel carries, so a new key means a new image):

```sh
python3 scripts/make_update.py keygen            # once; --force replaces the pair
```

Build a package from the canonical build against the installed base (the base
build's `build-manifest.json`, or the base `ciukios.img` itself), inspect it,
and serve `build/f0/update/` on the LAN when a CiukiOS fetches by URL:

```sh
python3 scripts/make_update.py build --base legacy/local/deploy/installed-manifest.json \
    --image build/f0/ciukios.img              # -> build/f0/update/<version>-<identity8>.cup
python3 scripts/make_update.py inspect build/f0/update/<file>.cup
python3 scripts/make_update.py serve --port 8080     # binds the LAN interface; LAN clients only
```

Large files that changed little (`/System/DOS/UNIFIED.IMG`) ship as CDL1 byte
deltas (`file patch`, docs/design/ciukios-update.md 3.4) when the installed
image's bytes are at hand and its kernel reads patches; a volume short of room
gets the update split automatically (`--budget`, the free bytes of the system
volume before the upload):

```sh
python3 scripts/make_update.py build --base legacy/local/deploy/installed-manifest.json \
    --base-image <installed ciukios.img> --budget 116000000 --image build/f0/ciukios.img
    # -> <version>-<identity8>.cup, or -1of2.cup, -2of2.cup with their .state.json
python3 scripts/make_update.py inspect <file>.cup --base-image <installed ciukios.img>   # checks every patch
```

Release tooling (fx-updatedist, `docs/design/ciukios-update.md` 14.2-14.4). The
commands only write the local `--out` directory; nothing is uploaded. Each
signing command first checks that the `--key` file exists.

```sh
# 1. A channel's first public ISO: a header-only signed feed, so its computers read "up to date".
#    --first-release states that the channel never had a release (refused when <dir>/states/releases.json
#    lists one, or when the channel already has a feed: then pass --previous-feed <published feed.txt>).
python3 scripts/make_update.py feed-init --channel beta --out <dir> --sequence N --first-release
# 2. Every later release: --previous-feed is the published feed.txt (or the feed-init one).
python3 scripts/make_update.py release --release <release.json> --notes <notes.txt> --out <dir> \
    --sequence N [--valid-days 90] --previous-feed <published feed.txt>   # one package per earlier release and edition,
    # plus <dir>/updates/<channel>/{feed.txt,feed.sig,site.json,notes/} and <dir>/states/ (kept locally)
# 3. Before a feed expires: renew validity and sequence, sign again.
python3 scripts/make_update.py feed-resign --feed <dir>/updates/<channel>/feed.txt --sequence N
```

- The sequence must exceed every earlier feed of the channel (the
  `--previous-feed` and a `feed.txt` already in `--out`); `--force` replaces a
  feed in `--out` but never bypasses the sequence check.
- `release` refuses, naming them, when a version the previous feed updated
  computers to (`to_identity`), or offered a package from (`from_identity`,
  round 3), has no package in the new release (and is not the new release's
  own target): add its installed state to `earlier[]`. A refused release
  leaves nothing in `--out`. Each release adds a row to
  `<dir>/states/releases.json`, which `feed-init` reads.
- Upload only `<dir>/updates/` to the site (`/updates/<channel>/...`).
  `<dir>/states/` is the next release's input and is never published.
- Test feeds use a non-public channel (`qemu`), set explicitly on the test
  computer (`ciuki-update config channel=qemu`); the public channel's
  sequences start above any test sequence, and test feeds and packages are
  deleted after the test.

QEMU update scenarios (fx-updatedist round 3, `docs/design/ciukios-update.md`
14.12): the lead signs the inputs at run time into
`build/test-runs/update-inputs/<scenario>/` (the runner reads only the signed
files, never a key, and deletes them when the run passes), then runs one case
at a time:

```sh
K=legacy/local/update-key/update-private.pem; I=build/test-runs/update-inputs
python3 scripts/make_update.py feed-init --channel qemu --out $I/check --sequence 1 --first-release --key $K
scripts/test/acceptance.sh --suite f9-update --case update-check     # also update-resume, update-install, update-rollback
```

On a CiukiOS machine an administrator installs a root for CiukiOS Update in
the machine trust store with `ciuki-update trust add <root.cer>` (a
drive-letter path such as `E:\ROOT.CER` or a native one; `trust list`,
`trust remove <sha256>`); `ciuki-update stage <package.cup>` takes either
spelling as well. CiukiOS Update never reads a user's personal
Trusted Roots. `ciuki-update repair [channel=<name>] [sequence=<n>]`
repairs a damaged record of accepted feeds for one channel (default: the
configured one): it keeps the channel's last known feed sequence as a
floor, the highest of the record itself, what the kernel saw since the last
start and the stored last feed (`C:\SYSTEM\UPDATE\FEED.TXT`) when that is
the channel's signed feed. It first prints what it recovers (`floor=<n>` or
`floor=unknown`, `record=damaged|sound`). `sequence=` (the `sequence` line
of the last feed published for the channel) is used only when the floor is
unknown (`repair=refused` without it); it never raises a known floor
(`given=<n> used=no`). A record line that names no channel is removed only
by a repair of the configured channel, or while that channel's floor is
known; otherwise the repair asks to repair the configured channel first.

On CiukiOS (administrators): `ciuki-update stage <package.cup>` verifies the
signature and every file hash and arms the apply for the next start;
`ciuki-update status`, `confirm`, `cancel`, `rollback`, `trial on|off`. The
boot log prints `[update] identity=... base=... applied=... rollback=...` at
every start; the Startup menu's `0. Previous CiukiOS version` restores the
rollback set, and the loader does it by itself after two failed starts of a
new version (Last Known Good).

The whole trial cycle from the PC, once the SSH lane's server and the lead key
are on the machine (`legacy/local/ssh/lead_ed25519`):

```sh
python3 scripts/ciuki_deploy.py --host 192.168.1.23 --base build/f0/build-manifest.json   # first time
python3 scripts/ciuki_deploy.py --host 192.168.1.23                                      # afterwards
python3 scripts/ciuki_deploy.py --host 192.168.1.23 --base-image <installed ciukios.img> --budget 116000000
```

It builds, pushes (`scp`), stages, reboots, waits for SSH, verifies
`identity=`, confirms, and collects the logs into
`legacy/local/physical/<identity>/deploy-<timestamp>/`; one line says
`deploy OK ...` or `deploy FAILED ...`, and `legacy/local/deploy/journal.jsonl`
keeps every deployment.

Host tests: `tests/host/test_update_package.py` (package build, openssl
signature, the kernel's parser and BearSSL verifier, CDL1 patches of a
UNIFIED.IMG-like disk image through the kernel's decoder, the budget split),
`tests/host/fs/test_update_apply.c` (every device event of staging, apply and
rollback cut once), `tests/host/bootstat_test.c` and `test_startup_menu.py`
(the loader's Last Known Good count and the menu item), all in
`scripts/test/host_kernel_tests.sh`.

## Boot tokens, the splash bar and the 2D indicator

The image's `BOOT.CFG` is a line of exact tokens that the loader copies for the
kernel (default `safe=0 serial=1`). The ones a hardware trial uses
(details in [boot modes](boot.md)):

| Token | Effect |
| --- | --- |
| `serial=1` | kernel log on COM1 as well as on the disk (`C:\SYSTEM\LOGS`) |
| `safe=1` | safe mode (no optional drivers) |
| `usbscan=0` | keeps the first USB enumeration, stops the periodic rescans (f1-87 diagnostic) |
| `ecpoll=1` / `ecpoll=0` | ThinkPad EC volume poll: off by default since f1-100 (each EC transaction costs the T23 two 2.1 ms SMIs); `ecpoll=1` restores the 1 Hz poll for diagnosis, `ecpoll=0` keeps it off and wins. The disk log counts the transactions (`[ec] thinkpad io= transactions=`) and `[kernel] smi` shows the blackouts. A planned change (f2-96) polls the EC every 2 s so the hardware volume keys reach the mixer |
| `accel=0` | disables native 2D drivers (`reason=boot_disabled`) |

The splash screen shows the original Ciuki photograph with a progress bar
under it. Since f0-55b the bar starts with the sweeping segment centred on the
first frame, the phases reported before the first paint are applied, and the
console worker is woken by its own 40 ms timer (priority `SCHED_FOREGROUND + 2`
while the splash is up); it appears as at most 14 serial records
`[console] splash phase=<n> permille=<p>`. Under QEMU TCG the phase reports
still arrive in a burst, so judge the bar on the T23 or by the record count
(`handover updates=15 claims=17` on the third image).

Under the bar the splash prints the 2D engine state (f1-97, f2-92):
`2D engine: NO (<reason>)` when the accelerator was refused, `2D engine: OK
(drawing: software)` while the engine is ready but has not drawn yet and
`2D acceleration: YES` after it has drawn a presenter request. The tray
notice and the log say the same: `[accel] summary accelerated=<0|1> driver=
reason= used=<0|1>` and `[desktop] accel fills= copies= writes= fallback=
frames= lfb_bytes=`. What to read after a T23 trial (dev diary 2026-10-22-06):
`[accel] summary ... used=1` with `[desktop] accel copies>0`, `[net] dhcp
state=bound ip=...`, `[usb-storage] bind ... max_sectors=128`, `DFV2 IFS
active` with a DOS game and `[sched] desktop_share` during the game.

## NTFS host fixtures (f4-03)

Install ntfs-3g's `mkntfs`, `ntfscp`, `ntfsls`, `ntfscat`, `ntfstruncate`
and `ntfsinfo`, plus its shared `libntfs-3g`. No root privileges or filesystem
mounts are required. The library is used only by the generator for mkdir,
unlink, interleaved writes and DOS aliases, which the installed CLI lacks;
it is never linked into the Ciuki kernel.

```bash
python3 scripts/test/ntfs_fixtures.py --out build/host/ntfs
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests/host -p test_ntfs_ro.py -v
```

The test creates fixtures when the generator changes; cached inputs must match
their SHA-256 manifest. It compiles the production parser for the host and
runs a separate ASan/UBSan walk. Listings and streamed file hashes come from
independent ntfs-3g tools, including the >4-GiB file (no whole-file allocation).
A second generation verifies deterministic image hashes and is deleted.
`--entries` accepts 1000–10000; the canonical host set uses 2048 entries in
one directory. Images, temporary inputs, binaries and manifests stay under
`build/host/ntfs/`; the generator refuses output outside a build subdirectory.
Delete that directory when its investigation closes; tests regenerate it.

These are generated nonboot data volumes, separate from the canonical Ciuki
image. Bounds, refusal reasons, license references and qualification limits
are in [F4 acceptance, f4-03](design/f4-acceptance.md#f4-03).

### NTFS through the VFS (f4-04)

The generator also builds the `names` (names the VFS folds differently or
cannot hold, a DOS alias for a non-BMP name) and `attributes` (hidden, system
and read-only bits) kinds, and accepts a subset for QEMU cases:
`build(out, only={"clean"})` makes just that kind and the base it derives from.
`disk_image()` wraps one volume, byte for byte, in an MBR disk with a single
type 07h partition at LBA 2048 (the volume is not patched; its own
hidden-sectors field stays 0 and the driver ignores it).

```bash
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest tests.host.test_ntfs_vfs tests.host.test_ntfs_runner -v
bash scripts/test/host_fs_tests.sh          # includes the cache layout test
bash scripts/test/host_kernel_tests.sh      # includes the pmm_alloc_contig test
```

`test_ntfs_vfs` compiles `mount.c`, the VFS, `ntfs_fs.c` and `ntfs_ro.c` under
ASan/UBSan and drives the disk through `storage_add_disk`: trees and hashes
against the ntfsls/ntfscat manifest, refusals, unsupported content, large
directory bound, unmount/remount/stale handles, and failure injection at every
device read and at the workspace allocation. `test_ntfs_runner` covers IDE slot
allocation, QEMU drive arguments, the evidence checker and the f4-media
predicates without QEMU.

NTFS write engine (fx-bc-ntfsw, `ntfs_rw.h`; decisions in
`docs/validation/fx-bc-ntfsw.md`):

```bash
nice -n 19 python3 -B -m unittest tests.host.test_ntfs_rw -v
NTFSW_CUT_STEP=1 nice -n 19 python3 -B -m unittest tests.host.test_ntfs_rw.NtfsRwTest.test_power_cut_at_every_write_request
```

It builds `tests/host/fs/ntfs_rw_harness.c` with the library under ASan/UBSan,
runs it on mkntfs images in `build/host/ntfsw/` and reads every result back
with ntfs-3g (`ntfscat`, `ntfsls`, `ntfsinfo`, `ntfsresize --check`,
`ntfsfix -n`, libntfs-3g). The power-cut test cuts every third write request
by default (`NTFSW_CUT_STEP=1`: every request) in four loss modes. The group
`ntfs-rw` of `host_fs_tests.sh` runs the suite.

NTFS `$LogFile` replay (fx-ntfslog, `ntfs_fslog.h`, a port of Linux v6.12
ntfs3 `log_replay`; decisions and every change to upstream in
`docs/validation/fx-ntfslog.md`):

```bash
nice -n 19 python3 -B -m unittest tests.host.test_ntfs_fslog -v
```

It drives the write harness through a few transactions per scenario,
writes the matching NTFS log with `tests/host/ntfs_logwriter.py` (a crash
image at every durable log prefix, logged units at random versions, torn
log tails), replays it with `tests/host/fs/ntfs_fslog_harness.c` (i686 data
model, `-m32`, ASan/UBSan) and checks the result against the committed
state, with `tests/host/ntfs_chkdsk.py`, ntfs-3g and a read-write mount. It
also cuts power at every write and flush of the replay, fails every
allocation and device request once, mutates restart areas, records and
tables, and runs the production mount path
(`tests/host/fs/ntfs_fslog_mount.c`). Work files go to
`build/host/ntfslog/`; the group `ntfs-rw` runs it after `test_ntfs_rw`.

NTFS writes through the VFS, DOS INT 21h and Win32 (round 2):

```bash
nice -n 19 python3 -B -m unittest tests.host.test_ntfs_write_paths -v
NTFSW_CUT_STEP=1 nice -n 19 python3 -B -m unittest tests.host.test_ntfs_write_paths.NtfsWritePaths.test_vfs_power_cut_behind_the_write_back_cache
```

It builds `tests/host/fs/test_ntfs.c` (mode `rw`), `tests/host/dos/ntfs_int21_test.c`
and `tests/host/win32/kernel32_ntfs.c` under ASan/UBSan into `build/host/ntfs-write/`;
group `ntfs-write-paths` of `host_fs_tests.sh`.

`python3 scripts/test/run.py f4-media` (the lead, after the canonical build)
includes twelve `ntfs-*` cases: `clean`, `fragmented`, `names`, `compressed`,
`dirty` and `hibernated` on `qemu-t23` and `qemu-desktop-2002`. A case declares
`{"generator":"mkntfs","kind":<kind>,"seed":1}`; the runner generates that
kind, wraps it in the MBR disk and attaches it as a raw IDE disk named
`ciuki-ntfs` after any FAT fixtures (`mkfs.fat` peers take the lower indices;
one NTFS disk per case, three disks in all, at most two with a CD). The runner
refuses a changed fixture hash and requires QMP block statistics that show no
write or flush on `ciuki-ntfs` during the run. `f4:ntfs-ro run=<8 hex>` is the
selector; with no NTFS partition mounted it records
`not_run reason=fixtures_absent`.

### F4 optical fixtures

`scripts/test/iso_fixtures.py` generates deterministic data CDs, without Rock
Ridge, at ISO 9660 Levels 1–3 with optional Joliet. It fixes timestamps and
ownership, declares source hashes and extracts the resulting image with
`xorriso -osirrox` to obtain independent on-media names, sizes and SHA-256
hashes. Source/extraction scratch trees are removed before it returns. For a
host-only fixture or deliberately malformed root extent:

```bash
python3 scripts/test/iso_fixtures.py --out build/host/optical --level 3 --joliet
python3 scripts/test/iso_fixtures.py --out build/host/optical --level 3 --malformed
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests/host -p test_optical.py -v
```

The fixture image and its manifest remain in the requested build directory.
The production parser/VFS host harness checks all six Level/Joliet combinations,
synthetic multi-extent records, malformed descriptors/extents, stale mount
identities and zero block writes/flushes. Native file and mocked ATA packet
checks are also part of `make test-host`.

The lead runs `python3 scripts/test/run.py f4-media` after the canonical build.
Its eight cases cover lawful Levels 1–3 and malformed media on `qemu-t23` and
`qemu-desktop-2002`. A CD occupies IDE index 3 (secondary slave); at most two
FAT fixtures occupy indices 1 and 2, leaving index 2 as the same-channel ATA
peer. Colliding fixtures are refused. `f4:optical run=<8 hex>` is the runtime
selector, including the loader menu. At the probe's `media_reinsert` ARM the
runner issues QMP eject/change for `ciuki-optical` using the generated image.
It compares both directory/hash cycles against the independent manifest and
checks the fixture image hash is unchanged. Passing run artifacts follow the
runner's ordinary cleanup rules. A missing packet device records
`not_run reason=device_absent`; this does not qualify an optical case.

### Local DOS game payloads (f3-06)

The F3 workload suite (`tests/suites/f3-workloads.json`) runs the owner's own
copies of DOS DOOM and Wolfenstein 3-D. They are commercial files and stay
local: the directories `third_party/Doom/` and `third_party/WOLF3D/` are
ignored by git and never enter `build/f0/ciukios.img`, `UNIFIED.IMG` or a
release (`scripts/build_dos_image.py` and `scripts/build_image.py` refuse a
payload whose name or SHA-256 matches a file there). To declare them, copy
the game files into these directories:

| Workload | Directory | Required files (top level, 8.3 names) |
| --- | --- | --- |
| DOOM (DOS, v1.9 tested) | `third_party/Doom/` | `DOOM.EXE`, `DOOM.WAD` or `DOOM1.WAD` |
| Wolfenstein 3-D (WL6) | `third_party/WOLF3D/` | `WOLF3D.EXE`, `VSWAP.WL6`, `VGAGRAPH.WL6`, `GAMEMAPS.WL6` (and the other `.WL6` files) |

For a case that declares one, the runner calls `scripts/test/dos_fixtures.py`
inside that run's directory under `build/test-runs/`: it builds a private
DOS VM image with the `UNIFIED.IMG` geometry (the DOS system read back from
`build/f0/dos/UNIFIED.IMG` and checked against its manifest, plus the game
directory as `\DOOM` or `\WOLF3D` and a generated `\DOOM\CIUKI.CFG`), puts it
as `\CIUKIGAM.IMG` on a sparse 160 MiB FAT16 superfloppy and attaches that disk
as the next IDE index. Only top-level regular files with plain 8.3 names
(letters, digits, `_`, `-`) are copied; the others are listed as skipped in
the manifest. Every file is hashed (`redistribution=local-only`, the config
`free`); the probe hashes the same files on the VM's disk and the runner
compares the two. With a directory or required file missing, the case is
`not_run reason=fixtures_absent` and QEMU is not started. A host-only build of
the fixture, for inspection:

```bash
python3 scripts/test/dos_fixtures.py doom build/host/f306-doom
python3 scripts/test/dos_fixtures.py wolf3d build/host/f306-wolf
```

Delete `build/host/f306-*` afterwards (each holds a 160 MiB sparse image).
For an interactive DOOM window with the owner's registered data, attach that
`fixture-0.img` as a further IDE disk of a manual QEMU run (or copy its
`CIUKIGAM.IMG` to the root of another FAT drive on a test PC): a DOS window
(`/Programs/dosbox`) then boots the workload image, with the kernel DPMI host,
instead of the bundled shareware games disk below; type
`\RUNREC.COM \DOOM DOOM.EXE` or `CD \DOOM` and `DOOM`.
The probes are `f3:dos4gw`, `f3:doom`, `f3:doom-sound`, `f3:wolf3d` and
`f3:vm-starve` (also in the loader menu and the F3 sweep, where the game
probes end `NOT_RUN reason=fixtures_absent` without the fixture disk).

### Pre-installed shareware games

Base includes Wolfenstein 3-D, DOOM, Quake and Duke Nukem 3D shareware
and the Warcraft II demo. Only the pinned, approved distributions may be
redistributed (registered data above stays local). Games edition adds twenty
installed DOS shareware/demo titles from the public catalogue; see the
[release notes](release-notes-1.0-beta.md#games-edition-twenty-installed-dos-titles). The original archives are vendored
under `third_party/games/` with their licence documents and an
`UPSTREAM.json` that pins the archive (size, SHA-256, SHA-1, MD5, two
published references) and every installed member:

| Package | Archive | SHA-256 | Installed as |
| --- | --- | --- | --- |
| `wolf3d-shareware` | `1wolf14.zip` (Wolfenstein 3-D 1.4, episode 1) | `cb2a2ef7…59451a8` | `\WOLF3D` (all 12 files of `W3DSW14.SHR`) |
| `doom-shareware` | `doom19s.zip` (DOOM 1.9, episode 1) | `cacf0142…1b486e6` | `\DOOM` (16 files of `DOOMS_19.1`+`.2`, without the DOOM FAQ) plus `CIUKI.CFG` |
| `quake-shareware` | `quake106.zip` (Quake 1.06, episode 1) | `ec6c9d34…7553239` | `\QUAKE` and `\QUAKE\ID1` (all 16 original members) |
| `duke3d-shareware` | `3dduke13.zip` (Duke Nukem 3D 1.3D, Episode One) | `c67efd17…df3d0e` | `\DUKE3D`, original members and Sound Blaster configuration |
| `war2-demo` | `war2demo.exe` (Blizzard's Warcraft II DOS demo v1.20elc, six scenarios; the final electronic release, mirrors classicdosgames.com and dosgames.com agree) | `f837a7d4…028131` | `\WAR2` and its `DATA`, `DEMODATA`, `DRIVERS`, `KALI`, `UTIL` (all 66 files of Blizzard's installer, byte-identical) plus generated `DRIVERS\DIG.INI`, `DRIVERS\MDI.INI` (Sound Blaster 16, A220 I7 D1 H5; the demo reads them in `DRIVERS`) and `WAR2.BAT` (starts `WAR2.EXE`, which uses the DOS VM's VESA BIOS; `UVCONFIG.EXE` and `UNIVBE.DRV` are not needed) |

The image build never downloads: `scripts/build_image.py` calls
`scripts/build_games_disk.py`, which checks each archive against its pins,
unpacks it (ZIP; Apogee's `.SHR` container with PKWARE DCL "implode"
members, decoded by a port of zlib's `blast.c`; Quake's LHA self-extractor
and Blizzard's installer container (`war2demo.exe`) with the pure-Python `-lh5-` decoder and CRC-16 verification), checks every member,
refuses registered data names (`DOOM.WAD`, `*.WL6`, …) and any other
match with the owner's local files that is not a pinned shareware file, and
installs the games inside `build/f0/dos/UNIFIED.IMG`. This is the sole DOS
base in the canonical image, at `/system/dos/UNIFIED.IMG`, with a partitioned
FAT16 guest and the qualified fork/CIUKIDF.SYS. Trailing unused zero sectors
are cut; the VMM reads logical capacity from the validated FAT16 geometry
and supplies zeros beyond the stored prefix. Base keeps its 128 MiB DOS
layout; Games edition uses a 256 MiB DOS volume and a larger outer FAT32
release image, sized from measured allocation and reserve. Licence documents and `UPSTREAM.json` files remain
at `/system/licenses/<package>-<file>`. To build or inspect it alone:

```bash
python3 scripts/build_dos_image.py
python3 scripts/build_games_disk.py
mdir -/ -i build/f0/games/CIUKIGAM.IMG ::/
```

Every DOS window (`/Programs/dosbox`) boots this disk with the kernel DPMI host,
unless the owner's local fixture disk above is attached (it takes
precedence); the f3-06 workload probes use only the local fixture disk.
The F3-18 Quake probe uses the bundled disk directly.
The Ciuki menu's Programs > Games lists "Wolfenstein 3D (shareware)" and
"DOOM (shareware)", "Quake (shareware)", Warcraft II demo and Duke Nukem 3D:
each opens a DOS window titled
after the game, which
types `CD \WOLF3D` and `WOLF3D.EXE` (or `CD \DOOM` and
`DOOM.EXE -config CIUKI.CFG`, or `CD \QUAKE` and `QUAKE.EXE`) at the DOS
prompt once the window has keyboard focus. The same works from Run…: `dosbox \WOLF3D\WOLF3D.EXE`
(`dosbox [--name=TITLE] [COMMAND...]`; letters, digits and `\ . - _ : / = ,`
and spaces). Licence status and the recorded Wolfenstein 3-D bundling decision: `docs/design/f3-acceptance.md`, f3-06 amendment.

The unified DOS image installs FreeCOM as `COMMAND.COM`, built from the
pinned source with prompt notifications for close-on-exit windows. `exit`
closes an interactive DOS Box. A batch stays open at PAUSE and other key
waits until it finishes. Available conventional/XMS memory depends on loaded
devices; use the guest's memory report for the current configuration.

Quake's original `SLICNSE.TXT` and `LICINFO.TXT` also ship under
`/system/licenses/quake-shareware-*`. The native DPMI server and existing
24 MiB shared pool exceed the game's 8 MB minimum/16 MB recommendation.
The default is VGA 320x200, INT 33h mouse and SB16 `A220 I5 D1 H5 T6`.
VBE discovery exposes the firmware mode list in windows and full screen;
a VBE graphics mode set requests the full-screen display path. Research and
requirements: [Quake shareware design](design/quake-shareware.md).

The lead builds once and runs the T23 workload profile, including
`quake-qemu-t23` (or selects that case through the runner's `run_case` API):

```bash
nice -n 19 python3 scripts/test/run.py f3-workloads --profile qemu-t23
```

This case needs no local commercial fixture. It pins all 16 members and
requires changing game frames, native DPMI, 16-bit stereo auto-init DMA5
PCM, keyboard-driven console quit, RUNREC exit and resource cleanup. The
owner must still verify visible gameplay, keyboard/mouse, audible output,
window responsiveness and repeat launch/exit on the T23.

## Test requests

The loader reads the QEMU fw_cfg item `opt/it.alcybercloud.ciukios/test`
(`-fw_cfg name=opt/it.alcybercloud.ciukios/test,string="f0:all run=0000abcd"`).
Grammar: `f0:<probe|all> run=<8 hex> [platform=e500]`; `platform=e500` is
accepted only from fw_cfg and forces the firmware-first input policy. On a
physical PC the loader menu (`P`) accepts the same request. Without a request
the kernel starts the normal desktop and writes enabled serial logging to
COM1 (38400 8N1).

## Physical machines

Write `build/f0/ciukios.img` to an expendable disk with
`sudo scripts/test/write_physical.sh /dev/disk/by-id/<stable-name> [image]`:
it refuses the root disk, partitions and mounted disks, asks for the disk's
exact serial number, writes with `dd`, reads the image back and compares
SHA-256, and leaves a JSON record beside the image. The evidence rules are
in `docs/design/f0-acceptance.md`. For a screen-only run choose `P` in the
loader menu and type `f0:core run=<8 hex>`: every probe but `panic` runs,
then the screen pages through the recorded records (8 s per page) for
photographs. With an RS-232 to USB adapter and a null-modem cable on the
laptop's serial port, `scripts/test/serial_capture.sh <run-id>` records
COM1 (38400 8N1) into `legacy/local/physical/<run-id>/serial.log`; start
it before power-on, then `f0:all run=<run-id>` also covers `panic`.

A user boot (no test request) is what the image's default `BOOT.CFG`
(`safe=0 serial=1`, `DEFAULT_CONFIG` in `scripts/build_image.py`) gives: the
quiet boot of [boot.md](boot.md) to the desktop, with the log on COM1 and in
`C:\SYSTEM\LOGS`. The builder writes `build-manifest.json` beside the image;
a physical run is evidence only for the SHA-256 recorded there, which goes in
the validation record of that test
(`docs/validation/2026-10-11-integrated-image-f0-regression.md`).

### Installed kernel and the complete ELF (fx-6)

`build/f0/VMM.ELF` is the complete kernel (DWARF included, about 15.7 MB) and
stays the file for `addr2line`/`llvm-symbolizer` and the probe-table readers of
the runner tests. The image installs a different file as `/system/VMM.ELF`:
the same ELF through `llvm-objcopy --strip-debug` (about 4.0 MB), made in the
build scratch directory, byte-identical for the same input. Entry point,
program headers, loaded segments and `.symtab`/`.strtab` are unchanged;
nothing at run time reads the debug sections (the kernel does not symbolise
itself; `cdview_verify_volume` compares build-identity bytes through the
PT_LOAD headers, which are the same in both files). `build_image.py` checks
the result against the complete kernel and fails the build when the installed
file is above 75 % of the loader's limit
(`loader_kernel_limit()` reads `0x1000000` from `src/boot/ciukldr/elf.inc`).

`build-manifest.json` fields (schema_version stays 1):

| Field | Value |
| --- | --- |
| `kernel` | path of the complete ELF |
| `kernel_sha256`, `kernel_installed_bytes` | SHA-256 and size of the installed `/system/VMM.ELF` (equal to its `payloads` record; the file the CD and the Hardware Report quote) |
| `kernel_full_sha256`, `kernel_full_bytes` | SHA-256 and size of the complete ELF (the value `build-clock.json:kernel_sha256` binds) |
| `kernel_loader_limit` | the loader's kernel file limit in bytes |

`/System/BUILD.TXT` carries `kernel_elf_sha256=` (installed kernel, the one on
the disk) and `kernel_full_elf_sha256=` (complete ELF; the Hardware Report
ignores keys it does not know). `build_cd.py` compares `build-clock.json`
with `kernel_full_sha256` and copies both hashes into its build record.
Host tests: `tests/host/test_image_kernel.py`.

### Installed programs without debug sections (fx-12)

The same rule holds for every native ELF the image installs (`/Programs/*`,
`/System/Win32/w32srv`, `/System/Win32/shell-launch`, NetSurf, TinyCC, Lua, the
SDK test programs) and for `/Programs/setup` on the Setup CD:
`strip_payloads()` in `scripts/build_image.py` replaces each little-endian
ELF32 executable (ET_EXEC/ET_DYN with program headers) by its
`llvm-objcopy --strip-debug` copy in the build scratch directory
(`.image-strip-*` beside the image). `strip_elf()` checks every copy against
the complete file: same type, entry, program headers and header fields except
the section table, byte-identical file-backed segment bytes, no `.debug*`
section left (`.symtab` stays). The `build/apps/...` outputs keep the complete
files. Relocatable objects and archives (SDK `.o`/`.a`), PE files and data are
not touched. Measured on the current `build/apps` outputs: the on-disk programs
shrink from 57.1 MB to 14.1 MB (NetSurf 13.5 MB to 2.9 MB; `/Programs/setup`
on the CD 2.45 MB to 0.62 MB).

Consumers use the installed bytes: `payloads` records (hash and size read back
from the final disk by `check_payloads`), the app-gate `P path sha256` lines
(`application_provenance`, written after stripping), `build_cd.py`
(`stage_payloads` verifies the disk's files against the manifest; the Setup
program is stripped and `setup_program_sha256` is the installed file,
`setup_program_full_sha256` the complete one). `build-manifest.json` gains
`native_elf`: per stripped file `path`, `full_sha256`, `full_bytes`,
`installed_sha256`, `installed_bytes`. The per-file `elf` evidence under
`lua`/`desktop`/`tcc`/`netsurf` still describes the complete build outputs.
Host tests: `tests/host/test_image_native_strip.py`.

### Symbol map of a build (fx-gamesquit round 3)

The image build writes `symbol-map.json.gz` beside the image (build output,
never inside the image), so the address profiles a trial machine logs can be
named against that build's own binaries. One record per module the build
produced: path in the image, kind (`kernel`, `pe`, `elf`), load ranges and
symbols as absolute addresses. Format and parser: `scripts/symbol_map.py`.

- Built-in PE DLLs and programs: `make apps` links every PE with
  `LINK=/map` in the environment (`apps/build_apps.py`; lld-link prepends
  `LINK` to its command line as MSVC link.exe does, so a recipe's own
  `/map:<file>` still wins). Each link leaves `<output stem>.map` beside its
  PE (`opengl32.py` keeps its own in `opengl32-objects/`). The PE bytes do
  not change. A map is used only when it describes the same link: preferred
  load address, timestamp (unless a `/brepro` "Repro mode" map) and every
  exported address of the PE present in it. Otherwise the PE's export table
  is used and the record says `symbols_from: exports`.
- The cached Wine "upper" DLLs and programs (`scripts/win32/wine_upper.py`,
  fx-gamesquit round 4): every link of the recipe adds
  `-Wl,-map:<cache>/pe/<stem>.map` (recipe field `map`; winegcc passes the
  option to lld-link unchanged). The map is a side file, so the PE hashes of
  `config/wine-upper.json` do not move, but the recipe key does: the first
  `make upper` after the change rebuilds the set once. `upper_dlls.py` copies
  each map beside its staged PE, where the symbol map finds it. Until that
  rebuild, and for the other cached Wine lanes (`wsh.py`, `wine_help.py`,
  `wine9_d3d.py`), the records stay `symbols_from: exports`.
- Native programs and services (ELF32 ET_EXEC, all at 0x400000): their
  `.symtab`, which `--strip-debug` keeps.
- The kernel: the complete `build/f0/VMM.ELF`.
- `identity` is the installed identity (the SHA-256 of the image's
  `/System/SFC.LST`, the value `ciuki-update status` reports and the name of
  the deploy's log folder `legacy/local/physical/<identity>/`).
- `scripts/ciuki_deploy.py` copies the map into each deploy log folder it
  collects (`deploy-<timestamp>/symbol-map.json.gz`) when the map's identity
  is the deployed one; the journal's `symbol-map` step says `copied`,
  `other-identity` (an intermediate part of a split update, or a newer build)
  or `absent`. For an image written with `dd`, copy the map from beside that
  image yourself.

Resolving a trial's profile records (`[3d] prof` 4 KiB pages and `[3d] prof64`
64-byte lines of a present-lease holder, Win32 games included, and `[fault] ...
eip=`):

```bash
python3 scripts/symbol_map.py profile --map legacy/local/physical/<identity>/deploy-<ts>/symbol-map.json.gz \
    [--identity <hex prefix>] [--pid N] legacy/local/physical/<identity>/net/boot-*.log
python3 scripts/symbol_map.py lookup --map build/f0/symbol-map.json.gz [--program desktop] 703e1234 c052f900
```

An address in 0x400000–0x6fffffff belongs to the program the pid runs
(`[launch-stage] name=<program> pid=<pid>`): it resolves against a native
program of the build, and a Win32 program's own code stays an address. An
export-only module prints the module offset first and the preceding export
only as a hint (`USER32.DLL+0x40dc0 ~EnableWindow+0x2b0`).

A DLL the Win32 loader places away from its preferred base writes one
`[win32] module pid=<pid> name=<dll> preferred=<hex> base=<hex> size=<hex>`
record (fx-gamesquit round 4: `sdk/win32/ldr/loader.c` sends it, the kernel
checks that the range is mapped by that process and writes at most 64 per
process). `profile` applies it to that pid until its `[win32] exit`: the
address resolves against the map's module of that name at its preferred base
and prints `@<actual base>` (`TDLL.DLL!_helper+0x2 @00a10000`), or, for a DLL
the build did not produce (a game's own DLL), `<dll>+<rva>`. By hand:
`lookup --relocated <dll>:<preferred>:<base>:<size> <address>`. Built-ins
always load at their manifest bases, so the record is rare.
Host tests: `tests/host/test_symbol_map.py`, `tests/host/win32/test_loader.py`
(the loader's record), `tests/host/win32/diagnostics` (the kernel's checks).


### Unattended hardware sweep

Before the single canonical build/write, supply a bounded BOOT.CFG containing
ordinary options and this line (choose one eight-hex-digit run id):

```text
safe=0 serial=1
probe=all:sweep run=12345678
```

Use the image builder's existing `--boot-cfg` argument; this changes runtime
configuration, not build-time probe variants. Verify/write/read back that image
once using the existing physical write procedure. Start the serial capture
before power-on. No P entry is required; N/S can cancel the configured request
in the three-second loader window. Normal steps and cold-reopen/cut steps reset
automatically. After an intentional panic or hang, observe the halted screen
for at least five seconds and power-cycle the machine. The cursor continues;
panic at the end of an F0-only sweep requires this recovery boot for SWEEP_END.
Do not edit step/state counters by hand. Completion removes only the probe line.
Read-only cursor refusal leaves evidence on screen and does not reset.

For the `input` and real-desktop `crash-isolation` steps, stay at the machine
and watch for the `[operator]` prompt on screen and serial. The first event
must arrive within 60 seconds. For `input` (f1-34, `criteria=operator`): press
and release A at least ten times, move the pointer, click and release the
left button at least once, then release everything and pause for one second;
the probe stops after the thresholds and one quiet second, or at its
120-second deadline. Loss, duplicates, stuck keys and the input lease are
still checked; typematic repeats from a held key are recorded, not failures;
being present alone does not pass it. For the desktop interaction, press and
release A, move the pointer and click and release the left button within its
normal 15-second window; observe that the desktop redraws. With no first event, only `stimulus` or `interaction` is
`status=not_run reason=operator_absent`; setup/lease, completed isolation cycles
and cleanup keep their verdicts. The sweep counts the incomplete step as
not_run and continues. Physical import preserves this reason and marks
`operator_confirmation_required: true`; a case confirmation cannot turn an
absent stimulus into a pass. Record real operator observations in
`case_confirmations` and keep the existing independent screen/disk evidence.

### Operator safe-mode boot after a sweep

The sweep's `safe` step normally boots with `safe=0`: its durable cursor needs
volume writes. It preserves its observations but records the required subcase,
END and SWEEP as not_run with `reason=safe_mode_not_selected`. It does not
qualify `safe-menu-t23` or `safe-menu-e500`, and the importer does not treat
this absent mode as a failed prerequisite for later cases.

After SWEEP_END, the on-disk `probe=` line has been removed; keep the disk and
the same image. Start a **separate** capture with a fresh eight-hex-digit run id
before powering on. In the three-second `SELECT_READY` window, press **S**
(upper- or lowercase, laptop keyboard or COM1). The loader cancels any configured
probe request, sets safe mode, prints `Safe mode; P for a probe, or wait`
and `L:SAFE=1`, and starts a fresh three-second menu window. Within that new
window, press **P**, type **`f1:safe run=<fresh id>`** (replace `<fresh id>` with
the chosen eight hex digits), and press **Enter** within the selector's
30-second entry deadline. The exact sequence is **S, P,
`f1:safe run=12345678`, Enter**, with a fresh id for each acquisition and no
`safe=1` suffix. The loader passes both the safe flag and the selector to the
kernel, and records `L:SELECT_SOURCE=menu`.

After S, expiry or N boots safe mode without a probe; N preserves the safe flag.
L can still toggle serial logging before P; keep logging enabled for this
acquisition. P alone does not add safe mode, and the ` safe=1` selector suffix
remains QEMU-only. Research and source comparison for the bounded menu restart
are recorded in [the boot contract](design/boot-memory.md#sources); this is the
F1-37 loader flow, with host checks distinct from the lead's QEMU and physical
qualification.

Observe `[safe] Console ready.` and the input/console evidence, then retain the
original serial bytes in that run's own capture directory as `f0.log`. Its
`acquisition.json` must contain the verified image/build identity,
`selector: "f1:safe run=<fresh id>"`, `selector_source: "menu"`,
`operator_confirmed: true`, and `case_confirmations: {"safe-menu-t23": true}`
(or the E500 id), confirming the actual operator observation. Qualification
requires END PASS, `safe_mode=1`, `source=menu`, zero optional activations and
mounts, and working console/input; an operator confirmation cannot replace those
records. A synthetic acquisition exercises the importer but establishes no
physical qualification.

The scoped importer can evaluate the declared physical case by passing it in
the `cases` argument of `physical.import_sweep`, together with the suite's
`physical_cases`. The current `run.py --physical-capture` summary enumerates
only the suite's QEMU `cases`; the lead must route/retain the separate physical
menu case there before the command-line procedure can qualify it. Do not merge
the operator boot into the sweep acquisition or relabel a QEMU safe case as
menu evidence.

Place the serial bytes as `f0.log` beside `acquisition.json` in the capture
folder (copy `serial.log` byte for byte; keep CRLF and UART noise). The JSON
object has the following schema. Inventory fields may contain `"unknown"`
when unmeasured; hashes, selectors, confirmation and build identity must be
verified, never inferred from the importer's current checkout.

| Required key | Value |
| --- | --- |
| `model` | Machine model, string; used for physical target predicates. |
| `unit_identity` | Operator-recorded identity of the particular unit, string. |
| `bios_version` | BIOS version, string. |
| `cpuid` | Measured CPU signature, hex string. |
| `installed_ram` | Installed memory, string with units. |
| `pci_ids` | Array of PCI identity strings, or `"unknown"`. |
| `target_disk_identity` | Identity of the disk written and read back, string. |
| `write_sha256`, `readback_sha256` | Matching 64-character lowercase SHA-256 strings for the exact image extent. |
| `capture_settings` | Serial/screen acquisition settings, string; serial uses 38400 8N1. |
| `operator_confirmed` | Boolean `true`, confirming model/unit and acquisition identity. |
| `build_id` | Exact embedded human build identity, e.g. `abcd67745e5f`; match every kernel banner, including any `-dirty` suffix. `embedded_build_id` is not an alias. |
| `selector` | Initial request, e.g. `all:sweep run=66666666`; alternatively supply `selectors`. |

| Optional or conditional key | Value |
| --- | --- |
| `selector_source` | Multi-boot import defaults to `"cfg"`, single-probe import to `"menu"`. A sweep requires `"cfg"`; damaged boot provenance follows the continuity rule below. |
| `devices` | Optional object declaring the physical configuration, e.g. `{"vga":"none"}`. Every case `device_exceptions` key/value must match explicitly; an absent declaration does not prove an absent device. |
| `machine_variants` | Optional object declaring matching case `fault` or `disk_cache` configuration. Values must match exactly, including all fields of a fault object. Never copy QEMU settings into acquisition metadata without physical evidence. |
| `selectors` | Nonempty array of explicitly approved requests for historical mixed-run captures; replaces `selector`. |
| `panic_observations` | Required to qualify each intentional panic: object keyed by the one-based boot number in the complete capture, e.g. `{"10":{"external_halt_seconds":10,"resumed":false}}`. Halt duration must be at least 5 seconds; `resumed:false` means no spontaneous execution resumed before the power-cycle. |
| `external_halt_seconds`, `resumed` | Legacy single-panic observation, or sweep fallback when no per-boot entry exists. |
| `case_confirmations` | Object mapping suite case ids to boolean `true`; required for operator-confirmation cases. Model confirmation does not confirm a case. |
| `disk_log` | Defaults to `"unavailable"`. Any other value requires `storage_qualified:true`; serial import still cannot replace independent disk/screen checks. |
| `storage_qualified` | Boolean, defaults to `false`. |
| `suite`, `utc_start`, `utc_end`, `image_size`, `build_manifest_hash`, `build_git_revision`, `build_dirty`, `runner_revision`, `external_seconds` | Optional single-probe provenance fields retained in its result; omitted values are `"unknown"`. Sweep import retains the entire acquisition object. |

Metadata is bounded to 128 KiB and sweep captures to 4 MiB.
Never infer an operator observation or checker result from the serial stream.
Import once with:

```bash
python3 scripts/test/run.py f2-all --physical-capture legacy/local/physical/12345678
```

For a historical image, explicitly select its verified hash:

```bash
python3 scripts/test/run.py f2-all --physical-capture legacy/local/physical/44444444 \
  --image-sha256 cb33aec38d502e57b966bca55ab0bad59a90f429b8d841e76ba85f9b93481a09
```

`--image` can locate the current canonical image in another worktree. The
override must match both acquisition hashes; it preserves the current canonical
hash, selected historical hash and mismatch in the summary, and does not relax
build/run/probe verification. It applies only to physical import.

The splitter uses the earliest surviving startup stage in each boot: `L:CPU`
(even if its diagnostic fields lost bytes), `SELECT_READY`, selector provenance,
then the kernel build banner. Later stages in that startup do not split again;
a sequence reset alone never establishes a boot boundary. Import uses original
bytes and CR/LF framing. Research: Python's
[bytes.splitlines documentation](https://docs.python.org/3/library/stdtypes.html#bytes.splitlines)
defines CR, LF and CRLF boundaries; unlike `str.splitlines`, it does not split
at form feed. This preserves the real capture's serial bytes and boot numbering.
Sequence gaps and damaged controller records become per-boot `records_lost`,
sequence ranges and original damaged bytes in hex. If an envelope is damaged,
the loss count is at least the number of unusable records; no missing identity
or sequence is invented. Such boots remain unqualified; duplicate/decreasing
sequences and identifiable wrong identities refuse
the acquisition. The anonymous host fixtures retain original controller,
startup and console lines; the earlier fixtures omit unrelated diagnostic
lines, and the historical fixture keeps only boots 1, 10 and 33. The local
`77777777` fixture retains all 35 boots byte for byte; its ignored `f0.log`
is not published, and the real-capture tests skip when the log is absent.

An intact `L:SELECT_SOURCE=cfg` retains the existing provenance rule. A damaged
value such as `fg`, or a damaged marker such as `L:ELECT_SOURCE=cfg`, qualifies
only when the immediately previous verified sweep boot has the same run id
and phase and the intact `probe=sweep event=BEGIN step=<n>` advances by exactly
one. A repeated step qualifies only for the same two-boot probe (`fat-write`,
`mount-crash`, `bootlog`) after its prior reboot/cut ARM. A completely missing
line additionally requires a damaged controller record or a sequence gap
starting at 1. Import retains `provenance: "damaged"`, the raw line and its
hex bytes (null if absent), and `provenance_inferred_from: "sweep continuity"`
in `boot_evidence`. Without continuity, that boot's results remain
`not_run reason=provenance_damaged`. An intact alternate source (`menu`,
`fw_cfg`, `none`), or a clean boot missing provenance, refuses the acquisition.
Record loss still prevents qualification even when provenance is inferred.

Cases requiring an undeclared or different physical device/machine variant
are listed separately by `device_exceptions_not_applicable` and
`not_run reason=device_exception_not_applicable:<key>=<value>` in the summary's
case entries. For example, `video-fallback` requires `devices: {"vga":"none"}`;
a T23 with an LFB does not satisfy its QEMU text-mode predicates. Matching
acquisition declarations enable the unchanged predicates; they do not supply
missing operator, disk or screen evidence. Inapplicable variants do not block
later cases as failed prerequisites. Sources and implementation comparison:
[QEMU invocation](https://www.qemu.org/docs/master/system/invocation.html)
defines the VGA/serial absence and host block settings used by run.py;
[Python bytes.splitlines](https://docs.python.org/3/library/stdtypes.html#bytes.splitlines)
supports retaining the original damaged loader line bytes without text repair.

The command imports only and writes one profile=physical summary at
`build/test-runs/<suite>/summary.json`. Each case retains direct
`evidence_outcome`/`evidence_reason`, original sweep completions and
`not_run_reasons`, plus the prerequisite decision used for its qualification
`outcome`. A failing prerequisite marks subsequent cases not_run while keeping
their direct results. The sweep's reported totals are retained separately;
they are not a claim that suite predicates or physical qualification passed.
Exit 0 means all cases qualify and the sweep completed, 1 means evidence was
imported with failed/not_run cases or an incomplete sweep, and 2 means refusal.
Missing
fixture/disk checker/screen/operator evidence remains not_run. The normal sweep
safe step is `not_run reason=safe_mode_not_selected`; dedicated safe menu
qualification uses a separate acquisition as described above. QEMU suites remain unchanged; the lead
can run `python3 scripts/test/run.py sweep-smoke` to traverse F0 on one bounded,
reused overlay under -no-reboot and recover its final panic.
