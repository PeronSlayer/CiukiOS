# fx-vesaddx: integrated generic VESA DDX host evidence

Checked 2026-11-16; `date -Iseconds` returned `2026-11-16T17:08:19+01:00`.
Design: [vesa-ddx-port.md](../design/vesa-ddx-port.md), shared contract:
[xddx.md](../design/xddx.md). Exact commands, exit statuses, logs and the
upstream-function mapping are in `build/codex/fx-vesaddx-report.md` in the
assigned worktree. These are host results; no OS image was built or booted.

## Research and implementation decisions

- [VBE Core Functions 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  mode attributes and functions 02h/05h: bank numbers use granularity units;
  D14 selects linear access. Compared with pristine `VESAWindowWindowed`
  and `VESABankSwitch`; retain those upstream procedures for physical banks
  and check VRAM bounds before copying. A bank refusal must stop writes.
- [xf86-video-vesa 2.3.0](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-vesa-2.3.0.tar.bz2),
  whole release, SHA-256
  `8ed85a0e94523539d81d5ae6639fa22ceb1c1e3baf89128915db65d4d2900d7a`;
  [xorg-server 1.7.7](https://xorg.freedesktop.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
  SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`.
  The inventory/view generators verify the pristine files and twelve
  documented view adaptations. Imported server files now live only in
  `third_party/xorg-server-headers`; the old duplicate VBE tree is gone.
- [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
  supplies lifecycle context; exact interfaces come from the pinned 1.7.7
  source. Keep the firmware/native profiles inside one shared service layer,
  one `xddx_services` contract and private combined objects per driver.
- Read-only Windows 98 Resource Kit, owner copy
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc24_3.htm` and
  `wrkc30_3.htm`: shared DIB services/generic recovery and primary VGA
  ownership. These do not prescribe the X ABI or panic implementation.
  DOS V86 sessions and NT NTVDM are unrelated to this kernel BIOS transport.

The lead's 16:08 minimum remains VBE 2.0. Banked DOS leases retain VM RAM
and expose geometry/VRAM metadata with no physical/mapped device aperture.
Normal context parks bank zero for panic; an unsafe/unavailable aperture
leaves serial evidence. The DOS-video lane's overlapping loader/display/
BIOS-VM changes need the lead's integration of physical IDs/pitches with
this banked metadata contract; the separate lane was read, not edited.

## Integrated results

All tests ran sequentially at `nice -n 19`. No sanitizer environment was
changed; existing script policies were retained. UBSan-only runs are
separate evidence and do not establish an ASan/LSan pass.

| Check | Current result |
| --- | --- |
| `test_xddx.py` | PASS, 2 tests: common headers/inventory, canonical i686 objects, no FPU, allowed undefined symbols, `llvm-nm` external-symbol isolation and actual VESA+ViRGE link. VESA exports 17 `vesa_ddx_*`; ViRGE exports 22 `s3v_port_*`; no collision |
| `test_vesa_ddx.py --sanitizer undefined` | PASS, 8 tests. All 10 driver-model groups, banked DOS display leases, windowed fbdev, real-font production console in 8/16/24/32 bits, registry handoff, provenance, target compilation and source rule |
| `test_vesa_ddx.py --dosvm --sanitizer undefined` | PASS, four packed modes with both guest memory models; offscreen flush, retained RAM, no direct aperture PTEs, scanline/display-start pass-through |
| `test_edid.py --loader --sanitizer undefined` | PASS: complete assembled `video_select`, both inventory loops, duplicate/rejected/failed mode queries, full table, text return and VBE 1.2 refusal under x86emu |
| `test_edid.py --v86 --sanitizer undefined` | PASS, 7,757,070 checks, zero failures: window sync, full-screen banked writes, panic aperture, VGA/packed chains, VT/power, firmware failures and quarantine |
| `test_edid.py --target` | PASS, canonical i686 compilation of 21 production units; no image/link build |
| `test_edid.py` default/`--indexed`/`--native`, each with `--sanitizer undefined` | PASS: decoder/panel, RGB332 rendering and both existing native-provider binaries |
| Linear `fbdev_test.c` with fatal UBSan | PASS, 69,648 reference comparisons, zero failures |
| `test_render3d.py` service/scalar-recovery/sampled-scalar methods | PASS, 3 tests including 20,808 exact perspective-recovery oracle cases |
| `test_loader_model` | PASS, 29 tests |
| `test_display_modes`, `test_selftest`, `test_savage_reset`, `test_display_fallback`, `test_accellost`, `test_firmware_records`, `test_boot_modes`, `test_normal_boot` | PASS, respectively 8/13/2/1/3/9/20/17 tests; normal-boot uses scripted fake-QEMU only |
| `test_display_driver_model`, `test_display_driver_names`, `test_lock_levels`, direct `test_dosvesa_pm.py` | PASS, 14/4/4 tests and PM-ROM assertions. Earlier stale ABI-count and generic-name failures no longer reproduce |
| ABI section `host_kernel_tests.sh --abi` | ABI assertions PASS, 4,385 target/native checks, then command exits 1 at LSan shutdown; separately run `abi_devctl_unique.py` passes (112 distinct commands) |
| `gen_api_reference.py --check` | PASS; no public ABI/SDK change in this continuation |

Default ASan/UBSan runs of VESA, DOSVM, loader, BIOS VM, EDID, indexed,
native-provider and linear-fbdev gates exit 1 because LeakSanitizer cannot
inspect sandboxed processes (ptrace). The final VESA model completes all
ten groups with no ASan/UBSan finding; these remain failed default gates,
not sanitizer passes. No leak suppression was added.

`test_s3virge_ddx.py`: 64-bit 1,040 golden digests match, but LSan rejects
runtime exits; 32-bit binaries are blocked with status -31/SIGSYS. Integrity,
soft-float differential, target-object and wiring checks pass. Its complete
runtime gate needs an environment that permits both mechanisms.

`test_kernel_latency` and `irq_work_replay.py` stop at the existing fixture
macro `proc_task_switch` (`kernel_latency_test.c:38`) expanding the later
`process.h:134` declaration. Latency reports one error and one explicit LSan
skip among 16 tests; IRQ replay completes six timer/deferred/shared-IRQ
handler models before PIT compilation fails. Later replay groups do not run.
The production BIOS VM is covered separately above.

## Corrections and measurement

Resolved the two merge-conflicted test files in favour of the shared layer,
retaining this lane's windowed benchmark. The kernel-flags test now builds
through the common recipe and audits the final localized object. The final
VRAM-bank fixture was corrected after ASan found its unbounded full-window
copy; it now models a partial aperture without overrunning host backing.

Presentation worker creation now precedes hardware mode setting. Allocation
failure leaves text mode intact; the focused host fixture also proves reuse
of the sleeping worker after a refused mode set. No new panic path, public
record or memory/time limit was added.

Optimized 800x600 host/model sync benchmark, 300 rounds per workload:

| Depth | Workload | ns/round | Host CPU % at 30 Hz | Bytes/s | Modeled BIOS calls/s |
| --- | --- | ---: | ---: | ---: | ---: |
| 8 | unchanged | 34,942 | 0.105 | 0 | 0.0 |
| 8 | 256-byte change | 57,226 | 0.172 | 7,680 | 115.4 |
| 8 | full | 175,150 | 0.525 | 14,359,680 | 1,800.0 |
| 16 | unchanged | 71,748 | 0.215 | 0 | 0.0 |
| 16 | 256-byte change | 107,614 | 0.323 | 7,680 | 58.5 |
| 16 | full | 334,929 | 1.005 | 28,711,680 | 1,770.0 |

The full workload includes one initial unchanged frame. These timings model
host RAM and BIOS callbacks. Production `window_sync` logs preserve rounds,
written bytes, total/last/max microseconds and TSC calibration for physical
firmware/bus/scheduling measurement; host timings cannot replace that.

## Lead qualification still required

- Complete the merge index/review/commit and reconcile fx-dosvideo's overlap.
  File contents have no conflict markers; no staging or merge command ran.
- Repeat default sanitizer gates with working LSan, ViRGE i386 execution and
  the repaired latency/IRQ fixture; canonical build and acceptance belong
  to the lead. No new display-policy decision is requested.
- On a VBE 2.0+ adapter without linear modes: windowed startup/visible
  desktop, console, mode/depth changes, full DOS VGA/packed/offscreen writes
  and return, colours/DAC, DPMS, suspend/resume and safely parked-bank panic.
  Confirm physical aliases/cache attributes and actual 30 Hz sync cost.
- Confirm first-use PreInit latency, DOS entry/return latency, explicit CRT
  refresh/DDC/panel behaviour, state-save boundary (<8192 bytes), serial
  failure evidence and unavailable-bank panic fallback. No hardware or OS
  image result is inferred from these host models.
