# fx-sfix-r7: cross-review fixes for round 7 (USER/desktop, System Recovery, startup log)

Input: the cross-review of the round-7 changes (fx-bc-w32q rounds 5-6, fx-bc-st2,
fx-bc-ux1). Every finding was confirmed in the code, fixed at its root, and
covered by a host regression that fails on the old code (checked by putting
the old file or hunk back and running the suite).

## Sources

- Wine 10.0 `dlls/win32u/window.c` `window_from_point`: the candidates of
  `list_children_from_point` in order, `WM_NCHITTEST` sent to each window of
  the current thread, `HTTRANSPARENT` passes to the next, another thread's
  window is taken as `HTCLIENT` unasked, a disabled one stops with `HTERROR`
  (<https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c>).
  `server/window.c` `get_window_children_from_point`: a window's children
  before the window, siblings from the top of the Z order.
- Wine 10.0 `dlls/user32/button.c`: `WM_NCHITTEST` of `BS_GROUPBOX` returns
  `HTTRANSPARENT`; `dlls/user32/static.c`: `HTCLIENT` with `SS_NOTIFY`,
  otherwise `HTTRANSPARENT`; `dlls/comctl32/tab.c` `TAB_NCHitTest`:
  `HTTRANSPARENT` where no tab item is hit.
