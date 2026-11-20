"""fx-browser2-js round 5 (2026-11-19): structured clone of Error objects and sparse arrays, getComputedStyle with custom properties and
::before/::after, Workers with XMLHttpRequest, WebSocket and the whole timer/console surface, and character encoding detection for
documents without a declared charset (BOM, meta prescan, the locale default). Every test drives the real NetSurf host build.

Sources: HTML "StructuredSerializeInternal" https://html.spec.whatwg.org/multipage/structured-data.html#structuredserializeinternal ;
CSSOM getComputedStyle https://drafts.csswg.org/cssom/#dom-window-getcomputedstyle ; CSS Variables 1 https://www.w3.org/TR/css-variables-1/ ;
HTML workers https://html.spec.whatwg.org/multipage/workers.html ; XHR Standard https://xhr.spec.whatwg.org/ ; Console Standard
https://console.spec.whatwg.org/ ; HTML "determining the character encoding"
https://html.spec.whatwg.org/multipage/parsing.html#determining-the-character-encoding and Encoding https://encoding.spec.whatwg.org/ .
"""
import http.server
import json
import re
import subprocess
import sys
import threading
import time
import unittest
from pathlib import Path

from tests.host.netsurf import test_browser2 as t2

ROOT = t2.ROOT

WORKER_DIR = ROOT / "sdk/netsurf/worker"
PORT_DIR = ROOT / "sdk/netsurf/port"


