#!/usr/bin/env python3
"""CiukiOS message catalogs (fx-l10n, docs/design/localization.md).

  l10n.py extract [--domain D ...]      update <catalog>/it.po from the marked strings
                                        (new entries empty, unused entries removed)
  l10n.py check   [--domain D ...]      fail on missing/unused/fuzzy entries, broken
                                        format specifiers or accelerators, wrong text domain
  l10n.py compile --out DIR             check, then write DIR/<lang>/LC_MESSAGES/<domain>.mo
                                        (GNU MO, deterministic) and DIR/manifest.json
  l10n.py stats   [--json]              marked/translated strings per domain and area
  l10n.py lint    [--area A] [--max N]  unmarked user-visible English literals per area

Marked strings: _("..."), N_("..."), C_("ctx", "..."), NC_("ctx", "..."),
P_("one", "many", n), PC_("ctx", "one", "many", n) in the domain's .c/.h/.inc
files. Pure Python, no gettext tools needed; output is byte-for-byte stable.
SPDX-License-Identifier: MIT"""

import argparse
import hashlib
import json
import re
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONFIG = ROOT / "config/l10n.json"
SOURCE_SUFFIXES = (".c", ".h", ".inc")
MARKERS = {"_": (0, False), "N_": (0, False), "C_": (1, False), "NC_": (1, False),
           "P_": (0, True), "PC_": (1, True)}
EXPANDING = ("_", "C_", "P_", "PC_")      # need CIUKI_TEXT_DOMAIN at expansion
ACCEL_GROUP = ("menu:", "dialog:", "page:")  # contexts whose access keys must be unique (access_key_errors)
FORMAT = re.compile(r"%(?:(\d+)\$)?[-+ #0']*(?:\*(?:\d+\$)?|\d+)?(?:\.(?:\*(?:\d+\$)?|\d+))?(hh|h|ll|l|L|q|j|z|Z|t)?([diouxXeEfFgGaAcspn%])")


class L10nError(Exception):
    pass


@dataclass
class Message:
    context: str | None
    msgid: str
    plural: str | None = None
    refs: list[str] = field(default_factory=list)

    @property
    def key(self):
        return (self.context, self.msgid)


@dataclass
class Entry:
    context: str | None
    msgid: str
    plural: str | None
    strs: list[str]
    refs: list[str] = field(default_factory=list)
    flags: list[str] = field(default_factory=list)
    comments: list[str] = field(default_factory=list)
    obsolete: bool = False

    @property
    def key(self):
        return (self.context, self.msgid)


def load_config(root=ROOT):
    data = json.loads((root / "config/l10n.json").read_text())
    return data


# ---------------------------------------------------------------- C scanning

ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "a": "\a", "b": "\b", "f": "\f", "v": "\v",
           "\\": "\\", "'": "'", '"': '"', "?": "?", "e": "\x1b"}


