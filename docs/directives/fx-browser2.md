# fx-browser2 — a modern-web-capable browser for CiukiOS (owner 2026-11-18 12:16), plan then implementation

Owner: "miglioramenti sostanziali al browser NetSurf: design migliore e compatibilità migliore con i siti moderni (JS più
moderno); voglio visualizzare il mio sito alcybercloud.it in maniera impeccabile come un browser moderno. Oppure valuta di
integrare un browser come Supermium ecc., vedi tu, fai un piano." "Non diamoci limiti di tempo." Goes into upd12.
Branch wt/browser from the integration branch.

## Constraints that decide the plan (verify each)
- Hardware baseline (`docs/design/hardware-baseline.md`):
  - i686 with CMOV;
  - the trial laptop is a Pentium III: SSE but **no SSE2**; record its RAM from `legacy/local/physical` logs;
  - generic 1998–2004 desktops.
- Chromium family (Supermium and similar): check its current minimum CPU and OS (SSE2/SSE3 and NT APIs). It is very likely excluded on the baseline; prove it with sources.
- Gecko/UXP family (Pale Moon, Serpent/Mypal, Firefox ESR builds without SSE2): check which still build for non-SSE2 i686 and what they need.
- Ladybird (LibWeb/LibJS), Servo, WebKit (WPE/WebKitGTK), NetSurf upstream (current release: flexbox status, grid status, Duktape vs QuickJS/QuickJS-ng experiments), and others.

## Phase A — evaluation and plan (deliver `build/codex/fx-browser2-plan.md` first)
1. Requirements of the target site https://alcybercloud.it (the owner's own public site; fetch it and its assets with WebFetch or curl into `legacy/local/browser-research/`, never tracked). List:
   - the CSS features it uses (flexbox, grid, custom properties, calc, media queries, transforms, web fonts);
   - the JS features and frameworks it uses (ES version, modules, fetch, Promise, classes, DOM APIs, frameworks);
   - the images and formats (WebP/AVIF/SVG);
   - TLS requirements (TLS 1.2/1.3, ciphers, HTTP/2).
2. For each candidate engine, assess:
   - feasibility on CiukiOS: native POSIX port against our libc and SDK, or via the Win32 layer;
   - CPU (no SSE2) and RAM fit;
   - effort;
   - expected fidelity on that site;
   - maintenance;
   - licence (all licences are allowed; keep the notices).
3. Measure today's NetSurf on CiukiOS on that site in the host harness or the existing NetSurf host build (`sdk/netsurf`, `docs/design/netsurf-*.md`, `browser-*.md`): what breaks and why.
4. Recommend one path, which may be a staged hybrid, with milestones and acceptance: the site renders correctly compared with a reference Firefox screenshot taken on the host, at 800x600 and 1024x768. Write it as ready directives (`docs/directives/fx-browser2-<step>.md`).

## Phase B — implement (continue right after A, no time limit; the owner said so)
Implement the recommended path step by step:
- **Engine:** for example NetSurf with QuickJS-ng replacing Duktape plus a complete DOM binding layer, CSS grid and the rest of the modern CSS, modern image formats and TLS 1.3. Or a full port of a stronger engine, if Phase A proves it feasible.
- **Front-end design:** a modern CiukiOS-style browser UI in the CiukiOS design language (`docs/design/ciukios-design-language.md`):
  - tabs, an address bar with suggestions, downloads, bookmarks and history;
  - fluid scrolling;
  - EN/IT text.

Port complete upstream components rather than reimplementing them (AGENTS.md driver rule 3 applies in spirit). Record versions and every change to upstream.

## Tests and limits
- Host tests: the target site's pages render (pixel diff against the reference within tolerance), the JS conformance subset (test262 slices for the chosen engine), the CSS layout tests (WPT slices), the UI frames in EN and IT.
- Run heavy work under `systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G` with `nice -n 10`. Never run in `/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L`.
- No QEMU, no image builds, no git commits. Untrusted downloads go in their own directories; never run downloaded code on the host outside its build sandbox.
- Report: `build/codex/fx-browser2-report.md`. Send the plan file to the lead as soon as Phase A is done.
