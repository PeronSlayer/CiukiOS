# fx-dosmem: the DOS prompt block fell below the conventional-memory floor (0x8E56 against 0x8E80)

- **Written:** 2026-11-01 05:14 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosmem`, branch `wt/fx-dosmem` from `wt/integ-beta` (`aab0ed025`).

## Evidence

- **Where it fails.** fx-hostgreen ran `bash tests/host/dos/run_dos_memory.sh` on the Beta line, and it fails.
- **The block now.** The block a program gets at the CiukiDOS prompt is `0x8E56` paragraphs (569 KiB). The floor is `PROMPT_FLOOR = 0x8E80` in `tests/host/dos/dos_memory.py:75`.
- **The block before.** It was `0x8ED2` after the DOS=UMB work of 2026-10-25.
- **What grew.** The total growth is about 2,016 bytes:

  | Component | Before | Now |
  | --- | --- | --- |
  | Fork kernel | 71,236 bytes | 73,156 bytes |
  | `CIUKIDF.SYS` | 2,672 bytes | 2,768 bytes |

- **Likely cause.** The growth arrived with the LFN and open-path work merged since then (fx-lfn, fx-quakeopen and related). Confirm this from the history; do not assume it.
- **Wolfenstein 3-D still fits.** It keeps a 55,696-byte margin above its own minimum. The floor protects the titles and the free memory users see, not only that one game.

The floor is not lowered. Lowering a memory limit needs measurement and an owner decision (AGENTS.md); this regression is fixed in the code.

## Scope

1. **Research first, and record the sources in `docs/validation/fx-dosmem.md`.**
   - How Windows 98 keeps conventional memory free in a DOS session:
     - DOS=HIGH puts the kernel in the HMA;
     - long file names are served by IFSMgr in protected mode, with no real-mode resident code;
     - which INT 21h 71xxh paths reach real mode at all.
   - Sources: the Resource Kit in `build/rskt/`, Microsoft's documentation, and the FreeDOS kernel (HMA code segments, `HMA_TEXT`).
2. **Measure before changing anything.**
   - Produce a per-segment and per-module byte table of what the fork kernel and `CIUKIDF.SYS` keep resident in conventional memory: low code, low data, buffers and stacks.
   - Show the same table for the build before the growth, and name the commits that added each block of bytes.
3. **Move, do not remove.**
   - Bring the prompt block back to at least `0x8ED2`, and in any case above `0x8E80`, without losing any feature: LFN, the open-path fixes, SHARE and UMB placement.
   - Preferred order:
     1. Move new code to the HMA code segment.
     2. Move work the VMM already performs out of the real-mode path, under the unified DOS contract (`docs/design/unified-dos-contract.md`).
     3. Shrink buffers that are measured as oversized.
   - Each move keeps the fork's behaviour identical under H56 and H57.
4. **Tests.** Run with `nice -n 19`:
   - `bash tests/host/dos/run_dos_memory.sh` must pass with the unchanged floor;
   - `bash tests/host/dos/run_unified_binding.sh` (H56);
   - `bash tests/host/dos/run_unified_file.sh --deice` (H57);
   - `run_file_api.sh`, `run_persistent_saves.sh` and `run_dos_extenders.sh`;
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `python3 -B -m unittest discover -s tests/host/dos -p "test_*.py"`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Do not change `PROMPT_FLOOR`, `WOLF3D_MIN_BLOCK` or `MARGIN`.
- Write the report to `build/codex/fx-dosmem-report.md`. Include:
  - the before and after byte tables;
  - the new prompt block;
  - what moved where.
