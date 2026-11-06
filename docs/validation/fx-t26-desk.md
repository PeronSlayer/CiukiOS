# img26 desktop mailbox waits

Research and implementation decision (2026-11-06):

- Microsoft, *Windows 98 Resource Kit*, chapter 28, “Process Scheduling and
  Multitasking”, local read-only `build/rskt/wrkc28_4.htm`, paragraphs on Win32
  multithreading and shell folder windows: background work must leave the
  other shell windows responsive. This is the contemporary Windows 98 source.
- [Microsoft, Preventing Hangs in Windows Applications](https://learn.microsoft.com/en-us/previous-versions/windows/win32/win7appqual/preventing-hangs-in-windows-applications):
  avoid UI waits on worker locks and perform blocking work asynchronously.
  Its Windows 7 hang detection details are not a Windows 98 contract.
- [Microsoft, TryEnterCriticalSection](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-tryentercriticalsection):
  a failed acquisition returns immediately. Use the equivalent pthread
  try-lock operation for the desktop's bounded mailboxes.

Comparison with the implementation: `cfg_writer` selects blocking acquisition
when a notifier exists; folder polling and shortcut snapshot/service collection
take blocking locks; the pointer compositor and asynchronous icon lookups also
take blocking locks. Disk I/O is already on workers, but preemption or a worker
waiting on a completion transport while holding a mailbox can still block UI
consumers. `shell-done` is a last-progress label, not a wait primitive.

Decision: defer contended UI mailbox operations without consuming requests or
results. Keep rendering the last complete snapshot; arrange a short, explicit
retry deadline after contention so consuming an earlier completion cannot
strand a result. Normal idle behavior remains event driven. Publish worker
notifications after releasing their mailbox. Retain synchronous startup/tool
paths and worker/shutdown joins. No scheduler, storage, memory-limit or public
ABI change is justified by these records.

Hardware evidence: img26 BOOT1.LOG lines 1242–1250 record shell waits at
502–532 ms; 1305 and 1313 record theme/settings-lock at 503 and 554 ms;
1314 records shell/settings-read at 703 ms; 1318 records render at 516 ms.
These coarse observer labels prove frame debt and identify stages, not exact
instruction addresses or CPU scheduling delays. Host regressions must hold the
actual mailbox locks while servicing input and frames. Hardware confirmation
and any remaining kernel/display scheduling latency belong to integration.

Further source audit: after `shell-done`, `input_settings_apply` called
`INPUT_KEYBOARD_SET` directly. `input_keyboard_settings` reaches
`keyboard_program` in `src/kernel/drivers/i8042.c`: the controller mutex and
four command/reply intervals are blocking. `MIXER_SET_DEFAULTS` also takes
the audio control mutex. Queue complete input/endpoint preference snapshots
on the existing settings worker in an independent 64-byte mailbox; it drains
before shutdown alongside mixer work. Newer snapshots replace pending older
ones, including every preference group so coalescing cannot lose an update.
An unchanged attempted snapshot is not resubmitted every frame. Failed
touch/audio preferences retain a two-second retry deadline; keyboard errors
keep the existing one-attempt policy. Changing preferences/descriptors allows
an immediate attempt.

The completion transport itself used a blocking mutex in `notify`. Jobs mark
their result ready before notifying, so a UI `finish`/join could wait for that
mutex even after all VFS work finished. Serialize nonblocking sends with atomic
ownership and a pending flag; a competing producer records debt and returns.
The active sender releases ownership and reclaims it if a notification raced
its last send. [GCC's atomic builtin documentation](https://gcc.gnu.org/onlinedocs/gcc/_005f_005fatomic-Builtins.html)
specifies the sequentially consistent ordering used for this handoff. Keep
the existing DONTWAIT, full-channel coalescing and error/HUP semantics. A host
test pauses a sender after its token is consumed, joins another ready job,
then requires a second wake without a new publication.

Host evidence: ten 703 ms owner holds all keep input/service/render turns
below 1.3 ms (20 ms bound), and all ten cases fail on the original production
C sources. The original completion mutex blocks the added ready-job join
race until its timeout; the revised transport passes the assertions and
preserves the subsequent wake. Twelve focused host tests pass across the
main run and a retry of one Clang compiler crash. Boot/wallpaper/Tango and
approved-portrait checks and 23 pointer frames retain their pins. Nine
production units compile with the pinned i686 SDK. The ABI oracle prints
3,676 successful contract checks. Full native-event and ABI sanitizer runs
remain unqualified here: LeakSanitizer exits fatally under ptrace after the
test assertions pass, and leak detection was not disabled. Exact commands,
results and evidence logs are in `build/codex/fx-t26-desk-report.md`.

## Claude review (2026-11-06)

Reading the img26 records against the boot timeline changes the root cause.
All seven `[desktop] stall` records of the long session (and their
blackbox replays in the second boot's log) fall between the CiukiDOS
full-screen entry (`[dosvm] fullscreen=1 ... mode=19`, guest grant at tick
175003) and its return (`fullscreen_step=watchdog-return`, tick 187883).
No stall was recorded while the desktop was on screen. Consecutive records
name different labels (`shell-done`, `folder-service`, `shell-tick`), so the
UI thread was progressing slowly, not blocked in one wait; `shell-done`
covers only code that performs no I/O when preferences are unchanged.

During that interval the kernel scheduler (`src/kernel/core/task.c`,
`FOREGROUND_SHARE_PERMILLE` = 50, burst 1 ms) gives the whole desktop
process, UI thread and workers together, a 5 % background share beside the
focused full-screen VM; this follows the Windows 95 DDK model of the
background System VM. The frames the desktop attempted were refused because
the VM owned the adapter (fx-fsload retries them every 100 ms). In six of the
seven records the folder worker was in `directory-compare`: the one-second
desktop-folder poll was consuming the same 5 % share. Windows 98 draws
nothing while a full-screen DOS program owns the display, so these
records are frame debt of a hidden desktop, not visible stalls.

Decisions taken in the review:

- Keep the try-lock mailbox design: user-space mutexes (`sdk/libpthread`,
  `WAIT_WORD`) donate no priority, so a UI wait behind a preempted worker
  is a real inversion when the share is small.
- Retry a contended mailbox after half a frame (`DESK_MAILBOX_RETRY_NS`),
  not after 1 ms. Under the 5 % share a 1 ms retry loop spends the group's
  credit and keeps the higher-priority UI thread ahead of the worker that
  holds the mailbox. Half a frame still returns the result within one frame.
- Launch admission no longer depends on the launcher mailbox: only the
  input thread moves a slot out of or back to FREE, so it tracks ownership
  itself (`launcher.ui_owned`). The first revision refused a click with
  "launch-queue" when the worker held the lock.
- Power-call mailbox contention answers EAGAIN (retry), not EINPROGRESS,
  which marked a power worker that did not exist yet.
- A contended link worker treats Esc as a link-launch cancel only while the
  UI has a link launch outstanding (`launch_link_until`).
- While the display refuses frames (`desk_display_refused`: the fx-fsload
  signal of DESK_REFUSED_FRAMES consecutive refusals), the desktop-folder
  poll and the 2-second theme poll are not submitted; display_poll ends the
  refusal when the display changes hands and both resume on the next turn.
- Stall records taken during a refusal end with ` display=refused`, so a
  trial log separates hidden-desktop frame debt from a visible stall.

The hardware confirmation needed: on the next image, a full-screen DOS game
session either has no `[desktop] stall` record or only records ending in
`display=refused`; after the return (`fullscreen_step=watchdog-return`)
the next desktop frame follows within one frame period, and no record
without `display=refused` appears during ordinary desktop use.
