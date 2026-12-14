# Setup CD source access and answer-file classification

## Round 3: diagnostic media and real admission

Research checked 2026-12-13 after running `date`, for Amendment 1 of
`fx-setupcd`. This section supersedes the earlier uncertainty about the
original access failure; the Round 1/2 results below remain historical.

The lead's diagnostic serial is `build/codex/setupcd-diag/serial-a43f2b242.log`.
Its ISO SHA-256 is
`7fdad4d5393ab0873e9d5688d20200f548b230b10c80ce84bdb7ca4f2f428ca5`.
The matching read-only manifest in the integration checkout reports **420**
boot-image licence files, maximum basename length 49, and a 60,005-byte
`LICENSES/INDEX.TXT`. The prior fixture's eight notices did not cover this
inventory. In `apps/setup/native.c`, `list_dir` returns `-EOVERFLOW` at its
256-entry caller capacity; this error is generated in the application, not
returned by the kernel's directory enumerator. Merely enlarging that array
would leave the separate 384-row licence view truncating the notices.
Size the licence inventory and its selectable rows from the actual source
inventory and index; retain allocation/error handling and all notices.

The D: error originates in `src/kernel/proc/network_native.inc`, `pn_identity`:
a process without a session is rejected with `-EACCES`. `pn_path` applies
that rule to `/mnt/d/...` whenever the network router exists, before it can
fall through to local resolution. `files_bootstrap` installs that router
before Setup starts. The actual admission is `security_init` on PID 1,
`security_process_prepare` on its child and `security_role_prepare` with
`CIUKI_SECURITY_ROLE_SETUP`; the child is a live SYSTEM subject with session
zero. The earlier namespace fixture supplied a subject but omitted the
router. Keep sessionless SYSTEM services on the ordinary local resolver for
drive spellings; UNC/network-relative paths still require a session. Missing or
revoked subjects still fail closed. Local file policy, media generation and read-only checks remain authoritative.

Primary sources rechecked before implementation:

