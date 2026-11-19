/* ==== xhr begin ==== */
/* fx-browser2-js round 5: XMLHttpRequest (XHR Standard, https://xhr.spec.whatwg.org/) over fetch(), for the page and for dedicated
 * workers (the worker's fetch is answered by the page). This block is embedded verbatim in web.js and worker_prelude.js (a host test
 * compares the copies). makeXhr(g, env) returns the constructor; env supplies what differs between the two scopes:
 *   mixin(proto)           adds addEventListener/removeEventListener/dispatchEvent (the scope's own EventTarget implementation)
 *   event(name, type, init) a new Event / ProgressEvent of the scope
 *   fetch(url, init)       fetch(): a promise of {status, statusText, url, headers (iterable of pairs), arrayBuffer()}
 *   base()                 the URL relative URLs resolve against
 *   inWorker               true in a worker (synchronous requests allowed, responseType "document" ignored)
 *   syncGet(url)           worker only: a blocking GET answered by the page, the text or null
 *   encode(body)           optional: {bytes|string, type} for bodies the block does not know (FormData)
 * Responses arrive whole (fetch gives no stream): readyState goes 1, 2, 3 (with one progress event) and 4. */
function makeXhr(g, env) {
  var UNSENT = 0, OPENED = 1, HEADERS_RECEIVED = 2, LOADING = 3, DONE = 4;
  var TOKEN = /^[!#$%&'*+\-.^_`|~0-9A-Za-z]+$/, FORBIDDEN = /^(accept-charset|accept-encoding|access-control-request-headers|access-control-request-method|connection|content-length|cookie|cookie2|date|dnt|expect|host|keep-alive|origin|referer|set-cookie|set-cookie2|te|trailer|transfer-encoding|upgrade|via)$/i;
  var TYPES = { "": 1, text: 1, arraybuffer: 1, blob: 1, json: 1, document: 1 };
  function invalid(m, n) { return new g.DOMException(m, n); }
  function XMLHttpRequestUpload() { }
  env.mixin(XMLHttpRequestUpload.prototype);
  function XMLHttpRequest() {
    if (!new.target) throw new TypeError("Failed to construct 'XMLHttpRequest': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
    Object.defineProperty(this, "_x", { value: { state: UNSENT, method: "GET", url: "", async: true, send: false, headers: [], done: false, token: 0, timer: 0,
      responseType: "", timeout: 0, withCredentials: false, status: 0, statusText: "", responseURL: "", rheaders: [], body: null, mime: null, text: null, upload: new XMLHttpRequestUpload() }, enumerable: false });
    this.onreadystatechange = this.onloadstart = this.onprogress = this.onabort = this.onerror = this.onload = this.ontimeout = this.onloadend = null;
  }
  var P = XMLHttpRequest.prototype;
  env.mixin(P);
  [["UNSENT", 0], ["OPENED", 1], ["HEADERS_RECEIVED", 2], ["LOADING", 3], ["DONE", 4]].forEach(function (a) {
    Object.defineProperty(XMLHttpRequest, a[0], { value: a[1], enumerable: true }); Object.defineProperty(P, a[0], { value: a[1], enumerable: true });
  });
  function fire(self, type, loaded, total) {
    var ev = type === "readystatechange" ? env.event("Event", type, {}) :
      env.event("ProgressEvent", type, { lengthComputable: total > 0, loaded: loaded || 0, total: total || 0 });
    self.dispatchEvent(ev);
  }
  function setState(self, s) { self._x.state = s; fire(self, "readystatechange"); }
  function get(name, f) { Object.defineProperty(P, name, { get: f, enumerable: true, configurable: true }); }
  get("readyState", function () { return this._x.state; });
  get("status", function () { return this._x.status; });
  get("statusText", function () { return this._x.statusText; });
  get("responseURL", function () { return this._x.responseURL; });
  get("upload", function () { return this._x.upload; });
  Object.defineProperty(P, "timeout", { get: function () { return this._x.timeout; }, set: function (v) {
    if (!env.inWorker && !this._x.async && this._x.state !== UNSENT) throw invalid("Failed to set the 'timeout' property on 'XMLHttpRequest': Timeouts cannot be set for synchronous requests made from a document.", "InvalidAccessError");
    this._x.timeout = Math.max(0, Math.floor(+v) || 0);
  }, enumerable: true, configurable: true });
  Object.defineProperty(P, "withCredentials", { get: function () { return this._x.withCredentials; }, set: function (v) {
    var x = this._x;
    if (x.state !== UNSENT && x.state !== OPENED) throw invalid("Failed to set the 'withCredentials' property on 'XMLHttpRequest': The value may only be set if the object's state is UNSENT or OPENED.", "InvalidStateError");
    if (x.send) throw invalid("Failed to set the 'withCredentials' property on 'XMLHttpRequest': The value may only be set if the object's state is UNSENT or OPENED.", "InvalidStateError");
    x.withCredentials = !!v;
  }, enumerable: true, configurable: true });
  Object.defineProperty(P, "responseType", { get: function () { return this._x.responseType; }, set: function (v) {
    var x = this._x;
    v = String(v);
    if (env.inWorker && v === "document") return;
    if (!TYPES[v]) return;
    if (x.state === LOADING || x.state === DONE) throw invalid("Failed to set the 'responseType' property on 'XMLHttpRequest': The response type cannot be set if the object's state is LOADING or DONE.", "InvalidStateError");
    if (!env.inWorker && !x.async && x.state !== UNSENT) throw invalid("Failed to set the 'responseType' property on 'XMLHttpRequest': The response type cannot be changed for synchronous requests made from a document.", "InvalidAccessError");
    x.responseType = v;
  }, enumerable: true, configurable: true });
  P.open = function (method, url, async, user, password) {
    if (arguments.length < 2) throw new TypeError("Failed to execute 'open' on 'XMLHttpRequest': 2 arguments required, but only " + arguments.length + " present.");
    var x = this._x;
    method = String(method);
    if (!TOKEN.test(method)) throw invalid("Failed to execute 'open' on 'XMLHttpRequest': '" + method + "' is not a valid HTTP method.", "SyntaxError");
    if (/^(connect|trace|track)$/i.test(method)) throw invalid("Failed to execute 'open' on 'XMLHttpRequest': '" + method + "' HTTP method is unsupported.", "SecurityError");
    if (/^(delete|get|head|options|post|put)$/i.test(method)) method = method.toUpperCase();
    var abs;
    try { abs = new g.URL(String(url), env.base()).href; } catch (e) { throw invalid("Failed to execute 'open' on 'XMLHttpRequest': Invalid URL", "SyntaxError"); }
    var isAsync = arguments.length < 3 ? true : !!async;
    if (!env.inWorker && !isAsync && (x.timeout !== 0 || x.withCredentials || x.responseType !== ""))
      throw invalid("Failed to execute 'open' on 'XMLHttpRequest': Synchronous requests must not set timeout, withCredentials or responseType.", "InvalidAccessError");
    x.token++; if (x.timer) { g.clearTimeout(x.timer); x.timer = 0; }
    x.method = method; x.url = abs; x.async = isAsync; x.send = false; x.headers = []; x.done = false; x.status = 0; x.statusText = ""; x.responseURL = "";
    x.rheaders = []; x.body = null; x.text = null; x.mime = null;
    if (x.state !== OPENED) setState(this, OPENED); else x.state = OPENED;
  };
  P.setRequestHeader = function (name, value) {
    if (arguments.length < 2) throw new TypeError("Failed to execute 'setRequestHeader' on 'XMLHttpRequest': 2 arguments required, but only " + arguments.length + " present.");
    var x = this._x;
    if (x.state !== OPENED || x.send) throw invalid("Failed to execute 'setRequestHeader' on 'XMLHttpRequest': The object's state must be OPENED.", "InvalidStateError");
    name = String(name); value = String(value).replace(/^[\t\n\r ]+|[\t\n\r ]+$/g, "");
    if (!TOKEN.test(name)) throw invalid("Failed to execute 'setRequestHeader' on 'XMLHttpRequest': '" + name + "' is not a valid HTTP header field name.", "SyntaxError");
    if (/[\0\r\n]/.test(value)) throw invalid("Failed to execute 'setRequestHeader' on 'XMLHttpRequest': '" + value + "' is not a valid HTTP header field value.", "SyntaxError");
    if (FORBIDDEN.test(name) || /^(proxy-|sec-)/i.test(name)) return;
    for (var i = 0; i < x.headers.length; i++) if (x.headers[i][0].toLowerCase() === name.toLowerCase()) { x.headers[i][1] += ", " + value; return; }
    x.headers.push([name, value]);
  };
  function charsetOf(type) { var m = /;\s*charset\s*=\s*("?)([^";\s]+)\1/i.exec(type || ""); return m ? m[2].toLowerCase() : null; }
  /* Encoding standard "decode": the bytes of a response as text. UTF-8 with the standard's replacement of ill-formed sequences, the
   * windows-1252 family (iso-8859-1, latin1 and ascii are labels of it) and UTF-16; any other label decodes as UTF-8. */
  var W1252 = [0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
    0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178];
  function fromCodes(codes) {
    var out = "";
    for (var i = 0; i < codes.length; i += 4096) out += String.fromCharCode.apply(null, codes.slice(i, i + 4096));
    return out;
  }
  function decodeUtf8(b) {
    var codes = [], i = 0, n = b.length;
    while (i < n) {
      var c = b[i++], cp, need, lo = 0x80, hi = 0xbf;
      if (c < 0x80) { codes.push(c); continue; }
      if (c >= 0xc2 && c <= 0xdf) { need = 1; cp = c & 0x1f; }
      else if (c >= 0xe0 && c <= 0xef) { if (c === 0xe0) lo = 0xa0; if (c === 0xed) hi = 0x9f; need = 2; cp = c & 0xf; }
      else if (c >= 0xf0 && c <= 0xf4) { if (c === 0xf0) lo = 0x90; if (c === 0xf4) hi = 0x8f; need = 3; cp = c & 7; }
      else { codes.push(0xfffd); continue; }
      var bad = false;
      while (need > 0) {
        if (i >= n || b[i] < lo || b[i] > hi) { bad = true; break; }
        lo = 0x80; hi = 0xbf; cp = (cp << 6) | (b[i++] & 0x3f); need--;
      }
      if (bad) { codes.push(0xfffd); continue; }
      if (cp > 0xffff) { cp -= 0x10000; codes.push(0xd800 + (cp >> 10), 0xdc00 + (cp & 0x3ff)); } else codes.push(cp);
    }
    return fromCodes(codes);
  }
  function decodeBytes(label, b) {
    label = (label || "utf-8").toLowerCase();
    var codes = [], i;
    if (/^(windows-1252|cp1252|x-cp1252|iso-8859-1|iso8859-1|iso_8859-1|latin1|l1|ascii|us-ascii|ansi_x3\.4-1968)$/.test(label)) {
      for (i = 0; i < b.length; i++) codes.push(b[i] >= 0x80 && b[i] < 0xa0 ? W1252[b[i] - 0x80] : b[i]);
      return fromCodes(codes);
    }
    if (/^(utf-16|utf-16le|ucs-2|unicode)$/.test(label) || label === "utf-16be") {
      var be = label === "utf-16be";
      if (b.length >= 2 && b[0] === 0xfe && b[1] === 0xff) { be = true; b = b.subarray(2); } else if (b.length >= 2 && b[0] === 0xff && b[1] === 0xfe) { be = false; b = b.subarray(2); }
      for (i = 0; i + 1 < b.length; i += 2) codes.push(be ? (b[i] << 8) | b[i + 1] : b[i] | (b[i + 1] << 8));
      if (i < b.length) codes.push(0xfffd);
      return fromCodes(codes);
    }
    if (b.length >= 3 && b[0] === 0xef && b[1] === 0xbb && b[2] === 0xbf) b = b.subarray(3);
    return decodeUtf8(b);
  }
  function decodeText(x) {
    if (x.text !== null) return x.text;
    var bytes = new Uint8Array(x.body || new ArrayBuffer(0)), cs = charsetOf(x.mime || header(x, "content-type"));
    x.text = decodeBytes(cs, bytes);
    return x.text;
  }
  function header(x, name) {
    var out = [];
    for (var i = 0; i < x.rheaders.length; i++) if (x.rheaders[i][0].toLowerCase() === name) out.push(x.rheaders[i][1]);
    return out.length ? out.join(", ") : null;
  }
  P.getResponseHeader = function (name) {
    var x = this._x;
    name = String(name);
    if (x.state < HEADERS_RECEIVED || x.error || FORBIDDEN_RESPONSE.test(name)) return null;
    return header(x, name.toLowerCase());
  };
  var FORBIDDEN_RESPONSE = /^(set-cookie|set-cookie2)$/i;
  P.getAllResponseHeaders = function () {
    var x = this._x;
    if (x.state < HEADERS_RECEIVED || x.error) return "";
    var names = [], seen = {};
    x.rheaders.forEach(function (h) { var n = h[0].toLowerCase(); if (!seen[n] && !FORBIDDEN_RESPONSE.test(n)) { seen[n] = true; names.push(n); } });
    names.sort();
    return names.map(function (n) { return n + ": " + header(x, n) + "\r\n"; }).join("");
  };
  P.overrideMimeType = function (mime) {
    var x = this._x;
    if (x.state === LOADING || x.state === DONE) throw invalid("Failed to execute 'overrideMimeType' on 'XMLHttpRequest': MimeType cannot be overridden when the state is LOADING or DONE.", "InvalidStateError");
    x.mime = String(mime);
  };
  Object.defineProperty(P, "responseText", { get: function () {
    var x = this._x;
    if (x.responseType !== "" && x.responseType !== "text") throw invalid("Failed to read the 'responseText' property from 'XMLHttpRequest': The value is only accessible if the object's 'responseType' is '' or 'text' (was '" + x.responseType + "').", "InvalidStateError");
    if ((x.state !== LOADING && x.state !== DONE) || x.error || x.body === null) return "";
    return decodeText(x);
  }, enumerable: true, configurable: true });
  Object.defineProperty(P, "response", { get: function () {
    var x = this._x;
    if (x.responseType === "" || x.responseType === "text") return (x.state !== LOADING && x.state !== DONE) || x.error || x.body === null ? "" : decodeText(x);
    if (x.state !== DONE || x.error || x.body === null) return null;
    if (x.responseType === "arraybuffer") return x.body.slice(0);
    if (x.responseType === "blob") return new g.Blob([new Uint8Array(x.body)], { type: x.mime || header(x, "content-type") || "" });
    if (x.responseType === "json") { try { return JSON.parse(decodeText(x)); } catch (e) { return null; } }
    return null;
  }, enumerable: true, configurable: true });
  Object.defineProperty(P, "responseXML", { get: function () {
    var x = this._x;
    if (x.responseType !== "" && x.responseType !== "document") throw invalid("Failed to read the 'responseXML' property from 'XMLHttpRequest': The value is only accessible if the object's 'responseType' is '' or 'document' (was '" + x.responseType + "').", "InvalidStateError");
    return null;
  }, enumerable: true, configurable: true });

  function failure(self, token, type) {
    var x = self._x;
    if (x.token !== token || x.done) return;
    x.done = true;
    if (x.timer) { g.clearTimeout(x.timer); x.timer = 0; }
    x.error = true; x.status = 0; x.statusText = ""; x.rheaders = []; x.body = null; x.text = null;
    x.send = false;
    setState(self, DONE);
    fire(self, type, 0, 0);
    fire(self, "loadend", 0, 0);
  }
  function finish(self, token, r, body) {
    var x = self._x;
    if (x.token !== token || x.done) return;
    x.status = r.status; x.statusText = r.statusText || ""; x.responseURL = r.url || x.url; x.rheaders = Array.from(r.headers); x.body = body; x.text = null; x.error = false;
    var total = +header(x, "content-length") || 0;
    setState(self, HEADERS_RECEIVED);
    if (x.token !== token || x.done) return;
    setState(self, LOADING);
    fire(self, "progress", body.byteLength, total || body.byteLength);
    if (x.token !== token || x.done) return;
    x.done = true;
    if (x.timer) { g.clearTimeout(x.timer); x.timer = 0; }
    x.send = false;
    setState(self, DONE);
    fire(self, "load", body.byteLength, body.byteLength);
    fire(self, "loadend", body.byteLength, body.byteLength);
  }
  function bodyOf(self, data) {
    var out = { value: undefined, type: null };
    if (data === undefined || data === null) return out;
    if (typeof data === "string") { out.value = data; out.type = "text/plain;charset=UTF-8"; return out; }
    if (data instanceof g.ArrayBuffer || g.ArrayBuffer.isView(data)) { out.value = data; return out; }
    if (g.Blob && data instanceof g.Blob) { out.value = new Uint8Array(data._b); out.type = data.type || null; return out; }
    if (g.URLSearchParams && data instanceof g.URLSearchParams) { out.value = data.toString(); out.type = "application/x-www-form-urlencoded;charset=UTF-8"; return out; }
    if (env.encode) { var e = env.encode(data); if (e) { out.value = e.bytes !== undefined ? e.bytes : e.string; out.type = e.type; return out; } }
    out.value = String(data); out.type = "text/plain;charset=UTF-8";
    return out;
  }
  P.send = function (data) {
    var self = this, x = this._x;
    if (x.state !== OPENED || x.send) throw invalid("Failed to execute 'send' on 'XMLHttpRequest': The object's state must be OPENED.", "InvalidStateError");
    var body = x.method === "GET" || x.method === "HEAD" ? { value: undefined, type: null } : bodyOf(self, data);
    var headers = x.headers.map(function (h) { return [h[0], h[1]]; });
    if (body.type && !headers.some(function (h) { return h[0].toLowerCase() === "content-type"; })) headers.push(["Content-Type", body.type]);
    x.send = true; x.done = false; x.error = false;
    var token = ++x.token;
    if (!x.async) {
      if (!env.inWorker || !env.syncGet || x.method !== "GET") { x.send = false; throw invalid("Failed to execute 'send' on 'XMLHttpRequest': Synchronous requests are only supported as GET from a worker.", "NotSupportedError"); }
      var text = env.syncGet(x.url);
      x.done = true; x.send = false;
      fire(self, "loadstart", 0, 0);
      if (text === null || text === undefined) { x.error = true; setState(self, DONE); throw invalid("Failed to execute 'send' on 'XMLHttpRequest': Failed to load '" + x.url + "'.", "NetworkError"); }
      x.status = 200; x.statusText = "OK"; x.responseURL = x.url; x.rheaders = [["content-type", "text/plain"]]; x.body = new g.TextEncoder().encode(text).buffer; x.text = text;
      x.state = HEADERS_RECEIVED; fire(self, "readystatechange"); x.state = LOADING; fire(self, "readystatechange");
      setState(self, DONE); fire(self, "load", 1, 1); fire(self, "loadend", 1, 1);
      return;
    }
    fire(self, "loadstart", 0, 0);
    if (x.timeout > 0) x.timer = g.setTimeout(function () { x.timer = 0; failure(self, token, "timeout"); }, x.timeout);
    var init = { method: x.method, headers: headers, credentials: x.withCredentials ? "include" : "same-origin", redirect: "follow" };
    if (body.value !== undefined) init.body = body.value;
    env.fetch(x.url, init).then(function (r) {
      return r.arrayBuffer().then(function (b) { finish(self, token, r, b); });
    }).catch(function () { failure(self, token, "error"); });
  };
  P.abort = function () {
    var x = this._x;
    if (x.state === OPENED && x.send || x.state === HEADERS_RECEIVED || x.state === LOADING) {
      var token = x.token;
      failure(this, token, "abort");
    }
    if (x.state === DONE) x.state = UNSENT;
    x.token++;
  };
  Object.keys(P).forEach(function (k) { if (typeof Object.getOwnPropertyDescriptor(P, k).value === "function") Object.defineProperty(P, k, { enumerable: false }); });
  Object.defineProperty(P, Symbol.toStringTag, { value: "XMLHttpRequest", configurable: true });
  return XMLHttpRequest;
}
/* ==== xhr end ==== */
