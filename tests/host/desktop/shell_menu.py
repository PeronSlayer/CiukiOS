"""Start menu geometry of the desktop shell (apps/desktop/shell.c) at 1024x768, for the scripted QEMU cases.

System status and clock/date are at the top right; task buttons occupy the
bottom bar. Scripted Task Manager clicks stay within their bottom buttons.

The Ciuki (Start) button (fx-t31-ui C2 pill) sits at the left end of the 32 px top bar, x 3..89, y 3..29 (generated start-orb.json / start-orb.h). Its menu drops from it: CiukiOS Update and its separator (fx-bc-ux1), then
the rows from Programs, at x 3; Programs spans y 73..103 (x 3..187). Hovering or clicking Programs opens its submenu at x 184..334 with rows of 22 px, top-aligned
with Programs (box top y 70): the known programs present in /Programs in PROGRAM_ORDER, then "Accessories" when an
accessory is present, "Games" when dosbox is present (the bundled shareware games, owner decision
2026-10-12), then a separator (8 px) and "Developer" when any other program is present (shell.c build(),
SH_MENU_PROGRAMS). shell.c layout() would move the submenu up only if it crossed the
taskbar. A script clamps the pointer to the top-left corner, moves onto the Ciuki button (START_CLICK) and
clicks it, moves down onto Programs (PROGRAMS_CLICK_Y) and clicks it, moves right along the Programs row
into the submenu, then down to the program row (submenu_row_y), clicks it and moves back.

Regenerating the cases after a layout change: tests/host/desktop/shell_menu.py --regenerate rewrites, from
this model, the pointer path of each scripted case up to the program click (the corner clamp, the moves
onto the Ciuki button, Programs and the program row) and the move after the launch click, so every later
pointer position stays the same; then the move before each ANCHORS click so that click lands on its
absolute target (the later path moves with it). Untracked scratch suites (tests/suites/zz-*.json, such as
zz-ui.json) that carry copies of these cases are rewritten with them. start_menu_cases() lists every case of
tests/suites/*.json whose pointer clicks the Ciuki button; each must be in TARGETS (test_tasks.py)."""
# SPDX-License-Identifier: MIT
import json
from pathlib import Path
import re
import sys

