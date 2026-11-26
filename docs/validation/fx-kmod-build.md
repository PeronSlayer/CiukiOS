# fx-kmod K1, lane "build": exports, schemas, module link, manifest, image and update (2026-11-25)

Scope: contract `docs/design/kernel-modules.md` KM2, KM4, KM6 (band guard), KM7
(build side), KM12 (host symbolization), KM14, KM15, KM16. Report with the
verification table: `build/codex/kmod-lane-build.md`. Nothing here was run
against `build/f0`, no image was built, no QEMU ran.

## Sources

- LLVM `llvm-objcopy` command guide (`--dump-section`, `--add-section`,
  `--remove-section`, `--keep-global-symbol`, `--strip-unneeded`):
  <https://llvm.org/docs/CommandGuide/llvm-objcopy.html>. The manifest is read
  with `--dump-section .kmod_manifest=<file>`, which addresses OUTPUT sections:
  that is why `linker.ld` gets its own `.kmod_manifest` output section.
- lld, `-r` relocatable links and linker-script output sections:
  <https://lld.llvm.org/>.
- System V i386 psABI (relocation types `R_386_NONE`/`32`/`PC32`/`PLT32` = 0/1/2/4,
  ELF32 layout): <https://refspecs.linuxbase.org/elf/abi386-4.pdf>.
