# fx-sessionr3: contained forced session end (2026-11-20)

Round 3 of the SESSION/POWER area. An independent design-conformance review
rejected round 2's forced session end (b04455c3d). This record lists the
sources, the decisions and the host evidence for each finding. The binding
text is the amendment "Forced session end and contained leftovers" in
`docs/design/user-security-kernel.md`.

## Sources

- ExitWindowsEx and the end of programs that do not respond (Windows 98
  `WaitToKillAppTimeout` 20000 ms, `HungAppTimeout` 5000 ms): already
  recorded in `docs/validation/fx-reboot-busy.md`;
  https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex
- systemd-logind keeps a session in state `closing` while processes of the
  user remain after logout (`KillUserProcesses=no`), lets new sessions start,
  and refuses new sessions past `SessionsMax`:
  https://www.freedesktop.org/software/systemd/man/latest/logind.conf.html
  (KillUserProcesses, SessionsMax) and
  https://www.freedesktop.org/software/systemd/man/latest/sd_session_get_state.html
  (`online`, `active`, `closing`). CiukiOS keeps the bounded-leftover idea and
  the admission limit; it differs in that a leftover must be contained
  (no user code, no grant, no live authority) before the session is DEAD.
- Linux DRM returns the display to the kernel's own console when the last
  master goes away (`drm_lastclose` -> `drm_client_dev_restore`,
  drivers/gpu/drm/drm_file.c and drm_client.c, v6.12):
  https://elixir.bootlin.com/linux/v6.12/source/drivers/gpu/drm/drm_file.c
  The CiukiOS orphaned-lease return is the same kernel-owned restore, with
  the extra rule that the lease is released only after the restore is proven.
- Linux soft-lockup detector (`kernel/watchdog.c` v6.12, `watchdog_timer_fn`):
  it only prints from the timer; it never writes to a block device or the
  network from that context. The CiukiOS watchdog now follows that rule.
  https://elixir.bootlin.com/linux/v6.12/source/kernel/watchdog.c
