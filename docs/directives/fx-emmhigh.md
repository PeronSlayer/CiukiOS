# fx-emmhigh: load CIUKIEMM.SYS high (DEVICEHIGH) in the CiukiDOS box

- **Written:** 2026-11-01 12:17 by the lead, on the owner's request. Implementer: a Claude agent, because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-emmhigh`, branch `wt/fx-emmhigh` from `wt/integ-beta` (`5a658e0b4`).

## Evidence

`docs/validation/fx-dosmem.md` ("Not done") leaves `CIUKIEMM.SYS`, the `EMMXXXX0` name device (`src/com/dosemm.asm`, about 7h paragraphs), in conventional memory. The reason is that the f3-56 final bind and `docs/design/unified-dos-contract.md` ("every device header stays conventional") require every device header to be conventional.

The profile is `DOS=UMB,LOW`. UMBs are published by the VMM (`dos_unified_upper`) and are already in use by `LH SHARE` and the fx-dosmem DPB bank.

## Scope

1. **Research and cite in `docs/validation/fx-emmhigh.md`:**
   - MS-DOS/FreeDOS `DEVICEHIGH` semantics (FreeDOS `config.c`, MS-DOS 6/7 documentation);
   - the device-chain rules: the NUL header links to far headers anywhere below 1 MiB;
   - RBIL 01633 for the `D` sub-block in an upper `SD` block.
2. **Amend the contract (lead decision, recorded with this directive).**
   - Device headers may live in the VM's published UMB arena when they were loaded by `DEVICEHIGH` from a UMB-capable config.
   - Kernel text and data, SDA, SFT, CDS and the NUL header stay conventional.
   - Change the final-bind check and the DFV2 lifecycle checks narrowly:
     - accept a device header inside the published upper arena;
     - refuse one anywhere else above conventional memory.
   - Write the amendment as a new paragraph in `docs/design/unified-dos-contract.md` after the fx-dosmem paragraph, without rewriting the earlier text.
3. **Change the generated `CONFIG.SYS` line** (`scripts/unified_dos.py`, `EMS_DEVICE_LINE`) to `DEVICEHIGH=C:\CIUKIEMM.SYS`.
   - Verify that the fork kernel actually loads it into a UMB. If the UMB is not available at that point of config processing, find out why and fix it in the right place, or report why it cannot be done.
   - Keep the fallback to low memory when there is no UMB (`DOS=UMB` off), exactly as `DEVICEHIGH` does.
4. **Measure** the prompt block before and after, with the same method as fx-dosmem: `run_dos_memory.sh`, `PROMPT_FLOOR`, and the Wolfenstein 3-D margin. The expected gain is about 7h paragraphs. Report the numbers.
5. **Tests.** Run with `nice -n 19`, all green:
   - `bash tests/host/dos/run_unified_file.sh --deice` (H57) and H56;
   - `run_dos_memory.sh`, `run_file_api.sh` and `run_persistent_saves.sh`;
   - `python3 -B -m unittest discover -s tests/host/dos -p "test_*.py"`;
   - the dosvm tests and the DOS extender tests;
   - `tests/host/desktop/test_dosbox_properties.py`.

   EMS users (`tests/host/dos/dos_extenders.py`, the Quake pak tests) must still find `EMMXXXX0`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-emmhigh-report.md`.
