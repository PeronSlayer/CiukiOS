"""Private wizard timing contract, shared with the production C engine."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import re

CONTRACT = Path(__file__).resolve().parents[2] / 'apps/desktop/firstboot_limits.def'
STEP_LIMITS_MS = {}
TIMING_MS = {}
for line in CONTRACT.read_text().splitlines():
    if not line.startswith('FB_'):
        continue
    match = re.fullmatch(r'FB_(STEP|TIMING)\(([A-Z_]+), ([0-9]+)\)', line)
    if not match:
        raise ValueError('invalid first-boot timing contract: ' + line)
    kind, name, value = match.groups()
    table = STEP_LIMITS_MS if kind == 'STEP' else TIMING_MS
    name = name.lower()
    if name in table:
        raise ValueError('duplicate first-boot timing: ' + name)
    table[name] = int(value)
if (set(STEP_LIMITS_MS) != {'accel', 'sound', 'network', 'games', 'entropy', 'clock', 'summary'} or
        set(TIMING_MS) != {'tick_ms', 'runner_margin_ms'} or
        STEP_LIMITS_MS['summary'] != 0 or
        any(value <= 0 for name, value in STEP_LIMITS_MS.items() if name != 'summary') or
        any(value <= 0 for value in TIMING_MS.values())):
    raise ValueError('incomplete first-boot timing contract')

# Summary is user controlled. Its zero limit contributes no waiting time.
AUTOMATIC_MS = sum(STEP_LIMITS_MS.values())
SUMMARY_TIMEOUT_SECONDS = (AUTOMATIC_MS + TIMING_MS['runner_margin_ms'] + 999) // 1000