class SiteCase(t2.Browser2Case):
    """A Browser2Case with a local HTTP server: self.routes maps a path to (status, content type, bytes, extra headers)."""
    routes = {}

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        case = cls

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *args):
                pass

            def send(self, status, body, ctype="text/plain", extra=()):
                body = body.encode() if isinstance(body, str) else body
                self.send_response(status)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(body)))
                for k, v in extra:
                    self.send_header(k, v)
                self.end_headers()
                self.wfile.write(body)

            def do_POST(self):
                n = int(self.headers.get("Content-Length") or 0)
                raw = self.rfile.read(n) if n else b""
                self.send(200, json.dumps({"method": "POST", "type": self.headers.get("Content-Type"), "body": raw.decode("utf-8", "replace"),
                                           "len": len(raw), "x": self.headers.get("X-Test")}), "application/json")

            def do_GET(self):
                path = self.path.split("?")[0]
                if path == "/slow":
                    time.sleep(1.5)
                    self.send(200, "late")
                elif path in case.routes:
                    status, ctype, body, extra = case.routes[path]
                    self.send(status, body, ctype, extra)
                else:
                    self.send(404, "nope")

        cls.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        cls.web.daemon_threads = True
        threading.Thread(target=cls.web.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.web.shutdown()
        cls.web.server_close()

    def url(self, path):
        return "http://127.0.0.1:%d%s" % (self.web.server_address[1], path)

    def run_page(self, path, wait=1500, env=None, width=320):
        _, log = self.render(None, width, 240, url=self.url(path), wait=wait,
                             env={"CIUKI_NETSURF_FREE_BYTES": str(512 << 20), **(env or {})})
        self.assertNotIn("Uncaught error in JS", log)
        return log

    def results(self, log, tag):
        """TAG:name value lines written by the page with console.error."""
        return {m.group(1): m.group(2) for m in re.finditer(tag + r":(\S+) ([^\n]*)", log)}


# --------------------------------------------------------------------------------------------------------------------------
class StructuredCloneTests(SiteCase):
    PAGE = r"""<!doctype html><html><head><meta charset="utf-8"></head><body><script>
function T(n, v) { console.error("SC:" + n + " " + v); }
function t(n, f) { try { var r = f(); T(n, r === true ? "ok" : "FAIL " + r); } catch (e) { T(n, "EXC " + e + " " + (e && e.stack)); } }
function dce(f) { try { f(); } catch (e) { return e.name === "DataCloneError" && e.code === 25 && e instanceof DOMException; } return "no throw"; }
t("sparse-array", function () { var a = [1, , 3]; a.extra = 5; var c = structuredClone(a); return Array.isArray(c) && c.length === 3 && !(1 in c) && c[0] === 1 && c[2] === 3 && c.extra === 5 && c !== a && Object.keys(c).join() === "0,2,extra"; });
t("sparse-large-hole", function () { var a = []; a[50] = 1; var c = structuredClone(a); return c.length === 51 && Object.keys(c).join() === "50"; });
t("dense-array-undefined", function () { var c = structuredClone([undefined, 2]); return 0 in c && c[0] === undefined && c.length === 2; });
t("error", function () { var e = new RangeError("boom", { cause: { a: 1 } }); e.extra = 1; var c = structuredClone(e); return c instanceof RangeError && c !== e && c.name === "RangeError" && c.message === "boom" && c.cause.a === 1 && !("extra" in c) && typeof c.stack === "string" && Object.keys(c).length === 0; });
t("error-names", function () { var ok = true; ["Error", "EvalError", "RangeError", "ReferenceError", "SyntaxError", "TypeError", "URIError"].forEach(function (n) { var c = structuredClone(new self[n]("m")); ok = ok && Object.getPrototypeOf(c) === self[n].prototype && c.message === "m"; }); return ok; });
t("error-custom-name", function () { var e = new TypeError("t"); e.name = "Custom"; var c = structuredClone(e); return Object.getPrototypeOf(c) === Error.prototype && c.name === "Error" && c.message === "t"; });
t("error-subclass", function () { class MyError extends Error { constructor(m) { super(m); this.name = "MyError"; } } var c = structuredClone(new MyError("x")); return Object.getPrototypeOf(c) === Error.prototype && c.message === "x"; });
t("error-no-message", function () { var c = structuredClone(new Error()); return !Object.prototype.hasOwnProperty.call(c, "message"); });
t("error-accessor-message", function () { var e = new Error("a"); Object.defineProperty(e, "message", { get: function () { return "z"; } }); return !Object.prototype.hasOwnProperty.call(structuredClone(e), "message"); });
t("error-shared", function () { var e = new TypeError("t"), c = structuredClone({ a: e, b: e, l: [e] }); return c.a === c.b && c.l[0] === c.a && c.a instanceof TypeError; });
t("error-cause-cycle", function () { var e = new Error("loop"); e.cause = e; var c = structuredClone(e); return c.cause === c; });
t("dom-exception", function () { var c = structuredClone(new DOMException("m", "AbortError")); return c instanceof DOMException && c.name === "AbortError" && c.message === "m" && c.code === 20; });
t("cycle", function () { var o = { n: 1 }; o.me = o; o.arr = [o]; var c = structuredClone(o); return c.me === c && c.arr[0] === c && c !== o; });
t("regexp-cycle", function () { var o = { r: /a+/gi }; o.me = o; var c = structuredClone(o); return c.me === c && c.r.source === "a+" && c.r.flags === "gi" && c.r.lastIndex === 0; });
t("types", function () { var v = { d: new Date(5), r: /a+/gi, m: new Map([[1, { x: 1 }]]), s: new Set([1, "a"]), bi: 12n, b: new Boolean(false), n: new Number(3), st: new String("hi"), u: undefined, nn: null, nan: NaN, mz: -0, ta: new Float64Array([1.5]), ab: new Uint8Array([1, 2]).buffer, dv: new DataView(new ArrayBuffer(8), 2, 4) };
  var c = structuredClone(v); return c.d.getTime() === 5 && c.r.flags === "gi" && c.m.get(1).x === 1 && c.s.has("a") && c.bi === 12n && c.b instanceof Boolean && c.n.valueOf() === 3 && c.st.valueOf() === "hi" && "u" in c && c.nn === null && Number.isNaN(c.nan) && Object.is(c.mz, -0) && c.ta[0] === 1.5 && new Uint8Array(c.ab)[1] === 2 && c.dv.byteOffset === 2 && c.dv.byteLength === 4; });
t("shared-buffer", function () { var b = new ArrayBuffer(4), c = structuredClone({ a: new Uint8Array(b), b: new Uint16Array(b) }); return c.a.buffer === c.b.buffer && c.a.buffer !== b; });
t("transfer", function () { var b = new Uint8Array([9, 8]).buffer, c = structuredClone({ b: b }, { transfer: [b] }); return b.byteLength === 0 && new Uint8Array(c.b)[0] === 9; });
t("transfer-view", function () { var b = new ArrayBuffer(8), v = new Uint8Array(b, 2, 4); v[0] = 7; var c = structuredClone(v, { transfer: [b] }); return c.byteOffset === 2 && c.length === 4 && c[0] === 7 && b.byteLength === 0; });
t("transfer-duplicate", function () { var b = new ArrayBuffer(2); return dce(function () { structuredClone(b, { transfer: [b, b] }); }); });
t("blob-file", function () { var c = structuredClone({ b: new Blob(["hi"], { type: "text/plain" }), f: new File(["x"], "a.txt", { lastModified: 5 }) }); return c.b instanceof Blob && c.b.size === 2 && c.b.type === "text/plain" && c.f instanceof File && c.f.name === "a.txt" && c.f.lastModified === 5; });
t("class-instance", function () { class A { constructor() { this.x = 1; } get y() { return 2; } } var c = structuredClone(new A()); return Object.getPrototypeOf(c) === Object.prototype && c.x === 1 && !("y" in c); });
t("getter-invoked", function () { var c = structuredClone({ get g() { return 7; } }); return Object.getOwnPropertyDescriptor(c, "g").value === 7; });
t("proto-key", function () { var c = structuredClone(JSON.parse('{"__proto__":{"x":1},"a":2}')); return Object.getPrototypeOf(c) === Object.prototype && Object.prototype.hasOwnProperty.call(c, "__proto__") && c.a === 2; });
t("throws-function", function () { return dce(function () { structuredClone({ f: function () { } }); }); });
t("throws-symbol", function () { return dce(function () { structuredClone(Symbol("s")); }) && dce(function () { structuredClone(Object(Symbol("s"))); }); });
t("throws-promise-weakmap", function () { return dce(function () { structuredClone(Promise.resolve()); }) && dce(function () { structuredClone(new WeakMap()); }); });
t("throws-node-window", function () { return dce(function () { structuredClone({ n: document.body }); }) && dce(function () { structuredClone(window); }) && dce(function () { structuredClone(new Headers()); }); });
t("no-argument", function () { try { structuredClone(); } catch (e) { return e instanceof TypeError; } return "no throw"; });
// the same code in a worker, both ways
var w = new Worker("/w/clone.js"), er = new RangeError("from page", { cause: "why" }), sp = [1, , 3], big = { e: er, sp: sp, m: new Map([["k", new TypeError("in map")]]), cyc: null };
big.cyc = big; big.r = /x/g;
w.onmessage = function (ev) {
  var d = ev.data;
  if (d.kind === "report") T("worker-received", d.text);
  else if (d.kind === "echo") {
    var v = d.value;
    T("worker-echo", v.e instanceof RangeError && v.e.message === "from page" && v.e.cause === "why" && v.sp.length === 3 && !(1 in v.sp) && v.m.get("k") instanceof TypeError && v.cyc === v && v.r.source === "x" ? "ok" : "FAIL " + JSON.stringify(Object.keys(v)));
  } else if (d.kind === "made") {
    var x = d.value;
    T("worker-made", x.err instanceof SyntaxError && x.err.message === "from worker" && x.err.cause === 42 && x.sparse.length === 6 && !(0 in x.sparse) && x.sparse[2] === 5 && Object.keys(x.sparse).join() === "2" && x.custom.constructor === Error ? "ok" : "FAIL " + JSON.stringify(d.value));
  } else if (d.kind === "errors") T("worker-throws", d.text);
};
w.postMessage({ cmd: "go", value: big });
</script></body></html>"""

    WORKER = r"""onmessage = function (e) {
  var d = e.data, v = d.value;
  postMessage({ kind: "report", text: [v.e instanceof RangeError, v.e.message, v.e.cause, v.sp.length, (1 in v.sp), v.m.get("k") instanceof TypeError, v.cyc === v].join() });
  postMessage({ kind: "echo", value: v });
  var custom = new Error("c"); custom.name = "Custom";
  var sp = [, , 5]; sp.length = 6;
  postMessage({ kind: "made", value: { err: new SyntaxError("from worker", { cause: 42 }), sparse: sp, custom: custom } });
  var r = [];
  [function () { postMessage(function () { }); }, function () { postMessage(Symbol("s")); }, function () { structuredClone(new WeakMap()); }].forEach(function (f) {
    try { f(); r.push("no throw"); } catch (e) { r.push(e.name + ":" + e.code + ":" + (e instanceof DOMException)); }
  });
  postMessage({ kind: "errors", text: r.join() });
};"""

    @classmethod
    def setUpClass(cls):
        cls.routes = {"/clone.html": (200, "text/html", cls.PAGE, ()), "/w/clone.js": (200, "text/javascript", cls.WORKER, ())}
        super().setUpClass()

    def test_page_and_worker(self):
        """HTML structured clone: Error objects (the seven names, message, stack, cause, shared and cyclic), sparse arrays keep their
        holes, transfer, Blob/File/DOMException, DataCloneError for functions, symbols, promises and platform objects; the same
        both ways through a worker (Error and sparse arrays no longer fail, a RegExp may sit in a cycle)."""
        log = self.run_page("/clone.html", wait=3000)
        r = self.results(log, "SC")
        wanted = ["sparse-array", "sparse-large-hole", "dense-array-undefined", "error", "error-names", "error-custom-name", "error-subclass", "error-no-message",
                  "error-accessor-message", "error-shared", "error-cause-cycle", "dom-exception", "cycle", "regexp-cycle", "types", "shared-buffer",
                  "transfer", "transfer-view", "transfer-duplicate", "blob-file", "class-instance", "getter-invoked", "proto-key", "throws-function",
                  "throws-symbol", "throws-promise-weakmap", "throws-node-window", "no-argument", "worker-echo", "worker-made"]
        bad = {k: r.get(k) for k in wanted if r.get(k) != "ok"}
        self.assertEqual(bad, {}, log[-2500:])
        self.assertEqual(r.get("worker-received"), "true,from page,why,3,false,true,true")
        self.assertEqual(r.get("worker-throws"), "DataCloneError:25:true,DataCloneError:25:true,DataCloneError:25:true")
        print("PASS Structured clone: %d checks in the page and through a worker" % (len(wanted) + 2), flush=True)

    def test_embedded_blocks_match(self):
        """The structured clone and XMLHttpRequest blocks are single-sourced in sdk/netsurf/worker: web.js carries them verbatim (two
        spaces deeper) and the generated js_worker_prelude.inc is up to date."""
        web = (ROOT / "build/external/netsurf-host/source/netsurf/content/handlers/javascript/duktape/web.js").read_text()
        for name in ("structured_clone.js", "xhr.js"):
            block = (WORKER_DIR / name).read_text().rstrip("\n")
            indented = "\n".join(("  " + l if l else l) for l in block.split("\n"))
            self.assertIn(indented, web, name + " differs from its copy in web.js")
        generated = subprocess.run([sys.executable, "-I", str(ROOT / "sdk/netsurf/gen_worker_prelude.py")], capture_output=True, text=True, check=True).stdout
        self.assertEqual(generated, (PORT_DIR / "js_worker_prelude.inc").read_text(), "run gen_worker_prelude.py")
        print("PASS Embedded blocks: web.js and js_worker_prelude.inc carry structured_clone.js and xhr.js verbatim", flush=True)


# --------------------------------------------------------------------------------------------------------------------------
class ComputedStyleTests(SiteCase):
    PAGE = r"""<!doctype html><html><head><meta charset="utf-8"><style>
:root{--root:  10px 20px ;--str:"a b";--fn:calc(1px + 2px);--u:url(x.png);--h:#fff;--n:1.50;--pc:50%;--ref:var(--root) var(--missing,z);--cyc-a:var(--cyc-b);--cyc-b:var(--cyc-a);--empty:;--Case:upper;--inh:inherited}
#a{--own:red;--root:override;color:var(--own)}
#a::before{content:"x";--pb:1;color:blue;display:block;width:30px;height:10px;padding:2px}
#a::after{content:none}
#c::before{content:"c";display:inline-block}
#b{display:none;--hid:42}
#e{--inh:reset;--inh2:var(--inh)}
@media (max-width: 100px) { :root { --root: narrow } }
</style></head><body><div id=a>A<span id=child></span></div><div id=b>B</div><div id=c>C</div><div id=d>D</div><div id=e><i id=ei>x</i></div><script>
function T(n, v) { console.error("CS:" + n + " " + v); }
function $(i) { return document.getElementById(i); }
setTimeout(function () {
  var s = getComputedStyle($("a")), r = getComputedStyle(document.documentElement);
  T("root", JSON.stringify([r.getPropertyValue("--root"), r.getPropertyValue("--str"), r.getPropertyValue("--fn"), r.getPropertyValue("--u"), r.getPropertyValue("--h"), r.getPropertyValue("--n"),
    r.getPropertyValue("--pc"), r.getPropertyValue("--ref"), r.getPropertyValue("--cyc-a"), r.getPropertyValue("--empty"), r.getPropertyValue("--Case"), r.getPropertyValue("--case"), r.getPropertyValue("--none")]));
  T("own", JSON.stringify([s.getPropertyValue("--own"), s.getPropertyValue("--root"), s.getPropertyValue("--str"), s["--own"], s.color, s.getPropertyValue("color")]));
  var names = []; for (var i = 0; i < s.length; i++) if (s.item(i).indexOf("--") === 0) names.push(s.item(i));
  T("list", names.join(","));
  T("order", (s.item(0).indexOf("--") !== 0) + ":" + (s.item(s.length - 1) === names[names.length - 1]) + ":" + (s.item(s.length) === ""));
  T("hidden", getComputedStyle($("b")).getPropertyValue("--hid") + "|" + getComputedStyle($("b")).display);
  T("inherit", JSON.stringify([getComputedStyle($("child")).getPropertyValue("--own"), getComputedStyle($("child")).getPropertyValue("--root"), getComputedStyle($("ei")).getPropertyValue("--inh"), getComputedStyle($("ei")).getPropertyValue("--inh2"), getComputedStyle($("d")).getPropertyValue("--inh")]));
  var pb = getComputedStyle($("a"), "::before"), pc = getComputedStyle($("a"), ":before"), pa = getComputedStyle($("a"), "::after"), pn = getComputedStyle($("d"), "::before"), pne = getComputedStyle($("d"), ":after");
  T("before", JSON.stringify([pb.content, pb.display, pb.color, pb.width, pb.height, pb.paddingTop, pb.getPropertyValue("--pb"), pb.getPropertyValue("--own"), pb.getPropertyValue("--root"), pc.content, pc.color]));
  T("after", JSON.stringify([pa.content, pa.display]));
  T("no-rule", JSON.stringify([pn.content, pn.display, pn.color, pn.width, pn.backgroundColor, pn.getPropertyValue("--root"), pne.content]));
  T("generated", JSON.stringify([getComputedStyle($("c"), "::before").content, getComputedStyle($("c"), "::before").display]));
  var bad = getComputedStyle($("a"), "::bogus"), sl = getComputedStyle($("a"), "::slotted(x)"), nocolon = getComputedStyle($("a"), "before"), empty = getComputedStyle($("a"), ""), nul = getComputedStyle($("a"), null);
  T("unsupported", JSON.stringify([bad.length, bad.color, bad.getPropertyValue("--root"), sl.length, nocolon.color, empty.color, nul.color, getComputedStyle($("a"), "::first-line").length]));
  T("keys", JSON.stringify([Object.keys(s).length >= s.length, "--own" in s, "--zzz" in s, s.getPropertyValue("--own").length]));
  var ro = ""; try { s.setProperty("--own", "x"); } catch (e) { ro = e.name; } T("readonly", ro);
  T("element-vs-pseudo", JSON.stringify([getComputedStyle($("a")).color, pb.color, s.getPropertyValue("--pb")]));
}, 300);
</script></body></html>"""

    @classmethod
    def setUpClass(cls):
        cls.routes = {"/cs.html": (200, "text/html", cls.PAGE, ())}
        super().setUpClass()

    def test_custom_properties_and_pseudo_elements(self):
        """getComputedStyle (CSSOM 7.2) answers custom properties (CSS Variables 1: computed value with var() substituted, case-sensitive
        names, inherited, cycles guaranteed-invalid so absent, an empty value is valid) also for an element without a box, and the
        styles of ::before and ::after (the single-colon forms too, content normal computes to none, unsupported pseudo strings and
        ::first-line give an empty declaration)."""
        log = self.run_page("/cs.html")
        r = self.results(log, "CS")
        self.assertEqual(json.loads(r["root"]), ["10px 20px", "\"a b\"", "calc(1px + 2px)", "url(x.png)", "#fff", "1.50", "50%", "10px 20px z", "", "", "upper", "", ""])
        self.assertEqual(json.loads(r["own"]), ["red", "override", "\"a b\"", "red", "rgb(255, 0, 0)", "rgb(255, 0, 0)"])
        self.assertEqual(r["list"], "--Case,--empty,--fn,--h,--inh,--n,--own,--pc,--ref,--root,--str,--u")
        self.assertEqual(r["order"], "true:true:true")
        self.assertEqual(r["hidden"], "42|none")
        self.assertEqual(json.loads(r["inherit"]), ["red", "override", "reset", "reset", "inherited"])
        self.assertEqual(json.loads(r["before"]), ["\"x\"", "block", "rgb(0, 0, 255)", "30px", "10px", "2px", "1", "red", "override", "\"x\"", "rgb(0, 0, 255)"])
        self.assertEqual(json.loads(r["after"]), ["none", "inline"])
        self.assertEqual(json.loads(r["no-rule"]), ["none", "inline", "rgb(0, 0, 0)", "auto", "rgba(0, 0, 0, 0)", "10px 20px", "none"])
        self.assertEqual(json.loads(r["generated"]), ["\"c\"", "inline-block"])
        self.assertEqual(json.loads(r["unsupported"]), [0, "", "", 0, "rgb(255, 0, 0)", "rgb(255, 0, 0)", "rgb(255, 0, 0)", 0])
        self.assertEqual(json.loads(r["keys"]), [True, True, False, 3])
        self.assertEqual(r["readonly"], "NoModificationAllowedError")
        self.assertEqual(json.loads(r["element-vs-pseudo"]), ["rgb(255, 0, 0)", "rgb(0, 0, 255)", ""])
        print("PASS getComputedStyle: custom properties (own, inherited, substituted, cyclic, empty, hidden element) and ::before/::after", flush=True)

    def test_custom_properties_follow_media_queries(self):
        """A custom property inside a media rule is computed when the rule matches (a narrow window) and not otherwise."""
        wide = self.results(self.run_page("/cs.html"), "CS")
        narrow = self.results(self.run_page("/cs.html", width=90), "CS")
        self.assertEqual(json.loads(wide["root"])[0], "10px 20px")
        self.assertEqual(json.loads(narrow["root"])[0], "narrow")
        self.assertEqual(json.loads(narrow["own"])[1], "override")


# --------------------------------------------------------------------------------------------------------------------------
class WorkerScopeTests(SiteCase):
    PAGE = r"""<!doctype html><html><head><meta charset="utf-8"></head><body><script>
function T(n, v) { console.error("WS5:" + n + " " + v); }
/* the page's console shows log, info and debug only on request: the worker's lines are forwarded to console.error with their level */
var out = console.error;
["log", "info", "debug", "warn", "error"].forEach(function (k) { Object.defineProperty(console, k, { configurable: true, writable: true, value: function (m) { out.call(console, "WCON " + k + " " + m); } }); });
var w = new Worker("/w/scope.js");
w.onmessage = function (e) { var d = e.data; if (d && d.t) T(d.t, d.v); };
w.onerror = function (e) { T("page-onerror", e.message); e.preventDefault(); };
w.postMessage({ cmd: "go" });
</script></body></html>"""

    WORKER = r"""function r(t, v) { postMessage({ t: t, v: v }); }
var WS = "ws://127.0.0.1:@WS@";
onmessage = function (e) {
  // --- XMLHttpRequest
  var x = new XMLHttpRequest(), seq = [];
  ["readystatechange", "loadstart", "progress", "load", "loadend"].forEach(function (t) { x.addEventListener(t, function () { seq.push(t === "readystatechange" ? "rs" + x.readyState : t); }); });
  x.open("GET", "/x/hdr"); seq.length = 0;
  x.onloadend = function () { r("xhr-get", JSON.stringify([x.status, x.statusText, x.responseText, x.getResponseHeader("x-two"), x.getResponseHeader("set-cookie"), /x-one: 1/.test(x.getAllResponseHeaders()), x.responseURL.slice(-6), seq.join()])); };
  x.send();
  var p = new XMLHttpRequest(); p.open("POST", "/echo"); p.setRequestHeader("X-Test", "w"); p.setRequestHeader("Content-Type", "text/x-demo"); p.responseType = "json";
  p.onload = function () { r("xhr-post", JSON.stringify([p.response.method, p.response.body, p.response.x, p.response.type])); }; p.send("body!");
  var bl = new XMLHttpRequest(); bl.open("GET", "/x/bin"); bl.responseType = "blob"; bl.onload = function () { bl.response.arrayBuffer().then(function (ab) { r("xhr-blob", [bl.response instanceof Blob, bl.response.type, Array.from(new Uint8Array(ab)).join()].join()); }); }; bl.send();
  var ab = new XMLHttpRequest(); ab.open("GET", "/x/bin"); ab.responseType = "arraybuffer"; ab.onload = function () { r("xhr-ab", ab.response.byteLength + ":" + new Uint8Array(ab.response)[3]); }; ab.send();
  var l1 = new XMLHttpRequest(); l1.open("GET", "/x/l1"); l1.onload = function () { r("xhr-latin1", l1.responseText.charCodeAt(3).toString(16)); }; l1.send();
  var ne = new XMLHttpRequest(); ne.open("GET", "http://127.0.0.1:1/x"); ne.onerror = function () { r("xhr-error", [ne.status, ne.readyState, ne.responseText.length].join()); }; ne.send();
  var nf = new XMLHttpRequest(); nf.open("GET", "/x/nothing"); nf.onload = function () { r("xhr-404", nf.status + ":" + nf.responseText); }; nf.send();
  var to = new XMLHttpRequest(); to.open("GET", "/slow"); to.timeout = 300; to.ontimeout = function () { r("xhr-timeout", to.readyState + ":" + to.status); }; to.send();
  var ao = new XMLHttpRequest(), ev = []; ao.open("GET", "/slow"); ao.onabort = function () { ev.push("abort" + ao.readyState); }; ao.onload = function () { ev.push("load"); }; ao.send();
  setTimeout(function () { ao.abort(); r("xhr-abort", ev.join() + ":" + ao.readyState); }, 100);
  try { var s = new XMLHttpRequest(); s.open("GET", "/x/lib", false); s.send(); r("xhr-sync", s.status + ":" + s.responseText + ":" + s.readyState); } catch (ex) { r("xhr-sync", "EXC " + ex.name); }
  var st = []; try { new XMLHttpRequest().send(); } catch (ex) { st.push(ex.name); } try { var q = new XMLHttpRequest(); q.open("GET", "/x"); q.setRequestHeader("Bad Name", "x"); } catch (ex) { st.push(ex.name); }
  try { var q2 = new XMLHttpRequest(); q2.responseType = "document"; st.push(q2.responseType === "" ? "doc-ignored" : "doc-set"); } catch (ex) { st.push(ex.name); }
  r("xhr-errors", st.join());
  // --- WebSocket through the page
  var ws = new WebSocket(WS + "/echo"), log = [];
  ws.binaryType = "arraybuffer";
  ws.onopen = function () { log.push("open:" + ws.readyState); ws.send("hello"); ws.send(new Uint8Array([1, 2, 3])); ws.send(new Blob(["blob!"])); };
  ws.onmessage = function (m) {
    log.push(typeof m.data === "string" ? "text:" + m.data : "bin:" + Array.from(new Uint8Array(m.data)).join("."));
    if (log.length === 4) ws.close(1000, "done");
  };
  ws.onclose = function (c) { log.push("close:" + c.code + ":" + c.reason + ":" + c.wasClean + ":" + ws.readyState); r("ws-echo", log.join("|")); };
  var bad = new WebSocket("ws://127.0.0.1:1/none"), evs = []; bad.onerror = function () { evs.push("error"); }; bad.onclose = function (c) { evs.push("close:" + c.code + ":" + c.wasClean); r("ws-refused", evs.join()); };
  var pr = new WebSocket(WS + "/proto", ["chat1", "chat2"]), got = []; pr.onmessage = function (m) { got.push(m.data); if (got.length === 2) { r("ws-proto", pr.protocol + "|" + got.join("|")); pr.close(); } };
  var blobws = new WebSocket(WS + "/echo"); blobws.onopen = function () { blobws.send(new Uint8Array([7, 8])); }; blobws.onmessage = function (m) { r("ws-blob", (m.data instanceof Blob) + ":" + m.data.size + ":" + blobws.binaryType); blobws.close(); };
  var v = []; try { new WebSocket("http://@HOST@/x#frag"); } catch (ex) { v.push(ex.name); } try { new WebSocket("ftp://x/y"); } catch (ex) { v.push(ex.name); } try { new WebSocket(WS + "/echo", ["a", "a"]); } catch (ex) { v.push(ex.name); } try { new WebSocket(); } catch (ex) { v.push(ex.name); }
  try { var cl = new WebSocket(WS + "/echo"); cl.send("x"); } catch (ex) { v.push(ex.name); } try { cl.close(1001); } catch (ex) { v.push(ex.name); } cl.close();
  r("ws-validation", v.join());
  // --- timers (HTML 8.6)
  var order = [], id1 = setTimeout(function (a, b) { order.push("t" + a + b); }, 0, 1, 2), n = 0;
  var iv = setInterval(function () { order.push("i"); if (++n === 2) { clearInterval(iv); r("timers", order.join() + ":" + typeof id1); } }, 5);
  var cleared = setTimeout(function () { r("timers-cleared", "FAIL"); }, 10); clearTimeout(cleared); clearInterval(cleared); clearTimeout(12345); clearTimeout(undefined);
  var s1 = setTimeout("self.strHandler = (self.strHandler || 0) + 1", 1); setTimeout(function () { r("timer-string", self.strHandler); }, 40);
  var ids = [setTimeout(function () { }, 100000), setTimeout(function () { }, 100000)]; r("timer-ids", (ids[1] > ids[0]) + ":" + (ids[0] > 0) + ":" + Number.isInteger(ids[0])); ids.forEach(clearTimeout);
  var nest = [], t0 = performance.now(), depth = 0;
  (function again() { nest.push(performance.now() - t0); if (++depth < 9) setTimeout(again, 0); else r("timer-nesting", (nest[8] - nest[5] >= 8) + ":" + nest.length); })();
  try { setTimeout(); } catch (ex) { r("timer-noarg", ex.name); }
  try { setInterval(); } catch (ex) { r("interval-noarg", ex.name); }
  // --- console (Console Standard): the page's console shows each line
  console.error("CON a %s b %d %i %f %% %o end", "S", "42.5", "42.9", "1.5", [1]); console.group("G1"); console.error("CON in1"); console.group(); console.error("CON in2"); console.groupEnd(); console.groupEnd(); console.error("CON out");
  console.count(); console.count(); console.count("x"); console.countReset(); console.count(); console.countReset("nope");
  console.assert(true, "no"); console.assert(false, "CON asserted %s", "yes"); console.assert(false);
  console.time("T"); console.time("T"); console.timeLog("T", "extra"); console.timeEnd("T"); console.timeEnd("T"); console.timeLog();
  console.table([{ a: 1, b: 2 }, { a: 3 }]); console.table([4, 5]); console.table("x"); console.dir({ k: 1 }); console.dirxml({ x: 1 }); console.trace("CON tr"); console.warn("CON w"); console.info("CON i"); console.debug("CON d");
  console.clear();
  var names = ["assert", "clear", "count", "countReset", "debug", "dir", "dirxml", "error", "group", "groupCollapsed", "groupEnd", "info", "log", "table", "time", "timeEnd", "timeLog", "trace", "warn"];
  r("console-api", names.filter(function (k) { return typeof console[k] !== "function"; }).join() + "|" + Object.prototype.toString.call(console));
  // --- the rest of the scope
  var et = new EventTarget(), got2 = [], h = function (ev) { got2.push(ev.type + ":" + (ev.target === et) + ":" + (ev.currentTarget === et)); };
  et.addEventListener("x", h); et.addEventListener("x", h); et.addEventListener("y", { handleEvent: function () { got2.push("obj"); } }, { once: true });
  et.dispatchEvent(new Event("x")); et.dispatchEvent(new Event("y")); et.dispatchEvent(new Event("y")); et.removeEventListener("x", h); et.dispatchEvent(new Event("x"));
  var stop = new EventTarget(), s2 = []; stop.addEventListener("z", function (ev) { s2.push(1); ev.stopImmediatePropagation(); }); stop.addEventListener("z", function () { s2.push(2); }); stop.dispatchEvent(new Event("z"));
  r("eventtarget", got2.join() + "|" + s2.join());
  var errs = []; addEventListener("error", function (ev) { errs.push(ev.message + ":" + (ev instanceof ErrorEvent) + ":" + (ev.error instanceof Error)); ev.preventDefault(); });
  reportError(new Error("reported")); r("reporterror", errs.join());
  r("globals", ["EventTarget", "Event", "MessageEvent", "ErrorEvent", "CloseEvent", "ProgressEvent", "XMLHttpRequest", "WebSocket", "Blob", "File", "reportError", "queueMicrotask", "structuredClone", "setTimeout", "setInterval", "clearTimeout", "clearInterval", "importScripts", "fetch", "atob", "btoa", "TextEncoder", "TextDecoder", "URL", "performance", "crypto", "navigator", "location"].filter(function (k) { return typeof self[k] === "undefined"; }).join());
  importScripts("/x/lib"); r("import", self.lib);
};"""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        t2.WebApiTests.start_ws_server.__func__(cls)
        cls.routes = {
            "/scope.html": (200, "text/html", cls.PAGE, ()),
            "/w/scope.js": (200, "text/javascript", cls.WORKER.replace("@WS@", str(cls.ws_port)).replace("@HOST@", "127.0.0.1:%d" % cls.web.server_address[1]), ()),
            "/x/hdr": (200, "text/plain; charset=utf-8", "héllo".encode("utf-8"), [("X-One", "1"), ("X-Two", "a"), ("X-Two", "b"), ("Set-Cookie", "k=v")]),
            "/x/bin": (200, "application/octet-stream", bytes([0, 1, 2, 255]), ()),
            "/x/l1": (200, "text/plain; charset=iso-8859-1", b"caf\xe9", ()),
            "/x/lib": (200, "text/javascript", "self.lib = 7;", ()),
        }

    @classmethod
    def tearDownClass(cls):
        cls.ws_server.shutdown()
        cls.ws_server.server_close()
        super().tearDownClass()

    def test_xhr_websocket_timers_console(self):
        """A dedicated Worker has XMLHttpRequest (events, headers, response types, timeout, abort, errors, a synchronous GET), WebSocket
        (through the page: text, binary, Blob, subprotocols, close codes, refusal, validation), timers with the HTML nesting rules, the
        whole console namespace (format specifiers, groups, counters, timers, table), EventTarget, reportError and importScripts."""
        log = self.run_page("/scope.html", wait=5500)
        r = self.results(log, "WS5")
        self.assertEqual(json.loads(r["xhr-get"]), [200, "OK", "héllo", "a, b", None, True, "/x/hdr",
                                                    "loadstart,rs2,rs3,progress,rs4,load"])
        self.assertEqual(json.loads(r["xhr-post"]), ["POST", "body!", "w", "text/x-demo"])
        self.assertEqual(r["xhr-blob"], "true,application/octet-stream,0,1,2,255")
        self.assertEqual(r["xhr-ab"], "4:255")
        self.assertEqual(r["xhr-latin1"], "e9")
        self.assertEqual(r["xhr-error"], "0,4,0")
        self.assertEqual(r["xhr-404"], "404:nope")
        self.assertEqual(r["xhr-timeout"], "4:0")
        self.assertEqual(r["xhr-abort"], "abort4:0")
        self.assertEqual(r["xhr-sync"], "200:self.lib = 7;:4")
        self.assertEqual(r["xhr-errors"], "InvalidStateError,SyntaxError,doc-ignored")
        self.assertEqual(r["ws-echo"], "open:1|text:hello|bin:1.2.3|bin:98.108.111.98.33|close:1000:done:true:3")
        self.assertEqual(r["ws-refused"], "error,close:1006:false")
        self.assertEqual(r["ws-proto"], "chat2|origin:http://127.0.0.1:%d|cookie:" % self.web.server_address[1])
        self.assertEqual(r["ws-blob"], "true:2:blob")
        self.assertEqual(r["ws-validation"], "SyntaxError,SyntaxError,SyntaxError,TypeError,InvalidStateError,InvalidAccessError")
        self.assertEqual(r["timers"], "t12,i,i:number")
        self.assertNotIn("timers-cleared", r)
        self.assertEqual(r["timer-string"], "1")
        self.assertEqual(r["timer-ids"], "true:true:true")
        self.assertEqual(r["timer-nesting"], "true:9")
        self.assertEqual(r["timer-noarg"], "TypeError")
        self.assertEqual(r["interval-noarg"], "TypeError")
        self.assertEqual(r["console-api"], "|[object console]")
        self.assertEqual(r["eventtarget"], "x:true:true,obj|1")
        self.assertEqual(r["reporterror"], "reported:true:true")
        self.assertEqual(r["globals"], "")
        self.assertEqual(r["import"], "7")
        text = log
        self.assertIn("WCON error CON a S b 42.5 42 1.5 % [1] end", text)
        self.assertRegex(text, r"WCON error {3}CON in1")
        self.assertRegex(text, r"WCON error {5}CON in2")
        self.assertRegex(text, r"WCON error CON out")
        self.assertEqual(re.findall(r"WCON log (default: \d|x: \d)", text), ["default: 1", "default: 2", "x: 1", "default: 1"])
        self.assertRegex(text, r"WCON warn Count for 'nope' does not exist")
        self.assertRegex(text, r"WCON error Assertion failed: CON asserted yes")
        self.assertRegex(text, r"WCON error Assertion failed\b(?!:)")
        self.assertNotRegex(text, r"Assertion failed: no\b")
        self.assertRegex(text, r"WCON warn Timer 'T' already exists")
        self.assertRegex(text, r"WCON log T: [0-9.]+ms extra")
        self.assertRegex(text, r"WCON log T: [0-9.]+ms\n")
        self.assertRegex(text, r"WCON warn Timer 'T' does not exist")
        self.assertRegex(text, r"WCON warn Timer 'default' does not exist")
        self.assertIn("WCON log (index) | a | b\n0 | 1 | 2\n1 | 3 | ", text)
        self.assertIn("WCON log (index) | Values\n0 | 4\n1 | 5", text)
        self.assertRegex(text, r'WCON log \{"k":1\}')
        self.assertRegex(text, r"WCON log Trace: CON tr")
        for level, word in (("warn", "CON w"), ("info", "CON i"), ("debug", "CON d")):
            self.assertIn("WCON %s %s" % (level, word), text)
        print("PASS Worker scope: %d checks (XMLHttpRequest, WebSocket via the page, timers, console, EventTarget, reportError, importScripts)"
              % len(r), flush=True)


# --------------------------------------------------------------------------------------------------------------------------
class CharsetTests(SiteCase):
    """HTML "determining the character encoding" for pages that declare none (or declare it late or wrongly): a byte order mark beats
    the transport layer, then the transport charset, then the meta prescan of the first 1024 bytes (with need pragma / got pragma
    and the Encoding standard's labels), then the default of the user's language, windows-1252 for most. The page reports the code
    points of a text node."""
    SCRIPT = (b'<script>var e=document.getElementById("a"),t="",k=e.childNodes,j,o="";for(j=0;j<k.length;j++)t+=(k.item(j).nodeValue||"");'
              b'for(j=0;j<t.length;j++)o+=t.charCodeAt(j).toString(16)+",";console.error("CSET:r "+o);</script>')

    CASES = {}

    @classmethod
    def case(cls, name, header, body, expect, language=""):
        cls.CASES[name] = (header, body, expect, language)

    @classmethod
    def setUpClass(cls):
        S = cls.SCRIPT
        c = cls.case
        # --- no declaration: windows-1252 (the Encoding standard's windows-1252 table, 0x80-0x9f included)
        c("none-c1", "text/html", b"<!doctype html><p id=a>\x80\xe9\x93\x9f</p>" + S, "20ac,e9,201c,178,")
        c("none-utf8-bytes", "text/html", b"<!doctype html><p id=a>\xc3\xa9</p>" + S, "c3,a9,")
        c("none-undefined-bytes", "text/html", b"<!doctype html><p id=a>\x81\x8d\x8f\x90\x9d</p>" + S, "81,8d,8f,90,9d,")
        c("none-entity", "text/html", b"<!doctype html><p id=a>a&eacute;&euro;</p>" + S, "61,e9,20ac,")
        # --- byte order marks beat everything
        c("bom-utf8-over-header", "text/html; charset=iso-8859-1", b"\xef\xbb\xbf<!doctype html><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("bom-utf8-over-meta", "text/html", b"\xef\xbb\xbf<!doctype html><meta charset=windows-1252><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("bom-utf16le", "text/html", b"\xff\xfe" + ("<!doctype html><p id=a>é€\U0001f600</p>".encode("utf-16le")) + S.decode().encode("utf-16le"), "e9,20ac,d83d,de00,")
        c("bom-utf16be-over-header", "text/html; charset=utf-8", b"\xfe\xff" + ("<!doctype html><p id=a>é€</p>".encode("utf-16be")) + S.decode().encode("utf-16be"), "e9,20ac,")
        # --- the transport layer
        c("header-utf8-over-meta", "text/html; charset=utf-8", b"<!doctype html><meta charset=windows-1252><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("header-iso88591-is-1252", "text/html; charset=iso-8859-1", b"<!doctype html><p id=a>\x80</p>" + S, "20ac,")
        c("header-ascii-is-1252", "text/html; charset=us-ascii", b"<!doctype html><p id=a>\x80</p>" + S, "20ac,")
        c("header-label-case-space", "text/html; charset=\" UTF-8 \"", b"<!doctype html><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("header-unknown-uses-prescan", "text/html; charset=bogus", b"<!doctype html><meta charset=utf-8><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("header-unknown-uses-default", "text/html; charset=bogus", b"<!doctype html><p id=a>\x80</p>" + S, "20ac,")
        c("header-undecodable-uses-prescan", "text/html; charset=shift_jis", b"<!doctype html><meta charset=utf-8><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("header-windows1251", "text/html; charset=windows-1251", b"<!doctype html><p id=a>\xc0\xff</p>" + S, "410,44f,")
        c("header-iso88592", "text/html; charset=iso-8859-2", b"<!doctype html><p id=a>\xa1\xb1</p>" + S, "104,105,")
        # --- the meta prescan
        c("meta-charset", "text/html", b"<!doctype html><meta charset=utf-8><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("meta-charset-spaced-quoted-upper", "text/html", b"<!doctype html><META\nCHARSET\n=\n'UTF-8'><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("meta-http-equiv", "text/html", b'<!doctype html><meta http-equiv="Content-Type" content="text/html; charset=utf-8"><p id=a>\xc3\xa9</p>' + S, "e9,")
        c("meta-http-equiv-order", "text/html", b'<!doctype html><meta content="text/html; charset=utf-8" http-equiv=content-type><p id=a>\xc3\xa9</p>' + S, "e9,")
        c("meta-content-quotes", "text/html", b"<!doctype html><meta http-equiv=content-type content=\"text/html;charset = 'utf-8'\"><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("meta-content-without-pragma", "text/html", b'<!doctype html><meta content="text/html; charset=utf-8"><p id=a>\xc3\xa9</p>' + S, "c3,a9,")
        c("meta-charset-needs-no-pragma", "text/html", b'<!doctype html><meta http-equiv=refresh charset=utf-8><p id=a>\xc3\xa9</p>' + S, "e9,")
        c("meta-first-attribute-wins", "text/html", b"<!doctype html><meta charset=utf-8 charset=windows-1252><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("meta-in-comment-ignored", "text/html", b"<!doctype html><!-- <meta charset=utf-8> --><p id=a>\xc3\xa9</p>" + S, "c3,a9,")
        c("meta-comment-open-close", "text/html", b"<!doctype html><!--><meta charset=utf-8><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("meta-after-1024-bytes", "text/html", b"<!doctype html><!-- " + b"x" * 1100 + b" --><meta charset=utf-8><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("meta-label-latin1", "text/html", b"<!doctype html><meta charset=latin1><p id=a>\x80</p>" + S, "20ac,")
        c("meta-label-ascii", "text/html", b"<!doctype html><meta charset=ascii><p id=a>\x80</p>" + S, "20ac,")
        c("meta-label-iso88599-is-1254", "text/html", b"<!doctype html><meta charset=iso-8859-9><p id=a>\xde\xfe</p>" + S, "15e,15f,")
        c("meta-utf16-means-utf8", "text/html", b"<!doctype html><meta charset=utf-16><p id=a>\xc3\xa9</p>" + S, "e9,")
        c("meta-x-user-defined-is-1252", "text/html", b"<!doctype html><meta charset=x-user-defined><p id=a>\x80</p>" + S, "20ac,")
        c("meta-unknown-label", "text/html", b"<!doctype html><meta charset=nonsense><p id=a>\x80</p>" + S, "20ac,")
        c("meta-undecodable-label", "text/html", b"<!doctype html><meta charset=shift_jis><p id=a>\x80</p>" + S, "20ac,")
        c("meta-windows1251", "text/html", b"<!doctype html><meta charset=windows-1251><p id=a>\xc0</p>" + S, "410,")
        c("meta-in-body-after-text", "text/html", b"<!doctype html><title>t</title><p>x</p><meta charset=utf-8><p id=a>\xc3\xa9</p>" + S, "e9,")
        # --- the language's default encoding (HTML step 9), set by the Internet Options language list
        c("lang-it", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "c0,a1,", "it-IT,en-US")
        c("lang-ru", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "410,40e,", "ru-RU")
        c("lang-el", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "390,2018,", "el")
        c("lang-cs", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "154,2c7,", "cs-CZ")
        c("lang-pl", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "154,104,", "pl")
        c("lang-he", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "5b0,a1,", "he")
        c("lang-ar", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "6c1,60c,", "ar")
        c("lang-ja-undecodable", "text/html", b"<!doctype html><p id=a>\xc0\xa1</p>" + S, "c0,a1,", "ja")
        c("lang-meta-wins", "text/html", b"<!doctype html><meta charset=utf-8><p id=a>\xc3\xa9</p>" + S, "e9,", "ru")
        c("lang-header-wins", "text/html; charset=windows-1252", b"<!doctype html><p id=a>\xc0</p>" + S, "c0,", "ru")
        cls.routes = {"/c/" + n: (200, h, b, ()) for n, (h, b, e, l) in cls.CASES.items()}
        super().setUpClass()

    def test_matrix(self):
        """Every case of the matrix, one browser run each (the language through CIUKI_NETSURF_LANGUAGES)."""
        failures = []
        for name, (header, body, expect, language) in sorted(self.CASES.items()):
            log = self.run_page("/c/" + name, wait=300, env={"CIUKI_NETSURF_LANGUAGES": language})
            got = re.search(r"CSET:r ([0-9a-f,]*)", log)
            if got is None or got.group(1) != expect:
                failures.append("%s: expected %s got %s" % (name, expect, got.group(1) if got else None))
        self.assertEqual(failures, [])
        print("PASS Character encoding detection: %d documents (BOM, header, prescan, language default)" % len(self.CASES), flush=True)

    def test_node_text_with_non_ascii_reaches_scripts_whole(self):
        """DOM strings are handed to scripts by their byte length (the generated bindings used the character count, which truncated
        every non-ASCII value): textContent, nodeValue, attribute values and the class attribute."""
        page = ("<!doctype html><html><head><meta charset=utf-8></head><body><p id=a class='café €' data-x='é€\U0001f600' title='über'>"
                "é€\U0001f600 end</p><script>var e=document.getElementById('a');console.error('NODE:' + [e.textContent, e.firstChild.nodeValue, "
                "e.getAttribute('data-x'), e.title, e.className, e.textContent.length, e.getAttribute('data-x').length].join('|'));"
                "</script></body></html>").encode("utf-8")
        self.routes["/node.html"] = (200, "text/html; charset=utf-8", page, ())
        log = self.run_page("/node.html")
        self.assertIn("NODE:é€\U0001f600 end|é€\U0001f600 end|é€\U0001f600|über|café €|8|4", log)
        print("PASS Non-ASCII DOM strings reach scripts whole", flush=True)


if __name__ == "__main__":
    unittest.main()
