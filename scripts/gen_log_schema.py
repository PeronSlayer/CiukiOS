#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Declared schema of every record CiukiOS writes (fx-testerlogs round 4).

The privacy filter of "Collect logs for CiukiOS" (apps/hwreport/scrub.c) is
an allow-list: a record keeps only what its schema declares. This script
derives the schema from the sources and writes apps/hwreport/log_schema.inc.

  * Templates. Every record format string of src/kernel, apps and sdk that
    starts with a tag ("[ata%u] ...", "[desktop] ..."), a tool's leading word
    ("sectest ...", "CIUKI_TEST ...") or, for the files the collection takes
    that have no tags (crash reports, the Hardware Report, the self-test
    reports, Setup, ScanDisk and System File Checker logs), every line of
    their format strings and of their Italian catalog entries. A template is
    its fixed message text (the bytes between the conversions) and one value
    class per conversion.
  * Keys. Per tag, every "key=" before a conversion and the pattern of its
    value ("status=%02x", "res=%ux%u", "path=C:%s"), for records that match
    no whole template; and the prose patterns between the keys.
  * Value classes. d i u: decimal; x X o p: hexadecimal; f e g: decimal
    fraction; c: one character. Every %s gets, in this order, the enum of the
    string literals its argument can take (ternaries, tables, functions
    returning names, the literals a function's callers pass, variables
    assigned only literals), the class DECLARED gives its key (hardware
    string, path, module, symbol, version, address, ...), else free text
    for a keyed value or field filtering for a positional one.

Texts are stored as 64-bit FNV-1a hashes: the filter keeps a text only when
its bytes are exactly ones the sources declare, and the generated table
holds no text at all (it mirrors no log text into other inventories).
--check fails when the committed table differs from the sources (a new tag,
key or message text); --list prints the schema readably for review.
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TREES = ("src/kernel", "apps", "sdk")
OUTPUT = "apps/hwreport/log_schema.inc"
# The filter's own sources and the generated table are not record writers.
SKIP = {"apps/hwreport/scrub.c", OUTPUT}
# Bracketed literals that are not record tags (tests/host/test_testerlogs.py
# keeps the same list): UI key hints and check boxes, array or format
# fragments, a list box entry, NetSurf's web console prefix; "console",
# "blackbox" and "user" are the log's wrappers, handled by scrub.c itself
# ([console] also has kernel records: a template-only tag below).
NOT_TAGS = {"b", "d", "i", "k", "x", "id", "obj", "name", "file0", "i-7", "at-n", "tag", "directory", "error"}
# Pseudo-tags: a tool's leading word (round 4: no prefix trust, these get
# schemas like every tag). The CIUKI_TEST evidence records come from
# rec_emit (EMITTERS).
PREFIX_TAGS = {"sectest": ("apps/systools/",), "CIUKI_TEST": ("src/kernel/core/output.c",)}
# Functions whose format argument is a record of a group (not a tag).
# name: (group, format argument index, {argument index: key of its enum})
EMITTERS = {
    "rec_emit": ("CIUKI_TEST", 2, {0: "probe", 1: "event"}),
    "rec_emit_panicsafe": ("CIUKI_TEST", None, {0: "probe", 1: "event"}),
    "selftest_figures": ("", 1, {}),
    "selftest_detail": ("", 1, {0: None}),
}
# Files whose output the collection takes and whose lines carry no tag: the
# untagged group "" gets every line of their format strings.
UNTAGGED_WRITERS = (
    "apps/desktop/fault_text.h", "apps/desktop/win32_crash.c",           # CRASHn.TXT, WCRASHn.TXT
    "apps/hwreport/report.c", "apps/hwreport/bundle.c", "apps/hwreport/collect.c",  # CIUKIREP.TXT, STATE/, README, MANIFEST
    "apps/setup/rescue.c", "apps/setup/hw.c",                            # Rescue's STATE/ texts, Setup's HARDWARE.TXT
    "src/kernel/probes/selftest.c", "src/kernel/core/selftest_model.c",  # SELFTEST.LOG
    "apps/areatest/",                                                    # AREAREPORT.TXT
    "apps/sysrecovery/scanreport.c", "apps/sysrecovery/sfc.c",           # SCANDISK.LOG, SFC.LOG
    "sdk/libsetup/txn.c", "apps/setup/install.c", "apps/desktop/firstboot.c",  # SETUP.LOG
    "src/kernel/fs/update_manifest.c", "src/kernel/fs/update.c",         # BASE.TXT
)
# HWMANIFEST.JSON is built in pieces, rather than printf record lines. Its
# schema is context-specific: device vendor is a PCI/USB id, SMBIOS vendor
# is hardware text, a failure reason is always free text. The source-key
# coverage check below rejects new formatter keys without a declaration.
MANIFEST_SCHEMA = {
    "": {"schema": ("ciukios-hwmanifest/1",),
         **dict.fromkeys(("build", "cpu", "memory", "smbios", "display", "network", "power", "inventory"), "object"),
         **dict.fromkeys(("devices", "drivers", "failures"), "array")},
    "build": {"kernel_build": "text", "build_txt": ("ok", "missing", "oversized", "unreadable", "unavailable", "malformed"),
              "source_commit": "hex40", "source_dirty": ("0", "1"), "kernel_elf_sha256": "hex64",
              "build_manifest_id": "hex64", "build_date": "date"},
    "cpu": {"vendor": "hardware", "brand": "hardware", "cache": "object",
            **dict.fromkeys(("family", "model", "stepping", "brand_index"), "dec"),
            **dict.fromkeys(("signature", "extended_max", "features_edx", "features_ecx"), "hex8")},
    "cpu.cache": dict.fromkeys(("source", "l1d_kb", "l1i_kb", "l2_kb", "l3_kb"), "dec"),
    "memory": dict.fromkeys(("source", "ranges", "unknown", "usable", "reserved", "acpi_reclaim", "acpi_nvs", "bad"), "dec"),
    "smbios": dict.fromkeys(("vendor", "product", "bios_vendor", "bios_version", "bios_date"), "hardware"),
    "display": {**dict.fromkeys(("pci_vendor", "pci_device", "vbe_version"), "hex4"),
                **dict.fromkeys(("vram_bytes", "mode_count"), "dec"),
                **dict.fromkeys(("oem", "vendor", "product"), "hardware"),
                "mode": "numbers", "engine": "object", "monitor": "object"},
    "display.engine": {**dict.fromkeys(("driver", "quarantined", "generation", "operations", "fallbacks"), "dec"),
                       "capabilities": "hex8", "path": ("software", "hardware")},
    "display.monitor": {"flags": "hex8", "edid_valid": "bool", "panel": "bool", "manufacturer": "hardware",
                        "product": "hex4", "name": "hardware", "year": "dec", "hz": "numbers", "native": "numbers", "timings": "dec"},
    "network": {"present": "dec", "driver": "module", "link": "dec", "state": "dec"},
    "power": {"provider": ("acpi", "apm", "none"), **dict.fromkeys(("ownership", "error", "batteries"), "dec")},
    "inventory": {"generation": "dec", "flags": "hex", "truncated": "bool", "count": "dec"},
    "devices": {"id": "dec", "bus": ("legacy", "pci", "loader", "usb", "unknown"), "location": "location",
                **dict.fromkeys(("vendor", "device", "subsystem_vendor", "subsystem_device"), "hex4"),
                "revision": "hex2", "class": "hex6", "flags": "hex", "name": "hardware",
                "kind": ("system", "display", "keyboard", "mouse", "disk", "cdrom", "sound", "network", "port", "unknown"),
                "state": ("ready", "absent", "quarantined", "firmware_first"),
                "driver": "module", "driver_name": "text", "binding": "text",
                **dict.fromkeys(("accel_ready", "native_used", "cpu_ready"), "dec")},
    "drivers": {"name": "module", "build": "version", "bound": "dec", "state": "dec"},
    "failures": {"id": "dec", "kind": ("device", "display_engine"), "state": ("absent", "quarantined"),
                 "driver": "module", "reason": "text"},
}


def check_manifest_keys():
    source = Source("apps/hwreport/hwmanifest.c", (ROOT / "apps/hwreport/hwmanifest.c").read_text())
    emitted = set()
    for token in source.toks:
        if token.kind == "S":
            emitted.update(re.findall(r'"([a-z_][a-z_0-9]*)":', token.value))
    for i, token in enumerate(source.toks):
        if token.text == "key_str" and i + 1 < len(source.toks) and source.toks[i + 1].text == "(":
            args = source.args(i + 1)
            if len(args) > 1:
                a, b = args[1]
                if b - a == 1 and source.toks[a].kind == "S":
                    emitted.add(source.toks[a].value)
    declared = {key for keys in MANIFEST_SCHEMA.values() for key in keys}
    if emitted != declared:
        raise SystemExit(f"manifest schema keys: undeclared={sorted(emitted-declared)}, stale={sorted(declared-emitted)}")

