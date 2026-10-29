# fx-acc-round1 C: DOS game fallback records and forced cleanup

Validated on the host on 2026-10-29. No new image or QEMU run was made.
The original evidence is acc-t23 run `bc14f763`, image SHA-256
`7c01ad465503f9ab8401f3c0e412eb85007b869bf5bc97b9319e1b2f6127bfd0`.

## Sources and implementation decision

The owner's Windows 98 Resource Kit, chapter 25, `wrkc25_3.htm`,
"Running Games" (read in place in `build/rskt` in the main checkout),
describes graphics games, Full-screen Usage and Alt+Enter. Microsoft's
[Windows 95 Resource Kit: Setting Properties for MS-DOS-Based Applications](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM)
also describes Screen Usage and Close on Exit. These are Windows 9x DOS
session settings; no NTVDM behaviour is inferred from them. Keep the existing
full-screen transaction and its windowed continuation on refusal, together
with the established forced-close/committed-COW-frontier rule in
`dos-program-properties.md` and `dos-dpmi-contract.md`.

Microsoft's [process inheritance documentation](https://learn.microsoft.com/en-us/windows/win32/procthread/inheritance)
describes inheritance of console and standard handles, with inherited
handles retaining access rights. The existing CiukiOS contract
(`docs/design/user-security-kernel.md`, SESSION_LAUNCH) already installs safe
session stdio and separately seals readiness, grants and service endpoints.
Let the safe user-session console at 0..2 follow ordinary same-credential
spawn. Leave the extra console slot close-on-exec and the other endpoint
objects noninheritable. The boot LOGON_UI path remains sealed.

## Evidence and causes

There are **no** `dosbox:` lines in the saved serial log, under either
`[console]` or `[user N]`. The product still runs the games in windows after
the kernel refuses full screen. `proc_security_launch_prepare` sealed every
description, including the new session console, and set CLOEXEC on 0..2.
`proc_inherit` consequently gave ordinary desktop children no stdio. The DOS
Box's newline-terminated stderr records could not reach `devnodes.c` at all.
Fixing the safe-console inheritance restores the existing `[console]`
envelope; no acceptance predicate change is necessary.

| Game | PID / VM generation | Automatic request / refusal lines | End Task / cleanup lines |
| --- | --- | --- | --- |
| DOOM | 9 / 7892 | 1518 / 1523 (`-5`, VGA readback) | 2019 / 2033 |
| Wolfenstein 3D | 10 / 10922 | 8597 / 8600 (`1`, busy display) | 9461 / 9476 |
| Warcraft II | 11 / 13862 | 16259 / 16264 (`-5`, VGA readback) | 17497 / 17586 |
| Duke Nukem 3D | 12 / 16998 | 24302 / 24307 (`-5`, VGA readback) | 25800 / 25888 |
| Quake | 13 / 20305 | 32613 / 32618 (`-5`, VGA readback) | 33090 / 33104 |

VM id is 1 in each row. Later manual Alt+Enter requests all hit VGA readback
failure, including Wolfenstein (9314–9319). Every cleanup is
`result=-13 data_loss=1 retained=0`; none is a missing cleanup. Quake's wait
is finally interrupted by the serial log cap. The separate serial-cap
directive owns that flood.

The saved PPMs `screen-11-doom-window`, `screen-25-wolf3d-window`,
`screen-39-war2-window`, `screen-53-duke3d-window` and
`screen-67-quake-window` were decoded and viewed with a host tool: each
shows the corresponding game in its DOS Box. `screen-18-fail` shows the
desktop after DOOM's window closed.

End Task stops/revokes the owner before PID 1 destroys its VM. The retained
backing-table subject then refuses new writes with EACCES. Although
`save_discarding` already skips a journal commit, ordinary private FAT
unmount still tries to publish its clean bit. The serial log immediately
before DOOM's cleanup has `readonly reason=write_error file=DOOM1.WAD`.
The other four follow the same forced teardown path.

The forced path now abandons the quiescent private logical mount without
unmount writes. It uses the existing discard checks for outstanding tables,
descriptions, identities/pages, readers, claims and operations, invalidates
only that logical provider's cache, and releases census memory. It cannot
discard a physical provider. Normal unmount and real failure reporting stay
on their existing paths. The save journal's committed frontier remains the
recovery boundary; no subject is revived and no permission check is relaxed.

## Host evidence and limits

- H09's production SESSION_LAUNCH plus `proc_inherit` regression failed
  before the change on the absent child's stderr, then reached its final
  PASS marker after the fix. It checks stdio inheritance, no inherited
  role/control endpoints and refusal across credentials. The real console
  files test also writes a DOS fallback record through inherited stderr and
  checks the exact single `[console]` envelope.
- `tests/host/dos/run_file_api.sh` passes with ASan/UBSan. Its new regression
  reproduces `-FS_EACCES` through the ordinary FAT unmount path with a revoked
  provider, then checks zero-I/O abandonment, retained identity/claim refusal,
  physical-provider refusal, idempotence and allocation ledgers.
- The persistent-save test reaches all PASS markers, including an abandoned
  live mount with pending data: abandonment publishes nothing, reopen drops
  the uncommitted tail and retains earlier saved files. LeakSanitizer's final
  inspection is blocked by this sandbox, so this command is not green.
- The existing DOS Box replay and production application/kernel game-launch
  checks pass, including refusal once without storing a setting, normal
  exit, prompt close and remembered Alt+Enter return. Acceptance record
  format tests pass unchanged.
- Full H09/H06 and acceptance host commands have sandbox restrictions:
  LeakSanitizer cannot inspect processes; two acceptance fixtures cannot
  create local sockets. Leak detection was left as specified by each
  repository test script. These checks need a lead rerun outside the sandbox.

Exact commands/results and remaining integration checks are in
`build/codex/fx-acc-dosfs-report.md`. This is host evidence for the source
change, not acceptance evidence for a rebuilt image.
