# fx-acc12: beta-img12 uninstall failures

Directive: `docs/directives/fx-acc12.md`. Evidence: acc-t23 on beta-img12 (`d234abfa`),
runs `79aa75b1` (acc-uninstall-win32) and `61c9eec4` (acc-uninstall-bundled), read in
place. The same B failure is in beta-img10's run `e27ca50e`.

## A. `acc-uninstall-win32`: `[control] remove ... result=-32`

### Which call failed

- `ciuki_win32_uninstall_run()` returned 0. Its helper (`shell-launch --wait`) reports
  pid 13's exit code, and pid 13 exited with 0 at about 226 s.
- The -32 comes from the settle loop of `cp_program_remove_begin()`
  (`apps/control/programs.c`): `ciuki_win32_uninstall_registered()` returned -EPIPE. That is
  `native_error(1062)`.
- In Control, a registry OPEN or CLOSE goes through `desk_w32_exchange()` →
  `reg_remote_win32()` → `reg_registry_rpc()` (`sdk/libreg/transport.c`). Any transport
  errno other than EACCES/EPERM/ENOMEM/EINVAL becomes 1062. The transport has a 5 s
  deadline per request, and a timeout surfaces as ETIMEDOUT.
- Nothing on the broker side was logged: no `link refused`, `reply refused`, fault or
  restart. So this was a client-side timeout. The broker did not refuse anything.

### Why the registry service did not answer in 5 s

1. The registry service (`apps/registry/server.c` `rb_server_step`) is single-threaded.
   - Per link, it read up to 64 messages per step.
   - Each complete request was served (`frame` → `rb_exchange` → `answer`) inside that
     loop.
2. A client's next request is normally not queued yet, because the kernel allows one
   outstanding request per link (EBUSY otherwise). The exception is a client that the
   reply wakes, and that runs before the service's next receive.
   - In the serial capture the focused window's process runs at base priority 9 (`[cpu]
     task=control#57 ... base=9`). The registry service runs at 7.
   - From 283.7 s the focused window was pid 14 (`Au_.exe`, `focus pid=14`). It then
     uninstalled through registry calls.
   - So each reply woke Au_.exe first, its next request was already queued when the
     service read again, and the service kept serving Au_.exe whole requests in a row.
3. Each request of a non-SYSTEM caller costs about 250–515 ms of ACCOUNTS lookups. That is
   the fx-q3ping finding (`docs/validation/fx-q3ping.md`: per-check ACCOUNTS link, 250 ms
   accept wait).
   - A burst of up to 64 requests therefore held the service for tens of seconds.
   - Control's key check waited behind it until its 5 s deadline expired.
   - The `[desktop] not-responding` record on pid 14 ends 1 ms before Control's record.
     It is the 5 s ping rule: pid 14 was inside back-to-back registry RPCs. That is the
     same mechanism as fx-q3ping (slow registry round trips), not a message-wait wake
     defect. It is not fixed twice here.
4. The host reproduction (`tests/host/security/registry_adapter_test.c`, `test_fairness`)
   uses the production server, kernel channels and call 101. A client answers each reply
   at once.
   - Old code: the first step served the busy link 9 requests (`first step served busy=9
     other=1`).
   - New code: the busy link gets one request per step.

### Fix

- **Registry service.** `rb_server_step` serves one complete request per link per step.
  - The fragments of one request still drain in the same loop.
  - A link with a queued request keeps its fd readable, so the next step starts at once
    and no latency is added.
- **ACCOUNTS service.** `acct_server_serve` applies the same rule. Its loop had the same
  64-request shape and serves the registry service's identity checks. This is the class
  audit.
  - LOGON is not affected: `receive_link` already refuses a second request while one is
    pending.
