"""fx-reportdest: English/Italian collector frames and the canonical URL."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ReportDestination(unittest.TestCase):
    def test_single_url_updates_documentation(self):
        destination = load("reportdest_config", ROOT / "scripts/report_destination.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="reportdest-links-", dir=parent) as temp:
            root = Path(temp)
            for name in (destination.HEADER, *destination.DOCUMENTS):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text((ROOT / name).read_text())
            header = root / destination.HEADER
            url = destination.report_url(root)
            header.write_text(header.read_text().replace(url, url + "reports/"))
            self.assertEqual(len(destination.check_links(root)), 2)
            self.assertEqual(destination.check_links(root, update=True), [])
            self.assertEqual(destination.check_links(root), [])

    def test_collector_frames_and_help(self):
        base = load("reportdest_accessories", ROOT / "tests/host/desktop/test_accessories.py")
        l10n = load("reportdest_l10n", ROOT / "scripts/l10n.py")
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="reportdest-", dir=parent) as temp:
            folder = Path(temp)
            l10n.compile_all(ROOT, folder / "locale")
            binary = folder / "frames"
            subprocess.run([*base.FLAGS, *base.INCLUDES,
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            str(ROOT / "tests/host/reportdest_frames.c"),
                            str(ROOT / "apps/accessories/help_topics.c"),
                            *(str(ROOT / s) for s in base.TOOLKIT), "-o", str(binary)], check=True)
            env = {k: v for k, v in os.environ.items() if k not in ("LC_ALL", "LC_MESSAGES", "LANG")}
            frames = {}
            for language in ("en", "it"):
                out = folder / language
                out.mkdir()
                subprocess.run([str(binary), str(out)], check=True,
                               env={**env, "LC_ALL": "C" if language == "en" else "it_IT.UTF-8",
                                    "CIUKI_LOCALE_DIR": str(folder / "locale")})
                frames[language] = [p.read_bytes() for p in sorted(out.glob("*.xrgb"))]
                self.assertEqual(len(frames[language]), 2)
                self.assertTrue(all(len(p) == 640 * 480 * 4 for p in frames[language]))
                self.assertNotEqual(*frames[language])
                for p in out.glob("*.xrgb"):
                    base.capture(f"reportdest-{language}-{p.stem}", p.read_bytes(), 640, 480)
            for english, italian in zip(frames["en"], frames["it"]):
                self.assertNotEqual(english, italian)


if __name__ == "__main__":
    unittest.main()
