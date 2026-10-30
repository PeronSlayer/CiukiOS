"""fx-layouts: source-table oracle and independent settings round trips."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


def vectors():
    data = json.loads((HERE / "layout_sources.json").read_text())
    lines = ["static const struct layout_character {unsigned layout, scan, mods, cp, dead;} source_chars[]={"]
    for layout, record in enumerate(data["layouts"], 2):
        assert sorted(row["mod"] for row in record["rows"]) == list(range(8))
        for row in record["rows"]:
            for scan in range(0x74):
                cp, dead = row["keys"].get(str(scan), [0, 0])
                lines.append(f"{{{layout},{scan},{row['mod']},{cp},{dead}}},")
    lines += ["};", "static const struct layout_pair {unsigned layout, accent, base, result;} source_pairs[]={"]
    for layout, record in enumerate(data["layouts"], 2):
        for accent, base, result in record["compose"]:
            lines.append(f"{{{layout},{accent},{base},{result}}},")
    lines += ["};"]
    lines += ["static const struct layout_identity {unsigned layout, klid, hkl;const char *code;} source_layouts[]={"]
    for layout, record in enumerate(data["layouts"], 2):
        lines.append(f"{{{layout},{record['klid']}u,{record['hkl']}u,{json.dumps(record['code'])}}},")
    lines += ["};"]
    return "\n".join(lines)


class LayoutTests(unittest.TestCase):
    def test_source_tables_and_persistence(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="layouts-", dir=parent) as tmp:
            out = Path(tmp)
            (out / "layout_vectors.h").write_text(vectors())
            sources = ["tests/host/desktop/layouts_test.c", "apps/desktop/keymap.c",
                       "apps/libdeskui/keymap.c", "apps/desktop/settings.c",
                       "apps/desktop/settings_io.c", "apps/desktop/theme.c"]
            binary = out / "layouts"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L",
                            "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I" + str(out), "-I" + str(ROOT / "src/kernel/include"),
                            *[str(ROOT / s) for s in sources], "-pthread", "-o", str(binary)], check=True)
            subprocess.run([str(binary), str(out)], check=True)
        subprocess.run(["python3", str(HERE / "generate_layout_tables.py"), "--check"], check=True)


if __name__ == "__main__":
    unittest.main()
