# Collector finalisation and upload waits

Research and implementation record for fx-isocollect, 2026-12-16.

The directive names no external specification. The relevant primary sources are:

- [PKWARE APPNOTE](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT),
  sections 4.3.12 and 4.3.16: writing all input files does not complete a ZIP;
  the central directory and end record still have to be written.
- [QEMU user networking](https://www.qemu.org/docs/master/system/invocation.html),
  `restrict` and `guestfwd`: explicit forwarding remains available with network
  isolation enabled.
- [libslirp DHCP implementation](https://raw.githubusercontent.com/utmapp/libslirp/master/src/bootp.c),
  `bootp_reply`: restricted mode omits router and DNS options. The fixture's
  HOSTS mapping and directly connected 10.0.2.0/24 route can reach its explicit
  10.0.2.100 forwarding without either option.
- [poll](https://man7.org/linux/man-pages/man2/poll.2.html) and
  [nanosleep](https://man7.org/linux/man-pages/man2/nanosleep.2.html): readiness
  may return immediately; HUP/error events do not constitute useful progress.
  A no-progress retry needs a bounded sleep and cancellation/deadline checks.
- Windows 98 Resource Kit, chapter 27, "Using Windows Report Tool",
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc27_2.htm`: save a local
  report when a connection is unavailable, then transfer it separately.

Repository comparison: the archive builder has bounded directory loops, but
generated entries and directory output did not announce finalisation. The UI
unconditionally invalidated unchanged status text on every idle turn, keeping
its paint loop runnable. The native upload adapter required a default route
even for a directly connected destination; the harness independently demanded
a gateway which restricted slirp deliberately does not advertise. TLS waits
ignored HUP and could retry immediately when readiness produced no TLS bytes.

The numeric privacy matcher also had an ineffective work bound: numeric
backtracking rescanned shorter prefixes with `shape_ok()` after recursive
`pm()` had exhausted `LS_STEPS`. The outer numeric loop neither stopped nor
charged those scans. An ASan/UBSan reproduction using the production matcher
times out after five seconds on HEAD; the fixed matcher rejects it within its
work budget. A regression also exercises the production builder filtering a
malformed numeric hardware-report field after BUILD.TXT has reached 100%.
Bound and charge initial numeric scans, prefix validation, padding and literal
hashing to the existing budget and fail closed on exhaustion;
ordinary diagnostic values remain subject to the existing privacy oracles.
This establishes a worker CPU-spin defect in the finalisation path, but the
supplied serial log does not include the original worker's input or user PC,
so it cannot establish that this exact field caused that particular guest run.

Decisions: retain ZIP format and publication semantics; expose finalising,
syncing, publishing and sending stages; avoid repainting unchanged status;
check cancellation through finalisation writes; allow a configured direct
route only when it actually matches the resolved fixed destination; keep the
fixture isolated and verify its observed subnet configuration. Preserve the
saved ZIP for every upload failure. No ABI or public SDK changes are required.

Host evidence, original-incident attribution limits and lead rerun commands
are recorded in `build/codex/isocollect-report.md`. Guest closure requires the
lead's `f9-iso-selftest` run; host success alone does not close the ISO blocker.

Host verification passed: the complete `--isoselftest` gate (115 tests, two
sandbox loopback skips), Setup's full suite with 69 frame goldens and Rescue
cases, all four hardware-report tests, the upload suite including i686 code
generation, the generated-schema check and all 11,013 localized source
strings. ASan/UBSan stayed enabled; LeakSanitizer was disabled by the explicit
sandbox exception. H1 and QEMU were not run. In the isolated production-builder
comparison, the original matcher exceeded five seconds after `input=100`;
the fixed builder completed in 0.012 seconds. Scratch artifacts were removed.

## Round 2

The review found another pre-matcher scan: `wide_extent()` retried the same
space run from each byte when prose followed it. Advance past each whole run,
preserving the boundary at its first space when the next token is a key.
Exercise a generated hardware entry through `hr_bundle_write()`, after the
last source reaches 100%, with a long space run followed by ordinary prose.

The [fsync specification](https://man7.org/linux/man-pages/man2/fsync.2.html)
states that the call blocks until the device reports completion. Rescue must
therefore keep its input thread separate from sync and media/publication I/O.
Use the existing owned `du_job` primitive for those operations, report syncing
and publishing on the input thread, and pump Cancel between and during them.
Final-stage callbacks drain input even inside the usual 50 ms repaint
interval; unchanged status text does not invalidate the UI again.
Wait for each job before closing or reclaiming its arguments, consistent with
[pthread_join](https://man7.org/linux/man-pages/man3/pthread_join.3.html).
Cancellation before the atomic rename preserves the previous complete ZIP;
once that commit begins it must finish, and a successful commit is reported
as saved. The existing FAT replacement transaction remains unchanged
(`posixpath.c`/`fat_rename_replace()`).

Desktop and Safe mode also need a cancellation check after their final
`same_medium()` query, before calling the publisher. A cancellation delivered
while that query waits must remove only the collection's temporary.

The PKWARE finalisation requirements and the Resource Kit's local-report
fallback cited above still apply; Round 2 changes neither archive format nor
upload policy. Host evidence and the exact unsandboxed lead commands are in
the Round 2 section of `build/codex/isocollect-report.md`.

Round 2 host verification passed on the final source: the full Setup gate
(69 frame goldens, frozen-clock Esc during blocked sync/media/rename and
symbol uniqueness), the 115-test ISO/privacy/upload/TLS gate (two sandbox
listener skips), all four hardware-report tests, 11,015 localized strings
and schema freshness. ASan/UBSan remained enabled; LeakSanitizer and H1
execution remain with the lead under the explicit sandbox exception.
No ABI or public SDK header changed, and no new code was vendored.

## Round 3

Round 2's caller-side check still preceded `fat_destination()`, including
its `/dev/media` open, `MEDIA_GET_FILESYSTEM` query and close. Pass the
progress/cancellation contract into `publish()` and check it after that
helper returns, then immediately before FAT replacement. In the non-FAT
branch, also check after unsuccessful exclusive opens (before retrying)
and after closing a successful empty reservation (before renaming).
Cancellation removes only that owned empty reservation and the temporary;
existing complete archives retain their names and bytes.

The POSIX specifications for
[rename](https://man7.org/linux/man-pages/man3/rename.3p.html) and
[open](https://man7.org/linux/man-pages/man3/open.3p.html) specify atomic
replacement and exclusive creation, respectively. The
[close specification](https://man7.org/linux/man-pages/man3/close.3p.html)
does not provide an atomic close-and-rename operation. Repository inspection
confirms FAT replacement remains one `FAT_TX_RENAME_REPLACE` transaction in
`src/kernel/proc/posixpath.c:rename_commit()`. Keep the existing commit
boundary at the call to rename: check Cancel after all preparatory blocking
operations, and report the rename's actual result once it starts.

Desktop and Safe mode share this publisher. Rescue's separate publisher
already joins sync/close and media work and drains input before dispatching
its rename; it performs no filesystem query or exclusive claim between
that last check and rename. No Rescue implementation change is required.
PKWARE finalisation and Resource Kit local-report fallback cited above
remain unchanged. Regression evidence and lead rerun commands belong in
the Round 3 section of `build/codex/isocollect-report.md`.

Round 3 host verification passed: the 24-case production cancellation
matrix, the complete 115-test ISO/privacy/upload/TLS gate (two sandbox
listener skips), full Setup including 69 frame goldens and blocked
sync/media/rename cancellation, all four hwreport tests, 11,015 localized
strings and schema freshness. ASan/UBSan remained enabled under the explicit
LeakSanitizer sandbox exception; H1 and guest qualification remain with
the lead. No ABI or public SDK header changed and no code was vendored.