- Linux kbuild "Module Versioning" and `Module.symvers`
  (<https://docs.kernel.org/kbuild/modules.html>), `kernel/module/version.c`
  (`check_modstruct_version`, `__versions`): the model of `exports.tsv`,
  `.ckm.versions` and `layout_version`.
- clang JSON AST dump (`-Xclang -ast-dump=json`, `clang/lib/AST/JSONNodeDumper.cpp`).
  Measured with clang 23.1.4: the JSON dump prints the message of
  `deprecated("...")` (`DeprecatedAttr.message`), `section("...")`
  (`SectionAttr.section_name`) and `alias`, but NOT the string of
  `annotate("...")`; the text dump (`-ast-dump`) does print it.
- Windows 98 Resource Kit and the Win95 DDK (one entry per VxD, the DDB): as the
  contract cites them; not re-read here.

## Decisions

1. **Marker discovery (deviation from `ckm_export.h`).** The header's scan mode
   expands the markers to `annotate("...")`, whose string the JSON AST does not
   show, so the generator cannot read them. The scan unit
   (`scripts/kmod_exports.py` `SCAN_PRELUDE`) pre-defines the include guard of
   `ckm_export.h` and defines the same five macros with
   `deprecated("ckm_...")`. The compile is `-fsyntax-only`: no code, the attribute
   never reaches an object. `check_marker_header` fails the build if the header
   and the generator ever disagree on the macro names. Cleaner fix for the lead:
   change the `CKM_EXPORTS_SCAN` branch of `ckm_export.h` to `deprecated(...)`
   and delete the prelude.
2. **Type graph.** Declarations from the JSON AST; every size, alignment, member
   offset and enumerator value is a constant the compiler measures in a second
   unit (as `abi_layout_dump.py` does), never computed by hand. The serialization
   follows KM4 exactly (function type with variadic and attributes, records by
   value/pointer/array with kind, size, alignment and every member's name,
   canonical type, offset, bit-field width and array extent, function-pointer
   signatures, enums with size, signedness and constants, typedefs resolved and
   unnamed, opaque structs by tag). Cycles are back references `@n`. Struct tags
   of complete records are not hashed (KM4 lists none); a bit-field's offset is
   covered through the offsets of its neighbours and the record size, because
   `offsetof` cannot name it.
3. **`CKM_EXPORT_AS`.** `kfree` imports resolve to `kmod_checked_kfree` and
   `pmm_free_owned` to `kmod_checked_pmm_free_owned`; `kmod.h` carries both markers
   (the scan includes it; no redeclaration in the generator). The version of an `AS`
   entry is that of the IMPORTED name's own declaration, the type the module was
   compiled against. The replacement is not exported under its own name.
4. **`CKM_EXPORT_RETAINS` pairing.** The build requires a scanner
   `<table>_references` (declared in `kmod.h`) for every table and an exported
   release. `task_create_kernel` pairs with the pseudo release `none`: the task
   ends by itself and the stop path joins it (10.7.1), so a module is not forced
   to import a release it never calls. Registrations whose scanner does not exist
   in K1 (`render3d_init`, `netif_attach`, `net_set_input`,
   `net_bridge_tap_register`, `midi_service_byte`, `dri1_kernel_bind`) are not
   marked: no K1 module uses them and their checks are slot checks of K2-K4.
5. **Schemas.** Pointer members of the root and of the records it reaches
   (depth at most 4): code, string (`const char *`), data (typed pointee), array
   (`CKM_COUNTED_BY`), inline pointer arrays one field per element
   (`attempt_files[0]`); inline records are followed with a dotted path. A `void *`
   member, a pointer to pointer, or an incomplete pointee refuses the build. At a
   ROOT only, every 4-byte integer member (not bit-field, not enum) is a
   `CKM_FIELD_U32` entry (lane loader's request: the manifest agreement of KM9
   step 11 looks `attempt_3d_mask`, `framebuffer_bar`, `match_count` up by name).
   `kmod.h` does not define `CKM_FIELD_U32` yet; the generated file defines it as 5
   when absent. The layout version covers `struct ckm_module_info`,
   `struct ckm_provider`, every root's type graph and the shape of the generated
   schema tables.
6. **Mutable data.** A marked non-`const` object must be on the reviewed list
   (`g_ticks`, `g_cpu_tsc`, `g_tsc_per_ms`, `__stack_chk_guard`). Note for review:
   `g_ticks` and `g_tsc_per_ms` are 64-bit; a read from a 32-bit module can tear.
7. **Libc set.** `KERNEL_LIBC` is exported from the kernel's declaration when one
   is in the scanned headers (`memcpy`, `memmove`, `memset`, `memcmp`, `strlen`,
   `strncmp` in `kernel.h`), otherwise with a synthesized prototype
   (`strcmp`, `__udivdi3`, `__umoddi3`, `__divdi3`, `__moddi3`, `__stack_chk_*`).
   `pmm_free` is exported raw: CIRRUS imports it only through the dead branch of
   the `mm_free` inline; the lead may want `kmod_checked_pmm_free` before K2.
8. **Module link (KM14 steps 3-4).** `ld.lld -m elf_i386 -r`, then one
   `llvm-objcopy` run: `--keep-global-symbol=ckm_module`, `--strip-unneeded`
   (drops local symbols and `STT_FILE` entries, so the bytes do not depend on the
   build directory), the section removals of KM14 step 3, `.ckm.meta` moved out of
   the allocated image (the removal and the `--add-section` of the same bytes) and
   `.ckm.versions` added. `<NAME>.dbg` is the unstripped `ld -r` output. The checks
   mirror `core/kmod_elf.c` (same classification, same run placement), and a test
   compiles the loader's own `kmod_elf.c` and `kmod_manifest.c` hosted and runs
   check, imports, place and the full descriptor/schema/manifest validation on the
   built module.
9. **Manifest.** Packed in Python to the structs of `kmod.h`; modules sorted by
   name; device and companion records carry the global provider index. The same
   bytes are the C array in the input section `.kmod_manifest`. `check_vmm_manifest`
   verifies the output section of a linked kernel (one section, `PROGBITS`, flags
   `A`, bounds equal to the symbols, inside `[__text_start, __rodata_end)` and one
   read-only `PT_LOAD`, magic first) and reads it back with
   `llvm-objcopy --dump-section`. The same function serves the image build and the
   update closure. A file that is not an ELF, or an ELF without the section, is a
   kernel from before K1 (no modules).
10. **Image.** `/system/modules/` joins `SFC_INCLUDE`; module files are
    `/system/Modules/<NAME>.CKM` in the payload map (placed at
    `/CiukiOS/System/Modules` by the layout plan, checked), with a `modules` section
    in `build-manifest.json`; `.dbg` stays out; T1 checks compare the installed
    kernel's manifest with the files read back from the disk. Partition sectors
    10 and 11 are written as zero and checked (KM11, bound by lane attempt). The
    Setup CD takes every payload of the manifest at the same path and verifies each
    against the disk image, so it carries the modules once
    `config/cd-components.json` lists `/system/modules/` under the `system`
    component (done).
11. **Update.** `INCLUDE` equals `SFC_INCLUDE`; `/system/modules/` is not
    deferrable. The closure check runs on every target after defer/split and
    before `write_package` signs (each part of a split and the single package): it
    reads the manifest from the target's own `VMM.ELF`, requires every listed
    module with the recorded size and SHA-256 and no other `.ckm`, fails closed when
    the target kernel's bytes are unknown AND the target carries a module (with no module
    file there is nothing to prove and it warns: existing fixtures have unreadable kernels). The automatic splitter keeps
    `/system/vmm.elf` and `/system/modules/` in the first part (`split_core_pool`).
    `.ckm` joins the restart-only suffixes of `update_restart_path`; note that the
    function already answers "restart" for any path outside its live lists, so
    this is explicit, not behaviour-changing.
12. **Folder ID 90.** `MODULES`, `Y/Modules`, `/System/Modules`, SEALED, machine;
    `FOLDER_ID_MODULES`, the generated `native_namespace_kinds.inc`, the location
    table, the contract table, two entries of the classification manifest
    (`config/native-layout-classes.json`, fingerprints of the two new lines).
13. **Host symbolization.** `symbol_map.py` lists each module with its `.dbg`
    symbols by offset in the RO run (`kind` "ckm"); `lookup` and the log
    symbolizer turn `<NAME>+0x<off>` into `NAME!function+0x..`.
14. **Private build option.** `build_kernel.py --out DIR [--modules-only]` builds
    into a private directory and can stop after the module stage; `build/f0` is the
    default only.

## What remains for QEMU or hardware

See the report. Nothing in this lane touches run-time behaviour except the linker
script (a new read-only section) and `update_manifest.c`.
