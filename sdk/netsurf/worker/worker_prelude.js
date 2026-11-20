/* fx-browser2-js rounds 4 and 5: the global scope of a dedicated Worker (HTML section 10.2, DedicatedWorkerGlobalScope).
 * Evaluated once in the worker's own QuickJS context before the worker's script. The natives come on `__w` (taken off
 * the global object here): post(valueBytes), setTimer(id, ms, repeat), clearTimer(id), log(level, text), close(),
 * serialize(value) -> ArrayBuffer, deserialize(buffer) -> value, random(n), now(), syncImport(url) -> text.
 * Round 5: messages are cloned by the HTML structured clone (the included block: Error objects and sparse arrays survive),
 * EventTarget, XMLHttpRequest (the included block, over the worker's fetch), WebSocket (a proxy: the page owns the socket),
 * Blob and File, the whole console namespace, timers with the nesting clamp, reportError. Not provided: DOM, IndexedDB,
 * nested Worker. fetch, importScripts, XMLHttpRequest and WebSocket go through the page (the worker has no network stack).
 * The lines "//@include <file>" are replaced by gen_worker_prelude.py with the named file of this folder. */
(function (g) {
  "use strict";
  var w = g.__w, init = g.__winit;
  delete g.__w; delete g.__winit;
  function def(o, k, v) { Object.defineProperty(o, k, { value: v, writable: true, configurable: true, enumerable: false }); }
  def(g, "self", g);
  /* ---- events (DOM section 2.7 EventTarget; HTML 8.1.8 event handler attributes) ---- */
//@include structured_clone.js
  var SC = makeStructuredClone(g);
  var stores = new WeakMap();
  function store(o) { var st = stores.get(o); if (!st) { st = Object.create(null); stores.set(o, st); } return st; }
  function addL(o, type, fn, opts) {
    if (fn === null || fn === undefined) return;
    type = String(type);
    var st = store(o), list = st[type] || (st[type] = []), once = false, signal = null;
    if (opts !== null && typeof opts === "object") { once = !!opts.once; signal = opts.signal || null; }
    if (signal && signal.aborted) return;
    for (var i = 0; i < list.length; i++) if (list[i].fn === fn) return;
    list.push({ fn: fn, once: once });
    if (signal && typeof signal.addEventListener === "function") signal.addEventListener("abort", function () { remL(o, type, fn); });
  }
  function remL(o, type, fn) {
    var list = store(o)[String(type)];
    if (!list) return;
    for (var i = 0; i < list.length; i++) if (list[i].fn === fn) { list.splice(i, 1); return; }
  }
  function setProp(ev, k, v) { Object.defineProperty(ev, k, { value: v, configurable: true, writable: true, enumerable: true }); }
  function dispatchTo(o, ev) {
    if (ev === null || typeof ev !== "object" || typeof ev.type !== "string") throw new TypeError("dispatchEvent: argument 1 is not an Event");
    setProp(ev, "target", o); setProp(ev, "currentTarget", o);
    var type = ev.type, h = o["on" + type];
    if (typeof h === "function") { try { h.call(o, ev); } catch (e) { report(e); } }
    var list = (store(o)[type] || []).slice();
    for (var i = 0; i < list.length; i++) {
      if (ev._stop) break;
      if (list[i].once) remL(o, type, list[i].fn);
      try { if (typeof list[i].fn === "function") list[i].fn.call(o, ev); else list[i].fn.handleEvent(ev); } catch (e) { report(e); }
    }
    return !ev.defaultPrevented;
  }
  function mixin(proto) {
    def(proto, "addEventListener", function (type, fn, opts) { addL(this, type, fn, opts); });
    def(proto, "removeEventListener", function (type, fn) { remL(this, type, fn); });
    def(proto, "dispatchEvent", function (ev) { return dispatchTo(this, ev); });
  }
  function initEvent(e, type, init) {
    e.type = String(type); e.bubbles = !!(init && init.bubbles); e.cancelable = !!(init && init.cancelable); e.composed = !!(init && init.composed);
    e.defaultPrevented = false; e.target = null; e.currentTarget = null; e.eventPhase = 0; e.isTrusted = false; e.timeStamp = w.now();
    Object.defineProperty(e, "_stop", { value: false, writable: true, enumerable: false });
  }
  function Event(type, init) {
    if (!new.target) throw new TypeError("Failed to construct 'Event': Please use the 'new' operator");
    if (arguments.length < 1) throw new TypeError("Failed to construct 'Event': 1 argument required, but only 0 present.");
    initEvent(this, type, init);
  }
  Event.prototype.preventDefault = function () { if (this.cancelable) this.defaultPrevented = true; };
  Event.prototype.stopPropagation = function () {};
  Event.prototype.stopImmediatePropagation = function () { this._stop = true; };
  function subclass(C, name) {
    C.prototype = Object.create(Event.prototype, { constructor: { value: C, writable: true, configurable: true } });
    def(g, name, C);
  }
  function MessageEvent(type, init) {
    initEvent(this, type, init); init = init || {};
    this.data = init.data === undefined ? null : init.data; this.origin = init.origin || ""; this.lastEventId = ""; this.source = null; this.ports = [];
  }
  function ErrorEvent(type, init) {
    initEvent(this, type, init); init = init || {};
    this.message = init.message || ""; this.filename = init.filename || ""; this.lineno = init.lineno | 0; this.colno = init.colno | 0; this.error = init.error === undefined ? null : init.error;
  }
  function CloseEvent(type, init) {
    initEvent(this, type, init); init = init || {};
    this.wasClean = !!init.wasClean; this.code = init.code | 0; this.reason = init.reason === undefined ? "" : String(init.reason);
  }
  function ProgressEvent(type, init) {
    initEvent(this, type, init); init = init || {};
    this.lengthComputable = !!init.lengthComputable; this.loaded = +init.loaded || 0; this.total = +init.total || 0;
  }
  def(g, "Event", Event);
  subclass(MessageEvent, "MessageEvent"); subclass(ErrorEvent, "ErrorEvent"); subclass(CloseEvent, "CloseEvent"); subclass(ProgressEvent, "ProgressEvent");
  function EventTarget() { if (!new.target) throw new TypeError("Failed to construct 'EventTarget': Please use the 'new' operator"); }
  mixin(EventTarget.prototype);
  def(g, "EventTarget", EventTarget);
  def(g, "addEventListener", function (type, fn, opts) { addL(g, type, fn, opts); });
  def(g, "removeEventListener", function (type, fn) { remL(g, type, fn); });
  def(g, "dispatchEvent", function (ev) { return dispatchTo(g, ev); });
  g.onmessage = null; g.onerror = null; g.onmessageerror = null; g.onunhandledrejection = null; g.onrejectionhandled = null;
  g.onlanguagechange = null; g.onoffline = null; g.ononline = null;
  function report(e) {
    var msg = e && e.message !== undefined ? String(e.message) : String(e), ev = new ErrorEvent("error", { message: msg, filename: init.url, lineno: 0, colno: 0, error: e, cancelable: true });
    setProp(ev, "target", g); setProp(ev, "currentTarget", g);
    var h = g.onerror, handled = false;
    if (typeof h === "function") { try { handled = h.call(g, msg, init.url, 0, 0, e) === true; } catch (x) { } }
    (store(g).error || []).slice().forEach(function (l) { try { if (typeof l.fn === "function") l.fn.call(g, ev); else l.fn.handleEvent(ev); } catch (x) { } });
    if (!handled && !ev.defaultPrevented) w.error(msg, init.url, e && e.stack ? String(e.stack) : "");
  }
  def(g, "reportError", function (e) { if (arguments.length < 1) throw new TypeError("Failed to execute 'reportError': 1 argument required, but only 0 present."); report(e); });
  /* the page's replies to what this scope asked it for (fetch, WebSocket) */
  var pendingFetch = Object.create(null), fetchSeq = 0, wsSockets = Object.create(null);
  function control(obj) { w.post(w.serialize(obj)); }
  /* the loop calls these */
  def(g, "__deliver", function (buf) {
    var v;
    try { v = w.deserialize(buf); } catch (e) { dispatchTo(g, new MessageEvent("messageerror", {})); return; }
    if (v && typeof v === "object" && v.__ciuki === "reply") { var p = pendingFetch[v.id]; if (p) { delete pendingFetch[v.id]; p(v); } return; }
    if (v && typeof v === "object" && v.__ciuki === "ws") { var s = wsSockets[v.id]; if (s) s._event(v); return; }
    var data;
    try { data = SC.deserialize(v); } catch (e) { dispatchTo(g, new MessageEvent("messageerror", {})); return; }
    dispatchTo(g, new MessageEvent("message", { data: data, origin: init.origin }));
  });
  def(g, "__report", report);
  /* ---- postMessage, close ---- */
  def(g, "postMessage", function (value, transfer) {
    if (arguments.length < 1) throw new TypeError("Failed to execute 'postMessage': 1 argument required, but only 0 present.");
    if (transfer !== null && transfer !== undefined && !Array.isArray(transfer) && typeof transfer === "object") transfer = transfer.transfer;
    var tree = SC.serialize(value, transfer), b;
    try { b = w.serialize(tree); } catch (e) { throw new g.DOMException("The object could not be cloned.", "DataCloneError"); }
    w.post(b);
  });
  def(g, "close", function () { w.close(); });
  /* ---- DOMException ---- */
  if (!g.DOMException) {
    var codes = { IndexSizeError: 1, InvalidStateError: 11, SyntaxError: 12, NetworkError: 19, AbortError: 20, DataCloneError: 25, NotSupportedError: 9, SecurityError: 18, TimeoutError: 23 };
    var DOMEx = function DOMException(message, name) {
      var e = Reflect.construct(Error, [message === undefined ? "" : String(message)], new.target || DOMEx);
      var n = name === undefined ? "Error" : String(name);
      Object.defineProperty(e, "name", { value: n, configurable: true, writable: true }); Object.defineProperty(e, "code", { value: codes[n] || 0, configurable: true });
      return e;
    };
    DOMEx.prototype = Object.create(Error.prototype, { constructor: { value: DOMEx, writable: true, configurable: true } });
    def(g, "DOMException", DOMEx);
  }
  /* ---- timers (HTML section 8.6: ids, handler strings and arguments, the nesting-level clamp) ---- */
  var timers = new Map(), timerSeq = 0, nesting = 0;
  function addTimer(repeat, fn, ms, args) {
    var id = ++timerSeq;
    if (typeof fn !== "function") { var src = String(fn); fn = function () { (0, eval)(src); }; }
    ms = +ms; if (!(ms >= 0)) ms = 0; if (ms > 2147483647) ms = 2147483647;
    var level = nesting + 1;
    if (level > 5 && ms < 4) ms = 4;
    timers.set(id, { fn: fn, args: args, repeat: repeat, level: level });
    w.setTimer(id, ms, repeat);
    return id;
  }
  function needArg(name, n) { if (n < 1) throw new TypeError("Failed to execute '" + name + "' on 'WorkerGlobalScope': 1 argument required, but only 0 present."); }
  def(g, "setTimeout", function (fn, ms) { needArg("setTimeout", arguments.length); return addTimer(false, fn, ms, Array.prototype.slice.call(arguments, 2)); });
  def(g, "setInterval", function (fn, ms) { needArg("setInterval", arguments.length); return addTimer(true, fn, ms, Array.prototype.slice.call(arguments, 2)); });
  def(g, "clearTimeout", function (id) { id = +id; if (timers.delete(id)) w.clearTimer(id); });
  def(g, "clearInterval", g.clearTimeout);
  def(g, "__fire", function (id) {
    var t = timers.get(id);
    if (!t) return;
    if (!t.repeat) timers.delete(id); else t.level++;
    var saved = nesting;
    nesting = t.level;
    try { t.fn.apply(g, t.args); } catch (e) { report(e); }
    nesting = saved;
  });
  def(g, "queueMicrotask", function (fn) { if (typeof fn !== "function") throw new TypeError("queueMicrotask: argument 1 is not a function"); Promise.resolve().then(function () { try { fn(); } catch (e) { report(e); } }); });
  /* ---- console (Console Standard: every namespace operation; levels map to the page's console) ---- */
  function fmtOne(x) {
    if (typeof x === "string") return x;
    if (typeof x === "symbol" || typeof x === "function" || x === undefined) return String(x);
    try {
      if (x instanceof Error) return x.stack || String(x);
      if (typeof x === "object" && x !== null) return JSON.stringify(x);
    } catch (e) { }
    return String(x);
  }
  function format(args) {
    var a = Array.prototype.slice.call(args), i = 1, out;
    if (typeof a[0] === "string" && a.length > 1 && a[0].indexOf("%") >= 0) {
      out = a[0].replace(/%([sdifoOc%])/g, function (m, c) {
        if (c === "%") return "%";
        if (i >= a.length) return m;
        var v = a[i++];
        switch (c) {
          case "s": return typeof v === "string" ? v : fmtOne(v);
          case "d": return typeof v === "symbol" ? "NaN" : String(Number(v));
          case "i": return typeof v === "symbol" ? "NaN" : String(parseInt(v, 10));
          case "f": return typeof v === "symbol" ? "NaN" : String(parseFloat(v));
          case "c": return "";
          default: return fmtOne(v);
        }
      });
      for (var j = i; j < a.length; j++) out += " " + fmtOne(a[j]);
      return out;
    }
    return a.map(fmtOne).join(" ");
  }
  var con = {}, groupDepth = 0, counts = Object.create(null), clocks = Object.create(null);
  function emit(level, text) {
    var pad = "";
    for (var i = 0; i < groupDepth; i++) pad += "  ";
    w.log(level, pad ? String(text).split("\n").map(function (l) { return pad + l; }).join("\n") : String(text));
  }
  function label(l) { return l === undefined ? "default" : String(l); }
  ["log", "info", "debug", "warn", "error"].forEach(function (k) { con[k] = function () { emit(k, format(arguments)); }; });
  con.dir = function (o) { emit("log", fmtOne(o)); };
  con.dirxml = function () { emit("log", format(arguments)); };
  con.assert = function (c) { if (!c) { var rest = Array.prototype.slice.call(arguments, 1); emit("error", "Assertion failed" + (rest.length ? ": " + format(rest) : "")); } };
  con.clear = function () { groupDepth = 0; };
  con.count = function (l) { l = label(l); counts[l] = (counts[l] || 0) + 1; emit("log", l + ": " + counts[l]); };
  con.countReset = function (l) { l = label(l); if (l in counts) counts[l] = 0; else emit("warn", "Count for '" + l + "' does not exist"); };
  con.group = function () { if (arguments.length) emit("log", format(arguments)); groupDepth++; };
  con.groupCollapsed = con.group;
  con.groupEnd = function () { if (groupDepth > 0) groupDepth--; };
  con.time = function (l) { l = label(l); if (l in clocks) { emit("warn", "Timer '" + l + "' already exists"); return; } clocks[l] = w.now(); };
  function elapsed(l) { return l + ": " + (w.now() - clocks[l]).toFixed(3) + "ms"; }
  con.timeLog = function (l) {
    l = label(l);
    if (!(l in clocks)) { emit("warn", "Timer '" + l + "' does not exist"); return; }
    var extra = Array.prototype.slice.call(arguments, 1);
    emit("log", elapsed(l) + (extra.length ? " " + format(extra) : ""));
  };
  con.timeEnd = function (l) { l = label(l); if (!(l in clocks)) { emit("warn", "Timer '" + l + "' does not exist"); return; } emit("log", elapsed(l)); delete clocks[l]; };
  con.trace = function () { emit("log", "Trace" + (arguments.length ? ": " + format(arguments) : "") + "\n" + String(new Error().stack || "").split("\n").slice(1).join("\n")); };
  con.table = function (data, columns) {
    if (data === null || typeof data !== "object") { emit("log", fmtOne(data)); return; }
    var keys = Object.keys(data), cols = [], values = false;
    var rows = keys.map(function (k) {
      var v = data[k], row = {};
      if (v !== null && typeof v === "object") Object.keys(v).forEach(function (c) { if (columns && columns.indexOf(c) < 0) return; if (cols.indexOf(c) < 0) cols.push(c); row[c] = fmtOne(v[c]); });
      else { values = true; row.__v = fmtOne(v); }
      return row;
    });
    if (columns) cols = Array.prototype.slice.call(columns).map(String);
    var lines = [["(index)"].concat(cols, values ? ["Values"] : []).join(" | ")];
    rows.forEach(function (row, i) { lines.push([keys[i]].concat(cols.map(function (c) { return row[c] === undefined ? "" : row[c]; }), values ? [row.__v === undefined ? "" : row.__v] : []).join(" | ")); });
    emit("log", lines.join("\n"));
  };
  Object.defineProperty(con, Symbol.toStringTag, { value: "console", configurable: true });
  def(g, "console", con);
  /* ---- encoding ---- */
  function TextEncoder() {}
  TextEncoder.prototype.encoding = "utf-8";
  TextEncoder.prototype.encode = function (s) {
    s = String(s === undefined ? "" : s);
    var out = [];
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c >= 0xd800 && c < 0xdc00 && i + 1 < s.length) { var d = s.charCodeAt(i + 1); if (d >= 0xdc00 && d < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00); i++; } }
      if (c >= 0xd800 && c < 0xe000) c = 0xfffd;
      if (c < 0x80) out.push(c);
      else if (c < 0x800) out.push(0xc0 | (c >> 6), 0x80 | (c & 63));
      else if (c < 0x10000) out.push(0xe0 | (c >> 12), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
      else out.push(0xf0 | (c >> 18), 0x80 | ((c >> 12) & 63), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
    }
    return new Uint8Array(out);
  };
  function TextDecoder() {}
  TextDecoder.prototype.encoding = "utf-8";
  TextDecoder.prototype.decode = function (b) {
    if (!b) return "";
    var u = b instanceof ArrayBuffer ? new Uint8Array(b) : new Uint8Array(b.buffer, b.byteOffset, b.byteLength), s = "", i = 0;
    while (i < u.length) {
      var c = u[i++], n = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3, cp = n === 0 ? c : c & (0x3f >> n);
      while (n-- > 0 && i < u.length) cp = (cp << 6) | (u[i++] & 63);
      s += cp > 0xffff ? String.fromCharCode(0xd800 + ((cp - 0x10000) >> 10), 0xdc00 + ((cp - 0x10000) & 0x3ff)) : String.fromCharCode(cp);
    }
    return s;
  };
  def(g, "TextEncoder", TextEncoder); def(g, "TextDecoder", TextDecoder);
  var A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  def(g, "btoa", function (s) {
    s = String(s); var o = "", i;
    for (i = 0; i < s.length; i++) if (s.charCodeAt(i) > 255) throw new DOMException("The string to be encoded contains characters outside of the Latin1 range.", "InvalidCharacterError");
    for (i = 0; i + 2 < s.length; i += 3) { var n = (s.charCodeAt(i) << 16) | (s.charCodeAt(i + 1) << 8) | s.charCodeAt(i + 2); o += A[n >> 18] + A[(n >> 12) & 63] + A[(n >> 6) & 63] + A[n & 63]; }
    if (s.length - i === 1) { n = s.charCodeAt(i) << 16; o += A[n >> 18] + A[(n >> 12) & 63] + "=="; }
    else if (s.length - i === 2) { n = (s.charCodeAt(i) << 16) | (s.charCodeAt(i + 1) << 8); o += A[n >> 18] + A[(n >> 12) & 63] + A[(n >> 6) & 63] + "="; }
    return o;
  });
  def(g, "atob", function (s) {
    s = String(s).replace(/[\t\n\f\r ]/g, "");
    if (s.length % 4 === 0) s = s.replace(/==?$/, "");
    if (s.length % 4 === 1 || /[^A-Za-z0-9+/]/.test(s)) throw new DOMException("The string to be decoded is not correctly encoded.", "InvalidCharacterError");
    var o = "", acc = 0, bits = 0;
    for (var i = 0; i < s.length; i++) { acc = (acc << 6) | A.indexOf(s[i]); bits += 6; if (bits >= 8) { bits -= 8; o += String.fromCharCode((acc >> bits) & 255); } }
    return o;
  });
  /* ---- structuredClone, crypto, performance, navigator, location ---- */
  def(g, "structuredClone", function structuredClone(v, options) {
    if (arguments.length < 1) throw new TypeError("Failed to execute 'structuredClone' on 'WorkerGlobalScope': 1 argument required, but only 0 present.");
    return SC.clone(v, options !== null && typeof options === "object" ? options.transfer : undefined);
  });
  var cr = {
    getRandomValues: function (a) {
      if (!a || !a.BYTES_PER_ELEMENT) throw new TypeError("getRandomValues: a typed array is required");
      var n = a.byteLength; if (n > 65536) throw new DOMException("The ArrayBufferView's byte length exceeds the number of bytes of entropy available via this API (65536).", "QuotaExceededError");
      new Uint8Array(a.buffer, a.byteOffset, n).set(new Uint8Array(w.random(n))); return a;
    },
    randomUUID: function () {
      var b = new Uint8Array(w.random(16)); b[6] = (b[6] & 0x0f) | 0x40; b[8] = (b[8] & 0x3f) | 0x80;
      var h = ""; for (var i = 0; i < 16; i++) h += (b[i] + 256).toString(16).slice(1);
      return h.slice(0, 8) + "-" + h.slice(8, 12) + "-" + h.slice(12, 16) + "-" + h.slice(16, 20) + "-" + h.slice(20);
    }
  };
  def(g, "crypto", cr);
  def(g, "performance", { now: function () { return w.now(); }, timeOrigin: Date.now() - w.now() });
  def(g, "navigator", { userAgent: init.userAgent, language: init.language, languages: [init.language], hardwareConcurrency: 1, onLine: true, platform: "" });
  var m = /^([a-z][a-z0-9+.-]*:)(?:\/\/([^\/?#:]*)(?::(\d*))?)?([^?#]*)(\?[^#]*)?(#.*)?$/i.exec(init.url) || [];
  def(g, "location", { href: init.url, protocol: m[1] || "", host: (m[2] || "") + (m[3] ? ":" + m[3] : ""), hostname: m[2] || "", port: m[3] || "", pathname: m[4] || "",
    search: m[5] && m[5] !== "?" ? m[5] : "", hash: m[6] && m[6] !== "#" ? m[6] : "", origin: init.origin, toString: function () { return init.url; } });
  def(g, "name", init.name);
  def(g, "importScripts", function () {
    for (var i = 0; i < arguments.length; i++) {
      var r = w.syncImport(String(arguments[i]));
      if (r === null || r === undefined) throw new DOMException("Failed to execute 'importScripts' on 'WorkerGlobalScope': The script at '" + arguments[i] + "' failed to load.", "NetworkError");
      (0, eval)(r);
    }
  });
  /* ---- fetch: forwarded to the page (the worker has no network stack of its own) ---- */
  function WHeaders(list) { this._l = list || []; }
  WHeaders.prototype.get = function (n) { n = String(n).toLowerCase(); var r = this._l.filter(function (p) { return p[0] === n; }).map(function (p) { return p[1]; }); return r.length ? r.join(", ") : null; };
  WHeaders.prototype.has = function (n) { return this.get(n) !== null; };
  WHeaders.prototype.forEach = function (f, t) { var s = this; this._l.forEach(function (p) { f.call(t, p[1], p[0], s); }); };
  WHeaders.prototype.entries = function () { return this._l.map(function (p) { return [p[0], p[1]]; })[Symbol.iterator](); };
  WHeaders.prototype[Symbol.iterator] = WHeaders.prototype.entries;
  function WResponse(r) {
    this.status = r.status; this.statusText = r.statusText; this.ok = r.status >= 200 && r.status < 300; this.url = r.url; this.redirected = r.redirected; this.type = r.type;
    this.headers = new WHeaders(r.headers); this._b = r.body; this.bodyUsed = false;
  }
  function take(r) { if (r.bodyUsed) return Promise.reject(new TypeError("Body has already been consumed")); r.bodyUsed = true; return null; }
  WResponse.prototype.arrayBuffer = function () { return take(this) || Promise.resolve(this._b.slice(0)); };
  WResponse.prototype.text = function () { return take(this) || Promise.resolve(new TextDecoder().decode(this._b)); };
  WResponse.prototype.json = function () { return this.text().then(JSON.parse); };
  WResponse.prototype.clone = function () { return new WResponse({ status: this.status, statusText: this.statusText, url: this.url, redirected: this.redirected, type: this.type, headers: this.headers._l, body: this._b.slice(0) }); };
  def(g, "Response", WResponse); def(g, "Headers", WHeaders);
  def(g, "fetch", function (input, opts) {
    return new Promise(function (resolve, reject) {
      opts = opts || {};
      var url = typeof input === "object" && input !== null && input.url !== undefined ? input.url : String(input), id = ++fetchSeq, body = opts.body;
      if (body !== undefined && body !== null && typeof body !== "string" && !(body instanceof ArrayBuffer) && !ArrayBuffer.isView(body)) body = String(body);
      var hd = [];
      if (opts.headers) { if (typeof opts.headers.forEach === "function" && !Array.isArray(opts.headers)) opts.headers.forEach(function (v, k) { hd.push([k, String(v)]); }); else if (Array.isArray(opts.headers)) hd = opts.headers.map(function (p) { return [String(p[0]), String(p[1])]; }); else Object.keys(opts.headers).forEach(function (k) { hd.push([k, String(opts.headers[k])]); }); }
      pendingFetch[id] = function (r) { if (r.ok) resolve(new WResponse(r)); else reject(new TypeError(r.error || "NetworkError when attempting to fetch resource.")); };
      control({ __ciuki: "fetch", id: id, url: new URL(url, init.url).href, method: opts.method, headers: hd, body: body, mode: opts.mode, credentials: opts.credentials, redirect: opts.redirect });
    });
  });
  def(g, "URL", function URL(u, base) {
    var s = String(u);
    if (base !== undefined && !/^[a-z][a-z0-9+.-]*:/i.test(s)) {
      var b = /^([a-z][a-z0-9+.-]*:\/\/[^\/?#]*)([^?#]*)/i.exec(String(base)) || [];
      s = s.charAt(0) === "/" ? (b[1] || "") + s : (b[1] || "") + (b[2] || "/").replace(/[^\/]*$/, "") + s;
    }
    var p = /^([a-z][a-z0-9+.-]*:)\/\/([^\/?#:]*)(?::(\d*))?([^?#]*)(\?[^#]*)?(#.*)?$/i.exec(s);
    if (!p) throw new TypeError("Invalid URL: " + u);
    var segs = [];
    (p[4] || "/").split("/").forEach(function (x, i) { if (x === "..") { if (segs.length > 1) segs.pop(); } else if (x !== ".") segs.push(x); });
    this.protocol = p[1].toLowerCase(); this.hostname = p[2].toLowerCase(); this.port = p[3] || ""; this.pathname = segs.join("/") || "/";
    this.search = p[5] && p[5] !== "?" ? p[5] : ""; this.hash = p[6] && p[6] !== "#" ? p[6] : "";
    this.host = this.hostname + (this.port ? ":" + this.port : ""); this.origin = this.protocol + "//" + this.host;
    this.href = this.origin + this.pathname + this.search + this.hash;
  });
  g.URL.prototype.toString = function () { return this.href; };
  g.URL.prototype.toJSON = function () { return this.href; };
  /* ---- Blob and File (File API; the bytes live in _b), used by XMLHttpRequest, WebSocket and the structured clone ---- */
  function bytesOf(b) { return b instanceof ArrayBuffer ? new Uint8Array(b) : new Uint8Array(b.buffer, b.byteOffset, b.byteLength); }
  function Blob(parts, options) {
    if (!new.target) throw new TypeError("Failed to construct 'Blob': Please use the 'new' operator");
    var chunks = [], total = 0, i, u;
    if (parts !== undefined && parts !== null) {
      if (typeof parts !== "object" || typeof parts[Symbol.iterator] !== "function") throw new TypeError("Failed to construct 'Blob': The provided value cannot be converted to a sequence");
      for (var p of parts) {
        if (p instanceof Blob) u = p._b; else if (p instanceof ArrayBuffer || ArrayBuffer.isView(p)) u = bytesOf(p); else u = new TextEncoder().encode(String(p));
        total += u.length;
        if (total > 64 * 1024 * 1024) throw new RangeError("Blob: too large");
        chunks.push(u);
      }
    }
    var b = new Uint8Array(total), at = 0;
    for (i = 0; i < chunks.length; i++) { b.set(chunks[i], at); at += chunks[i].length; }
    var t = options && options.type !== undefined ? String(options.type) : "";
    Object.defineProperty(this, "_b", { value: b, enumerable: false, writable: true, configurable: true });
    Object.defineProperty(this, "_t", { value: /^[\x20-\x7e]*$/.test(t) ? t.toLowerCase() : "", enumerable: false, writable: true, configurable: true });
  }
  Object.defineProperty(Blob.prototype, "size", { get: function () { return this._b.length; }, enumerable: true, configurable: true });
  Object.defineProperty(Blob.prototype, "type", { get: function () { return this._t; }, enumerable: true, configurable: true });
  def(Blob.prototype, "slice", function (start, end, type) {
    var n = this._b.length;
    function rel(v, d) { v = v === undefined ? d : Math.trunc(+v) || 0; return v < 0 ? Math.max(n + v, 0) : Math.min(v, n); }
    var from = rel(start, 0), to = rel(end, n), r = new Blob([], { type: type });
    Object.defineProperty(r, "_b", { value: this._b.slice(from, Math.max(from, to)), enumerable: false });
    return r;
  });
  def(Blob.prototype, "arrayBuffer", function () { return Promise.resolve(this._b.slice(0).buffer); });
  def(Blob.prototype, "bytes", function () { return Promise.resolve(this._b.slice(0)); });
  def(Blob.prototype, "text", function () { return Promise.resolve(new TextDecoder().decode(this._b)); });
  Object.defineProperty(Blob.prototype, Symbol.toStringTag, { value: "Blob", configurable: true });
  function File(bits, name, options) {
    if (!new.target) throw new TypeError("Failed to construct 'File': Please use the 'new' operator");
    if (arguments.length < 2) throw new TypeError("Failed to construct 'File': 2 arguments required, but only " + arguments.length + " present.");
    var b = new Blob(bits, options);
    Object.defineProperty(b, "name", { value: String(name), enumerable: true, configurable: true });
    Object.defineProperty(b, "lastModified", { value: options && options.lastModified !== undefined ? +options.lastModified : Date.now(), enumerable: true, configurable: true });
    Object.setPrototypeOf(b, File.prototype);
    return b;
  }
  File.prototype = Object.create(Blob.prototype, { constructor: { value: File, writable: true, configurable: true } });
  Object.defineProperty(File.prototype, Symbol.toStringTag, { value: "File", configurable: true });
  def(g, "Blob", Blob); def(g, "File", File);
  /* ---- XMLHttpRequest ---- */
//@include xhr.js
  var XHR = makeXhr(g, { mixin: mixin, event: function (name, type, o) { return new g[name](type, o); }, fetch: function (url, o) { return g.fetch(url, o); },
    base: function () { return init.url; }, inWorker: true, syncGet: function (url) { return w.syncImport(url); } });
  def(g, "XMLHttpRequest", XHR);
  /* ---- WebSocket (HTML section 9.3): a proxy, the page opens the socket (RFC 6455 in js_ws.c) and relays its events ---- */
  var WS_TOKEN = /^[!#$%&'*+\-.^_`|~0-9A-Za-z]+$/;
  function wsError(m, n) { return new g.DOMException("Failed to construct 'WebSocket': " + m, n); }
  function WebSocket(url, protocols) {
    if (!new.target) throw new TypeError("Failed to construct 'WebSocket': Please use the 'new' operator");
    if (arguments.length < 1) throw new TypeError("Failed to construct 'WebSocket': 1 argument required, but only 0 present.");
    var u, self = this;
    try { u = new g.URL(String(url), init.url); } catch (e) { throw wsError("The URL '" + url + "' is invalid.", "SyntaxError"); }
    var scheme = u.protocol === "http:" ? "ws:" : u.protocol === "https:" ? "wss:" : u.protocol;
    if (scheme !== "ws:" && scheme !== "wss:") throw wsError("The URL's scheme must be either 'ws' or 'wss'. '" + u.protocol.slice(0, -1) + "' is not allowed.", "SyntaxError");
    if (u.hash) throw wsError("The URL contains a fragment identifier ('" + u.hash + "'). Fragment identifiers are not allowed in WebSocket URLs.", "SyntaxError");
    if (/^https:/.test(init.url) && scheme === "ws:") throw wsError("An insecure WebSocket connection may not be initiated from a page loaded over HTTPS.", "SecurityError");
    var list = protocols === undefined ? [] : typeof protocols === "string" ? [protocols] : Array.from(protocols).map(String);
    list.forEach(function (p, i) {
      if (!WS_TOKEN.test(p)) throw wsError("The subprotocol '" + p + "' is invalid.", "SyntaxError");
      if (list.indexOf(p) !== i) throw wsError("The subprotocol '" + p + "' is duplicated.", "SyntaxError");
    });
    var href = scheme + "//" + u.host + u.pathname + u.search, id = ++wsSeq;
    Object.defineProperty(this, "_s", { value: { id: id, state: 0, protocol: "", binaryType: "blob", url: href }, enumerable: false });
    this.onopen = this.onmessage = this.onerror = this.onclose = null;
    wsSockets[id] = this;
    control({ __ciuki: "ws", op: "open", id: id, url: href, protocols: list.join(", ") });
  }
  var wsSeq = 0, WSP = WebSocket.prototype;
  mixin(WSP);
  [["CONNECTING", 0], ["OPEN", 1], ["CLOSING", 2], ["CLOSED", 3]].forEach(function (a) {
    Object.defineProperty(WebSocket, a[0], { value: a[1], enumerable: true }); Object.defineProperty(WSP, a[0], { value: a[1], enumerable: true });
  });
  function wsGet(name, f) { Object.defineProperty(WSP, name, { get: function () { return f(this._s); }, enumerable: true, configurable: true }); }
  wsGet("url", function (s) { return s.url; }); wsGet("readyState", function (s) { return s.state; }); wsGet("protocol", function (s) { return s.protocol; });
  wsGet("extensions", function () { return ""; }); wsGet("bufferedAmount", function () { return 0; });
  Object.defineProperty(WSP, "binaryType", { get: function () { return this._s.binaryType; },
    set: function (v) { v = String(v); if (v === "blob" || v === "arraybuffer") this._s.binaryType = v; }, enumerable: true, configurable: true });
  def(WSP, "send", function (data) {
    if (arguments.length < 1) throw new TypeError("Failed to execute 'send' on 'WebSocket': 1 argument required, but only 0 present.");
    var s = this._s;
    if (s.state === 0) throw new g.DOMException("Failed to execute 'send' on 'WebSocket': Still in CONNECTING state.", "InvalidStateError");
    if (s.state !== 1) return;
    if (data instanceof Blob) control({ __ciuki: "ws", op: "send", id: s.id, binary: true, data: data._b.slice(0).buffer });
    else if (data instanceof ArrayBuffer) control({ __ciuki: "ws", op: "send", id: s.id, binary: true, data: data.slice(0) });
    else if (ArrayBuffer.isView(data)) control({ __ciuki: "ws", op: "send", id: s.id, binary: true, data: bytesOf(data).slice(0).buffer });
    else control({ __ciuki: "ws", op: "send", id: s.id, binary: false, data: String(data) });
  });
  def(WSP, "close", function (code, reason) {
    var s = this._s;
    if (code !== undefined) {
      code = +code;
      if (code !== 1000 && !(code >= 3000 && code <= 4999)) throw new g.DOMException("Failed to execute 'close' on 'WebSocket': The code must be either 1000, or between 3000 and 4999. " + code + " is neither.", "InvalidAccessError");
    }
    if (reason !== undefined && new TextEncoder().encode(String(reason)).length > 123) throw new g.DOMException("Failed to execute 'close' on 'WebSocket': The message must not be greater than 123 bytes.", "SyntaxError");
    if (s.state === 2 || s.state === 3) return;
    s.state = 2;
    control({ __ciuki: "ws", op: "close", id: s.id, code: code === undefined ? 0 : code, reason: reason === undefined ? "" : String(reason) });
  });
  def(WSP, "_event", function (v) {
    var s = this._s;
    if (v.ev === "open") { s.state = 1; s.protocol = v.protocol || ""; dispatchTo(this, new Event("open")); }
    else if (v.ev === "message") {
      var data = v.data;
      if (v.binary && s.binaryType === "blob") data = new Blob([data]);
      dispatchTo(this, new MessageEvent("message", { data: data, origin: s.url.replace(/^ws/, "http").replace(/^(https?:\/\/[^\/]*).*$/, "$1") }));
    } else if (v.ev === "error") dispatchTo(this, new Event("error"));
    else if (v.ev === "close") { s.state = 3; delete wsSockets[s.id]; dispatchTo(this, new CloseEvent("close", { wasClean: !!v.wasClean, code: v.code, reason: v.reason })); }
  });
  Object.defineProperty(WSP, Symbol.toStringTag, { value: "WebSocket", configurable: true });
  def(g, "WebSocket", WebSocket);
})(globalThis);
