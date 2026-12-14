# fx-upd12xfails: three acceptance cases failing on upd12x

Date: 2026-11-29 (research and analysis after `date -Iseconds`
2026-11-29T18:30:28+01:00). Image under analysis: upd12x `a5783360…`
(build revision `4d0596048`). Comparison image: upd12w `70fecba3…`
(`4a6ad47c8`). The QEMU evidence is read-only, in the lead's checkout
`CiukiOS-wt-beta-img53L/build/test-runs/`. No QEMU run was made for this
analysis.

## Summary

| Case | Root cause | Introduced by the upd12x merges? | Change |
| --- | --- | --- | --- |
| acc-installer-gentee | w32srv ended by SIGPIPE when it replied to a Win32 client that the desktop's end-session SIGTERM had killed mid-request; the session closed as a crash of its critical service | No: the same race on image `97a4e40b` (`785bdf3ce`, 2026-11-26), run `acc-installers/1435da88` | Product fix: w32srv ignores SIGPIPE, as wineserver does |
| acc-install-wolf3d | A Wolf3D menu key's make and break reached the DOS VM in one batch (both queued, the make waited 0 ms); Wolf3D polls a key table, so the key was lost and the menu fell out of step | No: the same class failed acc-install-duke3d on upd12w itself (`acc-t23/efb88aa5`, sound-setup-21, `why=queued us=102`) | None: lead decision (below) |
| acc-dos-wacky | The in-race Esc was not sampled (no race menu opened, both quit Escs ignored); the route then fell out of step | No: identical failure on `d4150b8e` (`ec0c03101`), which precedes every upd12x merge (run `acc-t23/83826fbe`) | None: lead decision (below) |

The directive lists `acc-installers/0ce452db` as a failing gentee run. It is
the passing upd12w run (`4a6ad47c8`, outcome `pass`); the two failing gentee
runs retained are `fcac7276` (upd12x) and `1435da88` (setupfactory-6, before
the range).

## acc-installer-gentee

Serial evidence, `acc-installers/fcac7276/serial.log`: end-session begins
(line 2342) and is agreed; three seconds later the desktop's end-session timer
(`DESK_POWER_CLOSE_NS`, `apps/desktop/desktop.h`) sends SIGTERM to the still
running Setup Generator (pid 13, `apps/desktop/client.c` `desk_power_tick`);
its three windows close, then
`[security] critical-role role=w32srv pid=6 session=1 status=13 raw=0 signal=13 action=close-session`.
The session ends with reason 0, the logon shows the welcome screen and power
off is never requested. Pid 13 spent 30–55 % of every second blocked in
`IPCReceive … peer=6:w32srv` until it was killed (its `[win32] activity`
records), so a kill during a w32srv call is likely. The only w32srv send that
can meet a closed peer while the desktop is alive is the reply at
`apps/w32srv/main.c` (`ciuki_channel_send(…, DONTWAIT|CIUKI_CHANNEL_REPLY)`).
The kernel posts SIGPIPE to the sender before returning EPIPE
(`src/kernel/proc/channel.c`, send to a peer whose side is closed), and w32srv
never changed SIGPIPE's default action (terminate). The upd12w pass
(`0ce452db`) has the same three-second SIGTERM, with pid 13 not inside a call.
No file under `apps/w32srv` and nothing in `channel.c` changed in
`4a6ad47c8..4d0596048`.

Sources:

- POSIX `write()`, [EPIPE]: "A SIGPIPE signal shall also be sent to the
  thread." <https://pubs.opengroup.org/onlinepubs/9799919799/functions/write.html>
- Wine `server/main.c` (`main`): `signal( SIGPIPE, SIG_IGN );` beside the
  other early handlers;
  `server/request.c` `send_reply`: `else if (errno == EPIPE) kill_thread( current, 0 );  /* normal death */`.
  <https://raw.githubusercontent.com/wine-mirror/wine/master/server/main.c>,
  <https://raw.githubusercontent.com/wine-mirror/wine/master/server/request.c>
  (the gitlab.winehq.org copies refused automated access on 2026-11-29).