- [El Torito 1.0, sections 2–3](https://www.ardent-tool.com/storage/specscdrom.pdf)
  and [SeaBIOS 1.16.3, `cdemu_read`](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/cdrom.c):
  preserve the separate read-only C: boot-image and D: ISO views.
- [ECMA-119, sections 6.5/9.1](https://www.ecma-international.org/wp-content/uploads/ECMA-119_4th_edition_june_2019.pdf)
  and [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  enumerate the real directory records; the 256-entry application bound is
  not a source-filesystem limit.
- [Microsoft access tokens](https://learn.microsoft.com/en-us/windows/win32/secauthz/access-tokens):
  process identity and logon-session identity are separate token fields.
  The CiukiOS security contract explicitly admits sessionless SYSTEM boot
  services; their local media access does not require an interactive logon.
- [OpenBSD `open(2)`](https://man.openbsd.org/open.2) and
  [newlib system calls](https://sourceware.org/newlib/libc.html#Syscalls):
  preserve failed-open errno; an absent file on readable local media must
  reach local lookup and return `ENOENT`, without manufacturing a session.
- The owner's Windows 98 Resource Kit, read in place at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`, `wrkc04_1.htm` and
  `wrkc10_1.htm`, distinguishes automated Setup from file-system access to
  disks, CD-ROM and network resources. CiukiOS's security contracts govern
  credential enforcement; no NTVDM behavior is used as a DOS-session model.

Host evidence for Round 3: an isolated run using the relevant production
files from `c25b8dfd2` reproduces both `-75` and `-13` through the admitted
child. The updated media suite passes layout 0 and layout 1 with 420
synthetic notices, 903 checks each, a complete application inventory and
`-ENOENT` for the absent answer. It also checks read-only D:, absent/revoked
subjects, UNC refusal and noninheritance of the SETUP role/capability. The
Setup application passes its complete 68-frame golden suite and focused
large-inventory, final-document, changed-source and allocation-failure cases;
its six report-destination goldens are unchanged. Network integration and
the native namespace/security regressions pass. These are host results,
with ASan/UBSan and the explicitly requested sandbox LSan exception;
the lead still runs the rebuilt canonical ISO through `f9-setup-real`.
Exact commands and results are in `build/codex/setupcd-report.md`.

## Round 1: initial evidence

Research checked 2026-12-13 for `fx-setupcd`, against `c25b8dfd2`.

The plan's section 8 searches `D:\SETUP.INF` before the first FAT USB
volume; `SETUPINF.TXT` is a sample, not unattended input. A missing file
keeps interactive mode. A source-media failure cannot select unattended
mode. A present but unreadable answer file stops with `read_error`.

Primary sources checked:

- [El Torito 1.0, sections 2–3](https://www.ardent-tool.com/storage/specscdrom.pdf)
  and [SeaBIOS 1.16.3, `cdemu_read` and `cdrom_boot`](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/cdrom.c):
  boot-image sector translation and the ISO filesystem are distinct views of
  the same optical medium. Keep the existing cdview and ISO driver.
- [ECMA-119, fourth edition, sections 6.5 and 9.1](https://www.ecma-international.org/wp-content/uploads/ECMA-119_4th_edition_june_2019.pdf):
  ISO directory entries identify the files on the source medium; directory
  enumeration is separate from opening and reading a file. Test both.
- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  retain read-only source mounts and the native image's physical directory
  entries. No filesystem layout, mount letters or source permissions change.
- [OpenBSD's primary `open(2)` documentation](https://man.openbsd.org/open.2)
  and [newlib's system-call and reentrancy documentation](https://sourceware.org/newlib/libc.html#Syscalls):
  a failed open returns `-1` and supplies an errno; `ENOENT` can mean a
  missing ancestor. Keep the negative errno, verify the volume root before
  accepting absence, and require a successful stat plus an explicit file access refusal
  (`EACCES` or `EPERM`) to classify an existing unreadable answer file.
  A successful stat does not establish that device data reads can succeed.
- The owner's read-only Windows 98 Resource Kit, chapter 10,
  `wrkc10_1.htm` (filesystem interfaces), `wrkc10_5.htm` (disk management),
  `wrkc10_6.htm` (driver layering), and chapter 4 `wrkc04_1.htm` (automated
  Setup). Files were consulted in place; no book text is redistributed.
  CiukiOS's own section 8 controls its answer search and format.

The supervisor prepares Setup with SYSTEM credentials, no user session,
and `CIUKI_SECURITY_ROLE_SETUP`; the separate setup capability controls disk
mutation. `owner_system_boot` does not attach installed-user policy in Setup
mode. Native `/mnt` and `/dev` paths bypass system-layout substitution, and
`/mnt/d` selects the ISO mount. The new host test uses these production
resolvers, native file descriptions, security predicates, Setup storage
identification, cdview and ISO9660 with both layout 0 and layout 1 source
fixtures. It checks absent input as `-ENOENT`, reads the sample, license
index, manifest, C: licenses and payload, and refuses a D: write.

The confirmed application defect is that the former answer loader treated
most read errors as proof of an unattended file and treated `ENODEV`/`ENXIO`
as absence. The regression fails on the original production sources with an
unreadable CD and a valid USB answer file. The loader now records each
lookup, verifies absence/presence through the private native stat hook,
and preserves source-media failures as `source_read`. Startup never selects
answers over a failed license/catalogue/release check. License/source and
native optical open records preserve errno without file contents; the log
schema and collection filter cover them. The diagnostic license path,
startup comment and QEMU case identifier have explicit reference entries
in the layout inventory; they introduce no placement rule. Directory enumeration now retains
its error instead of returning a successful partial license list.

Other application read callers were audited: the license index and text
viewer propagate read errors; rescue loading caches the error with zero
usable bytes; optional `.own` and sharing identity reads grant no provenance
on failure. Native installed-state discovery falls back to the physical
layout only on `ENOENT`; failure does not alter its occupied-partition
inventory. These do not infer unattended input from a failed read.

The exact errno in the lead's `aa23fd4ec` serial capture is **not present in
that capture**. The accessible installed-checkout ISO identifies itself as
`c18eff9cbd6d3c520cd7670ad729020e760943ad` and has no native-layout marker;
it is not evidence for the reported build. Its native host opens succeed
and the absent answer returns `-2`, as do the current synthetic layout-0
and layout-1 media. No kernel mount/permission change is justified by that
evidence. The new `source_open`, `source` and `answers` records must be
captured on the current canonical ISO before the original access failure
can be declared fixed.

`tests/suites/f9-setup-real.json` is the executable real Setup regression;
`f9-cd-smoke.json` points to it and keeps its historical placeholder definitions.
The sibling uses canonical runner kind `setup-cd-real`: the canonical Setup ISO
on secondary master, a new blank 4 GiB qcow2 ATA disk on primary master,
normal `N` at `SELECT_READY`, no test request and no backing system image.
The runner retains serial and the evaluated screen, requires interactive mode
and successful source records, rejects stopped/placeholder/test records, and
compares the Welcome heading's pixels with the production host-rendered
reference. The heading is matched in the centered 640×480 design rectangle,
including larger modes; a splash, console or other Setup page cannot pass.
The host suite also checks the reference against the actual Setup renderer.

The fixture's logical SHA-256 starts at 4 GiB of zero bytes. After verified
teardown, a complete QEMU extent map of zero ranges proves the same final
logical hash without copying the image. Nonzero ranges trigger a streaming
SHA-256 through the existing read-only FUSE export; a changed disk fails the
case and retains its exact final digest. Serial, ISO hash before/after, limits,
QMP teardown, screen verdict and disk verdict enter result.json. The runner
keeps the existing common lock, caps, loader deadline and artifact budget.
No QEMU result is claimed here; the lead runs the suite.

## Round 2 errno decision table

Research checked 2026-12-13 before implementation against Round 1 (`a43f2b242`).
The [OpenBSD stat specification](https://man.openbsd.org/stat.2) explicitly
allows status queries without read permission on the final file. Its
[open specification](https://man.openbsd.org/open.2) distinguishes failed
opens by errno; [newlib system calls](https://sourceware.org/newlib/libc.html#Syscalls)
carry that errno across the libc boundary. Metadata existence cannot override
a media, resource or unknown error. The [QEMU invocation reference](https://www.qemu.org/docs/master/system/invocation.html)
provides the boot, separate drive/device and read-only options; the
[QEMU image tool reference](https://www.qemu.org/docs/master/tools/qemu-img.html)
provides qcow2 creation and zero extent mapping. Checks happen offline, after
teardown. El Torito, SeaBIOS, ECMA-119, FAT and the owner's Resource Kit
sources above still justify the separate C: boot-image and D: ISO views;
no driver, namespace, credential or kernel access policy changes in Round 2.

Every row below has a host case in `answer_lookup_errors`; every errno in
the final table is exercised separately against both the CD and USB answer
path, with preflight and cached file stat succeeding. This catches the
Round 1 branch that inferred unattended mode from any successful stat.

| Read result / condition | Section 8 decision |
| --- | --- |
| Source preflight fails, even with valid USB input | `source_read`, no unattended flags |
| `0` with valid CD or USB answers | Found; parse and validate (password requirement still applies) |
| `-ENOENT`, root stat succeeds, absent CD and USB | Absent; next candidate, then interactive |
| `-ENOENT`, no USB volume | Interactive |
| `-ENOENT`, root stat fails or stat hook absent | `source_read`, preserve root errno (or `-ENOSYS`) |
| `-EFBIG` or successful read exceeding answer limit | Found; unattended `too_large` |
| `-EACCES`, file stat succeeds | Found; unattended `read_error` |
| `-EPERM`, file stat succeeds | Found; unattended `read_error` |
| `-EACCES` or `-EPERM`, file stat fails or hook absent | `source_read`, preserve read errno |

For all the following, cached successful file stat has no bearing on the
decision. Unknown errors use the same fail-closed classification.

| Negative errno | Section 8 decision |
| --- | --- |
| `-ESRCH` | `source_read`; never unattended |
| `-EINTR` | `source_read`; never unattended |
| `-EIO` | `source_read`; never unattended |
| `-ENXIO` | `source_read`; never unattended |
| `-E2BIG` | `source_read`; never unattended |
| `-ENOEXEC` | `source_read`; never unattended |
| `-EBADF` | `source_read`; never unattended |
| `-ECHILD` | `source_read`; never unattended |
| `-EAGAIN` | `source_read`; never unattended |
| `-ENOMEM` | `source_read`; never unattended |
| `-EFAULT` | `source_read`; never unattended |
| `-EBUSY` | `source_read`; never unattended |
| `-EEXIST` | `source_read`; never unattended |
| `-EXDEV` | `source_read`; never unattended |
| `-ENODEV` | `source_read`; never unattended |
| `-ENOTDIR` | `source_read`; never unattended |
| `-EISDIR` | `source_read`; never unattended |
| `-EINVAL` | `source_read`; never unattended |
| `-ENFILE` | `source_read`; never unattended |
| `-EMFILE` | `source_read`; never unattended |
| `-ENOTTY` | `source_read`; never unattended |
| `-ETXTBSY` | `source_read`; never unattended |
| `-ENOSPC` | `source_read`; never unattended |
| `-ESPIPE` | `source_read`; never unattended |
| `-EROFS` | `source_read`; never unattended |
| `-EPIPE` | `source_read`; never unattended |
| `-EDOM` | `source_read`; never unattended |
| `-ERANGE` | `source_read`; never unattended |
| `-EDEADLK` | `source_read`; never unattended |
| `-ENAMETOOLONG` | `source_read`; never unattended |
| `-ENOSYS` | `source_read`; never unattended |
| `-ENOTEMPTY` | `source_read`; never unattended |
| `-EPROTO` | `source_read`; never unattended |
| `-EOVERFLOW` | `source_read`; never unattended |
| `-EILSEQ` | `source_read`; never unattended |
| `-ESTALE` | `source_read`; never unattended |
| `-ENOTSOCK` | `source_read`; never unattended |
| `-EDESTADDRREQ` | `source_read`; never unattended |
| `-EPROTOTYPE` | `source_read`; never unattended |
| `-ENOPROTOOPT` | `source_read`; never unattended |
| `-EPROTONOSUPPORT` | `source_read`; never unattended |
| `-ESOCKTNOSUPPORT` | `source_read`; never unattended |
| `-EAFNOSUPPORT` | `source_read`; never unattended |
| `-EADDRINUSE` | `source_read`; never unattended |
| `-EADDRNOTAVAIL` | `source_read`; never unattended |
| `-ENETDOWN` | `source_read`; never unattended |
| `-ENETUNREACH` | `source_read`; never unattended |
| `-ECONNABORTED` | `source_read`; never unattended |
| `-ECONNRESET` | `source_read`; never unattended |
| `-ENOBUFS` | `source_read`; never unattended |
| `-EISCONN` | `source_read`; never unattended |
| `-ENOTCONN` | `source_read`; never unattended |
| `-ECONNREFUSED` | `source_read`; never unattended |
| `-EHOSTUNREACH` | `source_read`; never unattended |
| `-EALREADY` | `source_read`; never unattended |
| `-EINPROGRESS` | `source_read`; never unattended |
| `-EMSGSIZE` | `source_read`; never unattended |
| `-EOPNOTSUPP` | `source_read`; never unattended |
| `-ETIMEDOUT` | `source_read`; never unattended |
| `-ECANCELED` | `source_read`; never unattended |
| `-ENOMEDIUM` (host; not a current native ABI constant) | `source_read`; never unattended |
| Unknown `-4095` | `source_read`; never unattended |

`EWOULDBLOCK` aliases `EAGAIN`, and `ENOTSUP` aliases `EOPNOTSUPP`;
they have the same classifications. Only `read_file` results `0`, `EFBIG`
and proven `EACCES`/`EPERM` can select an answer file. The native adapter
retries interrupted reads; an interrupted open remains a source failure.

Source diagnostics preserve the native open errno before logging or cleanup.
Catalogue streaming captures `ferror`/errno before `fclose`; invalid manifest
content is `-EINVAL`, missing callbacks are `-ENOSYS`. Inventory records the
catalogue and release results before reducing them to readiness flags.
C: licence enumeration, D: index lookup, C:/D: licence text reads, catalogue
and C: release reads all name their volume and DOS path in `[setup] source`;
`source_open` additionally shows each actual native C:/D: open/fopen path.
The tester-log fixture includes `source_open`, retaining the errno while the
existing privacy filter scrubs its path. No file contents are logged.

The Round 2 report and exact host results are in
`build/codex/setupcd-r2-report.md` (also `build/codex/setupcd-report.md`).
The failing canonical image's original access cause still requires the
lead's Amendment 1 serial evidence. There was no Amendment 1 in the directive
at this implementation's start. No claim is made that host source fixtures
reproduce a real Setup process's credentials or the failing original ISO.
