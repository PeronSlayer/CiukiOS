# fx-ota SSH lane: validation record

- **Directive:** `docs/directives/fx-ota.md` item 3 and the SSH parts of
  "Autonomous operation". Design and sources: `docs/design/ciukios-update.md`
  sections 11-13.
- **Worktree:** `wt/fx-ota-ssh` (from `wt/beta-img32`).
- **Status:** host-tested; the QEMU end-to-end check (below) is the lead's.

## Sources and decisions

See `docs/design/ciukios-update.md` 11.1 (table of sources: Dropbear 2026.94
release and sources, TinySSH, OpenSSH sftp-server, RFC 4253/4252/4254, RFC
1918, the CiukiOS process, libc, socket, console, account and power code)
and 11.2 (decisions D1-D9).

## Review fixes (lead review of 2075c3116, 2026-11-09)

| Item | Fix | Regression (fails on 2075c3116) |
| --- | --- | --- |
| 1 standard accounts read SECRET data as SYSTEM | only enabled, non-guest administrators authenticate (`ciuki_auth.c`); shell exits otherwise; `--standard-account` removed | `test_sshd.py` `test_administrators_only` |
| 2 SSH administrator = SYSTEM | `shell/paths.c` classification: SECRET/SEALED refused, writes under `/Documents`/profiles only (scp `-t/-f`, screenshot, `type`, `dir`); `ciuki-stop` refuses SYSTEM non-descendants; D2 amended | `port_test.c` `test_paths` (compiles `paths.c`) |
| 3 no session limit | `MAX_CHANNELS 2`, `MAX_UNAUTH_CLIENTS 2`, listener cap `CIUKI_SSH_SESSIONS_MAX 4` via `ciuki_proc_list` | `test_local_options`, patch checks |
| 4 any interface | `ciuki_guard.c`: local address must be an Ethernet NIC address (CONFIG list, link up) and the peer in its subnet | patch check `ciuki_ssh_connection_allowed` |
| 5 host key not crash-safe | generated at service start into `.new`, fsync, rename, folder fsync, `.bad` for an unreadable key; `O_NOFOLLOW` verified unsupported by `file_open_flags` (kept 0) | patch checks (`ciuki_hostkey_prepare`, `fsync(fd)`) |
| 6 low items | uid-keyed key folders; relay drain bounded (2 s) and non-blocking writes; log sanitising (`ciuki_text.c`); `type` refuses binaries and copies bytes; setup refuses non-ed25519 keys, comment fixed; banded kernel capture (`fbdev_capture_rows`, 64 KiB bands); procedure no longer copies images | `test_sanitize`, `test_refuses_rsa_and_non_admin_uid`, kernel banding checks |

## Second re-review (of 858dba02b, 2026-11-09) and the tool move