Decision and implementation: w32srv sets SIGPIPE to ignored before its first
channel send (the readiness message). Every send already handles EPIPE: the
reply path retires the client (`wr_exit`, session close, endpoint close) and
the watch channel path drops `console_watch`. A failed reply now leaves one record,
`[win32] w32srv reply-failed pid=<client> error=<errno>`, so a QEMU run shows
when the race happened and was survived (`apps/hwreport/log_schema.inc`
regenerated for it and for the new start-failure stage `sigpipe`). This is
the existing pattern of the desktop (`apps/desktop/desktop.c` "Kernel channel_send posts SIGPIPE as
well as returning EPIPE"), libdeskui and dosbox.

Host test: `tests/host/win32/server_loop_test.c` modes 7 and 8 (run by
`tests/host/win32/test_server_loop.py`) replay the production w32srv loop with
a fake channel layer whose send to a vanished peer does what `channel.c` does
(`raise(SIGPIPE)`, then EPIPE). With the signal disposition reset to default,
the binary ended with status -13 without the fix (reproduction), and passes
with it: mode 7 the reply to a vanished client (client retired, endpoint 123
closed, loop continues), mode 8 the desktop's watch channel (channel dropped,
loop continues).

Class audit: the roles whose end closes or conceals sessions
(`src/kernel/proc/security.c`: desktop 6 and w32srv 7 close the session;
logon 1, logon UI 2 and account 3 conceal every session) were checked. The
desktop already ignores SIGPIPE. Logon (`apps/logon/client_ciuki.c`) and the
account service (`apps/accounts/kernel_sys_ciuki.c`) call `CHANNEL_SEND`
directly and keep SIGPIPE's default; `lgn_reply` answers links of logon UI,
the account service and the session desktop. They are reported to the lead,
not changed here (their restart semantics are not part of this directive).

## acc-install-wolf3d

Runs `acc-t23/1ca73a63` and `6c526b60` (both upd12x) fail at the DOS
calibration's sound-setup steps inside Wolf3D's windowed menus. The key
exposure records show one lost key in each:

- `1ca73a63` seq 555, `y` at "Press Y to abandon it": `why=queued us=106`;
  the kbd record before it reads `events=2 queued=2 in60=0 irq1=1/0/0
  pending=2 obf=1 wait_ms=0 … irr=03 isr=00 vif=1`: make and break both
  queued, the make queued 0 ms earlier. Wolf3D did not quit; the next keys
  went to its handler (`live`/`queued`), not to the DOS prompt (`bios`, as in
  the upd12w pass `dc494be1`).
- `6c526b60` seq 530, the second `down`: `why=queued us=110`; the following
  `ret` selected another item, so the `y` (live, 158 ms) answered nothing.

