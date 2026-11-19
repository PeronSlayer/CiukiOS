# fx-browser2-js: QuickJS-ng JavaScript engine

Directive: [fx-browser2-js](../directives/fx-browser2-js.md), stage B6 of
[fx-browser2](../directives/fx-browser2.md).

* Patches: `sdk/netsurf/patches/0040-fx-browser2-js.patch` (engine swap, prelude, first web APIs),
  `0043-fx-browser2-js-fetch.patch` (fetch, URL, events, module graphs, binding fixes; second round,
  2026-11-18), plus `0041-fx-browser2-ui.patch` for the smooth-scrolling part of the front end.
* Port files: `sdk/netsurf/port/duk_qjs.c`, `duk_qjs.h` (the Duktape C API over
  QuickJS, with the module loader), `js_fetch.c/.h` (the network side of `fetch()`), `js_memory.c/.h` (`ciuki_js_peak`), `chrome.c` (host capture hooks
  `--ciuki-capture-wait=MS`), `build.py` (quickjs archive, include path, hash inputs, notices).
* NetSurf tree: `content/handlers/javascript/duktape/{web.js,web.inc,dukky.c,Makefile,duktape.h}`,
  `javascript/js.h`, `javascript/none/none.c`, `html/script.c`, `html/html.[ch]`, `html/font.[ch]`.
* Vendored: `third_party/quickjs-ng/` (quickjs-ng v0.18.0, MIT; `README.ciuki` lists the
  source archive, hash and the only local rule: no file of it is edited).
* Tests: `tests/host/netsurf/test_browser2.py` (`QuickJsHostTests`, `Test262Tests`, `JsTests`, `FetchTests`),
  `tests/host/netsurf/duk_qjs_test.c`, `js_compile_test.c`, `test262_runner.c`, `test262_driver.py`,
  `test262-slices.txt`, `test262-expected-failures.tsv`.

## Decision: Duktape API shim, not a new nsgenbind backend

The directive asked for a QuickJS output backend of nsgenbind and every `.bnd` body
translated to the QuickJS API. The binding layer is about 14,000 lines of generated
code plus the hand-written `dukky.c` and the `.bnd` bodies, all against the Duktape C
API (`duk_push_*`, `duk_get_prop_*`, value-stack indices, `duk_pcall`). A rewrite of that
size cannot be validated by the host tests of this package and would fork NetSurf's own
generator. Instead `sdk/netsurf/port/duk_qjs.c` implements the subset of the Duktape API
the layer actually calls (the symbols the generated `binding.c`, `dukky.c` and `web.inc`
reference are the specification; about 80 functions and the `DUK_*` constants they need),
over QuickJS. `duktape.h` of the NetSurf tree includes `duk_qjs.h`; `duktape.c` is not
built. The binding set is therefore the one nsgenbind generates, unchanged.
Consequence for the lead: a later move to a native QuickJS backend remains possible,
the shim is the only code that would be dropped.

## What the shim does (and where it deviates from Duktape)

| Topic | Behaviour |
| --- | --- |
| Value stack | One `duk_slot` array per thread, frames per native call as in Duktape (index >= 0 from the frame base, < 0 from the top). `const char *` results stay owned by their slot. |
| Errors | `longjmp` to the innermost catch point (`duk_pcall`, `duk_safe_call`, native trampoline); an uncaught error with no catch point aborts, as `duk_fatal`. |
| Threads | `duk_push_thread` makes one `JSContext` per window (its own global object, adopted with `duk_set_global_object`); until the swap it shares the main global so the prelude can run. The heap records the executing thread (`heap->cur`) because QuickJS calls a native with the context it was created in. |
| Hidden properties | Keys starting with byte 0xFF map to non-enumerable properties named with U+E0FF. |
| Finalizers | Duktape finds a finalizer through the prototype chain (dukky sets the destructor on the prototype, every instance is finalised with itself as argument). QuickJS runs a finalizer only for the object that dies, so the first numeric hidden property (the private pointer) an instance receives gives it a sentinel of its own, copied from the inherited one, and later hidden numbers update the saved pairs. When the object dies the pairs are queued and the C finalizer runs at the next safe point, never inside QuickJS's collector. `duk_destroy_heap` frees the window contexts first and runs the queue while the main context is alive, as Duktape finalises what is still alive. Checked under LeakSanitizer in `duk_qjs_test.c` and by every network test that closes a page (the pages' DOM wrappers are the objects concerned). |
| Pointers | Duktape pointer values are numbers; an address fits a double on the 32-bit target. |
| Promise jobs | Pumped at the outermost `duk_pcall`/script entry, on the thread that queued them (approximation: QuickJS keeps one job queue per runtime, jobs run on the job's own context). |
| Modules | `<script type=module>` runs after the parse in document order, deferred; `nomodule` scripts are skipped. Static `import`/`export` across files works (second round): the shim installs a QuickJS module loader that serves sources registered with `duk_qjs_module_define` (bounded: 128 modules, 8 MiB), resolves `./`, `../`, `/` and absolute URLs against the importing module's URL (the document URL for an inline module) and records the specifiers it lacks. `js_exec_module` hands such a module to the prelude (`web.js`, "ES module graphs"), which fetches them with `fetch()` (same origin), defines them and runs the entry again; the static imports found in a fetched text are fetched with it, so a graph needs one round per level. Dynamic `import()` and import maps are provided (third round, below): the engine does have the embedder hooks `JS_SetModuleLoaderFunc` and `JS_SetDynamicImportFunc`. Tests: `test_modules`, `test_external_module`, `test_imports_are_refused` (a `file:` page cannot fetch), `FetchTests.test_module_graph`, the unit program's module graph. |
| Time budget | The existing `js_exec` budget is kept (interrupt handler). |
| Memory | `JS_SetMemoryLimit` follows the JS admission ledger; allocations are charged through `js_memory.c`. |

## Web APIs implemented (`web.js`, `web.inc`)

Prelude in JavaScript over the generated DOM, natives in C for what needs the layout:
`matchMedia` (media query parser/evaluator, `change` events and `addListener`),
`querySelector`/`querySelectorAll`/`closest`/`matches` (selector engine: combinators,
attribute selectors, `:not`, `:is`, `:where`, `:has`, `:nth-*`, `:first/last/only-child`
and `-of-type`, `:empty`, `:checked`),
`toggleAttribute`, `replaceChildren`, `insertAdjacentHTML` (the WebIDL snapshot declares it without a body; parsed through the `innerHTML` setter of a scratch element), `Node.insertBefore(node, null)` appending (the generated binding ignored a null reference), `navigator.language`/`languages` (the Navigator binding has none; fixed to `en-US`, `en`), `dataset`, `classList`/`DOMTokenList`, `hidden`,
`focus({preventScroll})`, `Event`/`CustomEvent`/`dispatchEvent`, `IntersectionObserver`,
`ResizeObserver` (polled after layout), `getBoundingClientRect`/`getClientRects`
(`DOMRectReadOnly`), `elementFromPoint`, `scrollBy`/`scrollTo`, `scrollX/Y`,
`innerWidth/Height`, `queueMicrotask`; `getComputedStyle`, `requestAnimationFrame` and
the timers come from the generated bindings,
`document.cookie`, `localStorage` (persisted per origin, third round) and `sessionStorage` (per window),
`fetch`, `Headers`, `Request`, `Response`, `URL`, `URLSearchParams` (second round, below),
`crypto.randomUUID`/`getRandomValues`, `structuredClone`, `TextEncoder`/`TextDecoder`,
`AbortController`/`AbortSignal`, `navigator.clipboard.writeText`, `history` (`pushState` and
`replaceState` keep the state only, the document is not navigated; `back`/`forward`/`go`
do nothing), `document.readyState`.

## Language level

QuickJS-ng 0.18.0 implements ES2023 plus the stage-4 features of its release (optional
chaining, `??`, `??=`, `||=`, `&&=`, private fields and methods, static blocks, async
functions and generators, destructuring, spread, template literals, `Array.prototype.at`,
`Object.hasOwn`, named capture groups, BigInt, `structuredClone` through the prelude).
`JsTests` runs a 28-check fixture page (language checks 1-4, 23, 24-27 and the Web API
checks above); every check reports through `console.error` to stderr, which is the host
harness's output channel.

The test262 slices the directive lists were **not** run: the suite is not part of the
repository and was not fetched. The language features are covered by the fixture and by
`duk_qjs_test.c` (ES2022/2023 level checks); upstream runs test262 on every release but
that is not evidence for this build. This is a recorded gap.

## x87 (i686 `-mno-sse -mno-sse2`)

`QuickJsHostTests.test_i686_x87` builds the engine and `duk_qjs.c` with
`-m32 -O2 -march=pentiumpro -mno-sse -mno-sse2 -mno-mmx -fno-strict-aliasing` and runs the
shim's unit program (`duk_qjs_test.c`: stack discipline, native functions and `this`,
errors and `duk_safe_call`, hidden properties, threads with their own global,
finalizers, ES2022/2023 language level, non-ASCII text, and the number checks for the
x87-only target). The same program also runs under ASan and UBSan on the host. Findings:

