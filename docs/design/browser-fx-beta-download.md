# Streamed download policy amendment

Directive: [fx-beta-download](../directives/fx-beta-download.md).

Research checked against the pinned NetSurf 3.11 sources and primary sources:

* [RFC 9110, 8.6](https://www.rfc-editor.org/rfc/rfc9110.html#section-8.6):
  Content-Length has no protocol size ceiling; decimal conversion must reject
  integer overflow. Parse framing separately from local admission.
* [RFC 9112, 6.3 and 7.1](https://www.rfc-editor.org/rfc/rfc9112.html#section-6.3):
  incomplete lengths/chunks are errors; retain TE/CL conflict and EOF checks.
* [RFC 6266, 4.2–4.3](https://www.rfc-editor.org/rfc/rfc6266.html#section-4.3):
  attachment names are advisory; strip path components and unsafe characters.
* [NetSurf source](https://source.netsurf-browser.org/netsurf.git/), also
  [upstream mirror](https://github.com/netsurf-browser/netsurf): pinned 3.11
  `content/hlcache.c:hlcache_migrate_ctx` calls
  `llcache_handle_force_stream` only for a download; `content/llcache.c`
  resets consumed streaming source bytes; `desktop/download.c` owns callback
  contexts. The frontend must abort before destroying a live context.

The previous 8 MiB encoded/decoded HTTP and store ceilings are superseded
**only for streamed downloads**. Documents retain both 8 MiB body ceilings,
parser/DOM admission and existing decoding budgets. Framing numerals use
checked size_t conversion. A download promotion raises the fetch's two body
ceilings to 256 MiB; it does not change document admission or allocate a body
sized buffer. Pending input and decoded output remain 16 KiB each.

The user download quota defaults to 256 MiB per file. The optional environment
setting `CIUKI_DOWNLOAD_QUOTA_BYTES` lowers it (decimal bytes, 1..268435456);
invalid settings fail closed. Four concurrent frontend slots remain the limit.
Each write checks the quota with subtraction before arithmetic and checks
current free disk space, retaining 1 MiB for filesystem/system activity.
The native MEDIA_GET_SPACE query must have completed counting; an unknown
count returns EAGAIN instead of treating its upper bound as available space.
Free space is advisory and concurrent writers can consume it: ENOSPC from
write/fsync is always authoritative. No memory limit is changed.

Staging is exclusive in Documents. Save creates an exclusive destination,
copies with a fixed 1 KiB buffer and fsyncs before releasing staging; there
must be room for both copies. Duplicate, permission, read/write/fsync/close
failures preserve complete staging for retry and remove the partial
exclusive destination. Cancel, transport error and browser shutdown discard
staging. A failed write is terminal for its staging object.

The runtime UI/disk acceptance gate is separate from the streaming-size
host gate. QEMU and T23 results must be recorded by the lead; host results
alone do not qualify native disk/network responsiveness or durability.

The 256 MiB ceiling is deliberately below the target's signed 32-bit file
positions and finite FAT32 file size, while permitting the required 32 MiB
fixture. The 1 MiB reserve is a conservative admission reserve, not a disk
reservation or a guarantee against other writers. Both are local policy
values for lead review, not HTTP protocol limits.

The attachment amendment also routes a valid non-inline Content-Disposition
through download migration before MIME sniffing: upstream 3.11's ordinary
migration tests effective MIME support, which otherwise renders a text/plain
attachment. Invalid disposition fields keep upstream's fallback behaviour.
The [upstream download-window guide](https://www.netsurf-browser.org/documentation/guide#DownloadWindow)
also describes staging while receiving and an explicit destination choice.

`tests/suites/beta-download.json` supplies nine independent UI boots; identical
cases are appended to `acc-t23` without changing its original order. They use
the existing isolated f6:browser DNS/CA gate and its 120 guest-second deadline,
then QMP keys operate the production dialogs. Ordinary acceptance boots keep
their no-probe policy. The fixture exception allows only this run's browser
BEGIN/DATA records and rejects END, a foreign run/probe, and panics.
A stopped-overlay oracle checks exact size/SHA-256 and absence of staging;
wrong hash, truncation, absent inventory and leftover-file controls fail.
The small saved attachment is reopened using the normal Open action and
requires the named CiukNote window. This proves the launch; the independent
file hash is obtained only after teardown, per the disk-oracle contract.

Duplicate-name and full-disk fixtures are written only to the run overlay
before boot through the existing writable FUSE export/mtools path. The filler
leaves 3–4 MiB free, verified from FAT entries, and its sparse host input is
removed even on copy failure. Full-disk boot overhead, the sealed Services directory
save refusal, and the probe's desktop credentials require runtime review;
these fixture boots do not replace normal-account or T23 validation. Save
uses the worker path described below; measure its UI latency on T23.

The permissions fixture targets `/System/Services/beta-denied.txt`: the
repository's `security_policy.c` marks Services SEALED, unlike the
administrator-writable System PROGRAM directory. `security_bootstrap_desktop`
attaches uid 1000's bootstrap credential to the f6 desktop. Actual logged-on
account behaviour remains part of T23 qualification. Upstream GTK's
`gui_download_window_data` treats write errors as Save failures and its Cancel
handler aborts the download context; these were compared with Ciuki's table
and abort-before-release path.

Review follow-up (fx-download2): the native media ABI uses drive indices
0..25 (C: is 2), including mounted letter paths. Initially streamed retrievals
must set download transport admission immediately after fetch_start, as well
as on later promotion. NetSurf 3.11's browser_window_download requests
LLCACHE_RETRIEVE_STREAM_DATA directly. Its llcache callback protocol replays
headers on NSERROR_NEED_DATA; preserve that return from attachment migration
so zero-byte responses create their download window before DONE. RFC 9110
section 6.4 permits zero-length content; RFC 6266's attachment handling does
not depend on a nonempty body.

Staging fsync, destination copy and destination fsync run on bounded workers
(at most one per frontend slot, 128 KiB stack each). Workers own moved storage
records and copied destination paths; they never call NetSurf or the toolkit.
The UI polls mutex-protected completion/progress, presents Cancel during copy
and flushing, and joins only after completion. Cancellation is cooperative
between I/O calls and checked after fsync: it cannot interrupt an outstanding
kernel disk operation, but browser input/redraw/liveness keep running. Errors
preserve complete staging for retry; cancellation removes staging and any
exclusive partial destination. After the UI loop ends, process teardown
cancels and reaps disk tasks before exit to prevent orphaned files; teardown
can wait for an outstanding disk operation. Success is committed under
the same lock as cancellation; a cancellation after commit observes success.
No document or public ABI limit changes.
