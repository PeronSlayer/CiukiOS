"""fx-t31-ui review: every devctl command number in the kernel ABI headers is
distinct. INPUT_POINTER_TRACK was first numbered 0x490a, INPUT_FORCE_CONTROL's
value: grant_input_devctl matched the force-feedback branch first and refused
every pointer publication with -EINVAL. Same command families as the security
census (tests/host/security/policy_census.py DEVCTL).
SPDX-License-Identifier: GPL-2.0-only"""
from collections import defaultdict
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
DEVCTL = re.compile(r'#define ((?:AUDIO|MIXER|NET|COM|DISK|INPUT|LPT|MEDIA|CIUKI_SETUP|DISPLAY_GET)_\w+)\s+'
                    r'(0x(?:4[1-9a-d][0-9a-fA-F]{2}|434f01[0-9a-fA-F]{2}|4c5001[0-9a-fA-F]{2}|5354[0-9a-fA-F]{4}))u\b')


def numbers(root=ROOT):
    seen = defaultdict(set)
    for header in sorted((root / "src/kernel/include/ciuki").glob("*.h")):
        for name, value in DEVCTL.findall(header.read_text(errors="replace")):
            seen[int(value, 16)].add(name)
    return seen


def main():
    seen = numbers()
    clashes = {hex(v): sorted(n) for v, n in seen.items() if len(n) > 1}
    if clashes:
        print(f"abi devctl: FAIL duplicate command numbers {clashes}")
        return 1
    inputs = sum(1 for names in seen.values() for n in names if n.startswith("INPUT_"))
    print(f"abi devctl: PASS {sum(len(n) for n in seen.values())} commands distinct ({inputs} INPUT_*)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
