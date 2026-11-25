# fx-kmod K1 — loader, unloader and shared services (implementation record)

Directive `docs/directives/fx-kmod.md`, section "Implementation K1"
(2026-11-25 18:44). Contract `docs/design/kernel-modules.md` (rounds 1-3,
accepted). Written 2026-11-25 20:00 by the K1 implementer. Host evidence
only: no QEMU, no image build (directive rules). The QEMU checks for the lead
are in `build/codex/kmod-report.md` ("Implementation K1").

K1 was implemented in six lanes in one worktree. Each lane has its own
record: `docs/validation/fx-kmod-build.md`, `fx-kmod-devmgr.md`,
`fx-kmod-display.md`, `fx-kmod-shared.md`, and the CKA1 lane's
`docs/design/startup-recovery.md` 2.1. This file covers the loader lane and
the integration.

## 1. Where each loader-lane item lives

| Contract item | Implementation |
| --- | --- |
| KM3 descriptor, `.ckm.meta`/`.ckm.versions` records, the manifest blob, the internal API | `src/kernel/include/ciuki/kmod.h`; markers in `ckm_export.h` |
| KM5 + KM9 steps 6-11: ELF, symbols, relocations, relocated descriptor, schema walk, manifest agreement | `core/kmod_elf.c` (pure, hosted-testable) |
| KM7 manifest parse and lookups | `core/kmod_manifest.c` |
| KM9 sequence; KM8 binding handshake; KM10.3 bindings and entries; KM10.4 unbind order; KM10.5 release; KM10.7 scan and checked frees; KM10.8 refusals; KM12 records, symbolization and panic lines; KM6 retired runs; the `kmod` worker queue; KM13 actions | `core/kmod.c` |
| KM9 step 4 file read; KM16 hash-addressed search | `core/kmod_read.c` |
| Kernel glue (VFS, PMM/VMM, ledger, black box, CKA1, policy, worker task) | `core/kmod_platform.c` |
| KM6 band: band last, band runs, 4 KiB leaves, `vmm_kernel_protect`, the `pmm_free` read-only check, `MM_MODULE`, the reclaim step | `core/pmm.c`, `core/vmm.c`, `include/ciuki/mm.h`, `include/ciuki/ledger.h`, `core/ledger.c`, `core/reclaim.c` |
| KM12 panic `group=modules` and module-relative EIP/callers | `core/output.c` |
| KM11 module code only after hangdiag and hungtask | `core/init.c` (`kmod_init`, `kmod_boot_pass`) |
| KM6 protection probe | `probes/probes.c` (`module_text=`, `module_text_writable=`) |
| The lead's QEMU check of unload and reload | `probes/kmod_probe.c`, selector `f6:kmod-cycle` |

## 2. Decisions taken in K1, with their evidence

1. **Hang diagnostics: the second option of KM11.** `hangdiag_start()`
   arms the TCO watchdog with `tco_arm()`, which clears `TCO_EN` in
   `SMI_EN` (`core/hangdiag.c`, "turn_SMI_watchdog_clear_off").
   `smi_attribution_init()` samples `SMI_EN` after the UHCI handoff
   (`init.c`, f1-94). Moving hangdiag ahead of audio would change two things
   on qualified hardware: the SMI attribution's baseline, and the order of
   the TCO arming relative to the USB handoff. So `hangdiag_start` and
   `hungtask_start` stay where they are. The audio and network module loads
   run in `kmod_boot_pass()`, after both have started. The display module
   already loads later, in its marker worker. K1 has no audio or network
   module, so the pass only flushes a deferred CKA1 CLEAR.
2. **The PFN descriptors move to the top of RAM.** `pmm_init` used to place
   the PFN descriptor array at the first fit from the start of NORMAL, which
   is the module band. The array is 24 bytes per 4 KiB page: 4.5 MiB on a
   768 MiB machine, or 1,152 of the band's 2,048 pages. KM6 assumes the
   band is free when the modules load. The array now takes the highest free
   run below the top of RAM, so the band and NORMAL both stay whole. On a
   machine whose NORMAL is all band (under 24 MiB) it stays in the band, as
   before. See `ledger_test.c` `module_band`, `pmm_contig_test.c` and
   `reclaim_test.c`.
3. **Band last includes runs that span the band's end.** A contiguous
   NORMAL request that fits nowhere above 24 MiB may use the band, including
   a run that starts in the band and continues above it. So a whole-NORMAL
   run remains possible.
