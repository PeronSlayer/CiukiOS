/* ==== structured clone begin ==== */
/* fx-browser2-js round 5: HTML "StructuredSerializeInternal" / "StructuredDeserialize"
 * (https://html.spec.whatwg.org/multipage/structured-data.html#structuredserializeinternal), written in JavaScript so the page and
 * a worker run the same code. The engine's own serialiser (QuickJS-ng JS_WriteObject) refuses Error objects and turns the holes of
 * a sparse array into undefined, so the value graph is walked here into a flat table of records that only holds primitives, bytes
 * and references ({i: index}); that table is plain data the engine can carry between a page and a worker. This block is embedded
 * verbatim in web.js and worker_prelude.js (a host test compares the three copies). makeStructuredClone(g) returns
 * {serialize(value, transferList) -> {__sc: 1, t: records, v: root}, deserialize(tree), clone(value, transferList)}.
 * Records: ["o", props] object, ["a", length, props] array (props = [[key, value], ...] of the own enumerable string keys, so holes
 * stay holes), ["d", time], ["r", source, flags], ["w", kind, primitive] Boolean/Number/String/BigInt object, ["ab", bytes, max],
 * ["v", ctor, buffer, byteOffset, length] typed array or DataView, ["m", entries], ["s", values], ["e", name, message, stack,
 * hasCause, cause] Error, ["x", name, message, stack] DOMException, ["bl", bytes, type], ["f", bytes, type, name, lastModified]. */
