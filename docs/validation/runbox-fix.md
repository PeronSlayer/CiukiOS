# runbox-fix: Run box command lost while it is typed (acc-accounts)

## Failure

QEMU acceptance case `acc-accounts` on image `1fe1b906` (tree 697944834,
dirty): after Win+R the runner typed `C:\WINDOWS\CDPLAYER.EXE` (US layout,
Shift around upper case and `:`, 60 ms hold and 120 ms pause per character)
and pressed Enter. The desktop recorded
`[desktop] message icon=error title="Run" text="'ER.EXE' could not be started.|Invalid argument (22)..."`.
The message comes from `desk_run_result` (run_ui.inc), which prints the
field's command, so the field itself held `ER.EXE` when Enter arrived: the
first 17 characters (`C:\WINDOWS\CDPLAY`) were replaced, not mis-parsed.

## Evidence from the serial log

- Run opens (`focus ... internal=2 app=Run`) at about 29.5 s, with the
  Welcome window behind it.
- The desktop's Run MRU read runs on a worker (`run_history_request`,
  desktop.c `links_service`); in this run the desktop task performed a
  storage barrier of 2010 ms (29.81 s to 31.82 s) and the read completed at
  about 32 s.
- At 180 ms per character, 17 characters take about 3 s: the replacement
  happened between `Y` and `E`, exactly when the late MRU result arrived.
- The pattern matches a field replaced by an MRU entry with "select all" set,
  so that the next typed character (`E`) replaced the whole selection.

## What the host reproduction shows

`tests/host/desktop/w98func2_test.h` `w98func2_runner_typing` drives the
production desktop input path (taskbar_test.c harness): Welcome-like window
focused, Win+R, the exact string typed with Shift chords and the kernel's
TEXT events, ticks and redraws between keys, four pacing steps, the MRU
result delivered before typing and in the middle of the command. With the
shared edit control of fx-w98func2 the command survives in all of these, so
the host path does not reproduce the loss with a non-empty field: the guard
`!run_length` in `desk_run_history_ready` holds when the keys have been
processed. The remaining window is a late MRU result applied while the field
is empty but the user has already acted on it (keys still queued behind a
stalled turn, or typed and erased), which the old guard did not cover.

## Decision

Windows 98 preselects the most recent Run command only when the dialog
opens; it never replaces a command the user is editing (Run dialog
behaviour, Microsoft KB "Run command MRU list", HKCU
`Software\Microsoft\Windows\CurrentVersion\Explorer\RunMRU`). CiukiOS reads
the MRU asynchronously, so the rule becomes: the late MRU result fills the
field only if the user has not changed it since the dialog opened.

- `struct desk_run_ui` gains `edited`, set by `shell_edit_sync` whenever a
  key, paste, cut, undo or pointer action changed the Run field.
- `desk_run_history_ready` selects the first MRU entry only when the field
  is empty and `edited` is clear.
- A diagnostic record is written whenever something other than the user's
  editing replaces the Run field:
  `[desktop] run-text source=<history|browse|result> length=<n> edited=<0|1>`.
  On the next QEMU run it shows whether an asynchronous source still rewrites
  a command being typed (expected: at most one `source=history` record with
  `edited=0` before the first key).

## Tests

- `tests/host/desktop/test_taskbar.py` (includes `w98func2_runner_typing`;
  the typed-then-erased case fails on the old guard because the MRU result
  refilled the emptied field).
- `tests/host/desktop/test_text_selection.py`, `test_interaction.py`,
  `test_deskui.py`: selection, clipboard, Undo and interaction behaviour of
  fx-w98func2 unchanged.

## Still open

Root cause not confirmed on the host: the QEMU rerun of `acc-accounts`
decides whether this closes the failure. If it still fails, search the
serial between the Run focus record and the Run error message for
`[desktop] run-text`: a record with a source and length shows which
asynchronous path rewrote the field; no record means the first characters
never reached the Run field (input routing or a stalled desktop turn around
the 2010 ms storage barrier on the desktop task), which the host harness does
not reproduce.