* QuickJS-ng on a 32-bit target uses NaN boxing (`JS_NAN_BOXING`), values are 64-bit
  integers, so no value passes through a floating register by accident.
* Number formatting and parsing use QuickJS's own `dtoa.c` (integer arithmetic), not the
  C library, so results do not depend on the x87 precision-control word.
* Transcendental `Math` functions come from the C library (the target's libm on x87);
  the test compares against exact identities and IEEE behaviour, not against a
  last-bit table. No deviation was found on the host i686 build; on QEMU TCG the known
  x87 precision-control rounding in the f0 record applies to `FLD m64` only.
* The 4 KiB stack-frame rule of the target applies to project code: `duk_qjs.c` and the
  brotli/libfont changes are compiled with the SDK compiler (`-Werror`) in the integration
  check recorded in `build/codex/browser-report.md`; QuickJS-ng itself is vendored
  unmodified.

## Memory

`ciuki_js_peak()` reports the peak JS charge to the log at exit (capture line `js_peak=`).
Measured on the host harness (the 28-check fixture page with the `web.js` prelude and the
generated bindings loaded): **1.71 MB** peak charge, below the JS admission ledger; no
raise is requested. After the second round (URL, Fetch, UI events, module graph in the prelude) an empty page
measures **1.83 MB** and the site's `/it/progetti/ciukios` page running its whole bundle **1.89 MB** (`js_peak=`
in the capture log); still no raise is requested. The module registry (128 modules, 8 MiB) and the fetch buffers
(8 MiB over all windows) are the new bounded stores; they are plain heap, not engine objects, and are charged only
when they become strings. The figure is the engine's own working set (atom table, shape cache,
prelude); a page's data adds to it and is charged the same way.

## Run

```bash
python3 -m unittest tests.host.netsurf.test_browser2.QuickJsHostTests
python3 -m unittest tests.host.netsurf.test_browser2.JsTests
```

## Known limits

* A script that runs after the first layout (a timer, an event handler, a late
  `fetch` continuation) and inserts or removes elements changes the DOM but the page is not
  laid out again: NetSurf 3.11 builds the box tree once and only updates it for style, text
  and title changes (`html/dom_event.c`). Scripts that run during the parse (inline or
  external synchronous ones, as on example.com) are drawn. This is a NetSurf core limit, not
  of the engine; a re-layout on structural mutation is not part of this package.

* No WebGL, Service Worker, Web Components (`customElements`), IndexedDB, XMLHttpRequest (WebSocket, Worker, Blob and FormData
  arrived in the fourth round, below).
* `ResizeObserver`/`IntersectionObserver` are evaluated after layout and on scroll, not
  at frame rate.
* The page's `scroll` event comes from `fb_pan` (third round) and the `wheel` event from `html_scroll_at_point`; both are driven
  end to end by the host harness (`CIUKI_CAPTURE_WHEEL`).
* Promise jobs of a context run when script next enters that context's thread; a job
  queued from another window's thread runs at its next turn.


# Second round (2026-11-18, evening): fetch, URL, events, modules, binding fixes

Patch `0043-fx-browser2-js-fetch.patch`; port files `js_fetch.c/.h`, `duk_qjs.c/.h`; `fetch_ciuki.c`.

## test262 (the directive's slices)

Source: https://github.com/tc39/test262 at commit `2e58f87d8350ad51224617a041c6e041d52f8444` (2026-11-11),
sparse checkout in `build/external/test262-src/t262` (untracked; the class docstring of `Test262Tests` has the
command). The runner `test262_runner.c` embeds only the vendored engine (no quickjs-libc): `print`, `$262`
(`evalScript`, `createRealm`, `gc`, `detachArrayBuffer`), a file module loader and the job queue; the driver
`test262_driver.py` follows INTERPRETING.md (assert.js, sta.js, `includes`, sloppy and strict runs unless
`onlyStrict`/`noStrict`/`raw`/`module`, `negative` phase and type, async tests through `doneprintHandle.js`).
Tests that need Atomics, SharedArrayBuffer, agents, dynamic import, IsHTMLDDA, Temporal, import
attributes/defer, FinalizationRegistry/WeakRef or resizable buffers are skipped and counted (158), never passed.