# Lines without a current C producer: BUILD.TXT and retired diagnostic formats.
MANUAL = {
    # R14: a newer collector must still preserve the bounded limit record
    # produced by rounds 12-13. Fixed tokens and numbers only.
    "win32": ["trace pid=%u event=limit records=%u"],
    "": [
        "schema=%u", "source_commit=%x", "source_commit=unknown", "source_dirty=%u", "source_dirty=unknown",
        "kernel_elf_sha256=%x", "kernel_full_elf_sha256=%x", "build_manifest_id=%x", "build_date=%D",
        "image_sha256=see release page",
    ],
}
# Record classes of tags (default: system). I: input events, every value of
# a key in INPUT_RECORD_KEYS or without a key is a keystroke; T: self-test
# records (dotted check ids); C: template-only ([console]: anything that is
# not a whole kernel record is program output).
TAG_FLAGS = {
    "fwdelivery": "I", "fwinput": "I", "fwinput-adapter": "I", "input": "I", "joystick": "I", "joystick-settings": "I",
    "kbd": "I", "keyboard": "I", "pointer": "I", "ps2": "I", "usb-hid": "I",
    "areatest": "T", "selftest": "T", "": "T", "console": "C",
}
INPUT_KEYS = {"usage", "set1", "set2", "scancode", "scan_code", "keycode", "key_code", "vk", "vkey", "virtual_key", "char",
              "chars", "ascii", "unicode", "codepoint"}
INPUT_RECORD_KEYS = {"byte", "last_byte", "held", "key", "keys", "value", "code", "make", "break", "data", "report", "bytes",
                     "down", "up", "pressed", "released"}
# Value classes (scrub.c enum ls_class; enums follow at ENUM_BASE).
CLASSES = ("literal", "dec", "hex", "float", "char", "text", "user", "host", "url", "network", "mac", "ip", "input",
           "hardware", "path", "module", "symbol", "version", "unit", "busid", "field", "date", "word")
ENUM_BASE = 32
NUMERIC = ("dec", "hex", "float", "char", "date")
# Keys whose value is personal whatever printed it (round 3 P1-3: no
# numeric exception): a number there is replaced too.
PERSONAL_KEYS = {"user", "username", "user_name", "login", "account", "nick", "nickname", "realname", "fullname", "sender",
                 "recipient", "email", "mail", "from_user", "owner_name", "logon", "title", "caption", "text", "typed",
                 "query", "search", "cmdline", "commandline", "password", "passwd", "pass", "pwd", "passcode", "passphrase",
                 "secret", "cookie", "clipboard", "selection", "prompt", "answer", "host", "hostname", "server",
                 "computer", "computername", "workgroup", "fqdn", "dnsname", "url", "uri", "href", "referer", "referrer",
                 "ssid", "essid", "wlan", "wifi", "share", "sharename", "mac", "hwaddr", "ether", "lladdr", "bssid", "ip",
                 "gw", "gateway", "dns", "addr4"} | set()
# The class a %s value has when its argument resolves to no enum, by key
# name (any tag) or by (tag, key). A positional %s is declared by the text
# before it, "@<word>" ("Executable: %s" -> "@Executable").
DECLARED = {
    # Fixed words CiukiOS composes (stage and state names, reasons, results)
    # whose argument the resolver could not follow: a code word with no
    # known name in it (scrub.c ls_word), else <text>.
    **dict.fromkeys(("reason", "result", "stage", "mode", "phase", "state", "op", "kind", "step", "action", "cause",
                     "oracle", "event", "id", "check", "group", "fs", "gate", "field", "descriptor", "why", "policy",
                     "status", "agp", "key", "job", "record", "fallback", "identity", "role", "zone", "display3d",
                     "operation", "pointer", "access", "reset", "link", "boundary", "regs", "family", "structure",
                     "capture", "mask", "refusal", "format", "switch", "verdict", "category", "rule", "assertion",
                     "condition", "outcome", "type", "decode", "running", "formats", "frame", "lifecycle", "applied",
                     "scope", "problem", "trigger", "transport", "protocol", "proto", "entry_kind", "marker", "method_kind",
                     "plan", "next", "oldest", "kept", "want", "retained", "lines", "dirty", "continuation", "hold",
                     "ro_reason", "transfer", "init", "park", "sr_guard", "lease", "alarm", "keep", "by", "order",
                     "effect", "automatic", "fullscreen", "gpu_window", "system", "previous_end", "restore", "code",
                     "how", "where", "stop", "stop_step", "legacy", "subgroup", "bound", "side", "read", "cursor", "only",
                     "be", "red", "reset3d", "fullscreen_step", "first_stage", "play", "health", "attempt", "crit",
                     "depends_on", "log_phase", "chain", "section", "irqoff_section", "final", "events", "devices",
                     "after", "unqualified", "vme", "groups", "probe", "boot", "run", "lapic", "tco", "nmi", "acpi_s5",
                     "rollback", "held", "shadow", "label_kind", "settings", "route_kind", "win32", "ifs", "blaster",
                     "dhcp_state", "sci_en", "disconnect", "ec_poll", "error", "where_kind", "ptrack", "page", "device",
                     "item_kind", "pages", "plane", "release_kind", "data_kind"), "word"),
    # free text, typed or chosen by a person
    **dict.fromkeys(("title", "caption", "text", "typed", "query", "search", "cmdline", "commandline", "args", "argv", "arg",
                     "argument", "arguments", "subject", "body", "password", "passwd", "pass", "pwd", "passcode", "passphrase",
                     "secret", "cookie", "comment", "description", "label", "clipboard", "selection", "document",
                     "window_title", "wintitle", "window_class", "classname", "wndclass", "class", "prompt", "answer",
                     "answers", "note", "notes", "line", "content", "contents", "payload", "cmd", "command", "message", "msg",
                     "detail", "summary", "topic", "widget", "picture", "window", "view", "scene", "item", "icon",
                     "wallpaper", "shell", "language", "tz_rule", "value", "data", "string"), "text"),
    **dict.fromkeys(("user", "username", "user_name", "login", "account", "nick", "nickname", "realname", "fullname",
                     "sender", "recipient", "email", "mail", "from_user", "owner_name", "logon", "profile", "holder_user"),
                    "user"),
    **dict.fromkeys(("host", "hostname", "server", "servers", "domain", "computer", "computername", "workgroup", "fqdn",
                     "dnsname", "peer_name"), "host"),
    **dict.fromkeys(("url", "uri", "href", "referer", "referrer"), "url"),
    **dict.fromkeys(("ssid", "essid", "wlan", "wifi", "share", "sharename", "network"), "network"),
    **dict.fromkeys(("mac", "hwaddr", "ether", "lladdr", "bssid", "node", "first_node"), "mac"),
    **dict.fromkeys(("ip", "gw", "gateway", "dns", "mask", "netmask", "addr4", "local", "remote", "dhcp"), "ip"),
    ("net", "peer"): "ip", ("netshare", "peer"): "ip", ("sshd", "peer"): "ip", ("net", "address"): "ip",
    **dict.fromkeys(INPUT_KEYS, "input"),
    **dict.fromkeys(("vendor", "product", "model", "manufacturer", "maker", "board", "family", "chip", "chipset", "codec",
                     "brand", "rev", "revision", "sku", "cpu", "bridge", "controller", "dac", "synth", "dsp", "platform",
                     "hypervisor", "hardware", "machine", "raid", "hid", "firmware", "bios"), "hardware"),
    **dict.fromkeys(("path", "file", "filename", "fname", "dir", "folder", "root", "target", "log", "script", "library",
                     "font", "archive", "config", "ini", "source", "dest", "base", "image", "iso", "package", "store",
                     "namespace", "disk_log", "last_leaf", "fixture", "shims", "storage"), "path"),
    # fx-safedisc round 8: the start record's inherited layer shims, a shim
    # list like shims= (diagnostics.c, the "[win32] start" record).
    ("win32", "inherited"): "path",
    # fx-hlperf2 review r1: the continuation of [3d] ops-cpu lists op entries like top=.
    ("3d", "more"): "module",
    **dict.fromkeys(("exe", "module", "program", "process", "task", "resched_task", "comm", "app", "application",
                     "executable", "binary", "dll", "driver", "top", "holder", "holder_task", "held_by", "owner",
                     "crit_owner", "provider", "backend", "worker", "reader", "collector", "component", "mode_driver",
                     "engine_driver", "service"), "module"),
    **dict.fromkeys(("symbol", "api", "fn", "func", "function", "import", "export", "entry", "thunk", "method",
                     "longest", "ordinal", "call", "site"), "symbol"),
    **dict.fromkeys(("version", "ver", "build", "release", "vbe", "boot_id"), "version"),
    **dict.fromkeys(("size", "bytes", "elapsed", "duration", "budget", "minimum", "cost", "cost_io", "cost_work",
                     "cost_slices", "timing", "jitter", "speed", "wait", "ui_wait", "wallpaper_wait", "autoplay_wait",
                     "folder_wait", "clock", "clock3d", "run_clock"), "unit"),
    **dict.fromkeys(("pci", "usb", "bus", "slot_id", "pnp", "irq", "ports", "regs", "registers", "mask", "sha256",
                     "expected", "actual", "regions", "bank", "fcw", "zero_fcw"), "busid"),
    **dict.fromkeys(("when", "date", "at", "time", "deadline"), "date"),
    # Positional values declared by the words before them.
    "@Executable": "module", "@Program": "module", "@Module": "module", "@Image": "module", "@Process": "module",
    "@Path": "path", "@File": "path", "@Folder": "path", "@Library": "module", "@Function": "symbol", "@Symbol": "symbol",
    "@Version": "version", "@Build": "version",
    # "[areatest] %s %s %s" (apps/areatest mark()): verb, check id, detail.
    ("areatest", "@areatest"): "word",
    # fx-kmod KM12: module records name a module file, its device and its class.
    ("kmod", "name"): "module", ("kmod", "device"): "busid", ("kmod", "bdf"): "busid", ("kmod", "class"): "word",
    # Process records name programs and tasks (round 3's process tags).
    **{(tag, key): "module" for tag in ("cpu", "fault", "hangdiag", "hungtask", "kernel", "launch", "launch-detail",
                                         "launch-image", "launch-io", "launch-stage", "power", "proc", "sched",
                                         "supervisor", "win16") for key in ("name", "from", "to", "top")},
    ("mem", "profile"): "word",
    # Keys whose name another tag uses for another class (calibration on
    # the trial logs, docs/validation/fx-testerlogs.md round 4).
    ("display", "path"): "word", ("display", "at"): "word", ("biosvm", "regs"): "word", ("win32", "wait"): "word",
    ("netlog", "boot_id"): "busid", ("netlog", "identity"): "busid", ("netlog", "base"): "busid",
    ("launch-stage", "name"): "module", ("launch", "name"): "module", "route": "word",
    # PCI functions by bus address ("00:1e.0", linux_port.c pci_name).
    ("pci", "device"): "busid", ("pci", "bridge"): "busid", ("agp", "device"): "busid", ("agp", "bridge"): "busid",
    # The 8-character run id of a test boot (scripts/test/run.py).
    ("CIUKI_TEST", "run"): "busid",
}