- **Control, Add/Remove Programs.**
  - A key check that the service did not answer is no answer about the key
    (`cp_program_transient`: -EPIPE, -ETIMEDOUT, -EAGAIN, -EBUSY, -ESRCH, -EINTR,
    -ECONNRESET, -ENOTCONN).
  - The settle loop keeps waiting while a process started after the UninstallString lives.
  - When no such process remains, it asks again at most `CP_PROGRAM_CHECK_RETRIES` (40,
    10 s) times.
  - A lasting answer (absent, present, EACCES, EIO, ...) ends at once, as before.
  - A real failure keeps the key and the shortcuts. The list refreshes and the program
    stays listed, so Remove retries it. Windows 98 Add/Remove Programs behaves the same
    way: it lists whatever the Uninstall key still holds after the uninstaller ran
    ([Uninstall registry key](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key)).
  - The NSIS uninstaller copies itself to the temporary directory and runs from there
    unless `_?=` is given ([NSIS 3.2.2](https://nsis.sourceforge.io/Docs/Chapter3.html)).
    That is why the wait must outlive the original process.
  - New diagnostic record, written once per distinct unanswered check:
    `[control] remove settle name=<name> check=<errno> live=<n> poll=<n>`.

## B. `acc-uninstall-bundled`: no `[dosvm-window] video` for the second DOS Box

### Which case it was

The second VM never reached the video state. It was not torn down by the title removal, and
no record was suppressed. After the restart, `dosvm_titles_prepare` applied the removal
(`titles apply ... result=0`). Then `dos_save_store_open` on the VM's table failed:

```text
[dosvm] create refused stage=disk error=-13 game=0 reason=error step=desktop-c
```

The `lifecycle stage=cleanup` record is that refused create unwinding.

### Root cause

1. `dos_save_open` (replay) trims the journal file to its last commit when the file is
   longer, through `io.resize`.
2. `dos_save_store.c` implemented that with `vfs_pagefile_trim`. `pagefile_handle` refuses
   every subject-bound table (`kernel_table`, sec-k03 "SYSTEM pagefile only").
   - fx-wgate had added a POLICY_WRITE check for subject tables to `vfs_pagefile_trim`. It
     was unreachable.
3. `vfs_journal_write` extends the file in 64 KiB steps. vfs.h says: "the on-disk EOF may
   include zero capacity; replay trims the unused tail".
4. The kernel's title removal (`dos_titles_apply` / `dos_titles_remove`) and a first
   journal header write go through that path. So does any forced end, which leaves an
   uncommitted tail.
5. Every later open of that user's journal by the VM's own table (bound to the user's
   subject since sec-k05) failed with EACCES. This covers the desktop C: and the title
   stores under `PROFILE(uid)`.
6. The titles manager's own open succeeded only because the file then had no tail.

The host reproduction (`tests/host/security/dos_identity_test.c` `test_desktop_reopen`) uses
production policy, owner labels, sessions, VFS and FAT, with a subject-bound table:

- old code: `store open error -13` at the first reopen;
- new code: the reopen works in the same session and after a new logon. The uncommitted
  tail of a forced end is dropped, and the file is trimmed to the commit.

### Fix

- New `vfs_journal_trim`, part of the journal family. It follows the `vfs_journal_write`
  rules: a deny-all read/write description of any table, with WRITE granted for a subject.
- `dos_save_store.c` uses it.
- `vfs_pagefile_trim` stays SYSTEM-only and drops its dead subject check. Both share
  `trim_tail_locked`.
- Class audit:
  - `vfs_journal_trim` is the only `pagefile_*` primitive reachable from a user table.
  - The other journal calls (`read`/`write`/`append`/`reserve`) already accept subject
    tables with granted rights.
  - The pager is the only other `vfs_pagefile_*` caller.

## Decisions

- The Control retry bound is 10 s of unanswered checks after the delegate ended. Past it,
  the removal reports the error and the entry stays listed. Removal never claims success
  without a key-absence answer.
- Fairness is one complete request per link per step. It is not a time budget: the kernel
  already allows one outstanding request per link, so a step costs at most one request per
  live link.
