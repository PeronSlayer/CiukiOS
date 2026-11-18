# fx-lockspin: the session desktop spun while LOGON's secure screen held the console

## Evidence

QEMU acceptance `acc-accounts`, step `saver-refused`: the screen saver locked
the session, LOGON_UI showed the locked view, a wrong password was submitted,
and LOGON_UI's BEGIN_AUTH/SUBMIT_AUTH call ran into its 30 s client timeout
(`CALL_TIMEOUT_MS`, `apps/logon/ui_main.c`). The record
`[logon] authentication refused action=3 status=-13` never appeared.

After the lock the serial capture shows, per 2 s window:

- `[desktop] loop turns=699 short=699 top=frame:699` (40 turns before the lock);
- `[cpu] idle_pm=0`, `desktop#74:822k` against `accounts#33:9k`, while ACCOUNT
  ran the wrong password's 10,000-iteration key derivation.

## Root cause

`apps/desktop/compositor.c`, `redraw_frame`: the pointer synchronisation
returned early without moving the frame deadline.

```c
int sync_error=desk_pointer_sync(d);
if (sync_error) { errno=-sync_error; return -1; }
```

The sequence:

1. The saver dismissal (`desk_saver_input`, `apps/desktop/client.c`) and the
   console hand-over both deliver `CIUKI_INPUT_RESYNC`.
2. `apps/desktop/input.c` sets `pointer_resync=1` and adds full-screen damage.
3. `desk_pointer_sync` issues `INPUT_POINTER_GET`.
4. While LOGON's trusted console is active, `grant_domain` in
   `src/kernel/proc/grants.c` answers `-EBUSY` for the user session's input
   grant (`input_trusted_now()`, or `!user_active()` for another session).
5. `redraw_frame` returned with `next_frame_ns` unchanged, in the past. The
   damage stayed due (`desk_frame_due`), and `desktop_pause_ns` turned a past
   deadline into a 1 ms wait.

The desktop then ran a full service turn every millisecond, at interactive
priority, for as long as the console was hidden. The serial "present failed"
message is suppressed for `EBUSY`, so the spin was visible only in the loop
record.

The same class existed in the `recovering_fence` early return of the same
function: a fence poll that is refused or not yet CPU-safe returned 0 with the
damage pending and the deadline unchanged.

Every other early return of `redraw_frame` already moved the deadline: text
recovery, monitor off, saver, the refused `display_info` through
`refused_frame_time`, the size mismatch, and the incomplete present through
`refused_frame_time`. A `v3_lease_state` return is excluded from the loop
deadline.

## Decision

The fix follows the fx-fsload backoff that is already in place for a display
owned elsewhere. Windows 98 disables the display driver of a session that does
not own the screen, and GDI draws nothing.

- **Refused pointer synchronisation** (`compositor.c`): the deadline becomes
  `refused_frame_time(d,now)`. That gives 8 frames at `DESK_FRAME_NS`, then a
  retry every `DESK_REFUSED_NS` (100 ms). The damage is kept.
- **Recovering fence** (`compositor.c`): a refused poll uses the same backoff.
  An answered, still-busy fence is polled at the frame cadence and never every
  1 ms.
- **The console comes back** (`input.c`): the `CIUKI_INPUT_RESYNC` that
  returns the console ends a refused-frame wait (`refused_frames=0`,
  `next_frame_ns=0`). The retained damage is then presented on the next turn.
  This is the same reset `display_poll` performs when the display changes
  hands.
- **Animated pointer** (`desktop.c`, `desktop_pause_ns`): an animated pointer
  does not set a wake-up deadline while `desk_display_refused(d)`. Its frames
  cannot be drawn and would only wake the loop for another refused retry.

## Audit of the fx-powerdisp and fx-startbar sources