- Microsoft Learn, [WM_NCHITTEST](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-nchittest)
  (`HTTRANSPARENT`: "the message will be sent to underlying windows in the
  same thread"), [WindowFromPoint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-windowfrompoint)
  ("does not retrieve a handle to a hidden or disabled window"),
  [RealChildWindowFromPoint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-realchildwindowfrompoint)
  ("ChildWindowFromPoint treats HTTRANSPARENT areas of a control the same as
  other areas").
- Wine 10.0 `dlls/win32u/message.c` `dispatch_message` (the pending erase
  after `WM_PAINT`, for A and W alike); `dlls/win32u/defwnd.c`
  `handle_nc_hit_test` (the `WS_THICKFRAME` band `SM_CXFRAME`, corners
  `SM_CXSIZE`/`SM_CYSIZE` long).
- CiukiOS rename semantics: rename never replaces an existing file
  (`apps/accounts/storage_posix.c` refuses `EEXIST`; `regcheck.c`,
  `bootcfg.c`, `sfc.c` and `recovery_boot.c` already move or remove the old
  file first).
- Kernel read policy: `src/kernel/fs/security_policy.c` `policy_check`
  denies reads only under `POLICY_SECRET`; `/System/SysBckup` is
  `POLICY_SECRET`; user-security-contract.md 6.1 (removable FAT is shared
  transport: Users read and write, Guest reads).
- Windows 98 Resource Kit, wrkc27_2 (Microsoft System Recovery), as in
  [fx-bc-st2](fx-bc-st2.md).

## Decisions and fixes

| Finding | Root cause | Fix | Regression |
| --- | --- | --- | --- |
| P1 style-bit collision | `DESK_V3_BORDER` (64) = `DESK_OWNED_NOACTIVATE` (64) in the same `v3_style` word: every owned menu, combo list and tooltip got a 1-pixel frame | `BORDER`/`DLGFRAME`/`NOTASK` moved to 512/1024/2048, `DESK_V3_STYLES` 511 -> 3647; static asserts in `protocol.h` that no owned-only bit is a v3 bit; ABI rows updated, `DESK_OWNED_NOACTIVATE` pinned | `owned_dialogs_test.c` `assert_frameless` on menus, combo lists and tooltips |
| P1 HTTRANSPARENT | `WindowFromPoint` took the highest child without `WM_NCHITTEST`; children are created at the bottom, so a group box, etched frame or tab strip created first covered its controls | Wine's candidate order and `WM_NCHITTEST` walk (same thread; other threads `HTCLIENT`); group box, non-`SS_NOTIFY` static and the native property-sheet tab strip outside its tabs answer `HTTRANSPARENT`. Hidden and disabled windows stay excluded (Microsoft's documented behaviour; Wine differs by returning a disabled window with `HTERROR`). `ChildWindowFromPoint(Ex)` unchanged by documentation | `winpos_test.inc` `winpos_hittest`; the MDI label test now uses `SS_NOTIFY` |
| P0 second recovery locks logon | `durable_file` renamed onto an existing RESTORED/PENDING | old file removed before the rename, identical file kept (retried step); RESTORED removed after the first start | `recovery_store_test.c` (republish after restart, second recovery), harness `tests/host/rename_noreplace.c` (`-Wl,--wrap=rename`) refuses rename onto an existing file |
| P0 first-start cut | streams wiped before PENDING cleared; ENOENT and a damaged marker never abandoned; Setup saw only the lease | PENDING cleared first, then `sr_boot_sweep` (never under a lease); committed imports finish without their streams; missing/damaged streams, damaged map or marker, a refused plan abandon before a commit; only EIO/ENOMEM/EAGAIN/EBUSY/EINTR stay pending; Setup shows a waiting or damaged import and offers Cancel import (`sr_boot_abandon`) | `recovery_e2e_test.c` `first_start_cuts`; `setup_test.c` waiting/damaged/cancel frames |
| P1 set written once | rename onto SYSTEM.CRS; `O_EXCL` temp left by a cut | stale temp removed; previous set moved to `<set>.old`, new one renamed in; reader and next writer recover `.old` | `recovery_store_test.c` set_file (replace, stale temp, interrupted switch) |
| P1 foreign SID | plan matched accounts by uid only | SID equality required: Setup confirmation (clear message), `sr_offline_restore` and `acct_recovery_plan` return `EXDEV`; at the first start a refused plan abandons | `account_recovery_test.c`, `recovery_e2e_test.c`, `setup_test.c` `recovery-foreign` |
| P1 shared media | the broker accepted C..Z, every volume but `POLICY_SECRET` folders is readable by every user | sealing not implemented in this round: only `C:\System\SysBckup\SYSTEM.CRS` (SYSTEM-only); other drives `EACCES`; Backup always asks C:; Setup reads sets only from that folder of an identified installation | `recovery_e2e_test.c` (F: refused, C: replaced), `setup_test.c` (legacy `\CIUKIREC` set not offered) |
| P2 DispatchMessageW | the W path skipped the WM_PAINT erase and the declined-close acknowledgement | shared `u32_dispatch_after` | `winpos_test.inc` `winpos_dispatch_w` |
| P2 caption-less sizing pop-ups | `WS_POPUP|WS_THICKFRAME` without caption was not resizable | `desk_popup_sizing`: the 4-pixel frame answers edges and corners as Wine `handle_nc_hit_test`; `desk_resize` handles the pop-up frame geometry | `v3_test.c` `captionless_popups` (hit zones, right and left drags) |
| P2 startup log | the Welcome `if` took the snapshot's `else` | separate statements | `startup_test.c` captures the worker's log |

Same class, also fixed: `vcm.c` (VCM.LST and the kept backup were renamed onto
existing files), `recovery_files.c` (the unlink before rename was only on
CiukiOS builds, so the host never ran CiukiOS's code); both now run under the
no-replace harness (`test_fx_bc_acc1`, `test_account_recovery`,
`test_sysrecovery`). `apps/setup/recovery.c` no longer reads an uninitialised
root when the drive path fails; machine.sid's seal is checked.

## Open limits

- Sealing ACCOUNT and FILES (PBKDF2 key from an administrator password at
  capture, AEAD, checked in Setup) is not implemented; until it is, sets go
  only to the system volume's SYSTEM-only folder and do not survive the loss
  of that disk.
- QEMU/hardware: menus and combo lists without the outline, group-box
  controls clickable in real installers, a second System Recovery and a cut
  first start on a FAT image.
