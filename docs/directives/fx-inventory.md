# fx-inventory: the OS feature inventory reflects the integrated work

- **Written:** 2026-10-30 09:33 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `medium`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-inventory`, branch `wt/fx-inventory` from `wt/integ11b` (`98c90ca7b`).

`docs/design/os-feature-inventory.md` is the master checklist of Windows 98-class features (fx-20). Many rows still describe gaps that later directives closed. For each row, read the directive and validation records in `docs/directives/` and `docs/validation/` and the current code in this worktree, and in the other integration lines (`../CiukiOS-wt-integ10`, `../CiukiOS-wt-integ12`) read-only. Then update its status (missing / partial / done (host) / done (runtime)) and its evidence:
- name the files and tests;
- name the line the work lives in (main, integ10, integ11b, integ12);
- keep the remaining gaps explicit.

Pay particular attention to these rows:
- the DOS rows: fx-dosc, fx-wgate, fx-dosperf, fx-dosdrive, fx-deice, fx-cp437, fx-gameport, fx-d2adv, the port 60h fix, and LFN still absent;
- the keyboard and shell rows: KB-*, DT-*, SM-*, FM-*, WM-*;
- the 3D rows: f7-*.

Never mark "done (runtime)" without QEMU or hardware evidence named in a validation document. Do not change code. Write a short summary of the status changes at the top of the report.

**Rules:**
- Do not commit or stage.
- Run `python3 -B scripts/gen_api_reference.py --check` and any inventory host test you find.
- Write the report to `build/codex/fx-inventory-report.md`.
