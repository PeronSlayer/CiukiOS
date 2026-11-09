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
2. Prepare a trial copy of the image:
   `python3 scripts/ciuki_ssh_setup.py --image build/test-runs/ssh/trial.img --image-from build/f0/ciukios.img --trial-cfg update_confirm=desktop`
   (writes `System/Settings/SSH/CiukiAdministrator/authorized_keys` with the
   owner's and the lead's keys and `System/Settings/trial.cfg` with `ssh=1`,
   `trial=1`).
3. Boot it with user-mode networking and a port forward:
   `-netdev user,id=n0,hostfwd=tcp::2222-:22 -device <nic>,netdev=n0`
   (one QEMU, under the usual `systemd-run` caps). Expected serial records:
   `[settings] ssh service enabled (trial.cfg)`,
   `[supervisor] ssh service pid: <n>`, then at the first connection
   `[user <pid>] [sshd] Generated hostkey /System/Security/SSH/dropbear_ed25519_host_key…`
   (one time, several seconds on TCG), `[sshd] Pubkey auth succeeded for 'CiukiAdministrator' with ed25519 key SHA256:… from 10.0.2.2:…`.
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
6. A standard account (`--standard-account CiukiUser --standard-key K.pub`)
   gets `ciuki-run x: administrator account required` and the refusal in the
   log; a connection from a non-RFC 1918 address (tap networking with a
   public address) is refused before the banner with
   `[sshd] Refused connection from …: not a LAN (RFC 1918) address`.
7. Release image check: without `trial.cfg`/`ssh=1` the serial capture has no
   `[supervisor] ssh service` line and port 22 is closed.
