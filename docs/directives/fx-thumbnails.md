# fx-thumbnails: the Thumbnails view in Files (FM-1)

- **Written:** 2026-10-29 13:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-thumbnails`, branch `wt/fx-thumbnails`, from `wt/integ12`. That branch already has the lead's Small Icons view (`DU_SMALL` in `apps/libdeskui/list.c`, `C_SMALL_ICONS` in `apps/files/app.c`) and fx-lnkicons' program icon extraction.
- **Inventory:** row FM-1. Thumbnails remain; Web view is out of scope.

## Required behaviour

Research the Windows 98 Explorer behaviour first and record it in `docs/design/file-operations.md` or the Files design note. Sources: the Resource Kit under `build/rskt/` and Microsoft documentation of the Windows 98 thumbnail view and its `Thumbs.db` cache.

1. **The view.** View ▸ Thumbnails is a new list view mode, `DU_THUMBS`, appended to `enum du_view`.
   - Square cells of 96 x 96 px (Windows 98 default), with the label below.
   - Pictures (BMP, PNG, JPEG, GIF) show a scaled preview, aspect kept.
   - Program files show their extracted icon (fx-lnkicons); other files and folders show their 32 px icon centred.
2. **Decoding.**
   - Done on the existing Files worker, never on the UI thread, so the listing appears at once with placeholders that fill in.
   - Bounded by file size and decoded pixel count.
   - Results go to an in-memory cache keyed by path, size and modification time.
   - No per-folder `Thumbs.db` is written; Windows 98's cache file is optional, and none is the decision here.
3. **Integration.**
   - The View menu, the background context menu and the Views button cycle: Large Icons, Small Icons, List, Details, Thumbnails.
   - Keyboard grid navigation, rubber band, drag and selection work as in Large Icons.
   - Pin the new frames and update the Files QEMU case coordinates if a menu row moves.

## Tests

- Files UI harness: the view, placeholders replaced after the worker turn, keyboard and band.
- A decoder bound test with an oversized picture.
- Update the inventory row.
- Run the Files and toolkit host tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-thumbnails-report.md`.