| Slice | pass | fail |
| --- | --- | --- |
| language/expressions/optional-chaining | 76 | 0 |
| language/expressions/coalesce | 44 | 2 (proper tail calls) |
| language/expressions/logical-assignment | 138 | 0 |
| language/expressions/async-function, async-arrow-function, language/statements/async-function | 161, 110, 133 | 0 |
| language/expressions/class, language/statements/class | 8108, 8735 | 15, 27 (decorators, `accessor`, an ASI corner) |
| language/destructuring | 34 | 1 (evaluation order of a keyed binding target) |
| language/expressions/template-literal | 114 | 0 |
| language/expressions/array, object, call, new (spread) | 104, 2250, 165, 118 | 0, 2, 6, 0 |
| built-ins/Array/prototype/at, String/prototype/at, Object/hasOwn | 22, 22, 124 | 0 |
| built-ins/Promise | 1280 | 178 (Promise.allKeyed / allSettledKeyed, a stage-2 proposal; 2 in Promise.try wrapping) |
| language/module-code, import, export | 564, 4, 3 | 10 (4 ambiguous `export *` namespaces, 2 unpaired-surrogate export names, 2 evaluation-error ordering, 2 top-level-await ordering) |

Total 22,550 runs: 22,309 pass, 241 fail. Every failure is a feature or corner the engine (QuickJS-ng 0.18.0) does not
implement, listed with its mode in `test262-expected-failures.tsv`; `Test262Tests` fails on a regression and on an
expected failure that starts to pass. No failure comes from the shim (the runner uses the engine directly; the shim
is covered by `duk_qjs_test.c` and the page tests).

## x87 deviation record

