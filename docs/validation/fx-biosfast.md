# fx-biosfast implementation report

2026-12-10 10:27 CET (clock read with `date -Iseconds` before writing).
Worktree: `/home/peronslayer/Desktop/CiukiDEV/CiukiOS-wt-biosfast`, branch
`wt/biosfast`, parent `9f622ae7f075`.

The host implementation is complete. **The T23 latency targets and removal of
the visible white interval are not yet established.** No QEMU, systemd scope,
image build, Git mutation or diary edit was performed. The supplied directive
was read completely (76 lines, no appended amendments in this copy) and left
unchanged. The prior partial edits were reviewed and completed.

## The three calls and the available measurements

xf86-video-savage 2.3.9 `upstream/src/savage_vbe.c`, `SavageSetVESAMode`
and `SavageGetDevice`, plus `savage_driver.c` `SavageWriteMode`, issue:

| Order | INT 10h input | Purpose | Measured physical split |
| --- | --- | --- | --- |
| 1 | AX=4F14h, BX=0103h, other input registers zero | Query active output devices; CX returns their bits | Not present in boot 162 |
| 2 | AX=4F14h, BX=0001h, CX=mode, DI=catalogue refresh; DX/SI/ES=0 | Select default refresh | Not present in boot 162 |
| 3 | AX=4F02h, BX=mode\|8000h, other input registers zero | Set the mode without requesting a clear | Not present in boot 162 |

For mode IDs 273/276/279, the third call has BX=8111h/8114h/8117h. The Ciuki
transport `ddx.c` `VBESetVBEMode` passes BX unchanged; upstream programs linear
addressing in CR58 afterwards. The explicit reduced-LCD desktop return uses
AX=4F02h, BX=C118h. No call was removed or reordered. A BIOS refresh refusal
remains a BIOS status, handled as upstream does, rather than a transport fault.

Boot 162's cached `[savage-ddx] step=cost op=begin` records span
`bios_ms=830..953`, `ms=874..1024`; the narrower directive sample is included
in that range. `[savage-ddx] step=panel-return` spans `ms=781..986`.
`step=leave_vt` retains `waited_us=40100`. These aggregates do **not** show
three equal ~290 ms calls. No published, comparable T23 vbetool/x86emu timing
was found/used to claim a physical speedup or a panel T1–T5 duration.

The new records provide that missing split on the next trial. Host virtual
clock measurements validate the accounting: `wall_us=143 run_us=143
guest_us=128 monitor_us=10 off_us=5 exits=5 resched=1`, for 128 native VGA
reads and two trapped PIT/61h reads. These are fixture measurements only.

## What changed

- Borrowed DDX firmware calls now grant only their validated mono/colour VGA
  port ranges through the existing worker TSS bitmap. VGA polling reaches
  hardware without a monitor exit per read/write. PIT, PIC, port 61h,
  configuration ports, DISPI and adapter BARs keep their existing policies;
  a borrowed lease does not inherit the full-screen broker's extra grants.
  Scheduling clears the bitmap for other tasks; completion/fault clears the
  native window. Generation checks, deadlines and quarantine remain active.
- Optional internal `xddx_bios_cost` accounting records mutex queue time,
  inclusive V86 entry time, monitor work, explicit scheduled-away/wait time,
  IRQ/exits, trapped I/O and software INT vector/AX/CX/DX. `guest_us` is the
  entry-time residual after monitor/off-time subtraction, including small
  entry/exit/IRQ-prologue costs; it is not an instruction-level profiler.
  `wall_us` also includes mailbox/setup/guard work; `queue_us` covers the
  request mutex, not the worker mailbox. Counts accumulate across panel guard
  repair entries. Invalid requests clear an old result.
- Before begin/SwitchMode/native return, clear the larger old/new frame
  extent through the borrowed framebuffer and any separately claimed EXTRA
  extent. Page-sized fills offer a safe point and check the transaction,
  then drain framebuffer writes. Begin clears at the vgaHWInit callback,
  after SavageSave and before SavageWriteMode, preserving the original
  VGA-plane snapshot; the host checks the saved snapshot exists before the
  clear's alias is mapped. Existing adequate aliases are reused;
  larger aliases validate/extend EXTRA before access. A failed claim/map
  never authorizes clearing through an old smaller mapping. Begin/SwitchMode
  fail before mode programming if clearing fails. Return logs a failed clear
  and still attempts the existing restoration/recovery.
