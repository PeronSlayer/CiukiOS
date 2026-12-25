# Setup destination and first-boot registration

## Evidence and sources

The supplied installation traces hash 54,714,368 bytes (54.7 MB). The AHCI
trace reports 37,675 ms; the IDE installation trace reports 299,717 ms, both
with 835 blocks and 834 pauses. The installed system's wizard previously
recorded game registration as failed after 1,082 ms of catalogue contention.
These are guest durations, including I/O, scheduling and deliberate verifier
pauses, rather than SHA-256 CPU benchmarks.

- Windows 98 Resource Kit, chapter 2, "Step Five: Setting Up Hardware and
  Finalizing Settings", local read-only `build/rskt/wrkc02_5.htm`: after
  reboot, Setup configures Start menu programs and MS-DOS program settings;
  additional personalization happens after logon.
- [Microsoft Run and RunOnce documentation](https://learn.microsoft.com/en-us/windows/win32/setupapi/run-and-runonce-registry-keys):
  transient setup work can complete at logon and execution can be delayed.
  This supports deferred completion, without importing a modern Windows
  implementation into the Windows 98 model.
- [QEMU instruction counting](https://www.qemu.org/docs/master/devel/tcg-icount.html):
  virtual instruction time is not a cycle-accurate hardware measurement.
- [Intel AHCI 1.3.1](https://www.intel.vn/content/dam/www/public/us/en/documents/technical-specifications/serial-ata-ahci-spec-rev1-3-1.pdf),
  sections 3.1.4 and 10.1: discovery uses implemented ports and attached-device
  signatures. A fixed disk is not restricted to the legacy primary IDE slot.

## Decisions

Game registration gets 600,000 ms, twice the longest supplied verification
trace rounded up. This is a conservative budget for the supported Pentium
II/III class and TCG, not a claim that the slowest physical machine has been
measured here. Physical verification timing remains a lead qualification item.
The wizard displays elapsed waiting seconds and keeps its nonblocking tick.
Only catalogue contention through the wizard's own bound commits
`result=deferred`, then continues. A service timeout, storage error or any
other query failure keeps its explanation and commits `result=failed`.
Deferred results survive an interrupted wizard and the final
`firstboot=done` record does not suppress the desktop's game scan.
Exiting the wizard with deferred games explicitly requests another desktop
game scan, even if its initial scan had already finished.

The desktop's existing sleeping shortcut worker queries and registers bundled
games from one complete catalogue snapshot, using the wizard's idempotent
registry writer. A busy query leaves both visibility and registrations
unchanged and schedules another worker scan after two seconds, even when
shortcut directory watches are active. A successful scan clears that retry;
absent or pending-removal titles are never registered again.
The retry contributes a deadline to the desktop's idle wait, and the normal
worker service submits it when due. It does not depend on mouse input, menu
activity or another filesystem notification to wake the desktop.

The kernel query already reads the image's FAT program tree without requesting
the full image hash (`dosvm_game_program_checked`). Its shared owner serializes
concurrent catalogue operations with EBUSY. The background hash verifier has
digest/version metadata, not a verified per-title catalogue with live removal
markers. No independent verified catalogue can answer these queries safely.
Keep the kernel query and its ownership rules; do not infer that every EBUSY
in the supplied trace is directly caused by hashing or bypass traversal with
unverified component metadata.

Setup's native adapter already enumerates all 16 libdisk slots, including
AHCI disk 4. The defect is the disk page's disk-0-only destination record:
the automated installation waits for that record before sending Next. Record
the selected installable disk on page entry and selection changes. Preserve
the existing preference: native enumeration is ascending disk number, initial
selection is the first installable entry, and an existing installable
selection is retained on inventory refresh. Refused disks remain visible for
diagnosis but cannot proceed; an explicitly selected refused disk gets no
destination marker. Optical and removable media retain their existing device
namespace exclusions and installability checks.

## Deadline ownership and runner budget

The registrar distinguishes catalogue contention from negative service
errors with a desktop-private pending result. The wizard can defer only
when its own elapsed-time or dead-clock poll bound expires after that
pending result. A registry RPC returning `-ETIMEDOUT` is a service failure,
including after an earlier busy query; its diagnostic is preserved.
This keeps the Resource Kit's finalization work and RunOnce's transient
completion model without treating unsuccessful service calls as completion.

`apps/desktop/firstboot_limits.def` is the shared C and runner timing
contract. The automatic limits are acceleration 1 s, sound 10 s, network
10 s, games 600 s, entropy 5 s and clock 1 s: 627 s total. Summary waits for
the user and has no automatic deadline. The runner adds a 60 s margin for
tick transitions, scheduling, rendering and delivery of the summary record,
giving a 687 s summary wait. The installation runner and diagnostic
round-trip runner use this same budget. The existing case-wide budgets
(900 s for the shared installation matrix, 7200 s for the other installed
boot cases) remain separate limits; a slow installation can still exhaust
its total shared budget. Earlier logon waits precede the wizard and its
durable completion is awaited only after Finish, so neither includes the
games deadline. A compiled host oracle compares the actual C step limits,
tick and margin with the runner's values; a production state-machine test
waits through the full automatic duration before accepting deferral and
the summary.

## Verification

Host regressions cover busy registration beyond one second followed by
success, deadline deferral and durable resume, desktop retry scheduling and
actual registry contents, AHCI-only and mixed destination tables, refused
entries and selection changes. Exact commands and outcomes are recorded in
`build/codex/isofix3-report.md`. Runtime installation evidence remains for the
lead; this change has no new image or guest result.
