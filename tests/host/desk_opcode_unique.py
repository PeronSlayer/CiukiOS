"""fx-mail round 4: every desktop protocol opcode in apps/desktop/protocol.h has
its own number. DESK_URL_OPEN (fx-mail round 3) was first numbered 130, the
value fx-t23logs had given DESK_ACCESS_LISTENERS, while fx-xprocwin's branch
takes 131 (DESK_V3_FOREGROUND) and 132 (DESK_V3_WINDOW_AT); it is 133 now.

An opcode is the message type byte (header byte 1) of a desktop message. The
check covers both opcode enums (desk_opcode, desk_v3_opcode; implicit values
are computed by the host C compiler from the real header, not re-derived) and
every DESK_* #define of protocol.h that the tree uses as a message opcode
(passed as the opcode of desk_message/desk_v3_message/desk_event_message/
u32_wire or a test's message helper, or compared with a packet's opcode or
header byte 1). The v2 and v3 transports share one opcode space: many v2
opcodes are accepted on v3 (v3_parse), so a new number may not repeat any
other opcode of either enum or any opcode #define.

LEGACY lists the overlaps that predate this test, each a v2-only opcode and a
v3-only one told apart by the header version byte (desk_parse hands version 3
to v3_parse). They are frozen: a new overlap fails, and an entry that no
longer overlaps fails too, so the list only shrinks.
SPDX-License-Identifier: GPL-2.0-only"""
from collections import defaultdict
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ENUMS = ("desk_opcode", "desk_v3_opcode")
LEGACY = {
    frozenset(("DESK_CLIPBOARD", "DESK_V3_SOUND")),            # 92
    frozenset(("DESK_CLIPBOARD_EVENT", "DESK_V3_LAUNCH")),     # 93
    frozenset(("DESK_FOLDER_PATH", "DESK_V3_WINDOW_ICON")),    # 97
    frozenset(("DESK_FOLDER_OPEN", "DESK_V3_CONTRAST")),       # 98
    frozenset(("DESK_DOS_RUN", "DESK_V3_SHELL_READY")),        # 112
}
# Opcode #defines present when the test was written: the usage scan must find
# them, so a change of calling convention cannot silently empty the scan.
KNOWN_DEFINES = {"DESK_INPUT_SETTINGS", "DESK_INPUT_STATE", "DESK_ACCESS_SUBSCRIBE",
                 "DESK_ACCESS_PUBLISH", "DESK_ACCESS_EVENT", "DESK_ACCESS_LISTENERS"}
SENDERS = r"(?:desk_message|desk_v3_message|desk_event_message|u32_wire|shell_message|v3msg|msg)"
USE = re.compile(
    SENDERS + r"\s*\([^,()]*(?:\([^()]*\))?[^,()]*,\s*(DESK_\w+)"
    r"|opcode\s*[!=]=\s*(DESK_\w+)"
    r"|(DESK_\w+)\s*[!=]=\s*[\w>.\-]*opcode\b"
    r"|data\[1\]\s*[!=]=\s*(DESK_\w+)")


def strip_comments(text):
    return re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", " ", text, flags=re.S))


def opcode_names(header_text, sources):
    """(enum or 'define', name) for every opcode of the header."""
    code = strip_comments(header_text)
    names = []
    for enum in ENUMS:
        body = re.search(r"enum\s+" + enum + r"\s*\{(.*?)\}", code, re.S)
        if not body:
            raise SystemExit(f"desk opcodes: FAIL enum {enum} not found")
        for item in body.group(1).split(","):
            m = re.match(r"\s*(DESK_\w+)", item)
            if m:
                names.append((enum, m.group(1)))
    defines = set(re.findall(r"^\s*#define\s+(DESK_\w+)\s+(?:0x[0-9a-fA-F]+|\d+)u?\b", code, re.M))
    used = set()
    for text in sources:
        for m in USE.finditer(text):
            used.update(g for g in m.groups() if g)
    names += [("define", n) for n in sorted(defines & used)]
    return names


