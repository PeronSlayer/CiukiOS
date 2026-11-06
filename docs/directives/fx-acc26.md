# fx-acc26: img25 acceptance failures (NetSurf large download, Raptor frame)

- **Written:** 2026-11-06 02:40 by the lead.
- **Implementer:** Codex `gpt-6.1-sol`, effort `xhigh`. Worktree `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc26`, branch `wt/fx-acc26`, from `wt/beta-img26`.
- **Evidence:** the img25 acceptance (`acc-t23`, image `940c330e…`) copied to `build/img25-acc/` in the worktree (summary.json and runs 9f4f8a3c download, 1cbf4695 Raptor, adbbdc52 Duke 3D). Verdict BLOCKED: 42 PASS, 8 FAIL, 34 NOT_RUN.

## Items

1. **`beta-download-large`** (run `9f4f8a3c`). The 32 MiB NetSurf download logs `download event=create quota=268435456`, about 7500 storage requests later `download event=transport-error`, and never `event=complete bytes=33554432`. The item passed on img23 (fx-dlreopen), so a change merged into img24 or img25 caused it. Candidates: fx-fl-ipcdonate (IPC priority donation), fx-deskstall-era storage and console changes, the lwIP/socket timing under the fx-dossched scheduler, and the fx-lowmem pool reductions (3.16 MiB freed in low memory: check the socket, pbuf and NetSurf fetch pools). Read `serial.log`, `fixture.log` and the screen captures of that run. Find the exact cause and fix it at the source. Add a host regression that fails on the img25 code.
2. **The download gate.** Nineteen unrelated items (HTTPS trust cases, indexed DirectDraw, DOS extenders, the other download cases) were NOT_RUN because they are gated on `beta-download-large`. Gate each item only on what it really needs (for example, a working NetSurf session or a working network). An unrelated failure must not hide them.
3. **`acc-dos-raptor`** (run `1cbf4695`): `gameplay frame does not match reviewed checkpoint`. Compare the failing frame with the reviewed checkpoint. Decide whether it is a CiukiOS defect (VGA, timer, input timing) or recipe nondeterminism. Fix the defect; if it is the recipe, make the recipe deterministic, as fx-swcal did.
4. **`acc-quake3`** reports NOT_RUN because `legacy/local/win32-play/workloads.json` is missing. Make the case report the missing private workload as `not_run` with a clear message, both in a worktree and on main. It must never read files outside the checkout that runs it. Record the expected format in `docs/validation/fx-acc26.md`, so the owner can supply it.

5. **NetSurf host suites.** `tests.host.netsurf` fails on main and in img26 before item 1 is touched. `test_event_wait` (dns.c includes `ciuki/net.h` -> `abi.h`, whose `AF_*`/`SOCK_*` integers redefine the host libc ones under `-Werror`), `test_modern` and `test_wan` have errors, and `test_amendment`, `test_fx24b`, `test_local`, `test_network` and `test_surface` one error each; one error comes from a stale `build/external/netsurf-host` frontend (`chrome.c`: no member `main` in `struct browser_window_features`). Make every NetSurf host suite green on a fresh worktree, so that item 1's regression runs in them.

## Rules

Rules of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation. List the QEMU acceptance items the lead must rerun. Report in `build/codex/fx-acc26.md`.