`queued` means the guest read the make after the host had already released the
key (`dosvm_kbd.c` `kbd_exposure`, `d->catchup`). `pending=2 wait_ms=0` shows
the press reached the VM together with its release: the batch formed upstream
of the VM (QEMU input, the guest PS/2 driver, the desktop's input turn or the
DOS box's forwarding), not in the VM's IRQ delivery. The calibration holds
each key 0.2 s of host time; under TCG (guest/host rate 0.32–0.55 in these
runs) that is 65–110 ms of guest time, and a desktop turn of that length
(frame_max 78–293 ms in these windows, in passing and failing runs alike)
can collect both events.

Wolf3D reads these keys from its key-state table, which its INT 9 handler sets
on a make and clears on a break: `Confirm` calls `IN_ClearKeysDown()` and then
loops `while(!Keyboard[sc_Y] && !Keyboard[sc_N] && !Keyboard[sc_Escape])`;
`HandleMenu` moves the cursor and calls `TicDelay(20)`, which waits while
the direction is still held (`while(TimeCount<count && ci.dir!=dir_None)`),
so a held direction moves again after 20 tics (id Software's released source,
<https://raw.githubusercontent.com/id-Software/wolf3d/master/WOLFSRC/WL_MENU.C>,
`HandleMenu`, `TicDelay`, `Confirm`). A make and break delivered back to back
inside one poll interval never set the table entry the loop sees.

The behaviour of the VM is the one fx-dukekeys and fx-acc21 specify: the
physical stream is preserved, breaks are delivered promptly, no minimum hold
(`docs/validation/fx-dukekeys.md`; host test `test_keycollapse`: "A released
physical key must be up before the next frame even if no application interval
occurred after the make"). fx-dukeirq changed IRQ 1 to the 8042's level line
(`dosvm_irq_line`); read against the previous code it is equivalent for the
keyboard (one request per output byte, the port 60h read withdraws it, the
next byte requests again after the handler's IRET), and the whole DOS VM
keyboard host suite passes on this tree
(`host_kernel_tests.sh --dosvm-keyboard`, 8,504,370 checks, including
fx-dukeirq's INT=0 and in-service cases).

Not attributable to a merged change: batched deliveries occur on every image
(keys exposed less than 1 ms: 2.5–64 % per install run on `3041094d`,
`70fecba3`, `d4150b8e` and `a5783360`), and upd12w itself failed
acc-install-duke3d the same way (`efb88aa5`, sound-setup-21, `ret` with
`why=queued us=102`). No desktop or DOS box input path changed in the range
(`apps/dosbox` unchanged; the `apps/desktop/input.c` changes are pointer
state, `WM_ACTIVATEAPP` and detached windows); fx-irqchain's `sync.c` change
acts only when the 64-entry wake ring is full. Background storage writes and
desktop frame costs during the Wolf3D menus are the same in passing and
failing runs.

## acc-dos-wacky

Runs `acc-t23/25cb7922`, `3c079baa` (upd12x) and `83826fbe` (`ec0c03101`,
before the range) fail the same way. In every passing run (`c617b3a6`,
`6ae17a85`) the first quit Esc is followed by the race menu, visible as the
menu's VGA status polling (port 03DAh exits per window from about 250 to
3505 and 21448 in `6ae17a85`). In every failing run neither quit Esc changes
it (190–300 per window throughout) although both were read live for 72–79 ms
of VM time; the route then navigates nothing and the race keeps running.
This is the open item already recorded in `docs/validation/fx-gamecal.md`
(run `2498ee3c`, "the in-race Esc was ignored", the key-state table polled
once per frame under TCG at about a third of real time). The failure on
`ec0c03101` excludes every upd12x merge.

## Decisions for the lead

1. Wolf3D (and the same class in other DOS calibrations): the harness's
   0.2 s host hold does not guarantee that the press reaches the VM before
   the release. Options: (a) keep the product as fx-dukekeys decided and make
   the calibration robust (a re-press only when the key's exposure record says
   `queued`/`no-foreground` and the step's screen did not change, recorded as
   a retry); (b) longer holds for game-menu keys (Wolf3D's menu repeats a held
   direction after 20 tics, `TicDelay(20)`, so this needs a calibration run); (c) a
   product pacing rule only for a make whose break arrived before it was read,
   which would revise the fx-dukekeys decision.
2. Wacky Wheels: promote the speed-independent route drafted by fx-swcal /
   fx-accdos53L (`tests/dos-titles/gameplay/wacky.json`, `verified: false`,
   screen barriers on the race menu, the race list and the main menu) after a
   QEMU calibration, or accept the documented intermittency.
3. Logon and account service: same SIGPIPE class as w32srv (see the audit
   above).

## Round 2 (lead decisions of 2026-11-29 18:36)

Analysis and implementation after `date -Iseconds` 2026-11-29T18:55:45+01:00.
No QEMU run, no image build.

### Decision 1: the harness presses again a key the game never saw

Implemented in the shared step engine of the DOS calibrations
(`scripts/test/dos_calibrate.py` `Session`, used by the explorer and by every
`acc-install-*` replay through `InstallSession`). The product's key delivery is
unchanged (fx-dukekeys stands).

A step is eligible only when its whole input is one plain key (one action, one
key, no modifier, no text: `repress_code`), so a key pressed again never
overtakes a later key of the same step. After the press the engine looks for
that key's exposure record (`[dosvm] key vm= gen= seq= code=… why=…`,
`src/kernel/vm/dosvm_kbd.c` `dosvm_kbd_report`): the first record of the
calibration VM with the key's set-1 code after the press, with a sequence
number above the last record already attributed (`KeyWatch`). It presses the
key again when, and only when:

- the record's `why` is `queued` (the guest read the make after the host had
  released the key: `kbd_pop` `d->catchup`) or `no-foreground` (no foreground
  execution of the game while the key was down): `dos_keys.NEVER_SEEN`;
- the step's screen has not left the previous step's final states
  (`Settle.changed` false, judged no earlier than two samples after the press,
  `REPRESS_LOOK`). A game that latches the last make in its own handler sees
  even a `queued` key (Wolf3D `IN_Ack` reads `LastScan`), and its screen then
  moves: no second press. The first step of a run has no previous screen and
  is never pressed again;
- the step has had fewer than `REPRESS_MAX` (2) re-presses.

A passing settle waits for the key's record, at most `REPRESS_RECORD_WAIT`
(15 s of host time; the VM prints the record at its next report, one
`DOSVM_SERIAL_INTERVAL` = 2 s of guest time, 3.1–6.3 s of host time at the
measured guest/host rates 0.32–0.65). A VM that has printed no exposure record
(an image before fx-dosreg, the runner's scripted fakes) never holds a settle.
Each re-press is recorded in the step's row and state (`represses`: time, key,
serial line, record `seq`, `why`, `us`) and in its stimuli (the second key).

Applied to the failing runs: `1ca73a63` sound-setup-21 (`y`, seq 555,
`why=queued us=106`, Confirm dialog unchanged) and `6c526b60` sound-setup-14
(second `down`, seq 530, `why=queued us=110`) are both single-key steps after
a captured previous screen, so both keys would have been pressed again.

Set-1 codes (`dos_keys.SET1`): QEMU keycodemapdb `data/keymaps.csv`, columns
"QEMU QKeyCode" and "AT set1 keycode" (0xe0XX = E0 prefix, recorded by the VM
as bit 8), <https://raw.githubusercontent.com/qemu/keycodemapdb/master/data/keymaps.csv>,
checked against the codes printed in `1ca73a63`/`6c526b60`. `pause` (E1
sequence), `print` (keymaps.csv gives the Alt+SysRq code 0x54) and `menu`
(keymaps.csv E0 1E, Linux KEY_MENU) have no unambiguous code and are never
pressed again. Wolf3D's polling of `Keyboard[]` and latching of `LastScan`:
id Software `WL_MENU.C` (`Confirm`, `HandleMenu`) and `ID_IN.C`:
`INL_KeyService` sets `LastScan` and `Keyboard[k]` on a make and clears only
`Keyboard[k]` on a break; `IN_CheckAck` (used by `IN_Ack`) returns true on
`LastScan`, <https://raw.githubusercontent.com/id-Software/wolf3d/master/WOLFSRC/ID_IN.C>.

The gameplay routes of the `acc-dos-*` cases (acceptance steps, not this
engine) are not changed; Wacky Wheels is decision 2 (the lead's QEMU
calibration of the speed-independent route), and its quit Escs were read
live, so this rule would not have applied there.

### Decision 3: the SIGPIPE class in every service

Sources: POSIX `write()` and `send()` (EPIPE, "A SIGPIPE signal shall also be
sent to the thread", MSG_NOSIGNAL),
<https://pubs.opengroup.org/onlinepubs/9799919799/functions/send.html>;
POSIX `exec`: "signals set to be ignored (SIG_IGN) by the calling process
image shall be set to be ignored by the new process image",
<https://pubs.opengroup.org/onlinepubs/9799919799/functions/exec.html>;
wineserver `server/main.c` `main`: `signal( SIGPIPE, SIG_IGN );`; Dropbear
`src/svr-main.c` `commonsetup()`: `signal(SIGPIPE, SIG_IGN)`
(<https://raw.githubusercontent.com/mkj/dropbear/master/src/svr-main.c>);
this port's Dropbear restores `SIG_DFL` before it executes a session's
program (`dbutil.c`, `apps/sshd/patches/0001-ciukios-port.patch`).

Kernel facts (this tree): SIGPIPE is posted before EPIPE by `channel_send`
(`src/kernel/proc/channel.c`, a peer whose side is closed), by
`channel_pipe_rw` (a pipe without a reader) and by a socket send without
`MSG_NOSIGNAL` (`src/kernel/net/lwip/sockets.c`). On a security service link
a peer that exited or closed normally is revoked, and the send returns
`-ESRCH` before that branch (`channel.c`, `c->service && c->revoked[peer]`);
SIGPIPE there needs a closed but not revoked peer. PID 1 has no signal
actions, so the services it starts begin with every signal at its default;
`proc_prepare` (`src/kernel/proc/process.c`) passes ignored dispositions to a
child, so programs the desktop starts already inherit its ignored SIGPIPE.

| Process (started by) | SIGPIPE before | Sends that can meet a vanished peer, and their failure handling | Change |
| --- | --- | --- | --- |
| logon (PID 1) | default | `lgn_reply` (links.c): logs "reply failed", retires the link; `auth_send`: drops the AUTH link | ignored first in `apps/logon/main.c` |
| logon-ui (PID 1) | default (libdeskui ignores it only in `du_window_open`, never called here) | `client_send` (logon_proto.c): closes the link, callers reconnect once | ignored first in `apps/logon/ui_main.c` |
| accounts (PID 1) | default | `deliver_reply` (kernel_adapter.c; the service releases the peer), `frame_send` to LOGON (drops it), `refuse` (result ignored); blocking sends (flags 0) | ignored first in `apps/accounts/main.c`; new record `[accounts] reply-failed op= role= session= error=` |
| registry (PID 1) | default | `answer` (server.c): the caller closes the client; ACCOUNTS client through libreg (`reg_remote_close`) | ignored first in `apps/registry/main.c`; new record `[registry] reply-failed op= endpoint= pid= error=` for a send failure (an `-ESRCH` liveness answer already had "reply dropped") |
| desktop (logon) | ignored (`desk_ignore_sigpipe`) | — | none |
| w32srv (logon) | ignored (round 1) | — | none |
| printspool (desktop) | inherited ignored | `job_outcome` (spool_notify.c), a plain channel to the desktop: kept the descriptor and sent into it again for every job | ignored first in `apps/printers/spool.c`; an EPIPE (any failure but EAGAIN) closes the channel once with `[printspool] notify-failed error=`; EAGAIN still drops one notification |
| netshare --serve (desktop) | inherited ignored | TCP `send` with `MSG_NOSIGNAL` (daemon.c `transmit`, browse_client.c), `disconnect` on failure; UDP `sendto` | ignored first in `apps/netshare/main.c` |
| sshd (PID 1, only when enabled) | ignored by Dropbear `commonsetup()` (both the listener and each `-i` session copy); `SIG_DFL` restored before exec (dbutil.c, patch 0001) | socket `write()` | none (covered by `tests/host/sshd/signal_runtime_test.c` through `test_sshd.py`) |
| ciuki-shell (sshd session) | ignored (`apps/sshd/shell/main.c`) after environment reads only | pipes to its commands | none; added to the host test |
| ciuki-update | — | one-shot console command, prints to stdout, then exits; the update agent is in the kernel (`src/kernel/fs/update.c`) | none: not a service |
| Setup (PID 1, setup mode) | default | receives only (hwreport) | none: no send |

Children: logon starts the session desktop and w32srv through
`SESSION_LAUNCH` (`proc_prepare` with logon as parent), so they now inherit an
ignored SIGPIPE; both already ignore it themselves, so nothing changes for
them or for the programs the desktop starts. The account service, the
registry, logon-ui, printspool and netshare start no programs. A Win16/DOS or
POSIX program that expects SIGPIPE's default action is started by the
desktop, which already passed it an ignored SIGPIPE before this change
(unchanged; not part of this directive).

The new failure texts are in `apps/hwreport/log_schema.inc`
(`scripts/gen_log_schema.py`).