# ---- C lexer ----
TOKEN = re.compile(r'''
  (?P<comment>//[^\n]*|/\*.*?\*/)
| (?P<string>(?:u8|[uUL])?"(?:[^"\\\n]|\\.|\\\n)*")
| (?P<char>'(?:[^'\\\n]|\\.)*')
| (?P<ident>[A-Za-z_][A-Za-z0-9_]*)
| (?P<number>\.?[0-9](?:[eEpP][+-]|[0-9A-Za-z_.])*)
| (?P<punct>->|\+\+|--|<<=|>>=|<<|>>|<=|>=|==|!=|&&|\|\||\.\.\.|[-+*/%&|^!~<>=]=?|[()\[\]{};,.?:#])
| (?P<space>\s+)
| (?P<other>.)
''', re.S | re.X)
PRI = re.compile(r"PRI([diouxX])(8|16|32|64|PTR|MAX|LEAST\d+|FAST\d+)$")
ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "'": "'", "a": "\a", "b": "\b", "f": "\f", "v": "\v",
           "e": "\x1b", "?": "?", "\n": ""}


def unescape(body):
    out, i = [], 0
    while i < len(body):
        c = body[i]
        if c != "\\" or i + 1 >= len(body):
            out.append(c); i += 1; continue
        n = body[i + 1]
        if n == "x":
            m = re.match(r"[0-9a-fA-F]+", body[i + 2:])
            out.append(chr(int(m.group(0), 16) & 0xFF) if m else "x"); i += 2 + (len(m.group(0)) if m else 0)
        elif n in "01234567":
            m = re.match(r"[0-7]{1,3}", body[i + 1:])
            out.append(chr(int(m.group(0), 8) & 0xFF)); i += 1 + len(m.group(0))
        else:
            out.append(ESCAPES.get(n, n)); i += 2
    return "".join(out)


class Tok:
    __slots__ = ("kind", "text", "value", "line")

    def __init__(self, kind, text, line, value=None):
        self.kind, self.text, self.line, self.value = kind, text, line, value


STRING_MACRO = re.compile(r'^[ \t]*#[ \t]*define[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]+((?:u8|[uUL])?"(?:[^"\\\n]|\\.)*"(?:[ \t]*"(?:[^"\\\n]|\\.)*")*)[ \t]*$', re.M)


def string_macros(text):
    """The macros a file defines as string literals ("#define TAG \"[ac97] \""),
    except a default under "#ifndef NAME" (CIUKI_BUILD_ID: the build defines
    the real value, the literal is only a fallback)."""
    defaults = set(re.findall(r"^[ \t]*#[ \t]*if(?:ndef[ \t]+|[ \t]+!defined[ \t]*\(?[ \t]*)([A-Za-z_][A-Za-z0-9_]*)", text, re.M))
    return {m.group(1): "".join(unescape(x) for x in re.findall(r'"((?:[^"\\\n]|\\.)*)"', m.group(2)))
            for m in STRING_MACRO.finditer(text) if m.group(1) not in defaults}


def lex(text, shared=None):
    """Tokens without comments or spaces; adjacent string literals (and the
    PRI macros between them) are merged into one 'S' token. A string macro
    of the file, or of the headers (shared, unique names only), is replaced
    by its value."""
    macros = dict(shared or {})
    macros.update(string_macros(text))
    toks, line = [], 1
    for m in TOKEN.finditer(text):
        kind = m.lastgroup
        s = m.group(0)
        if kind in ("comment", "space"):
            line += s.count("\n"); continue
        if kind == "string":
            body = s[s.index('"') + 1:-1]
            value = unescape(body)
            if toks and toks[-1].kind == "S":
                toks[-1].value += value; toks[-1].text += s
            elif len(toks) >= 2 and toks[-1].kind == "P" and toks[-2].kind == "S":
                toks[-2].value += toks[-1].value; toks.pop(); toks[-1].value += value
            else:
                toks.append(Tok("S", s, line, value))
        elif kind == "ident" and s in macros and not (toks and toks[-1].text == "define"):
            value = macros[s]
            if toks and toks[-1].kind == "S":
                toks[-1].value += value; toks[-1].text += s
            else:
                toks.append(Tok("S", s, line, value))
        elif kind == "ident":
            p = PRI.match(s)
            if p and toks and toks[-1].kind == "S":
                toks.append(Tok("P", s, line, ("ll" if p.group(2) == "64" else "") + p.group(1)))
            else:
                toks.append(Tok("I", s, line))
        elif kind == "number":
            toks.append(Tok("N", s, line))
        elif kind == "char":
            toks.append(Tok("C", s, line))
        else:
            toks.append(Tok("O", s, line))
        line += s.count("\n")
    # A PRI macro after the last literal of a run: "...%" PRIu64 alone.
    out = []
    for t in toks:
        if t.kind == "P":
            if out and out[-1].kind == "S":
                out[-1].value += t.value
            continue
        out.append(t)
    return out


KEYWORDS = {"if", "while", "for", "switch", "return", "sizeof", "do", "else", "case", "_Static_assert", "__attribute__",
            "defined", "typeof", "__typeof__", "alignof", "_Alignof", "__builtin_expect"}


