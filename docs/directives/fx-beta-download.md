# fx-beta-download: Browser downloads: streamed size and the Save/Cancel path

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-download`, branch `wt/fx-beta-download` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 5, 18, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 5: Separate streamed downloads from the 8 MiB page cap

**Blocks:** B1 useful downloads above 8 MiB. **Type:** implementation.

**Evidence:** `sdk/netsurf/port/http.h:12` defines an 8 MiB body ceiling; `sdk/netsurf/port/http.c:42` and `:49` reject decoded and encoded responses above it. `sdk/netsurf/port/download_store.c:9`, `:45` independently reject downloaded files above 8 MiB. Writing chunks to disk therefore does not remove the limit. This is a confirmed restriction, not a missing download UI.

**Implement:** distinguish renderable-document admission from file downloads; stream downloads under explicit free-disk/user quota and integer-overflow limits, using bounded working buffers and preserved cancellation/durability. A design amendment is needed to change the intentional current limits; do not just increase document RAM admission.

**Primary sources:** [HTTP semantics](https://www.rfc-editor.org/rfc/rfc9110.html), [NetSurf upstream](https://source.netsurf-browser.org/netsurf.git/), existing download callback contract.

**Host proof:** exact 8 MiB boundary and 8 MiB+1/32 MiB content-length/chunked downloads, hash readback, bounded memory, ENOSPC, truncation/cancel and temporary-file cleanup. **Size:** M. **Runtime:** QEMU download/save, physical disk/network throughput.

## Audit item 18: Prove the browser's Save/Cancel path

**Blocks:** B1 downloads, B5. **Type:** acceptance.

**Evidence:** `sdk/netsurf/port/download_store.c:16`, `:49`, `:55` implement temporary storage/completion/save. No download case exists in the 62-case acceptance suite; its browser cases stop at page fetch/layout. Host storage tests do not establish native browser dialogs, destination permissions and real disk outcomes.

**Implement:** a normal browser-driven HTTPS attachment download, Save, independent filesystem/hash check and reopen, plus Cancel, disconnect/truncation, duplicate name and full-disk paths. Include an above-8-MiB case after item 5, keeping this UI/integration gate distinct from that size-policy implementation.

**Primary sources:** [HTTP Content-Disposition](https://www.rfc-editor.org/rfc/rfc6266.html), [NetSurf frontend source](https://source.netsurf-browser.org/netsurf.git/).

**Host proof:** production download callback/store tests with short writes, ENOSPC, interrupted reads and exact temporary-file cleanup; runner disk-oracle failure controls. **Size:** M. **Runtime:** QEMU required; T23 disk/network/cancel responsiveness required.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-download-report.md`.
