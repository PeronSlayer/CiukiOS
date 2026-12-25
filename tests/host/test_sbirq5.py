"""fx-sbirq5: one Sound Blaster 16 setting, IRQ 5, across the VM model, the BLASTER
variable CiukiDOS exports, the generated game files and the title plans
(docs/design/sb16-irq5.md). Host-only text and table checks: no build/ links,
QEMU or image."""
import importlib.util
import json
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("unified_dos_sbirq5", ROOT / "scripts/unified_dos.py")
unified = importlib.util.module_from_spec(spec)
sys.modules["unified_dos_sbirq5"] = unified
spec.loader.exec_module(unified)


sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "scripts/test"))


def header_constant(name):
    text = (ROOT / "src/kernel/vm/dosvm_audio_state.h").read_text()
    return int(re.search(r"#define %s (0x[0-9a-fA-F]+|\d+)u" % name, text).group(1), 0)


def blaster():
    """The variable the factory SB16 model asks for: A<base> I<irq> D<dma8> H<dma16> T6."""
    return "A%x I%d D%d H%d T6" % (header_constant("DOSVM_SB_BASE"), header_constant("DOSVM_SB_IRQ"),
                                   header_constant("DOSVM_SB_DMA8"), header_constant("DOSVM_SB_DMA16"))


class SbIrq5Tests(unittest.TestCase):
    def test_model_default_is_the_creative_and_windows_factory_irq(self):
        self.assertEqual(header_constant("DOSVM_SB_IRQ"), 5)
        self.assertEqual(blaster(), "A220 I5 D1 H5 T6")

    def test_blaster_exported_by_the_guest_matches_the_model(self):
        ref = unified.reference_module()
        want = b"SET BLASTER=" + blaster().encode() + b"\r\n"
        self.assertIn(want, ref.AUTO)
        self.assertIn(want, unified.fork_auto(ref))
        self.assertNotIn(b" I7 ", ref.AUTO)
        self.assertNotIn(b" I7 ", unified.fork_auto(ref))

    def test_generated_game_files_use_the_models_irq(self):
        import build_games_disk as games
        for path, data in games.war2_files():
            if path.endswith(".INI"):
                self.assertIn(b"IRQ         5\r\n", data)
                self.assertNotIn(b"IRQ         7", data)
        files = dict((path, data) for path, data in games.duke3d_files())
        cfg = files["/DUKE3D/DUKE3D.CFG"].decode("ascii")
        self.assertIn("BlasterInterrupt = 5\r\n", cfg)
        batch = files["/DUKE3D/DUKE3D.BAT"]
        self.assertIn(b"DUKESB.COM 5\r\n", batch)
        self.assertNotIn(b"DUKESB.COM 7", batch)
        self.assertNotIn(b" I7 ", batch)
        import dos_fixtures
        self.assertIn(b"snd_sbirq 5\r\n", dos_fixtures.DOOM_CONFIG)

    def test_title_plans_and_typed_blaster_lines_follow_the_model(self):
        tracked = json.loads((ROOT / "tests/dos-titles/tracked.json").read_text())
        self.assertEqual({t["audio"]["irq"] for t in tracked["titles"]}, {5})
        want = "SET BLASTER=A220 I5 D1 H5 P330 T6"
        for name in ("tests/dos-titles/install20.json", "tests/suites/acc-t23.json"):
            text = (ROOT / name).read_text()
            self.assertNotIn("SET BLASTER=A220 I7", text, name)
            self.assertIn(want, text, name)
        for path in sorted((ROOT / "tests/dos-titles/calibrate").glob("*.json")):
            text = path.read_text()
            self.assertNotIn("SET BLASTER=A220 I7", text, path.name)
            self.assertIn(want, text, path.name)

    def test_no_vm_device_other_than_the_sb16_raises_irq5(self):
        """The virtual PIC map of docs/design/sb16-irq5.md: a literal IRQ argument of 5 in
        dosvm_irq_raise/dosvm_irq_line/v86_irq_raise would be a second owner of the line."""
        pulse = re.compile(r"\b(?:dosvm_irq_raise|v86_irq_raise|v86_irq_request)\s*\([^,()]*(?:\([^()]*\))?[^,()]*,\s*(\d+)\s*\)")
        level = re.compile(r"\bdosvm_irq_line\s*\(\s*[^,]+,\s*(\d+)\s*,")
        literal = []
        for path in sorted((ROOT / "src/kernel/vm").glob("*.c")):
            for line in path.read_text().splitlines():
                for rx in (pulse, level):
                    literal += [(path.name, int(n)) for n in rx.findall(line)]
        self.assertTrue(literal, "the scan found no raise sites: the pattern is stale")
        self.assertNotIn(5, {irq for _, irq in literal}, literal)
        ne2000 = (ROOT / "src/kernel/vm/dosvm_ne2000.h").read_text()
        self.assertEqual(int(re.search(r"DOSVM_NE2000_IRQ (\d+)u", ne2000).group(1)), 3)
        uart = (ROOT / "src/kernel/vm/dosvm_uart.c").read_text()
        self.assertIn("return slot&1 ? 3 : 4;", uart)
        lpt = (ROOT / "src/kernel/vm/dosvm_lpt.c").read_text()
        self.assertIn("return port==1?0:7;", lpt)


if __name__ == "__main__":
    unittest.main()
