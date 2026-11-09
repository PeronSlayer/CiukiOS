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

## Host evidence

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
   the serial capture and in `ciuki-logs ssh`.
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
   protected` and the refusal is in `ciuki-logs ssh`; `type
   /System/Settings/users.dat` and `ciuki-screenshot /System/SFC.LST` are
   refused the same way; `ciuki-stop 1` and `ciuki-stop <sshd pid>` answer
   `is a SYSTEM process; refused`; a fifth concurrent `ssh` is refused with
   `[sshd] Refused connection from …: 4 sessions already open`; a connection
   from a non-RFC 1918 address or through a PPTP/dial-up address (tap
   networking with a public address, or the dial-up slot) is refused before
   the banner with `[sshd] Refused connection from …: not a LAN (RFC 1918)
   address` / `not an Ethernet interface address`.
7. Release image check: without `trial.cfg`/`ssh=1` the serial capture has no
   `[supervisor] ssh service` line and port 22 is closed.
