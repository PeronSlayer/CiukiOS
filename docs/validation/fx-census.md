# fx-census: security policy census completed (2026-11-09)

Directive: the lead's fx-census instruction of 2026-11-09 (complete the H13
policy census of `tests/host/security/policy_census.py` after it was wired
into `scripts/test/host_fs_tests.sh`, group `policy-coverage`).

## What was stale

`test_policy_coverage` derives every published selector from the sources and
requires one policy class and one covering test per selector. While it ran in
no suite, lanes added 16 selectors without a mapping:

- call 99: `CIUKI_RECOVERY_UPDATE` (fx-ota);
- call-99 SETTING ids: `DOS_CONFIG`, `DOS_AUTOEXEC`, `DOS_BOOT` (physical
  CiukiDOS boot inputs), `TRIAL` (fx-ota);
- device commands: `AUDIO_CAPTURE_SELECT`, `AUDIO_PLAYBACK_SELECT`,
  `AUDIO_MIDI_SELECT`, `DISPLAY_GET_CAPTURE`, `INPUT_FORCE_CONTROL`,
  `MEDIA_CANCEL_FORMAT`, `MEDIA_GET_FORMAT_STATUS`, `MEDIA_GET_PAGER`,
  `NET_GET_COUNTERS`, `NET_PROVIDER_ADMIN`, `NET_PROVIDER_CONTROL`.

The adversarial H13 native harness also failed: its "unknown call-99
service" probe used op 13, which `CIUKI_RECOVERY_UPDATE` now serves.

## Authority each selector enforces (read from the kernel)

| Selector | Enforcement point | Class |
| --- | --- | --- |
| `CIUKI_RECOVERY_UPDATE` | `syscalls_sysvc.c` `update_job`: `sysvc_admin` before any action (STATUS too); STAGE opens the package as the caller (`file_image_open_as`) | administrator or SYSTEM |
| SETTING `DOS_CONFIG`/`DOS_AUTOEXEC`/`DOS_BOOT`/`TRIAL` | `system_setting` and `sysvc_setting_set`: `sysvc_admin` before the text is copied; targets are SEALED (`/System/DOS/*`, `DOSBOOT.CFG`) or the trial file | administrator or SYSTEM |
| `AUDIO_CAPTURE_SELECT` | `audio_dev.c`: live process, capture op needs an `O_RDONLY` description, refused while a capture is reserved; state is the description's | own description |
| `AUDIO_PLAYBACK_SELECT`, `AUDIO_MIDI_SELECT` | `audio_dev.c`: the description's own stream, `EBUSY` once configured or playing MIDI | own stream |
| `DISPLAY_GET_CAPTURE` | `syscalls_file.c`: `security_sshd_lineage` (live SYSTEM hops up to the SSHD role) before the snapshot | SSH service lineage |
| `INPUT_FORCE_CONTROL` | `grants.c` `grant_input_devctl`: input grant (`grant_check`, `DESKTOP_INPUT`), live process, re-checked after the copy | session input owner |
| `MEDIA_CANCEL_FORMAT` | `media_dev.c`: `security_storage_admin`, then `security_storage_broker` for the drive | administrator; system volume through the SYSTEM broker |
| `MEDIA_GET_FORMAT_STATUS`, `MEDIA_GET_PAGER` | `media_dev.c`: copied progress / pager counters, no disk I/O | anyone (media fd) |
| `NET_GET_COUNTERS` | `net_dev.c`: copied interface statistics | anyone (net fd) |
| `NET_PROVIDER_CONTROL` | `network_runtime.c` `network_mapping_control`: router identity of the caller's logon session | own logon session |
| `NET_PROVIDER_ADMIN` | `network_admin_control`: live subject; SET requires SYSTEM or Administrators (544); PASSWORD uses the caller's own network identity | GET live subject, SET administrator |

Comparison with the Windows model the contracts cite
(`docs/design/user-security-contract.md`, `user-security-kernel.md`):

- Machine configuration and system file replacement are administrator or
  LocalSystem operations (the update design's `MoveFileEx`
  `MOVEFILE_DELAY_UNTIL_REBOOT` row:
  <https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa>);
  the DOS boot inputs and trial settings follow the existing SETTING rule.