class Source:
    """One file: tokens, matching parentheses and braces, the enclosing call
    of every token, function definitions and literal tables."""

    def __init__(self, path, text, macros=None):
        self.path = path
        self.toks = lex(text, macros)
        n = len(self.toks)
        self.match = [-1] * n
        self.call = [-1] * n          # index of the '(' of the innermost enclosing call
        stack, calls = [], []
        for i, t in enumerate(self.toks):
            if t.kind == "O" and t.text in "([{":
                stack.append(i)
                if t.text == "(":
                    calls.append(i)
            elif t.kind == "O" and t.text in ")]}":
                if stack:
                    j = stack.pop(); self.match[j] = i; self.match[i] = j
                    if self.toks[j].text == "(" and calls and calls[-1] == j:
                        calls.pop()
            elif calls:
                self.call[i] = calls[-1]
        self.functions = {}           # name -> (params, body open, body close)
        self.tables = {}              # name -> (open brace index, struct fields or None)
        self.structs = {}             # struct tag -> [field names]
        self._definitions()

    def args(self, open_):
        """Argument token ranges of the call whose '(' is at open_."""
        close = self.match[open_]
        if close < 0:
            return []
        out, start, depth = [], open_ + 1, 0
        for i in range(open_ + 1, close):
            t = self.toks[i]
            if t.kind == "O" and t.text in "([{":
                depth += 1
            elif t.kind == "O" and t.text in ")]}":
                depth -= 1
            elif depth == 0 and t.kind == "O" and t.text == ",":
                out.append((start, i)); start = i + 1
        if start < close:
            out.append((start, close))
        return out

    def callee(self, open_):
        if open_ > 0 and self.toks[open_ - 1].kind == "I" and self.toks[open_ - 1].text not in KEYWORDS:
            return self.toks[open_ - 1].text
        return None

    def _struct_fields(self, open_):
        close, fields, i = self.match[open_], [], open_ + 1
        while 0 <= i < close:
            j = i
            while j < close and not (self.toks[j].kind == "O" and self.toks[j].text == ";"):
                if self.toks[j].kind == "O" and self.toks[j].text in "({[" and self.match[j] > j:
                    j = self.match[j]
                j += 1
            names = [k for k in range(i, j) if self.toks[k].kind == "I"]
            # "const char *name", "unsigned a, b": the identifiers before ',' or the end.
            seg_start = i
            for k in range(i, j + 1):
                if k == j or (self.toks[k].kind == "O" and self.toks[k].text == ","):
                    ids = [x for x in names if seg_start <= x < k]
                    if ids:
                        last = ids[-1]
                        fields.append(self.toks[last].text)
                    seg_start = k + 1
            i = j + 1
        return fields

    def _definitions(self):
        toks, depth = self.toks, 0
        for i, t in enumerate(toks):
            if t.kind == "O" and t.text == "{":
                # struct tag { fields }
                if i >= 2 and toks[i - 2].kind == "I" and toks[i - 2].text == "struct" and toks[i - 1].kind == "I":
                    self.structs[toks[i - 1].text] = self._struct_fields(i)
                if depth == 0 and i > 0 and toks[i - 1].kind == "O" and toks[i - 1].text == ")":
                    open_ = self.match[i - 1]
                    if open_ > 0 and toks[open_ - 1].kind == "I" and toks[open_ - 1].text not in KEYWORDS:
                        params = []
                        for a, b in self.args(open_):
                            ids = [toks[k].text for k in range(a, b) if toks[k].kind == "I"]
                            params.append(ids[-1] if ids else None)
                        self.functions[toks[open_ - 1].text] = (params, i, self.match[i])
                if depth <= 1 and i >= 2 and toks[i - 1].kind == "O" and toks[i - 1].text == "=":
                    # NAME [ ... ] = { ... }   or   NAME = { ... }
                    k = i - 2
                    while k >= 0 and toks[k].kind == "O" and toks[k].text == "]":
                        k = self.match[k] - 1
                    if k >= 0 and toks[k].kind == "I":
                        fields = None
                        # "struct TAG NAME[]" or "struct { ... } NAME[]"
                        m = k - 1
                        while m >= 0 and toks[m].kind == "O" and toks[m].text == "*":
                            m -= 1
                        while m >= 0 and toks[m].kind == "I" and toks[m].text in ("const", "static", "volatile"):
                            m -= 1
                        if m >= 1 and toks[m].kind == "I" and toks[m - 1].text == "struct":
                            fields = ("tag", toks[m].text)
                        elif m >= 0 and toks[m].kind == "O" and toks[m].text == "}":
                            fields = ("fields", self._struct_fields(self.match[m]))
                        self.tables[toks[k].text] = (i, fields)
                depth += 1
            elif t.kind == "O" and t.text == "}":
                depth = max(0, depth - 1)

    def enclosing_function(self, index):
        for name, (params, open_, close) in self.functions.items():
            if open_ < index < close:
                return name
        return None


# ---- format strings ----
CONV = re.compile(r"%([-+ #0']*)(\*|\d+)?(?:\.(\*|\d+))?(hh|h|ll|l|z|j|t|L|q)?([diouxXcspfFeEgGaAnD\x0e\x0f%])")
# Addresses printed byte by byte are one value (round 4): six %02x (a MAC
# or an IPX node, with or without ':'/'-') and four decimal octets joined by
# '.' (an IPv4 address) become one slot of class mac or ip, "%6\x0e" and
# "%4\x0f" (the width is the number of arguments they take; the control
# bytes cannot occur in a source format, unlike "%I64d").
MAC_RUN = re.compile(r"(?:%0?2(?:hh)?[xX][:-]?){5}%0?2(?:hh)?[xX]")
IP_RUN = re.compile(r"%(?:hh)?[ud]\.%(?:hh)?[ud]\.%(?:hh)?[ud]\.%(?:hh)?[ud]")


def addresses(fmt):
    return IP_RUN.sub("%4\x0f", MAC_RUN.sub("%6\x0e", fmt))


def conversions(fmt):
    """[(start, end, flags, width, precision, conversion)] without %%."""
    return [m for m in CONV.finditer(fmt) if m.group(5) != "%"]


def slot_class(conv):
    c = conv.group(5)
    if c in "diu":
        return "dec"
    if c in "xXop":
        return "hex"
    if c in "fFeEgGaA":
        return "float"
    if c == "c":
        return "char"
    if c == "D":
        return "date"
    if c == "\x0e":
        return "mac"
    if c == "\x0f":
        return "ip"
    return None    # %s: resolved by the caller


KEYCHARS = re.compile(r"[A-Za-z_][A-Za-z0-9_.\x01-]*$")


def skeleton(line):
    """The line with each conversion replaced by \\x01 and %% by %; and the
    conversion matches in order."""
    out, convs, at = [], [], 0
    for m in CONV.finditer(line):
        out.append(line[at:m.start()])
        if m.group(5) == "%":
            out.append("%")
        else:
            out.append("\x01"); convs.append(m)
        at = m.end()
    out.append(line[at:])
    return "".join(out), convs


class Schema:
    def __init__(self):
        self.tags = {}        # tag -> {"templates": set, "keys": {key: set(patterns)}, "prose": set}
        self.enums = {}       # frozenset -> id
        self.stats = {"literals": 0, "slots": 0, "resolved": 0, "declared": 0, "text": 0, "field": 0}

    def tag(self, name):
        return self.tags.setdefault(name, {"templates": set(), "keys": {}, "prose": set()})

    def enum(self, values):
        values = frozenset(v for v in values if v is not None)
        if values not in self.enums:
            self.enums[values] = len(self.enums)
        return "enum:%d" % self.enums[values]


def split_lines(value):
    return [line.rstrip("\r") for line in value.split("\n")]