# The tables of shell.c (programs[], category "programs", "accessories", "games", "system-tools") in menu order.
PROGRAM_ORDER = ["ciuknote", "files", "netsurf", "tasks", "dosbox", "lua", "printers", "control", "music", "viewer", "paint", "terminal", "mail"]
ACCESSORIES = ["calc", "charmap", "wordpad", "briefcase", "clock", "help", "mixer", "serial", "dcc", "telnet", "regedit", "viewer"]
GAMES = ["mines", "solitaire", "freecell", "hearts"]
SYSTEM_TOOLS = ["hwreport", "scandisk", "msconfig", "logview", "clipbrd", "resmeter", "schedtask", "diskmgmt", "sysinfo", "sysmon"]
SCREEN_W, SCREEN_H = 1024, 768
ORB = json.loads((Path(__file__).resolve().parents[3] / "apps/desktop/start-orb.json").read_text())
TOP_BAR = ORB["bar_height"]
START_BUTTON = tuple(ORB["orb_box"])
START_CLICK = (START_BUTTON[0]+START_BUTTON[2]//2, START_BUTTON[1]+START_BUTTON[3]//2)
MENU_X, MENU_W = START_BUTTON[0], 184
START_TOP = TOP_BAR
# fx-bc-ux1 (SM-1): "CiukiOS Update" heads the menu with its separator, as
# Windows Update in Windows 98, whenever /Programs/update is in the image:
# Programs follows one 30 px row and one 8 px separator lower.
UPDATE_ROWS = 30 + 8
PROGRAMS_ROW = (START_TOP + 3 + UPDATE_ROWS, START_TOP + 3 + UPDATE_ROWS + 30)
PROGRAMS_CLICK_Y = (PROGRAMS_ROW[0] + PROGRAMS_ROW[1]) // 2
SUBMENU_X = (MENU_X + MENU_W - 3, MENU_X + MENU_W - 3 + 150)
SUB_ROW = 22
SEPARATOR = 8
TASKBAR_TOP = SCREEN_H - 32
# Scripted cases and the program each one launches (tests/suites/f2-desktop.json, f1-usb.json).
# fx-bc-ux1 round 2: every case of every suite whose pointer clicks the Ciuki
# button must be listed (start_menu_cases() finds them; test_tasks.py checks
# it). usb-wheel-uhci and files-usb-transfer-qemu-t23 were missing, kept the
# old Programs row and would have opened CiukiOS Update.
TARGETS = {"desktop-shell-qemu-t23": "demo", "desktop-shell-qemu-e500": "demo", "files-qemu-t23": "files",
           "ciuknote-qemu-t23": "ciuknote", "tasks-qemu-t23": "tasks",
           "usb-input-uhci": "demo", "usb-input-ohci": "demo", "usb-wheel-uhci": "demo",
           "files-usb-transfer-qemu-t23": "files"}
# The first click after the launch (1-based click number, absolute target):
# Files runs its test at frame (4, 36), client (7, 60); its first scripted click is the View menu title,
# client (97, 10) in the Files UI harness (files_ui_test.c SCRIPT view_title), and the rest of the Files path
# is relative to it. Task Manager: its taskbar button (task buttons span y 739..765).
ANCHORS = {"files-qemu-t23": (4, (7 + 97, 60 + 10)), "files-usb-transfer-qemu-t23": (4, (7 + 97, 60 + 10)),
           "tasks-qemu-t23": (4, (300, 751))}
SUITES = ("tests/suites/f2-desktop.json", "tests/suites/f1-usb.json")
# Scratch suites (tests/suites/zz-*.json) stay untracked; --regenerate rewrites
# the copies of the TARGETS cases in any that exist.
SCRATCH = "tests/suites/zz-*.json"


def clicks_of(case):
    """The absolute pointer position of every button press of each input action (the cursor starts at the centre)."""
    out = []
    for action in case.get("actions") or []:
        if not isinstance(action, dict) or "batches" not in action:
            continue
        x, y = SCREEN_W // 2, SCREEN_H // 2
        for batch in action["batches"]:
            for event in batch["events"]:
                data = event["data"]
                if event["type"] == "rel":
                    if data["axis"] == "x": x = min(max(x + data["value"], 0), SCREEN_W - 1)
                    else: y = min(max(y + data["value"], 0), SCREEN_H - 1)
                elif event["type"] == "btn" and data["down"] and data["button"] == "left":
                    out.append((x, y))
    return out


def start_menu_cases(root):
    """{(suite, case id): clicks} for every scripted case of tests/suites/*.json that clicks the Ciuki button."""
    x, y, w, h = START_BUTTON
    found = {}
    for path in sorted((root / "tests/suites").glob("*.json")):
        for case in json.loads(path.read_text()).get("cases", []):
            clicks = clicks_of(case)
            if any(x <= cx < x + w and y <= cy < y + h for cx, cy in clicks):
                found[(str(path.relative_to(root)), case["id"])] = clicks
    return found


def program_row(programs, name):
    return [p for p in PROGRAM_ORDER if p in programs].index(name)


def submenu_height(programs):
    rows = sum(p in programs for p in PROGRAM_ORDER)
    rows += any(p in programs for p in ACCESSORIES)
    rows += any(p in programs for p in SYSTEM_TOOLS)
    rows += "dosbox" in programs or any(p in programs for p in GAMES)   # Games (shell.c SH_MENU_GAMES)
    developer = any(p not in PROGRAM_ORDER and p not in ACCESSORIES and p not in SYSTEM_TOOLS and p not in GAMES for p in programs)
    return 6 + (rows + developer) * SUB_ROW + (SEPARATOR if developer else 0)


def submenu_top(programs):
    """The submenu box's top edge: Programs' top minus the 3 px frame, moved up above the taskbar."""
    top = PROGRAMS_ROW[0] - 3
    return min(top, TASKBAR_TOP - submenu_height(programs))


def submenu_row_y(programs, name):
    """The centre line of the program's row in the Programs submenu."""
    return submenu_top(programs) + 3 + program_row(programs, name) * SUB_ROW + SUB_ROW // 2


def check_launch(test, clicks, programs, name, label=""):
    """clicks[0] Ciuki button, clicks[1] Programs, clicks[2] the program's submenu row."""
    x, y, w, h = START_BUTTON
    test.assertTrue(x <= clicks[0][0] < x + w and y <= clicks[0][1] < y + h, label)
    if name == "demo":  # fx-isoclean: sample Start open/close, then launch through Win+R.
        test.assertEqual(clicks[1], clicks[0], label)
        test.assertEqual(clicks[2], (512, 700), label)
        return
    test.assertTrue(MENU_X <= clicks[1][0] < MENU_X + MENU_W and PROGRAMS_ROW[0] <= clicks[1][1] < PROGRAMS_ROW[1], label)
    test.assertTrue(SUBMENU_X[0] <= clicks[2][0] < SUBMENU_X[1], label)
    first = submenu_top(programs) + 3
    test.assertGreaterEqual(clicks[2][1], first, label)
    test.assertEqual((clicks[2][1] - first) // SUB_ROW, program_row(programs, name), label)


def image_programs(root):
    # fx-ota ssh: the SSH builder installs its tools in /WINDOWS/COMMAND, not
    # /Programs; scanning it keeps a /Programs/... path there from adding rows.
    recipes = (root / "scripts/build_image.py", root / "apps/tcc/build_tcc.py", root / "apps/sshd/build_sshd.py")
    return sorted({n for p in recipes for n in re.findall(r'"/Programs/([A-Za-z0-9_.-]+)"', p.read_text())} - {"desktop"})


def walk(case):
    """(phase, event data, x before, y before) for every relative move; phase = clicks before it."""
    x, y, clicks, moves = SCREEN_W // 2, SCREEN_H // 2, 0, []
    for batch in case["actions"][0]["batches"]:
        for event in batch["events"]:
            data = event["data"]
            if event["type"] == "rel":
                moves.append((clicks, data, x, y))
                if data["axis"] == "x": x = min(max(x + data["value"], 0), SCREEN_W - 1)
                else: y = min(max(y + data["value"], 0), SCREEN_H - 1)
            elif event["type"] == "btn" and data["down"] and data["button"] == "left": clicks += 1   # wheel pulses are no clicks
    return moves


def launch_path(case, programs, changed):
    """Rewrites the moves up to the first move after the launch click (click 3)."""
    if TARGETS[case["id"]] == "demo":
        return  # Fixed pointer samples precede the Run command; no Programs row.
    moves = walk(case)
    # Centre the first click in the orb. Preserve the later submenu path by
    # absorbing the horizontal shift in its first move after Programs.
    xs = [m for m in moves if m[0] == 0 and m[1]["axis"] == "x"]
    _, last_x, before_x, _ = xs[-1]
    old_x = min(max(before_x + last_x["value"], 0), SCREEN_W-1)
    if old_x != START_CLICK[0]:
        delta = old_x - START_CLICK[0]
        last_x["value"] -= delta
        following = next(m[1] for m in moves if m[0] >= 2 and m[1]["axis"] == "x")
        following["value"] += delta
        changed.append((case["id"], f"Start x {old_x}->{START_CLICK[0]}"))
    # The absolute position after the first move of phase 3 (y; x is restored by its x move) must stay.
    after = [m for m in moves if m[0] == 3 and m[1]["axis"] == "y"]
    assert after, case["id"]
    first_after = after[0]
    keep_y = min(max(first_after[3] + first_after[1]["value"], 0), SCREEN_H - 1)
    targets = {1: START_CLICK[1], 2: PROGRAMS_CLICK_Y, 3: submenu_row_y(programs, TARGETS[case["id"]])}
    y = SCREEN_H // 2
    for phase in (0, 1, 2):
        ys = [m for m in moves if m[0] == phase and m[1]["axis"] == "y"]
        assert ys, (case["id"], phase)
        for k, (_, data, _, _) in enumerate(ys):
            if k + 1 < len(ys):
                value = -abs(data["value"]) if phase == 0 else data["value"]   # phase 0: clamp to the top edge
            else:
                value = targets[phase + 1] - y
            if value != data["value"]:
                changed.append((case["id"], f"phase {phase} y {data['value']}->{value}"))
                data["value"] = value
            y = min(max(y + value, 0), SCREEN_H - 1)
    data = first_after[1]
    value = keep_y - y
    if value != data["value"]:
        changed.append((case["id"], f"after launch y {data['value']}->{value}"))
        data["value"] = value


def anchor(case, changed):
    number, (ax, ay) = ANCHORS[case["id"]]
    x, y, clicks, last = SCREEN_W // 2, SCREEN_H // 2, 0, {}
    for batch in case["actions"][0]["batches"]:
        for event in batch["events"]:
            data = event["data"]
            if event["type"] == "rel":
                before = x if data["axis"] == "x" else y
                value = min(max(before + data["value"], 0), (SCREEN_W - 1 if data["axis"] == "x" else SCREEN_H - 1))
                if data["axis"] == "x": x = value
                else: y = value
                last[data["axis"]] = (data, before)
            elif event["type"] == "btn" and data["down"] and data["button"] == "left":
                clicks += 1
                if clicks == number:
                    for axis, target, now in (("x", ax, x), ("y", ay, y)):
                        if target != now:
                            move, before = last[axis]
                            move["value"] = target - before
                            changed.append((case["id"], f"click {number} {axis} {now}->{target}"))
                    return


REL_VALUE = re.compile(r'"type":\s*"rel",\s*"data":\s*\{\s*"axis":\s*"[xy]",\s*"value":\s*(-?\d+)')


def rel_events(node, out):
    """The data of every relative pointer event, in document order."""
    if isinstance(node, dict):
        if node.get("type") == "rel" and isinstance(node.get("data"), dict): out.append(node["data"])
        for value in node.values(): rel_events(value, out)
    elif isinstance(node, list):
        for value in node: rel_events(value, out)
    return out


def rewrite_values(text, suite, before):
    """The suite text with only the changed relative-move values replaced, so a suite keeps its own layout
    (files-usb-transfer-qemu-t23 has compact batches; a full json.dumps would reformat it)."""
    events = rel_events(suite, [])
    spans = list(REL_VALUE.finditer(text))
    assert len(spans) == len(events) == len(before), (len(spans), len(events), len(before))
    out, at = [], 0
    for match, event, old in zip(spans, events, before):
        assert int(match[1]) == old, (match.start(), match[1], old)
        if event["value"] != old:
            out += [text[at:match.start(1)], str(event["value"])]; at = match.end(1)
    return "".join(out) + text[at:]


def regenerate(root):
    """Rewrite PS/2 and USB launch paths while preserving all later targets."""
    programs=image_programs(root)
    changed=[]
    for path in [root / name for name in SUITES] + sorted(root.glob(SCRATCH)):
        text=path.read_text()
        suite=json.loads(text)
        before=[e["value"] for e in rel_events(suite,[])]
        for case in suite["cases"]:
            if case["id"] not in TARGETS:
                continue
            launch_path(case,programs,changed)
            if case["id"] in ANCHORS:
                anchor(case,changed)
        new=rewrite_values(text,suite,before)
        assert json.loads(new)==suite, path.name
        if new!=text: path.write_text(new)
    return changed


if __name__ == "__main__" and sys.argv[1:] == ["--regenerate"]:
    print(regenerate(Path(__file__).resolve().parents[3]))