| Item | Fix | Regression (fails on 858dba02b) |
| --- | --- | --- |
| 1 op 16 trusted sshd's account lookup | `security_remote_account` (security.c): template, then the kernel's own `owner_system_account` (fs/owner_system.c) reads `/System/Security/accounts.db` (the ACCOUNT store AUTH/LOOKUP answer from; CIUKISEC v2 layout and self digest as `ev_current`; no generation older than the committed OWNER evidence; EBUSY during an OWNER transaction) and requires the uid to exist, be enabled and have the Administrator type | `system_owner_test.c` (production ACCOUNT store: 1000 enabled admin, 500 disabled admin, 501 Guest, 1001 standard, unknown, busy, rolled back); `credentials_test.c` (1001 standard, 500 and 1004 disabled admins, 1777 unknown, 1006 Guest type: each EACCES with its audit line, nothing opened) |
| 2 refusals not all audited | `security_syscall` wraps the dispatcher: every refused op-16 call writes `[security] remote session refused: uid=… by pid=… error=…: <reason>` (lineage, record, template, account, spawn steps, the admin-descendant EPERM, early argument errors) | `credentials_test.c` (admin child EPERM line, `spawn.size=31`, missing credential address) |
| 3 sessionless admin and the interim hold folder | a sessionless subject has no USER scope (EINVAL, unchanged); the SYSTEM-written hold folder is reserved to the first-boot bootstrap session (`security_session_bootstrap`) | `system_services_test.c` (non-bootstrap profile-less admin session EACCES and no file; sessionless admin EINVAL) |
| 4 sshd could close ends it no longer owned | kernel hands the pipe ends over only after the image is loaded; `ciuki_spawn.c` closes none of the child ends after a success and, after a failure, only those still open at their number (`F_GETFD`; single-threaded service) | `test_sshd.py` `test_failed_spawn_keeps_only_owned_ends` |
| 5 no network in remote sessions | documented (design 13.2b) and in the shell's help text; unchanged for the beta | `test_tools_live_in_windows_command` (help text) |
| Tool move (lead decision) | scp and ciuki-shell in `/WINDOWS/COMMAND` (the image's spelling); the shell looks in `/WINDOWS/COMMAND` then `/Programs` (ciuki-update included); `ciuki-run --list` lists both; the Start menu inventory test scans the SSH builder too | `test_sshd.py` `test_tools_live_in_windows_command`; `test_ciuknote` menu-row test unchanged |

QEMU records for the lead, in addition to the list below: a login of a
disabled or standard account whose key was installed by hand gives
`[sshd] Login attempt for nonexistent user` (service) and, if forced past the
service, `[security] remote session refused: uid=<uid> … error=-13: account
disabled` / `not an administrator account`; a normal login gives
`[security] remote session: uid=500 program=/WINDOWS/COMMAND/ciuki-shell …`;
`ssh … 'ciuki-update status'` finds `/WINDOWS/COMMAND/ciuki-update`; the
Start menu's Programs submenu has no scp, ciuki-shell or ciuki-update row.

## Second review (independent re-review of 853cc0aec, 2026-11-09)

### Sources

- Dropbear 2026.94 `src/svr-auth.c` `svr_switch_user()` (pinned archive,
  `build/downloads/dropbear/`): upstream switches the session child to the
  authenticated uid (`setgid`, `initgroups`, `setuid`) before the shell runs;
  `src/scp.c` sink refuses only `/`, `.` and `..` in a C/D record name.
  <https://github.com/mkj/dropbear/blob/master/src/svr-auth.c>,
  <https://github.com/mkj/dropbear/blob/master/src/scp.c>.
- OpenSSH portable `session.c` `do_setusercontext()`/`permanently_set_uid()`:
  the same rule. <https://github.com/openssh/openssh-portable/blob/master/session.c>.
- Windows service model: a LocalSystem service starts the client's program
  with the client's token (`CreateProcessAsUserW`),
  <https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessasuserw>.
- CiukiOS: `docs/design/user-security-kernel.md` K5 (one console session) and
  the SESSION_CREATE / SPAWN_CREDENTIAL rows; `src/kernel/proc/security.c`
  (`credential_template`, `session_reserve`, `security_session_attach`),
  `src/kernel/proc/spawn.c` (`proc_spawn_credential`,
  `credential_environment`), `src/kernel/fs/security_policy.c`
  (`policy_init` defaults, `hive_backing`, `boot_input`, profile
  `Settings/Registry|Restart`, `policy_child` matching the resolved long
  name of an 8.3 alias), `src/kernel/fs/sysvc.c` (`sysvc_admin`, the MACHINE
  log LIST/READ), the update lane's `syscalls_sysvc.c` `update_job`
  (`sysvc_admin`, package read as the caller, needs a cwd).

### Decisions and fixes

| Item | Fix | Regression (fails on 853cc0aec) |
| --- | --- | --- |
| A banded capture overran its band at 16 bpp | band sized for the XRGB8888 output (`65536/(width*4)` rows, `band_bytes` passed to `fbdev_capture_rows`); 8 bpp and other modes ENODEV before any pin/allocation | `tests/host/display_capture_system_test.c` (`test_presenter_display.py` `test_ssh_capture_bands`): exact heap blocks for every band and the user buffer under ASan, 1024x768x16, 1000x37x16, 2048x20x16, 32 bpp, 8 bpp refused. On 853cc0aec: `heap-buffer-overflow ... display_present.c:640 in display_capture_system` |
| B the allow-list was the boundary | the session child runs under the authenticated administrator's own credential: `CIUKI_SECURITY_SPAWN_REMOTE` (16), `proc_spawn_remote` modelled on `proc_spawn_credential` (design 11.2 D2 second amendment); sshd keeps SYSTEM for the listener, sessions and host key; shell refuses to run as anything but a sessionless administrator | `credentials_test.c` `test_security_remote_spawn` (role only, template table, pipe handoff, env, audit line, admin child EPERM; op 16 did not exist), `test_sshd.py` `test_session_runs_as_the_administrator` |
| B SCP upper case | case-insensitive dispatch; every scp spelling (`SCP`, `ciuki-run scp`) goes through `cmd_scp`; kernel: SEALED/SECRET whatever the case | `port_test.c` `test_review_b` (`shell_name_equal`), `file_enforcement_test.c` `/system/vmm.elf` |
| B `scp -r -f /System` | `-r` only under `/Documents` and the profiles; kernel: SECRET folders refuse the walk | `test_review_b`, `file_enforcement` `/System/Security` O_DIRECTORY EACCES |
| B backslash record name | patch `0002-ciukios-scp-names.patch`: `ciuki_scp_name_allowed` in scp's sink (no `\`, `:`, control byte); no `\`/`:`/`..` in shell arguments; kernel: native path EINVAL, drive path `C:\Documents\..\System\VMM.ELF` access denied | `test_review_b`, `file_enforcement` (native -22, Win32 error 5) |
| B USER.CRG write | kernel SECRET (`hive_backing`) for the administrator token; shell lists the hive slots, profile `Settings/Registry|Restart`, boot inputs, `accel*.cfg`, 8.3 aliases | `file_enforcement` `/Windows/USER.CRG`, `/WINDOWS/user.crg`, profile `USER.CRG`, `Settings/Registry`, `PERFOR~1.CFG`; `test_review_b` |
| B /Programs program writing /System/Logs | kernel SECRET for the administrator token (it ran as SYSTEM) | `file_enforcement` `/System/Logs/BOOT.LOG` O_APPEND and `EVIL.LOG` O_CREAT EACCES, SYSTEM contrast allowed |
| B ciuki-logs | reads through call 99 `CIUKI_RECOVERY_LOG` MACHINE LIST/READ (administrator-checked, read-only); shell/scp audit lines go to the kernel log only | `test_session_runs_as_the_administrator` |
| B ciuki-status / ciuki-update | unchanged: every status source is administrator-readable; `ciuki-update` uses the update lane's administrator-checked call with the shell's `/Documents` cwd | static (design D2) |
| B low items | C1 bytes 0x80-0x9f sanitised; `groups == 3u`; `ciuki-stop` refuses when the credential query fails | `test_sanitize`, `test_administrators_only`, static `run.c` check |

`POLICY_RULES` is not touched: no default rule was added (the hive slots, boot
inputs and profile rules are name rules outside the trie).

## Host evidence (second review, 2026-11-09)

| Suite | Result |
| --- | --- |
| `tests/host/test_sshd.py` (port_test incl. `test_review_b`) | 13 tests OK |
| `tests/host/security/test_credentials.py` | 3 tests OK, H01 checks=49671, zero leaks; `fx-ota ssh H01 remote session … PASS` |
| `tests/host/security/test_file_enforcement.py` | 2 tests OK, H04 checks=101850; `fx-ota ssh H04 remote administrator token … PASS` |
| `tests/host/security/test_owner_policy.py` | 3 tests OK (H02 checks=1080816) |
| `tests/host/security/test_runner_contract.py` (security contract) | 22 tests OK |
| `tests/host/security/test_system_services.py` | OK (H16 checks=3068) |
| `tests/host/security/test_devices.py` | 8 tests OK (H05 checks=1317) |
| `tests/host/security/test_policy_coverage.py` | 8 of 9 OK; `test_every_selector_has_one_mapping` fails only on 13 selectors unmapped on the base already (DOS_AUTOEXEC/BOOT/CONFIG, AUDIO_*_SELECT, INPUT_FORCE_CONTROL, MEDIA_CANCEL_FORMAT/GET_FORMAT_STATUS/GET_PAGER, NET_GET_COUNTERS, NET_PROVIDER_ADMIN/CONTROL; same list on 853cc0aec, checked on a `git archive` of HEAD); this lane's SPAWN_REMOTE and DISPLAY_GET_CAPTURE are now mapped and the call-101 range check passes |
| `tests/host/test_presenter_display.py` (incl. `test_ssh_capture_bands`) | 8 tests OK |
| `tests/host/test_boot_modes.py` (fbdev_test.c) + `fbdev_fixture_size_test.py` | 19 tests OK; PASS |
| `tests/host/test_lock_levels.py` | 4 tests OK |
| `scripts/test/host_abi_tests.sh` | PASS, 4016 contract checks; 107 devctl commands distinct |
| kernel flags compile (`spawn.c`, `security.c`, `display_present.c`, `syscalls_file.c`, `power.c`) | OK (-Werror, 4 KiB frame limit) |
| `apps/sshd/build_sshd.py -j 4` (SDK, -Werror on port/shell) | sshd, scp, ciuki-shell linked and SDK-checked |

## Host evidence (first review)

| Check | Command | Result |
| --- | --- | --- |
| Port layer unit tests: line discipline, argument splitting, RFC 1918 rule, scp fnmatch, trial.cfg `ssh=1` parser; pinned archive + patch dry-run on pristine sources; kernel hooks present; provisioning script writes keys/trial.cfg from public keys only and refuses a private key | `nice -n 19 python3 -B -m unittest tests/host/test_sshd.py` | 10 tests OK |
| ABI layout rows for `CIUKI_SECURITY_ROLE_SSHD`, `DISPLAY_GET_CAPTURE`, `struct ciuki_display_capture` and devctl uniqueness | `nice -n 19 bash scripts/test/host_abi_tests.sh` | PASS (4015 checks; 107 devctl commands distinct) |
| Modified kernel sources compile with the kernel flags (`-fsyntax-only`) | clang with `scripts/build_kernel.py` CFLAGS | OK: `system_settings.c`, `display_present.c`, `syscalls_file.c`, `security.c`, `supervisor.c`, `power.c` |
| The three ELFs build and pass the SDK checker | `nice -n 19 python3 apps/sshd/build_sshd.py -j 4` | sshd 1 760 816 B, scp 752 796 B, ciuki-shell 691 296 B; no undefined symbols, x87 only |
| Security suites that compile `security.c`/`power.c` with the role table change | `tests/host/security` `test_credentials.py`, `test_devices.py`, `power_runtime_test`, `tests/host/desktop/test_pwst.py` | see `build/codex/fx-ota-ssh.md` (run detached, log `build/host/sshd-lane/security-suites.log`) |

The regression test that fails on the old tree: `tests/host/test_sshd.py`
(`PortLayer.test_port_unit_tests` needs `system_ssh_parse` in
`ciuki/system_settings.h`; `KernelHooks` checks the role table, the
supervisor hook, the power route and the capture devctl).

## QEMU checks for the second review (the lead)

On the integrated image, with the trial keys installed (steps 2-4 below):

1. Session start: the serial capture has `[security] remote session:
   uid=500 program=/WINDOWS/COMMAND/ciuki-shell pid=<n> by pid=<sshd session pid>`
   for each `ssh` login and command, and no `remote session refused` line.
   `ssh … whoami` answers; `ssh … 'ciuki-run --list'` works.
2. `scp -P 2222 x CiukiAdministrator@127.0.0.1:/System/VMM.ELF` and
   `ssh … 'SCP -t /System'` are refused by the shell (`scp: refused: …`);
   with the shell check bypassed by hand (`ssh … 'ciuki-run lua -e
   "io.open([[/System/Logs/X.LOG]],[[w]])"'` or a `printf 'C0644 4
   ..\\..\\System\\VMM.ELF\n…' | ssh … 'scp -t /Documents'`) the
   write fails (`Permission denied` / `unexpected filename`) and
   `/System/VMM.ELF`'s SHA-256 is unchanged (`ciuki-status`/`type` of
   `SFC.LST` identity).