def add_format(schema, group, text, slot_classes):
    """Adds the template, the key patterns and the prose patterns of one
    line. slot_classes: one class name per conversion of the line."""
    skel, convs = skeleton(text)
    entry = schema.tag(group)
    if not skel.strip():
        return
    # Parts: ('L', text) and ('S', class, pad).
    parts, k = [], 0
    for ch in skel:
        if ch == "\x01":
            m = convs[k]; pad = bool(m.group(2)) and "0" not in (m.group(1) or "") and m.group(5) not in ("\x0e", "\x0f")
            parts.append(("S", slot_classes[k], pad)); k += 1
        elif parts and parts[-1][0] == "L":
            parts[-1] = ("L", parts[-1][1] + ch)
        else:
            parts.append(("L", ch))
    entry["templates"].add(tuple(parts))
    # Keys: "name=" before a value. The value pattern runs to the first space
    # of the skeleton (to the closing quote first when it starts with one).
    spans = []
    for m in re.finditer(r"(?<![A-Za-z0-9_.\x01-])([A-Za-z_][A-Za-z0-9_.\x01-]*)=", skel):
        key, start = m.group(1), m.end()
        if key.endswith((".", "-")):
            continue
        end = start
        if end < len(skel) and skel[end] in "'\"":
            q = skel.find(skel[end], end + 1)
            end = q + 1 if q > 0 else len(skel)
        while end < len(skel) and skel[end] != " ":
            end += 1
        if not skel[start:end]:
            if start == len(skel):
                # "active=" at the end of a piece: the value follows from the
                # next call (bundle.c class_names): its declared class or a word.
                name = key.replace("\x01", "#")
                cls = DECLARED.get((group, name)) or DECLARED.get(name) or "word"
                spans.append((m.start(), end))
                entry["keys"].setdefault(name, set()).add((("S", cls, False),))
            continue
        spans.append((m.start(), end))
        entry["keys"].setdefault(key.replace("\x01", "#"), set()).add(slice_parts(skel, convs, slot_classes, start, end))
    # Prose: the text between the key spans, as patterns (positional slots kept).
    at = 0
    for a, b in spans + [(len(skel), len(skel))]:
        piece = skel[at:a]
        lead = len(piece) - len(piece.lstrip(" ")); trail = len(piece.rstrip(" "))
        if piece.strip(" ") and (at + lead) < (at + trail):
            parts = slice_parts(skel, convs, slot_classes, at + lead, at + trail)
            entry["prose"].add(parts)
            # A %s at the end may print nothing ("begin %s %s" with an empty
            # detail): the text without " <slot>" is a message text too.
            while len(parts) >= 2 and parts[-1][0] == "S" and not parts[-1][1] in NUMERIC and \
                    parts[-2][0] == "L" and parts[-2][1].endswith(" ") and parts[-2][1].strip(" "):
                parts = parts[:-2] + (("L", parts[-2][1].rstrip(" ")),)
                entry["prose"].add(parts)
            while len(parts) >= 2 and parts[-1][0] == "S" and not parts[-1][1] in NUMERIC and \
                    parts[-2][0] == "L" and parts[-2][1] == " ":
                parts = parts[:-2]
                entry["prose"].add(parts)
        at = b


def slice_parts(skel, convs, slot_classes, start, end):
    index = skel[:start].count("\x01")
    parts = []
    for ch in skel[start:end]:
        if ch == "\x01":
            m = convs[index]; pad = bool(m.group(2)) and "0" not in (m.group(1) or "") and m.group(5) not in ("\x0e", "\x0f")
            parts.append(("S", slot_classes[index], pad)); index += 1
        elif parts and parts[-1][0] == "L":
            parts[-1] = ("L", parts[-1][1] + ch)
        else:
            parts.append(("L", ch))
    return tuple(parts)


# ---- %s argument resolution ----
class Resolver:
    def __init__(self, sources, catalog):
        self.sources = sources
        self.catalog = catalog
        self.by_function = {}
        self.calls = {}
        for src in sources.values():
            for name in src.functions:
                self.by_function.setdefault(name, []).append(src)
            for i, t in enumerate(src.toks):
                if t.kind == "O" and t.text == "(":
                    name = src.callee(i)
                    if name:
                        self.calls.setdefault(name, []).append((src, i))
        self.memo = {}

    def literal(self, value):
        return {value}

    def expr(self, src, a, b, depth=0, function=None):
        """Set of strings the expression toks[a:b) can take, or None."""
        toks = src.toks
        while a < b and toks[a].kind == "O" and toks[a].text == "(" and src.match[a] == b - 1:
            a, b = a + 1, b - 1
        # casts: (const char *) x
        if a < b and toks[a].kind == "O" and toks[a].text == "(" and src.match[a] < b - 1:
            inner = [toks[k] for k in range(a + 1, src.match[a])]
            if inner and all(t.kind == "I" or t.text == "*" for t in inner) and inner[0].text in (
                    "const", "char", "unsigned", "signed"):
                return self.expr(src, src.match[a] + 1, b, depth, function)
        if a >= b or depth > 6:
            return None
        # ternary at the top level
        depth_ = 0; q = -1
        for i in range(a, b):
            t = toks[i]
            if t.kind == "O" and t.text in "([{":
                depth_ += 1
            elif t.kind == "O" and t.text in ")]}":
                depth_ -= 1
            elif depth_ == 0 and t.kind == "O" and t.text == "?":
                q = i; break
        if q >= 0:
            depth_ = 0; nested = 0; c = -1
            for i in range(q + 1, b):
                t = toks[i]
                if t.kind == "O" and t.text in "([{":
                    depth_ += 1
                elif t.kind == "O" and t.text in ")]}":
                    depth_ -= 1
                elif depth_ == 0 and t.text == "?":
                    nested += 1
                elif depth_ == 0 and t.text == ":":
                    if nested:
                        nested -= 1
                    else:
                        c = i; break
            if c < 0 or c == q + 1:
                return None
            x = self.expr(src, q + 1, c, depth + 1, function)
            y = self.expr(src, c + 1, b, depth + 1, function) if x is not None else None
            return x | y if x is not None and y is not None else None
        if b - a == 1:
            t = toks[a]
            if t.kind == "S":
                return self.literal(t.value)
            if t.kind == "I":
                if t.text in ("NULL",):
                    return {"(null)"}
                if t.text in ("__func__", "__FUNCTION__"):
                    name = function or src.enclosing_function(a)
                    return {name} if name else None
                return self.variable(src, a, t.text, depth, function)
            if t.kind == "N" and t.text == "0":
                return {"(null)"}
            return None
        # gettext wrappers: the text and its catalog translations
        if toks[a].kind == "I" and toks[a].text in ("_", "N_", "gettext", "dgettext", "D_") and toks[a + 1].text == "(" \
                and src.match[a + 1] == b - 1:
            args = src.args(a + 1)
            got = self.expr(src, args[-1][0], args[-1][1], depth + 1, function) if args else None
            if got is not None:
                for value in list(got):
                    got |= self.catalog.get(value, set())
            return got
        # NAME[index] and NAME[index].field
        if toks[a].kind == "I" and a + 1 < b and toks[a + 1].text == "[" and src.match[a + 1] > 0:
            close = src.match[a + 1]
            if close == b - 1:
                return self.table(src, toks[a].text, None)
            if close + 2 == b - 1 and toks[close + 1].text == "." and toks[close + 2].kind == "I":
                return self.table(src, toks[a].text, toks[close + 2].text)
        # function(args)
        if toks[a].kind == "I" and a + 1 < b and toks[a + 1].text == "(" and src.match[a + 1] == b - 1:
            return self.returns(src, toks[a].text, depth + 1)
        return None

    def table(self, src, name, field):
        hit = src.tables.get(name)
        if not hit:
            return None
        open_, fields = hit
        toks = src.toks
        close = src.match[open_]
        out = set()
        # Elements: literals at the top level, or brace groups.
        i = open_ + 1
        while i < close:
            t = toks[i]
            if t.kind == "O" and t.text == "{":
                end = src.match[i]
                if field is None:
                    return None
                index = None
                if fields and fields[0] == "fields":
                    names = fields[1]
                elif fields and fields[0] == "tag":
                    names = self.struct(fields[1])
                else:
                    names = None
                # designated initializer
                value = None
                for k in range(i + 1, end - 2):
                    if toks[k].text == "." and toks[k + 1].text == field and toks[k + 2].text == "=":
                        value = (k + 3, self._element_end(src, k + 3, end))
                        break
                if value is None and names and field in names:
                    index = names.index(field)
                    elems = self._braced(src, i)
                    if index < len(elems) and not any(toks[x].text == "." for x in range(elems[index][0], min(elems[index][0] + 1, elems[index][1]))):
                        value = elems[index]
                if value is None:
                    return None
                got = self.expr(src, value[0], value[1], 1)
                if got is None:
                    return None
                out |= got
                i = end + 1
            elif t.kind == "S":
                if field is not None:
                    return None
                out |= self.literal(t.value); i += 1
            elif t.kind == "O" and t.text == ",":
                i += 1
            elif t.kind == "I" and t.text == "NULL" or (t.kind == "N" and t.text == "0"):
                i += 1
            elif t.kind == "O" and t.text == "[":
                i = src.match[i] + 2 if src.match[i] > 0 else i + 1   # [INDEX] = "..."
            else:
                return None
        return out or None

    @staticmethod
    def _element_end(src, start, end):
        depth = 0
        for k in range(start, end):
            t = src.toks[k]
            if t.text in "([{":
                depth += 1
            elif t.text in ")]}":
                depth -= 1
            elif depth == 0 and t.text == ",":
                return k
        return end

    @staticmethod
    def _braced(src, open_):
        close, out, start, depth = src.match[open_], [], open_ + 1, 0
        for k in range(open_ + 1, close):
            t = src.toks[k]
            if t.text in "([{":
                depth += 1
            elif t.text in ")]}":
                depth -= 1
            elif depth == 0 and t.text == ",":
                out.append((start, k)); start = k + 1
        if start < close:
            out.append((start, close))
        return out

    def struct(self, tag):
        for src in self.sources.values():
            if tag in src.structs:
                return src.structs[tag]
        return None

    def returns(self, src, name, depth):
        key = ("ret", name)
        if key in self.memo:
            return self.memo[key]
        self.memo[key] = None          # recursion guard
        defs = [s for s in self.by_function.get(name, ()) if s is src] or self.by_function.get(name, [])
        if len(defs) != 1:
            return None
        d = defs[0]
        params, open_, close = d.functions[name]
        out = set()
        toks = d.toks
        found = False
        for i in range(open_ + 1, close):
            if toks[i].kind == "I" and toks[i].text == "return":
                end = i + 1
                while end < close and toks[end].text != ";":
                    if toks[end].text in "([{" and d.match[end] > end:
                        end = d.match[end]
                    end += 1
                got = self.expr(d, i + 1, end, depth + 1, name)
                if got is None:
                    return None
                out |= got; found = True
        self.memo[key] = out if found else None
        return self.memo[key]

    def variable(self, src, index, name, depth, function):
        function = function or src.enclosing_function(index)
        if function and function in src.functions:
            params, open_, close = src.functions[function]
            if name in params:
                return self.parameter(src, function, params.index(name), depth + 1)
            got = self.assignments(src, open_, close, name, depth, function)
            if got is not False:
                return got
        got = self.assignments(src, 0, len(src.toks), name, depth, None, file_scope=True)
        return got if got is not False else None

    def assignments(self, src, a, b, name, depth, function, file_scope=False):
        """Union of what `name` is assigned in toks[a:b); False when it is
        never assigned there; None when one assignment is not resolvable."""
        toks = src.toks
        out, seen = set(), False
        for i in range(a, b):
            t = toks[i]
            if t.kind != "I" or t.text != name:
                continue
            if i > 0 and toks[i - 1].text in (".", "->"):
                continue
            if i > 0 and toks[i - 1].text == "&":
                return None
            nxt = toks[i + 1].text if i + 1 < len(toks) else ""
            if nxt == "[" and i > 0 and toks[i - 1].kind == "I" and toks[i - 1].text in ("char", "const"):
                return None                       # char name[N]: filled by code
            if nxt == "=" and (i + 2 >= len(toks) or toks[i + 2].text != "="):
                end = i + 2
                depth_ = 0
                while end < b:
                    x = toks[end].text
                    if x in "([{":
                        depth_ += 1
                    elif x in ")]}":
                        if depth_ == 0:
                            break
                        depth_ -= 1
                    elif depth_ == 0 and x in (";", ","):
                        break
                    end += 1
                got = self.expr(src, i + 2, end, depth + 1, function)
                if got is None:
                    return None
                out |= got; seen = True
        if not seen:
            return False
        return out

    def parameter(self, src, function, position, depth):
        key = ("param", src.path, function, position)
        if key in self.memo:
            return self.memo[key]
        self.memo[key] = None
        if depth > 5:
            return None
        sites = self.calls.get(function, [])
        if not sites:
            return None
        out = set()
        for site_src, open_ in sites:
            args = site_src.args(open_)
            if position >= len(args):
                return None
            got = self.expr(site_src, args[position][0], args[position][1], depth + 1)
            if got is None:
                return None
            out |= got
        self.memo[key] = out
        return out


