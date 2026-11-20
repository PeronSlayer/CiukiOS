# Recovery of six unmerged lane branches (2026-11-20)

Branches `wt/wormsinst`, `wt/instwin16`, `wt/instwin16b`, `wt/instengines`, `wt/hlacc` and `wt/browser` each held one
commit of finished work that had never been merged. They were merged in that order into `wt/recover` (created from
`wt/beta-img53L`), after `wt/areabrowser` (needed to prove the NetSurf patch series), and `wt/beta-img53L` was merged
last. No new research was needed: every decision below follows the sources recorded in each lane's own validation
record (`fx-wormsinst.md`, `fx-inst-win16.md`, `fx-inst-engines.md`, `fx-browser2-js.md`).

## Decisions

| Branch | Decision | Reason |
| --- | --- | --- |
| wormsinst | merged | Win16 LZEXPAND/DOS fault hardening and the kernel DOS frontend test are not covered by later rounds. Its local-media code in `scripts/test` (`content: local`, in-place mastering) was an older draft of the `LOCAL_SOURCE`/`local_source()` code of fx-inst-acceptance, so the integration versions win; only the `acc-worms` suite name and `acc-worms.json` are new. In `app16_host_test.c` the fault-injection wrapper sits in front of the integration trace wrapper (`dos` -> `dos_traced` -> `dos_call`). |
| instwin16 | merged | Fiber tasks, `app16_snapshot.c`, the thread-exit window cleanup, stale-handle message calls, ExitWindows/ExitWindowsExec ending the session. The integration `if(s->exiting)*done=1` (shutdown service) and the lane's ExitWindows rule are both kept. The integration `alloc` arena in `app16_host_test.c` (MAP_32BIT) is kept; the older "child runs when the parent yields" comment is replaced by the fiber description. The integration `test_is3_acrobat_reader_16` (staged) is replaced by the lane's `..._own_gate` as the lane report says, all other integration installer tests are kept. The `forgotten` field added to `struct w16ui_handle` by the integration round needed one initializer fix in the lane's DC/GDI index reuse (`sdk/win16/ui/core.c`). |
| instwin16b | merged, no conflicts | |
| instengines | partly kept | Kept: `RtlLeaveCriticalSection` without owner check, the `upper_h1.c` ENOSYS log cap, the nested-thread H1 support (per-worker posted queues, sends between any two threads, worker `PostQuitMessage`, wake bits) with `test_h1_threads.py` and its fixture, the NSIS GUI fixture and test, the census families `nsis-20`, `nsis-3`, `inno-2`, `inno-3` with their answers and `private()` fallback. Dropped: the `IsDialogMessageA` nested-dialog loop in `sdk/win32/user32/dialog.c` and `test_nested_dialog_enter` (fx-gap61 G7 already implements the Wine 10.0 `DIALOG_FindMsgDestination` rule through `message_destination()`, and the lane's loop would change its behaviour: a DS_CONTROL dialog with a default of its own must still forward to the wizard); the lane's duplicate `ANSWERS`/`FAMILIES` entries replaced by the integration ones (later rounds tuned `inno-4`, `inno-5`); the H1 cross-thread send implementation of G7 (main thread only) is replaced by the lane's more general one, keeping the G7 `W32_MSG_CANCEL` action. `test_dlgthread` (G7) passes on the lane's implementation. |
| hlacc | merged | `image:` media key (attach an existing local `.iso` in place), `acc-hl.json`, the stable-since fix in `Session`. The lane's local-content validation draft is superseded by the integration one. |
| browser | merged, patches renumbered | `0061-fx-browser2-charset.patch` -> `0064-fx-browser2-charset.patch`, `0062-fx-browser2-js-round5.patch` -> `0065-fx-browser2-js-round5.patch`. `sdk/netsurf/build.py` globs `patches/*.patch` in sorted order, so no list needed updating; the only textual reference was `docs/validation/fx-browser2-js.md`. The whole series 0001-0065 (62 files) applies with `patch --batch --fuzz=0 -p1` in sorted order on the pristine `netsurf-all-3.11` tree. |
| areabrowser | merged (to prove the series) | Brings `0063-fx-nsresponsive-load.patch`; the lead merges the same commit. |

`config/native-layout-classes.json` lists some netsurf patches for the layout inventory; the new patches 0063-0065 are
not in it. If `scripts/native_layout_inventory.py` flags them, add them there.