3. `scp -r -P 2222 CiukiAdministrator@127.0.0.1:/System .` is refused
   (`recursive transfer outside /Documents or a profile`).
4. `ssh … 'type /Windows/USER.CRG'` and `ssh … 'ciuki-run lua -e
   "print(io.open([[/Windows/USER.CRG]]))"'` print a refusal / `nil
   Permission denied`.
5. `ssh … 'ciuki-logs list'`, `ciuki-logs boot` and `ciuki-logs ssh` print
   through call 99 (`[sysvc]` has no error line); `SSH.LOG` holds sshd's own
   lines; the shell's `[sshd] shell user=… cmd …` lines are in the serial
   capture / `BOOT.LOG`.
6. `ssh … 'ciuki-update stage /Documents/Updates/<pkg>.cup'` stages
   (`[sysvc] update action=2 uid=500 result=0 …`), and `ssh … reboot` and
   `ciuki-screenshot /Documents/shot.bmp` still work (lineage through the
   administrator hop), including on a 16 bpp mode (the 1024x768x16 BMP is
   correct, no kernel fault).
7. `ssh … 'ciuki-stop 1'` answers `is a SYSTEM process or its credential is
   unknown; refused`.

## QEMU end-to-end (the lead)

1. Build the SDK and the image (`make build-full`; the SDK reinstalls
   `ciuki/abi.h` so `ciuki-shell` uses the installed capture record).
