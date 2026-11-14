# Italian accents: source and rendering audit

The fx-accents directive requires native text to remain UTF-8, Win32 ANSI
text to remain CP1252, and DOS text to use the guest's OEM code page.

Research and implementation decisions:

- [Microsoft Italian localization style guide](https://download.microsoft.com/download/f/f/7/ff70427c-1f7e-429f-96be-724d2e49cd47/ita-ita-StyleGuide.pdf):
  retain normal Italian spelling and established terminology. Accents are
  characters, not apostrophe substitutions. Keep legitimate elisions
  (`l'unità`, `un'altra`, `po'`) and grammatically ambiguous unaccented words
  (`e`, `si`, `da`, `la`, `ne`) out of automatic spelling replacement.
- Windows 98 Resource Kit, appendix A, `wrkappa_1.htm` and
  `wrkappa_3.htm`, read from the owner's extracted read-only media: the
  Windows code page and the DOS code page are distinct; regional settings
  select DOS country/code-page settings. Do not reinterpret ANSI input as
  UTF-8 or DOS bytes as Latin-1 to make a screenshot appear correct.
- [Microsoft code-page identifiers](https://learn.microsoft.com/en-us/windows/win32/intl/code-page-identifiers):
  1252 is Western ANSI, 437 is US OEM, 850 is Western European DOS.
  [Microsoft's CP850 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP850.TXT)
  supplies the byte/Unicode oracle.
- [MultiByteToWideChar](https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-multibytetowidechar)
  and [WideCharToMultiByte](https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-widechartomultibyte):
  preserve the explicit conversion boundaries, including buffer lengths.
- [Unicode UTF-8 definition, table 3-7](https://www.unicode.org/versions/Unicode16.0.0/core-spec/chapter-3/):
  validate complete scalars before treating continuation bytes as controls.
  A pipe read can end inside a scalar; native terminal output must retain
  decoder state across writes.

The existing PO catalogues and native painters already contain Italian
accents. The build catalogue check gains a curated spelling gate; the host
accent gate exercises complete catalogue translations with the production
painters, rather than inferring rendering from a list of supported numbers.
Detailed commands, coverage, findings and integration limits are recorded
in `build/codex/fx-accents-report.md`.

## Corrected paths

Files (initial and updated caption), CiukNote, WordPad and CiukPaint used
byte filters which replaced every non-ASCII byte with `?`. They now share
`apps/desktop/caption.h`: valid UTF-8 survives, controls remain filtered,
and a scalar cut by a bounded `snprintf` is discarded at its boundary.
Task Manager's snapshot used a separate transliteration loop and its
WINDOW_INFO parser accepted only ASCII. Both now preserve the same UTF-8
as CREATE_WINDOW and SET_TITLE. A payload shortened to accommodate an
executable path also stops before a complete scalar.

The terminal keeps Latin-1 and atlas punctuation in internal single-byte
cells, with UTF-8 conversion for drawing and clipboard output. Decoder
state spans writes. Input, history, prompt placement, selection offsets
and completion preserve UTF-8; cursor offsets remain byte offsets as in
deskui. Internal cells are never passed to `term_write` as UTF-8.

SSH command-log sanitizing now recognizes printable UTF-8 scalars before
filtering raw C1 bytes. `ciuki-logs` preserves valid UTF-8 across system-log
read boundaries while still filtering escape/control sequences and malformed
bytes. The regressions include encoded U+009B as well as raw CSI.

## Gate and audit limits

`tests/host/l10n/test_accents.py` renders all 8,516 active Italian catalogue
forms plus the directive's explicit character fixture: 19,930 bounded runs
through both production painters, seven compiled faces and both AA modes.
An independent placement/composition oracle checks complete pixels, advances,
scalar decoding and atlas coverage. Full coverage of each required vowel
also differs from its unaccented base. At the monochrome threshold, Inter
12 SemiBold's `í` can look identical to `i`; this is a raster-quality limit,
not an absent atlas entry. No font data or rendering threshold was changed.

The curated spelling check is part of `scripts/l10n.py check`, hence the
existing canonical build gate. None of the audited active PO strings needed
rewriting for its unambiguous word list. Win32 W32_TEXT pairs use the same
lint. Win32 GDI regressions compare CP1252/UTF-16 extents and actual pixels
for TextOut and DrawText, with nonzero real font glyph indices.

The following audit findings need lead follow-up before claiming complete
system-wide coverage:

- The unified DOS contract, feature bits and `nls_tables()` explicitly freeze
  country 1/CP437. Italian FreeCOM is CP850 (`italian.lng`, header), and
  DOSSH selects that interpreter without installing CP850 NLS/font data.
  DOS IFS/LFN/SFN adapters and USER32 OEM helpers still use CP437. Changing
  these together requires amending the frozen guest contract; changing only
  a reported page would produce incorrect bytes or glyphs. The existing
  native DOS Box CP850 conversion/TrueType paths are separately testable.
- The serial transport preserves bytes; the kernel screen console embeds a
  95-character ASCII CFN and substitutes other bytes. English diagnostics
  satisfy the existing localization contract, but accented diagnostic paths
  cannot display correctly there. A console font/Unicode contract is needed.
- No Telegram client/toolkit is present in this checkout. Its rendering
  cannot be certified from the native desktop or NetSurf evidence.
- Imported driver/codec descriptions have separate ASCII conversion limits
  (`apps/control/driver_pack.c`, `codec_manager.c`). Their native/Win32
  metadata boundary needs an explicit encoding before extending it; executable
  path fields also use those helpers. This is separate from the shipped PO
  and registry defaults which were audited here.

FAT native names already use UTF-8/UCS-2 conversion. Their CP437 short-name
fallback is explicit; preserve Unicode long names rather than changing disk
OEM interpretation per UI language. See Microsoft's
[file-name character sets](https://learn.microsoft.com/en-us/windows/win32/intl/character-sets-used-in-file-names)
and [Unicode long-name preservation](https://learn.microsoft.com/en-gb/windows/win32/fileio/naming-a-file).