| Source | Finding |
| --- | --- |
| Brightness OSD (`sh.osd_until_ns`, `shell_power.inc`) | `osd_tick` runs first in `desk_shell_tick`, also under a lease. It clears the deadline at expiry or when the OSD cannot be shown, and the loop deadline uses the same `!power.state` condition. No spin. |
| Backlight poll (`backlight_poll_ns`, `desktop.c` `shell_service`) | Rearmed on every service. The 200 ms period is now used only while the display accepts frames; while frames are refused it falls back to the 1 s power cadence, and the loop deadline ignores it, as under a lease. The OSD cannot show then, so this is not a spin fix. |
| Battery gauge (`power_gauge`, `shell.c`) | Static drawing. Damage comes only from `desk_shell_power_update` on the 1 s power poll when the status changes. No timer. |
| DPMS monitor-off (`desk_saver_tick`, `client.c`) | `saver_monitor_off` draws once. A refusal latches `monitor_failed` until the next input, so there is no retry loop. |
| Tray clock capsule (`desk_shell_clock_damage`) | Damage only when the wall-clock second, or the minute, changes. The real period. |
| Clock and language-chip hover (`tray_hover_damage`, `hover_target`) | Damage only on a target change. The tooltip deadline (`hover_since+600 ms`) is used under the same conditions in `desk_shell_tick` and `desktop_pause_ns`, and stops once the tooltip shows. |

The regression test below keeps the pointer on the clock capsule and an OSD
armed while the console is hidden.

## LOGON_UI

- `apps/logon/ui.c` `failed()` maps `-ETIMEDOUT` to "Please wait a moment,
  then try again." (status class `wait`), as it does for `-EAGAIN` and
  `-EBUSY`. A timed-out call means a busy service, not a missing one.
- `submit()` records
  `[logon-ui] logon request refused op=%u e=%d ms=%llu`. The fields are the
  failing operation (4 BEGIN_AUTH, 6 SUBMIT_AUTH), its error and its duration
  in milliseconds. The record holds no name, password or challenge.

## Tests

| Test | Old code | Fixed code |
| --- | --- | --- |
| Hidden console, turns per second | 1000, 1000, 1000 (`hidden[k]<=50` fails) | 16, 10, 10 |
| Refused fence, turns / polls | not run | 17 / 16 |
| Busy fence, turns / polls | not run | 60 / 60 |

- `tests/host/desktop/lockspin_test.h` (run by `shell_launch_test.c`, by
  default and with `--lockspin`) replays the production loop functions in
  virtual time:
  - the functions are `desk_input` RESYNC, `desk_shell_tick`,
    `desk_frame_due`, `desk_redraw`, `desk_pointer_tick` and
    `desktop_pause_ns`;
  - the pointer GET answers `-EBUSY` while the console is hidden;
  - it asserts at most 50 wake-ups in each simulated second, retained damage,
    and an immediate present after the RESYNC that returns the console;
  - it repeats the check for a refused fence and a busy fence.
- `tests/host/security/logon_ui_test.c`: a locked-screen SUBMIT_AUTH times out
  after 30 s, and a BEGIN_AUTH times out. The test checks:
  - the status text is the wait text;
  - the record is exactly `op=6 e=-ETIMEDOUT ms=30000` (then `op=4`);
  - the record contains no password or name.

## Sources

- Linux DRM master and VT switching: the inactive client stops drawing until
  `SET_MASTER` / the VT returns; it does not poll the device. See
  `drivers/gpu/drm/drm_auth.c` and the "Master and Authentication" section of
  <https://docs.kernel.org/gpu/drm-uapi.html>.
- Windows 98 DDK, display drivers: while a full-screen DOS session or another
  desktop owns the display, the display driver is disabled (`Disable`/
  `Enable` through the VDD), and GDI output to it is discarded. Recorded for
  CiukiOS in the fx-fsload comment on `refused_frame_time`.
- CiukiOS kernel grants: `src/kernel/proc/grants.c` `grant_domain` and
  `grant_check`, `-EBUSY` for a suspended domain.
