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
    def test_shared_sources_preserve_catalogue_and_integrity(self):
        g=generator(); config=json.loads((ROOT/'config/cd-components.json').read_text())
        with tempfile.TemporaryDirectory() as temporary:
            work=Path(temporary); sources={}
            # fx-safedisc round 9: the windows row carries its declared user data (WIN.INI).
            for i,p in enumerate((*g.SHARED_BOOT_PATHS, '/System/Win32/w32srv', '/WINDOWS/WIN.INI')):
                source=work/f'payload{i}'; source.write_bytes(b'payload'*(i+1)); sources[p]=source
            g.stage(config,sources,work/'catalogue')
            records=[dict(path=p,size=s.stat().st_size,sha256=g.digest(s)) for p,s in sources.items()]
            original=sources[g.CATALOG].read_bytes()
            shared=g.stage_cd(config,records,sources,work/'iso',shared_boot_paths=g.SHARED_BOOT_PATHS)
            self.assertEqual(set(shared.values()),set(g.SHARED_BOOT_PATHS))
            self.assertEqual((work/'iso/COMPONEN/SETUP.LST').read_bytes(),original)
            for alias,logical in shared.items():
                self.assertEqual((work/'iso'/alias).read_bytes(),b'')
                self.assertGreater(sources[logical].stat().st_size,0)
            ordinary=[p for p in (work/'iso/COMPONEN').glob('*.BIN') if p.stat().st_size]
            self.assertEqual(len(ordinary),2)
            sources[g.SHARED_BOOT_PATHS[0]].write_bytes(b'corrupt')
            with self.assertRaisesRegex(ValueError,'differs from boot payload'):
                g.stage_cd(config,records,sources,work/'bad',shared_boot_paths=g.SHARED_BOOT_PATHS)

    def test_full_bank_cd_only_and_native_projection(self):
        g=generator();config=json.loads((ROOT/'config/cd-components.json').read_text())
        spec=importlib.util.spec_from_file_location('sf_cd_builder',ROOT/'scripts/build_cd.py')
        cd_builder=importlib.util.module_from_spec(spec);spec.loader.exec_module(cd_builder)
        for path in ('/system/SoundFonts/FluidR3_Ciuki.sf2','/system/SoundFonts/soundfonts.json',
                     '/system/licenses/LICENSE-FluidR3.txt','/system/licenses/AUTHORS-FluidR3.txt'):
            self.assertEqual(cd_builder.assign(path,config['components'])['id'],'system')
        self.assertEqual(cd_builder.assign('/system/SoundFonts/FluidR3_GM.sf3',config['components'])['id'],'soundfont')
        with tempfile.TemporaryDirectory() as temporary:
            work=Path(temporary);small=work/'small';small.write_bytes(b'reduced')
            full=work/'full';full.write_bytes(b'full bank')
            sources={'/system/SoundFonts/FluidR3_Ciuki.sf2':small}
            optional={'/system/SoundFonts/FluidR3_GM.sf3':full}
            extra=[dict(path=p,size=s.stat().st_size,sha256=g.digest(s)) for p,s in optional.items()]
            spec=importlib.util.spec_from_file_location('sf_native_payload',ROOT/'scripts/native_layout_payloads.py')
            native=importlib.util.module_from_spec(spec);spec.loader.exec_module(native)
            projection=work/'payload-map.json';projection.write_bytes(native.manifest(sources))
            sources[native.STAGED]=projection
            g.stage(config,sources,work/'catalogue',optional_records=extra)
            self.assertNotIn(next(iter(optional)),sources)
            catalogue=sources[g.CATALOG].read_bytes()
            self.assertIn(b'F\tsoundfont\t',catalogue);self.assertNotIn(b'FluidR3_Ciuki.sf2',catalogue)
            import hashlib
            state=sources['/System/SFC.CMP'].read_bytes()
            self.assertEqual(len(state),2080);self.assertEqual(state[:32],hashlib.sha256(catalogue).digest())
            self.assertEqual(state[32:],bytes([1])+bytes(2047))
            self.assertIn(b'/CiukiOS/System/SoundFonts/FluidR3_GM.sf3',sources[g.NATIVE_CATALOG].read_bytes())
            records=[dict(path=p,size=s.stat().st_size,sha256=g.digest(s)) for p,s in sources.items()]
            with self.assertRaisesRegex(ValueError,'differs'):g.stage_cd(config,records,sources,work/'absent')
            g.stage_cd(config,records,sources,work/'iso',optional_sources=optional)
            self.assertEqual((work/'iso/COMPONEN/SETUP.LST').read_bytes(),catalogue)
            self.assertEqual([p.read_bytes() for p in (work/'iso/COMPONEN').glob('*.BIN')],[b'full bank'])
            full.write_bytes(b'bad')
            with self.assertRaisesRegex(ValueError,'differs'):g.stage_cd(config,records,sources,work/'bad',optional_sources=optional)
            with self.assertRaisesRegex(ValueError,'already installed'):g.with_optional_records(extra,extra)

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
            "/system/SoundFonts/FluidR3_GM.sf3", "/System/Win32/w32srv", "/system/dos/UNIFIED.IMG",
            "/system/dos/FREEDOS.IMG", "/System/firmware/R100_cp.bin", "/WINDOWS/WIN.INI")]
        data, files = g.catalogue(config, records)
        self.assertEqual(len(files), 11)
        self.assertEqual(sum(line.startswith(b"C\t") for line in data.splitlines()), 10)
        self.assertNotIn(b"/Programs/hearts", data)
        self.assertNotIn(b"VMM.ELF", data)
        self.assertNotIn(b"provision.seed", data)
        self.assertNotIn(b"licenses", data)
        self.assertEqual(data, g.catalogue(config, records[::-1])[0])
        self.assertIn(b"C\tsoundfont\t", data)
        self.assertIn(b"FluidR3_GM.sf3", data)
        self.assertNotIn(b"q3a-demo", data)
        self.assertIn(b"D\tdos-reference\tdos", data)
        cyclic = json.loads(json.dumps(config))
        next(r for r in cyclic["optional_components"] if r["id"]=="games-native")["requires"] = ["games-native"]
        with self.assertRaises(ValueError):
            g.catalogue(cyclic, records)
        config["optional_components"].append(config["optional_components"][0])
        with self.assertRaises(ValueError):
            g.catalogue(config, records)

    def test_user_data_records(self):
        """fx-safedisc round 8: WIN.INI is user data (U record), as on Windows 98."""
        g = generator()
        config = json.loads((ROOT / "config/cd-components.json").read_text())
        windows = next(r for r in config["optional_components"] if r["id"] == "windows")
        self.assertEqual(windows["user_data"], ["/WINDOWS/WIN.INI"])
        records = [{"path": p, "size": 4, "sha256": "b" * 64} for p in
                   ("/System/Win32/w32srv", "/WINDOWS/WIN.INI", "/System/Win32/WIN.INI", "/Programs/mines")]
        data, files = g.catalogue(config, records)
        lines = data.decode("ascii").splitlines()
        self.assertEqual(lines[-1], "U\twindows\t/WINDOWS/WIN.INI")
        self.assertEqual(sum(line.startswith("U\t") for line in lines), 1)
        self.assertTrue(all(line.startswith("F\t") for line in lines[-1 - len(files):-1]))
        self.assertIn("\t/WINDOWS/WIN.INI", lines[-2])
        self.assertEqual([r["path"] for _, _, r in files].count("/WINDOWS/WIN.INI"), 1)
        # fx-safedisc round 9 (review N2): a row in the catalogue without its
        # declared user-data payload is refused, never left without a U record.
        with self.assertRaisesRegex(ValueError, "user data has no payload: windows /WINDOWS/WIN.INI"):
            g.catalogue(config, [r for r in records if r["path"] != "/WINDOWS/WIN.INI"])
        with self.assertRaisesRegex(ValueError, "user data has no payload"):
            g.catalogue(config, [r for r in records if r["path"] != "/WINDOWS/WIN.INI"][::-1])
        # A row with no payload at all is not in the catalogue, user data or not.
        self.assertNotIn(b"windows", g.catalogue(config, [r for r in records if r["path"] == "/Programs/mines"])[0])
        for bad in (["/WINDOWS/"], ["/WINDOWS/WIN*"], ["/WINDOWS/SYSTEM.INI"], ["WINDOWS/WIN.INI"],
                    ["/WINDOWS/../WIN.INI"], ["/WINDOWS/WIN.INI", "/windows/win.ini"], "/WINDOWS/WIN.INI", [1]):
            broken = json.loads(json.dumps(config))
            next(r for r in broken["optional_components"] if r["id"] == "windows")["user_data"] = bad
            with self.assertRaises(ValueError, msg=bad):
                g.catalogue(broken, records)
        # A row whose only payload is user data would be an empty row.
        with self.assertRaisesRegex(ValueError, "only user data"):
            g.catalogue(config, [r for r in records if r["path"] == "/WINDOWS/WIN.INI"])
        # The native projection maps the U record with its F record.
        spec = importlib.util.spec_from_file_location("ud_native_payload", ROOT / "scripts/native_layout_payloads.py")
        native = importlib.util.module_from_spec(spec); spec.loader.exec_module(native)
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary); sources = {}
            for i, p in enumerate(("/System/Win32/w32srv", "/WINDOWS/WIN.INI")):
                source = work / f"payload{i}"; source.write_bytes(b"test"); sources[p] = source
            projection = work / "payload-map.json"; projection.write_bytes(native.manifest(sources))
            sources[native.STAGED] = projection
            g.stage(config, sources, work / "catalogue")
            projected = sources[g.NATIVE_CATALOG].read_bytes().decode("ascii").splitlines()
            target = projected[-2].split("\t")[5]
            self.assertNotEqual(target, "/WINDOWS/WIN.INI")
            self.assertEqual(projected[-1], "U\twindows\t" + target)
            mangled = sources[g.CATALOG].read_bytes().replace(b"U\twindows\t/WINDOWS/WIN.INI", b"U\twindows\t/WINDOWS/X.INI")
            with self.assertRaisesRegex(ValueError, "user-data"):
                g.native_catalogue(mangled, projection.read_bytes())

    def test_component_lifecycle(self):
        parent = ROOT / "build/host/fx-cp-setup"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temporary:
            work = Path(temporary)
            installed, cd = work / "installed", work / "cd"
            sources = {}
            for p in ("/Programs/mines", "/Programs/hearts", "/Programs/calc", "/Programs/netsurf",
                      "/Programs/recorder", "/System/sdk/include/stdio.h", "/Programs/control",
                      "/system/SoundFonts/FluidR3_GM.sf3", "/system/SoundFonts/FluidR3_Ciuki.sf2", "/System/Win32/w32srv", "/system/dos/UNIFIED.IMG",
                      "/system/dos/FREEDOS.IMG", "/System/firmware/R100_cp.bin", "/WINDOWS/WIN.INI"):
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
            self.assertTrue(sources["/system/SoundFonts/FluidR3_GM.sf3"].is_file())
            catalogue = (cd / "COMPONEN/SETUP.LST").read_bytes()
            self.assertIn(b"C\tsoundfont\t", catalogue)
            self.assertIn(b"FluidR3_GM.sf3", catalogue)
            self.assertEqual(len(list((cd / "COMPONEN").glob("*.BIN"))), 12)
            self.assertTrue(catalogue.endswith(b"\tF0000011.BIN\t4\t" + g.digest(sources["/WINDOWS/WIN.INI"]).encode() +
                                               b"\t/WINDOWS/WIN.INI\nU\twindows\t/WINDOWS/WIN.INI\n"))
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
            run = subprocess.run([binary, installed, cd], check=True, env=dict(os.environ, TMPDIR=temporary),
                                 stdout=subprocess.PIPE, text=True)
            self.assertIn("PASS fx-safedisc round 8 user data: WIN.INI installed when absent, never verified, never removed, "
                          "outside the row's state; U records validated", run.stdout)


if __name__ == "__main__":
    unittest.main()