- Keep UseBIOS, panel guards, the reduced-LCD desktop-return condition,
  upstream register programs, and LeaveVT's 40.1 ms explicit waits. Read
  SR01, SR31 and SR54–5B around each mode-class call, preserving indexes and
  locks. Add `delay_us`/`poll_us` to VT records. Split diagnostics into lines
  that fit the ordinary 256-byte logger.
- Regenerate the hardware-report schema and verify that the new records
  survive its filter. The large generated diff is packed-array reindexing:
  patterns 4483→4490, keys 10977→11013, tags/enums unchanged.

No public ABI or SDK header changed: the new record is in the private kernel
XDDX service header. The conditional ABI-oracle/API-reference requirement
therefore did not apply. No code was newly vendored; the Savage gate still
audited external symbols of its included C compilation view with `nm`.
No new `panic()` path was introduced.

## Verification

All host commands ran sequentially, with `nice -n 19`, and under a 900-second
per-command limit. ASan/UBSan stayed enabled; the explicitly requested sandbox
override `ASAN_OPTIONS=detect_leaks=0` was supplied externally. No repository
sanitizer default was changed. H1 gates were not run.

| Check | Exact command | Result |
| --- | --- | --- |
| Savage DDX/platform/broker | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 bash scripts/test/host_kernel_tests.sh --savage-ddx > build/codex/biosfast-savage.log 2>&1` | PASS: register/reference tests, 273/276/279 begin/set/return neutral extents, exact three calls, both panel power states, failure/growth checks, broker; i686 objects, FPU audit, nm duplicate-symbol audit, BSS bound |
| Firmware compile | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I src/kernel/include tests/host/v86_test.c src/kernel/core/apm.c src/kernel/drivers/video/vesa/ddx.c -o build/host/v86_test` | PASS |
| Full firmware suite | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 build/host/v86_test > build/codex/biosfast-v86.log 2>&1` | PASS: 323391871 checks, 0 failures |
| Focused firmware regression | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 build/host/v86_test biosfast > build/codex/biosfast-v86-focused.log 2>&1` | PASS: native=128, trapped IN=2; five exits; timing partition, INT15 CX:DX, task revocation and stale lease |
| Engine owner | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 python3 -B tests/host/test_savage_owner.py > build/codex/biosfast-owner.log 2>&1` | PASS |
| Firmware reset/handoff | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 python3 -B tests/host/test_savage_reset.py SavageResetTests.test_firmware_quarantine_handoff > build/codex/biosfast-reset.log 2>&1` | PASS: 1 test; production reset/quarantine/handoff paths |
| Firmware evidence records | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 python3 -B tests/host/test_firmware_records.py > build/codex/biosfast-firmware-records.log 2>&1` | PASS: 9 tests |
| Existing log/filter suite | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 python3 -B tests/host/test_testerlogs.py > build/codex/biosfast-schema-tests.log 2>&1` | PASS: 14 pre-existing tests, 59.089 s |
| New filter case and final schema | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 python3 -B tests/host/test_testerlogs.py TesterLogs.test_biosfast_records_survive_the_filter TesterLogs.test_irqchain_record_formats_are_the_sources TesterLogs.test_schema_current > build/codex/biosfast-schema-focused.log 2>&1` | PASS: 3 tests, including all new records and final generated schema |
| Schema generation | `date -Iseconds; python3 scripts/gen_log_schema.py` | PASS |
| Final schema check | `nice -n 19 timeout 900 python3 scripts/gen_log_schema.py --check` | PASS |
| Whitespace | `git diff --check` | PASS |
| Parent firmware regression | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 build/codex/biosfast-parent-v86 biosfast > build/codex/biosfast-parent-v86.log 2>&1` | Expected FAIL, exit 1: native=0, trapped IN=130 |
| Parent frame regression | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 build/codex/biosfast-parent-platform > build/codex/biosfast-parent-platform.log 2>&1` | Expected FAIL, exit 134: no alias/neutral extent before the BIOS mode set |

The three-call count and panel power state are preserved invariants; the
parent defects reproduced by the new cases are missing native I/O and missing
pre-clear. The parent comparison uses the actual parent product sources,
not an alternate emulation model. Parent-only compatibility shims let the new
fixture compile; they are unused before the failing frame assertion.

## Sources checked and decisions

- [xf86-video-savage 2.3.9 release](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.gz):
  exact vendored `savage_vbe.c`/`savage_driver.c` read locally; remote release
  and VBE source fetches unavailable. [Upstream driver source mirror](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)
  checked online. Preserve its UseBIOS call sequence, no-clear mode and
  LeaveVT waits. Existing `e91ea99fc`/`a45de6256` and `fx-panelfix.md` were
  reviewed; retain the earlier one-LeaveVT handover and reduced LCD return.
- [Microsoft Q75008](https://jeffpar.github.io/kbarchive/kb/075/Q75008/)
  and [Microsoft DDK Disable_Local_Trapping](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  direct access for the physical display owner, per-VM trapping elsewhere.
  These references describe Windows 3.x enhanced mode. Windows 98 Resource
  Kit chapter 28, local read-only `wrkc28_3.htm`, confirms the continued
  VDD/VxD ownership model; no NTVDM design is substituted.
- [Intel SDM Vol. 1, Dec. 2024, §20.5.2](https://cdrdv2-public.intel.com/843827/253665-sdm-vol-1-dec-24.pdf):
  V86 IN/OUT permissions use the task bitmap, including every byte of a
  multi-byte access. Reuse existing bitmap installation/revocation.
- [VBE 3.0 Function 02h, pp. 40–41](https://www.cs.utexas.edu/~dahlin/Classes/UGOS/reading/vbe3.pdf):
  D15 clear requests memory clearing; D15 set does not guarantee post-call
  contents. Clear our stale pixels before changing geometry; retain the
  upstream request. Host pre-clearing cannot prove what a physical BIOS
  subsequently writes or how an unclocked LCD looks.
- S3 RE046-B, April 1999, flat-panel register section, read from the local
  vendor PDF; [public copy](https://old.vgamuseum.info/images/stories/doc/s3/savage4_registers.pdf)
  unavailable online. SR5D has BIOS setup responsibilities and SR5E/F are
  BIOS scratch; use the existing BIOS/guard sequence, not invented writes.
  This Savage4 reference supplies no measured SuperSavage/T23 T1–T5 times.

Research/decisions were recorded before implementation in
`docs/validation/fx-biosfast.md`, now also containing the host evidence.

## Next trial records

Read each group keyed by `mode`, `fn`, `bx`, in serial order:

1. `step=bios-call`: full input registers, AX status, transport error and ms.
2. `step=bios-time`: wall/mutex queue/inclusive entry/guest residual/monitor/
   off-CPU microseconds and whether native permission was installed.
3. `step=bios-exits`, `step=bios-waits`, `step=bios-int`: VGA traps should be
   zero; timer polling, software waits (INT15 AH86 CX:DX), HLT and preemption
   remain visible. At most four distinct INT-vector/AX pairs are sampled.
4. `step=bios-screen` plus existing `[display] panel_power`: SR01/SR31 and
   SR54–5B around each call. These bracket calls, not every internal BIOS
   power transition. Existing `step=panel-regs` still brackets the complete
   desktop return.
5. `step=blank`: `bytes==wanted`, `error=0`, before the mode set; then
   `step=cost`, `step=panel-return`, `step=leave_vt` and `[display]
   transition-cost`. Compare both same-size and reduced-mode returns.

## Decisions needed and remaining items

**Decisions needed: none for this implementation.** UseBIOS and the upstream
sequence remain in force; no feature was removed to reduce measured costs.

Remaining for the lead:

- Repeat the checks below outside the sandbox with leak detection available,
  and run the skipped H1 integration gates.
- Integrate with fx-modeseam and perform the lead's canonical image/build and
  trial workflow. This worktree supplies no image SHA or hardware evidence.
- Measure the physical three-call split and confirm begin <300 ms and return
  <200 ms. The current boot log cannot establish those targets. Retained
  firmware delays may still dominate; do not treat host virtual times as a
  timing expectation for the T23.
- Observe the white interval and stripes. Stale frame contents before new
  geometry are addressed and host-tested. Which internal firmware power/
  clock step produces the white interval, and whether firmware modifies the
  cleared VRAM, remain unmeasured. Use the new call boundaries/guard records
  and the owner's next trial before declaring the visual defect closed.

Exact external reruns (sequential, without the sandbox leak override):

```bash
env -u ASAN_OPTIONS nice -n 19 timeout 900 bash scripts/test/host_kernel_tests.sh --savage-ddx
nice -n 19 timeout 900 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I src/kernel/include tests/host/v86_test.c src/kernel/core/apm.c src/kernel/drivers/video/vesa/ddx.c -o build/host/v86_test
env -u ASAN_OPTIONS nice -n 19 timeout 900 build/host/v86_test
env -u ASAN_OPTIONS nice -n 19 timeout 900 python3 -B tests/host/test_savage_owner.py
env -u ASAN_OPTIONS nice -n 19 timeout 900 python3 -B tests/host/test_savage_reset.py SavageResetTests.test_firmware_quarantine_handoff
env -u ASAN_OPTIONS nice -n 19 timeout 900 python3 -B tests/host/test_firmware_records.py
env -u ASAN_OPTIONS nice -n 19 timeout 900 python3 -B tests/host/test_testerlogs.py
env -u ASAN_OPTIONS -u CIUKI_SKIP_H1 -u CIUKI_SKIP_I386 nice -n 19 timeout 900 bash scripts/test/host_kmod_tests.sh --group k2-unbind-linuxdrm
env -u ASAN_OPTIONS -u CIUKI_SKIP_H1 -u CIUKI_SKIP_I386 nice -n 19 timeout 900 bash scripts/test/host_kmod_tests.sh --group k2-unbind-radeon-kms
```

## Parent comparison reproduction

Temporary parent sources/binaries were removed after capturing the small logs.
To reproduce, first run the current Savage gate above to produce its link
objects, then regenerate the fixture inputs with:

```python
from pathlib import Path
import subprocess
out = Path('build/codex')
out.mkdir(parents=True, exist_ok=True)
for name, source in [('biosvm', 'src/kernel/vm/biosvm.c'),
                     ('platform', 'src/kernel/drivers/video/s3savage/platform.c')]:
    out.joinpath('biosfast-parent-' + name + '.c').write_text(
        subprocess.check_output(['git', 'show', '9f622ae7f075:' + source], text=True))
