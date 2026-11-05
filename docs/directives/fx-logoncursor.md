# fx-logoncursor: one pointer and one rendering path for logon, log off, lock and shutdown screens

- **Written:** 2026-11-05 12:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-logoncursor`, branch `wt/fx-logoncursor` from `wt/beta-img24`.
- **Owner's report (beta-img23 on real hardware, 2026-11-05):** the pointer on the logon, log off and similar windows is drawn badly. It must be the same pointer as on the desktop. The owner also notes that these windows appear to use a different graphics engine from the desktop's. On the hardware the desktop uses the Savage hardware cursor (`pointer=hw` in `[desktop] accel` records). The logon UI is `apps/logon/` (`ui.c`, `ui_main.c`, task `logon-ui`), and the accounts/session screens live in `apps/accounts/`.

## Do

1. Inventory every full-screen system screen outside the desktop session: logon, welcome, password change, lock/Ctrl+Alt+Del security, log off, shut down/restart progress, first-boot account setup. For each, record how it draws (its own framebuffer path or the desktop compositor/toolkit), how it draws the pointer (software sprite, which cursor image, hardware cursor or not), and which fonts and theme it uses.
2. Research how Windows 2000/XP and 98 present these screens: Winlogon desktop, the same USER cursor and display driver, the same visual theme. Record the decision in `docs/validation/fx-logoncursor.md`.
3. Make every one of these screens use the **same pointer as the desktop**: the same cursor set (`fx-cursors` theme, arrow/busy/text shapes), the display driver's hardware cursor where the desktop uses it, and the software fallback with the same image, hotspot, alpha and no flicker, tearing or trails. Make them use the **same rendering path** as the desktop: the libdeskui toolkit and the display provider/presenter with 2D acceleration, the same fonts, theme and DPI. A separate minimal renderer is acceptable only where the desktop cannot exist yet, and then it must still look identical.
4. Pointer hand-over between the logon screen, the desktop and back (log off, lock) must leave no stale or duplicate pointer, and the pointer position must carry over.

## Host proof

Frame tests through the real toolkit for each screen, showing the same pointer image and hotspot as the desktop; a regression that fails on the old code; hand-over tests; i686 compilation. List the QEMU acceptance cases the lead must rerun and the screenshots to review.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). Report in `build/codex/fx-logoncursor.md`.