2. Prepare the trial image the chain produces (the hardware/trial image,
   before its SHA-256 is recorded; never a copy of the canonical image, which
   the script refuses) or write the files at build time with `--stage`:
   `python3 scripts/ciuki_ssh_setup.py --image <trial image> --trial-cfg update_confirm=desktop`
   (writes `System/Settings/SSH/u000001f4/authorized_keys` with the owner's
   and the lead's ed25519 keys and `System/Settings/trial.cfg` with `ssh=1`,
   `trial=1`).
3. Boot it with user-mode networking and a port forward:
   `-netdev user,id=n0,hostfwd=tcp::2222-:22 -device <nic>,netdev=n0`
   (one QEMU, under the usual `systemd-run` caps). Expected serial records:
   `[settings] ssh service enabled (trial.cfg)`,
   `[supervisor] ssh service pid: <n>`, then at service start (once per
   installation) `[user <pid>] [sshd] Generated host key /System/Security/SSH/dropbear_ed25519_host_key`,
   and at the connection `[sshd] Pubkey auth succeeded for 'CiukiAdministrator' with ed25519 key SHA256:… from 10.0.2.2:…`.
   A truncated key file (power cut) gives `[sshd] Unreadable host key moved to …bad` and a new key.
4. `ssh -i legacy/local/ssh/lead_ed25519 -p 2222 -o StrictHostKeyChecking=no CiukiAdministrator@127.0.0.1`
   gives the prompt `CiukiAdministrator@ciuki# `; `ciuki-status` prints
   `identity=<sha256 of SFC.LST>`; `ciuki-logs boot` prints `BOOT.LOG`;
   `ciuki-screenshot /Documents/shot.bmp` writes the panel; `help`, `exit`.
   Each command appears as `[sshd] shell user=CiukiAdministrator … cmd …` in
   the serial capture and `BOOT.LOG` (since the second review the shell runs
   as the administrator and cannot append to `SSH.LOG`; sshd's own lines stay
   there).