def catalog_map():
    """msgid -> translations, from every apps/*/po/*.po."""
    out = {}
    for po in sorted((ROOT / "apps").glob("*/po/*.po")):
        msgid = msgstr = None; mode = None
        def flush():
            if msgid and msgstr and msgstr != msgid:
                out.setdefault(msgid, set()).add(msgstr)
        for raw in po.read_text(encoding="latin-1").splitlines():
            line = raw.strip()
            if line.startswith("msgid "):
                flush(); msgid = unescape(line[7:-1]); msgstr = None; mode = "id"
            elif line.startswith("msgstr "):
                msgstr = unescape(line[8:-1]); mode = "str"
            elif line.startswith('"') and mode:
                if mode == "id":
                    msgid += unescape(line[1:-1])
                else:
                    msgstr += unescape(line[1:-1])
            elif not line:
                flush(); msgid = msgstr = None; mode = None
        flush()
    return out


TAG = re.compile(r"\[([a-z0-9][a-z0-9_-]*)(%[0-9]*[ud])?\]")
BARE_KEY = re.compile(r" ?[A-Za-z_][A-Za-z0-9_.-]*=")


def record_group(value, path):
    """(group, numbered, text after the tag) of a record format string, or None."""
    m = TAG.match(value)
    if m and m.group(1) not in NOT_TAGS and m.group(1) not in ("console", "blackbox"):
        return m.group(1), bool(m.group(2)), value[m.end():]
    if m and m.group(1) == "console":
        return "console", False, value[m.end():]
    if m and m.group(1) == "blackbox" and not value[m.end():].startswith(" ["):
        return "blackbox", False, value[m.end():]
    for word, roots in PREFIX_TAGS.items():
        if value.startswith(word + " ") and path.startswith(roots):
            return word, False, value[len(word):]
    return None


def untagged_writer(path):
    return any(path == w or (w.endswith("/") and path.startswith(w)) for w in UNTAGGED_WRITERS)


