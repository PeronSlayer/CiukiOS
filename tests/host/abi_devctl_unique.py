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
DEVCTL = re.compile(r'#define ((?:AUDIO|MIXER|NET|COM|DISK|INPUT|LPT|MEDIA|CIUKI_SETUP|DISPLAY_GET|SESSION|CIUKI_DIR)_\w+)\s+'
                    r'(0x(?:4[1-9a-d][0-9a-fA-F]{2}|5301|434f01[0-9a-fA-F]{2}|4c5001[0-9a-fA-F]{2}|5354[0-9a-fA-F]{4}))u\b')


def numbers(root=ROOT):
    seen = defaultdict(set)
    for header in sorted((root / "src/kernel/include/ciuki").glob("*.h")):
        for name, value in DEVCTL.findall(header.read_text(errors="replace")):
            seen[int(value, 16)].add(name)
    return seen


def undispatched(root=ROOT):
    """fx-hlmenu: INPUT_* commands grant_input_devctl handles that the
    devctl system call never routes to it. INPUT_LEASE_ROUTE (fx-dinputdirect)
    had a handler in grants.c but no entry in syscalls_file.c's dispatch list:
    every arm returned -ENOTTY and the desktop disabled the route."""
    grants = (root / "src/kernel/proc/grants.c").read_text(errors="replace")
    start = grants.index("int grant_input_devctl(")
    end = grants.index("\n}\n", start)
    handled = set(re.findall(r'command\s*==\s*(INPUT_\w+)', grants[start:end]))
    dispatch = (root / "src/kernel/proc/syscalls_file.c").read_text(errors="replace")
    call = dispatch.index("grant_input_devctl(p,")
    block = dispatch[dispatch.rindex("if (", 0, dispatch.rindex("INPUT_POINTER_GET", 0, call)):call]
    routed = set(re.findall(r'tf->ecx\s*==\s*(INPUT_\w+)', block))
    return sorted(handled - routed), sorted(handled)


def main():
    missing, handled = undispatched()
    if missing or not handled:
        print(f"abi devctl: FAIL grant_input_devctl commands not dispatched by the devctl system call: {missing}")
        return 1
    seen = numbers()
    clashes = {hex(v): sorted(n) for v, n in seen.items() if len(n) > 1}
    if clashes:
        print(f"abi devctl: FAIL duplicate command numbers {clashes}")
        return 1
    inputs = sum(1 for names in seen.values() for n in names if n.startswith("INPUT_"))
    print(f"abi devctl: PASS {sum(len(n) for n in seen.values())} commands distinct ({inputs} INPUT_*), "
          f"all {len(handled)} grant_input_devctl commands dispatched")
    return 0


if __name__ == "__main__":
    sys.exit(main())
