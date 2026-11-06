# fx-t26: img26 hardware trial (the owner reports it went very badly)

- **Written:** 2026-11-06 14:50 by the lead.
- **Evidence:**
  - hardware image `22238e8a…`, standard image `78cbff59…`;
  - logs in `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/22238e8a/` (`LOGS/BOOT1.LOG` is the long session, `LOGS/BOOT.LOG` the second boot, plus `CIUKIST.LOG`);
  - img25 comparison in `legacy/local/physical/0855c176/`.
- **Lanes:** each lane has its own worktree `/home/peronslayer/Desktop/CiukiOS-wt-fx-t26-<item>`, branched from `wt/beta-img26`. The fixes merge into img27. Read-only access to `legacy/local` is allowed for these logs; never copy them into tracked files.

## Items

1. **`3d`** (Codex `gpt-6-astra`, owner authorisation of 2026-11-05 for the 3D problem only).
   - **Regression:** img25 qualified the minimum SuperSavage probe (`[3d] probe result=qualified`). Full-size admission refused with `-110`, and the hardware path was kept.
   - **img26:** the fx-27-3d round 4 full-size attempt ends `fullsize index=1 ... error=-5`, with `quarantined=1` and `probe result=failed reason=engine_probe`. The after-clear samples read 00000000. 3D is off for the whole boot.
   - Find the exact cause from the step and pixel dumps (BOOT1.LOG lines 296–420).
   - Fix it at the source. A full-size failure must never take away a qualified minimum path. Make full-size admission succeed on this hardware, following the vendor sequence the probe records already cite.
   - Add host regressions using the recorded values.
2. **`dos`** (Codex `gpt-6.1-sol`, `xhigh`).
   - The fx-claude-exitcost ledger shows the lean route is never taken in a busy game: `[dosvm] lean vm=1 gen=7438 ... checks=70209 lean=0 fast=0 reason=idle refused=70209`. Exits per window are 30–74 thousand, and `gp` dominates. A running game is classified `idle`.
   - Find what drives the `idle` refusal and make the lean and fast routes apply to busy DOS games as fx-claude-exitcost intended. Use the perf_port and perf_cost records to identify the top exits and fast-path them the Windows 98 way.
   - Regressions that replay the recorded exit mix.
3. **`w32`** (Codex `gpt-6.1-sol`, `xhigh`).
   - The Win32 console service refuses connections: `[win32] service pid=7 action=connect service=2 error=5` repeated, then `console service access denied; retrying with backoff`.
   - Service syscalls block for seconds: `syscall-slow ... name=Service op=512 ms=5149 wait=server`.
   - `desktop listen unavailable`.
   - Find the access rule that denies the console service (candidates: user-security role checks, fx-deskstall's console polling isolation, service registration order at logon). Fix it so Win32 programs start immediately, as Windows 98 does.
   - Audit every service connect path for the same class.
4. **`desk`** (Codex `gpt-6.1-sol`, `high`).
   - Desktop stalls of 500–700 ms with no frame:
     - `stall stage=theme worker=idle/settings-lock`;
     - `stage=shell wait=shell-done|folder-service|shell-tick folder_wait=directory-compare`;
     - `stage=render`.
   - Find each blocking wait on the UI thread and move it off it, or bound it. Windows 98 class: no visible stall above one frame.
   - Regressions that reproduce each wait.

5. **`power`** (Codex `gpt-6.1-sol`, `xhigh`). The owner reports that both restart and shut down failed on img26.
   - **Restart** (BOOT1.LOG lines 1405–1427): end-session is agreed (`win32=committed`) and "Shutting down..." opens three times. Then `[desktop] power cleanup worker unavailable error=-11`, `power forced action=1 reason=second-force`, and `[power] forced reboot ... storage=pending`. The next boot runs ScanDisk because the volume was not shut down properly.
   - **Shut down** (BOOT.LOG lines 845–870): "Shutting down..." repeats, a `[work] budget exceeded` appears, and the 54 MB DOS image hash verify (`[dosvm] image verify ... ms=24227`) runs during the shutdown. The log ends without power-off.
   - Find why the cleanup worker cannot be created (-11). Candidates: the worker pools and cached storage workers added by fx-deskstall, or a role/worker limit. Find also why background verification runs during end-session.
   - Make restart and shut down complete as in Windows 98: background maintenance is cancelled at end-session, the volumes end clean, and soft-off and reset happen.
   - Regressions that reproduce both sequences.

## Rules

- Research primary sources first.
- Host tests that fail on the old code, i686 compilation, ABI oracle rows.
- Rules of `launch-codex.sh`.
- Report in `build/codex/fx-t26-<item>.md`, starting with the exact root cause and the log lines that prove it.
