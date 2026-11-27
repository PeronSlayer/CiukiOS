# K2 integration

Directive: `docs/directives/fx-kmod.md`, final integration round. Research
checked on 2026-11-26 (local `date`: 21:42 CET), before implementation.

## Sources and implementation decisions

- The owner's Windows 98 Resource Kit, read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc24_3.htm`, lines 155–165,
  offers Disable in this hardware profile by hardware type and allows a
  restart. Remove the boot-critical `-EACCES` exception; retain the existing
  Device Manager confirmation and restart path. Safe Mode ignores profiles.
- [Microsoft, dynamically loadable VxDs](https://techshelps.github.io/MSDN/TECHART/html/msdn_dynvxd.htm),
  sections SYS_DYNAMIC_DEVICE_INIT/EXIT: initialization runs once per load;
  final cleanup belongs to the driver. The add-in family therefore has a
  manifest stub, a pinned binding, guarded calls, a busy-session refusal and
  final release of its mappings, claims and owner allocation. Its relay
  returns to the primary display before resource withdrawal; it never owns
  the desktop's VBE mode. The individual DDK S3505/S2512 mirror pages were
  unavailable through the web reader; the accessible Microsoft article and
  the local Resource Kit were checked directly.
- [Linux v6.12 module build documentation](https://www.kernel.org/doc/html/v6.12/kbuild/modules.html),
  module versioning and multiple-source modules: keep the existing export
  versions, schemas and single family object boundary, adding a schema for
  add-in providers. This is a kernel-private class; Device Manager maps it to
  the existing display class, without a new public syscall record.
- [Linux v6.12 i386 relocations](https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/kernel/module.c),
  `apply_relocate`: R_386_32, PC32 and PLT32 are the supported operations.
  Preserve the loader's existing validation and W^X checks for the new family.

The i740 DDX owner replaces the donor owner inside INTEL.CKM (both define
`i740_driver`); the donor remains historical source covered by its existing
host tests. The narrow historical ViRGE verifier joins S3.CKM without opening
the unfinished historical 3D client admission. No upstream code is vendored
in this round.

Exact verification commands, results, limitations and lead reruns are recorded
in `build/codex/kmod-report.md`, section “Integration round”.

## K2 review follow-up

The review `build/codex/kmod-k2-review.md` requires binding references around
native 3D callbacks, scans of Linux DRM's own callback registries, and refusal
of class-wide rebind while any old binding is pending or quarantined.
[Linux timer teardown](https://www.kernel.org/doc/html/v6.12/driver-api/basics.html#c.timer_shutdown_sync)
requires callback completion and no later rearming for shutdown;
[Linux work cancellation](https://www.kernel.org/doc/html/v6.12/core-api/workqueue.html#c.cancel_work_sync)
waits for callback completion and removes queued work. Keep those guarantees
in the shared layer, track active callbacks as well as queued ones (including
RCU and kthread work), and retain the module whenever a layer record still
names its storage or code. Synchronous deletion remains distinct from final
timer shutdown. These changes use the existing bounded wait/unwind service;
no new kernel panic path is introduced.

The retained owner/module list includes probes that fail before publication.
Both failed probe cleanup and normal unbind wait for RCU and refuse release
while callbacks, extra parent references or the platform IRQ remain. The
failed probe stays unpublished and quarantined; a replacement bind is refused.
The host suite covers both this case and failed final IRQ detach separately.

The family export audit also found that Voodoo uses sleeping mutexes.
[Linux mutex lifetime rules](https://docs.kernel.org/locking/mutex-design.html#semantics)
require the lock storage to survive both owners and waiters. Export the existing
mutex API with a retained-reference annotation, and add `ksync_references` to
the loader's checks. It covers held mutexes, wait predicates/arguments/tickets,
owned queue callbacks and polling dependency objects. Copied lock-order
diagnostics still use their existing forget-on-release policy; they do not
keep a module loaded. The i740 owner uses the exported boot-info accessor,
rather than importing the mutable `g_boot` object.

The full host runner also found a SiS fixture include-path defect: it undefines
Linux macros to exercise the native DDX view, but omitted the freestanding
`sys/ioccom.h` fallback required by the shared DRI helpers. Use Clang's
[`-idirafter`](https://clang.llvm.org/docs/ClangCommandLineReference.html#cmdoption-clang-idirafter)
for that fallback, after host system headers. The production kernel recipe
already includes this header set; its build inputs and artifact are unchanged.

The isolated vmwgfx owner fixture also needs the layer scanner seam and must
expect the adapter's existing render-node open (`linuxdrm_open(..., 1, ...)`),
with primary fallback handled inside the layer. This follows the incoming
adapter implementation and the [Linux render-node contract](https://www.kernel.org/doc/html/v6.12/gpu/drm-uapi.html#render-nodes).
The fixture asserts that the adapter includes the fake layer's retained count.
