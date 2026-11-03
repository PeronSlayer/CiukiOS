# fx-os-dib: accept legacy bitmap and icon layouts used by real applications

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-dib`, branch `wt/fx-os-dib` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 4, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 4: accept legacy bitmap and icon layouts used by real applications

**Inventory rows:** CB-4, XF-1, XF-2. **Verified state:** substantive partial / missing.

**Evidence:** `sdk/win32/gdi32/bitmap.c:9` requires a 40–124-byte info header and only BI_RGB/BI_BITFIELDS. `apps/libdeskui/clipstore.c:256` similarly refuses compressed clipboard DIBs. `sdk/win32/user32/icons.c:250` requires an exactly 40-byte uncompressed icon header, rejecting CORE and extended/bitfield layouts. The shared clipboard itself is real: `tests/host/desktop/clipboard_test.c:181` summarizes cross-client text/image/file/CLP coverage. `docs/design/system-clipboard.md:237` explicitly leaves RLE decoding outside G5b. Later `fx-lnkicons-report.md:159` limits its PNG callback to native icon consumers; it does not repair USER's legacy DIB loader. Neither replacing the clipboard nor regenerating icons is warranted.

**Implement:** support bounded COREHEADER input and BI_RLE4/BI_RLE8 where legal in the GDI and clipboard bitmap consumers, with consistent palette/row handling. Expand USER's icon/cursor DIB handling to the relevant classic extended headers and bitfields, preserving XOR/AND masks and hotspots. Reuse parsing/validation where practical. Vista PNG icons are not required for Win98 parity. Do not change the approved Ciuki portrait or Tango family.

**Windows behavior/source:** Microsoft [Bitmap Header Types](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-header-types) and [Bitmap Compression](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-compression) specify these formats. The modern documentation's API support tables do not establish historical OS availability; retain the Win98-targeted format boundary.

**Host tests:** independent expected-pixel fixtures for CORE palettes, RLE encoded/absolute modes, odd padding, EOL/EOB/deltas, rectangular icon masks, extended-header bitfields and cursor hotspots. Reject truncated/overflowing streams without partial publication or leaks. Replay a Win32-produced compressed DIB through the shared store into a native decoder and back through GDI.

**Size:** L. **Files/ownership:** `sdk/win32/gdi32/bitmap.c`, bitmap parser helpers, `sdk/win32/user32/icons.c`, `apps/libdeskui/clipstore.c`, GDI/USER icon tests and `tests/host/desktop/clipboard_test.c`. This groups the overlapping legacy image-interpretation work. Item 10 owns metafile playback rather than DIB decoding.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-dib-report.md`.
