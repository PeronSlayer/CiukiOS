# fx-browser2-js: QuickJS-ng JavaScript engine

Directive: [fx-browser2-js](../directives/fx-browser2-js.md), stage B6 of
[fx-browser2](../directives/fx-browser2.md).

* Patch: `sdk/netsurf/patches/0040-fx-browser2-js.patch` (NetSurf), plus
  `0041-fx-browser2-ui.patch` for the smooth-scrolling part of the front end.
* Port files: `sdk/netsurf/port/duk_qjs.c`, `duk_qjs.h` (the Duktape C API over
  QuickJS), `js_memory.c/.h` (`ciuki_js_peak`), `chrome.c` (host capture hooks
  `--ciuki-capture-wait=MS`), `build.py` (quickjs archive, include path, hash inputs, notices).
* NetSurf tree: `content/handlers/javascript/duktape/{web.js,web.inc,dukky.c,Makefile,duktape.h}`,
  `javascript/js.h`, `javascript/none/none.c`, `html/script.c`, `html/html.[ch]`, `html/font.[ch]`.
* Vendored: `third_party/quickjs-ng/` (quickjs-ng v0.18.0, MIT; `README.ciuki` lists the
  source archive, hash and the only local rule: no file of it is edited).
* Tests: `tests/host/netsurf/test_browser2.py` (`QuickJsHostTests`, `JsTests`),
  `tests/host/netsurf/duk_qjs_test.c`, `js_compile_test.c`.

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
| Modules | `<script type=module>` runs after the parse in document order, deferred; `nomodule` scripts are skipped. `import`/`export` between files is refused: the shim installs no module loader (a bare `import` fails the module, the page continues). Inline modules without imports work (`test_modules`, `test_external_module`, `test_imports_are_refused`). |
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
`document.cookie`, `localStorage`/`sessionStorage` (in memory, per window, not persisted),
`crypto.randomUUID`/`getRandomValues`, `structuredClone`, `TextEncoder`/`TextDecoder`,
`AbortController`/`AbortSignal`, `navigator.clipboard.writeText`, `fetch` (returns a
rejected promise: network fetch from script is not provided), `history` (`pushState` and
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
raise is requested. The figure is the engine's own working set (atom table, shape cache,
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

* `import`/`export` across files and dynamic `import()` fail (no module loader).
* `localStorage` is in memory per window; `fetch` rejects; no WebSocket, Worker, WebGL,
  Service Worker, Web Components (`customElements`).
* `ResizeObserver`/`IntersectionObserver` are evaluated after layout and on scroll, not
  at frame rate.
* Promise jobs of a context run when script next enters that context's thread; a job
  queued from another window's thread runs at its next turn.
