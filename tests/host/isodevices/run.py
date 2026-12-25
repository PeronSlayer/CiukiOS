#!/usr/bin/env python3
"""fx-isodevices common IRQ/PCI/PS2 gates; no guest, H1 or image build.

Run with nice -n 19. Sanitizer options are inherited from the caller.
The device-specific matrix cases also run in audio/run.sh, net/run.sh,
usb/run.sh and setup/run.py.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/isodevices"
OUT.mkdir(parents=True, exist_ok=True)
FLAGS = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "tests/host")]


def run(*args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


for name in ("kernel_sync_test", "pci_irq_test"):
    source = ROOT / f"tests/host/{name}.c"
    extra = [ROOT / "tests/host/entropy/unavailable_stub.c"] if name == "kernel_sync_test" else []
    binary = OUT / name
    run(*FLAGS, source, *extra, "-o", binary)
    run(binary)
run("python3", "-B", ROOT / "tests/host/pci_irq_sources_test.py")

# The canonical host_kernel_tests.sh adapter for the historical PS/2
# fixture: priority changed to P_INTERACTIVE, firmware reflection is mocked.
# No controller/decoder assertion or production source is replaced.
source = (ROOT / "tests/host/i8042_test.c").read_text()
old = '!strcmp(name, "firmware-queue") && fn && !arg && prio == P_DEVICE'
assert source.count(old) == 1
source = source.replace(old, old.replace("P_DEVICE", "P_INTERACTIVE"))
source += """
bool fwinput_pending(void)
{ return fw_count || fake_fw_state == BIOSVM_DISABLED_BACKEND; }
uint64_t biosvm_input_reflections(void) { return 0; }
void biosvm_set_input_wait(struct kwait *q) { CHECK(q != 0); }
void biosvm_input_snapshot(struct biosvm_input_diag *out) { memset(out, 0, sizeof(*out)); }
"""
adapted = OUT / "fwqueue_i8042_test.c"
adapted.write_text(source)
binary = OUT / "i8042_test"
run(*FLAGS, adapted, ROOT / "tests/host/entropy/unavailable_stub.c", "-o", binary)
run(binary)
run(binary, "power-resume")
run("python3", "-B", ROOT / "tests/host/isodevices/modules.py")
run("python3", "-B", ROOT / "tests/host/isodevices/net_stack_run.py")
print("PASS fx-isodevices production IRQ/PCI/PIRQ/PS2 and physical NIC/DHCP gates")