def c_unescape(body: str) -> str:
    out = bytearray()
    i = 0
    raw = body
    while i < len(raw):
        ch = raw[i]
        if ch != "\\":
            out += ch.encode("utf-8")
            i += 1
            continue
        i += 1
        if i >= len(raw):
            break
        e = raw[i]
        if e in ESCAPES:
            out += ESCAPES[e].encode()
            i += 1
        elif e == "x":
            j = i + 1
            while j < len(raw) and raw[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(int(raw[i + 1:j] or "0", 16) & 0xff)
            i = j
        elif e in "01234567":
            j = i
            while j < len(raw) and j < i + 3 and raw[j] in "01234567":
                j += 1
            out.append(int(raw[i:j], 8) & 0xff)
            i = j
        else:
            out += e.encode()
            i += 1
    return out.decode("utf-8", errors="surrogateescape")


def blank_comments(text: str) -> str:
    """Replace comments with spaces (newlines kept), leaving literals intact."""
    out = list(text)
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            q = c
            i += 1
            while i < n and text[i] != q and text[i] != "\n":
                i += 2 if text[i] == "\\" else 1
            i += 1
        elif text.startswith("//", i):
            while i < n and text[i] != "\n":
                out[i] = " "
                i += 1
        elif text.startswith("/*", i):
            while i < n and not text.startswith("*/", i):
                if text[i] != "\n":
                    out[i] = " "
                i += 1
            for k in range(i, min(i + 2, n)):
                out[k] = " "
            i += 2
        else:
            i += 1
    return "".join(out)


STRING = re.compile(r'(?:\b(?:u8|L|u|U))?"((?:[^"\\\n]|\\.)*)"')


def literal_sequence(text: str, pos: int):
    """Adjacent string literals from pos (whitespace between them); returns
    (decoded string, end position) or (None, pos)."""
    parts = []
    i = pos
    while True:
        while i < len(text) and text[i] in " \t\r\n":
            i += 1
        m = STRING.match(text, i)
        if not m:
            break
        parts.append(c_unescape(m.group(1)))
        i = m.end()
    return ("".join(parts), i) if parts else (None, pos)


MARKER = re.compile(r"(?<![A-Za-z0-9_])(PC_|NC_|N_|C_|P_|_)\s*\(")


def scan_markers(text: str):
    """Yield (marker, context, msgid, plural, line) for literal marker calls."""
    clean = blank_comments(text)
    for m in MARKER.finditer(clean):
        name = m.group(1)
        line_start = clean.rfind("\n", 0, m.start()) + 1
        if clean[line_start:m.start()].lstrip().startswith("#define"):
            continue                                   # the macro definitions themselves
        ctx_args, plural = MARKERS[name]
        i = m.end()
        values = []
        for _arg in range(ctx_args + 1 + (1 if plural else 0)):
            value, end = literal_sequence(clean, i)
            if value is None:
                break
            values.append(value)
            j = end
            while j < len(clean) and clean[j] in " \t\r\n":
                j += 1
            if j < len(clean) and clean[j] == ",":
                i = j + 1
            elif j < len(clean) and clean[j] == ")":
                i = j
            else:
                values = []
                break
        need = ctx_args + 1 + (1 if plural else 0)
        if len(values) < need:
            continue
        line = clean.count("\n", 0, m.start()) + 1
        context = values[0] if ctx_args else None
        msgid = values[ctx_args]
        yield name, context, msgid, (values[ctx_args + 1] if plural else None), line


def domain_files(root: Path, spec) -> list[Path]:
    files = []
    for source in spec["sources"]:
        base = root / source
        for path in sorted(base.rglob("*")):
            if path.suffix in SOURCE_SUFFIXES and path.is_file() and "/po/" not in path.as_posix():
                files.append(path)
    return files


def extract_domain(root: Path, spec):
    messages: dict = {}
    order = []
    usage = {}
    for path in domain_files(root, spec):
        rel = path.relative_to(root).as_posix()
        text = path.read_text(encoding="utf-8", errors="surrogateescape")
        for name, context, msgid, plural, line in scan_markers(text):
            usage.setdefault(rel, set()).add(name)
            if not msgid:
                raise L10nError(f"{rel}:{line}: empty msgid")
            key = (context, msgid)
            m = messages.get(key)
            if m is None:
                m = messages[key] = Message(context, msgid, plural)
                order.append(key)
            elif (m.plural or None) != (plural or None):
                raise L10nError(f"{rel}:{line}: {msgid!r} used with and without the same plural")
            if rel not in m.refs:
                m.refs.append(rel)
    return [messages[k] for k in order], usage


# ---------------------------------------------------------------- PO files

def po_quote(s: str) -> str:
    s = s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\t", "\\t").replace("\r", "\\r")
    return '"' + s + '"'


def po_unquote(s: str) -> str:
    s = s.strip()
    if len(s) < 2 or s[0] != '"' or s[-1] != '"':
        raise L10nError(f"bad PO string {s!r}")
    return c_unescape(s[1:-1])


def parse_po(text: str, name="catalog"):
    entries = []
    cur = None
    last = None

    def flush():
        nonlocal cur
        if cur is not None and "msgid" in cur:
            strs = cur.get("msgstr")
            if strs is None:
                strs = [cur["msgstr_n"].get(i, "") for i in range(max(cur["msgstr_n"]) + 1)] if cur.get("msgstr_n") else [""]
            else:
                strs = [strs]
            entries.append(Entry(cur.get("msgctxt"), cur["msgid"], cur.get("msgid_plural"), strs,
                                 cur.get("refs", []), cur.get("flags", []), cur.get("comments", []), cur.get("obsolete", False)))
        cur = None

    for number, raw in enumerate(text.splitlines(), 1):
        line = raw.rstrip("\n")
        if not line.strip():
            flush()
            last = None
            continue
        obsolete = line.startswith("#~")
        if obsolete:
            line = line[2:].lstrip()
        if line.startswith("#") and not obsolete:
            if cur is not None and "msgid" in cur and last not in (None, "comment"):
                flush()
            cur = cur or {}
            if line.startswith("#:"):
                cur.setdefault("refs", []).extend(line[2:].split())
            elif line.startswith("#,"):
                cur.setdefault("flags", []).extend(f.strip() for f in line[2:].split(",") if f.strip())
            else:
                cur.setdefault("comments", []).append(line)
            last = "comment"
            continue
        m = re.match(r"(msgctxt|msgid_plural|msgid|msgstr(?:\[(\d+)\])?)\s+(\".*\")\s*$", line)
        if m:
            keyword = m.group(1)
            if keyword in ("msgctxt",) or (keyword == "msgid" and cur is not None and "msgid" in cur):
                if cur is not None and "msgid" in cur:
                    flush()
            cur = cur or {}
            if obsolete:
                cur["obsolete"] = True
            value = po_unquote(m.group(3))
            if keyword.startswith("msgstr["):
                cur.setdefault("msgstr_n", {})[int(m.group(2))] = value
                last = ("msgstr_n", int(m.group(2)))
            else:
                cur[keyword] = value
                last = keyword
            continue
        if line.strip().startswith('"') and cur is not None and last not in (None, "comment"):
            value = po_unquote(line)
            if isinstance(last, tuple):
                cur["msgstr_n"][last[1]] += value
            else:
                cur[last] += value
            continue
        raise L10nError(f"{name}:{number}: cannot parse {raw!r}")
    flush()
    return entries


def header_text(domain: str, lang: str, plural_forms: str) -> str:
    return (f"Project-Id-Version: CiukiOS {domain}\n"
            f"Language: {lang}\n"
            "MIME-Version: 1.0\n"
            "Content-Type: text/plain; charset=UTF-8\n"
            "Content-Transfer-Encoding: 8bit\n"
            f"Plural-Forms: {plural_forms}\n")


def has_format(s: str) -> bool:
    return any(m.group(3) != "%" for m in FORMAT.finditer(s))


def format_po(domain: str, lang: str, plural_forms: str, entries: list[Entry]) -> str:
    out = [f"# CiukiOS {domain}: {lang} translation (fx-l10n). Glossary and rules: docs/design/localization.md.",
           "# Generated entries are kept in source order by scripts/l10n.py extract; edit msgstr only.",
           'msgid ""', 'msgstr ""']
    for line in header_text(domain, lang, plural_forms).splitlines(keepends=True):
        out.append(po_quote(line))
    for e in entries:
        out.append("")
        for c in e.comments:
            out.append(c)
        if e.refs:
            out.append("#: " + " ".join(e.refs))
        flags = [f for f in e.flags if f not in ("c-format", "fuzzy")]
        if "fuzzy" in e.flags:
            flags.insert(0, "fuzzy")
        if has_format(e.msgid) or (e.plural and has_format(e.plural)):
            flags.append("c-format")
        if flags:
            out.append("#, " + ", ".join(flags))
        if e.context is not None:
            out.append("msgctxt " + po_quote(e.context))
        out.append("msgid " + po_quote(e.msgid))
        if e.plural is not None:
            out.append("msgid_plural " + po_quote(e.plural))
            for i, s in enumerate(e.strs):
                out.append(f"msgstr[{i}] " + po_quote(s))
        else:
            out.append("msgstr " + po_quote(e.strs[0] if e.strs else ""))
    return "\n".join(out) + "\n"


# ---------------------------------------------------------------- checks

def specifiers(s: str):
    found = []
    for m in FORMAT.finditer(s):
        if m.group(3) == "%":
            continue
        conv = m.group(3)
        conv = {"i": "d", "X": "x", "E": "e", "F": "f", "G": "g", "A": "a"}.get(conv, conv)
        found.append((m.group(1), (m.group(2) or "") + conv))
    if any(p for p, _ in found):
        return sorted(found)
    return found


def accelerators(s: str) -> list[str]:
    keys = []
    i = 0
    while i < len(s):
        if s[i] == "&":
            if i + 1 < len(s) and s[i + 1] == "&":
                i += 2
                continue
            if i + 1 >= len(s) or s[i + 1].isspace():   # "Date & Time": a literal ampersand, as GNU msgfmt counts it
                i += 1
                continue
            keys.append(s[i + 1])
        i += 1
    return keys


# Unambiguous Italian words only: e/è, si/sì, da/dà, la/là and ne/né need
# grammatical context. Do not flag legitimate elisions (l'unità, po').
ITALIAN_ACCENTS = dict(pair.split(":") for pair in (
    "gia:già verra:verrà proprieta:proprietà perche:perché piu:più puo:può "
    "citta:città unita:unità modalita:modalità attivita:attività qualita:qualità "
    "velocita:velocità capacita:capacità disponibilita:disponibilità identita:identità "
    "possibilita:possibilità necessita:necessità validita:validità sara:sarà cosi:così "
    "pero:però giu:giù nonche:nonché affinche:affinché finche:finché anziche:anziché "
    "cioe:cioè lunedi:lunedì martedi:martedì mercoledi:mercoledì giovedi:giovedì "
    "venerdi:venerdì realta:realtà utilita:utilità priorita:priorità quantita:quantità "
    "entita:entità responsabilita:responsabilità funzionalita:funzionalità "
    "compatibilita:compatibilità accessibilita:accessibilità visibilita:visibilità "
    "profondita:profondità difficolta:difficoltà integrita:integrità "
    "elettricita:elettricità luminosita:luminosità intensita:intensità "
    "connettivita:connettività autenticita:autenticità autorita:autorità "
    "continuita:continuità vulnerabilita:vulnerabilità"
).split())


def italian_accent_errors(text: str) -> list[str]:
    # Accelerators can occur inside a word, e.g. Propriet&à / Proprie&ta.
    text = text.replace("&&", "\0").replace("&", "")
    errors = []
    for match in re.finditer(r"\b[^\W\d_]+\b", text):
        word = match.group()
        correct = ITALIAN_ACCENTS.get(word.lower())
        if correct:
            errors.append(f"Italian accent: {word!r} must be {correct!r}")
    for match in re.finditer(r"\b[eE]['’](?=\s|[.,;:!?]|$)", text):
        errors.append(f"Italian accent: {match.group()!r} must be 'è' (or 'È')")
    return errors


def check_entry(where: str, e: Entry, nplurals: int) -> list[str]:
    errors = []
    sources = [e.msgid] if e.plural is None else [e.msgid] + [e.plural] * (nplurals - 1)
    if e.plural is not None and len(e.strs) != nplurals:
        errors.append(f"{where}: {e.msgid!r}: {len(e.strs)} plural forms, expected {nplurals}")
        return errors
    if "fuzzy" in e.flags:
        errors.append(f"{where}: {e.msgid!r}: fuzzy translation")
    for source, target in zip(sources, e.strs):
        if not target:
            errors.append(f"{where}: missing translation of {e.msgid!r}" + (f" (context {e.context!r})" if e.context else ""))
            continue
        if specifiers(source) != specifiers(target):
            errors.append(f"{where}: {e.msgid!r}: format specifiers {specifiers(source)} != {specifiers(target)} in {target!r}")
        sa, ta = accelerators(source), accelerators(target)
        if len(sa) != len(ta):
            errors.append(f"{where}: {e.msgid!r}: {len(sa)} accelerator(s) in the source, {len(ta)} in {target!r}")
        elif any(not k or not (k.isalnum() or k == "?") for k in ta):   # "&?" is Windows Italian's help menu
            errors.append(f"{where}: {e.msgid!r}: accelerator not on a letter or digit in {target!r}")
        if source.endswith("...") != target.endswith("..."):
            errors.append(f"{where}: {e.msgid!r}: ellipsis must be kept in {target!r}")
        if source.endswith("\n") != target.endswith("\n"):
            errors.append(f"{where}: {e.msgid!r}: trailing newline differs in {target!r}")
    return errors


def domain_text_domain(root: Path, spec) -> str | None:
    header = root / spec["sources"][0] / "l10n.h"
    if not header.is_file():
        return None
    m = re.search(r'#define\s+CIUKI_TEXT_DOMAIN\s+"([^"]+)"', header.read_text())
    return m.group(1) if m else None


def check_domain(root: Path, cfg, name: str, lang: str = "it"):
    spec = cfg["domains"][name]
    language = cfg["languages"][lang]
    nplurals = int(re.search(r"nplurals\s*=\s*(\d+)", language["plural_forms"]).group(1))
    errors = []
    messages, usage = extract_domain(root, spec)
    expanding = sorted(f for f, used in usage.items() if used & set(EXPANDING))
    if expanding:
        declared = domain_text_domain(root, spec)
        if declared != name:
            errors.append(f"{name}: {spec['sources'][0]}/l10n.h must define CIUKI_TEXT_DOMAIN \"{name}\" (found {declared!r})")
        for rel in expanding:
            path = root / rel
            if path.suffix == ".h":
                errors.append(f"{rel}: headers must not expand _(), C_() or P_() (the includer's domain would apply); use N_()/NC_()")
            elif path.suffix == ".c" and not re.search(r'#\s*include\s+"(?:\./)?l10n\.h"', path.read_text(errors="replace")):
                errors.append(f"{rel}: uses _(), C_() or P_() without #include \"l10n.h\"")
    catalog = root / spec["catalog"] / f"{lang}.po"
    if not catalog.is_file():
        if messages:
            errors.append(f"{name}: {len(messages)} marked strings but no catalog {catalog.relative_to(root)} (run scripts/l10n.py extract --domain {name})")
        return errors, messages, []
    entries = [e for e in parse_po(catalog.read_text(encoding="utf-8"), str(catalog)) if not e.obsolete]
    where = catalog.relative_to(root).as_posix()
    header = [e for e in entries if e.msgid == "" and e.context is None]
    entries = [e for e in entries if not (e.msgid == "" and e.context is None)]
    if len(header) != 1:
        errors.append(f"{where}: missing PO header")
    else:
        text = header[0].strs[0]
        if f"Plural-Forms: {language['plural_forms']}" not in text:
            errors.append(f"{where}: header Plural-Forms must be '{language['plural_forms']}'")
        if "charset=UTF-8" not in text:
            errors.append(f"{where}: header must declare charset=UTF-8")
    wanted = {m.key: m for m in messages}
    seen = set()
    for e in entries:
        if e.key in seen:
            errors.append(f"{where}: duplicate entry {e.msgid!r}")
        seen.add(e.key)
        m = wanted.get(e.key)
        if m is None:
            errors.append(f"{where}: unused entry {e.msgid!r}" + (f" (context {e.context!r})" if e.context else "") + " (run scripts/l10n.py extract)")
            continue
        if (m.plural or None) != (e.plural or None):
            errors.append(f"{where}: {e.msgid!r}: plural form differs from the source")
            continue
        try:
            for s in e.strs:
                s.encode("utf-8")
        except UnicodeEncodeError:
            errors.append(f"{where}: {e.msgid!r}: translation is not valid UTF-8")
        errors += check_entry(where, e, nplurals)
        if lang == "it":
            for target in e.strs:
                errors += [f"{where}: {e.msgid!r}: {error}" for error in italian_accent_errors(target)]
    for key, m in wanted.items():
        if key not in seen:
            errors.append(f"{where}: missing entry {m.msgid!r}" + (f" (context {m.context!r})" if m.context else "") + " (run scripts/l10n.py extract)")
    errors += access_key_errors(root, cfg, name, entries, where)
    return errors, messages, entries


# ---------------------------------------------------------------- access keys

# fx-rtfm round 2 (docs/design/localization.md section 10): an access key is unique among the items one menu,
# dialog or property page shows at once, in English (the msgid) and in every catalogue. The groups are
#   1. a catalogue context "menu:<x>", "dialog:<x>" or "page:<x>" (D11): one menu, dialog or page;
#   2. a menu built in code (native menus): a `struct du_menu`/`struct du_menu_item` array initializer; the
#      elements a function assigns to one array as `(struct du_menu_item){...}`/`(struct du_menu){...}`; and the
#      calls of a file's builder functions (config "access_key_builders") between two du_popup(), return or else.
# Mutually exclusive items (a label that replaces another) are listed in config "access_key_exclusive" with
# their reason; an entry that matches no duplicate is itself an error, so the list cannot go stale.
MENU_ARRAY = re.compile(r"struct\s+du_menu(?:_item)?\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{")
MENU_ELEMENT = re.compile(r"([A-Za-z_][\w.]*(?:->\w+)*)\s*\[[^\]]*\]\s*=\s*\(\s*(?:const\s+)?struct\s+du_menu(?:_item)?\s*\)\s*\{")
MENU_CUT = re.compile(r"\bdu_popup\s*\(|\breturn\b|\}\s*else\b")
FUNCTION_HEAD = re.compile(r"(\w+)\s*\((?:[^()]|\([^()]*\))*\)\s*$")
C_KEYWORDS = {"if", "for", "while", "switch", "do", "else", "sizeof", "return"}


def _closing(text: str, i: int, opening="{", closing="}") -> int:
    depth = 0
    while i < len(text):
        c = text[i]
        if c == '"' or c == "'":
            i += 1
            while i < len(text) and text[i] != c:
                i += 2 if text[i] == "\\" else 1
        elif c == opening:
            depth += 1
        elif c == closing:
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return len(text)


def _functions(clean: str):
    """(name, body start, body end) of the top-level function bodies."""
    out, i, last = [], 0, 0
    while i < len(clean):
        c = clean[i]
        if c == '"' or c == "'":
            i += 1
            while i < len(clean) and clean[i] != c:
                i += 2 if clean[i] == "\\" else 1
            i += 1
            continue
        if c in ";}":
            last = i + 1
        elif c == "{":
            end = _closing(clean, i)
            head = FUNCTION_HEAD.search(clean[last:i])
            if head and head.group(1) not in C_KEYWORDS:
                out.append((head.group(1), i, end))
            i = last = end + 1
            continue
        i += 1
    return out


def _labels(text: str):
    return [(context, msgid) for _name, context, msgid, _plural, _line in scan_markers(text)]


def code_menu_groups(path: Path, rel: str, builders=()):
    """{group id: [element, ...]} for the menus built in one source file; an element is the list of
    (context, msgid) labels it may show (several only for alternatives such as a ternary)."""
    clean = blank_comments(path.read_text(encoding="utf-8", errors="surrogateescape"))
    functions = _functions(clean)

    def owner(pos):
        for name, start, end in functions:
            if start < pos < end:
                return name, start
        return None, 0

    groups = {}
    for m in MENU_ARRAY.finditer(clean):
        start = m.end() - 1
        body, i, elements = clean[start + 1:_closing(clean, start)], 0, []
        while i < len(body):
            if body[i] == "{":
                j = _closing(body, i)
                elements.append(_labels(body[i:j + 1]))
                i = j + 1
            else:
                i += 1
        function = owner(m.start())[0]
        groups.setdefault(f"{rel}:{function + '()/' if function else ''}{m.group(1)}", []).extend(elements)
    for m in MENU_ELEMENT.finditer(clean):
        start = m.end() - 1
        function = owner(m.start())[0]
        groups.setdefault(f"{rel}:{function + '()/' if function else ''}{m.group(1)}", []).append(
            _labels(clean[start:_closing(clean, start) + 1]))
    if builders:
        call = re.compile(r"(?<![\w.>])(" + "|".join(map(re.escape, builders)) + r")\s*\(")
        for m in call.finditer(clean):
            function, body = owner(m.start())
            if not function or function in builders:
                continue
            segment = len(MENU_CUT.findall(clean, body, m.start()))
            open_paren = m.end() - 1
            labels = _labels(clean[open_paren:_closing(clean, open_paren, "(", ")") + 1])
            if labels:
                groups.setdefault(f"{rel}:{function}()#{segment}", []).append(labels)
    return {k: v for k, v in groups.items() if sum(1 for e in v if e) > 1}


def _duplicates(elements, shown):
    """{key: [msgid, ...]} for keys two elements of one group share; shown(context, msgid) is the label shown."""
    keys = {}
    for element in elements:
        own = {}
        for context, msgid in element:
            label = shown(context, msgid)
            for k in accelerators(label or ""):
                own.setdefault(k.lower(), msgid)
        for k, msgid in own.items():
            keys.setdefault(k, []).append(msgid)
    return {k: v for k, v in keys.items() if len(set(v)) > 1}


def access_key_groups(root: Path, cfg, name: str, entries):
    """[(group id, [element, ...])] of one domain: catalogue contexts first, then menus built in code."""
    groups = {}
    for e in entries:
        if e.context and e.context.startswith(ACCEL_GROUP):
            groups.setdefault(e.context, []).append([(e.context, e.msgid)])
    builders = cfg.get("access_key_builders", {})
    for path in domain_files(root, cfg["domains"][name]):
        rel = path.relative_to(root).as_posix()
        groups.update(code_menu_groups(path, rel, tuple(builders.get(rel, ()))))
    return list(groups.items())


def access_key_errors(root: Path, cfg, name: str, entries, where: str):
    translated = {e.key: e.strs[0] for e in entries if e.strs}
    exclusive = [x for x in cfg.get("access_key_exclusive", []) if x.get("domain") == name]
    used, errors, reported = set(), [], set()
    for group, elements in access_key_groups(root, cfg, name, entries):
        for language, shown in (("English", lambda c, m: m), ("Italian", lambda c, m: translated.get((c, m), ""))):
            for k, msgids in sorted(_duplicates(elements, shown).items()):
                excuse = next((i for i, x in enumerate(exclusive) if x["group"] == group and set(msgids) <= set(x["labels"])), None)
                if excuse is not None:
                    used.add(excuse)
                    continue
                labels = sorted(set(msgids)) if language == "English" else sorted({translated.get((c, m), m) for el in elements for c, m in el if m in msgids})
                line = f"{where}: access key '{k}' twice in {group} ({language}): {labels}"
                if (language, k, tuple(labels)) not in reported:
                    reported.add((language, k, tuple(labels)))
                    errors.append(line)
    for i, x in enumerate(exclusive):
        if i not in used:
            errors.append(f"config/l10n.json: access_key_exclusive entry {x['group']} {x['labels']} matches no duplicate (remove it)")
    return errors


# ---------------------------------------------------------------- MO files

def mo_bytes(header: str, entries: list[Entry]) -> bytes:
    pairs = [(b"", header.encode("utf-8"))]
    for e in entries:
        key = (e.context + "\x04" if e.context is not None else "") + e.msgid
        original = key.encode("utf-8")
        if e.plural is not None:
            original += b"\0" + e.plural.encode("utf-8")
        pairs.append((original, b"\0".join(s.encode("utf-8") for s in e.strs)))
    pairs.sort(key=lambda p: p[0].split(b"\0")[0])
    n = len(pairs)
    originals = 28
    translations = originals + 8 * n
    data_at = translations + 8 * n
    table_o, table_t, blob = [], [], bytearray()
    for original, _ in pairs:
        table_o.append((len(original), data_at + len(blob)))
        blob += original + b"\0"
    for _, translated in pairs:
        table_t.append((len(translated), data_at + len(blob)))
        blob += translated + b"\0"
    out = bytearray(struct.pack("<7I", 0x950412de, 0, n, originals, translations, 0, data_at))
    for length, offset in table_o:
        out += struct.pack("<2I", length, offset)
    for length, offset in table_t:
        out += struct.pack("<2I", length, offset)
    return bytes(out + blob)


def compile_all(root: Path, out: Path, cfg=None):
    cfg = cfg or load_config(root)
    errors = []
    written = {}
    for lang, language in sorted(cfg["languages"].items()):
        for name in sorted(cfg["domains"]):
            e, messages, entries = check_domain(root, cfg, name, lang)
            errors += e
            if e or not entries:
                continue
            header = header_text(name, lang, language["plural_forms"])
            data = mo_bytes(header, entries)
            target = out / lang / "LC_MESSAGES" / f"{name}.mo"
            written[target.relative_to(out).as_posix()] = data
    if errors:
        raise L10nError("\n".join(errors))
    out.mkdir(parents=True, exist_ok=True)
    for old in sorted(out.rglob("*.mo")):
        if old.relative_to(out).as_posix() not in written:
            old.unlink()
    for rel, data in sorted(written.items()):
        target = out / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.is_file() or target.read_bytes() != data:
            target.write_bytes(data)
    manifest = {"schema": 1, "files": {rel: {"sha256": hashlib.sha256(d).hexdigest(), "size": len(d)} for rel, d in sorted(written.items())}}
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    return written


def image_payloads(out: Path, root: Path = ROOT):
    """For scripts/build_image.py: {image path: file} and the folders."""
    written = compile_all(root, out)
    sources = {f"/System/Locale/{rel}": out / rel for rel in sorted(written)}
    directories = {"/System/Locale"}
    for rel in written:
        parts = rel.split("/")[:-1]
        for i in range(1, len(parts) + 1):
            directories.add("/System/Locale/" + "/".join(parts[:i]))
    return sources, directories


# ---------------------------------------------------------------- extract

def extract(root: Path, cfg, names, lang="it", verbose=True):
    language = cfg["languages"][lang]
    changed = []
    for name in names:
        spec = cfg["domains"][name]
        messages, _usage = extract_domain(root, spec)
        catalog = root / spec["catalog"] / f"{lang}.po"
        old = {}
        if catalog.is_file():
            for e in parse_po(catalog.read_text(encoding="utf-8"), str(catalog)):
                if e.msgid or e.context is not None:
                    old[e.key] = e
        elif not messages:
            continue
        nplurals = int(re.search(r"nplurals\s*=\s*(\d+)", language["plural_forms"]).group(1))
        entries = []
        for m in messages:
            prior = old.pop(m.key, None)
            if prior and (prior.plural or None) == (m.plural or None) and not prior.obsolete:
                strs = prior.strs if m.plural is None else (prior.strs + [""] * nplurals)[:nplurals]
                entries.append(Entry(m.context, m.msgid, m.plural, strs, m.refs, prior.flags, prior.comments))
            else:
                entries.append(Entry(m.context, m.msgid, m.plural, [""] * (nplurals if m.plural else 1), m.refs))
        text = format_po(name, lang, language["plural_forms"], entries)
        if not catalog.is_file() or catalog.read_text(encoding="utf-8") != text:
            catalog.parent.mkdir(parents=True, exist_ok=True)
            catalog.write_text(text, encoding="utf-8")
            changed.append(catalog)
        missing = sum(1 for e in entries if not all(e.strs))
        if verbose:
            print(f"{name}: {len(entries)} strings, {missing} to translate, {len(old)} unused removed -> {catalog.relative_to(root)}")
            for e in old.values():
                print(f"  removed: {e.msgid!r}")
    return changed


# ---------------------------------------------------------------- lint

UI_EXCLUDE_CALL = re.compile(r"(?<![A-Za-z0-9_])(?:f?printf\s*\(\s*stderr|fprintf|dprintf|perror|syslog|ciuki_log\w*|desk_log\w*|log_\w+|"
                             r"\w*trace\w*|\w*debug\w*|DIAG\w*|assert|_Static_assert|static_assert|serial_\w+|"
                             r"str(?:n|case|ncase)?cmp|strstr|getenv|setenv|fopen|open|stat|access|mkdir|unlink|rename|opendir|"
                             r"reg_\w+|cfg_\w+|key_\w+|strtok|sscanf|fscanf|memcmp|ends_with|starts_with|has_suffix|has_prefix)\s*\(")
LINT_IGNORE = re.compile(r"l10n-ignore|l10n:\s*ignore")
LOOKS_TECHNICAL = re.compile(r"^(?:[\w.\-+/\\:*?<>=$%#@{}\[\]|,;~^]*|[A-Z0-9_]+|[a-z0-9_.\-]+|https?://\S*|.*\.(?:exe|dll|com|bat|cfg|ini|inf|txt|png|bmp|ico|wav|mid|reg|lnk|json|elf|sys|img|iso|mo|po|so)|%[-\w.]*)$")


def lint_literal(s: str) -> bool:
    """True for a literal that looks like user-visible English text."""
    t = s.strip()
    if len(t) < 2 or not re.search(r"[A-Za-z]{2}", t):
        return False
    if LOOKS_TECHNICAL.match(t):
        return False
    if t.startswith("%") and not re.match(r"%[-\w.]*[/\\]|%[A-Z]+%", t):     # "%s\nThe report is in ..." (fx-l10n-gaps)
        bare = re.sub(r"%[-+ #0-9.*]*(?:ll|l|h|z)?[a-zA-Z%]", "", t)
        if re.search(r"[A-Za-z]{3,}[:.,]?[ \n]+[A-Za-z]{2,}", bare):
            return True
    if t.startswith(("[", "/", "\\", "--", "-", "=", ".", "#", "%", "<", "HK", "Software\\", "System\\", "SYSTEM\\", "C:", "A:", "file:", "http", "text/", "image/", "audio/", "video/", "application/")):
        return False
    if re.fullmatch(r"[\w\-]+=.*", t):            # key=value settings line
        return False
    if re.fullmatch(r"(?:%[-\w.]*[a-zA-Z]|[\s:,/()\[\]-])+", t):
        return False
    words = re.findall(r"[A-Za-z]+", t)
    if not words:
        return False
    if " " not in t and not t[0].isupper():      # identifiers, lowercase single tokens
        return False
    if " " not in t and re.fullmatch(r"[A-Z][a-z]*[A-Z]\w*", t):   # CamelCase identifiers
        return False
    return True


# fx-l10n-gaps: single-word labels and &-labels. An accelerator label ("&Save", "&OK") is always user text;
# a lone capitalized word counts only as a direct argument of a UI call, so identifiers, keys,
# file names and the English identity tables (translated at use) stay quiet.
UI_CALL = re.compile(r"(?<![A-Za-z0-9_])(?:du_add|du_set_text|du_set_title|du_message|du_menu_\w+|du_item\w*|du_tab\w*|du_window_open|"
                     r"\w*_set_text|\w*_set_title|\w*_set_label|\w*item_text|\w*menu_item\w*|\w*add_item|\w*add_menu\w*|"
                     r"\w*add_button\w*|\w*add_check\w*|\w*add_tab\w*|\w*message_box\w*|MessageBox\w*|\w*tooltip\w*)\s*\(")
SINGLE_LABEL = re.compile(r"[A-Z][a-z]{2,}(?:\.\.\.)?")
ACCEL_LABEL = re.compile(r"(?:[A-Za-z][A-Za-z ]*)?&[A-Za-z0-9][A-Za-z0-9 ]*(?:\.\.\.|:)?")


def lint_single(value: str, before: str) -> bool:
    t = value.strip()
    if "&" in t:
        return bool(ACCEL_LABEL.fullmatch(t)) and (t == "&OK" or bool(re.search(r"[a-z]", t)))
    if not SINGLE_LABEL.fullmatch(t):
        return False
    return bool(UI_CALL.search(before.rsplit(";", 1)[-1]))


def lint_file(path: Path, root: Path):
    rel = path.relative_to(root).as_posix()
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    clean = blank_comments(text)
    raw_lines = text.splitlines()
    marked_spans = []
    for m in MARKER.finditer(clean):
        depth, i = 1, m.end()
        while i < len(clean) and depth:
            depth += {"(": 1, ")": -1}.get(clean[i], 0)
            i += 1
        marked_spans.append((m.start(), i))
    findings = []
    for m in STRING.finditer(clean):
        start = m.start()
        line_no = clean.count("\n", 0, start) + 1
        line_start = clean.rfind("\n", 0, start) + 1
        line_end = clean.find("\n", start)
        line = clean[line_start:line_end if line_end >= 0 else len(clean)]
        raw = raw_lines[line_no - 1] if line_no - 1 < len(raw_lines) else ""
        if LINT_IGNORE.search(raw) or (line_no >= 2 and LINT_IGNORE.search(raw_lines[line_no - 2]) and raw_lines[line_no - 2].strip().startswith(("/*", "//"))):
            continue
        stripped = line.lstrip()
        if stripped.startswith(("#include", "#pragma", "#error", "#warning", "#line")):
            continue
        if any(a <= start < b for a, b in marked_spans):
            continue
        before = clean[max(line_start, start - 160):start]
        calls = list(UI_EXCLUDE_CALL.finditer(before))
        if calls:
            tail = before[calls[-1].end():]
            if tail.count("(") - tail.count(")") >= 0:      # still inside the excluded call
                continue
        if re.search(r"(?:==|!=)\s*$", before) or re.search(r"^\s*(?:==|!=)", clean[m.end():m.end() + 6]):
            continue
        value = c_unescape(m.group(1))
        if lint_literal(value) or lint_single(value, before):
            findings.append((rel, line_no, value))
    return findings


def lint(root: Path, cfg, areas=None):
    exclude = set(cfg.get("lint_exclude", []))
    result = {}
    for name, spec in sorted(cfg["domains"].items()):
        area = spec["area"]
        if areas and area not in areas:
            continue
        for path in domain_files(root, spec):
            rel = path.relative_to(root).as_posix()
            if rel in exclude or path.suffix not in (".c", ".inc", ".h"):
                continue
            result.setdefault(area, []).extend((name, *f) for f in lint_file(path, root))
    return result


# ---------------------------------------------------------------- stats

def stats(root: Path, cfg, lang="it"):
    rows = {}
    for name, spec in sorted(cfg["domains"].items()):
        errors, messages, entries = check_domain(root, cfg, name, lang)
        translated = sum(1 for e in entries if all(e.strs) and "fuzzy" not in e.flags and e.key in {m.key for m in messages})
        rows[name] = {"area": spec["area"], "marked": len(messages), "translated": translated, "errors": len(errors)}
    return rows


# ---------------------------------------------------------------- main

def selected(cfg, names):
    if not names:
        return sorted(cfg["domains"])
    unknown = [n for n in names if n not in cfg["domains"]]
    if unknown:
        raise SystemExit(f"unknown domain(s): {', '.join(unknown)}; see config/l10n.json")
    return names


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=ROOT, help=argparse.SUPPRESS)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("extract"); p.add_argument("--domain", action="append", default=[])
    p = sub.add_parser("check"); p.add_argument("--domain", action="append", default=[])
    p = sub.add_parser("compile"); p.add_argument("--out", type=Path, required=True)
    p = sub.add_parser("stats"); p.add_argument("--json", action="store_true")
    p = sub.add_parser("lint"); p.add_argument("--area", action="append", default=[])
    p.add_argument("--max", type=int, default=None, help="fail when an area has more findings")
    p.add_argument("--summary", action="store_true")
    args = parser.parse_args(argv)
    root = args.root.resolve()
    cfg = load_config(root)
    try:
        if args.command == "extract":
            extract(root, cfg, selected(cfg, args.domain))
        elif args.command == "check":
            errors, total, translated = [], 0, 0
            for name in selected(cfg, args.domain):
                e, messages, entries = check_domain(root, cfg, name)
                errors += e
                total += len(messages)
            if errors:
                print("\n".join(errors), file=sys.stderr)
                print(f"l10n check: {len(errors)} error(s)", file=sys.stderr)
                return 1
            print(f"l10n check: {total} marked strings, catalogs complete")
        elif args.command == "compile":
            written = compile_all(root, args.out.resolve(), cfg)
            print(f"l10n compile: {len(written)} catalog(s) -> {args.out}")
        elif args.command == "stats":
            rows = stats(root, cfg)
            if args.json:
                print(json.dumps(rows, indent=2, sort_keys=True))
            else:
                print(f"{'domain':<12} {'area':<8} {'marked':>7} {'it':>7} {'errors':>7}")
                for name, r in rows.items():
                    print(f"{name:<12} {r['area']:<8} {r['marked']:>7} {r['translated']:>7} {r['errors']:>7}")
                findings = lint(root, cfg)
                for area in sorted(cfg["areas"]):
                    print(f"lint {area}: {len(findings.get(area, []))} unmarked literal(s)")
        elif args.command == "lint":
            findings = lint(root, cfg, set(args.area) or None)
            worst = 0
            for area in sorted(set(args.area) or set(cfg["areas"])):
                items = findings.get(area, [])
                worst = max(worst, len(items))
                if not args.summary:
                    for domain, rel, line, value in items:
                        print(f"{rel}:{line}: [{domain}] {json.dumps(value, ensure_ascii=False)}")
                print(f"lint {area}: {len(items)} unmarked literal(s)")
            if args.max is not None and worst > args.max:
                return 1
    except L10nError as e:
        print(str(e), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
