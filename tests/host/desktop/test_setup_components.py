"""fx-cp-setup manifest/model tests; no canonical image or legacy floppy build."""
# SPDX-License-Identifier: MIT
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


def generator():
    spec = importlib.util.spec_from_file_location("setup_components", ROOT / "scripts/setup_components.py")
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


class SetupComponentsTests(unittest.TestCase):
    def test_native_placement_keeps_optional_catalogue_logical(self):
        spec=importlib.util.spec_from_file_location('setup_cd',ROOT/'scripts/build_cd.py')
        cd=importlib.util.module_from_spec(spec);spec.loader.exec_module(cd)
        g=generator(); config=json.loads((ROOT/'config/cd-components.json').read_text())
        with tempfile.TemporaryDirectory() as temporary:
            work=Path(temporary); files={}
            for p in ('/Programs/calc','/WINDOWS/COMMAND/scp','/system/VMM.ELF'):
                source=work/p.rsplit('/',1)[1];source.write_bytes(b'\x7fELF fixture');files[p]=source
            g.stage(config,files,work/'catalogue')
            data=files[g.CATALOG].read_bytes()
            records=[dict(path=p,size=s.stat().st_size,sha256=g.digest(s)) for p,s in files.items()]
            _,placed=cd.native_boot_payloads(files,[],work,1792590978)
            self.assertEqual(placed['/Programs/calc'],'/CiukiOS/System/Applications/calc')
            self.assertEqual(placed['/WINDOWS/COMMAND/scp'],'/CiukiOS/System/Commands/scp')
            self.assertEqual(placed[g.CATALOG],'/CiukiOS/System/SETUP.LST')
            self.assertEqual(files[g.CATALOG].read_bytes(),data)
            self.assertIn(b'/Programs/calc',data)
            self.assertNotIn(b'/CiukiOS/',data)
            g.stage_cd(config,records,files,work/'iso')
            self.assertEqual((work/'iso/COMPONEN/SETUP.LST').read_bytes(),data)

    def test_catalogue_uses_only_manifest_payloads(self):
        g = generator()
        config = json.loads((ROOT / "config/cd-components.json").read_text())
        records = [{"path": p, "size": 1024, "sha256": "a" * 64} for p in (
            "/Programs/mines", "/Programs/calc", "/Programs/netsurf", "/Programs/recorder",
            "/System/sdk/include/stdio.h", "/Programs/control", "/system/VMM.ELF",
            "/System/Security/provision.seed", "/system/licenses/example.txt",
            "/system/SoundFonts/FluidR3_GM.sf2", "/System/Win32/w32srv", "/system/dos/UNIFIED.IMG",
            "/system/dos/FREEDOS.IMG", "/System/firmware/R100_cp.bin", "/Programs/Installers/Quake III Arena Demo/Q3ADemo.exe")]
        data, files = g.catalogue(config, records)
        self.assertEqual(len(files), 10)
        self.assertEqual(sum(line.startswith(b"C\t") for line in data.splitlines()), 10)
        self.assertNotIn(b"/Programs/hearts", data)
        self.assertNotIn(b"VMM.ELF", data)
        self.assertNotIn(b"provision.seed", data)
        self.assertNotIn(b"licenses", data)
        self.assertEqual(data, g.catalogue(config, records[::-1])[0])
        self.assertNotIn(b"soundfont", data)
        self.assertNotIn(b"FluidR3_GM.sf2", data)
        self.assertIn(b"D\tq3a-demo\twindows", data)
        self.assertIn(b"D\tdos-reference\tdos", data)
        cyclic = json.loads(json.dumps(config))
        cyclic["optional_components"][0]["requires"] = ["games-native"]
        with self.assertRaises(ValueError):
            g.catalogue(cyclic, records)
        config["optional_components"].append(config["optional_components"][0])
        with self.assertRaises(ValueError):
            g.catalogue(config, records)

    def test_component_lifecycle(self):
        parent = ROOT / "build/host/fx-cp-setup"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temporary:
            work = Path(temporary)
            installed, cd = work / "installed", work / "cd"
            sources = {}
            for p in ("/Programs/mines", "/Programs/hearts", "/Programs/calc", "/Programs/netsurf",
                      "/Programs/recorder", "/System/sdk/include/stdio.h", "/Programs/control",
                      "/system/SoundFonts/FluidR3_GM.sf2", "/System/Win32/w32srv", "/system/dos/UNIFIED.IMG",
                      "/system/dos/FREEDOS.IMG", "/System/firmware/R100_cp.bin", "/Programs/Installers/Quake III Arena Demo/Q3ADemo.exe"):
                dest = installed / p[1:]
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(b"test")
                sources[p] = dest
            (installed / "Windows/Start Menu/Programs").mkdir(parents=True)
            g = generator()
            config = json.loads((ROOT / "config/cd-components.json").read_text())
            g.stage(config, sources, installed / "system")
            records = [{"path": p, "size": s.stat().st_size, "sha256": g.digest(s)} for p, s in sources.items()]
            g.stage_cd(config, records, sources, cd)
            self.assertTrue(sources["/system/SoundFonts/FluidR3_GM.sf2"].is_file())
            catalogue = (cd / "COMPONEN/SETUP.LST").read_bytes()
            self.assertNotIn(b"soundfont", catalogue)
            self.assertNotIn(b"FluidR3_GM.sf2", catalogue)
            self.assertEqual(len(list((cd / "COMPONEN").glob("*.BIN"))), 11)
            # The build uses staging hard links; a physical ISO is independent
            # from the installed disk. Break fixture links before corruption tests.
            for file in (cd / "COMPONEN").glob("*.BIN"):
                data = file.read_bytes()
                file.unlink()
                file.write_bytes(data)
            binary = work / "components"
            subprocess.run(["clang", "-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-include", str(ROOT / "tests/host/desktop/replay_base.h"), "-I", str(ROOT / "src/kernel/include"),
                            *(str(ROOT / p) for p in ("tests/host/desktop/components_test.c", "apps/control/components.c",
                                                      "apps/control/programs.c", "apps/desktop/protocol.c", "src/kernel/lib/sha256.c")),
                            "-o", str(binary)], check=True)
            subprocess.run([binary, installed, cd], check=True, env=dict(os.environ, TMPDIR=temporary))


if __name__ == "__main__":
    unittest.main()
