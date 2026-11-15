# MIDI cross-review corrections

Scope: the eight findings in `build/codex/reviews/fx-midisf-review-0500.md`.
Host evidence and the finding-to-test map are recorded in
`build/codex/fx-rfix-midi-report.md`.

Research and implementation decisions:

- [Microsoft midiOutSetVolume](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midioutsetvolume)
  defines separate left/right words, with zero meaning silence, and device versus
  instance volume. Reapply the existing cached volume before an internal native
  output replacement can receive MIDI; report a failed gain operation.
- [TinySoundFont upstream](https://raw.githubusercontent.com/schellingb/TinySoundFont/master/tsf.h),
  `tsf_load_presets` and `tsf_channel_init`, checked against the vendored version:
  allocation counts each sample generator, while channel growth initializes all
  intervening channels. Bound sample-reference expansion using prefix counts,
  and track source initialization independently of channel allocation.
- E-mu's [SoundFont 2.01 specification](https://www.polyphone.io/doc/files/sf_specifications_v2.01.pdf),
  sections 7.5/7.9 and 8.1.3, makes instrument/sample references zone terminals.
  The document's indexed text was available; the browser could not decode the
  PDF download. Conservatively count every reference the actual loader accepts,
  including repeated generators, rather than relying on well-formed terminals.
- The owner's Windows 98 Resource Kit, `wrkc12_2.htm` (MIDI support) and
  `wrkc12_5.htm` (MIDI troubleshooting), read from the lead's read-only extracted
  media: Media Player handles MIDI and mute must remain effective. Keep the
  existing media handoff, using the production desktop launch channel.
- Native `fat_rename_replace` can remove both names before publication. POSIX
  rename assumptions cannot protect this application. Serialize settings saves
  with the existing nonempty-directory profile lock, use writer-owned staging,
  sync a separate previous valid snapshot before replacement, and fall back to
  that snapshot on missing or invalid primary settings. Never rotate away the
  sole valid recovery copy.
- Desktop launch authorization remains restricted to Files installing one
  absolute SoundFont path and Music opening one absolute MIDI path in Media
  Player. Test through the production receiver and launcher, including denied
  callers and arguments. Catalogue results must wait while a modal dialog is
  open; a confirmed install waits for any current catalogue job.

Host evidence:

- All eight findings have before/after regression evidence against integrated
  base `713e7f049`: the fixed code passes; the corresponding original code
  fails the new assertion. Mute and percussion defaults were checked separately.
- The plain SoundFont corpus passes with 6 accepted and 23 rejected banks,
  truncation checks and 3,000 mutations, plus source/volume/reset/polyphony,
  settings interleaving and destructive-rename recovery cases.
- The production desktop receiver/launcher passes Files' installation request
  and Music's MID/RMI request, checks their child descriptor mapping, and denies
  unrelated callers/arguments. Music's native adapter also checks queued launch,
  launch refusal, disconnect and relative paths.
- The real Control Panel/toolkit passes both catalogue/confirmation orders,
  cancel and a reported worker-start error without an automatic retry loop.
- Full host suites are not green: LeakSanitizer cannot complete its ptrace-based
  exit check in this sandbox; the DOS route additionally exposes an existing
  ASan overflow in `vm_source.c`'s `midi_buf` through `opl3.c:generate_block3`.
  Those production files and their DOS fixture are unchanged from the base.
  Separate existing UI assertions and the sandbox-blocked i686 executable are
  listed with commands in the report. No guest, image or hardware qualification
  was performed.
