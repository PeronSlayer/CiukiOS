# fx-t20-w32api: kernel32 time conversion

Research and implementation record, 2026-11-04. Scope: item 5 of
`docs/directives/fx-t23-img20.md` (the supplied directive has 17 lines and no
additional amendments or lead notes).

## Primary sources and implementation decisions

- Microsoft, [TzSpecificLocalTimeToSystemTime](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/nf-timezoneapi-tzspecificlocaltimetosystemtime):
  implement the missing three-pointer BOOL export, including the active time
  zone for a NULL zone pointer. Select the daylight bias for repeated and
  skipped local times, as explicitly documented. This export is documented
  from XP onward, although the surrounding audit targets older applications.
- Microsoft, [SystemTimeToTzSpecificLocalTime](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/nf-timezoneapi-systemtimetotzspecificlocaltime):
  use the transition rules for the converted instant, including southern
  hemisphere seasons and year crossings. Replace the existing unchecked
  helper in `sdk/win32/kernel32/upper.c` with a shared implementation in
  `time.c`; it already exports this direction, but can index outside the month
  table for malformed rules and adds LONG biases before widening.
- Microsoft, [TIME_ZONE_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/ns-timezoneapi-time_zone_information):
  UTC equals local plus bias in minutes. Both transition months zero disable
  DST and ignore StandardBias/DaylightBias. Otherwise validate both records;
  relative dates use weekday/occurrence (5 means last), absolute dates use
  their actual year/day. Each transition is expressed in the local phase
  preceding it. Names do not participate in conversion.
- Microsoft, [FileTimeToLocalFileTime](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-filetimetolocalfiletime)
  and [File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times):
  retain the separate existing current-bias FILETIME conversions. They are
  not substitutes for date-specific SYSTEMTIME conversion.
