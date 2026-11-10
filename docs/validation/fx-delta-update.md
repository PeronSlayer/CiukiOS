# fx-delta-update: byte deltas and automatic splits for update packages

Directive: `docs/directives/fx-delta-update.md` (2026-11-10). Design:
`docs/design/ciukios-update.md` 3.2, 3.4, 4, 6 and 8.

## Problem

The trial machine's 512 MiB system volume had about 116 MB free. Staging a
replaced file needed the package plus twice the payload (`2p + 4 MiB`), and the
apply needed a rollback copy plus a `<path>.cup` temp of every file. So
`/System/DOS/UNIFIED.IMG` (55 MB, of which about 90 KB really changed: the
Italian COMMAND.COM and CIUKISH.COM) could not be updated over SSH. The
2026-11-10 packages were split in three by hand (`--defer`).

The same audit found these defects in the same class:

- **Space checks ignored the real bytes.** Staging measured twice the payload,
  not the bytes it writes. The apply counted the rollback copies and the
  largest temp, but not the permanent growth of the earlier entries.
- **A resumed apply with no room cancelled the package over files it had
  already changed.** The space check then took the "nothing changed yet" path.
- **A rollback manifest that could not be read purged the set.** A read error
  was taken as "another set".
- **An image base did not know `/System/DOS/` or `/System/Web/`.** Those files
  are in the update set but outside `SFC.LST`, so they were shipped as `add`.
- **Some split parts kept the identity they started from.** A part that
  changes only `/System/DOS/` (outside the SFC baseline) installed the same
  identity, so the deploy script could take a failed apply for a success.

## Sources

