"""fx-irqchain round 3: scripts/test/irq_records.py reads `[irq] quarantined mode=poll`
as "line disabled, devices polled" (Linux note_interrupt), never as devices lost.

Run: nice -n 19 python3 -B tests/host/test_irq_records.py
SPDX-License-Identifier: MIT
"""
from pathlib import Path
import importlib.util
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
_spec = importlib.util.spec_from_file_location("irq_records", ROOT / "scripts/test/irq_records.py")
IR = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(IR)

POLLED = """\
[irq] quarantined irq=11 owner=usb-1694 unclaimed=99998 window=100000 mode=poll
[irq] quarantined irq=11 owner=net-1690 unclaimed=99998 window=100000 mode=poll
[irq] quarantined irq=11 owner=ac97 unclaimed=99998 window=100000 mode=poll
"""
MASKED = """\
[irq] member_detached irq=14 owner=ata-1
[irq] quarantined irq=14 owner=ata-1 unclaimed=2 window=2 mode=masked
"""
LEGACY = "[irq] quarantined irq=11 owner=net-601 unclaimed=1000\n"


class IrqRecords(unittest.TestCase):
    def test_poll_is_working_devices(self):
        self.assertEqual(IR.lost_devices(POLLED), [])
        self.assertEqual(IR.polled_devices(POLLED), [(11, "ac97"), (11, "net-1690"), (11, "usb-1694")])
        r = IR.classify(POLLED.splitlines()[0])
        self.assertEqual((r["state"], r["devices_lost"], r["unclaimed"], r["window"]), ("polled", False, 99998, 100000))

    def test_masked_and_legacy_are_lost_devices(self):
        self.assertEqual(IR.lost_devices(MASKED), [(14, "ata-1")])
        self.assertEqual(IR.polled_devices(MASKED), [])
        r = IR.classify(LEGACY.strip())
        self.assertEqual((r["state"], r["devices_lost"], r["window"]), ("legacy_masked", True, None))
        self.assertEqual(IR.lost_devices(LEGACY), [(11, "net-601")])

    def test_detached_member_of_a_polled_line_is_lost_not_polled(self):
        text = POLLED + "[irq] member_detached irq=11 owner=ac97\n"
        self.assertEqual(IR.lost_devices(text), [(11, "ac97")])
        self.assertEqual(IR.polled_devices(text), [(11, "net-1690"), (11, "usb-1694")])

    def test_unrelated_and_unknown_modes_are_not_records(self):
        for line in ("[irq] budget exceeded irq=11 owner=net us=2109", "[usb] irq_lost controller=usb-1 mode=poll",
                     "[irq] quarantined irq=11 owner=x unclaimed=1 window=2 mode=other", ""):
            self.assertIsNone(IR.classify(line), line)

    def test_records_in_a_log_with_a_prefix_and_crlf(self):
        text = "[   12.345] [irq] quarantined irq=9 owner=a unclaimed=99901 window=100000 mode=poll\r\nother\r\n"
        self.assertEqual(IR.polled_devices(text), [(9, "a")])

    def test_kernel_writes_exactly_these_records(self):
        """The reader's patterns are the kernel's format strings and modes."""
        registry = (ROOT / "src/kernel/core/registry.c").read_text()
        self.assertEqual(registry.count('klog("[irq] quarantined irq=%u owner=%s unclaimed=%u window=%u mode=%s"'), 2)
        modes = set(re.findall(r'"(poll|masked)"', registry))
        self.assertEqual(modes, {"poll", "masked"})
        self.assertIn('klog("[irq] member_detached irq=%u owner=%s"', registry)
        header = (ROOT / "src/kernel/include/ciuki/registry.h").read_text()
        self.assertRegex(header, r"IRQ_CHAIN_POLL_MS\s+100u")
        self.assertRegex(header, r"IRQ_CHAIN_WINDOW\s+100000u")
        self.assertEqual(IR.LINUX_WINDOW, 100000)
        self.assertRegex(header, r"IRQ_CHAIN_UNHANDLED\s+99900u")
        self.assertEqual(IR.LINUX_DISABLE_ABOVE, 99900)


if __name__ == "__main__":
    unittest.main()
