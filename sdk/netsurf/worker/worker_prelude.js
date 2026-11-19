/* fx-browser2-js round 4: the global scope of a dedicated Worker (HTML section 10.2, DedicatedWorkerGlobalScope).
 * Evaluated once in the worker's own QuickJS context before the worker's script. The natives come on `__w` (taken off
 * the global object here): post(valueBytes), setTimer(id, ms, repeat), clearTimer(id), log(level, text), close(),
 * serialize(value) -> ArrayBuffer, deserialize(buffer) -> value, random(n), now(), syncImport(url) -> text.
 * Not provided (no DOM, no network stack of its own): XMLHttpRequest, WebSocket, Worker, Blob, URL, IndexedDB; fetch is
 * forwarded to the page's fetch() and answered with a small Response. */
(function (g) {
  "use strict";
  var w = g.__w, init = g.__winit;
  delete g.__w; delete g.__winit;
  function def(o, k, v) { Object.defineProperty(o, k, { value: v, writable: true, configurable: true, enumerable: false }); }
  def(g, "self", g);
  /* ---- events ---- */
  var listeners = Object.create(null);
  function dispatch(ev) {
    var h = g["on" + ev.type];
    if (typeof h === "function") { try { h.call(g, ev); } catch (e) { report(e); } }
    var list = (listeners[ev.type] || []).slice();
    for (var i = 0; i < list.length; i++) {
      if (list[i].once) g.removeEventListener(ev.type, list[i].fn);
      try { if (typeof list[i].fn === "function") list[i].fn.call(g, ev); else list[i].fn.handleEvent(ev); } catch (e) { report(e); }
    }
  }
  function initEvent(e, type, init) {
    e.type = String(type); e.bubbles = !!(init && init.bubbles); e.cancelable = !!(init && init.cancelable);
    e.defaultPrevented = false; e.target = null; e.currentTarget = null; e.timeStamp = w.now();
  }
  function Event(type, init) {
    if (!new.target) throw new TypeError("Failed to construct 'Event': Please use the 'new' operator");
    initEvent(this, type, init);
  }
  Event.prototype.preventDefault = function () { if (this.cancelable) this.defaultPrevented = true; };
  Event.prototype.stopPropagation = function () {};
  Event.prototype.stopImmediatePropagation = function () {};
  function MessageEvent(type, init) {
    initEvent(this, type, init); init = init || {};
    this.data = init.data === undefined ? null : init.data; this.origin = init.origin || ""; this.lastEventId = ""; this.source = null; this.ports = [];
  }
  MessageEvent.prototype = Object.create(Event.prototype, { constructor: { value: MessageEvent, writable: true, configurable: true } });
  def(g, "Event", Event); def(g, "MessageEvent", MessageEvent);
  function ErrorEvent(type, init) {
    initEvent(this, type, init); init = init || {};
    this.message = init.message || ""; this.filename = init.filename || ""; this.lineno = init.lineno | 0; this.colno = init.colno | 0; this.error = init.error === undefined ? null : init.error;
  }
  ErrorEvent.prototype = Object.create(Event.prototype, { constructor: { value: ErrorEvent, writable: true, configurable: true } });
  def(g, "ErrorEvent", ErrorEvent);
  def(g, "addEventListener", function (type, fn, opts) {
    if (fn === null || fn === undefined) return;
    var list = listeners[type] || (listeners[type] = []);
    for (var i = 0; i < list.length; i++) if (list[i].fn === fn) return;
    list.push({ fn: fn, once: !!(opts && typeof opts === "object" && opts.once) });
  });
  def(g, "removeEventListener", function (type, fn) {
    var list = listeners[type] || [];
    for (var i = 0; i < list.length; i++) if (list[i].fn === fn) { list.splice(i, 1); return; }
  });
  def(g, "dispatchEvent", function (ev) { ev.target = g; ev.currentTarget = g; dispatch(ev); return !ev.defaultPrevented; });
  g.onmessage = null; g.onerror = null; g.onmessageerror = null;
  function report(e) {
    var msg = e && e.message !== undefined ? String(e.message) : String(e), ev = new ErrorEvent("error", { message: msg, filename: init.url, lineno: 0, colno: 0, error: e, cancelable: true });
    ev.target = g; ev.currentTarget = g;
    var h = g.onerror, handled = false;
    if (typeof h === "function") { try { handled = h.call(g, msg, init.url, 0, 0, e) === true; } catch (x) { } }
    (listeners.error || []).slice().forEach(function (l) { try { l.fn.call(g, ev); } catch (x) { } });
    if (!handled && !ev.defaultPrevented) w.error(msg, init.url, e && e.stack ? String(e.stack) : "");
  }
  /* the loop calls these */
  def(g, "__deliver", function (buf) {
    var v;
    try { v = w.deserialize(buf); } catch (e) { dispatch(new MessageEvent("messageerror", {})); return; }
    if (v && typeof v === "object" && v.__ciuki === "reply") { var p = pendingFetch[v.id]; if (p) { delete pendingFetch[v.id]; p(v); } return; }
    var ev = new MessageEvent("message", { data: v, origin: init.origin });
    ev.target = g; ev.currentTarget = g;
    dispatch(ev);
  });
  def(g, "__report", report);
  /* ---- postMessage, close ---- */
  def(g, "postMessage", function (value) {
    if (arguments.length < 1) throw new TypeError("Failed to execute 'postMessage': 1 argument required, but only 0 present.");
    var b;
    try { b = w.serialize(value); } catch (e) { throw new (g.DOMException || Error)("The object could not be cloned.", "DataCloneError"); }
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
  /* ---- timers (HTML section 8.6) ---- */
  var timers = new Map(), timerSeq = 0;
  function addTimer(repeat, fn, ms) {
    var args = Array.prototype.slice.call(arguments, 3), id = ++timerSeq;
    if (typeof fn !== "function") { var src = String(fn); fn = function () { (0, eval)(src); }; }
    ms = +ms; if (!(ms >= 0)) ms = 0; if (ms > 2147483647) ms = 2147483647;
    timers.set(id, { fn: fn, args: args, repeat: repeat });
    w.setTimer(id, ms, repeat);
    return id;
  }
  def(g, "setTimeout", function (fn, ms) { return addTimer(false, fn, ms, ...Array.prototype.slice.call(arguments, 2)); });
  def(g, "setInterval", function (fn, ms) { return addTimer(true, fn, ms, ...Array.prototype.slice.call(arguments, 2)); });
  def(g, "clearTimeout", function (id) { if (timers.delete(id)) w.clearTimer(id); });
  def(g, "clearInterval", g.clearTimeout);
  def(g, "__fire", function (id) {
    var t = timers.get(id);
    if (!t) return;
    if (!t.repeat) timers.delete(id);
    try { t.fn.apply(g, t.args); } catch (e) { report(e); }
  });
  def(g, "queueMicrotask", function (fn) { if (typeof fn !== "function") throw new TypeError("queueMicrotask: argument 1 is not a function"); Promise.resolve().then(function () { try { fn(); } catch (e) { report(e); } }); });
  /* ---- console ---- */
  function fmt(a) {
    return a.map(function (x) {
      if (typeof x === "string") return x;
      try { if (x instanceof Error) return x.stack || String(x); if (typeof x === "object" && x !== null) return JSON.stringify(x); } catch (e) { }
      return String(x);
    }).join(" ");
  }
  var con = {};
  ["log", "info", "debug", "warn", "error"].forEach(function (k) { con[k] = function () { w.log(k, fmt(Array.prototype.slice.call(arguments))); }; });
  con.assert = function (c) { if (!c) w.log("error", "Assertion failed: " + fmt(Array.prototype.slice.call(arguments, 1))); };
  con.trace = con.dir = con.table = con.group = con.groupEnd = con.time = con.timeEnd = con.count = function () {};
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
  def(g, "structuredClone", function (v) {
    try { return w.deserialize(w.serialize(v)); } catch (e) { throw new DOMException("The object could not be cloned.", "DataCloneError"); }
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
  var pendingFetch = Object.create(null), fetchSeq = 0;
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
      g.postMessage({ __ciuki: "fetch", id: id, url: new URL(url, init.url).href, method: opts.method, headers: hd, body: body, mode: opts.mode, credentials: opts.credentials, redirect: opts.redirect });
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
})(globalThis);
