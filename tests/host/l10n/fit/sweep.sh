#!/bin/bash
# fx-l10nfit: diagnostic sweep. Runs existing host unittest modules once in
# English and once in Italian with the text-audit shim, prints the Italian
# texts that do not fit (analyse.py) and keeps a PNG of every distinct window
# and screen the harnesses rendered (<out-dir>/frames) for visual review.
# The harnesses run with soft assertions and Italian is forced from inside
# the process, so their own PASS/FAIL means nothing here: the sweep is a
# finder, not a gate (the gate is tests/host/l10n/test_fit.py). It is global
# to the worktree: run one sweep at a time and no other shim build meanwhile.
#   tests/host/l10n/fit/sweep.sh <out-dir> tests.host.desktop.test_music ...
# Never run it while the lead's QEMU chain uses the runner lock with modules
# that take it. SPDX-License-Identifier: MIT
set -u
ROOT=$(cd "$(dirname "$0")/../../../.." && pwd)
cd "$ROOT" || exit 1
OUT=$1; shift
mkdir -p "$OUT"
export CIUKI_FIT_CLANG=${CIUKI_FIT_CLANG:-$(command -v clang)} PATH="$ROOT/tests/host/l10n/fit:$PATH" CIUKI_FIT_SOFT=1
FORCE="$ROOT/build/host/l10nfit-force"
trap 'rm -f "$FORCE" "$FORCE.en"' EXIT
mkdir -p "$OUT/frames"
LOCALE="$ROOT/build/host/l10nfit-locale"
python3 - "$LOCALE" <<'PY'
import importlib.util, sys
from pathlib import Path
spec = importlib.util.spec_from_file_location("l10n", "scripts/l10n.py")
tool = importlib.util.module_from_spec(spec); spec.loader.exec_module(tool)
tool.compile_all(Path("."), Path(sys.argv[1]))
PY
# English first (every module, in parallel), then Italian with the force file in place: the
# recorder of a sweep build switches the process to Italian even when its test scrubs the
# environment. Soft assertions (soft/assert.h) keep a harness drawing after an English-only check.
run() {
    timeout 300 nice -n 19 python3 -m unittest "$1" > "$OUT/${1##*.}.$2.out" 2>&1
}
export -f run; export OUT
rm -rf "$FORCE" "$FORCE.en" "$OUT/logs"; mkdir -p "$OUT/logs"
printf '%s\n%s\n\n' "$LOCALE" "$OUT/logs/" > "$FORCE.en"
printf '%s\n' "$@" | xargs -P "${CIUKI_FIT_JOBS:-4}" -I{} bash -c 'run {} en'
rm -f "$FORCE.en"
printf '%s\n%s\n%s\n' "$LOCALE" "$OUT/logs/" "$OUT/frames" > "$FORCE"
printf '%s\n' "$@" | xargs -P "${CIUKI_FIT_JOBS:-4}" -I{} bash -c 'run {} it'
rm -f "$FORCE"
cat "$OUT"/logs/*.log > "$OUT/audit.log" 2>/dev/null
python3 tests/host/l10n/fit/analyse.py "$OUT/audit.log"
python3 - "$OUT/frames" <<'PY'
import sys
from pathlib import Path
from PIL import Image
for raw in sorted(Path(sys.argv[1]).glob("*.xrgb")):
    parts = raw.stem.split("__")
    size = next((tuple(map(int, p.split("x"))) for p in parts if p.replace("x", "").isdigit() and "x" in p), None)
    if size and raw.stat().st_size == size[0] * size[1] * 4:
        Image.frombytes("RGB", size, raw.read_bytes(), "raw", "BGRX").save(raw.with_suffix(".png"))
    raw.unlink()
PY
