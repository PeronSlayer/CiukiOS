# fx-netsurf2: NetSurf remaining browser gaps (NW-8)

- **Written:** 2026-10-29 14:47 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-netsurf2`, branch `wt/fx-netsurf2` from `main`.
- **Inventory:** NW-8 is partial. JavaScript is already on by default (Duktape, wt/nsjs, owner decision 2026-10-28-01); the row's "JavaScript" remainder is stale, so correct it. The port lives in `sdk/netsurf/port/` and its patches in `sdk/netsurf/patches/`; the host tests are in `tests/host/netsurf/`.

## Scope

Research the NetSurf 3.11 frontend APIs, the HTTP CONNECT proxy rules (RFC 9110 §9.3.6) and proxy authentication (RFC 9110 §11.7) first, and record the decisions in the NetSurf design notes.

1. **`_blank` routing.** Links and form submissions with `target="_blank"`, and `window.open` from JavaScript, open a new browser window through the existing New Window path. Pop-ups not started by a user click are blocked; show an info bar with an allow action.
2. **One history and one bookmark store across windows.** An edit in one window is seen by the others without loss: serialise writes to the profile store, merge on reload and add a change notification. A concurrent edit test with two windows.
3. **HTTPS through the HTTP proxy.**
   - `CONNECT` tunnelling with TLS inside it, with Basic proxy authentication from the existing proxy settings: credentials are never logged and are stored only in the user's profile.
   - A `407` triggers a credential prompt.
   - Test against a host fixture proxy.
4. **Full-document printing.** The whole page, paginated with the CSS print layout NetSurf supports, through the existing Print dialog and spooler. Page ranges and copies follow the dialog. Test with a long fixture page rendered to the host print sink.

## Tests

- Host tests per item.
- The existing NetSurf suites stay green.
- Update NW-8.
- Run the NetSurf host tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Never fetch real sites in tests; use host fixtures.
- Write the report to `build/codex/fx-netsurf2-report.md`.
