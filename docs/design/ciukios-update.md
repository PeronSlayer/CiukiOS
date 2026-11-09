# CiukiOS update packages, rollback and the trial cycle (fx-ota)

- **Directive:** `docs/directives/fx-ota.md`.
- **Lanes:** this document is shared by the three fx-ota lanes; each lane owns
  its section. Sections 1-10 (update packages, boot-time apply, Last Known
  Good, trial settings, host tools) are the `update` lane's and are on
  `wt/fx-ota-update` (commit 9b30b6dc3); the `netlog` lane adds its section;
  sections 11-13 below are the SSH lane's (`wt/fx-ota-ssh`). The lead merges
  the three copies of this file by keeping every section.

## 11. SSH server: research and decisions (SSH lane)

### 11.1 Sources

| Topic | What was read | Source |
| --- | --- | --- |
| Dropbear 2026.94 (23 July 2026) | release list, `CHANGES` (2026.93 fixed an X11 use-after-free and an out-of-bounds read in utmp handling; 2026.94 fixed the scp build and ipv6 bracket printing), `LICENSE` (MIT for Dropbear, libtomcrypt and libtommath, public-domain curve25519/ed25519 reference code), `INSTALL.md`, `MULTI.md`, `SMALL.md`, `src/default_options.h`, `src/sysoptions.h`, `src/config.h.in` (158 configure macros), `Makefile.in` object lists, `svr-main.c`, `svr-chansession.c`, `svr-auth.c`, `svr-authpubkey.c`, `common-session.c`, `dbrandom.c`, `netio.c`, `sshpty.c`, `scp.c` | [matt.ucc.asn.au/dropbear/releases](https://matt.ucc.asn.au/dropbear/releases/), [CHANGES](https://matt.ucc.asn.au/dropbear/CHANGES); archive `build/downloads/dropbear/dropbear-2026.94.tar.bz2`, SHA-256 `e098034a…ae81` pinned in `config/dropbear.json` |
| Dropbear porting requirements | POSIX sockets with `getaddrinfo` (IPv4 is enough: `fake-rfc2553.c` supplies `getnameinfo`, `sockaddr_storage`, `in6_addr` when the platform lacks them); `fork()` per connection and per shell, or `vfork()`+re-exec on uClinux (no-MMU targets, `DROPBEAR_VFORK`); `openpty()` or `/dev/ptmx` for the session pty, `tcgetattr`/`tcsetattr` for the RFC 4254 terminal modes; `crypt()` for password authentication (`svr-authpasswd.c`); entropy from `getrandom()` or `/dev/urandom` (`dbrandom.c` `seedrandom`); host keys loaded from files or generated at the first connection with `-R` (`DROPBEAR_DELAY_HOSTKEY`, `svr-kex.c svr_ensure_hostkey`); bundled libtomcrypt and libtommath selected by `tomcrypt_dropbear.h`; ed25519 host and user keys (`DROPBEAR_ED25519`, default on) | the files above |
| TinySSH | server only, no password authentication, ed25519 only, depends on tcpserver/inetd for the accept loop and on the platform's `fork`/`execvp` for the shell; smaller but a less common client-compatibility surface (no RSA/ECDSA user keys, no scp/sftp program) | [tinyssh.org](https://tinyssh.org/) |
| OpenSSH `sftp-server` vs scp | `sftp-server` is a separate program spoken over the "sftp" subsystem (RFC 4254 6.5), needs `fstatat`, `readlink`, `utimes`, `chmod`/`chown`, symlinks and `openat`; Dropbear ships scp (a BSD scp with a `-t`/`-f` server side started as an ordinary command over the session) and no sftp-server | OpenSSH `sftp-server.c`, Dropbear `src/scp.c`, `default_options.h` `DROPBEAR_SFTPSERVER`/`SFTPSERVER_PATH` |
| SSH protocol | transport (RFC 4253: key exchange, host key authentication, encryption, MAC), user authentication (RFC 4252: "publickey", "password" methods, failure/success messages), connection (RFC 4254: sessions, pty-req, env, shell/exec/subsystem, window-change, exit-status, terminal mode encoding in section 8) | [RFC 4253](https://www.rfc-editor.org/rfc/rfc4253), [RFC 4252](https://www.rfc-editor.org/rfc/rfc4252), [RFC 4254](https://www.rfc-editor.org/rfc/rfc4254) |
| RFC 1918 | private address blocks 10/8, 172.16/12, 192.168/16 | [RFC 1918](https://www.rfc-editor.org/rfc/rfc1918) |
| CiukiOS processes | no `fork`/`vfork`/`exec` (`sdk/libciuki/excluded.c`, ENOSYS); `ciuki_spawn(path, argv, envp, fd map, count, flags)` (system call 16, `proc/spawn.c`) with an explicit `{source, target}` descriptor map; a child inherits the parent's credential and only mapped descriptors (`proc_inherit`, same credential required); `waitpid` with `WNOHANG`, `SIGCHLD`; `ciuki_proc_terminate` (call 71); the Terminal's `apps/terminal/native_commands.c` runs programs over pipes this way | `src/kernel/proc/spawn.c`, `process.c`, `sdk/libciuki/posix.c` |
| CiukiOS POSIX subset | newlib libc plus libciuki: BSD sockets over lwIP (`AF_INET` only, 48 sockets, 16 per process, listen backlog 4, `SO_REUSEADDR`, `TCP_NODELAY`, `poll`/`select` on sockets and pipes, `O_NONBLOCK`), `pipe()` (4 KiB kernel ring, pollable), `getentropy()` (call 91, 256 bytes per call, EAGAIN until seeded), `getpwnam` through the ACCOUNTS service; no pty, termios, `setsid`, `crypt`, `syslog`, `utmp`, `getnameinfo`, `fnmatch`, `writev`, `getrlimit`, `gethostname`, `basename`; signals INT, ILL, ABRT, BUS, FPE, KILL, USR1, SEGV, USR2, PIPE, TERM, CHLD; `sigaction` accepts only `SA_SIGINFO` | `sdk/libciuki/*.c`, `src/kernel/net/lwip/sockets.c`, `src/kernel/proc/syscalls_signal.c`, `build/tools/ciuki-sdk/sysroot/include` |
| Console/terminal programs | the Terminal (`apps/terminal`) is a desktop program with its own command interpreter; a native child gets pipes as fds 0-2 and no tty; `/dev/console` is write-only and returns POLLNVAL to `poll`; `isatty()` is always 0 | `apps/terminal/native_commands.c`, `src/kernel/fs/devnodes.c`, `sdk/libciuki/posix.c` |
| User accounts and roles | SYSTEM uid 0, CiukiAdministrator 500, Guest 501, users from 1000; Administrators 544; the ACCOUNTS service (open to everyone for LOOKUP: name, uid, type) and the AUTH service (password verification, a challenge flow bound to the console's LOGON instance; only the LOGON and LOGON_UI roles may call it: `security_service_allowed`, `acct_submit`); fixed role images started by PID 1 (`security_role_image`, `supervisor_spawn_security_role`); one interactive session at a time (`session_reserve` EBUSY); `SPAWN_CREDENTIAL` (another user's credential) only for the LOGON role and without a descriptor map; administrator checks: SYSTEM with session 0 or group 544 (`sysvc_admin`), `security_admin` | `src/kernel/proc/security.c`, `apps/accounts/service.c`, `docs/design/user-security-kernel.md` |
| Power and display | call 73 authorizes the session desktop, Setup, LOGON and LOGON_UI (`power_authorized`); the panel can be read by the kernel's `fbdev_capture()` (native-byte snapshot) used by the desktop's `W32_DISPLAY_CAPTURE` | `src/kernel/core/power.c`, `display_present.c`, `drivers/fbdev.c` |

### 11.2 Decisions

- **D1. Dropbear, not TinySSH or an own implementation.** Dropbear is the
  server used by embedded Linux for twenty years, MIT licensed, bundles its
  crypto (no external dependency), supports ed25519/ECDSA/RSA user keys and the
  OpenSSH client's default algorithms (curve25519-sha256, chacha20-poly1305,
  aes-ctr, hmac-sha2-256), ships scp, and keeps its per-platform
  assumptions behind configure macros that a hand-written `config.h` can set.
  TinySSH needs an external inetd and `fork`/`exec` for the shell (the very
  things CiukiOS lacks) and would still need the same port work; an own
  implementation would be new crypto code. Dropbear's own crypto is the only
  cryptography added (the update lane uses BearSSL for signatures; the two do
  not share code and are not expected to).
- **D2. Process model: spawn instead of fork, and the shell runs in the
  service's SYSTEM lineage.** The listener accepts and starts a second copy of
  the service image with the socket as fd 0 and the pre-authentication pipe as
  fd 3 (`sshd -i -2 3`: Dropbear's own inetd and re-exec paths, upstream code
  with two guarded hunks). The session spawns `/WINDOWS/COMMAND/ciuki-shell` over
  pipes. A kernel credential switch for the remote shell was examined and
  deferred: `SPAWN_CREDENTIAL` is LOGON-only, refuses descriptor maps and needs
  a session, and the kernel allows one interactive session (the console
  desktop) at a time; giving remote shells their own session kind touches the
  session, console and launch records of `security.c`. Instead the shell knows
  the authenticated account and its type (`CIUKI_SSH_USER`, `CIUKI_SSH_ADMIN`
  from the ACCOUNTS LOOKUP) and enforces the rule itself: a standard account
  gets the read-only built-ins (help, whoami, ciuki-status, ciuki-logs, dir,
  type); programs, `ciuki-update`, `ciuki-run`, `ciuki-stop`,
  `ciuki-screenshot`, reboot and shutdown need an administrator account. The
  environment comes from the service, never from the client (Dropbear accepts
  no client `env` requests). This is the Windows service model (a service runs
  as LocalSystem and checks the caller's token); the kernel-level remote
  session is listed as a follow-up (13.2).
  **Review amendment (lead decision, 2026-11-09):** because the shell is
  SYSTEM, (a) only enabled, non-guest **administrator** accounts may
  authenticate at all (`ciuki_auth.c`: the LOOKUP flags' enabled bit and the
  ACCT_ADMIN type; others are ENOENT like unknown names) and the shell exits
  for anything else; a standard account would otherwise read `users.dat`,
  the host key, the registry hives, other profiles and the SECRET logs
  through `type`/`dir`/scp; (b) an SSH administrator is accepted **for trials
  only with these limits**: scp destinations and screenshots go under
  `/Documents/` (the update lane's staging input `/Documents/Updates`) or a
  profile, SECRET and SEALED paths (the kernel's `security_policy.c` defaults
  plus `/System/Update`, `/System/Rollback`, `/System/Settings/SSH`,
  `trial.cfg`) are refused for every read or write by the shell's own
  classification (`shell/paths.c`), system files change only through
  `ciuki-update`'s signed manifest, `ciuki-stop` refuses SYSTEM processes
  that are not the shell's own `ciuki-run` descendants, `type` refuses binary
  files, and every refusal is logged. `ciuki-run <program>` still starts
  programs as SYSTEM: that is the trial administrator's authority, recorded
  in the log.
  **Second review amendment (lead decision, 2026-11-09, supersedes the
  SYSTEM shell above and 13.2):** the allow-list could not be the boundary
  (case-sensitive dispatch against a case-insensitive `/Programs` lookup,
  `scp -r -f` walking under a checked top path, `\`-separated scp record
  names, any other `/Programs` program running as SYSTEM, missing hive and
  boot-input names, 8.3 aliases). Once authentication succeeds the session
  child (the shell, scp and everything the shell starts) runs under the
  authenticated administrator's **own kernel credential**, so
  `security_policy.c` enforces SECRET (no access) and SEALED (read-only)
  exactly as for that administrator at the console. The mechanism is the
  logon path's, not a new one: LOGON creates the console session
  (`SESSION_CREATE`: credential template + committed profile, one ACTIVE
  session) and starts the desktop with `SPAWN_CREDENTIAL`
  (`proc_spawn_credential`: `proc_prepare`, `security_session_attach`, the
  profile-checked `credential_environment`, `px_security_cwd` to
  `<profile>/Documents`, `security_exec_open` as the child, `prepare_image`,
  publish), user-security-kernel.md K5 and the SESSION_CREATE/SPAWN_CREDENTIAL
  rows. A remote shell cannot use that session (K5 keeps one console session;
  console grants, the desktop launch records and the committed-profile
  requirement belong to it), so the SSH role gets one sibling operation,
  **`CIUKI_SECURITY_SPAWN_REMOTE` (16)** of system call 101,
  `proc_spawn_remote` beside `proc_spawn_credential` in `proc/spawn.c`: the
  same preparation steps, with `security_credential_attach` in place of the
  session attach. It accepts only a live SYSTEM caller whose lineage reaches
  the SSHD role (the listener or its per-connection session; an
  administrator-credential process of the lineage gets EPERM), a credential
  template of the authenticated uid with exactly Administrators+Users,
  primary group Users, no session id and no interactive flag (SYSTEM, Guest,
  standard users and any other shape are EINVAL), the profile root
  `/Windows/Profiles/u<uid>` (environment keys checked against it as for
  the console; UTC when its zone cannot be read; only `CIUKI_SSH_*` and
  `CIUKI_PTY` among the `CIUKI_` keys) and a descriptor map of pipe ends
  only, handed over with `channel_endpoint_handoff` (the service loses them).
  Every start writes `[security] remote session: uid=… program=… pid=… by
  pid=…`, every refusal `[security] remote session refused: …`. The kernel
  trusts the service's authentication as it trusts LOGON's: the result can
  only lower the caller's SYSTEM authority. sshd keeps SYSTEM for the
  listener, the per-connection session and the host-key file only.
  `ciuki-update` reaches the update lane through its administrator-checked
  call (system call 99 `CIUKI_RECOVERY_UPDATE`, `sysvc_admin` on the
  credential, the package read as the caller); `ciuki-logs` reads the SECRET
  `C:\SYSTEM\LOGS` through the administrator-checked, read-only Event Viewer
  service (call 99 `CIUKI_RECOVERY_LOG`, MACHINE scope, LIST/READ);
  `ciuki-status` reads only files an administrator reads at the console
  (`SFC.LST` and `/System/Update` are SEALED, `BUILD.TXT` PROGRAM). The shell
  refuses to run unless its own credential is a sessionless administrator
  (`ciuki_security_self`). `shell/paths.c` stays as defence in depth only:
  case-insensitive dispatch (every scp spelling, `ciuki-run scp` included,
  goes through one check), no `\`, `:` or `..` component in any argument,
  scp record names checked in Dropbear's sink (patch 0002,
  `ciuki_scp_name_allowed`), `-r` only under `/Documents` and the profiles,
  the hive slots, profile `Settings/Registry|Restart`, the boot inputs and
  8.3 aliases under `/System`, `/Windows` and `/Programs` listed, C1 control
  bytes sanitised in log text, `ciuki-stop` refusing when the credential
  query fails.
- **D3. Keys live under `/System/Settings/SSH/u<uid hex>/authorized_keys`.**
  A profile folder exists only after the account's first logon, so a trial
  image cannot carry `~/.ssh/authorized_keys` for an account that has never
  logged on at the console. `/System/Settings` is PROGRAM class (everyone
  reads, administrators and SYSTEM write), so a standard account cannot add
  keys for itself or another account; public keys are public. OpenSSH's
  `authorized_keys` syntax is kept (Dropbear parses it, options included).
  The folder is keyed by uid like the profile roots (CiukiAdministrator is
  `u000001f4`), so a renamed account keeps its keys and names with spaces or
  mixed case never appear in a path.
- **D4. Public keys first; the account password fallback is compiled out
  (`DROPBEAR_SVR_PASSWORD_AUTH 0`) until the kernel offers a verification
  route to the SSH role.** Password verification is the AUTH service's
  challenge flow, reserved to the LOGON and LOGON_UI roles and bound to the
  console's logon instance (`acct_submit`: `subject.role == LOGON`,
  `console`/`authentication_epoch`); the SDK has no `crypt()` and the account
  verifiers never leave the service. Adding a "verify for a remote session"
  operation to the sealed account service and the kernel's service table is a
  change to the audited security contract and is written up as follow-up
  13.1; with it, Dropbear's `svr_auth_password` needs a four-line hook.
  The trial configuration installs the owner's and the lead's keys, which is
  what the autonomous cycle needs.
- **D5. Pseudo-terminal: pipes plus a line discipline in the shell.** CiukiOS
  has no tty layer; the directive asks for "the pty/console plumbing the port
  needs". Dropbear's pty request is answered by `ciuki_pty_open` (a handle and
  the window size), the shell is spawned over pipes with stderr merged into
  stdout and `CIUKI_PTY=1`, `COLUMNS`, `LINES` in its environment, and the
  shell echoes, edits the line (Backspace, DEL, Ctrl-U, Ctrl-C, Ctrl-D,
  escape sequences), ends lines with CR LF and relays `ciuki-run` programs
  with Ctrl-C mapped to `ciuki_proc_terminate`. The client's terminal modes
  (RFC 4254 8) are decoded and dropped (`tcsetattr` reports ENOTTY); a later
  window change is not propagated (no SIGWINCH). A kernel pty device would
  add a tty layer the rest of the system does not use.
- **D6. LAN only, port 22, off by default.** The accept loop refuses, before
  any protocol byte is sent, a peer outside RFC 1918/loopback, a connection
  whose local address is not an Ethernet interface's address with the link up
  (`ciuki_net_info` CONFIG lists the NICs only; dial-up, DCC and PPTP
  addresses live in the dial-up record and never qualify), and a peer outside
  that interface's subnet (`port/ciuki_guard.c`); QEMU user-mode connections
  arrive from 10.0.2.2 on the guest's 10.0.2.0/24. The listener also refuses a
  connection while `CIUKI_SSH_SESSIONS_MAX` (4) session processes are alive
  (counted through `ciuki_proc_list`), and Dropbear is built with
  `MAX_CHANNELS 2` and `MAX_UNAUTH_CLIENTS 2`, so a client cannot exhaust the
  64-process table or the 48 sockets. PID 1 starts
  `/System/Services/sshd` (kernel role `CIUKI_SECURITY_ROLE_SSHD` 9) only when
  `C:\SYSTEM\SETTINGS\trial.cfg` has `ssh=1` or the boot options carry the
  token `ssh=1` (`system_settings.c`, `supervisor.c`); release images have
  neither. The loader's menu entry "CiukiOS with network access for
  development" is the real-mode side of the same token and is a follow-up
  (13.3): the kernel accepts the token today through `BOOT.CFG`
  (`ciuki_boot_config_set`, administrators).
- **D7. One ed25519 host key, generated crash-safely at service start under
  the SECRET folder.** When `/System/Security/SSH/dropbear_ed25519_host_key`
  is missing or does not load (a short file after a power cut), the listener
  generates a key from the kernel entropy source (`getrandom()` over
  `getentropy`, system call 91) into `<key>.new`, `fsync`s it, moves an
  unreadable old file to `<key>.bad`, renames `.new` into place and `fsync`s
  the folder (`svr-runopts.c ciuki_hostkey_prepare`); Dropbear's own
  link-then-fallback path is not used because `link()` is ENOSYS and the
  fallback rewrites the final name in place. The kernel's `open()` accepts
  only `O_ACCMODE|O_CREAT|O_EXCL|O_TRUNC|O_APPEND|O_NONBLOCK|O_DIRECTORY|O_CLOEXEC`
  (`file_open_flags`), so `O_NOFOLLOW` is defined as 0 for the port (FAT has
  no links). RSA and ECDSA are compiled out (`DROPBEAR_RSA 0`,
  `DROPBEAR_ECDSA 0`: a 2048-bit RSA generation on a Pentium III takes
  minutes, and one key type means one file to make safe), so only ed25519
  *user* keys are accepted either; `ciuki_ssh_setup.py` refuses other key
  types. The post-quantum hybrids (sntrup761, mlkem768) are off for the same
  CPU reason; OpenSSH falls back to curve25519-sha256.
- **D8. Logging: every session and command twice, sanitised.** Control
  characters in a logged line (a command line may carry `\n` or escape
  sequences) become `.` (`port/ciuki_text.c`) so no record can be forged and
  no terminal driven by a log viewer. Dropbear's log lines
  (`LOG_COMMANDS 1`: "User X executing 'cmd'", key fingerprints, failures,
  exits) and the shell's audit lines ("shell user=… cmd …", refusals,
  screenshots, power requests) go to the kernel log (system call 2, "[user
  <pid>] [sshd] …" in the serial capture and `BOOT.LOG`, streamed by the
  netlog lane) and are appended to `C:\SYSTEM\LOGS\SSH.LOG` (rotated to
  `SSH1.LOG` at 256 KiB). `ciuki-logs ssh` prints it. Since the second
  review only the SYSTEM service writes `SSH.LOG`; the shell's and scp's
  lines (administrator credential) go to the kernel log only, beside the
  kernel's own `[security] remote session` line.
- **D9. Reboot, shutdown and the screenshot through the kernel, bounded to the
  service lineage.** `power_authorized` and the new `DISPLAY_GET_CAPTURE`
  devctl accept a live process whose own role or whose parent chain (at most
  four hops) holds the SSHD role (`security_sshd_lineage`): the SYSTEM
  service and its session, then the shell and the programs the shell starts
  under the administrator's credential (second review: every hop must be
  SYSTEM or an administrator, the role hop SYSTEM). A standard or Guest
  credential never qualifies. The capture is the kernel's
  `fbdev_capture_rows()` of the panel, taken in bands sized for the
  XRGB8888 output (at most 64 KiB, 4 bytes a pixel; the native 16- or 32-bit
  rows are read into the same band and widened in place, backwards),
  copied into the pinned user buffer (no frame-sized contiguous kernel
  allocation whatever the mode; 8-bit and other modes are ENODEV), written by
  the shell as a 24-bit BMP under `/Documents` or a profile. The first
  banded version sized the band with the mode's bytes per pixel and overran
  it by up to 64 KiB at 16 bpp (second review, item A).

## 12. SSH service: what was built

### 12.1 Images and the build

| Path | Program | Built by |
| --- | --- | --- |
| `/System/Services/sshd` | Dropbear 2026.94 server, CiukiOS port (role image) | `apps/sshd/build_sshd.py` (`apps/build_apps.py`, `scripts/build_image.py`) |
| `/WINDOWS/COMMAND/scp` | Dropbear scp (server side `-t`/`-f`) | same |
| `/WINDOWS/COMMAND/ciuki-shell` | the remote command shell (`apps/sshd/shell`) | same |
| `/system/licenses/dropbear-2026.94.txt` | Dropbear `LICENSE` | same |

`build_sshd.py` extracts the pinned archive (`config/dropbear.json`: URL,
size, SHA-256, no download) under `build/external/dropbear-2026.94/`, applies
`apps/sshd/patches/0001-ciukios-port.patch` (every hunk guarded by
`__CIUKIOS__`, the SDK's own macro), generates `default_options_guard.h` the
way `ifndef_wrapper.sh` does, and compiles with `ciuki-cc` the upstream server
object list (`sshpty.o` and `svr-authpasswd.o` replaced by the port),
libtomcrypt and libtommath (configured by `tomcrypt_dropbear.h`) and the port
layer, using `apps/sshd/port/config.h` and `localoptions.h` instead of
`./configure`. The three ELFs pass `sdk/tests/check_sdk.py` (static i386,
three LOAD segments, no undefined symbols, x87 only).

### 12.2 The port layer (`apps/sshd/port`)

| File | Role |
| --- | --- |
| `config.h`, `localoptions.h` | configure results and options (11.2) |
| `ciuki_port.h` | force-included: `SA_NOCLDSTOP 0` (the kernel accepts only `SA_SIGINFO`), the signal numbers Dropbear names in its table, `struct rlimit`, `AF_UNIX`/`PF_UNSPEC`, mode bits, `F_OK`, `timercmp`, prototypes of the port |
| `include/` | `termios.h` (Linux values for the RFC 4254 mode table), `sys/ioctl.h`, `sys/un.h`, `sys/uio.h`, `sys/random.h`, `syslog.h`, `netinet/ip.h` |
| `ciuki_compat.c` | `setsid`, `getrlimit`/`setrlimit`, `gethostname`, `clearenv`, `initgroups`, `lstat`, `access`, `utimes`, `ioctl`, `getrandom` (over `getentropy`), `writev`, `syslog` stubs, `gethostbyaddr`, folder creation |
| `ciuki_peer.c` | the RFC 1918 rule (host-testable) |
| `ciuki_guard.c` | Ethernet-interface/subnet admission and the live-session count (D6) |
| `ciuki_text.c` | log line sanitising (D8, host-testable) |
| `ciuki_log.c` | kernel log line + `SSH.LOG` append/rotation |
| `ciuki_auth.c` | account lookup (ACCOUNTS LOOKUP, admin flag, fixed profile root and shell), `authorized_keys` path |
| `ciuki_spawn.c` | the session spawn (`sshd -i -2 3`) and the command spawn over pipes |
| `ciuki_pty.c` | pty handles, window size, `tcgetattr`/`tcsetattr` (ENOTTY) |
| `ciuki_scp_compat.c` | `fnmatch` for scp |

The patch touches `svr-main.c` (folders, LAN rule, spawn), `svr-chansession.c`
(pty emulation, `ciuki_command` with the environment builder),
`common-session.c` (`fill_passwd`), `svr-auth.c` (no `/etc/shells`),
`svr-authpubkey.c` (key path and FAT permissions), `svr-runopts.c` (`-2`,
foreground, `ciuki_hostkey_prepare`), `svr-session.c` (log route),
`sysoptions.h` (`MAX_CHANNELS` overridable), `runopts.h`.

### 12.3 Kernel changes

| Change | Where |
| --- | --- |
| `CIUKI_SECURITY_ROLE_SSHD 9u`, role image `/System/Services/sshd`, `security_sshd_lineage()` | `abi.h`, `proc/security.c`, `security.h` |
| PID 1 starts the role after LOGON when `system_ssh_enabled()`; `trusted_roles` sized by the new role (restart on death like the other roles) | `proc/supervisor.c` |
| `ssh=1` from `trial.cfg` (header-only `system_ssh_parse`) or the boot options | `core/system_settings.c`, `ciuki/system_settings.h` |
| `power_authorized` accepts the lineage (SYSTEM route: REBOOT, OFF) | `core/power.c` |
| `CIUKI_SECURITY_SPAWN_REMOTE 16u`: the SSH lineage's SYSTEM hops start a program under an authenticated administrator's own sessionless credential with a pipe-only descriptor map; audited (second review, D2) | `abi.h` (+ `abi_layout_test.c` row), `proc/security.c` (`remote_credential_template`, `security_credential_attach`, dispatcher), `proc/spawn.c` (`proc_spawn_remote`, `remote_descriptors`), `security.h` |
| `DISPLAY_GET_CAPTURE 0x53540007` + `struct ciuki_display_capture` (48 bytes), `display_capture_system()` | `abi.h`, `core/display_present.c`, `proc/syscalls_file.c`; rows in `tests/host/abi_layout_test.c`, devctl uniqueness check |

### 12.4 Enabling and provisioning

`scripts/ciuki_ssh_setup.py --stage DIR` (or `--image <trial image>`, mtools
at LBA 2048) reads `legacy/local/ssh/owner_ed25519.pub` and
`lead_ed25519.pub` (public `ssh-ed25519` lines only; a private key or another
key type is refused) and writes
`System/Settings/SSH/u000001f4/authorized_keys` (`--account-uid`, default 500
= CiukiAdministrator; SYSTEM and Guest refused) and `System/Settings/trial.cfg`
with `ssh=1`, `trial=1` and any `--trial-cfg key=value` (merged into an
existing file). The canonical `build/f0/ciukios.img` is refused and no image
is copied by the script: `--image` is for the trial image the build chain
already produces for the hardware or a QEMU run (before its SHA-256 is
recorded), `--stage` for build-time staging. `ciuki-update trial on ssh=1`
from the machine does the same at run time (the update lane's parser keeps
unknown keys).

### 12.5 The remote shell

`ssh -i legacy/local/ssh/lead_ed25519 CiukiAdministrator@<ip>` gives the
interactive shell (administrator accounts only, D2); `ssh … CiukiAdministrator@<ip> 'ciuki-update status'` runs
one command; `scp -i … file CiukiAdministrator@<ip>:/Documents/Updates/`
transfers (the session runs `/WINDOWS/COMMAND/scp -t /Documents/Updates/`).
Built-ins: `help`, `whoami`, `ciuki-status` (build id, installed identity =
SHA-256 of `SFC.LST`, base image from `/System/Update/BASE.TXT`, `BUILD.TXT`
lines, uptime, boot options, network), `ciuki-logs [list|boot|boot1|boot2|ssh|name]`,
`dir`, `type` (text files, not protected paths), `exit`, `ciuki-update …`
(`/WINDOWS/COMMAND/ciuki-update`, the update lane), `ciuki-run <program> [args]`
(relayed console, Ctrl-C ends it, output drained for at most 2 s) and
`ciuki-run --list`, `ciuki-ps`, `ciuki-stop <pid|name>` (never a SYSTEM
process outside the shell's own descendants), `ciuki-screenshot <file.bmp>`
(under `/Documents` or a profile), `reboot`/`ciuki-reboot`, `shutdown`, `scp
-t|-f <path>` with the path rule of D2, and any other `/Programs/<name>` as a
program. `scripts/ciuki_deploy.py` (update lane)
should be called with `--user CiukiAdministrator`; its defaults
`--reboot-command ciuki-reboot` and `--logs-command ciuki-logs` match.

## 13. Follow-ups and what needs physical access (SSH lane)

- **13.1 Password fallback.** Needs an account-service operation "verify
  credentials for a remote session" permitted to the SSHD role (kernel
  `security_service_allowed` + `acct_submit`'s role rule + a non-console
  branch in `acct_auth_execute`), then `DROPBEAR_SVR_PASSWORD_AUTH 1` with
  `svr_auth_password` calling it instead of `crypt()`.
- **13.2 Per-account kernel credential for remote shells.** Done in the
  second review (D2 amendment, `CIUKI_SECURITY_SPAWN_REMOTE`) for
  administrator accounts. Standard accounts stay refused at authentication;
  admitting them later needs only the template to accept Users alone.
- **13.2a Tool location (lead decision, 2026-11-09).** scp, ciuki-shell and
  ciuki-update are command-line tools and live in `C:\WINDOWS\COMMAND`
  (`/WINDOWS/COMMAND/...`, the image's existing spelling), as Windows 98
  keeps its command-line tools out of the Start menu; the desktop lists
  every ELF of `/Programs` as a Start menu row. `/Windows` is PROGRAM class
  (administrators write, everyone reads and runs). The remote shell looks a
  name up in `/WINDOWS/COMMAND` first, then `/Programs`.
- **13.2b No network access in remote sessions (beta).** The remote
  credential has no console session id, and the network facilities are keyed
  to one: `pn_identity` (`src/kernel/proc/network_native.inc`) refuses
  network paths and their stored credentials without a session, and sockets,
  dial-up and PPTP record the console session. Programs that need the
  network run from the console for the beta; the shell's help says so. A
  later step gives the remote session its own network identity.
- **13.2c Account check by the kernel (second re-review).** Before a remote
  credential is attached the kernel reads the ACCOUNT store itself
  (`owner_system_account`: `/System/Security/accounts.db`, layout and self
  digest as `ev_current`, no generation older than the committed OWNER
  evidence) and requires the uid to exist, be enabled and have the
  Administrator type; the service's lookup is not trusted. Every refused
  operation-16 call leaves one `[security] remote session refused: uid=…
  by pid=… error=…: <reason>` line. The SYSTEM hold folder of profile-less
  user logs (`sysvc.c`) is reserved to the first-boot bootstrap session
  (`security_session_bootstrap`); a sessionless administrator has no USER
  log scope.
- **13.3 Loader menu entry** "CiukiOS with network access for development"
  writing `ssh=1` into the boot options (real-mode `menu.inc`, byte budget).
- **13.4 sftp.** OpenSSH's `sftp-server` needs `openat`/`fstatat`/symlinks the
  SDK lacks; scp covers the trial cycle.
- **Physical access:** a machine whose network is not up (no DHCP lease, no
  cable, a NIC without a driver) cannot be reached; the SSH service never
  changes the network configuration. Everything else of the trial cycle (stage,
  reboot, confirm, rollback, logs, screenshots) runs from the development PC.