- Contract lines amended: user-security-kernel.md step 4 ("Only after teardown
  is complete does the session become DEAD"), the k07 note ("END_COLLECT
  stays CLOSING until PID 1 has ended the session's DOS VMs..."), the
  SECURE_ENTER rule "A failed fence keeps a neutral kernel-owned screen", and
  "deny a new interactive session until containment is established".

## Decisions

1. **Contract first.** The amendment defines the deadlines (20 s kill and
   re-interrupt, 25 s forced end), the containment conditions that a forced
   end still waits for (console fence complete, no LIVE/PREPARING member,
   every DOS VM stopped, out of the full screen, unfocused and revoked), the
   only leftovers that may outlive DEAD (L1 STOPPING members in a kernel
   call, L2 contained DOS VMs whose resources wait for a call, L3 retained
   Win32 objects), their accounting, and the admission rule (ENOSPC, "restart
   required").
2. **DOS VMs of an ended session are contained at once, even with a busy
   binding.** `dosvm_destroy` is not run under the owner's in-flight call: that
   call still uses the VM's address space and devices (CREATE asleep in
   storage, a full-screen transaction, PRESENT copies), so freeing them would
   be a use-after-free. Instead the VM is stopped with `dosvm_stop` (the
   asynchronous stop the watchdogs and the BIOS already use), its input focus
   and forwarded input are withdrawn, a full-screen owner is asked to return,
   and the binding is marked revoked; the call releases it on return
   (`dosvm_client_syscall` exit path) and PID 1 collects it otherwise. Both
   requested liveness checks were added too: `dosvm_fullscreen_enter`, the
   Alt+Enter request path, the full-screen watchdog and full-screen key
   routing refuse a VM whose identity is no longer live. A forced end stays
   CLOSING while any VM of the session is not contained
   (`dosvm_session_running`).
3. **Orphaned display lease fails closed.** The kernel return succeeds only
   with a proven neutral picture: the desktop mode or a safe firmware mode
   painted black through the presenter and read back (first, middle and last
   pixel of every row), or VGA text whose notice is written and read back cell
   by cell. Any failure keeps the lease, the suspended grants and so the
   closing session's fence; retries run every second three times, then every
   5 s. When a later desktop is registered the return programs no desktop
   mode (target 0: safe mode or text), never the old desktop's saved mode.
4. **Accounting and admission.** One leftover entry per forced end with
   something left (8 entries), recounted by PID 1 on every pass and cleared
   when empty. Limits: 8 processes, 2 DOS VMs, 1024 Win32 objects, 8
   entries, or a table whose only used records are held by leftovers
   (superseded the first version's reserved slot, see A-H below). Refusals
   return ENOSPC and are counted.
   LOGON maps ENOSPC from SESSION_CREATE to `LGN_MSG_RESTART_REQUIRED`
   (English and Italian). A leftover member's user grant pair is detached at
   the forced end (`grants_session_detach`), otherwise the next session's
   SESSION_LAUNCH would be refused EBUSY by the lingering grant owner.
5. **The 20 s step works on STOPPING members.** `proc_stop_reinterrupt`
   repeats proc_stop's thread interruption (word wait cancelled, blocked task
   made runnable) for the threads still in a kernel call.
6. **No drain records for DEAD sessions.** `secure_session_retained` creates a
   record only for a CLOSING session; PID 1 also releases any record whose
   session is DEAD.
7. **Watchdog (lead decision).** The timer interrupt no longer writes the
   black-box sector or sends netlog's polled packets. The emergency record
   stays in RAM (klog sinks plus `sched_watchdog_emergency`) and
   `sched_watchdog_flush` (PID 1) asks the black box's flusher task for the
   durable copy.
8. **ACCOUNTS check (lead decision).** Round 2 already conforms: the account
   (op 1) is checked on every registry request; the profile reply is reused
   only for the same account generation, and the installation identity file
   is never rewritten while the service runs. No time-based cache exists.

## Re-review fixes (A-H, 2026-11-20)

An independent re-review of 145da9cae said "merge with listed fixes"; all are done:

- **A** `dosvm_boot` commits to BOOTING only with interrupts off after re-checking a per-VM
  `boot_cancelled` flag (set by `binding_contain` and by `dosvm_stop` while CREATING), the
  identity's liveness and the state; it takes the input focus only then. Host test: the session
  ends during the boot-sector read of `dosvm_boot` (disk-read hook): CREATE fails EINTR, no
  guest, no focus, nothing left.
- **B** The orphan proof runs inside the recovery transaction (switch and framebuffer change
  held), by CPU fill and read-back; palette, banked (RAM shadow) and missing frames are no
  proof; one failed graphics proof withdraws the frame (`fbdev_change_withdraw`) and goes to the
  VGA text step at once. Host cases: a read-back that stays non-black (writer between fill and
  read-back) ends in proven text; banked and palette classify as no proof. The contract
  (point 6) states what the user sees and can do in each outcome, including a permanent fence.
- **C** The reserve is dropped. ENOSPC ("restart required") only when leftovers are the cause;
  a table filled by DEAD records of ordinary holders answers EBUSY, which LOGON retries. Host
  tests: six Log Off/logon cycles with SYSTEM briefly holding the old subject, in the secure
  gate (EBUSY, no refusal) and through LOGON (no restart message, every logon starts a desktop).
- **D** In-create VMs are counted by session (L2); a full leftover table sets a sticky overflow
  that refuses logons until restart; the contract says L1 and L2 both hold the DEAD record.
- **E** PID 1 repeats the re-interrupt of leftover threads about every 5 s (record once a
  minute).
- **F** `grants_session_detach` detaches every user-domain grant description of the session that
  a stuck member holds, whatever its owner pid. Host test: a stuck helper holding the desktop's
  display description; the next session launches.
- **G** The DEAD transition is marked started before the detach (which may yield in
  `fbdev_scanout_home`); a concurrent END_COLLECT sees CLOSING. Host test re-enters END_COLLECT
  from inside the detach.
- **H** The kernel's text notice is English and Italian together: the kernel has no session
  language at that point (the session ended) and reads no settings inside the transaction; both
  supported languages fit the 80x25 screen (Latin-1 e grave shown in cp437). The l10n renderer
  takes the expected language from the runner (`CIUKI_L10N_EXPECT`) instead of guessing it from
  the "Safe Mode" string.
- Also tested: a VM still owning the full screen keeps the session uncontained; the
  restart-required screen offers Turn Off Computer with Restart and Shut Down.

## Host evidence

See `build/codex/sessionr3-report.md` for the commands and exit codes. New
regression tests (all fail on b04455c3d):

- secure gate `H09 fx-sessionr3 forced end`: STOPPING member re-interrupted
  at 20 s; uncontained DOS VM and unfinished fence keep a forced end CLOSING;
  leftovers counted by kind; next logon admitted while a leftover exists;
  ENOSPC at the DOS VM limit and when leftovers hold every record; release when the calls
  unwind; no drain record for DEAD sessions.
- dosvm `H09 DOS teardown (fx-sessionr3)`: busy binding of an ended session
  contained, Alt+Enter by the next session refused, release on return.
- display present `fx-sessionr3 orphan lease` (fence kept on -EIO/-EBUSY,
  no old mode under a later desktop) and `fx-sessionr3 orphan return` (black
  frame proven, text proven, failures returned).
- LOGON `H10 fx-sessionr3 restart required`: three Log Offs with a stuck
  desktop, fourth logon refused with the message, recovery after unwind.
- LOGON_UI golden `welcome-restart-required`; l10n render in English and
  Italian (640x480, no clipping).
- scheduler watchdog: no device write from the IRQ, one worker flush.

## Still to verify on QEMU and hardware

See the report's last section for the exact serial records.
