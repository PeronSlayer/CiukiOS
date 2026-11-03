# fx-beta-acc-cdaudio: Mixed-mode CD audio during games in acceptance

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-acc-cdaudio`, branch `wt/fx-beta-acc-cdaudio` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 21, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 21: Prove mixed-mode CD audio during games

**Blocks:** B2 CD audio. **Type:** acceptance/physical qualification.

**Evidence:** `sdk/win32/audio/mcicd.c:226` implements analog fallback and `:236` the reader path; `src/kernel/drivers/media_cd.c:159` dispatches native CD control. The acceptance optical case mounts/ejects generated data discs; it does not establish mixed-mode tracks or audible game music. DOS catalog comments (`scripts/test/dos_games.py:36`) explicitly allow editions without audio tracks, so those passes cannot cover this requirement either.

**Implement:** mixed data/audio disc fixture and original-media operator plan: track queries, TMSF/MSF seek/play, stop/pause/resume, notify, volume, medium removal and simultaneous effects. Distinguish digital reads from analog drive routing. Keep the in-flight quarantine-message work separate.

**Primary sources:** [Microsoft MCI command strings](https://learn.microsoft.com/en-us/windows/win32/multimedia/mci-command-strings), SFF-8020i/MMC READ CD/PLAY AUDIO specifications, [Microsoft multimedia documentation](https://learn.microsoft.com/en-us/windows/win32/multimedia/multimedia-reference).

**Host proof:** actual MCI/native command translation, track boundaries, generation changes, PCM hashes/negative silence and notify lifetime. **Size:** M. **Runtime:** QEMU emulated path where supported; original drive/disc and physical audibility essential.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-acc-cdaudio-report.md`.
