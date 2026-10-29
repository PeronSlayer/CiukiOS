# fx-shell-gaps5: SoundSentry for every program (AC-3), Find on the Internet and People (SM-6), Fonts folder views (FT-3)

- **Written:** 2026-10-29 15:44 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Inventory:** rows AC-3, SM-6 and FT-3 in `docs/design/os-feature-inventory.md`. FT-3 install and remove are now done by fx-fontinstall in integration 12. Check every row against current `main` first.

Three parts, each in its own worktree from `main`:

| Part | Worktree id | Report |
|---|---|---|
| A | `fx-sentry` | `build/codex/fx-sentry-report.md` |
| B | `fx-findnet` | `build/codex/fx-findnet-report.md` |
| C | `fx-fontviews` | `build/codex/fx-fontviews-report.md` |

Research the Windows 98 behaviour of each part first, using the Resource Kit under `build/rskt/` and Microsoft documentation, and record the sources in the design notes.

## A. SoundSentry and ShowSounds for every program (AC-3)

Today only the desktop's alert sounds are covered.
- Add a sound-played notification from the audio mixer to the desktop for native and Win32 programs: `PlaySound`, `MessageBeep`, DirectSound buffers started and waveOut opened. It carries the source process and window, and is bounded and coalesced.
- SoundSentry flashes the chosen element (caption, window or display) of the source window, as Windows 98 does.
- Full-screen DOS programs flash the screen border or the display, per the setting, as Windows 98 did for full-screen MS-DOS programs.
- **Tests:** notification from each source, coalescing, the flash target and the DOS case.

## B. Find ▸ On the Internet and People (SM-6)

- **On the Internet** opens NetSurf on a search page: the configurable default search URL, chosen from the research, with an Internet Options field.
- **People** opens an address-book search: a minimal Windows Address Book store (name, e-mail, phone; WAB-like `.wab` import is not required) under the user's profile, searchable by name, used by Find ▸ People. Record that a full Outlook Express/WAB (NW-9) remains a gap.
- **Computer** stays absent while NetBIOS browsing is absent (NW-12); record it.
- **Tests:** both menu routes, the default search URL setting, and the address-book store and search.

## C. Fonts folder views (FT-3)

- View ▸ "Hide Variations (Bold, Italic, etc.)".
- View ▸ "List Fonts By Similarity" with the "List fonts by similarity to" font chooser. Use PANOSE data where the font has it, and otherwise a documented fallback (family class and weight); record which fonts lack PANOSE.
- **Tests:** both views on the shipped fonts.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the affected host tests sequentially with `nice -n 19`.
- Update the inventory rows.