- Force feedback needs exclusive access to the device
  (DirectInput cooperative levels,
  <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417921(v=vs.85)>,
  <https://learn.microsoft.com/en-us/previous-versions/ee418821(v=vs.85)>):
  the session input grant is CiukiOS's exclusive foreground owner.
- Network drive mappings live in the caller's logon session
  (<https://learn.microsoft.com/en-us/windows/desktop/api/winnetwk/nf-winnetwk-wnetaddconnection3a>,
  KB Q180362 <https://techshelps.github.io/MSDN/KB/Source/win32sdk/q180362.htm>).
- Interface statistics are a public query
  (<https://learn.microsoft.com/en-us/windows/win32/api/Netioapi/nf-netioapi-getifentry2ex>).

No selector enforces less than its contract requires: no configuration
change is open to Standard users or Guest, no device-administration
operation to every process. `NET_PROVIDER_ADMIN` SET keeps a local copy of
the administrator rule (SYSTEM uid or group 544) instead of `sysvc_admin`;
it is equivalent because `credential_template` refuses uid 0 for every
session credential, so no change was made.

## Defect found and fixed: stale "unknown selector" probes

The H13 harness proves that the dispatchers' default branches deny by
probing numbers it assumes are unassigned. Four probes had been assigned
by later lanes, so they reached served handlers and passed only through
those handlers' own validation (or, for op 13, failed the run):

| Probe | Assigned to |
| --- | --- |
| call 99 op 13 | `CIUKI_RECOVERY_UPDATE` (fx-ota) |
| call 101 op 15 | `CIUKI_SECURITY_SERVICE_LISTEN` (fx-acceptwake) |
| SETTING 9 | `CIUKI_SYSTEM_SETTING_DOS_BOOT` |
| SETTING 6 | `CIUKI_SYSTEM_SETTING_IPX_FRAME` (f6-27) |

The fix covers the class: `policy_census.check_unknown_probes` (run by
`check_defaults`) derives the served numbers of each probed dispatcher
(native syscalls without the reserved slots, call 101, call 99, SETTING ids,
JOB ids, device commands) and reports any literal probe in
`system_services_test.c` that is served. The probes now use unassigned
numbers (call 101 {0, 17, 64, 255, 0xffffffff}: 16 is left out because the
fx-ota-ssh lane assigns it to `SPAWN_REMOTE`; call 99 {14, 64, ...};
SETTING 64, 65, 99). `test_unknown_probes_stay_unassigned` feeds the
checker a stale probe set and requires every collision to be reported; on
the previous `system_services_test.c` the checker reports the four
collisions above.

## Tests added

- `system_services_test.c` `test_settings`: DOS_CONFIG, DOS_AUTOEXEC,
  DOS_BOOT and TRIAL refused (EPERM) to a Standard user, another Standard
  user, Guest and a no-session subject, with no file created.
- `system_services_test.c` `test_census_refusals`: every UPDATE action
  (and an unknown one) refused to the same four subjects with the record
  untouched; the administrator reaches the update agent; DISPLAY_GET_CAPTURE
  refused (EPERM) to Standard users, Guest, an administrator, the interim
  session and a SYSTEM process outside the SSH lineage, malformed size
  EINVAL, the SSHD-role SYSTEM process reaches the capture service.
- `input_devices_test.c`: INPUT_FORCE_CONTROL reaches the device only for
  the live input owner; the display grant (EBADF), a copied descriptor in
  another process (EACCES), a dead subject (EACCES) and a short record
  (EINVAL) never reach it.
- `audio_test.c` `test_stream_syscalls`: CAPTURE_SELECT on a playback
  descriptor EACCES, PLAYBACK_SELECT on a capture-only descriptor EACCES,
  both on the mixer descriptor ENOTTY, a malformed record EINVAL, a
  configured stream EBUSY.

## Stale expectation in test_owner_policy (same class)

`test_owner_policy` failed on the base tree too: fx-ota added the SEALED
rules `/System/Update` and `/System/Rollback` and raised `POLICY_RULES` to 48,
but `owner_policy_test.c` still listed the old rule table and
`owner_names_test.c` still required at most 32 rules. The expectation table
now includes both rules (everyone reads, SYSTEM writes) and the bound is
`POLICY_RULES`. The kernel rule table was not changed.

## Overlap

The fx-ota-ssh lane maps `DISPLAY_GET_CAPTURE` (and `SPAWN_REMOTE`) in its
own branch and edits the same `unknown_101` line; the lead keeps one
`DISPLAY_GET_CAPTURE` entry at merge. After the merge the probe checker
rejects any `unknown_101` list that still contains 15 or 16.
