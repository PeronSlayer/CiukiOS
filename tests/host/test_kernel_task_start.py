#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fx-kstart: every kernel task that is created is started.

task_create_kernel and task_create_user return a task in T_BLOCKED; only
task_start queues it (src/kernel/core/task.c). fx-hlblack3 (pointer) and
fx-kstart (gameport, joystick-settings, floppy, lpt-pnp) found workers that
were created and never ran. This static check fails when a source under
src/kernel creates a task and the creating function neither calls
task_start on the same handle after the creation nor hands the task to one
of the DOCUMENTED starters below. Self-tests prove it catches the defect
patterns and that no documented starter is stale.
"""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ROOT / "src/kernel"
CREATE = re.compile(r"\btask_create_(?:kernel|user)\s*\(")
DEFINITION = re.compile(r"struct\s+task\s*\*\s*task_create_(?:kernel|user)\s*\(")
START = re.compile(r"\btask_start\s*\(([^;]*?)\)\s*;")
ASSIGN = re.compile(r"([A-Za-z_][\w.\->\[\]]*)\s*=(?!=)")
CALLEE = re.compile(r"([A-Za-z_]\w*)\s*\([^()]*$")

# (path under src/kernel, handle or receiving function): (who starts it, a
# regular expression that must still match the file, proving the starter).
DOCUMENTED = {
    ("core/task.c", "idle_task"): (
        "the scheduler switches to idle_task directly when no task is ready; it is never queued",
        r"next = idle_task"),
    ("vm/dosvm.c", "owner_publish"): (
        "owner_publish stores it as v->task; dosvm_start calls task_start(v->task) after the commit",
        r"task_start\(v->task\)"),
    ("ndis/native.c", "t"): (
        "n->task=t; the NDIS host starts it once live (wake_host, return hook)",
        r"task_start\(n->task\)"),
    ("probes/probes.c", "t"): (
        "spawn() returns the payload; each probe starts it (task_start(a.t), ...)",
        r"task_start\(\w+\.t\)"),
}


def blank(text):
    """Comments and string/char literals become spaces; offsets and lines kept."""
    out, i, n = list(text), 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out[i:j] = " " * (j - i); i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out[i:j] = [ch if ch == "\n" else " " for ch in text[i:j]]; i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out[i + 1:j - 1] = [ch if ch == "\n" else " " for ch in text[i + 1:j - 1]]; i = j
        else:
            i += 1
    return "".join(out)


def function_body(code, at):
    """The outermost brace block containing offset `at`, as (start, end)."""
    depth, start = 0, None
    for i, c in enumerate(code):
        if c == "{":
            if depth == 0: start = i
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0 and start is not None and start < at < i: return start, i
    return None


def key(expr):
    """Last member name of a handle expression: q->worker, workers[i], bg.task."""
    expr = re.sub(r"\[[^\]]*\]", "", expr.strip())
    return re.split(r"->|\.", expr)[-1].strip(" ()&*")


def violations(path, text):
    code, found = blank(text), []
    for m in CREATE.finditer(code):
        if DEFINITION.search(code[max(0, m.start() - 40):m.end()]):
            continue  # the definition or a prototype
        line = code.count("\n", 0, m.start()) + 1
        body = function_body(code, m.start())
        if not body:
            continue  # a prototype or macro text, not a call site
        stmt = max(code.rfind(c, body[0], m.start()) for c in ";{}") + 1
        prefix = code[stmt:m.start()]
        assigned = ASSIGN.findall(prefix)
        handle = key(assigned[-1]) if assigned else None
        callee = CALLEE.search(prefix)
        receiver = callee.group(1) if callee and callee.group(1) not in ("if", "while", "return") else None
        documented = DOCUMENTED.get((path, handle)) or DOCUMENTED.get((path, receiver))
        if documented:
            if not re.search(documented[1], text):
                found.append((line, f"documented starter no longer present: {documented[0]}"))
            continue
        if not handle:
            found.append((line, "task created without a handle: it can never be started"))
            continue
        starts = [key(s.group(1)) for s in START.finditer(code, m.end(), body[1])]
        if handle not in starts:
            found.append((line, f"task '{handle}' is created and never started in this function"))
    return found


def scan():
    result, used = {}, set()
    for source in sorted(list(KERNEL.rglob("*.c")) + list(KERNEL.rglob("*.h"))):
        text = source.read_text(errors="replace")
        if "task_create_" not in text:
            continue
        path = source.relative_to(KERNEL).as_posix()
        for (doc_path, name) in DOCUMENTED:
            if doc_path == path: used.add((doc_path, name))
        bad = violations(path, text)
        if bad: result[path] = bad
    return result, used


class TaskStartTests(unittest.TestCase):
    def test_kernel_sources_start_every_created_task(self):
        bad, _ = scan()
        report = [f"src/kernel/{p}:{line}: {why}" for p, items in bad.items() for line, why in items]
        self.assertEqual(report, [], "\n" + "\n".join(report))

    def test_documented_starters_are_current(self):
        _, used = scan()
        self.assertEqual(sorted(set(DOCUMENTED) - used), [], "documented starter for a file without a creation")

    def test_detects_the_defect_patterns(self):
        # The four fx-kstart sites as they were on 370c20f90, reduced.
        gameport = 'void gameport_init(void)\n{\n    if (!task_create_kernel("gameport",worker,0,P_NORMAL)) klog("x");\n}\n'
        floppy = 'void floppy_init(void)\n{\n    if (!task_create_kernel("floppy",attach,0,P_DEVICE)) r="u";\n}\n'
        stored = 'void f(void)\n{\n    struct task *t = task_create_kernel("w", fn, 0, P_DEVICE);\n    if (!t) return;\n}\n'
        other = ('void f(void)\n{\n    struct task *t = task_create_kernel("w", fn, 0, P_DEVICE);\n'
                 '    task_start(worker);\n}\n')
        before = ('void f(void)\n{\n    task_start(t);\n    t = task_create_kernel("w", fn, 0, P_DEVICE);\n}\n')
        for text in (gameport, floppy, stored, other, before):
            self.assertTrue(violations("drivers/x.c", text), text)

    def test_accepts_the_working_patterns(self):
        pointer = ('int f(void)\n{\n    struct task *created = task_create_kernel("pointer", m, 0, P_DEVICE);\n'
                   '    if (!created) return -ENOMEM;\n    mover = created;\n    task_start(created);\n}\n')
        usb = ('void f(void)\n{\n    for (i = 0; i < n; i++) workers[i] = task_create_kernel(name, s, &h[i], P_DEVICE);\n'
               '    struct task *input = task_create_kernel("usb-hid", in, 0, P_DEVICE);\n'
               '    for (i = 0; i < n; i++) task_start(workers[i]);\n    task_start(input);\n}\n')
        member = ('int f(struct q *q)\n{\n    q->worker=task_create_kernel("storage-io",w,q,C);\n'
                  '    if (!q->worker) return -1;\n    task_start(q->worker);\n}\n')
        ternary = ('void f(void)\n{\n    struct task *com = owned ? task_create_kernel("com-pnp", c, NULL, P_DEVICE) : NULL;\n'
                   '    if (com) task_start(com);\n}\n')
        commented = ('void f(void)\n{\n    /* task_create_kernel("x") */\n    const char *s = "task_create_kernel(";\n}\n')
        for text in (pointer, usb, member, ternary, commented):
            self.assertEqual(violations("drivers/x.c", text), [], text)


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False, verbosity=1).result.wasSuccessful() else 1)