| Format | What it does | Why it is not taken as is | Source |
| --- | --- | --- | --- |
| bsdiff 4 | Suffix sorting, then diff, extra and control blocks, all compressed with bzip2. | bsdiff "requires max(17*n,9*n+m)+O(1) bytes of memory" and bspatch "n+m+O(1)". That is the whole 55 MB base and target in memory, plus a bzip2 decoder in the kernel. | [daemonology.net/bsdiff](https://www.daemonology.net/bsdiff/) |
| Courgette (Chrome) | Disassembles x86 executables, replaces pointers with symbol-table indexes, aligns the two versions, then runs bsdiff on that form. Chrome 190.1 to 190.4: 10,385,920 bytes full, 704,512 with bsdiff, 78,848 with Courgette. | It is for executables, and needs an exact disassembler and assembler on the client. The changed file here is a FAT disk image. | [Software Updates: Courgette](https://www.chromium.org/developers/design-documents/software-updates-courgette/) |
| VCDIFF, RFC 3284 (xdelta3, open-vcdiff) | Instructions ADD (literal bytes), COPY (from the source segment or earlier target), RUN (one repeated byte). Target windows, near and same address caches, optional secondary compressors. Decoding "uses space proportionate to the maximal window size" (sections 1 and 10). | The instruction model and the bounded streaming decoder are kept. The code table, address caches, windows and secondary compression are a lot of decoder for one benefit, smaller COPY addresses. | [RFC 3284](https://www.rfc-editor.org/rfc/rfc3284) |
| Windows delta patching | MSDelta and PatchAPI (Delta Compression API). Quality updates ship forward deltas from the RTM base and reverse deltas back to it. Files are hydrated in full and staged in WinSxS, and "the previous state VN is retained for uninstallation". | Proprietary format. The model matches the one chosen here: a delta against a known base, hydrated to a full file and hash-checked, with the previous version kept for going back. | [Delta Compression API](https://learn.microsoft.com/en-us/previous-versions/bb417345(v=msdn.10)), [MSDelta](https://learn.microsoft.com/en-us/windows/win32/devnotes/msdelta), [forward and reverse differentials](https://learn.microsoft.com/en-us/windows/deployment/update/forward-reverse-differentials) |
| Android A/B | `update_engine` "will update the raw blocks on the currently unused partition as it streams the update package". It needs "roughly 100 KiB of metadata", and falls back to the old slot. | It needs a second slot, which is a second copy of the system. That is the cost this volume cannot pay. | [A/B system updates](https://source.android.com/docs/core/ota/ab) |
| Android block OTA (non-A/B) | One binary patch over the whole partition; it "fails if it detects any corruption". The updater executes a transfer list (`new`, `zero`, `move`, `bsdiff`, `imgdiff`, `stash`, `free`) in place, with source-block hashes. Version 3 resumes an interrupted update. When source and target blocks overlap, the source blocks are stashed under `/cache/recovery`. | Patching the source in place forces the stash and journal. Here the rollback copy is a separate source that is never written, so the stash and journal are not needed. | [Block-based OTA](https://source.android.com/docs/core/ota/nonab/block), [blockimg.cpp](https://android.googlesource.com/platform/bootable/recovery/+/android-cts-8.0_r16/updater/blockimg.cpp), [resumable block OTA commit](https://gerrit.twrp.me/plugins/gitiles/android_bootable_recovery/+/90221205a3e58f2a198faa838088dc7bc7c9c752) |

## Decisions

1. **The CDL1 delta format.** It is VCDIFF's ADD and COPY with absolute 32-bit
   base offsets, one window, and no RUN, caches or compression
   (`ciukios-update.md` 3.4).
   - The decoder (`src/kernel/fs/update_delta.c`) is pure. It needs one 4 KiB
     buffer and writes the target in order.
   - Every op is checked against the base size, the target size and the delta
     length before any byte moves. The base and target sizes in the header
     must match the manifest and the file system.
   - The output is hashed while it is written.
   - The generator (`make_update.py cdl_diff`) is deterministic. It uses
     block matching in the style of rsync and xdelta: the same offset first,
     then a CRC-32 index of 256-byte base blocks checked byte by byte, with
     matches extended forward and back.
   - It gives up once the delta reaches the threshold. On 8 MiB of random
     data that takes 1.5 s.
2. **A signed `file patch` line, `cup=2`.** It carries the result's size and
   SHA-256, the base's size and SHA-256, and the delta's size and SHA-256, all
   covered by the ECDSA signature.
   - A cup=1 agent refuses the line as malformed, so an old kernel never
     half-applies a patch package.
   - This agent refuses cup 3 and later with a message that contains
     `UPDATE_CAPABILITIES` ("cup=1,2 patch=cdl1").
   - `make_update.py --delta auto` emits patches only when the installed
     `VMM.ELF` contains "patch=cdl1". The img34 kernel on the trial machine
     does not, so its next package is whole files and carries the new kernel.
3. **Staging keeps the verified delta, not a full staged copy.** The
   directive suggested a staged copy, but a staged copy of the 55 MB result
   is the very cost that did not fit. Staging does these checks instead:
   - the installed file must be the base, by size and SHA-256 (`ESTALE`,
     "a file to patch differs from the version the package was built for");
   - the delta is written to `Stage\Fnnnnnnn.BIN` with its signed hash
     checked;
   - the delta is run over the installed base with the output hashed, so a
     result other than the signed file is refused (`EILSEQ`) before
     `PENDING` arms the apply.
4. **The apply rebuilds from the rollback copy.** The rollback copy (D2 of
   fx-ota, unchanged) is the base, byte for byte. A patch entry first makes
   that copy, as every entry does, then runs the staged delta over it. One
   code path serves every file size, and a copy that is not the base fails the
   hash, which restores the set (H2).
5. **In-place publication for large files, and no journal.** Files of
   `update_inplace_min_bytes` (8 MiB) or more are rewritten in place
   (truncate, write, commit) instead of through `<path>.cup`.
   - This holds for replace, patch and rollback restore alike.
   - `/System/VMM.ELF` and `/System/DOS/KERNEL.SYS` are never rewritten in
     place, because the loader reads them from FAT before any apply can
     resume.
   - The source of an in-place rewrite is the staged copy or the rollback copy
     (plus the delta). It is never written, and it lasts until `PENDING` goes
     or the set is replaced.
   - A cut therefore leaves a torn target that the resumed run rewrites from
     the source alone.
   - Android's block OTA needs a stash and a command journal because it
     overwrites its own source. Here the rollback copy plays the journal's
     role.
   - The FAT driver frees a truncated chain at once (`release_chain`:
     `free_clusters++`), so the in-place peak is the rollback copy plus
     max(0, new - old).
6. **The space checks count real bytes** (`plan_space`). The apply walks the
   manifest in order with cluster-rounded sizes:
   - an existing target that has no rollback copy yet adds its copy;
   - a publication adds its temp and then frees the old file, or, in place,
     adds new - old;
   - an older rollback set, which the apply purges before any copy, counts as
     room;
   - staging needs the staged bytes plus that peak plus 4 MiB, and the apply
     needs the peak plus 1 MiB.

   For the trial machine's case, the `UNIFIED.IMG` patch needs about 52 MiB
   (the rollback copy) plus the delta. Before, it needed about 3 x 52 MiB.
7. **The rest of the defect class:**
   - A resumed run that finds no room takes the H2 path and restores the set.
   - A rollback manifest that cannot be read changes nothing and keeps
     `PENDING`.
   - An image base lists and hashes `/System/DOS/` and `/System/Web/`.
   - Every intermediate `SFC.LST` carries a `; partial update ...` comment
     line, so each part has its own identity. Both SFC readers skip `;` lines.
8. **Automatic split** (`make_update.py --budget`; `ciuki_deploy.py --budget`
   deploys the parts in order):
   - The planner mirrors the kernel's check (`space_model`) on the free space
     that the earlier parts leave, with the previous part's rollback set
     credited.
   - Every change outside the data trees in `DEFERRABLE`, plus `BUILD.TXT`,
     stays in the first part, so the kernel, programs and services never
     change apart.
   - Data trees fill parts in first-fit order by path.
   - Each part writes `<out>-<k>of<n>.state.json`, the base for the next part.
   - `--defer` still works, now with its own intermediate identity.

## Evidence (host)

**Real image.** I took `/System/DOS/UNIFIED.IMG` (54,607,872 bytes) from a
2026-10-29 build, read in place, and wrote new COMMAND.COM and CIUKISH.COM
files into it with mtools:

- with 40 rewritten message regions and 2,000 changed code bytes, the delta is
  23,811 bytes (1,902 ops), built in 0.06 s;
- with a wholly new 90,112-byte COMMAND.COM and a 2,048-byte CIUKISH.COM, the
  delta is 92,324 bytes, built in 0.08 s;
- `update_test --delta` (the kernel decoder) rebuilds the 54.6 MB file with
  the target SHA-256.

**Kernel compile.** `kernel_compile.py` builds 93 translation units with the
exact kernel CFLAGS and needs no new runtime helpers. The largest frame is
`update_boot_apply`, at 3,452 bytes under the 4,096-byte limit.

The suite results are in `build/codex/fx-delta-update.md`.