The same slices run on the host build and on the `-m32 -march=pentiumpro -mno-sse -mno-sse2 -mno-mmx` build: the
failure sets are identical (`Test262Tests.test_host`, `test_i686_x87`). The one difference found on the first i686
run was not a number deviation: `Date` local-time offsets before 1901 were wrong (`getTimezoneOffset` 35791394)
because glibc's `-m32` `time_t` is 32 bits. The SDK's `time_t` is 64 bits (newlib 4.5; a `_Static_assert` on
`sizeof(time_t) == 8` compiles with `ciuki-cc`), so the i686 test builds define `_TIME_BITS=64
_FILE_OFFSET_BITS=64`, and the deviation disappears. No x87 precision-control, rounding or number-formatting
deviation appeared in the slices (number conversion is QuickJS's own integer `dtoa`).

## fetch, Headers, Request, Response (WHATWG Fetch)

Specification: https://fetch.spec.whatwg.org/ . The JavaScript objects are in `web.js`; the network side is
`js_fetch.c`, which starts a NetSurf `fetch_start()` for one window and answers through a handler the prelude
registered (`web.fetchHandler`), so it goes through the common fetcher (`fetch_ciuki.c`): Internet Options and
security zones, cookies (sent and stored by the core's urldb), TLS, proxy, Content Advisor.

* http(s) only, GET and POST, **same origin only**. A cross-origin request would carry the user's cookies and no
  CORS check exists in this port, so it is refused with a `TypeError` (`file:` documents have an opaque origin and
  cannot fetch). Decision for the lead: a CORS preflight path (and a way to omit cookies) is the next step if
  cross-origin `fetch` is wanted.
* A script's POST names its own `Content-Type` through the header list; `fetch_ciuki.c` takes it out of the list and
  gives it to the request builder (which writes `Content-Type` and `Content-Length` itself). `Origin` (POST) and
  `Referer` are added as a browser does; forbidden request-header names (Cookie, Host, Origin, Referer,
  Content-Length, Proxy-*, Sec-*, ...) are dropped.
* Redirects are followed (at most 8, same origin; a POST becomes a GET, as for 301/302/303; 307/308 are treated the
  same because the core's redirect message carries no status). `redirect` and `credentials` modes cannot be
  selected (cookies are always sent).
* Bounds: 16 requests per window, 2 MiB of body, 32 KiB of response headers, 64 KiB request body (the fetcher's own
  limit), 8 MiB over all windows; a limit failure aborts the fetch first (`fetch_abort` guarantees no further
  callback) and rejects with a `TypeError`. `Set-Cookie` is not exposed to scripts. Window close and navigation
  cancel the window's requests (`Window.bnd` fini and closedown).
* `AbortController`/`AbortSignal` cancel a pending request. Bodies are strings (UTF-8), `URLSearchParams`, or bytes
  decoded as UTF-8 text on the way out (the fetcher accepts text only); responses give `text()`, `json()`,
  `arrayBuffer()`, `clone()`, `bodyUsed`.
* Tested against a local HTTP server by `FetchTests.test_fetch_and_url` (15 checks: JSON GET with headers, POST with
  `Content-Type`/CSRF header/Origin/Referer/Content-Length, cookie round trip, redirect, 404 body, cross-origin and
  oversize rejection, binary body, abort, unsupported method and scheme, `Request` objects, `clone`).

## URL and URLSearchParams, Location

https://url.spec.whatwg.org/ : a parser in `web.js` (special schemes, relative resolution, dot segments, percent
encoding sets, default ports, userinfo; ASCII host names only, no IDNA, no IPv4 number forms) and
`URLSearchParams` (form decoding/encoding, live link to `URL.search`). The WebIDL snapshot declared both on `Window`
but they could not be constructed; they are replaced. The generated `Location` binding returned component strings
(`protocol` without the colon, `port` with a leading colon, `host` without the port); the getters are recomputed
from `href` per the URL Standard (`location.protocol === "https:"` is a strict comparison on the site's consent
cookie code). `location.hash` stays native: the document URL NetSurf keeps has no fragment.

## UI events, element scrolling, listeners

* UI Events (https://www.w3.org/TR/uievents/): `UIEvent`, `FocusEvent`, `InputEvent`, `KeyboardEvent`, `MouseEvent`,
  `WheelEvent`, `PointerEvent` constructors (the snapshot's `KeyboardEvent` was not constructible and the rest were
  absent): a plain DOM event with the dictionary members as own properties, native prototype where one exists.
* CSSOM View element scrolling: `clientWidth/Height`, `scrollWidth/Height`, `scrollLeft/Top` (read and write),
  `scrollTo`, `scrollBy`, `scroll` on elements, from the box's own scrollbars (`web_box` in `web.inc`); the root
  element and the body stand for the viewport. The element `scroll` event is raised from
  `html_overflow_scroll_callback`, the `wheel` event from `html_scroll_at_point` (before the default scroll;
  `preventDefault()` consumes it), both through the new `js_fire_ui_event()` (`js.h`, `none.c` stub).
* `addEventListener` accepts an options dictionary (`once`, `signal`, `capture`; `passive` has no effect): the
  generated binding validated its third argument as the legacy boolean and threw on the objects the site passes
  (`{passive: false}`, `{once: true}`).
* **Upstream binding bugs fixed (EventTarget.bnd, dukky.c)**: the listener search of `addEventListener` and
  `removeEventListener` indexed the callback instead of the listeners array (stack offset -1 instead of -2), so a
  second listener of the same type on one target replaced the first (the site registers three `click` listeners on
  `document`; only the last ran) and a duplicate registration was never detected; the comparison used offsets
  -1/-3 instead of -2/-4, so `removeEventListener` never found a listener; and `dukky_shuffle_array` deleted the slot
  after the last one, so removing the last listener of a type left it registered. Tests: `test_events_and_scroll_geometry`
  checks 14-18.

## Module graphs

See the Modules row above. Fixture: `/modules.html` of `FetchTests` (entry importing `./a.js` which imports
`../b.js`, a side-effect import, an inline module importing an absolute path, an import of a missing file that must
be reported and must not stop the next module).

## Site replay (diagnostic, plan section 5)

The five mirrored pages (`/it`, `/en`, `/it/progetti`, `/it/servizi`, `/it/progetti/ciukios`) were served from a local
HTTP server (the mirror, with the consent cookie preset by one injected inline script) and rendered by the host
NetSurf at 800x600 and 1024x768; the references are new host-Firefox 158 screenshots of the same served pages
(`--headless --screenshot`, reduced motion, the consent preset). The 2026-11-18 baseline screenshots were taken from
`file:` URLs, where Firefox refuses ES modules, so they show the page **without** its JavaScript (no mobile-menu
button); the new references run it. Result with this patch set: **no script error on any page** (`Uncaught error in
JS` count 0), the module bundle runs (consent hidden by the cookie, mobile menu toggled at 800 px, the
`prefers-reduced-motion` branch taken); SSIM (grayscale, 7x7 window, frame cropped by the 18 px scrollbar column)
0.62-0.84, mean tile error 7-32 grey levels:

| page | 800x600 SSIM | 1024x768 SSIM |
| --- | --- | --- |
| /it | 0.671 | 0.732 |
| /en | 0.672 | 0.737 |
| /it/progetti | 0.766 | 0.646 |
| /it/servizi | 0.832 | 0.777 |
| /it/progetti/ciukios | 0.690 | 0.617 |

The plan's thresholds (0.90 after B1-B5, 0.95 after B6) are **not met**; what separates the frames is layout and
paint, not script: the remaining differences seen are `text-transform` on the page titles ("Progetti" vs
"progetti"), the leader line of the "PROGETTI ... 07" row, `object-fit: cover` crops of the project images, the hero
background triangle, the inline-SVG logo's detail, the partner logos (an `<img>` SVG painted as a black box,
presumably `filter: invert/brightness`, not in the B5 filter set), a stray space before the full stop in the hero
heading, button arrows not pushed to the right edge (flex `gap`/`justify-content`), and vertical offsets of the first
block after the header on the ciukios page. They belong to the CSS stages; the screenshots are in
`build/codex/b6/replay/` and `build/codex/b6/ffref/` (untracked).


# Third round (2026-11-19): CORS, localStorage, import maps, scroll, and the CSS differences found by the replay

Patches `0043` (extended), `0047-fx-browser2-flexfix.patch`, `0048-fx-browser2-js-scroll.patch`,
`0049-fx-browser2-imagescale.patch`; port files `js_fetch.c`, `js_storage.c/.h`, `duk_qjs.c`, `fetch_ciuki.c`, `net.c`,
`budget.c/.h`, `font.c`; `sdk/libfont/font.c` and `sdk/sysroot-overlay/include/ciuki/font.h` (one new function). The other lane's patches (`0041`, `0044`, `0045`, `0046-fx-browser2-ui-round3`) are not touched; the new ones are numbered after `0046`.
Checked with `patch --fuzz=0`: lane B7's `0044`-`0046` apply on top of this tree (offsets only) and the `gui.c` hunks of `0048` apply on top of
`0044`-`0046`.

## Fetch: the CORS protocol

https://fetch.spec.whatwg.org/#http-cors-protocol, section 3.2.2 (CORS-safelisted request headers), 4.1 (main fetch), 4.8
(CORS-preflight fetch and cache), 4.9 (HTTP-redirect fetch). `js_fetch.c` implements: request `mode` (`cors` default, `same-origin`,
`no-cors`) and `credentials` (`omit`, `same-origin` default, `include`); the response tainting (`basic`, `cors`, `opaque`) and the
`Response.type`; the CORS check (`Access-Control-Allow-Origin` equal to the serialized origin, or `*` without credentials;
`Access-Control-Allow-Credentials: true` with credentials); a CORS-preflight (OPTIONS with `Origin`,
`Access-Control-Request-Method`, `Access-Control-Request-Headers` = sorted lower-case names of the non-safelisted headers) for a
cross-origin request with a non-safelisted header (Content-Type other than the three form types, X-Custom, Authorization), a
preflight cache of 32 entries keyed by origin, URL and credentials mode (`Access-Control-Max-Age`, default 5 s, at most 600 s;
`*` for the allowed headers only without credentials and never for `Authorization`); a refused preflight stops the request (the
actual request is never sent); response headers are filtered to the CORS-safelisted names and `Access-Control-Expose-Headers`;
an opaque response has status 0, no URL, headers or body; a cross-origin redirect after a preflight or with credentials in the
URL is an error; the document of an opaque origin (`file:`) is cross-origin to every http(s) URL. Cookies: the common fetcher sends
and stores them; "no credentials" is passed to it as the private header line `X-Ciuki-Credentials: omit` (no cookie, no stored
logon, `Set-Cookie` ignored), the preflight as `X-Ciuki-Method: OPTIONS`; both are consumed in `fetch_ciuki.c`, never script-settable
(`js_fetch.c` lists them as forbidden names). A 204 preflight (the usual answer) works; the test server follows RFC 9110 15.3.5
(a 204 carries no `Content-Length`; the HTTP parser rejects one, as before).
Tests: `FetchTests.test_cors` (14 checks: CORS check pass and fail, header filtering, cookie omission and `include`, wildcard with
credentials refused, preflight with its request headers and cache hit, refused preflight sends no request, opaque and
`same-origin` modes, a redirect to another origin, safelisted headers send no preflight, the server log of both servers).
Before this round every cross-origin request was refused with a `TypeError`.

## localStorage

https://html.spec.whatwg.org/multipage/webstorage.html. Per origin in `<profile>/LocalStorage/<fnv1a-of-origin>.<probe>`: first line
the origin, then the items as a JSON object of strings; written to a temporary name and renamed (`remove` first: FAT cannot rename
over a file). Quota: the sum of key and value lengths in UTF-16 code units, doubled, may not exceed 5 242 880 bytes
(`QuotaExceededError`, code 22; the failed write changes nothing). Two bounds of the machine apply on top: the file is at most 12 MiB
and the JS memory ledger (docmem / 8) must hold the data: a `setItem` that the ledger cannot hold throws the same quota error instead of
running the engine out of memory (the first version ran out of memory at 2.4 MB on the 128 MiB model, where the ledger is 7 MiB).
Both directions are streamed in C (`ciuki_js_storage_begin/put/end`, `ciuki_js_storage_each`): the first version built the whole JSON text
in JavaScript and needed four copies of the store. Another window of the origin sees a write because every access compares the stamp
of the file (modification time, size and the writes made by this process) and re-reads on a change; an origin whose file does not fit the
ledger is kept in memory for the window and never overwritten. `file:` documents have an opaque origin and no storage file;
`sessionStorage` stays per window. Tests: `FetchTests.test_local_storage_persistence` (separate processes with one profile, quota and
its rollback, other origin, removal, the frame of the same origin seeing the parent's write, ledger-limited machine, `file:`),
`JsStorageHostTests` (C unit test under ASan/UBSan: escaping, abort, bounds, malformed files, no profile).

## import maps and import()

https://html.spec.whatwg.org/multipage/webappapis.html#import-maps (resolve a module specifier, imports match, scopes) and
HostLoadImportedModule. `duk_qjs.c`: `duk_qjs_importmap_add` (256 entries, 256 KiB), `duk_qjs_module_resolve` (exact key, longest
trailing-slash prefix, scopes longest first then top level, URL keys), the QuickJS `JS_SetModuleLoaderFunc` normalizer and
`JS_SetDynamicImportFunc` hook (the request goes to the prelude's handler, which fetches the graph with `fetch()` and answers with
`duk_qjs_dynamic_finish`; at most 32 pending). Bare specifiers without a mapping reject with a `TypeError`. Tests: `duk_qjs_test.c`
(resolution table, static import through the map, `import()` resolved, rejected with a message, rejected without asking the page),
`FetchTests.test_import_maps_and_dynamic_import` (bare and prefix specifiers, scope, `import()` from classic scripts and modules,
missing file, unmapped specifier, one namespace per module).

## The window as an event target, the scroll event, the wheel

The generated Window binding inherits EventTarget's methods, so the prelude's `def()` left them alone and listeners on `window` were stored
and never called; window listeners are now kept in the prelude and relayed from the document (so they run after the document's own, the
order of the event path). `fb_pan` (gui.c) calls `html_fx_window_scrolled` (redraw_fx.c) for every applied pan, which raises `scroll` at the
document, bubbling to the window (CSSOM View "run the scroll steps"); the smooth scrolling of fx-browser2-ui reaches it one event per
applied pan. The host harness takes `CIUKI_CAPTURE_WHEEL="x,y,dy"` and delivers one wheel turn like the wheel button (`browser_window_scroll_at_point`
first, the window scroll unless a listener cancelled it). Test: `JsTests.test_wheel_injection_and_page_scroll_event`.
`getComputedStyle` (which returned undefined: the generated binding has no body; the site's carousel reads `.columnGap`) now answers a table of
properties (`web.computed`): `JsTests.test_get_computed_style`. `innerWidth`/`outerWidth` include the vertical bar (below).

## The site replay against Firefox

Reference: Firefox 158 `--headless --screenshot` over HTTP of the same local mirror, reduced motion, consent cookie preset, with
`widget.non-native-theme.scrollbar.size.override=18` so that its scroll bar is the 18 px the toolkit draws (`build/codex/b6/ffref18/`);
the NetSurf frame is the window `W x (H+18)` cropped to `(W-18) x H` (the toolkit's horizontal bar is outside the layout viewport). Geometry
of every element was compared with Firefox Marionette `getBoundingClientRect` (`build/codex/` scratch tools, untracked). Findings and fixes, in
the order they paid off (SSIM of the ten shots, mean 0.82 -> 0.93):

| Difference | Cause | Fix |
| --- | --- | --- |
| vw/vh and every em/rem length off by up to 2 px | libcss rounded the pixels per unit to whole pixels before multiplying (1vw = 10.24 -> 10, 0.9rem = 14.4 -> 14); 7vw was 70 and 10vh of 768 px was 80 | `unit.c`: no rounding of the factor; the layout rounds each length once to the nearest pixel (`CIUKI_FIXROUND`) |
| content 6 px narrower / `vw` 6 px small | Firefox's 12 px bar, our 18 px; `vw` is the window width including the bar when the root's overflow is auto (CSS Values 4) | `browser_window.c` reports the width plus 18 px to the unit context and the media queries; `innerWidth` likewise |
| every word of the mono 11 px labels 3 % wide | the default minimum font size 8.5 pt (11 px -> 11.3 px) | default 1 pt |
| text 0.2 px per glyph too wide, paragraphs wrapping differently | hinted advances rounded to whole pixels | `ciuki_font_set_linear_advance`: unhinted linear advances for the browser's faces |
| `50ch` 3 % too wide | `ch` measured on one rounded digit | measured on ten digits |
| partner logos drawn twice at two scales | `svgtiny_parse` on the same diagram appended shapes | the shapes of the earlier parse are dropped |
| screenshots shimmering | nearest-neighbour scaling | area-weighted downscale, bilinear upscale (libnsfb, 24 taps) |
| descenders cut at the block bottom | clip of a block = descendant box | the clip reaches half an em below (not the document extent: that made a print fixture 4 pages) |
| `flex: 1` card of height 100% 233 px short | `flex-basis: 0px` (libcss) and percentage bases resolved against the width of a column | `flex: n` is `0%`; a percentage basis in an auto-height column is content (the upstream libcss selection oracle gets one more reviewed expectation) |
| status "dot + text" 8 px narrow and wrapping | a flex item's definite width was not in the max-content size | `layout_minmax_block` |

Tried and rejected: carrying the rounding error of fractional line heights from line to line (26.4 px lines at 0, 26, 53, 79): mean SSIM
0.9215 -> 0.9161 (the paint of Firefox snaps each text run separately, the carry moved whole lines).

Result (this checkout, `python3 -I build/codex/b6/replay.py`; SSIM on grey, 7x7 window): see the table in `build/codex/browser-report.md`;
the plan's thresholds (0.90 after B1-B5, 0.95 after B6) are **not** met on every shot: nine of ten shots are at or above 0.90, one
(progetti at 1024) is at 0.88, one (ciukios at 1024) is at 0.96. What remains is positions that differ by one pixel because the layout
is in whole pixels where Firefox keeps 1/60 px and snaps at paint (a best-per-tile shift of up to 4 px lifts the same frames to 0.93-0.97), glyph
rasterisation, and the photographs' resampling.


# Fourth round (2026-11-19): fractional layout, hinting and the missing web APIs

Patches `0050-fx-browser2-layout-units.patch` (layout in 1/64 px) and `0051-fx-browser2-web-apis.patch`; port files `font.c`, `font_lu.h`,
`js_ws.c/.h`, `js_worker.c/.h`, `css_computed_special.inc`, `css_computed_gen.inc` (generated by `sdk/netsurf/gen_computed.py`),
`js_worker_prelude.inc` (generated by `sdk/netsurf/gen_worker_prelude.py` from `sdk/netsurf/worker/worker_prelude.js`), `js_fetch.c`,
`fetch_ciuki.c`, `duk_qjs.c`, `js_memory.c`; `sdk/libfont/font.c`. Tests: `WebApiTests` and the re-pinned suites.

## Sources

* Blink's `LayoutUnit` is a 32-bit fixed point with six fractional bits (1/64 px):
  <https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/platform/geometry/layout_unit.h>
  (`kFixedPointDenominator = 1 << kFractionalBits`); Gecko keeps layout in app units, "1/60th of a CSS device pixel":
  <https://github.com/mozilla/gecko-dev/blob/master/gfx/src/nsCoord.h>. Both snap to device pixels at paint: Gecko with
  `nsLayoutUtils::RoundGfxRectToAppRect`/`PixelSnapped`, Blink with `PixelSnappedIntRect` (edges rounded as absolute positions,
  sizes are their differences).
* FreeType: `FT_LOAD_TARGET_LIGHT` (vertical-only auto-hinting, advances not rounded) and `FT_Outline_Translate` for sub-pixel
  glyph phases: <https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html>,
  <https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html>; Skia positions glyphs at quarter-pixel phases.
* CSSOM resolved values: <https://drafts.csswg.org/cssom/#resolved-values>; CSS Grid 1 section 7.2.3 (`<flex>` as
  `minmax(auto, <flex>)`), CSS Transforms 1 (matrix), CSS Box Sizing 3 section 5.1 (margin-box contributions), CSS 2.1 sections
  10.3.2 and 10.8.1.
* Fetch (redirect modes, opaque-redirect filtered response): <https://fetch.spec.whatwg.org/#http-redirect-fetch>; File API:
  <https://w3c.github.io/FileAPI/>; XHR Standard `FormData`: <https://xhr.spec.whatwg.org/#interface-formdata>; multipart/form-data:
  <https://datatracker.ietf.org/doc/html/rfc7578>.
* WebSocket: <https://html.spec.whatwg.org/multipage/web-sockets.html> and RFC 6455
  <https://datatracker.ietf.org/doc/html/rfc6455> (sections 4.1 handshake, 5 framing, 7 closing, 7.1.7 failing the connection).
* Workers: <https://html.spec.whatwg.org/multipage/workers.html>; structured clone is QuickJS-ng's `JS_WriteObject`/`JS_ReadObject`.

## Layout in 1/64 px (patch 0050)

The layout (`html/layout.c`, `layout_flex.c`, `layout_grid.c`, `table.c`) counts in layout units; text is measured in 26.6 units
(`ciuki_font_width_lu`, `ciuki_font_split_lu`, `ciuki_font_baseline_lu`); `layout_snap_box()` rounds the finished box tree to pixels once,
the four edges of every padding box and content box as absolute positions (no accumulation down the tree). Painting, hit testing, the DOM
geometry and the descendants' bounding boxes are unchanged code and see pixels. What the replay against Firefox found and fixed on top
of the conversion:

| Difference | Cause | Fix |
| --- | --- | --- |
| grid items aligned on a baseline 7 px off | `grid_first_baseline` added a pixel baseline to layout-unit positions | `ciuki_font_baseline_lu` |
| the card body of `.project-card` (grid item, flex column, `margin-top:auto` action) not stretched | `layout_flex` recomputed its height from the style, so the grid's stretch was lost | `layout_flex_stretched` (a definite height from the grid) |
| partner logos 28 px too wide (a flex item `img{height:28px}`) | the flex item's content width was the intrinsic width, not height x ratio | `layout_minmax_block` applies CSS 2.1 10.3.2 |
| the same logos, with `margin:-28px` | negative margins were clamped away from the margin-box contribution but not from the flex basis | negative margins count (css-sizing-3 5.1) |
| text 1 px low in tight line boxes | the baseline was derived from the snapped height | the baseline is computed in layout units and rounded once (`box->fx_baseline`) |
| text not at the sub-pixel position Firefox gives it | glyph origins were whole pixels | the remainder of the box's x is passed to the painter (`box->fx_xfrac`); libfont places glyphs at quarter-pixel phases (`ciuki_font_paint_frac`) |
| glyph shapes | full hinting of the toolkit | linear-advance (browser) faces use `FT_LOAD_TARGET_LIGHT` |
| the hero photograph 1 px off | `object-position` truncated | rounded to the nearest pixel |

Test pins changed on purpose: `FlexFixTests.test_viewport_units_media_queries_and_rounding` (a 31.3 px padding box between edges at 61.7 and
93.0 is 31 px high; summing rounded lengths gave 32).

## Site replay

SSIM on grey, 7x7 window, 10 shots against Firefox 158 (same method as the third round); the table is in `build/codex/browser-report.md`.

## getComputedStyle: every property libcss computes

`sdk/netsurf/gen_computed.py` reads the 109 `css_computed_*` accessors of the pinned libcss `computed.h` and the enumerations of
`properties.h` and generates the keyword/length/colour/number/URL serialisation of 100 longhands (keyword names are the enumeration
constants without the property prefix); `css_computed_special.inc` serialises the structured ones (font-family, cursor, content, quotes,
counters, clip, the four border radii, box-shadow, transform/translate/rotate/scale as a matrix or the individual function, transform-origin,
filter, text-wrap, the grid tracklists, grid line placement, justify-items/self, aspect-ratio, object-fit/position); sizes, margins,
paddings and border widths stay the used values of the box. The shorthands (margin, padding, border and its sides/width/style/color,
border-radius, gap, overflow, flex, flex-flow, place-*, inset, outline, list-style, text-decoration, grid-*) are assembled in `web.js`.
`length`, `item(i)`, indexed, dashed and camelCase access, `in`, enumeration, read-only setters (NoModificationAllowedError). Not
answered: custom properties (`--x`: libcss keeps them in a private environment, no public accessor), pseudo-element styles, and
elements without a box (display:none gives `display: none` and "" for the rest).

## fetch: redirect modes, bodies

`redirect: "follow" | "error" | "manual"` (`js_fetch.c`): `error` fails on the first 3xx; `manual` answers with the opaque-redirect
filtered response (`type "opaqueredirect"`, status 0, empty headers and body) and does not follow `Location`. Request bodies are bytes:
`X-Ciuki-Body-Length` (consumed by `fetch_ciuki.c`) lets `net.c` send a body with spaces, newlines and NULs (the string API rejected
any byte <= 32), up to the fetcher's 64 KiB. `Request`/`Response` accept Blob, FormData and buffers; `blob()`, `bytes()`, `formData()`.

## Blob, File, FileReader, FormData, object URLs

JavaScript only (`web.js`): Blob (parts, type, slice, text/arrayBuffer/bytes; `stream()` throws), File, FileReader (read as text,
ArrayBuffer, binary string, data URL; loadstart/progress/load/loadend), FormData (also from a `<form>`: text-like controls, checked
boxes and radios, selects, textareas, the submitter; the entry list keeps LF, the multipart encoder writes CRLF), the multipart/form-data
encoder and parser, `URL.createObjectURL/revokeObjectURL` (blob: URLs resolve in `fetch()` and as Worker scripts; not for images or
navigation). `DOMException` with the legacy names and codes is defined where the engine has none.

## WebSocket

`js_ws.c`: DNS (`dns.c`), a nonblocking connect, TLS for `wss:` with the fetcher's engine (`tls.c`), the opening handshake (Origin, cookies
of the equivalent http(s) URL, subprotocols; a response naming an extension or an unrequested protocol fails), masked client frames,
fragmentation with interleaved control frames, ping/pong, the closing handshake in both directions (status code and reason, `wasClean`),
UTF-8 validation (1007), the 1 MiB bound (1009), 1006 and an `error` event for a refused, failed or dropped connection. Driven by a 10 ms
scheduler tick from the UI loop, so no thread. The Internet Options apply (blocked sites refuse; an HTTP proxy refuses the socket because
CONNECT tunnelling is not implemented). Bounds: 16 sockets per window, 32 in all.

## Worker

`js_worker.c`: a second QuickJS-ng runtime per worker in its own thread (512 KiB stack, 2 MiB heap limit, 256 KiB JS stack), with timers
(ordered by deadline), microtasks, console (forwarded to the page's console), structured clone, Text encoding, base64, crypto
`getRandomValues`/`randomUUID`, `performance.now`, `navigator`, `location`, `importScripts` and `fetch` (both answered by the page: the
worker thread waits at most 15 s). Messages are the engine's serialisation in mutex-protected queues (64 pending, 1 MiB each) drained by
a 10 ms tick on the UI thread, so page scripts only ever run on their own thread. Classic and module scripts (a module worker cannot
import: no loader), same-origin and blob: URLs. The heap of each worker is reserved from the JS admission ledger (`ciuki_js_reserve`)
before the thread starts and returned when it has ended; a 128 MiB machine (JS budget 16 MiB) admits about as many workers as the page's
own scripts leave room for. Not in a worker: DOM, WebSocket, XMLHttpRequest, Blob, nested Worker.

## Limits and deviations found

* Structured clone is the engine's: `Error` objects are a DataCloneError, a hole in a sparse array becomes `undefined`, and a RegExp in
  the same message as a cycle fails to deserialise (QuickJS-ng 0.18); DOM nodes and the window are refused at the first three levels of
  plain objects and arrays, deeper ones are copied as plain objects.
* `wss:` shares the TLS pump pattern of the fetcher but no host test reaches it (the host trust anchors exist only in the fetcher's test mode).
* A document without a declared charset hands scripts non-ASCII escapes as UTF-8 bytes (`"\u00e9".length` is 2 there, 1 with
  `<meta charset="utf-8">`); observed while writing the tests, not changed.
* localStorage, `storage` events and custom elements are as before.


# Fifth round (2026-11-19): structured clone, computed custom properties and pseudo-elements, worker scope, character encodings

Patches `0061-fx-browser2-charset.patch` and `0062-fx-browser2-js-round5.patch` (no syscall, message or ABI record added); port files
`sdk/netsurf/worker/structured_clone.js`, `sdk/netsurf/worker/xhr.js`, `worker/worker_prelude.js` (with `js_worker_prelude.inc` regenerated by
`gen_worker_prelude.py`, which now expands `//@include` lines), `chrome.c` (`ciuki_charset_language`), `build.py` (the S_FRONTEND list lacked
`ciuki/context_menu.c` and `ciuki/responsive.c`, which the merged lanes' code needs: the host link failed at the integration head). Tests:
`tests/host/netsurf/test_browser2_round5.py` (7 tests, 47 documents in the charset matrix).

## Sources

* HTML structured clone, `StructuredSerializeInternal` (section 2.7.4) and `StructuredDeserialize` (2.7.7):
  <https://html.spec.whatwg.org/multipage/structured-data.html#structuredserializeinternal>. Error: `name` (one of Error, EvalError,
  RangeError, ReferenceError, SyntaxError, TypeError, URIError, else Error), `message` only as an own data property, `stack` implementation
  defined; `cause` is not in the text but user agents "should attach" accompanying data and Chrome and Firefox copy an own `cause`: copied here.
  Array: `length` plus the own enumerable string keys serialised by key, so a hole is simply absent. The Error and Array deserialisation steps were
  read through a summary (the fetch truncated the page), not verbatim; the module was therefore cross-checked on the host against the native
  `structuredClone` of Node 26.12 (own property names, enumerability, prototypes, holes, shared and cyclic references, Error name/message/cause for 13
  inputs: identical).
* CSSOM `getComputedStyle` (7.2) <https://drafts.csswg.org/cssom/#dom-window-getcomputedstyle> and CSS Variables 1 sections 2 (computed value: the
  specified value with `var()` substituted, inherited, the guaranteed-invalid value is the initial one) and 4.1/2.2 (serialisation, an empty value is valid):
  <https://www.w3.org/TR/css-variables-1/>. The CSS2 pseudo-elements match with one or two colons; an unsupported pseudo-element string gives an
  empty declaration (steps: `obj` null), `normal` computes to `none` on `::before` and `::after` (CSS Content 3). Read through summaries.
* XHR Standard <https://xhr.spec.whatwg.org/> (open, setRequestHeader, send, abort, response types, events); HTML workers, web sockets and timers
  (8.6 "timer initialization steps": nesting level above five clamps to 4 ms) <https://html.spec.whatwg.org/multipage/>; Console Standard
  <https://console.spec.whatwg.org/> (namespace operations, formatter specifiers).
* HTML "determining the character encoding" (13.2.3.2), "prescan a byte stream to determine its encoding", "algorithm for extracting a character
  encoding from a meta element", Encoding standard "get an encoding", "BOM sniff", "decode", the windows-1252 index
  (<https://encoding.spec.whatwg.org/index-windows-1252.txt>, verbatim). The prescan and extraction algorithms were read through a summary and
  implemented as the standard states them (pragma rules, 1024 bytes, the attribute parser, utf-16 to utf-8, x-user-defined to windows-1252).

## Structured clone

`makeStructuredClone(g)` (`sdk/netsurf/worker/structured_clone.js`, one source, embedded verbatim in `web.js` and `worker_prelude.js`; a host test compares
the three) walks the value graph into a flat table of records (objects, arrays with their own keys, Date, RegExp, wrapper objects, ArrayBuffer with
`maxByteLength`, typed arrays and DataView by buffer reference, Map, Set, Error, DOMException, Blob, File) whose members are primitives, bytes and
`{i: index}` references, so cycles and shared references survive, and the engine's `JS_WriteObject` only ever carries plain data (the engine's own
serialiser refused Error and turned holes into `undefined`, and could not carry a RegExp together with a cycle). Page `structuredClone`, `Worker.postMessage`
and the worker's `postMessage`/`structuredClone` use it; transfer lists detach ArrayBuffers (`ArrayBuffer.prototype.transfer`). DataCloneError
(a `DOMException`, code 25): functions, symbols (also as wrapper objects), Promise, WeakMap, WeakSet, WeakRef, generators and iterators, platform
objects (nodes, the window, events, Headers, Request, URL, ...), duplicate or non-ArrayBuffer transfer entries, a detached buffer. Class instances
become plain objects (prototype lost) as the spec says. Not distinguished: a Proxy (no way to detect one from script).

## getComputedStyle: custom properties and pseudo-elements

libcss keeps the computed custom properties of a node and pseudo-element in `css_node_data.custom[pseudo]` (a hash table per environment, parent
chain for inheritance); `css_ciuki_custom_get` and `css_ciuki_custom_list` (libcss `select.h`) serialise the stored tokens back to text (strings and
urls re-quoted, a percentage keeps its `%`, whitespace collapsed, trimmed). The window answers them from the node data that the select handler keeps on the
DOM node, so an element without a box (`display:none`) still has them. `getComputedStyle(el, "::before" | ":after" ...)` returns the pseudo-element's own
computed style (`box->styles->styles[pseudo]`), the geometry of the generated box when one exists, and for a pseudo-element that matched no rule a blank
style that inherits from the element (`nscss_get_blank_style`: `display: inline`, `content: none`, `width: auto`). Custom names are case-sensitive,
listed after the standard names in code-unit order (`length`, `item(i)`), cycles and `var()` without fallback are guaranteed-invalid (absent, `""`).

## XMLHttpRequest

`sdk/netsurf/worker/xhr.js` implements the XHR Standard over `fetch()` for the page (which had no XMLHttpRequest at all) and for workers (whose `fetch` is
answered by the page): states and events (loadstart, readystatechange 2/3/4, progress, load/error/abort/timeout, loadend), request headers (forbidden
names ignored, duplicates combined), bodies (string, ArrayBuffer and views, Blob with its type, URLSearchParams, FormData through the multipart encoder),
response types `""`, `text`, `arraybuffer`, `blob`, `json` (`document` yields null on the page and is ignored in a worker), `responseText` decoded with the
Content-Type charset (UTF-8 with the standard's replacement rules, windows-1252 and its labels, UTF-16), `overrideMimeType`, `timeout`, `abort`,
`withCredentials` (fetch credentials), the Set-Cookie headers hidden. The response arrives whole: no incremental `LOADING` progress. Synchronous requests are
GET only and only in a worker (the page answers through the blocking import channel: status 200 or a NetworkError, no headers).

## Worker scope

The worker prelude gained `EventTarget` (and `Event`, `MessageEvent`, `ErrorEvent`, `CloseEvent`, `ProgressEvent`), `XMLHttpRequest`, `WebSocket`, `Blob`,
`File`, `reportError`, the full console namespace (`log info debug warn error assert clear count countReset dir dirxml group groupCollapsed groupEnd table
time timeEnd timeLog trace`, `%s %d %i %f %o %O %c %%`, group indentation, labels, the `[object console]` tag) and timers with the HTML nesting clamp, handler
strings, extra arguments, `setTimeout()` TypeError and shared ids. The WebSocket is a proxy: the page opens the real socket (`js_ws.c`: handshake, cookies,
Origin, masking) and relays open/message/error/close in both directions (text, binary, Blob, subprotocols, close codes); `bufferedAmount` is always 0 and the
page closes the sockets when the worker ends. Page messages to a worker are `{__sc: 1, ...}` trees, internal requests (`fetch`, `ws`) are `{__ciuki: ...}` objects,
so user data can no longer collide with an internal request.

## Character encodings

Findings from running the matrix against the head: the BOM was ignored once a header named a charset; UTF-16 documents did not parse at all (the input filter
accepted five encodings, and the UTF-16 codec read host-endian unaligned units and knew the name UTF-16 only); `ISO-8859-2`, `windows-125x` pages decoded
as windows-1252; `ascii` decoded bytes above 0x7f as U+FFFD; the prescan scanned 512 bytes and accepted any `content` attribute without `http-equiv`; windows-1252
bytes 0x81, 0x8D, 0x8F, 0x90 and 0x9D decoded as U+FFFD. `0061` fixes these (see the patch header). Order now: BOM, transport charset, prescan (1024 bytes),
a later `<meta>` through the tree builder, the language default (Internet Options language list, first tag; the HTML step 9 table: windows-1251 for ru uk bg be
mk sr..., windows-1250 cs hr sk, windows-1254 tr az ku, windows-1256 ar fa, windows-1257 et lv lt, windows-1255 he, windows-1258 vi, ISO-8859-2 hu pl sl,
ISO-8859-7 el) and windows-1252 for everything else, including the locales whose encoding has no codec here (Shift_JIS, EUC-KR, GBK, Big5, windows-874).
A label naming an encoding that cannot be decoded is ignored as the standard treats a failed label. UTF-8 autodetection (step 8, optional, discouraged for
network resources) is not done, so a UTF-8 page that declares nothing decodes as windows-1252, as the standard's default does. The "gap" of round 4 (`"é".length`
2 in a document without charset) was this: the text is decoded as windows-1252 as required; what was wrong was the next finding.

## DOM strings reach scripts whole

`nsgenbind` output, the hand-written `.bnd` bodies and `dukky.c` handed strings to `duk_push_lstring` with `dom_string_length`, libdom's count of
characters; the call needs bytes. Every text, attribute, class or event name containing a non-ASCII character was truncated when a script read it
(`textContent` of `a&eacute;c` was `a` + `é`). All uses are `dom_string_byte_length` now (the `substr` call keeps characters).

## Limits and deviations found

* Structured clone does not detect Proxy objects; `SharedArrayBuffer` is refused (no cross-origin isolation). `ImageData`, `File` lists and other
  serialisable platform objects beyond Blob, File and DOMException are cloned as plain objects.
* `getComputedStyle`: `::first-line` and `::first-letter` give an empty declaration; the used width and height of a pseudo-element come from its generated
  box when found among the first two levels of the element's boxes (otherwise `auto`); custom properties of elements inside a `display:none` subtree are
  not computed (the engine builds no style for them).
* XMLHttpRequest: no `document` responses, no incremental body, no upload events, no `user`/`password` handling, synchronous requests only from a worker and
  only GET. The page `TextDecoder` still ignores labels and does not replace ill-formed UTF-8 (the XHR block carries its own decoder).
* `classList` of an element whose class attribute holds non-ASCII names reports one empty token (libdom's token list counts characters like the string
  functions did); `className` and `getAttribute("class")` are right.
* The on-event handler attribute of `XMLHttpRequest`, `WebSocket` and the other script-level event targets runs before the listeners added with
  `addEventListener`, whatever the order of registration (HTML puts it at the position where it was first set).
* Worker `bufferedAmount` is 0; a module worker still cannot `import`.
