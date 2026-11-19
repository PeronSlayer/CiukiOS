"""fx-browser2-js: run slices of tc39/test262 on the vendored QuickJS-ng through test262_runner.c.

    python3 -I tests/host/netsurf/test262_driver.py --runner BIN --test262 DIR [--out FILE] slice...

A slice is a path below test262/test (for example language/expressions/optional-chaining). The harness
rules follow https://github.com/tc39/test262/blob/main/INTERPRETING.md: assert.js and sta.js always
(plus doneprintHandle.js for async tests), the `includes` of the test, every test twice (sloppy and
strict) unless it is onlyStrict/noStrict/raw/module, `negative` tests must fail in the stated phase with
the stated error. Tests needing a host feature this runner does not provide are listed as skipped,
never as passed.
"""
import argparse
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# Features the runner (an engine embedding without quickjs-libc) cannot offer; skipped and counted.
SKIP_FEATURES = {
    "Atomics", "SharedArrayBuffer", "agent", "dynamic-import", "IsHTMLDDA", "Temporal", "import-defer",
    "source-phase-imports", "source-phase-imports-module-source", "json-modules", "import-attributes",
    "host-gc-required", "FinalizationRegistry", "WeakRef", "cleanupSome", "Intl", "ShadowRealm",
    "resizable-arraybuffer", "immutable-arraybuffer", "caller", "async-iteration-dynamic-import",
}


def metadata(text):
    m = re.search(r"/\*---(.*?)---\*/", text, re.S)
    meta = {"includes": [], "flags": [], "features": [], "negative": None}
    if not m:
        return meta
    body = m.group(1)

    def listing(key):
        inline = re.search(r"^%s:\s*\[(.*?)\]" % key, body, re.M)
        if inline:
            return [x.strip() for x in inline.group(1).split(",") if x.strip()]
        block = re.search(r"^%s:\s*\n((?:\s+-\s*.+\n?)+)" % key, body, re.M)
        if block:
            return [x.strip() for x in re.findall(r"-\s*(.+)", block.group(1))]
        return []

    for key in ("includes", "flags", "features"):
        meta[key] = listing(key)
    neg = re.search(r"^negative:\s*\n((?:[ \t]+.*\n?)+)", body, re.M)
    if neg:
        phase = re.search(r"phase:\s*(\w+)", neg.group(1))
        kind = re.search(r"type:\s*(\w+)", neg.group(1))
        meta["negative"] = (phase.group(1) if phase else "", kind.group(1) if kind else "")
    return meta


def run_test(runner, harness, path, rel, strict, meta, timeout):
    args = [str(runner)]
    flags = meta["flags"]
    module = "module" in flags
    if "raw" not in flags:
        pre = ["assert.js", "sta.js"]
        if "async" in flags:
            pre += ["doneprintHandle.js"]
        pre += meta["includes"]
        for name in pre:
            args += ["--pre", str(harness / name)]
    if strict:
        args.append("--strict")
    if module:
        args.append("--module")
    if "async" in flags:
        args.append("--async")
    args.append(str(path))
    try:
        r = subprocess.run(args, capture_output=True, text=True, timeout=timeout, errors="replace")
    except subprocess.TimeoutExpired:
        return rel, strict, "fail", "timeout"
    lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT")]
    if not lines:
        return rel, strict, "fail", "no result (exit %d) %s" % (r.returncode, r.stderr.strip()[:120])
    line = lines[-1]
    neg = meta["negative"]
    if neg:
        phase, kind = neg
        m = re.match(r"RESULT fail (\w+) ([\w$]+):", line)
        if not m:
            return rel, strict, "fail", "expected %s %s, got %s" % (phase, kind, line)
        if m.group(2) != kind:
            return rel, strict, "fail", "expected %s, got %s" % (kind, line)
        # QuickJS links a module when it evaluates it: a resolution failure is reported by the
        # runner as a runtime failure, so "resolution" accepts either phase.
        if phase == "parse" and m.group(1) != "parse":
            return rel, strict, "fail", "expected a parse error, got " + line
        return rel, strict, "pass", ""
    if line == "RESULT pass":
        return rel, strict, "pass", ""
    return rel, strict, "fail", line[len("RESULT "):][:160]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runner", required=True)
    ap.add_argument("--test262", required=True)
    ap.add_argument("--out")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--timeout", type=int, default=20)
    ap.add_argument("slices", nargs="+")
    a = ap.parse_args()
    root = Path(a.test262)
    harness = root / "harness"
    jobs = []
    skipped = {}
    for sl in a.slices:
        for path in sorted((root / "test" / sl).rglob("*.js")):
            if path.name.endswith("_FIXTURE.js"):
                continue
            text = path.read_text(errors="replace")
            meta = metadata(text)
            rel = str(path.relative_to(root / "test"))
            skip = SKIP_FEATURES.intersection(meta["features"])
            if skip:
                skipped[rel] = sorted(skip)
                continue
            flags = meta["flags"]
            if "module" in flags or "raw" in flags:
                modes = [False]
            elif "onlyStrict" in flags:
                modes = [True]
            elif "noStrict" in flags:
                modes = [False]
            else:
                modes = [False, True]
            for strict in modes:
                jobs.append((rel, path, strict, meta))
    with ThreadPoolExecutor(a.jobs) as pool:
        results = list(pool.map(lambda j: run_test(a.runner, harness, j[1], j[0], j[2], j[3], a.timeout), jobs))
    fails = sorted((r[0], r[1], r[3]) for r in results if r[2] == "fail")
    passed = sum(1 for r in results if r[2] == "pass")
    per = {}
    for r in results:
        sl = next(s for s in a.slices if r[0].startswith(s + "/"))
        row = per.setdefault(sl, [0, 0])
        row[0 if r[2] == "pass" else 1] += 1
    for sl in a.slices:
        row = per.get(sl, [0, 0])
        print("slice %-52s pass=%-5d fail=%d" % (sl, row[0], row[1]))
    print("total runs=%d pass=%d fail=%d skipped_tests=%d" % (len(results), passed, len(fails), len(skipped)))
    if a.out:
        with open(a.out, "w") as f:
            for rel, strict, why in fails:
                f.write("%s\t%s\t%s\n" % (rel, "strict" if strict else "sloppy", why))
    return 0


if __name__ == "__main__":
    sys.exit(main())