5. `scp -i … -P 2222 build/f0/update/<pkg>.cup CiukiAdministrator@127.0.0.1:/Documents/Updates/`
   then `ssh … 'ciuki-update stage /Documents/Updates/<pkg>.cup'` and
   `ssh … reboot` (the update lane's section 10 continues from here);
   `scripts/ciuki_deploy.py --host 127.0.0.1 --user CiukiAdministrator --key legacy/local/ssh/lead_ed25519`
   runs the whole cycle once its `ssh`/`scp` calls carry `-p 2222`/`-P 2222`
   (or on the LAN with the T23's address, no port option).
6. A standard account's key (installed by hand under its `u<uid>` folder)
   is refused at authentication (`[sshd] Login attempt for nonexistent user
   from …`); `scp -P 2222 x CiukiAdministrator@127.0.0.1:/System/VMM.ELF`
   fails with `scp: refused: destination outside /Documents or a profile, or
   protected` and the refusal is in the serial capture; `type
   /System/Settings/users.dat` and `ciuki-screenshot /System/SFC.LST` are
   refused the same way; `ciuki-stop 1` and `ciuki-stop <sshd pid>` answer
   `is a SYSTEM process or its credential is unknown; refused`; a fifth concurrent `ssh` is refused with
   `[sshd] Refused connection from …: 4 sessions already open`; a connection
   from a non-RFC 1918 address or through a PPTP/dial-up address (tap
   networking with a public address, or the dial-up slot) is refused before
   the banner with `[sshd] Refused connection from …: not a LAN (RFC 1918)
   address` / `not an Ethernet interface address`.
7. Release image check: without `trial.cfg`/`ssh=1` the serial capture has no
   `[supervisor] ssh service` line and port 22 is closed.
