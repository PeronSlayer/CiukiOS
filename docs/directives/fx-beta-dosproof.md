# fx-beta-dosproof: DOS extender matrix and delivered-audio proof

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-dosproof`, branch `wt/fx-beta-dosproof` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 23, 24, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 23: Cover CWSDPMI and PMODE explicitly

**Blocks:** B3's named extender requirement. **Type:** acceptance.

**Evidence:** current `tests/dos-titles/games20.json` coverage metadata has ten `dos4gw`, eight `none`, two `native` entries and no explicit CWSDPMI or PMODE entry. `scripts/test/dos_games.py:74` validates coverage fields/video but does not require named extender coverage. None of the acc-t23 case selectors explicitly closes those other two extender paths. This is not a claim that DPMI itself is absent.

**Implement:** an acceptance coverage manifest binding the exact requested extender versions to executable fixtures, VESA modes and exercised DPMI/exception/lock/callback behavior. Use supplemental fixtures where the twenty workloads do not cover a required extender; identify rather than infer what `native` means. Require the matrix in the candidate verdict.

**Primary sources:** DPMI 0.9 specification, [CWSDPMI upstream](https://sandmann.dotster.com/cwsdpmi/), original PMODE documentation and Open Watcom DOS extender sources.

**Host proof:** production V86/DPMI/IFS replay with those exact extender bytes, exception/lock/page-boundary/callback tests and coverage-validator negative controls. **Size:** M. **Runtime:** QEMU plus T23 protected-mode/VESA checks required.

## Audit item 24: Assert delivered DOS audio, not just register activity

**Blocks:** B3 SB/OPL always working. **Type:** acceptance.

**Evidence:** `scripts/test/dos_games.py:795` checks play_dma/OPL-write/note counters. `:237` adds continuing DMA cadence only for the optional single-player menu phase. Those observations prove guest programming/progress; muted, empty or incorrectly mixed final output can still satisfy register counters. Physical audibility remains open in `docs/design/f4-acceptance.md:267`.

**Implement:** add bounded post-mixer output evidence for digital effects and OPL music, with non-silence/energy/channel/underrun controls over a sustained gameplay window. Retain current programming/cadence checks for diagnosis, and supply a physical listening checklist. Avoid storing large audio dumps or expecting exact hashes from nondeterministic timing.

**Primary sources:** Creative Sound Blaster DSP programming reference, Yamaha YMF262 reference, Intel ICH/AC97 and Cirrus codec manuals cited in `docs/design/f4-acceptance.md:64`.

**Host proof:** SB/DMA/OPL through the real mixer to a sink; intentionally mute/drop/misroute each source and require failure, including teardown and mixing contention. **Size:** M. **Runtime:** QEMU output capture and physical analog audio required.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-dosproof-report.md`.
