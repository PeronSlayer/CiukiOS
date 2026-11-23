# Desktop recovery with partial host ops tables

The fx-cxrows directive names no external sources. Research before implementation:

- [WG14 N1570, sections 6.5.2.2 and 6.5.3.2](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf): a function call needs a pointer to a function; null pointers cannot be dereferenced.
- [Microsoft IDirectDrawSurface7::Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore): restoring a lost surface reallocates its memory, and the application must redraw its contents. This is the existing fx-picfreeze recovery model.

Repository comparison: `apps/desktop/desktop.c` supplies all six `desk_ops`
callbacks, including `ciuki_surface_info`, before enabling `output_create`.
`fake_ops` and `rt_ops` also supply `info`. The rows fixture deliberately uses
a present-only table for its pacing tests, and other host fixtures use empty
tables for isolated operations. `desk_init` copies the table without requiring
every callback. Recovery added an unconditional `info` call to these paths.

Decision: keep the production table complete and preserve partial tables for
isolated host models. A missing `info` means the output cannot be checked;
neither immediate recovery nor the watchdog may recreate the output or reset
display state. Record this unavailable check once per run of incomplete
frames, sharing the existing `recover_logged` flag. A completed frame starts a
new logging period. Keep the existing lost-surface recovery when `info` exists.

Host verification and the fixture/module audit are recorded in
`build/codex/cxrows-report.md`; guest and hardware validation remain with the lead.