def build(root=ROOT):
    texts = {}
    for tree in TREES:
        for path in sorted((root / tree).rglob("*")):
            if path.suffix not in (".c", ".h", ".inc") or not path.is_file():
                continue
            rel = path.relative_to(root).as_posix()
            if rel not in SKIP:
                texts[rel] = path.read_text(encoding="latin-1")
    # String macros of the headers that hold a record tag ("AT_MARK_PREFIX"),
    # by unique name; a file's own definition wins.
    shared, clash = {}, set()
    for rel, text in texts.items():
        if rel.endswith((".h", ".inc")):
            for name, value in string_macros(text).items():
                if TAG.match(value):
                    if name in shared and shared[name] != value:
                        clash.add(name)
                    shared[name] = value
    for name in clash:
        shared.pop(name, None)
    pattern = re.compile(r'"\[[a-z0-9]|"sectest |"CIUKI_TEST |' + "|".join(map(re.escape, sorted(EMITTERS))) +
                         ("|" + "|".join(r"\b%s\b" % re.escape(n) for n in sorted(shared)) if shared else ""))
    files = {rel: Source(rel, text, shared) for rel, text in texts.items() if untagged_writer(rel) or pattern.search(text)}
    catalog = catalog_map()
    resolver = Resolver(files, catalog)
    schema = Schema()
    numbered = set()
    # The record functions (EMITTERS), by call site: the format argument is a
    # line of the group; each enum key is the union of every caller's literals.
    emitted, emitter_functions = set(), {}
    for name, (group, fmt_index, enum_args) in sorted(EMITTERS.items()):
        unions = {key: set() for key in enum_args.values() if key}
        for src, open_ in resolver.calls.get(name, []):
            if src.path in SKIP or src.functions.get(name, (None, -1, -1))[1] < open_ < src.functions.get(name, (None, -1, -1))[2]:
                continue
            args = src.args(open_)
            emitter_functions.setdefault((src.path, src.enclosing_function(open_)), set()).add(group)
            if fmt_index is not None and fmt_index < len(args):
                a, b = args[fmt_index]
                if b - a == 1 and src.toks[a].kind == "S":
                    emitted.add((src.path, a))
                    add_lines(schema, resolver, src, a, args, fmt_index, group, (" " if group else "") + src.toks[a].value, False)
            for index, key in enum_args.items():
                if key and key in unions and index < len(args):
                    got = resolver.expr(src, args[index][0], args[index][1])
                    if got is None:
                        unions.pop(key)
                    else:
                        unions[key] |= got
        for key, values in unions.items():
            if values:
                schema.tag(group)["keys"].setdefault(key, set()).add((("S", schema.enum(values), False),))
    for rel, src in files.items():
        file_tags = {function: set(groups) for (path, function), groups in emitter_functions.items() if path == rel}
        continuation = []
        for i, t in enumerate(src.toks):
            if t.kind != "S" or (rel, i) in emitted:
                continue
            value = t.value
            open_ = src.call[i]
            args = src.args(open_) if open_ >= 0 else []
            position = next((k for k, (a, b) in enumerate(args) if a <= i < b), None)
            group = record_group(value, rel)
            if group is None:
                if untagged_writer(rel) and (CONV.search(value) or "\n" in value):
                    group = ("", False, value)
                    for translated in catalog.get(value, ()):
                        add_lines(schema, resolver, src, i, args, position, "", translated, True)
                    if re.search(r"[A-Za-z_][A-Za-z0-9_]*=%", value):   # also a piece of this function's records
                        continuation.append((i, args, position, value))
                elif re.search(r"[A-Za-z_][A-Za-z0-9_]*=%", value):
                    continuation.append((i, args, position, value))
                    continue
                elif BARE_KEY.fullmatch(value) and open_ >= 0:
                    # A record builder's key: number(line,&at," ms=",v).
                    callee = (src.callee(open_) or "").lower()
                    cls = "hex" if "hex" in callee else "dec" if re.search(r"num|dec|int|u32|u64|uint|count|size", callee) else None
                    continuation.append((i, None, cls, value))
                    continue
                else:
                    continue
            name, is_numbered, rest = group
            if is_numbered:
                numbered.add(name)
            file_tags.setdefault(src.enclosing_function(i), set()).add(name)
            add_lines(schema, resolver, src, i, args, position, name, rest, False)
        # Keys of untagged pieces of a function's records ("%s" sub-buffers,
        # record builders); in a function without a tag, of the file's tags.
        everywhere = set().union(*file_tags.values()) if file_tags else set()
        for i, args, position, value in continuation:
            names = file_tags.get(src.enclosing_function(i)) or everywhere
            for name in sorted(names):
                if args is None:
                    key = value.strip().rstrip("=")
                    cls = position or DECLARED.get((name, key)) or DECLARED.get(key) or "word"
                    schema.tag(name)["keys"].setdefault(key, set()).add((("S", cls, False),))
                else:
                    add_lines(schema, resolver, src, i, args, position, name, value, False, keys_only=True)
    for word in PREFIX_TAGS:
        schema.tag(word)
    # "[ata1] ..." written literally belongs to the numbered tag "ata".
    for name in sorted(schema.tags):
        base = name.rstrip("0123456789")
        if base != name and base in schema.tags and len(name) - len(base) <= 2:
            entry = schema.tags.pop(name); into = schema.tags[base]
            into["templates"] |= entry["templates"]; into["prose"] |= entry["prose"]
            for key, pats in entry["keys"].items():
                into["keys"].setdefault(key, set()).update(pats)
            numbered.add(base)
    for group, lines in MANUAL.items():
        for line in lines:
            line = addresses(line)
            add_format(schema, group, line, [slot_class(m) or "text" for m in conversions(line)])
    return schema, numbered


def add_lines(schema, resolver, src, index, args, position, group, rest, translated, keys_only=False):
    """Adds every line of one format string to group."""
    rest = addresses(rest)
    convs = conversions(rest)
    classes = []
    # Arguments after the format, by conversion (a '*' takes one more).
    arg_at = position + 1 if position is not None and not translated else None
    for m in convs:
        if arg_at is not None:
            if m.group(2) == "*":
                arg_at += 1
            if m.group(3) == "*":
                arg_at += 1
        cls = slot_class(m)
        if cls is None:
            cls = resolve_slot(schema, resolver, src, args, arg_at, group, rest, m)
        if group in TAG_FLAGS and TAG_FLAGS[group] == "I" and cls not in ("enum",) and not cls.startswith("enum:"):
            key = key_before(rest, m.start())
            if key is None or key in INPUT_RECORD_KEYS or key in INPUT_KEYS:
                cls = "input"
        elif key_before(rest, m.start()) in INPUT_KEYS:
            cls = "input"
        key = key_before(rest, m.start()) or key_of_token(rest, m.start())
        if cls in NUMERIC and key and (DECLARED.get((group, key)) or (key in PERSONAL_KEYS and DECLARED.get(key))):
            declared = DECLARED.get((group, key)) or DECLARED.get(key)
            if key in PERSONAL_KEYS or declared in ("mac", "ip", "user", "host", "url", "network", "input", "text"):
                cls = declared
        classes.append(cls)
        schema.stats["slots"] += 1
        if arg_at is not None:
            arg_at += int(m.group(2)) if m.group(5) in ("\x0e", "\x0f") else 1
    schema.stats["literals"] += 1
    # Lines: split the format at newlines, keeping each line's classes.
    at = 0
    for line in rest.split("\n"):
        line = line.rstrip("\r")
        count = len(conversions(line))
        line_classes = classes[at:at + count]; at += count
        if keys_only:
            skel, convs2 = skeleton(line)
            entry = schema.tag(group)
            for m in re.finditer(r"(?<![A-Za-z0-9_.\x01-])([A-Za-z_][A-Za-z0-9_.\x01-]*)=", skel):
                key, start = m.group(1), m.end()
                end = start
                while end < len(skel) and skel[end] != " ":
                    end += 1
                if end > start:
                    entry["keys"].setdefault(key.replace("\x01", "#"), set()).add(slice_parts(skel, convs2, line_classes, start, end))
            continue
        add_format(schema, group, line, line_classes)


def key_before(text, offset):
    if offset == 0 or text[offset - 1] != "=":
        return None
    skel, _ = skeleton(text[:offset - 1])
    m = KEYCHARS.search(skel)
    return m.group(0).replace("\x01", "#") if m else None


def key_of_token(text, offset):
    """The key whose value token holds offset ("peer=%u:%.15s" -> peer)."""
    skel, _ = skeleton(text[:offset])
    token = skel[skel.rfind(" ") + 1:]
    m = re.match(r"([A-Za-z_][A-Za-z0-9_.\x01-]*)=", token)
    return m.group(1).replace("\x01", "#") if m else None


def resolve_slot(schema, resolver, src, args, arg_at, group, rest, m):
    if arg_at is not None and arg_at < len(args):
        got = resolver.expr(src, args[arg_at][0], args[arg_at][1])
        if got:
            schema.stats["resolved"] += 1
            return schema.enum(got)
    key = key_before(rest, m.start()) or key_of_token(rest, m.start())
    if key is None:
        words = re.findall(r"[A-Za-z][A-Za-z0-9_]*", skeleton(rest[:m.start()])[0].replace("\x01", " "))
        label = "@" + words[-1] if words else None
        for k in ((group, label), label):
            if label and k in DECLARED:
                schema.stats["declared"] += 1
                return DECLARED[k]
        schema.stats["field"] += 1
        return "field"
    for k in ((group, key), key, key.rstrip("#").rstrip("_")):
        if k in DECLARED:
            schema.stats["declared"] += 1
            return DECLARED[k]
    schema.stats["text"] += 1
    return "text"


# ---- output ----
def fnv(data):
    """FNV-1a, 64 bits (scrub.c ls_hash64)."""
    h = 0xcbf29ce484222325
    for byte in data:
        h ^= byte
        h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def fnv32(text):
    """FNV-1a, 32 bits (scrub.c ls_hash32): tags, keys, code literals."""
    h = 0x811c9dc5
    for byte in text.encode("latin-1", errors="replace"):
        h ^= byte
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def class_id(name):
    if name.startswith("enum:"):
        return ENUM_BASE + int(name[5:])
    return CLASSES.index(name)


LEXICON_SKIP = ("sdk/mesa/", "sdk/newlib/", "sdk/freetype/", "sdk/gallium/", "sdk/win32/lz32/mspack/")
LEXICON_WORD = re.compile(r"[a-z0-9][a-z0-9_.:+/-]{0,31}|[A-Z0-9][A-Z0-9_]{0,31}")


AREA_LIST = "config/area-selftest.lst"
EXPORTS = "config/win98-exports.json"   # the Windows 98 DLL export names: a symbol's provenance