function makeStructuredClone(g) {
  var tagOf = Object.prototype.toString, hasOwn = Object.prototype.hasOwnProperty;
  var ERROR_NAMES = { Error: 1, EvalError: 1, RangeError: 1, ReferenceError: 1, SyntaxError: 1, TypeError: 1, URIError: 1 };
  var TA = Object.getPrototypeOf(Uint8Array.prototype);
  var taTag = Object.getOwnPropertyDescriptor(TA, Symbol.toStringTag).get;
  function getter(proto, name) { var d = proto && Object.getOwnPropertyDescriptor(proto, name); return d && d.get; }
  var abLength = getter(ArrayBuffer.prototype, "byteLength"), dvLength = getter(DataView.prototype, "byteLength");
  var mapSize = getter(Map.prototype, "size"), setSize = getter(Set.prototype, "size"), reSource = getter(RegExp.prototype, "source");
  var sabLength = typeof SharedArrayBuffer === "function" ? getter(SharedArrayBuffer.prototype, "byteLength") : null;
  var isError = typeof Error.isError === "function" ? Error.isError : function (v) { return tagOf.call(v) === "[object Error]"; };
  var NOT_CLONEABLE = { "[object Promise]": 1, "[object WeakMap]": 1, "[object WeakSet]": 1, "[object WeakRef]": 1, "[object FinalizationRegistry]": 1,
    "[object Symbol]": 1, "[object Generator]": 1, "[object AsyncGenerator]": 1, "[object Map Iterator]": 1, "[object Set Iterator]": 1,
    "[object Array Iterator]": 1, "[object String Iterator]": 1, "[object RegExp String Iterator]": 1 };
  var PLATFORM = ["Node", "Event", "EventTarget", "NodeList", "HTMLCollection", "NamedNodeMap", "DOMTokenList", "CSSStyleDeclaration",
    "CSSStyleSheet", "CSSRule", "Location", "Navigator", "Storage", "Headers", "Request", "Response", "URL", "URLSearchParams", "AbortController",
    "AbortSignal", "WebSocket", "Worker", "XMLHttpRequest", "FormData", "FileReader", "MediaQueryList", "IntersectionObserver", "ResizeObserver",
    "MutationObserver", "CanvasRenderingContext2D", "TextEncoder", "TextDecoder", "Window"];
  function brand(fn, v) { if (!fn) return false; try { fn.call(v); return true; } catch (e) { return false; } }
  function dce(what) {
    var m = what + " could not be cloned.";
    return typeof g.DOMException === "function" ? new g.DOMException(m, "DataCloneError") : Object.assign(new Error(m), { name: "DataCloneError", code: 25 });
  }
  function describe(v) { try { return typeof v === "function" ? String(v) : typeof v === "symbol" ? String(v) : tagOf.call(v); } catch (e) { return "#<Object>"; } }
  function isPlatform(v) {
    var proto = Object.getPrototypeOf(v);
    if (proto === Object.prototype || proto === null) return false;
    if (v === g || typeof v.nodeType === "number") return true;
    for (var i = 0; i < PLATFORM.length; i++) {
      var C = g[PLATFORM[i]];
      try { if (typeof C === "function" && v instanceof C) return true; } catch (e) { }
    }
    return false;
  }
  function isInstance(name, v) { var C = g[name]; try { return typeof C === "function" && v instanceof C; } catch (e) { return false; } }
  function bytesOf(buf) { return new Uint8Array(buf.slice(0)); }

  function serialize(value, transfer) {
    var memory = new Map(), table = [], moved = new Map();
    if (transfer !== undefined && transfer !== null) {
      var list = Array.prototype.slice.call(transfer);
      list.forEach(function (b) {
        if (!brand(abLength, b)) throw dce(describe(b));
        if (moved.has(b)) throw dce("ArrayBuffer at index " + moved.size);
        moved.set(b, null);
      });
    }
    function enc(v) {
      if (v === null || (typeof v !== "object" && typeof v !== "function")) {
        if (typeof v === "symbol") throw dce(String(v));
        return v;
      }
      if (typeof v === "function") throw dce(describe(v));
      if (memory.has(v)) return { i: memory.get(v) };
      var idx = table.length;
      table.push(null);
      memory.set(v, idx);
      table[idx] = record(v);
      return { i: idx };
    }
    function props(v, keys) {
      var out = [];
      for (var i = 0; i < keys.length; i++) if (hasOwn.call(v, keys[i])) out.push([keys[i], enc(v[keys[i]])]);
      return out;
    }
    function record(v) {
      var tag = tagOf.call(v), p;
      if (tag === "[object Boolean]" && brand(Boolean.prototype.valueOf, v)) return ["w", "Boolean", Boolean.prototype.valueOf.call(v)];
      if (tag === "[object Number]" && brand(Number.prototype.valueOf, v)) return ["w", "Number", Number.prototype.valueOf.call(v)];
      if (tag === "[object String]" && brand(String.prototype.valueOf, v)) return ["w", "String", String.prototype.valueOf.call(v)];
      if (typeof BigInt === "function" && tag === "[object BigInt]" && brand(BigInt.prototype.valueOf, v)) return ["w", "BigInt", BigInt.prototype.valueOf.call(v)];
      if (tag === "[object Date]" && brand(Date.prototype.getTime, v)) return ["d", Date.prototype.getTime.call(v)];
      if (tag === "[object RegExp]" && brand(reSource, v)) return ["r", reSource.call(v), v.flags];
      if (brand(sabLength, v)) throw dce("SharedArrayBuffer");
      if (brand(abLength, v)) {
        if (v.detached === true) throw dce("ArrayBuffer (detached)");
        var bytes;
        if (moved.has(v)) { var nb = v.transfer(); bytes = new Uint8Array(nb); } else bytes = bytesOf(v);
        return ["ab", bytes, v.resizable ? v.maxByteLength : null];
      }
      if (taTag.call(v) !== undefined) {
        var tn = taTag.call(v), to = v.byteOffset, tl = v.length;	/* read before the buffer may be detached by a transfer */
        return ["v", tn, enc(v.buffer), to, tl];
      }
      if (brand(dvLength, v)) { var dof = v.byteOffset, dln = v.byteLength; return ["v", "DataView", enc(v.buffer), dof, dln]; }
      if (brand(mapSize, v)) {
        var entries = [];
        Map.prototype.forEach.call(v, function (val, k) { entries.push([k, val]); });
        return ["m", entries.map(function (e) { return [enc(e[0]), enc(e[1])]; })];
      }
      if (brand(setSize, v)) {
        var values = [];
        Set.prototype.forEach.call(v, function (val) { values.push(val); });
        return ["s", values.map(enc)];
      }
      if (isInstance("DOMException", v)) {
        var xs = hasOwn.call(v, "stack") ? v.stack : undefined;
        return ["x", String(v.name), String(v.message), typeof xs === "string" ? xs : undefined];
      }
      if (isInstance("Blob", v) && v._b) {
        if (isInstance("File", v)) return ["f", new Uint8Array(v._b), v.type, v.name, v.lastModified];
        return ["bl", new Uint8Array(v._b), v.type];
      }
      if (isError(v) && !isPlatform(v)) {
        var name = v.name;
        if (!ERROR_NAMES[name]) name = "Error";
        var md = Object.getOwnPropertyDescriptor(v, "message"), message = md && hasOwn.call(md, "value") ? String(md.value) : undefined;
        var sd = Object.getOwnPropertyDescriptor(v, "stack"), stack = sd && hasOwn.call(sd, "value") && typeof sd.value === "string" ? sd.value : undefined;
        var cd = Object.getOwnPropertyDescriptor(v, "cause"), hasCause = !!(cd && hasOwn.call(cd, "value"));
        var rec = ["e", name, message, stack, hasCause, null];
        if (hasCause) rec[5] = enc(cd.value);
        return rec;
      }
      if (Array.isArray(v)) return ["a", v.length, props(v, Object.keys(v))];
      if (isPlatform(v)) throw dce(describe(v));
      if (NOT_CLONEABLE[tag]) throw dce(describe(v));
      return ["o", props(v, Object.keys(v))];
    }
    var root = enc(value);
    moved.forEach(function (x, b) { /* the sender's buffers were detached by record() when reached; unreached ones are detached too */
      if (b.detached !== true) { try { b.transfer(); } catch (e) { } }
    });
    return { __sc: 1, t: table, v: root };
  }

  function deserialize(tree) {
    var t = tree.t, objs = new Array(t.length), i, r;
    function dec(x) { return x !== null && typeof x === "object" ? objs[x.i] : x; }
    function ctor(name) {
      var C = g[name];
      if (typeof C !== "function") throw dce(name);
      return C;
    }
    for (i = 0; i < t.length; i++) {
      r = t[i];
      switch (r[0]) {
        case "o": objs[i] = {}; break;
        case "a": objs[i] = new Array(r[1]); break;
        case "d": objs[i] = new Date(r[1]); break;
        case "r": objs[i] = new RegExp(r[1], r[2]); break;
        case "w": objs[i] = Object(r[2]); break;
        case "m": objs[i] = new Map(); break;
        case "s": objs[i] = new Set(); break;
        case "ab":
          var b = r[2] !== null && r[2] !== undefined ? new ArrayBuffer(r[1].length, { maxByteLength: r[2] }) : new ArrayBuffer(r[1].length);
          new Uint8Array(b).set(r[1]);
          objs[i] = b;
          break;
        case "e":
          var E = ERROR_NAMES[r[1]] && typeof g[r[1]] === "function" ? g[r[1]] : Error, e = r[2] === undefined ? new E() : new E(r[2]);
          if (r[3] !== undefined) Object.defineProperty(e, "stack", { value: r[3], writable: true, configurable: true, enumerable: false });
          objs[i] = e;
          break;
        case "x":
          var X = ctor("DOMException"), x = new X(r[2], r[1]);
          if (r[3] !== undefined) Object.defineProperty(x, "stack", { value: r[3], writable: true, configurable: true, enumerable: false });
          objs[i] = x;
          break;
        case "bl": objs[i] = new (ctor("Blob"))([r[1]], { type: r[2] }); break;
        case "f": objs[i] = new (ctor("File"))([r[1]], r[3], { type: r[2], lastModified: r[4] }); break;
        case "v": break;
        default: throw dce("record " + r[0]);
      }
    }
    for (i = 0; i < t.length; i++) {
      r = t[i];
      if (r[0] !== "v") continue;
      var buf = dec(r[2]), V = ctor(r[1]);
      objs[i] = new V(buf, r[3], r[4]);
    }
    for (i = 0; i < t.length; i++) {
      r = t[i];
      var o = objs[i], list, j;
      if (r[0] === "o") list = r[1];
      else if (r[0] === "a") list = r[2];
      else if (r[0] === "m") {
        for (j = 0; j < r[1].length; j++) o.set(dec(r[1][j][0]), dec(r[1][j][1]));
        continue;
      } else if (r[0] === "s") {
        for (j = 0; j < r[1].length; j++) o.add(dec(r[1][j]));
        continue;
      } else if (r[0] === "e") {
        if (r[4]) Object.defineProperty(o, "cause", { value: dec(r[5]), writable: true, configurable: true, enumerable: false });
        continue;
      } else continue;
      for (j = 0; j < list.length; j++)
        Object.defineProperty(o, list[j][0], { value: dec(list[j][1]), writable: true, configurable: true, enumerable: true });
    }
    return dec(tree.v);
  }

  return { serialize: serialize, deserialize: deserialize, clone: function (value, transfer) { return deserialize(serialize(value, transfer)); } };
}
/* ==== structured clone end ==== */
