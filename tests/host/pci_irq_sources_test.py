#!/usr/bin/env python3
"""fx-pirq round 3 (N4): where the kernel re-applies PCI interrupt steering
after a firmware resume. No host test builds src/kernel/acpi/platform.c, so
the order of its resume path is checked in the source:

- ACPI (acpi_sleep, the S3/S4BIOS path): pci_irq_resume() after the sleep
  call and pic_pit_resume(), before power_devices_resume(). The firmware's
  resume code left the PIRQ router with its own values; a device that
  resumes first would enable its interrupt on an unrouted link.
- APM (platform_resume): pci_irq_resume() after pic_pit_resume(), only on
  the resume events that restore the timers, before the worker that
  restores the devices is woken.

tests/host/power_platform_test.c counts the APM calls at run time; this
test fixes their place."""
from pathlib import Path
import re
import sys

ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]


def code(path):
    """The file without comments and string literals."""
    text = (ROOT / path).read_text()
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', text)


def body(text, signature):
    """The brace-balanced body of the one function whose definition matches."""
    found = list(re.finditer(signature + r"\s*\{", text))
    assert len(found) == 1, (signature, len(found))
    start = found[0].end()
    depth = 1
    for at in range(start, len(text)):
        depth += {"{": 1, "}": -1}.get(text[at], 0)
        if not depth:
            return text[start:at]
    raise AssertionError(signature)


def once(text, call):
    """The offset of a call that must appear exactly once."""
    found = [m.start() for m in re.finditer(r"\b" + re.escape(call) + r"\s*\(", text)]
    assert len(found) == 1, (call, len(found))
    return found[0]


checks = 0

acpi = code("src/kernel/acpi/platform.c")
assert len(re.findall(r"\bpci_irq_resume\s*\(", acpi)) == 1
sleep = body(acpi, r"static\s+int\s+acpi_sleep\s*\(\s*bool\s+hibernate\s*\)")
entered = max(once(sleep, "acpi_power_hibernate_owned"), once(sleep, "acpi_power_standby_owned"))
pic = once(sleep, "pic_pit_resume")
steering = once(sleep, "pci_irq_resume")
devices = once(sleep, "power_devices_resume")
assert entered < pic < steering < devices, (entered, pic, steering, devices)
checks += 3
# Input and display resume after the devices, so after steering too (their
# earlier calls are the rollbacks of a suspend that failed before the sleep).
late_input = max(m.start() for m in re.finditer(r"\binput_power_resume\s*\(", sleep))
late_video = max(m.start() for m in re.finditer(r"\bdisplay_power_resume\s*\(", sleep))
assert steering < late_input and steering < late_video
checks += 2
# The call is unconditional: at the function's own brace depth, not inside
# an if, a loop or an error branch.
prefix = sleep[:steering]
assert prefix.count("{") == prefix.count("}"), "pci_irq_resume() is inside a nested block of acpi_sleep"
statement = prefix[max(prefix.rfind(";"), prefix.rfind("}")) + 1:]
assert not statement.strip(), ("pci_irq_resume() is not a statement of its own", statement)
checks += 2

apm = code("src/kernel/core/power_platform.c")
assert len(re.findall(r"\bpci_irq_resume\s*\(", apm)) == 1
resume = body(apm, r"static\s+int\s+platform_resume\s*\([^)]*\)")
pic = once(resume, "pic_pit_resume")
steering = once(resume, "pci_irq_resume")
wake = once(resume, "kwait_wake_all")
assert pic < steering < wake, (pic, steering, wake)
checks += 2
# Both calls belong to the one `if(timers)` statement: the events that
# restore the PIC (3, 4, 11), not the time-update notification.
guard = re.search(r"if\s*\(\s*timers\s*\)\s*\{([^{}]*)\}", resume)
assert guard and re.search(r"\bpic_pit_resume\s*\(\s*\)\s*;\s*pci_irq_resume\s*\(\s*\)\s*;", guard.group(1)), "if(timers)"
assert re.search(r"bool\s+timers\s*=\s*event\s*==\s*3\s*\|\|\s*event\s*==\s*4\s*\|\|\s*event\s*==\s*11\s*;", resume)
checks += 2

# The declaration both callers compile against, and the one definition.
header = code("src/kernel/include/ciuki/registry.h")
assert re.search(r"\bvoid\s+pci_irq_resume\s*\(\s*void\s*\)\s*;", header)
source = code("src/kernel/core/pci_irq.c")
assert len(re.findall(r"^void\s+pci_irq_resume\s*\(\s*void\s*\)\s*$", source, flags=re.M)) == 1
checks += 2

print(f"fx-pirq resume call sites: {checks} checks PASS")
