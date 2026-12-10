# fx-nswiki: Wikipedia conversion and browsing responsiveness

Research and implementation record for `docs/directives/fx-nswiki.md` (in git history).
Investigated on 2026-11-13. Host evidence is not hardware qualification.

## Sources and initial findings

- [NetSurf source releases](https://www.netsurf-browser.org/downloads/source/)
  and the [3.11 full source](https://download.netsurf-browser.org/netsurf/releases/source-full/netsurf-all-3.11.tar.gz),
  pinned in `config/netsurf.json` (SHA-256
  `4dea880ff3c2f698bfd62c982b259340f9abcd7f67e6c8eb2b32c61f71644b7b`).
  The compared files are `content/handlers/html/html.c`, `box_construct.c`,
  `script.c`, `frontends/framebuffer/gui.c`, `schedule.c`, and libcss's
  `src/select/select.c`. The browser waits for styles/scripts before box
  construction, then performs layout. Box conversion failure frees child
  objects and produces the normal fetch-error page.
- Current upstream [HTML conversion](https://raw.githubusercontent.com/netsurf-browser/netsurf/master/content/handlers/html/html.c),
  [box construction](https://raw.githubusercontent.com/netsurf-browser/netsurf/master/content/handlers/html/box_construct.c),
  [framebuffer loop](https://raw.githubusercontent.com/netsurf-browser/netsurf/master/frontends/framebuffer/gui.c),
  and [scheduler](https://raw.githubusercontent.com/netsurf-browser/netsurf/master/frontends/framebuffer/schedule.c)
  confirm the same conversion order and the separation between scheduled
  work, input and redraw. These were consulted as primary sources; this task
  does not replace the pinned release with master.
- [CSS Custom Properties Level 1](https://www.w3.org/TR/css-variables-1/),
  sections 2–3: custom properties inherit computed token values, dependency
  cycles include fallback references, and invalid substituted declarations
  use CSS defaulting. Preserve those semantics and the existing shared byte
  budget when fixing the port's custom-property implementation.

The private trial log is read in place only. Lines 1376–1381 show the
document's successful connection and response; 2082–2106 show successful
document, stylesheet and image completions. Line 1406 records the error-page
title. Line 2141 reports `remote_max_us=0` and no layout rejections: this is
not evidence of a slow or rejected Wikipedia layout. Four child requests
finish with status zero at lines 2107–2110, consistent with their being
cancelled when conversion fails. They are not four recorded transport errors.

The lead's ignored HTML/CSS capture reproduces the error offline. Temporary
instrumentation identifies `CSS_CUSTOM_ENTRY_LIMIT == 128` in the Ciuki
libcss extension: the root HTML element reaches that count and returns
`CSS_NOMEM`, so box construction stops before layout. This limit is distinct
from actual allocation failure or the shared custom-property memory ledger.
JavaScript is not necessary to reproduce the failure.

Decision: replace that fixed entry count with geometrically grown,
byte-admitted storage and an indexed name lookup. Charge the dependency
stack to the same ledger; preserve cycle detection, bounded work and the
existing recursion and memory budgets. This also removes repeated linear
name scans and one-entry reallocations on large variable sets. No system
memory limit, ABI, JavaScript policy or hardware configuration is changed.

The scheduler regression also exposes the port's LIFO starvation: a zero-delay
continuation at the front of its list can repeatedly overtake an already due
timer when only one callback runs per UI turn. Exact deadline equality is
also deferred, and fractional-millisecond future waits round down to zero.
Decision: retain one callback per turn and the existing 8 ms box slices, but
order callbacks by deadline (FIFO ties), dispatch at equality and round future
waits up. This follows upstream's timer contract while retaining the port's
input-yield guarantee. Present coalescing remains once per drained UI turn;
it does not need an additional fixed frame-rate delay.

While testing JavaScript independently, the documented `Choices` switch was
found to be overwritten: `gui.c` calls `ciuki_chrome_defaults()` after reading
the profile and that function unconditionally enables scripts. Move that
default into the frontend's initial defaults table, before profile/command-line
options are read. This restores the existing documented preference; security
zone policy still applies separately.

## Host results and limits

The authored 1,024-variable document and the saved Wikipedia document render
successfully after the fix. Wikipedia was tested with scripting both off and
on. The external startup script was not captured: its request and missing
images become local misses, and non-data CSS image URLs are redirected to a
missing local file. The actual article markup, inline scripts, inline CSS,
and both captured stylesheet bodies remain apart from these resource URLs.
No Wikipedia content is added to tracked fixtures.

At the existing ×32 T23 budget-clock scale the two Wikipedia runs convert
2,194/2,193 elements in 55 slices; maximum slice times are 8.783/8.279 ms and
maximum element times 1.567/1.477 ms. Layout is 129.054/127.702 ms on that
model. A visual inspection of the RAM framebuffer confirms the welcome panel
and featured article are visible. These numbers exclude actual hardware
network, image decoding and compositor costs.

- `tests.host.netsurf.test_nswiki`: three tests pass; the scheduler's functional
  assertions pass, but its instrumented process exits with LeakSanitizer's
  sandbox/ptrace restriction. Its original-code run fails deadline equality.
- `tests.host.netsurf.test_modern`: four tests pass, two optional private-site
  tests skip, and two sanitizer process exits fail for that same restriction.
  All 42 existing custom-property cases, 129/1,024/4,096-property maps, the
  161-member cycle, and 25 injected allocation failures across 96 positions
  complete their assertions; the shared byte ledger returns to zero.
- Six selected `test_local` cases pass: authored goldens, CSS/images, classic
  and script-based Example Domain, ordinary large pages, scroll/update frame
  costs and admission rejections. Each modeled scroll frame stays within the
  existing message budget, with no channel waits.
- Layout-budget, DOM-admission and three surface tests execute their functional
  checks but their five sanitizer exits fail for the same restriction.
- Six `test_event_wait` cases plus the existing modal-save UBSan case: three
  pass, four sanitizer exits fail for that restriction. Response cancellation,
  readiness/deadline checks and the modal-save non-spinning loop are exercised.
- Changed custom-property selection and scheduler units compile to i686 ELF32
  objects. The scheduler retains pre-existing format warnings in upstream's
  `list_schedule` diagnostic, accepted with `-Wno-error=format` as the normal
  recipe already uses `-Wno-error`; custom selection compiles with `-Werror`.

No sanitizer leak option was disabled. These suites cannot be called fully
green in this sandbox; the lead must rerun their instrumented cases on an
unrestricted host. Exact commands and process outcomes are retained in
`build/codex/fx-nswiki-report.md`.

## Lead integration and hardware checks

No owner decision is needed for the implementation. Before integration, review
the two patches and obtain green sanitizer exits outside the sandbox. No ABI
or public SDK header changed; the ABI-oracle/API-generation rule is not
triggered. No new vendored translation unit includes another `.c` file.

After the lead's required build/acceptance process, open the same live
Wikipedia URL on the target. Check that its article appears, a remote layout
is recorded, and scrolling, links, Stop/Back and closing remain responsive
while images arrive. Compare box-slice/element maxima, layout time, presents,
damage messages and channel refusals with the trial log. Confirm any remaining
status-zero requests correspond to Stop/navigation/close or resource disposal,
and capture a verbose content error if the error page returns. Also confirm
ordinary sites, downloads/modal dialogs and the profile scripting preference.
The 71,107-byte `load.php` response matches the async startup-script request
in the captured HTML (inferred from its two stylesheet URLs and one startup
URL; the log redacts queries). It is not among the captured CSS fixtures;
its full live execution remains unqualified.
[MediaWiki's ResourceLoader architecture](https://www.mediawiki.org/wiki/ResourceLoader/Architecture)
distinguishes stylesheet modules from the startup module that bootstraps script
delivery. The local scripting-on run still catches an inline `document.cookie`
binding error and then renders; this is not proof of complete MediaWiki scripting.
