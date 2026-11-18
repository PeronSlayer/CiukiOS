# fx-sessionend — one full-screen session-end screen for Log Off, Shut Down and Restart (owner 2026-11-18 09:53)

Owner: "quando riavvio o spengo il pc invece di mostrarmi prima la finestra che sta chiudendo tutto ecc di mostrare queste
info direttamente in un unica schermata di logoff, shutdown e reboot". Goes into the additional package upd10.
Branch wt/sessionend from the integration branch wt/beta-img53L (it contains fx-logonui and fx-lockspin).

## Today
1. Log Off, Shut Down or Restart first shows a desktop-owned window or panel: closing programs, waiting for programs,
   "not responding / End Now" and the busy panel of the shutdown phases (apps/desktop/desktop.c, client.c and related).
2. Then LOGON_UI's full-screen redesigned screens follow: "Logging off…", "Shutting down…", "Restarting…",
   "It is now safe to turn off your computer" (fx-logonui, apps/logon/ui.c, look.h).

The owner sees two different presentations one after the other.

## Required
- From the moment the user confirms Log Off, Shut Down or Restart, show **one continuous full-screen session-end screen**
  in the fx-logonui design: the same top bar, the centred card with the Ciuki medallion, the title ("Disconnessione in
  corso…" / "Arresto di CiukiOS in corso…" / "Riavvio in corso…") and the same palette (Mist, `apps/logon/look.h`; share
  the look code through a common header instead of duplicating it if needed).
- On this card, show the information the desktop window shows today:
  - closing programs, with the name of the program being closed or waited for and a progress count;
  - saving settings;
  - a program that does not respond, with **End Now** and **Cancel** as Windows does;
  - a program that vetoes, with its message.

  These are controls on the card, not separate windows. Keyboard: Tab, Enter and Esc.
- The hand-over from the desktop's phase to LOGON_UI's phase must be seamless: identical layout and palette, only the
  status text changes, and no flash of the desktop or a black frame between them. Use whichever is cleaner. Either the
  desktop draws the same card during its phase and LOGON_UI takes over with the same pixels, or the desktop phase is
  driven through LOGON and LOGON_UI shows everything. Keep the trusted-path and security rules of the user-security
  contract (no authority moves into the desktop; LOGON still collects the session).
- Shutdown semantics are unchanged:
  - veto and query order;
  - timeouts;
  - Safe Restart / Shut Down acceptance records;
  - power-off and restart paths;
  - DOS and Win32 programs closing;
  - the update "Restart now".

  Only the presentation changes. Keep every existing serial record that the acceptance cases and the runner wait for (acc-safe-restart-shutdown, acc-accounts logoff, etc.).
- Fluidity, as fx-logonui requires:
  - repaint only the changed text or controls;
  - no full-screen redraw per event;
  - no busy loop (see fx-lockspin: backoff while frames are refused).
- English and Italian (Windows 98 Italian terminology), no clipping at 640x480 up to 1920x1080.

## Tests and limits
- **Host tests:**
  - render every state of the session-end screen (closing N programs, waiting for a named program, not responding with End Now, veto message, saving settings, logging off, shutting down, restarting, safe to turn off) in EN and IT at 800x600 and 1024x768;
  - layout checker;
  - repaint areas;
  - the existing shutdown and logon suites green (desktop shutdown or power tests, test_logon, test_logon_frames, security suites that cover logoff).
- **Frames for the owner:** `build/codex/sessionend-frames/` plus a contact sheet. Look at every frame yourself.
- **Run conditions:** under `systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G` with `nice -n 10`. Never run suites in /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L.
- **Not allowed:** QEMU, image builds and git commits.
- **Report:** `build/codex/fx-sessionend-report.md`. List the serial records the acceptance cases depend on and confirm each one is still emitted.