4. **Relocation entries are checked at step 6**, before anything is
   allocated: types, ranges and symbol indices. Step 10 re-checks them while
   it applies them. The reason values are the contract's. The step number
   in `[kmod] failed step=` is 6.
5. **Module file search.** The loader tries `Y/Modules/<NAME>` first, then
   `/System/Rollback/System/Modules/<NAME>` (`UPDATE_ROLLBACK_DIR` plus the
   folder table's compatibility path). It takes the first file whose size
   and SHA-256 equal the kernel's own record. Either order is safe because
   the choice is hash-addressed; the loader cannot tell a Previous-version
   boot from a normal one.
6. **Calls into module code go through `kmod_plat_call_init` and
   `kmod_plat_call_exit`**, so the host fixtures can trace the load order of
   review 2, finding 4.
7. **`CKM_FIELD_U32` schema entries.** The generator also lists the 4-byte
   integer members of each schema root. The manifest agreement uses them to
   compare `attempt_3d_mask`, `framebuffer_bar` and `match_count` by name.
8. **`framebuffer_bar` in the provider meta and manifest records.** The
   display registry runs `owns()` for a stub before the load, and that needs
   the provider's framebuffer BAR as declarative data.
9. **Checked frees cover `kfree`, `pmm_free_owned` and `pmm_free`.** A
   module's `pmm_free` import resolves to `kmod_checked_pmm_free`. The build
   lane found it exported unchecked: modules reach it through the
   `mm_free()` inline.
10. **Lock-order records.** The scan does not count a module `kmutex`'s init
    site; it is a number, never dereferenced. `ksync_order_forget()` drops
    those records at release, as the 10.7.1 row says.
11. **The `[kmod]` log keys are declared for the log collection's privacy
    filter** (`scripts/gen_log_schema.py`): `name` is a module, `device` and
    `bdf` are bus IDs, and `class` is a word.

## 3. Kernel size, before and after

| Measurement | Before (lead's K0 compile) | After (this tree, private link) |
| --- | ---: | ---: |
| `__kernel_end` (physical) | `0x00c36000` | `0x00c5f000` (+167,936 bytes) |
| Boot-map headroom (required 2,097,152; K1 gate 2,162,688) | 2,887,680 | **2,719,744** |
| `.text` / `.rodata` | — | 9,013,670 / 1,699,216 |
| `.kmod_manifest` | — | 428 |
| `.data` / `.bss` | — | 67,896 / 1,138,688 |

- **Measurement.** The "after" link is
  `python3 scripts/build_kernel.py --out build/host/kmod/kbuild`. It is the
  canonical recipe into a private directory, with `--no-undefined`, the FPU
  audit and the boot-map guard, which passed. The source state is
  `b414bcb9c` plus the K1 working tree.
- **New kernel units.** `kmod*.c`, `keyed_attempt.c`, `task_scan.c`,
  `kmod_probe.c` and the three generated units add 74,759 bytes of text,
  136 of data and 17,573 of bss.
- **Out of the image.** CIRRUS's 11,708 read-only bytes and 268 read-write
  bytes now live in `CIRRUS.CKM`.
- **The rest of the delta** is the built-in side of the class and the shared
  services: the display class, the hand-back and the registry stubs; the
  copied owner and lock-order names (about 7.6 KiB); the Device Manager
  catalogue and the request table.

`CIRRUS.CKM` itself:

| Field | Value |
| --- | --- |
| File | 20,800 bytes |
| SHA-256 | `011402696a3c8e72abd5cdb100bba030cfc36a6bb57bfb0832b21e0c1c6220a6` |
| RO run | 3 pages (11,708 bytes) |
| RW run | 1 page (268 bytes) |
| Imports / relocations | 39 / 411 |
| Exports | 59 |
| Schemas | 3 |
| `exports_version` | `170f2883` |
| `layout_version` | `7d02384b` |
| Band guard | 3 of 1,024 pages |

The hash and the two versions belong to this source state only. The lead's
canonical build recomputes them.

## 4. Host evidence

See the verification table of `build/codex/kmod-report.md` ("Implementation
K1"). In summary:

| Check | Result |
| --- | --- |
| `bash scripts/test/host_kmod_tests.sh` | 24 groups, 0 failed |
| PMM, VMM, ledger and reclaim fixtures | pass |
| `runtime_init_test`, `v86_test` | pass |
| ABI section and API reference | pass |
| Log schema `--check` | pass |
| Changed kernel units with the kernel flags | 34 of 34 |
| App and SDK consumers with `ciuki-cc` | 13 of 13 |
| Mutation checks | 3 of 3 caught |