- Microsoft, [SetTimeZoneInformation](https://learn.microsoft.com/en-us/windows/win32/api/timezoneapi/nf-timezoneapi-settimezoneinformation):
  setting the global zone requires time-zone privilege; no process-local
  pretend-success implementation is appropriate.
- Windows 98 Resource Kit, chapter 31, `wrkc31_5.htm`, TimeZoneInformation
  registry entry (read from the owner's read-only `build/rskt`): settings are
  managed through Date/Time Control Panel. This supports retaining the
  existing system zone service as the authority; it is not an API algorithm
  specification.

Use signed milliseconds internally: every accepted SYSTEMTIME and every sum
of two signed 32-bit biases fits without signed overflow. Validate conversion
results before multiplying into FILETIME ticks. Keep output untouched on
failure and report ERROR_INVALID_PARAMETER (87). No kernel ABI records,
system policy, panic paths or third-party code are added.

### Review P2: preserve active-zone transition times

The lead review `fx-t20-w32api-review-2320.md` identifies that `k32_when`
cannot faithfully represent POSIX transition times outside 00:00–23:59.
The bundled Jerusalem rule is `M3.4.4/26`: in 2026 this is Friday March 27
at 02:00 standard time, not Thursday at 23:59:59.999. Cairo's end rule
`M10.5.4/24` changes at midnight after the last Thursday, including its last
millisecond. [RFC 9636, section 3.3.2](https://www.rfc-editor.org/rfc/rfc9636.html#section-3.3.2)
explicitly permits extended transition hours; appendix B.4 includes the
same Israel rule.

Decision: NULL-zone conversions read the service's original POSIX rule and
evaluate it directly with the existing `tzr_offset`, honoring AUTO_DST.
Evaluate both UTC candidates for the inverse and choose the daylight offset
if either candidate is in daylight time, retaining Microsoft's documented
gap/overlap choice. Do not use `tzr_local_to_utc`'s automatic mode: its gap
policy selects standard time. Preserve milliseconds and the existing UTC
fallback/last-error behavior. Caller-supplied TZI conversion and the public
`GetTimeZoneInformation` snapshot retain their existing representations.
Add explicit NULL-zone regressions for both directions around Jerusalem's
actual start/end and Cairo's midnight boundary.

## Export audit and verification

The loader failure is at lines 1228–1230 of the supplied img20 serial log:
`missing-export:TzSpecificLocalTimeToSystemTime`, kernel32, error 127.
No private application names or payloads are needed for this repair.

Audit inputs are the kernel32 C sources, the research/fixture/acceptance import
censuses used by `scripts/win32/kernel32.py`, and that builder's reused-Wine
decisions. These are source/export checks, not execution claims.

| Export group | Result |
| --- | --- |
| `TzSpecificLocalTimeToSystemTime` | Missing on img20; now implemented, discovered automatically by the facade builder as `_TzSpecificLocalTimeToSystemTime@12`. |
| `SystemTimeToTzSpecificLocalTime` | Already present for reused Wine DLLs; moved to the same validated implementation. One definition, `_SystemTimeToTzSpecificLocalTime@12`. |
| `SystemTimeToFileTime`, `FileTimeToSystemTime`, `CompareFileTime` | Existing implemented exports, present in the research/acceptance census union. Gregorian validation, weekday reconstruction and millisecond preservation are exercised through the new matrix. |
| `DosDateTimeToFileTime`, `FileTimeToDosDateTime` | Existing implemented census exports; local FAT encoding is separate from zone conversion. Existing local-time suite passes. |
| `FileTimeToLocalFileTime`, `LocalFileTimeToFileTime` | Existing implemented census exports; use current system bias as documented. Existing local-time/FAT round trips pass. |
| `GetTimeZoneInformation`, `GetLocalTime`, `GetSystemTime` | Existing implemented census exports; existing local-time suite passes. |
| `GetSystemTimeAsFileTime`, `SetLocalTime`, `SetSystemTime` | Existing implementations; not in that census union. Setters already use the privileged system service, tested by the local-time suite. |
| `SetTimeZoneInformation` | Absent from source exports, census union and reused-Wine decisions. Implementing global mutation requires a separate service/privilege directive; no new returning stub is added. |
| `GetSystemTimeAdjustment`, `SetSystemTimeAdjustment` | Absent from source exports and audited importer sets. Clock-rate adjustment is outside this conversion repair. |
| `GetTimeZoneInformationForYear`, dynamic/Ex APIs | Later dynamic-rule interfaces, absent from audited importer sets; no historical time-zone database or new interfaces are introduced. |

No new ABI records/constants or third-party code were added. The public SDK
adds function declarations; the ABI oracle now checks both signatures and all
SYSTEMTIME/TIME_ZONE_INFORMATION field offsets. The API reference was
regenerated and has no resulting content change (its generator covers native
headers). Both changed translation units compile for the production i686
Windows target with strict warnings, and nm finds both stdcall names once
without duplicate external definitions between those objects.

The final test matrix performs **692,160 checks across 60 bundled zones**, plus
explicit northern/southern transition endpoints, positive/negative/non-hour
DST changes, skipped/repeated times, one-time absolute dates, year crossings,
leap days, aliasing, malformed records, extreme LONG biases, output bounds,
NULL-zone service use and UTC fallback. Every sampled zone/date now runs both
with explicit TZI and NULL. The review regression adds 22 explicit NULL-zone
conversions, including Jerusalem's pre-transition 01:30, both sides of the
actual transition and Cairo's final daylight millisecond. The new regression
failed against the reviewed pre-fix implementation before code was changed
(`build/codex/fx-t20-w32api-p2-baseline.log`). UBSan passes. ASan+UBSan reaches the
same success marker, then LeakSanitizer fails because this sandbox prevents
its ptrace operation; leak detection stays enabled. This is explicitly a
skipped leak qualification, not a fully green sanitizer run.

Against worktree HEAD `bcf02bc1c35aaf782aaa7020cf6462bbee0e850d`, the new
matrix fails to link because the inverse export is absent. Separate forward
regressions return 09:00 instead of 11:00 when DST is disabled but StandardBias
is nonzero, and UBSan catches month index 12 and signed LONG bias overflow.
The repaired matrix covers all three cases successfully. Scratch baseline
source/objects were deleted; the exact commands and diagnostics remain in
`build/codex/fx-t20-w32api-baseline.log`.

The complete `test_kernel32.py` run has 21 tests: 15 pass, 3 skip, 3 fail due
to sandbox restrictions. The failures are the division helper's blocked
i386 process (SIGSYS), and LeakSanitizer failures after the Winsock and
regional-reader success records. Skips are the i386 runtime, final-close
leak qualification and new conversion leak qualification. The existing
local-time and upper-API tests pass. The P2 follow-up reran this complete
suite with the same sandbox failures; full output is in
`build/codex/fx-t20-w32api-p2-host-tests.log`.

The required ABI script compiles its complete m32 oracle successfully; its
m32 runtime probe gets SIGSYS. Its native fallback prints all 3,668 contract
checks passing, then exits 1 on LeakSanitizer's ptrace failure. A separate
UBSan-only native oracle run passes all 3,668 checks with exit 0. Exact
commands and results are in the implementer report.

## Lead integration and next guest evidence

No implementation decision remains for the requested conversion repair.
The missing global-zone setter and clock-adjustment APIs above need separate
scope if an actual importer requires them. The current system TZI snapshot
still clamps out-of-day POSIX transitions via the pre-existing `k32_when`;
NULL-zone conversions now bypass that snapshot and preserve the original
transition exactly. Callers explicitly supplying the snapshot still receive
its representational limits. No dynamic historical rules are introduced.

No QEMU, systemd scope, image build, commit or diary edit was performed.
After integration and the lead's canonical build, the exact existing guest
regression command is:

```sh
nice -n 19 python3 scripts/test/run.py f5-core --profile qemu-t23
```

The runner owns its QEMU overlay and resource caps. It must emit
`probe=w32-kernel32 event=DATA case=<files|memory|threads|profile|teardown>`
with `errors=0`, nonzero `checked`, `first_error=0`, and successful `END`.
These existing cases are regression evidence; they do not directly execute
the new conversion matrix. Before a hardware image, the lead also runs:

```sh
nice -n 19 python3 scripts/test/run.py acc-t23 --profile qemu-t23
```

On the next hardware replay of the refused launch, the serial capture must
no longer contain either
`load check=missing-export:TzSpecificLocalTimeToSystemTime module=kernel32.dll`
or `refuse missing-export ... module=kernel32.dll:TzSpecificLocalTimeToSystemTime`.
It should progress through `[win32] startup ... stage=bound` and
`stage=ready` for that process, unless a separate subsequent dependency is
reported. Record that subsequent error rather than claiming whole-program
compatibility from one newly resolved import. Guest execution, leak checks
on an unrestricted host, the image SHA-256 and hardware evidence remain the
lead's qualification work.