def values(names, header, include_dirs):
    """Ask the host compiler for each name's value in the real header."""
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
    if not cc:
        raise SystemExit("desk opcodes: FAIL no host C compiler")
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as tmp:
        src = Path(tmp) / "opcodes.c"
        body = "".join(f'    printf("%s %u\\n", "{n}", (unsigned)({n}));\n' for _, n in names)
        src.write_text(f'#include <stdio.h>\n#include "{header}"\nint main(void)\n{{\n{body}    return 0;\n}}\n')
        exe = Path(tmp) / "opcodes"
        flags = [f"-I{d}" for d in include_dirs]
        subprocess.run([cc, "-std=c17", "-w", *flags, str(src), "-o", str(exe)], check=True)
        out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
    return {n: int(v) for n, v in (line.split() for line in out.splitlines())}


def check(names, value_of, legacy=LEGACY):
    """Problems as text; empty when every opcode is distinct (legacy aside)."""
    problems = []
    by_value = defaultdict(list)
    for kind, name in names:
        v = value_of[name]
        if not 1 <= v <= 255:
            problems.append(f"{name} = {v} is not a header byte (1..255)")
        by_value[v].append(name)
    seen_legacy = set()
    for v, group in sorted(by_value.items()):
        if len(group) < 2:
            continue
        pair = frozenset(group)
        if len(group) == 2 and pair in legacy:
            seen_legacy.add(pair)
            continue
        problems.append(f"opcode {v} shared by {', '.join(sorted(group))}")
    for pair in sorted(legacy - seen_legacy, key=sorted):
        problems.append(f"legacy overlap {' / '.join(sorted(pair))} no longer exists: remove it from LEGACY")
    return problems


def tree_sources(root):
    texts = []
    for top in ("apps", "sdk", "tests/host"):
        for path in sorted((root / top).rglob("*.[ch]")):
            texts.append(path.read_text(errors="replace"))
    return texts


def selftest():
    """The check fails for the round 3 collision and for implicit enum values."""
    header = (
        "enum desk_v3_opcode { DESK_V3_A = 64, DESK_V3_B };\n"
        "#define DESK_LISTEN 130u /* opcode */\n#define DESK_FLAG 1u\n"
        "enum desk_opcode { DESK_HELLO = 1, DESK_TWO, /* DESK_FAKE = 9, */ DESK_URL = 130, DESK_C = 65 - 1 };\n")
    sources = ["desk_v3_message(&m,DESK_LISTEN,4,0,0,0); if (p->flags==DESK_FLAG) {}"]
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as tmp:
        (Path(tmp) / "fixture.h").write_text(header)
        names = opcode_names(header, sources)
        got = values(names, "fixture.h", [tmp])
    assert ("define", "DESK_LISTEN") in names and ("define", "DESK_FLAG") not in names, names
    assert all(n != "DESK_FAKE" for _, n in names), names
    problems = check(names, got, legacy=set())
    assert any("130 shared by DESK_LISTEN, DESK_URL" in p for p in problems), problems
    assert any("64 shared by DESK_C, DESK_V3_A" in p for p in problems), problems
    assert check(names, got, legacy={frozenset(("DESK_LISTEN", "DESK_URL")), frozenset(("DESK_C", "DESK_V3_A"))}) == []
    stale = check(names, got, legacy={frozenset(("DESK_LISTEN", "DESK_URL")), frozenset(("DESK_C", "DESK_V3_A")),
                                      frozenset(("DESK_HELLO", "DESK_TWO"))})
    assert len(stale) == 1 and "no longer exists" in stale[0], stale


def main():
    selftest()
    header = ROOT / "apps/desktop/protocol.h"
    names = opcode_names(header.read_text(errors="replace"), tree_sources(ROOT))
    found = {n for kind, n in names if kind == "define"}
    if not KNOWN_DEFINES <= found:
        print(f"desk opcodes: FAIL usage scan missed opcode #defines {sorted(KNOWN_DEFINES - found)}")
        return 1
    value_of = values(names, str(header), [ROOT / "src/kernel/include", ROOT / "apps/desktop",
                                           ROOT / "sdk/win32/include"])
    problems = check(names, value_of)
    if problems:
        print("desk opcodes: FAIL " + "; ".join(problems))
        return 1
    print(f"desk opcodes: PASS {len(names)} opcodes ({len(found)} #defines) distinct, "
          f"{len(LEGACY)} frozen v2/v3 overlaps, DESK_URL_OPEN = {value_of['DESK_URL_OPEN']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
