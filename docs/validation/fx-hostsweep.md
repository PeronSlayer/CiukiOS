# Host sweep integration fixes

Scope: `docs/directives/fx-hostsweep.md`, on `wt/hostsweep`. Host evidence
and exact commands are recorded in `build/codex/hostsweep-report.md`.

## Sources and implementation decisions

- [Clang diagnostic reference, `-Wunused-function`](https://clang.llvm.org/docs/DiagnosticsReference.html#wunused-function):
  an unreferenced static definition is diagnosed. The optical producer's host
  build has no kwork dispatcher. Compile its drain and cooldown only for the
  kernel or an explicit host drain seam. The ISO and trace fixtures request
  that seam; keep `-Werror` and both deferred-queue/timer regression tests.
- [WG14 N1570, sections 6.2.2 and 6.10.2](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf):
  declarations and textual header inclusion determine each translation unit's
  dependencies. `security_resize_prepare` operates on a process, not a block
  device. Declare it alongside the other internal security operations in
  `ciuki/security.h`, removing the filesystem include from `security.c`.
  This avoids importing physical-address helpers into security-only host
  fixtures. No public SDK or syscall ABI changes are required.
- [Microsoft CSIDL documentation](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  distinguishes stable folder identity from spelling/location. Apply the
  repository's `native-layout-contract.md` inventory rules: desktop timing
  diagnostics, the word startup in a time budget, and ATA command fields,
  logging and comments are references in SYSTEM context, not folder consumers.
  Replace only the five stale fingerprints and classify the ten new lines;
  preserve manifest formatting and occurrence checks.

The directive names no external primary source beyond these contract inputs.
These changes do not alter Windows/DOS semantics or resource-management
limits; no Resource Kit text is copied into the repository.

## Additional fixture integration

The bootmap2 core regression exposed a stale `runtime_init_test.c` ATA
boundary: storage initialization now reads channel identity and Setup install
admission. Supply a channel and a controllable admission result at that
boundary. Assert that both allowed and refused results reach the production
storage snapshot. Keep the existing allocation-failure, idempotence and
zero-write Setup assertions.

The folder-ID literal gate also omitted the resize executable's existing
`retain` classification in `config/native-layout-classes.json`. Its raw FAT
lookup runs before namespace binding and deliberately probes both physical
spellings. The mounted lookup uses the existing compatibility view. Record
this narrow exception in the gate, as for the other pre-bind FAT readers;
do not change executable selection during a host-sweep repair. The real
legacy/native namespace security fixtures test sealing of both spellings
and execution of the original helper through its scoped block grant.

## Sandbox evidence limits

The native executor cut matrices link standalone `-fsanitize=leak`, so
`ASAN_OPTIONS` alone does not control their leak runtime. They reached their
cut/recovery checks but exited with LeakSanitizer's ptrace fatal diagnostic.
[LLVM's standalone LSan initialization](https://github.com/llvm/llvm-project/blob/main/compiler-rt/lib/lsan/lsan.cpp)
reads `LSAN_OPTIONS`; [the common flag definitions](https://github.com/llvm/llvm-project/blob/main/compiler-rt/lib/sanitizer_common/sanitizer_flags.inc)
define `detect_leaks`. The explicitly authorized sandbox subset sets both
`ASAN_OPTIONS=detect_leaks=0` and `LSAN_OPTIONS=detect_leaks=0`; no repository
sanitizer default is changed. The lead must repeat leak qualification outside
the sandbox. The full runner also honors the existing H1/i386 skip flags at
standalone invocations, printing each omitted invocation. Default execution
remains complete, and `--kmod` forwards its options to the module runner.

The serial-peripheral fixture exposed a leaked `g_tsc_per_ms` macro from the
shared PS/2 fixture into its containing translation unit. End the substitution
after including the controller. The unchanged sanitized serial suite passes.

## Hidden test payload placement

Integrated commit `b473a951b23f5bb95bdea31706417fdd88d0afd7` (`fx-isoclean`)
moved test payloads out of the user's Programs view. The image builder and
the production libc controller both name `/System/tests/libc_smoke`; the
desktop's demo launcher names `/System/tests/demo`. Two executable-I/O
boundaries in `tests/host/proc/desktop_test.c` still expected the old Programs
paths. Correct those exact fixture paths against the independent builder and
callers, preserving the write-gate, launch argument and authorization checks.
No payload placement or runtime lookup is changed by this repair.

## Display worker cold-boot fixture

`fx-isofallback` added a durable common runtime marker and per-boot ownership
state. The acceleration-loss fixture clears its fake media at each scenario
but had retained the previous scenario's framebuffer runtime-marker owner.
The next scenario attempted to retire an owned file the fixture had erased,
returning ENOENT and refusing acceleration. A diagnostic run confirmed the
first healthy scenario passed and the next failed before BEGIN in all seven
families. The real kernel starts with fresh static storage (WG14 N1570,
6.7.9); the existing `DISPLAY_ATTEMPT_HOST` boot-reset seam already models
this for other display persistence fixtures.

Use that seam and reset framebuffer runtime-marker/restart state at each
simulated cold boot. Preserve all same-boot recovery, retained-evidence,
storage-cut and retirement assertions. Add a check that a successful worker
owns the 14-byte durable runtime marker. The complete acceleration-loss suite
then passes for seven worker families and six charged owners.

## Canonical target-flag readers

The canonical `CFLAGS` now contains `-ffile-prefix-map={ROOT}=.`. Five host
fixtures extract those assignments through the Python AST, rather than
running the kernel builder, but supplied an empty execution namespace.
[Python's `exec` documentation](https://docs.python.org/3/library/functions.html#exec)
defines the supplied globals dictionary as that namespace. Seed it with the
fixture's actual `ROOT` in the Rage128, AGP, ISO/SATA, 3dfx and rendering-service
readers. Preserve the canonical flags, frame checks, symbol audits and target
object coverage. The Rage128 H1 fallback also honors the existing explicit
sandbox skip flags; its default execution is unchanged.

## Rendering-owner lease bridge

The rendering-owner fixture links real USER display/lease handling through
`render3d_cds_bridge.c`. Its USER visibility boundary always returns false
and no GDI engine is installed. New display handoff and placement calls
introduced two unresolved paint boundaries. Follow the fixture's existing
resident/GDI boundaries: define the missing paint helpers with failure
assertions if reached. This closes the link without inventing paint success
or permitting an untested painting path; the owner, lease, cancellation and
restoration assertions remain unchanged.

The repaired link exposed an outdated lease request boundary: it treated
every nonzero action as acquisition. The live USER caller now uses
`DESK_V3_LEASE_RESTORE`, already specified in `apps/desktop/protocol.h` and
handled by the desktop, for CDS(NULL). [Microsoft's ChangeDisplaySettingsA
documentation](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
defines NULL mode and zero flags as restoration of registry settings. Model
that action with the existing real framebuffer revoke; assert an active
carrier, zero request dimensions and exactly one explicit restore. The
complete owner test then passes, including mode restoration and all cuts.

## Registry implementation under GCC

The full-screen startup fixture compiles the registry implementation using
GCC with `-Werror`. Seventeen compact guarded/unguarded statement boundaries
in `sdk/libreg/registry.c`, `storage.c` and `transport.c` trigger
[`-Wmisleading-indentation`](https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html#index-Wmisleading-indentation).
Separate the following unconditional statement onto its own line. Keep all
conditions and operations, including unconditional offset advancement and
cleanup; no header, protocol, serialization or behavior changes. Do not
change compilers or suppress the warning to make the fixture compile.
The registry functional suite passes its typed/Unicode, limits, interrupted
durable-write and recovery cases. The console-startup rerun passes both the
normal workload and the injected blocking-I/O rejection under the original
three-second bound.

## Extracted process lifecycle declaration

The latency fixture extracts `proc_interrupt`, `stop_threads` and `proc_stop`
but supplied only the older optional play-observer declaration. The current
stop function also references `resize_program_stopping`. Retain its exact
production weak declaration in the generated include, following [GCC's weak
attribute contract](https://gcc.gnu.org/onlinedocs/gcc-14.2.0/gcc/Common-Function-Attributes.html#index-weak-function-attribute).
Keep the real stop code and optional linkage; no replacement hook or success
stub is introduced.

## Power-ending fixture clock

The power-ending fixture now exercises session creation and its new
`created_ms` timestamp. Its clock was a private `fake_ms`, leaving the
security unit's weak `g_ticks` reference unresolved. `nm --undefined-only`
confirmed `w g_ticks`; ASan located the null read at the timestamp assignment.
The [ELF gABI symbol-binding rules](https://gabi.xinuos.com/elf/05-symtab.html#symbol-binding)
specify the zero value of unresolved weak symbols. Expose the fixture's
existing simulated millisecond clock as the correctly typed `g_ticks` and
use it for the same power timing operations. Preserve the real-clock deadline
scenario and all rights, shutdown, timing and session-lifecycle assertions.

The SSH signal-runtime fixture is another explicit i386 execution gate: six
freestanding units compile/link, then its raw `int 0x80` path exits with
SIGSYS in the sandbox. [Linux's seccomp documentation](https://docs.kernel.org/userspace-api/seccomp_filter.html)
describes that signal for filter kill/trap actions. Honor the existing skip
flags after linking, retaining all compilation checks and default execution.
The rerun passes 29 tests and reports this one runtime exclusion.

PCMCIA has the same i386 runtime limitation. Retain the target compilation
and both links; when the existing skip flags are explicit, report both
unexecuted i386 binaries and invoke the script's existing supplemental
`--native-model` mode. That mode also runs its native syscall and ATA checks.
The i386 runtime remains required outside the sandbox; default behavior and
the existing compilation/sanitizer flags are preserved.

## Four stale G30 frame pins

The accepted CardBus integration (`7e9c8f5c5`) adds the tenth device class,
PCMCIA socket. The old G30 pin commit `eb5cf2af7` has nine classes.
`docs/design/pccard-cardbus.md` records the class rows and resulting tree
scrolling; the owner's read-only Resource Kit `wrkc24_2.htm` lists PC Card
sockets in Device Manager and PCMCIA Socket in Hardware Types.

All functional assertions pass. Four of 28 captures differ: the hardware
class list and three Device Manager/dialog views. A scratch-only replay
with the old nine-class count reproduces all four old hashes exactly.
Current-ten-class/old-nine-class comparison confines the Device Manager
differences to its right scrollbar; the class-list difference is the new row
and its scrollbar. Pixel counts and half-open boxes are recorded in the
implementation report. Refresh those four pins and retain all 28 strict
comparisons; the normal test then passes. Runtime UI, theme, identity assets
and ABI headers are unchanged. Diagnostic captures are removed after recording
the evidence.

The completion suite has the same stale Device Manager background in three
of its twelve printing captures: `cp-device-manager-print`, `cp-report-all`
and `cp-report-choice`. The nine-class replay also reproduces these three
old hashes exactly. Differences are confined to the right scrollbar (boxes
and counts in the report); refresh only these pins. The printing, report
scope, cancel, spool, failure and keyboard assertions and all twelve exact
captures then pass. The date/map tests already pass unchanged.

## Form-policy source preparation

The startup-disk form-policy fixture assumed an earlier browser build had
populated `build/external/netsurf-all-3.11`. The local archives already match
all six size/SHA-256 pins, but that extracted source tree is absent. Load
the existing NetSurf recipe through [`runpy.run_path`](https://docs.python.org/3/library/runpy.html#runpy.run_path)
and call its verified `sources()` before selecting the original form source.
This prepares pinned local inputs and does not invoke its build entry point.
Keep the original upstream-body negative control and patched GET/POST policy
and cleanup assertions. The focused case passes; the other three startup-disk
cases pass unchanged. No source version or archive pin changes.

## Logon target link prerequisite

The i686 logon-frame test depended on `build/apps/desktop/libdeskui.a`, absent
in a fresh worktree. Following the existing Setup target-link test, compile
the canonical `build_desktop.py` toolkit/protocol/compositor/theme units into
a test-private archive. Use the pinned SDK compiler and archiver, preserving
strict ELF, undefined-symbol and compositor/SDK symbol checks. The [archiver
manual](https://sourceware.org/binutils/docs/binutils/ar-cmdline.html) defines
indexed deterministic archives (`rcsD`); recreate the archive to exclude stale
members. This prepares target objects only, without an OS image build.

## Address-space benchmark task binding

Integrated `fx-q3fps4` (`15b19ffe4200bc8daed748598a535727e750890e`)
replaces the process thread-table scan with the published task/thread
back-pointer, validated against the slot. The benchmark still installed only
the thread-table entry, so direct address-space copying succeeded while
`copy_to_user` correctly rejected the absent current process. Populate the
existing task field and assert the resulting process/thread identity; clear
it at teardown. Keep all copy operations, extent counts and data assertions.
This repairs fixture initialization (WG14 N1570 6.7.9), with no process lookup
or security behavior change.

## Raw-disk namespace teardown oracle

The integrated `fx-isosata` commit
`31e4a9ab209d0925769c3b422ab81b38bdb4f338` expands the existing disk-slot
constant from four to sixteen. `files_attach` reserves every `/dev/ataN`
identity, so the baseline becomes 28 nodes, then 29 after the named lookup.
The teardown fixture already reports all 29 freed and zero live allocations.
Before refreshing the exact output, verify every disk node's name, parent,
kind and slot and assert twelve fixed nodes plus `CIUKI_DISK_SLOTS`. Preserve
all reuse/detach/release checks. No production namespace or ABI is changed;
this is an accepted topology change, not an unexplained allocation leak.

## Instrumented NIC inventory boundary

The IRQ replay's instrumented NIC fixture retains `pci_irq_init`, unlike the
standalone executable's discarded uncalled function. Its registry interface
was missing `registry_pci_set_irq_line`, introduced by the integrated PIRQ
implementation. Add this boundary to the existing fixture inventory, with
the production BDF/vendor checks, line update and ENOENT result. Preserve all
instrumentation and budgets. The dedicated PCI IRQ fixture independently
models the same boundary; no runtime router or interrupt handler is changed.

The later virtual optical-mount target audit used the same empty-namespace
CFLAGS extraction as the earlier five fixtures. Seed its existing `values`
namespace with ROOT as well. Keep all ten target units, canonical flags and
the 4096-byte frame gate; the other three optical mount/frontend cases pass.

## Generated log schema

The ISO self-test found the generated log schema stale after integrated
`fx-ahcieh` (`58bda0133c4838350286f556eaf6c6e42f3fcc17`). The current SATA
recovery record emits `irq=%08x` (`src/kernel/drivers/sata_native.c:460`).
Regenerate with `scripts/gen_log_schema.py`. Decode all old/new tag/key
slices to verify exactly one additional existing hexadecimal pattern for
`ata.irq`; the decimal pattern already exists. All 177 tag flags/templates,
parts, patterns, enums, literals and every other key are unchanged. The large
textual diff comes from offset shifts and line packing. Keep the existing
schema-current and privacy regression checks; no scrubber/generator policy
or free-text allowance is changed.

[WG14 N1570 7.21.6.1 paragraph 8](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf)
specifies unsigned decimal (`u`) and hexadecimal (`x`) separately. The SATA
status field uses the existing hexadecimal class; decimal PC Card IRQ
numbers retain their existing class.