test = Path('tests/host/v86_test.c').read_text().replace(
    '#include "../../src/kernel/vm/biosvm.c"',
    '#include "biosfast-parent-biosvm.c"\nstatic bool xddx_native_io;')
out.joinpath('biosfast-parent-v86.c').write_text(test)
test = Path('tests/host/savage_platform_test.c').read_text().replace(
    '#include "src/kernel/drivers/video/s3savage/platform.c"',
    '#include "biosfast-parent-platform.c"\n'
    'static int platform_window(unsigned size) { (void)size; return -ENOSYS; }\n'
    'static int platform_blank(const char *where,unsigned size) { (void)where; (void)size; return -ENOSYS; }')
test = test.replace('int main(void)\n{', 'int parent_fixture_main(void)\n{')
test += '\nint main(void) { setvbuf(stdout,NULL,_IONBF,0); biosfast_cases(); return 0; }\n'
out.joinpath('biosfast-parent-platform-test.c').write_text(test)
```

Exact parent compiler commands used (both exited 0):

```bash
ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I src/kernel/include -I tests/host -I src/kernel/vm build/codex/biosfast-parent-v86.c src/kernel/core/apm.c src/kernel/drivers/video/vesa/ddx.c -o build/codex/biosfast-parent-v86
ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 clang -std=c17 -O1 -g -Wall -Wextra -Werror -DSAVAGE_DDX_HOST_TEST -Wno-unused-parameter -Wno-unused-function -Wno-unused-but-set-variable -fsanitize=address,undefined -fno-sanitize-recover=undefined -I . -I src/kernel/include -I tests/host -I src/kernel/drivers/video/s3savage -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--wrap=savage2d_lease_end build/codex/biosfast-parent-platform-test.c build/host/savage-ddx/port.o build/host/savage-ddx/reference.o src/kernel/drivers/video/s3savage/owner.c src/kernel/drivers/video/s3savage/engine_ddx.c src/kernel/drivers/video/xddx/services.c src/kernel/drivers/video/xddx/vga_mode.c src/kernel/drivers/video/xddx/vgahw.c src/kernel/drivers/video/xddx/resources.c src/kernel/vm/vga_hardware.c src/kernel/vm/virtual_vga.c src/kernel/lib/fmt.c -o build/codex/biosfast-parent-platform
```

## Round 2 (2026-12-10 11:13 CET): review fix

### The review

Codex review of c6f0280fc
(`/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/biosfast-review-103626-2135204.md`),
verdict **SHIP WITH FIXES**, one finding:

> **P2 — Pre-clear can miss the new frame's tail.** `platform.c:468` uses the
> tightly packed prospective size. Upstream rounds untiled pitch to 32 bytes in
> `savage_accel.c:267`.
> - Scenario: enter supported 1400×1050×16 from an 800×600×32 desktop.
>   Pre-clear covers 2,940,928 bytes; the actual 2816-byte pitch requires
>   2,956,800 bytes. 15,872 bytes remain stale when the driver programs the
>   new stride. Begin and SwitchMode are affected.
> - Fix: compute the prospective extent using the upstream pitch alignment
>   before claiming, mapping and clearing it. Add a smaller-desktop → larger,
>   padded-pitch regression. The current biosfast cases use a larger desktop
>   that masks this gap.

The review found no defect in the TSS I/O grant (only 3B0–3BB and 3C0–3DF;
PIT, PIC, 61h, PCI configuration, DISPI and BARs stay outside; revocation on
completion, fault and timeout), the clear's claim/map safety, the unchanged
UseBIOS sequence, or the record lengths. It reran the firmware suite
(323,391,871 checks, 0 failures) and the platform and broker binaries.

### Source and decision

xf86-video-savage 2.3.9 `upstream/src/savage_accel.c` `SavageSetGBD`
(lines 241-268): `lDelta = virtualX * (bitsPerPixel >> 3)`; with tiling
(`!bDisableTile`, 16/32 bpp) rounded to 128 bytes, otherwise to 32 bytes
("Alignment for nontiled mode"). The port's `set_format` makes `virtualX` the
mode's `HDisplay`. `platform_tuple` sizes a mode tightly packed
(`width * Bpp`), and before the mode's `SetGBD` runs (the begin's pre-clear
inside `vgaHWInit`, SwitchMode's `next`, a begin that failed before its
alias) that was the only size known. Untiled widths whose packed row is not a
multiple of 32 bytes are affected: on the trial machine's catalogue 1400x16
(1A0h, 2800 → 2816), 400x8 (141h, 400 → 416) and 720x8 (171h/17Ch,
720 → 736).

### Fix

- `src/kernel/drivers/video/s3savage/ddx.c`/`ddx.h`: new
  `savage_ddx_frame_bytes(d, width, height, bpp)`: the bytes a frame of the
  mode will cover at the pitch upstream `SavageSetGBD` will program (the same
  lDelta rounding, reading the DDX's own `bDisableTile`; a tiled frame covers
  whole 16-row tiles, as Mesa 7.11.2 and `savage3d_owner.c` `target_plane`
  round it). It is only for sizing the clear; the live pitch stays
  `savage_ddx_pitch`.
- `src/kernel/drivers/video/s3savage/platform.c`: `platform_blank` takes the
  next mode (`struct fb_device *`, NULL for none) and sizes both the current
  lease and the next mode with `frame_extent` (the larger of the padded and
  the packed size) before it claims EXTRA, maps and clears. Begin, SwitchMode
  and the native return use it; no register write, no change to the BIOS call
  sequence.
- No ABI, public SDK header, syscall, message number or log record format
  changed (`step=blank` keeps its fields; `gen_log_schema.py --check` passes).

### Host evidence (round 2)

| Check | Exact command | Exit | Result |
| --- | --- | --- | --- |
| Savage DDX/platform/broker gate | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 bash scripts/test/host_kernel_tests.sh --savage-ddx > build/codex/biosfast-r2-savage.log 2>&1` | 0 | PASS: 368 chip/format/BIOS/panel DDX cases now also check `savage_ddx_frame_bytes == savage_ddx_pitch * rows` after ScreenInit and every SwitchMode (tiled and untiled chips, depths 8/15/16/32) and the 1400-pixel padding; new platform case "fx-biosfast round 2 begin and SwitchMode into 1400x1050x16 from an 800x600x32 desktop clear the 2816-byte-pitch frame (2956800 bytes) before the 4F02h"; round-1 cases, i686/FPU/nm/BSS audits |
| Parent, begin case | parent `platform.c` (`git show c6f0280fc:...`) with the round-2 test, then `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 <parent-platform> > build/codex/biosfast-r2-parent-platform.log 2>&1` | 134 (expected) | FAIL at the 4F02h boundary: `biosfast_before_mode` (mapping 2940928 < 2956800) during begin of 1A0h; log shows `step=blank mode=416 where=begin bytes=2940928 wanted=2940928` |
| Parent, SwitchMode case | same binary with `R2_SET_ONLY=1` (begin case skipped) `> build/codex/biosfast-r2-parent-set.log 2>&1`; `gdb -batch -ex run -ex bt` | 134 (expected) | FAIL in `biosfast_before_mode` under `savage_display_set_timing(id=416)` → `savage_ddx_switch_mode` → `VBESetVBEMode(mode=0x81A0)` |
| Kernel compile (exact recipe flags) | `nice -n 19 timeout 900 python3 -B <scratch>/r2_kernel_compile.py > build/codex/biosfast-r2-kernel-compile.log 2>&1` (runs `build_kernel.py`'s module `compile_unit` flags for `platform.c` and `module_port_object('drivers/video/s3savage/build.py')` for the DDX port, frame limit 4096, objects in `build/i686check/biosfast-r2/`) | 0 | PASS; the port keeps `savage_ddx_frame_bytes` (`T`), `platform.o` imports it (`U`) |
| Engine owner | `ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 python3 -B tests/host/test_savage_owner.py > build/codex/biosfast-r2-owner.log 2>&1` | 0 | PASS |
| kmod Savage reporter (links `ddx.c`) | `env -u CIUKI_SKIP_H1 -u CIUKI_SKIP_I386 ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 bash scripts/test/host_kmod_tests.sh --group k2-unbind-savage-reporter > build/codex/biosfast-r2-reporter.log 2>&1` | 0 | GROUP PASS |
| kmod exports | `env -u CIUKI_SKIP_H1 -u CIUKI_SKIP_I386 ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900 bash scripts/test/host_kmod_tests.sh --group kmod-build-exports > build/codex/biosfast-r2-kmod-exports.log 2>&1` | 0 | GROUP PASS |
| Log schema | `nice -n 19 timeout 900 python3 scripts/gen_log_schema.py --check > build/codex/biosfast-r2-schema.log 2>&1` | 0 | PASS (no record change) |
| Whitespace | `git diff --check` | 0 | PASS |

The round-2 platform case also tightens `biosfast_before_mode`: the clear's
own mapping (`linear_bytes`) must cover the checked extent, and the whole
window kept from the earlier lease is seeded with garbage first. Without
that, the parent passed the pixel check because the reservation kept from the
first lease was larger and its tail already zero (seen on the first parent
run; only the `step=blank` log assertion failed).

Parent reproduction: copy `src/kernel/drivers/video/s3savage/` into a scratch
tree with `platform.c` replaced by `git show c6f0280fc:src/kernel/drivers/video/s3savage/platform.c`,
symlink the sibling `src/kernel/drivers/video/*` directories, copy
`tests/host/savage_platform_test.c` and `savage_ddx_test.c` and change the
"fault" case back to `unsigned beyond=linear_capacity+PAGE_SIZE;
platform_blank("fault",beyond)`; compile with the gate's flags and `-I <scratch>`
before `-I .` (the command of the round-1 parent comparison above). The
scratch tree was deleted after the logs were captured.

### Records for the next trial boot

Unchanged from round 1, plus: `[savage-ddx] step=blank ... where=begin|set
bytes=... wanted=...` now reports the padded extent (for 1A0h 2957312, not
2940928).

### Decisions needed

None for round 2.

### Remaining

As in round 1: the T23 latency targets (app mode set < 300 ms, desktop
restore < 200 ms) and the absence of the white interval and stripes are
confirmed only by the next trial log and the owner's view.