def lexicon(root=ROOT):
    """The "word" class: every short lower-case or upper-case code literal of
    the CiukiOS sources (third-party trees excluded), the check, row and area
    ids of the area self-test manifest (its records name them), and the
    Windows 98 export names (a symbol's provenance, scrub.c symbol_value)."""
    words = set()
    import json

    def strings(x):
        if isinstance(x, dict):
            for v in x.values():
                yield from strings(v)
        elif isinstance(x, list):
            for v in x:
                yield from strings(v)
        elif isinstance(x, str):
            yield x
    words.update(w for w in strings(json.loads((root / EXPORTS).read_text(encoding="utf-8")))
                 if re.fullmatch(r"[A-Za-z_?@$][A-Za-z0-9_@?$]{1,95}", w))
    for line in (root / AREA_LIST).read_text(encoding="latin-1").splitlines():
        fields = line.split()
        if len(fields) >= 2 and fields[0] in ("check", "row", "area"):
            words.update(fields[1:3] if fields[0] == "area" else fields[1:2])
            for field in fields[2:]:
                if field.startswith(("rows=", "kind=", "kernel=", "program=")):
                    words.update(w for w in field.split("=", 1)[1].split(",") if LEXICON_WORD.fullmatch(w))
    for tree in TREES:
        for path in (root / tree).rglob("*"):
            rel = path.relative_to(root).as_posix()
            if path.suffix not in (".c", ".h", ".inc") or rel.startswith(LEXICON_SKIP) or rel in SKIP or not path.is_file():
                continue
            for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"', path.read_text(encoding="latin-1")):
                if LEXICON_WORD.fullmatch(m.group(1)):
                    words.add(m.group(1))
    return words


def render(schema, numbered, words):
    parts_hash, parts_meta, patterns, pattern_ids = [], [], [], {}

    def pattern(parts):
        if parts in pattern_ids:
            return pattern_ids[parts]
        first = len(parts_hash)
        for p in parts:
            if p[0] == "L":
                text = p[1].encode("latin-1", errors="replace")
                for k in range(0, len(text), 4095):
                    chunk = text[k:k + 4095]
                    parts_hash.append(fnv(chunk)); parts_meta.append(len(chunk))
            else:
                parts_hash.append(0); parts_meta.append(class_id(p[1]) << 12 | (1 if p[2] else 0))
        pattern_ids[parts] = len(patterns)
        patterns.append((first, len(parts_hash) - first))
        return pattern_ids[parts]

    def weight(parts):   # most fixed text first: the first full match is the most specific
        return (-sum(len(p[1]) for p in parts if p[0] == "L"), sum(1 for p in parts if p[0] == "S"), repr(parts))

    tags, lists, keys = [], [], []
    flag_bits = {"I": 1, "T": 2, "C": 8}
    for name in sorted(schema.tags, key=lambda n: fnv32(n)):
        entry = schema.tags[name]
        prose = [pattern(t) for t in sorted(entry["prose"], key=weight)]
        key_rows = sorted({(fnv32(key), pattern(p)) for key, pats in sorted(entry["keys"].items())
                           for p in sorted(pats, key=repr)})
        flags = flag_bits.get(TAG_FLAGS.get(name, ""), 0) | (4 if name in numbered else 0) | \
            (16 if name in PREFIX_TAGS else 0) | (32 if name == "" else 0)
        tags.append((fnv32(name), flags, len(lists), len(prose), len(keys), len(key_rows)))
        lists.extend(prose); keys.extend(key_rows)
    if len({t[0] for t in tags}) != len(tags):
        raise SystemExit("tag hash collision")
    check_manifest_keys()
    manifest_rows = []
    for context, keys_ in sorted(MANIFEST_SCHEMA.items()):
        for key, desc in sorted(keys_.items()):
            width = 0
            kind = 0  # JSON string
            if isinstance(desc, tuple):
                cls = class_id(schema.enum(desc))
            elif desc in ("object", "array", "numbers", "bool", "dec"):
                kind = {"object": 1, "array": 2, "numbers": 2, "bool": 3, "dec": 4}[desc]
                if desc == "numbers":
                    manifest_rows.append((fnv32(context + "." + key), fnv32(""), class_id("dec"), 4, 0))
                cls = class_id("dec")
            else:
                if desc.startswith("hex"):
                    width = int(desc[3:] or "0"); desc = "hex"
                elif desc == "location":
                    width = 7; desc = "busid"
                cls = class_id(desc)
            manifest_rows.append((fnv32(context), fnv32(key), cls, kind, width))
    enum_rows, enum_values = [], []
    for values, _ in sorted(schema.enums.items(), key=lambda kv: kv[1]):
        hashed = sorted({fnv(v.encode("latin-1", errors="replace")) for v in values})
        enum_rows.append((len(enum_values), len(hashed))); enum_values.extend(hashed)
    lexicon_values = sorted({fnv32(w) for w in words})

    def rows(items, per, fmt):
        return "\n".join("    " + ",".join(fmt(x) for x in items[k:k + per]) + "," for k in range(0, len(items), per))
    s = schema.stats
    return "\n".join([
        "/* SPDX-License-Identifier: MIT",
        " * Generated by scripts/gen_log_schema.py from the record format strings of",
        " * src/kernel, apps and sdk; do not edit (python3 scripts/gen_log_schema.py).",
        " * fx-testerlogs round 4: the declared schema of every record (scrub.c).",
        f" * {len(tags)} tags, {len(patterns)} patterns of {len(parts_hash)} parts, {len(keys)} keys,",
        f" * {len(enum_rows)} enums of {len(enum_values)} values, {len(lexicon_values)} code literals;",
        f" * %s slots: {s['resolved']} enums, {s['declared']} declared, {s['text']} text, {s['field']} field. */",
        f"#define LS_TAGS {len(tags)}u",
        f"#define LS_ENUMS {len(enum_rows)}u",
        f"#define LS_LEXICON {len(lexicon_values)}u",
        "static const struct ls_json_key ls_json_keys[]={",
        rows(manifest_rows, 3, lambda r: "{0x%08xu,0x%08xu,%d,%d,%d}" % r), "};",
        "static const uint64_t ls_part_hash[]={", rows(parts_hash, 4, lambda h: "0x%016xull" % h), "};",
        "static const uint32_t ls_part_meta[]={", rows(parts_meta, 12, lambda m: "0x%x" % m), "};",
        "static const struct ls_pattern ls_patterns[]={", rows(patterns, 8, lambda p: "{%d,%d}" % p), "};",
        "static const struct ls_tag ls_tags[]={", rows(tags, 3, lambda t: "{0x%08xu,%d,%d,%d,%d,%d}" % t), "};",
        "static const uint16_t ls_lists[]={", rows(lists, 16, str), "};",
        "static const struct ls_key ls_keys[]={", rows(keys, 6, lambda k: "{0x%08xu,%d}" % k), "};",
        "static const struct ls_enum ls_enums[]={", rows(enum_rows, 8, lambda e: "{%d,%d}" % e), "};",
        "static const uint64_t ls_enum_values[]={", rows(enum_values, 4, lambda h: "0x%016xull" % h), "};",
        "static const uint32_t ls_lexicon[]={", rows(lexicon_values, 8, lambda h: "0x%08xu" % h), "};",
        "",
    ])


def listing(schema, numbered):
    def show(parts):
        out = []
        for p in parts:
            out.append(p[1] if p[0] == "L" else "{%s%s}" % (p[1], "~" if p[2] else ""))
        return "".join(out)
    enum_names = {v: k for k, v in schema.enums.items()}
    for name in sorted(schema.tags):
        entry = schema.tags[name]
        print(f"[{name}]{'#' if name in numbered else ''} {TAG_FLAGS.get(name, '')}")
        for t in sorted(entry["templates"], key=repr):
            print("  T " + show(t))
        for t in sorted(entry["prose"], key=repr):
            print("  P " + show(t))
        for key in sorted(entry["keys"]):
            print("  K %s= %s" % (key, " | ".join(show(p) for p in sorted(entry["keys"][key], key=repr))))
    for values, i in sorted(schema.enums.items(), key=lambda kv: kv[1]):
        print(f"enum:{i} " + " ".join(sorted(repr(v) for v in values)))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--check", action="store_true", help="fail when the committed table is not current")
    parser.add_argument("--list", action="store_true", help="print the schema readably")
    parser.add_argument("--stats", action="store_true", help="print the resolution counts")
    args = parser.parse_args(argv)
    schema, numbered = build()
    if args.list:
        listing(schema, numbered); return 0
    text = render(schema, numbered, lexicon())
    if args.stats:
        print(text.split("*/")[0])
    target = ROOT / OUTPUT
    if args.check:
        current = target.read_text() if target.is_file() else ""
        if current != text:
            print(f"{OUTPUT} is not current: run python3 scripts/gen_log_schema.py", file=sys.stderr)
            return 1
        return 0
    if not args.stats:
        target.write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
