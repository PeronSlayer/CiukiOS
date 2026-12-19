# fx-secfix: sec-users failures on image a2a28c938ca2fdfd

The QEMU suite `sec-users` on image a2a28c938ca2fdfd (base 6ee6fa421) failed
three ways: su-01's administrator `raw-disk` check gave ESPIPE; the Control
Panel password change of the administrator for itself gave EDOM in su-04, su-09,
su-11, su-12, su-13, su-14 and su-r2-gate; su-03 timed out waiting for
`[logon] authentication refused action=2 status=-13`. Each cause was reproduced
by a host test that fails on the base and passes after the change.

## Sources

- Microsoft, [CreateFile: Physical Disks and Volumes](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea#physical-disks-and-volumes):
  direct disk opens need administrative privilege; metadata queries differ from
  data access (also cited by `fx-rawdisk.md`).
- Microsoft, [How Basic Disks and Volumes Work](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc739412(v=ws.10))
  and [Disk Concepts and Troubleshooting](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc977219(v=technet.10)):
  the partition table at 0x1BE has four 16-byte entries; System ID at +4,
  Relative Sectors (start) at +8, Total Sectors at +12; signature 0x55AA at
  0x1FE; System ID 05h and 0Fh are extended partitions.
- The Open Group, [POSIX pread/read](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pread.html):
  pread reads at a given position without changing the file offset.
- Microsoft, [Audit account logon events, 529 and 531](https://learn.microsoft.com/en-gb/previous-versions/windows/it-pro/windows-server-2003/cc787567(v=ws.10)):
  a logon refused for an unknown name or bad password and one refused for a
  disabled account are both audited.
- Microsoft, [5-Minute Security Advisor: passwords](https://learn.microsoft.com/en-us/previous-versions/cc722655(v=technet.10)),
  and the Windows 98 Resource Kit, chapter 9 (`wrkc09_4.htm`, Change Windows
  Password): changing an existing password asks for the old one. CiukiOS User
  Accounts follows the Windows 2000/XP model; fx-accounts2 asks for the current
  password only when the account has one.
- Design: `docs/design/user-security-kernel.md` K-Q4 (row `/dev/ataN raw pread`);
  `docs/validation/fx-rawdisk.md` (header amendment by fx-diskmgmt, 2e6977348);
  `docs/design/disk-maintenance.md` ("Raw system-volume data remain
  inaccessible through the disk node"); `docs/design/user-security-contract.md`
  3.2 and 4.1 step 2; `docs/design/test-architecture.md` (LOGON records the
  cases assert on).

## su-01: administrator raw-disk check gave ESPIPE (test stale)

`sectest` (sec-user-06, 29776972e) opened `/dev/ata0` and called `read()`. When
it was written, the open itself was refused for every user. Since fx-diskmgmt
(2e6977348) an administrator's open succeeds, so Disk Management and Terminal
FDISK can read MBR/EBR tables through `sdk/libdisk/native.c`. A disk node takes
positioned I/O only: `disk_byte_io` (`src/kernel/proc/syscalls_file.c`) returns
ESPIPE for `read()` before any authority check, as `fx-rawdisk.md` records. The
check therefore measured a usage error, not the access rule.

The product follows the design:
- Standard and Guest get EACCES at open (`storage_disk_open_locked`).
- An administrator's `pread` of any sector of the managed system disk other
  than a live MBR/EBR table gets EPERM (`storage_disk_io` metadata path,
  `editor_table_io` in `partition_editor.inc`).
- No data sector is returned.

The suite's assertion accepts `-(?:1|13|30)`.

Change: `st_raw_disk_probe` (`apps/systools/sectest_model.c`):
1. Opens the node read-only and `pread`s LBA 0.
2. Takes the first primary entry that is not empty, extended (05h/0Fh/85h) or
   GPT-protective (EEh).
3. `pread`s that partition's first sector and reports the result.

The data read is refused (-1, pass) for an administrator, and the open is
refused (-13) for Standard and Guest. A returned data sector is a failure, and
its buffer is wiped.

Tests:
- `sectest_test raw` (fake disk, in `test_runner_contract.py`
  SectestModel.test_raw_disk_probe_meets_the_per_request_authority).
- H05 `sectest raw-disk` (`devices_test.c`). Through the kernel syscall boundary
  and the production disk lease it shows the old `read()` gives -ESPIPE with no
  device read, which reproduces the image. It also shows the probe gives EPERM
  for the administrator after one table read, and EACCES for Standard and Guest
  with no device read.

## su-04/09/11/12/13/14/r2: Control Panel password gave EDOM (test stale)

fx-accounts2 (474aee39b) shows the Current password box only when the account
has a password (`accounts_open_task`, `apps/control/accounts.inc`). The ready
image's CiukiUser has none. The suite still pressed Tab after the new password,
past the removed box, and typed the confirmation into the next control. The two
passwords differed, so `cpa_execute` returned EDOM (`accounts_client.c`). acc-t23
acc-accounts was updated for this by 1a5255d49; sec-users never was. The same
replay found two more steps that were stale since fx-accountsui (14b88b7d1, as in
acc-t23):

- su-04 `guest-select`: the list opens on the signed-in account, so Down selected
  Bob (uid 1001), not Guest. The steps after it changed Bob's password. Up selects
  Guest.
- su-04 `guest-on`: Turn on lives in Properties (Alt+I, then Alt+O).
- su-12 `admin-pw`: four Tabs from the list now land on Remove Password
  (fx-accounts2), whose form has no password boxes, so the typed Enter cancelled
  it. The step now uses the Set Password mnemonic, Alt+P.

Test: `test_control_panel_accounts.py`
`test_sec_users_control_panel_keys` replays every sec-users User Accounts block.
Each key is converted by the runner's own `acceptance.chord`/`text_chords` and
`dos_keys.SET1`, and reaches the production Control Panel as the desktop's
DESK_KEY messages (`desk_queue`, `du_window_turn`). The test then matches the
suite's own wait patterns, in order, against the page's and ACCOUNT's records.
With the base suite, all seven cases fail at `cp1-pw-done` with
`[control] accounts action=password result=-33`.
`test_stale_sec_users_keys_reproduce_the_image_failure` keeps that reproduction.
If a sec-users case opens User Accounts without a replay entry, the test fails.

## su-03: no refusal record for unknown or disabled names (product gap)

ACCOUNT refuses an unknown or disabled name at the challenge (contract 4.1 step 2:
generic EACCES, no attempt). LOGON relayed the error to LOGON_UI, which showed
`status=incorrect`, but wrote no record. Only an outcome, such as a wrong password,
was recorded (`coordinator.c`, sec-user-06). Windows audits both cases (events 529
and 531), and test-architecture.md lists the record among those every case relies
on.

Change: `lgn_auth_reply` writes `[logon] authentication refused action=%u status=%d`
for a refused interactive challenge. The record holds BEGIN_AUTH's action, which is
kept on the link (`auth_action`) because the relayed body is wiped once sent, and
the status, never the name.

Test: H10 `ready` (`logon_service_test.c`) counts the records by status for:
- Guest (by name and by uid 501), CiukiAdministrator and an unknown name (EACCES);
- a throttled attempt (EAGAIN, -11);
- a wrong password (EACCES).

It fails on base (`logon_service_test.c:854`) and passes after.

## Decisions for the lead

1. The directive's rule ("a raw disk is never readable … administrator included")
   is stricter than the documented fx-diskmgmt design. Administrators read MBR/EBR
   table sectors of the system disk in their session (Disk Management, Terminal
   FDISK); data sectors stay refused with EPERM. Refusing the administrator's open
   again would remove those tools from the session, which needs the owner's
   decision. Nothing was changed in the kernel.
2. Contract 3.2 (dummy bounded verification for unknown or disabled users)
   conflicts with 4.1 step 2 (EACCES at the challenge, no attempt). The code
   follows 4.1, so an unknown or disabled name is refused without the key
   derivation and the one-second delay of a wrong password. Unchanged.
3. A challenge refused because of the retry delay now also writes its record
   (status=-11). su-03's `no-other-refusal-status` would report it if two
   attempts came less than a second apart; before, that attempt was invisible.

## Observations (unchanged)

- Remove Password is enabled for an account that has no password set at all
  (CiukiAdministrator and Guest on the ready image): `CPA_BLANK` mirrors
  `acct_blank()`, which needs `ACCT_PASSWORD_SET`.
- The probe uses `/dev/ata0`, the system disk slot of the canonical image. A
  system disk on another slot makes the check `verdict=skip reason=absent`.
