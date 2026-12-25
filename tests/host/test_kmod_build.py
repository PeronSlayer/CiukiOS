"""fx-kmod KM2, KM6, KM7, KM14-KM16: the module link and checks, the manifest and
its `.kmod_manifest` section, the image and update steps (scripts/kmod_build.py,
build_kernel.py, build_image.py, make_update.py, symbol_map.py, linker.ld).

Modules are real i686 objects compiled with the kernel flags and linked by the
real tools; the loader's own code (src/kernel/core/kmod_elf.c, kmod_manifest.c)
is compiled hosted and must accept what the build produces (the agreement
test). Build artefacts stay under build/host/kmod/build/tests/.

Run: python3 -B tests/host/test_kmod_build.py   (scripts/test/host_kmod_tests.sh does, under the lock)
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import importlib.util
import json
import re
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch as mock_patch

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "scripts"))
import kmod_build as B  # noqa: E402

OUT = ROOT / "build/host/kmod/build/tests/build"
BK = runpy.run_path(str(ROOT / "scripts/build_kernel.py"))
CFLAGS = BK["CFLAGS"]
SRC = ROOT / "src/kernel"
EV, LV = 0x11111111, 0x22222222


def load(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def sh(*cmd, **kw):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if r.returncode:
        raise AssertionError(f"{' '.join(map(str, cmd[:4]))}: {r.stderr[-2000:]}")
    return r


def cc(source: str, name: str, extra=()) -> Path:
    d = OUT / "src"
    d.mkdir(parents=True, exist_ok=True)
    c, o = d / f"{name}.c", d / f"{name}.o"
    c.write_text(source)
    sh("clang", *CFLAGS, "-I", SRC / "include", *extra, "-c", c, "-o", o)
    return o


MODULE_C = r'''
#include <ciuki/kmod.h>
extern int imported_one(int);
extern int imported_two(int);
%(extra)s
static const struct ckm_provider provs[1] = { { CKM_DISPLAY, 0, 0 } };
CKM_PROVIDER(a, .index = 0, .class_id = CKM_DISPLAY, .id = "fixture", .name = "Fixture adapter");
CKM_PCI_IDS(a, CKM_PCI_ID(0, 0x1234, 0x0001, 3, 255), CKM_PCI_ID(0, 0x1234, 0x0002, 3, 255));
CKM_MODULE = { CKM_MAGIC, sizeof(struct ckm_module_info), CKM_CONTRACT, 0x%(ev)08x, 0x%(lv)08x,
               "%(name)s", 0, 0, 1, provs };
static int private_state = 7;
int fixture_call(int x) { return imported_one(x) + private_state; }
%(tail)s
'''


def exports_table(*names, retains=None):
    ex = {n: {"version": 0x1000 + i, "kind": "code", "target": n, "retains": (retains or {}).get(n)}
          for i, n in enumerate(names)}
    ex[""] = {"kmod_exports_version": EV, "kmod_layout_version": LV}
    return ex


def module_object(name="FIXTURE.CKM", extra="", tail="", ev=EV, lv=LV, tag="m"):
    return cc(MODULE_C % {"extra": extra, "tail": tail, "name": name, "ev": ev, "lv": lv}, f"{tag}_{name.split('.')[0]}")


def link(name="FIXTURE.CKM", cls="display", objs=None, exports=None, where="plain", **kw):
    objs = objs or [module_object(name)]
    exports = exports or exports_table("imported_one", "__stack_chk_guard")
    out = OUT / where
    shutil.rmtree(out, ignore_errors=True)
    return B.link_module(name, cls, objs, out, exports, EV, LV, audit=BK["audit_disassembly"], **kw)


def patch(data: bytes, section: str | None = None, **fields) -> bytes:
    """Overwrite header fields of the named section (type, flags, align, info, link...)."""
    elf = B.Elf(data)
    s = next(x for x in elf.sections if x.name == section)
    layout = {"type": 4, "flags": 8, "addr": 12, "offset": 16, "size": 20, "link": 24, "info": 28, "align": 32}
    out = bytearray(data)
    for k, v in fields.items():
        struct.pack_into("<I", out, elf.shoff + s.idx * 40 + layout[k], v)
    return bytes(out)


class ModuleLink(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mb = link(where="valid")
        cls.data = cls.mb.path.read_bytes()
        cls.elf = B.Elf(cls.data)

    def test_products_and_identity(self):
        self.assertEqual((self.mb.path.name, self.mb.dbg.name), ("FIXTURE.CKM", "FIXTURE.dbg"))
        self.assertEqual(self.mb.sha256, hashlib.sha256(self.data).digest())
        self.assertEqual(self.mb.size, len(self.data))
        self.assertEqual(self.mb.imports, ["imported_one"])      # unused exports are not imports

    def test_only_ckm_module_is_global(self):
        names = [y.name for y in self.elf.symbols[1:] if y.bind != B.STB_LOCAL and y.shndx != B.SHN_UNDEF]
        self.assertEqual(names, ["ckm_module"])
        self.assertIn("fixture_call", {y.name for y in B.Elf(self.mb.dbg.read_bytes()).symbols})   # the dbg keeps names
        self.assertIn("fixture_call", self.mb.globals_before)

    def test_sections_are_the_km2_set(self):
        names = {s.name for s in self.elf.sections}
        self.assertTrue({".text", ".ckm.info", ".ckm.meta", ".ckm.versions", ".symtab", ".strtab"} <= names)
        for bad in (".comment", ".llvm_addrsig", ".modinfo", ".note.GNU-stack"):
            self.assertNotIn(bad, names)
        self.assertFalse([n for n in names if n.startswith((".debug", ".rel.debug"))])
        meta = self.elf.find(".ckm.meta")[0]
        ver = self.elf.find(".ckm.versions")[0]
        self.assertEqual((meta.flags, ver.flags), (0, 0))           # non-allocated
        self.assertEqual(ver.size, 64)
        dbg = {s.name for s in B.Elf(self.mb.dbg.read_bytes()).sections}
        self.assertIn(".debug_info", dbg)

    def test_versions_follow_the_export_table(self):
        blob = self.elf.content(self.elf.find(".ckm.versions")[0])
        rows = {blob[o + 4:o + 64].split(b"\0")[0].decode(): struct.unpack_from("<I", blob, o)[0] for o in range(0, len(blob), 64)}
        ex = exports_table("imported_one", "__stack_chk_guard")
        self.assertEqual(rows, {"imported_one": ex["imported_one"]["version"]})

    def test_reproducible_bytes_in_another_directory(self):
        again = link(where="valid2")
        self.assertEqual(again.sha256, self.mb.sha256)
        self.assertEqual(again.path.read_bytes(), self.data)

    def test_layout_matches_the_loader_rules(self):
        lay = B.module_layout(self.elf)
        self.assertEqual((lay["ro_pages"], lay["rw_pages"]), (self.mb.ro_pages, self.mb.rw_pages))
        self.assertGreater(lay["text_bytes"], 0)
        self.assertLessEqual(lay["text_bytes"], lay["ro_bytes"])
        self.assertEqual(B.Elf(self.mb.dbg.read_bytes()).sections[0].type, 0)
        self.assertEqual(B.module_symbols(self.mb.dbg)["ro_bytes"], lay["ro_bytes"])

    # -- refusals ---------------------------------------------------------
    def test_unexported_imports_are_all_reported(self):
        with self.assertRaises(B.ModuleError) as c:
            link(exports=exports_table("__stack_chk_guard"), where="missing")
        self.assertIn("imported_one", str(c.exception))

    def test_a_nic_module_naming_another_ports_symbol_fails(self):
        obj = module_object("R8169.CKM", extra="extern int nlc_sis900_port;", tail="int peek(void) { return nlc_sis900_port; }",
                            tag="nic")
        with self.assertRaises(B.ModuleError) as c:
            link("R8169.CKM", "display", [obj], where="nic")
        self.assertIn("nlc_sis900_port", str(c.exception))

    def test_full_names_at_and_beyond_the_fixed_boundary(self):
        names = ["x" * n for n in (59, 60, 61, 200)]
        obj = module_object("LONG.CKM", extra="\n".join(f"extern int {n};" for n in names),
                            tail="int peek(void) { return " + " + ".join(names) + "; }", tag="long")
        ex = exports_table("imported_one", *names)
        mb = link("LONG.CKM", "display", [obj], ex, where="long")
        elf = B.Elf(mb.path.read_bytes())
        fixed = elf.content(elf.find(".ckm.versions")[0])
        self.assertEqual(fixed, b"".join(struct.pack("<I60s", ex[n]["version"], n.encode())
                                        for n in ("imported_one", names[0])))
        ext = elf.find(".ckm.versions_ext")[0]
        self.assertEqual((ext.type, ext.flags), (B.SHT_PROGBITS, 0))
        self.assertEqual(elf.content(ext), b"".join(struct.pack("<I", ex[n]["version"]) + n.encode() + b"\0"
                                                   for n in names[1:]))
        self.assertEqual(B.module_versions(elf), {n: ex[n]["version"] for n in ("imported_one", *names)})
        again = link("LONG.CKM", "display", [obj], ex, where="long_again")
        self.assertEqual(again.sha256, mb.sha256)
        with self.assertRaises(B.ModuleError) as c:
            link("LONG.CKM", "display", [obj], exports_table("imported_one", *names[:-1]), where="long_missing")
        self.assertIn(names[-1], str(c.exception))

    def test_extended_section_validation(self):
        name = "x" * 61
        obj = module_object("EXT.CKM", extra=f"extern int {name};", tail=f"int peek(void) {{ return {name}; }}", tag="ext")
        mb = link("EXT.CKM", "display", [obj], exports_table("imported_one", name), where="ext")
        data = mb.path.read_bytes()
        ext = B.Elf(data).find(".ckm.versions_ext")[0]
        for fields in ({"flags": B.SHF_ALLOC}, {"type": B.SHT_NOBITS}, {"size": 3}, {"size": 65}):
            with self.subTest(fields=fields), self.assertRaises(B.ModuleError):
                B.module_layout(B.Elf(patch(data, ext.name, **fields)))
        good = struct.pack("<I", 123) + b"x" * 60 + b"\0"
        bad_records = (good[:-1], good + b"\x01", struct.pack("<I", 123) + b"x" * 59 + b"\0",
                       good + good, good + good.replace(b"x", b"w"))
        for blob in bad_records:
            with self.subTest(blob=blob), self.assertRaises(B.ModuleError):
                B.extended_versions(blob)
        self.assertEqual(B.extended_versions(good), {"x" * 60: 123})

    def test_a_stale_descriptor_version_is_refused(self):
        obj = module_object(ev=0xDEAD0001, tag="stale")
        with self.assertRaises(B.ModuleError) as c:
            link(objs=[obj], where="stale")
        self.assertIn("stale kmod_versions.h", str(c.exception))

    def test_provider_class_and_meta_follow_the_loader(self):
        """fx-kmod K2: loader step 11 needs ckm_provider .class == the module's
        class and .meta == the record's index; the link refuses either."""
        for bad, what in (("{ CKM_DISPLAY, 1, 0 }", "meta 1"), ("{ CKM_AUDIO, 0, 0 }", f"class {B.CKM_CLASS['audio']}")):
            src = MODULE_C.replace("{ CKM_DISPLAY, 0, 0 }", bad) % {"extra": "", "tail": "", "name": "FIXTURE.CKM",
                                                                 "ev": EV, "lv": LV}
            obj = cc(src, "provmeta_" + what.split()[0])
            with self.assertRaises(B.ModuleError) as c:
                link(objs=[obj], where="provmeta")
            self.assertIn(what, str(c.exception))

    def test_descriptor_name_must_equal_the_file_name(self):
        with self.assertRaises(B.ModuleError):
            link("OTHER.CKM", objs=[module_object("FIXTURE.CKM", tag="name")], where="name")

    def test_unpaired_retains_import_fails_and_paired_passes(self):
        ex = exports_table("imported_one", "__stack_chk_guard", "reg_add", "reg_del",
                           retains={"reg_add": ("reg", "reg_del")})
        extra = "extern int reg_add(int);\nextern int reg_del(int);"
        unpaired = module_object("RETAIN.CKM", extra=extra, tail="int a(void) { return reg_add(1); }", tag="unp")
        with self.assertRaises(B.ModuleError) as c:
            link("RETAIN.CKM", objs=[unpaired], exports=ex, where="retain")
        self.assertIn("reg_del", str(c.exception))
        paired = module_object("PAIRED.CKM", extra=extra, tail="int a(void) { return reg_add(1) + reg_del(1); }", tag="pair")
        link("PAIRED.CKM", objs=[paired], exports=ex, where="paired")
        none = {**ex, "reg_add": {**ex["reg_add"], "retains": ("reg", "none")}}
        link("RETAIN.CKM", objs=[unpaired], exports=none, where="none")

    def test_fpu_instructions_fail_the_audit(self):
        obj = module_object("FPU.CKM", tail='void f(void) { __asm__ volatile("fldz; fstp %st(0)"); }', tag="fpu")
        with self.assertRaises(B.ModuleError) as c:
            link("FPU.CKM", objs=[obj], where="fpu")
        self.assertIn("FPU/SIMD", str(c.exception))

    def test_extra_globals_are_localized_but_the_check_rejects_them_unlocalized(self):
        obj = module_object("GLOB.CKM", tail="int leaked_global = 3;", tag="glob")
        mb = link("GLOB.CKM", objs=[obj], where="glob")
        self.assertIn("leaked_global", mb.globals_before)
        rel = OUT / "glob_rel.o"
        sh("ld.lld", "-m", "elf_i386", "-r", "-o", rel, obj)
        elf = B.Elf(rel.read_bytes())
        # the unlocalized object is not a module: .ckm.meta is still allocated and a second global exists
        with self.assertRaises(B.ModuleError):
            B.check_symbols(elf, {"kinds": {s.idx: "info" if s.name == ".ckm.info" else "x" for s in elf.sections}})

    def test_common_symbols_are_refused(self):
        y = next(x for x in self.elf.symbols if x.name == "imported_one")
        data = bytearray(self.data)
        struct.pack_into("<H", data, self.elf.symtab.offset + y.idx * 16 + 14, B.SHN_COMMON)
        elf = B.Elf(bytes(data))
        with self.assertRaises(B.ModuleError):
            B.check_symbols(elf, B.module_layout(self.elf))

    def test_a_missing_meta_section_or_bad_records_stop_the_link(self):
        plain = cc('#include <ciuki/kmod.h>\nint nothing(int x) { return x; }\n', "nometa")
        with self.assertRaises(B.ModuleError):
            link(objs=[plain], where="nometa")


class SectionRules(unittest.TestCase):
    """KM2: the whitelist (also enforced by the loader), on mutated copies of a good module."""

    @classmethod
    def setUpClass(cls):
        cls.mb = link(where="rules")
        cls.data = cls.mb.path.read_bytes()

    def refused(self, data: bytes, text: str):
        with self.assertRaises(B.ModuleError) as c:
            B.module_layout(B.Elf(data))
        self.assertIn(text, str(c.exception))

    def test_valid(self):
        B.module_layout(B.Elf(self.data))

    def test_write_and_execute(self):
        self.refused(patch(self.data, ".text", flags=B.SHF_ALLOC | B.SHF_EXEC | B.SHF_WRITE), "write+execute")

    def test_rela_group_and_tls(self):
        self.refused(patch(self.data, ".rel.text", type=B.SHT_RELA), "SHT_RELA")
        self.refused(patch(self.data, ".ckm.meta", type=B.SHT_GROUP), "SHT_GROUP")
        self.refused(patch(self.data, ".rodata", flags=B.SHF_ALLOC | B.SHF_TLS), "TLS")

    def test_alignment_above_a_page(self):
        self.refused(patch(self.data, ".text", align=8192), "alignment")
        self.refused(patch(self.data, ".text", align=24), "alignment")

    def test_unknown_names_and_forbidden_sections(self):
        for name in (".init_array", ".fini_array", ".ctors", ".dtors", ".preinit_array", ".eh_frame", ".f1probes",
                     ".f6probes", ".modinfo", ".comment", ".note.GNU-stack", ".debug_info", ".llvm_addrsig", ".tdata"):
            extra = OUT / "extra.bin"
            extra.write_bytes(b"\0" * 8)
            out = OUT / "extra.o"
            sh("llvm-objcopy", f"--add-section={name}={extra}", self.mb.path, out)
            self.refused(out.read_bytes(), name)

    def test_flag_mismatches(self):
        self.refused(patch(self.data, ".ckm.info", flags=B.SHF_ALLOC | B.SHF_WRITE), "not allowed")
        self.refused(patch(self.data, ".ckm.info", flags=B.SHF_ALLOC | B.SHF_EXEC), "not allowed")
        self.refused(patch(self.data, ".ckm.meta", flags=B.SHF_ALLOC), "not allowed")      # meta must be non-allocated

    def test_relocation_types(self):
        elf = B.Elf(self.data)
        rel = elf.find(".rel.text")[0]
        for typ, ok in ((3, False), (4, True), (10, False), (0, True), (1, True), (2, True)):
            data = bytearray(self.data)
            off, info = struct.unpack_from("<II", data, rel.offset)
            struct.pack_into("<I", data, rel.offset + 4, (info & ~0xFF) | typ)
            e = B.Elf(bytes(data))
            lay = B.module_layout(e)
            if ok:
                B.check_relocations(e, lay)
            else:
                with self.assertRaises(B.ModuleError):
                    B.check_relocations(e, lay)

    def test_relocation_offsets(self):
        elf = B.Elf(self.data)
        rel = elf.find(".rel.text")[0]
        for where in (0xFFFFFFFE, 0xFFFFFFFC, elf.find(".text")[0].size - 3):
            data = bytearray(self.data)
            struct.pack_into("<I", data, rel.offset, where)
            e = B.Elf(bytes(data))
            with self.assertRaises(B.ModuleError):
                B.check_relocations(e, B.module_layout(e))


class MetaRecords(unittest.TestCase):
    def provider(self, **kw):
        # fx-kmod K2: three 36-byte leaves (CKM_ATTEMPT_FILE_BYTES), the mask is the last word.
        f = dict(kind=1, index=0, class_id=1, bar=0, id=b"fixture", name=b"Fixture", files=[b"", b"", b""], mask=0)
        f.update(kw)
        return struct.pack("<IIII16s48s108sI", f["kind"], f["index"], f["class_id"], f["bar"], f["id"], f["name"],
                           b"".join(x.ljust(36, b"\0") for x in f["files"]), f["mask"])

    def device(self, provider=0, vendor=0x1234, kind=2, fb=0, reserved8=0):
        return struct.pack("<IIHHHH8B42I", kind, provider, vendor, 1, 0xFFFF, 0xFFFF, 3, 255, 0, 0, 0, 0, fb, reserved8,
                           *([0] * 42))

    def companion(self, provider=0, f0=1, f1=3):
        return struct.pack("<IIHHHHBB2x43I", 4, provider, 0x1234, 1, 0x1234, 2, f0, f1, *([0] * 43))

    def parse(self, *records, cls=1):
        return B.parse_meta(b"".join(records), cls)

    def test_good_records(self):
        m = self.parse(self.provider(), self.device(), self.companion())
        self.assertEqual(len(m.providers), 1)
        self.assertEqual(m.devices[0]["vendor"], 0x1234)
        self.assertEqual(m.companions[0]["fn_last"], 3)

    def rejected(self, *records, cls=1, text=""):
        with self.assertRaises(B.ModuleError) as c:
            self.parse(*records, cls=cls)
        self.assertIn(text, str(c.exception))

    def test_malformed(self):
        d = self.device()
        self.rejected(self.provider(id=b"Bad_ID"), d, text="1-15 chars")
        self.rejected(self.provider(id=b""), d, text="1-15")
        self.rejected(self.provider(class_id=2), d, text="class")
        self.rejected(self.provider(name=b""), d, text="empty name")
        self.rejected(self.provider(files=[b"dir/x.cfg", b"", b""]), d, text="leaf")
        self.rejected(self.provider(files=[b"x" * 40, b"", b""]), d, text="terminated")
        self.rejected(self.provider(files=[b"x" * 36, b"", b""]), d, text="terminated")
        # fx-kmod K2: the longest 3D owner key (33 chars) and the DM8 grammar's 35 fit
        self.assertEqual(self.parse(self.provider(files=[b"accel-3d-vmwaresvga-15ad-%04x.cfg", b"a" * 31 + b".cfg", b""]), d)
                         .providers[0]["attempt_files"][:2], ["accel-3d-vmwaresvga-15ad-%04x.cfg", "a" * 31 + ".cfg"])
        self.rejected(self.provider(mask=8), d, text="mask")
        self.rejected(self.provider(bar=6), d, text="bar")
        self.rejected(self.provider(), self.device(provider=3), text="does not exist")
        self.rejected(self.provider(), text="no device ID")
        self.rejected(d, text="0 providers")
        self.rejected(self.provider(), self.provider(), d, text="indexes")
        self.rejected(self.provider(), self.device(vendor=0), text="vendor 0")
        self.rejected(self.provider(), d, self.companion(f0=5, f1=2), text="function range")
        self.rejected(self.provider(id=b"x" * 16), d, text="terminated")
        self.rejected(self.provider()[:100], text="multiple")
        self.rejected(self.provider(), d, self.companion(), cls=2, text="class")
        self.rejected(self.provider(class_id=2, mask=1), d, cls=2, text="display fields")

    def test_a_display_pci_record_may_name_its_framebuffer_bar(self):
        """fx-xddxinteg round 4: CKM_FB_BAR(n) = n + 1 in the record's first reserved byte (kmod.h)."""
        m = self.parse(self.provider(), self.device(fb=2), self.device(fb=0))
        self.assertEqual([d["framebuffer_bar"] for d in m.devices], [2, 0])
        self.rejected(self.provider(), self.device(fb=7), text="framebuffer_bar")
        self.rejected(self.provider(), self.device(kind=3, fb=1), text="display PCI field")
        self.rejected(self.provider(class_id=2), self.device(fb=1), cls=2, text="display PCI field")
        self.rejected(self.provider(), self.device(reserved8=1), text="reserved")
        mod = FakeBuild.make("BAR.CKM")
        mod.meta.devices[0]["framebuffer_bar"] = 2
        dev = B.parse_manifest(B.pack_manifest([mod], EV, LV))["devices"][0]
        self.assertEqual((dev[2], dev[3], dev[12]), (0x1234, 1, 2))

    def test_two_providers_one_id(self):
        with self.assertRaises(B.ModuleError):
            self.parse(self.provider(), self.provider(index=1), self.device(0), self.device(1))


class FakeBuild:
    """A ModuleBuild without a link, for the manifest, band and cross-module checks."""

    @staticmethod
    def make(name, cls="display", ro=3, rw=1, ids=((0x1234, 1),), prov="fixture", companions=0, seed=0):
        meta = B.Meta()
        meta.providers.append({"index": 0, "class_id": B.CKM_CLASS[cls], "framebuffer_bar": 0, "id": prov, "name": "Fixture",
                               "attempt_files": ["accel.cfg", "", ""] if cls == "display" else ["", "", ""],
                               "attempt_3d_mask": 0})
        for v, d in ids:
            meta.devices.append({"kind": B.CKM_META_PCI, "provider": 0, "vendor": v, "device": d, "subvendor": 0xFFFF,
                                 "subdevice": 0xFFFF, "class_code": 3, "class_mask": 255, "subclass": 0,
                                 "subclass_mask": 0, "prog_if": 0, "prog_if_mask": 0})
        for i in range(companions):
            meta.companions.append({"provider": 0, "master_vendor": 0x121A, "master_device": 5, "sub_vendor": 0x121A,
                                    "sub_device": 5, "fn_first": 1, "fn_last": 1})
        return B.ModuleBuild(name, cls, Path("x"), Path("y"), 1000 + seed, hashlib.sha256(name.encode()).digest(), ro * 4096,
                             rw * 4096, ro, rw, ["a"], 1, meta, set())


# fx-kmod K2: the provider record is 192 bytes (CKM_ATTEMPT_FILE_BYTES 36).
GOLDEN_MANIFEST_SHA256 = "f40b1e9270c1be0a952e35f789dce1db86518b3dde1f22c585f9181b0f4704a6"


class Manifest(unittest.TestCase):
    def test_roundtrip_and_sizes(self):
        mods = [FakeBuild.make("TWO.CKM", ids=((0x10, 1), (0x10, 2)), prov="two", companions=1),
                FakeBuild.make("ONE.CKM", cls="audio", ids=((0x20, 3),), prov="one")]
        blob = B.pack_manifest(mods, EV, LV)
        m = B.parse_manifest(blob)
        self.assertEqual([x["name"] for x in m["modules"]], ["ONE.CKM", "TWO.CKM"])           # name order
        one, two = m["modules"]
        self.assertEqual((one["first_provider"], two["first_provider"]), (0, 1))
        self.assertEqual((one["first_device"], two["first_device"], two["device_count"]), (0, 1, 2))
        self.assertEqual((two["first_companion"], two["companion_count"]), (0, 1))
        self.assertEqual([p["module"] for p in m["providers"]], [0, 1])
        self.assertEqual(m["devices"][1][1], 1)                  # device -> manifest provider index (global)
        self.assertEqual(m["companions"][0][0], 1)
        self.assertEqual((m["exports_version"], m["layout_version"]), (EV, LV))
        self.assertEqual(len(blob), 64 + 2 * 88 + 2 * 192 + 3 * 24 + 16)
        self.assertEqual(len(blob) % 4, 0)

    def test_display_stub_capacity_is_checked(self):
        """fx-kmod K2: the build refuses a manifest the registry's stub tables cannot hold."""
        mods = [FakeBuild.make("TWO.CKM", ids=((0x10, 1), (0x10, 2), (0x10, 3))),
                FakeBuild.make("ONE.CKM", cls="audio", ids=((0x20, 3),), prov="one")]
        blob = B.pack_manifest(mods, EV, LV)
        self.assertEqual(BK["check_display_stub_capacity"](blob), (1, 3))     # the audio record does not count
        small = OUT / "registry_small.c"
        small.parent.mkdir(parents=True, exist_ok=True)
        small.write_text("#define DISPLAY_STUB_MAX 4u\n#define DISPLAY_STUB_MATCH_MAX 2u\n")
        with self.assertRaises(SystemExit) as c:
            BK["check_display_stub_capacity"](blob, small)
        self.assertIn("3 PCI records (max 2)", str(c.exception))
        small.write_text("#define DISPLAY_STUB_MAX 0u\n#define DISPLAY_STUB_MATCH_MAX 8u\n")
        with self.assertRaises(SystemExit):
            BK["check_display_stub_capacity"](blob, small)
        self.assertIn("check_display_stub_capacity(kmod[\"manifest\"])", (ROOT / "scripts/build_kernel.py").read_text())

    def test_golden_bytes_for_a_fixed_module(self):
        blob = B.pack_manifest([FakeBuild.make("GOLD.CKM")], EV, LV)
        self.assertEqual(hashlib.sha256(blob).hexdigest(), GOLDEN_MANIFEST_SHA256)
        self.assertEqual(struct.unpack_from("<III", blob), (B.MANIFEST_MAGIC, 1, len(blob)))

    def test_empty_manifest(self):
        blob = B.pack_manifest([], EV, LV)
        self.assertEqual(len(blob), 64)
        self.assertEqual(B.parse_manifest(blob)["modules"], [])

    def test_python_parser_refuses_bad_blobs(self):
        blob = B.pack_manifest([FakeBuild.make("GOLD.CKM")], EV, LV)
        for bad in (b"", blob[:60], b"\0" * len(blob), blob[:4] + struct.pack("<I", 9) + blob[8:], blob[:-1]):
            with self.assertRaises(B.ModuleError):
                B.parse_manifest(bad)

    def test_rendered_c_unit_keeps_every_byte(self):
        blob = B.pack_manifest([FakeBuild.make("GOLD.CKM")], EV, LV)
        text = B.render_manifest_c(blob)
        got = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", text))
        self.assertEqual(got, blob)
        self.assertIn('section(".kmod_manifest")', text)

    def test_duplicate_module_count_and_cross_module_policy(self):
        with self.assertRaises(B.ModuleError):
            B.pack_manifest([FakeBuild.make(f"M{i}.CKM") for i in range(25)], EV, LV)
        B.check_cross_module([FakeBuild.make("A.CKM"), FakeBuild.make("B.CKM", prov="other", ids=((0x1234, 2),))])
        with self.assertRaises(B.ModuleError):
            B.check_cross_module([FakeBuild.make("A.CKM"), FakeBuild.make("B.CKM")])                 # same provider id
        with self.assertRaises(B.ModuleError):
            B.check_cross_module([FakeBuild.make("A.CKM"), FakeBuild.make("B.CKM", prov="other")])    # same PCI id


class BandGuard(unittest.TestCase):
    def test_sums(self):
        m = FakeBuild.make
        ok = B.band_guard([m("D1.CKM", ro=100), m("D2.CKM", ro=2), m("A1.CKM", "audio", ro=60, prov="a1"),
                           m("N1.CKM", "net", ro=40, prov="n1"), m("N2.CKM", "net", ro=30, prov="n2"),
                           m("N3.CKM", "net", ro=20, prov="n3")])
        self.assertEqual(ok["pages"], 100 + 60 + 40 + 30)
        self.assertEqual(B.band_guard([])["pages"], 0)

    def test_limit_is_half_the_band(self):
        m = FakeBuild.make
        B.band_guard([m("D.CKM", ro=1024)])
        with self.assertRaises(B.ModuleError):
            B.band_guard([m("D.CKM", ro=1025)])
        with self.assertRaises(B.ModuleError):
            B.band_guard([m("D.CKM", ro=600), m("A.CKM", "audio", ro=425, prov="a")])

    def test_measured_worst_case_of_the_contract(self):
        m = FakeBuild.make
        self.assertEqual(B.band_guard([m("SIS.CKM", ro=1), m("EMU10K1.CKM", "audio", ro=1, prov="e"),
                                       m("R8169.CKM", "net", ro=200, prov="r")])["pages"], 202)


class WeakReferences(unittest.TestCase):
    def test_kernel_weak_references_to_module_symbols_fail(self):
        mb = FakeBuild.make("RADEON.CKM")._replace(globals_before={"radeon_kms_backend_create", "ckm_module"})
        B.check_weak_references({"crit_label", "pmm_free_owned"}, [mb])
        with self.assertRaises(B.ModuleError) as c:
            B.check_weak_references({"radeon_kms_backend_create"}, [mb])
        self.assertIn("RADEON.CKM", str(c.exception))

    def test_kernel_weak_scan_reads_object_files(self):
        obj = cc('extern void radeon_kms_backend_x(void) __attribute__((weak));\nint f(void) { return radeon_kms_backend_x != 0; }\n',
                 "weakref")
        self.assertIn("radeon_kms_backend_x", BK["kernel_weak_undefined"]([obj]))


class ScannerDefinitions(unittest.TestCase):
    def test_every_retains_table_needs_a_defined_scanner(self):
        ex = exports_table("reg_add", "reg_del", retains={"reg_add": ("reg", "reg_del")})
        B.check_scanners_defined(ex, {"reg_references", "other"})
        with self.assertRaises(B.ModuleError) as c:
            B.check_scanners_defined(ex, {"other"})
        self.assertIn("reg_references", str(c.exception))
        B.check_scanners_defined(exports_table("a"), set())          # no RETAINS export: nothing to prove

    def test_kernel_defined_symbols_reads_object_files(self):
        obj = cc("unsigned reg_references(unsigned lo, unsigned hi) { return lo + hi; }\nstatic int hidden __attribute__((used));\n", "scan_def")
        self.assertIn("reg_references", BK["kernel_defined_symbols"]([obj]))
        self.assertNotIn("hidden", BK["kernel_defined_symbols"]([obj]))


# ---- the kernel image side: .kmod_manifest ------------------------------------

def old_linker_script() -> Path:
    """linker.ld as it was before K1: no .kmod_manifest output section, __rodata_end at the end of .rodata."""
    text = (SRC / "linker.ld").read_text()
    text = re.sub(r"\n    /\* fx-kmod KM7.*?\} :rodata\n", "\n", text, flags=re.S)
    text = text.replace("        __f6probes_end = .;\n    } :rodata", "        __f6probes_end = .;\n        __rodata_end = .;\n    } :rodata")
    out = OUT / "linker-before-k1.ld"
    out.write_text(text)
    return out


def fixture_kernel(where: str, blob: bytes | None, *, section: bool = True) -> Path:
    """Link a tiny object with a `.kmod_manifest` input section under the REAL linker.ld
    (blob None: the pre-K1 script, which has no such output section)."""
    d = OUT / where
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    unit = ("void _start(void) { for (;;) {} }\nconst char text_marker[] = \"rodata\";\nint data_marker = 1;\n")
    if section and blob is not None:
        unit += B.render_manifest_c(blob)
    c = d / "k.c"
    c.write_text('#include <stdint.h>\n' + unit)
    sh("clang", *CFLAGS, "-I", SRC / "include", "-c", c, "-o", d / "k.o")
    script = SRC / "linker.ld" if blob is not None else old_linker_script()
    sh("ld.lld", "-m", "elf_i386", "-T", script, "--no-undefined", "-o", d / "VMM.ELF", d / "k.o")
    return d / "VMM.ELF"


class ManifestSection(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.blob = B.pack_manifest([FakeBuild.make("GOLD.CKM")], EV, LV)
        cls.kernel = fixture_kernel("kernel_ok", cls.blob)

    def test_the_linker_rule_gives_a_separate_read_only_section(self):
        elf = B.Elf(self.kernel.read_bytes())
        secs = elf.find(".kmod_manifest")
        self.assertEqual(len(secs), 1)
        s = secs[0]
        self.assertEqual((s.type, s.flags), (B.SHT_PROGBITS, B.SHF_ALLOC))
        self.assertEqual(s.size, len(self.blob))
        self.assertEqual(elf.symbol("__rodata_end").value, s.addr + s.size)
        self.assertEqual(elf.symbol("__kmod_manifest_start").value, s.addr)
        self.assertEqual(elf.symbol("__kmod_manifest_end").value, s.addr + s.size)
        rodata = elf.find(".rodata")[0]
        self.assertLessEqual(rodata.addr + rodata.size, s.addr)
        self.assertEqual(s.addr % 4, 0)

    def test_dump_section_returns_exactly_the_generated_bytes(self):
        self.assertEqual(B.check_vmm_manifest(self.kernel, self.blob, self.kernel.parent), self.blob)
        self.assertEqual(B.manifest_of_kernel(self.kernel, self.kernel.parent)["modules"][0]["name"], "GOLD.CKM")
        r = sh("llvm-objcopy", "--dump-section", f".kmod_manifest={self.kernel.parent / 'dump.bin'}", self.kernel, "/dev/null")
        self.assertEqual((self.kernel.parent / "dump.bin").read_bytes(), self.blob)

    def test_bytes_must_equal_the_generated_manifest(self):
        with self.assertRaises(B.ModuleError):
            B.check_vmm_manifest(self.kernel, self.blob + b"\0\0\0\0", self.kernel.parent)

    def test_the_cli_reads_a_kernel(self):
        r = sh(sys.executable, "-B", ROOT / "scripts/kmod_build.py", "manifest", self.kernel)
        self.assertIn("GOLD.CKM", r.stdout)

    def test_flags_bounds_and_magic_are_checked(self):
        data = self.kernel.read_bytes()
        for name, mutate in (
            ("writable", lambda d: patch(d, ".kmod_manifest", flags=B.SHF_ALLOC | B.SHF_WRITE)),
            ("nobits", lambda d: patch(d, ".kmod_manifest", type=B.SHT_NOBITS)),
            ("shorter", lambda d: patch(d, ".kmod_manifest", size=len(self.blob) - 4)),
        ):
            bad = self.kernel.parent / f"bad_{name}.elf"
            bad.write_bytes(mutate(data))
            with self.assertRaises(B.ModuleError, msg=name):
                B.check_vmm_manifest(bad, None, self.kernel.parent)
        nomagic = fixture_kernel("kernel_nomagic", b"\0" * 64)
        with self.assertRaises(B.ModuleError):
            B.check_vmm_manifest(nomagic, None, nomagic.parent)

    def test_a_kernel_before_k1_has_no_section_and_no_modules(self):
        old = fixture_kernel("kernel_old", None)
        self.assertIsNone(B.manifest_of_kernel(old, old.parent))
        self.assertIsNone(B.manifest_of_kernel(ROOT / "config/toolchain.json"))        # not even an ELF
        with self.assertRaises(B.ModuleError):
            B.check_vmm_manifest(old, None, old.parent)

    def test_the_linker_script_rule_is_the_contract_snippet(self):
        text = (SRC / "linker.ld").read_text()
        m = re.search(r"\.kmod_manifest ALIGN\(4\) : AT\(ADDR\(\.kmod_manifest\) - KERNEL_VBASE\)\s*\{(.*?)\} :rodata", text, re.S)
        self.assertIsNotNone(m)
        self.assertRegex(m.group(1), r"__kmod_manifest_start = \.;\s*KEEP\(\*\(\.kmod_manifest\)\)\s*__kmod_manifest_end = \.;\s*__rodata_end = \.;")
        self.assertEqual(text.count("__rodata_end = ."), 1)                       # moved, not duplicated
        self.assertLess(text.index(".rodata ALIGN"), text.index(".kmod_manifest ALIGN"))
        self.assertLess(text.index(".kmod_manifest ALIGN"), text.index(".data ALIGN"))


class Closure(unittest.TestCase):
    ONE = ("a" * 64, 10)

    def manifest(self, files):
        return B.parse_manifest(B.pack_manifest([FakeBuild.make(n, seed=i) for i, n in enumerate(files)], EV, LV))

    def test_cases(self):
        m = B.pack_manifest([FakeBuild.make("GOLD.CKM")], EV, LV)
        man = B.parse_manifest(m)
        good = {"/system/modules/gold.ckm": (1000, man["modules"][0]["sha256"].hex())}
        self.assertEqual(B.closure_errors(man, good), [])
        self.assertTrue(B.closure_errors(man, {}))                                            # listed, absent
        self.assertTrue(B.closure_errors(man, {"/system/modules/gold.ckm": (1001, man["modules"][0]["sha256"].hex())}))
        self.assertTrue(B.closure_errors(man, {"/system/modules/gold.ckm": (1000, "0" * 64)}))
        self.assertTrue(B.closure_errors(man, {**good, "/system/modules/extra.ckm": (5, "1" * 64)}))   # unlisted
        self.assertEqual(B.closure_errors(man, {**good, "/system/modules/notes.txt": (5, "1" * 64)}), [])
        self.assertEqual(B.closure_errors(None, {}), [])
        self.assertTrue(B.closure_errors(None, {"/system/modules/gold.ckm": (1000, "1" * 64)}))      # pre-K1 with a .CKM


class FakeSources:
    def __init__(self, table):
        self.table = table

    def find(self, path, digest, size):
        return self.table.get(digest)


class UpdateSteps(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mu = load("make_update_under_test", ROOT / "scripts/make_update.py")
        cls.bi = load("build_image_under_test", ROOT / "scripts/build_image.py")
        cls.blob = B.pack_manifest([FakeBuild.make("GOLD.CKM")], EV, LV)
        cls.kernel = fixture_kernel("upd_kernel", cls.blob).read_bytes()
        cls.old_kernel = fixture_kernel("upd_old", None).read_bytes()
        cls.module = b"module bytes"
        man = B.parse_manifest(cls.blob)
        cls.mod_record = (hashlib.sha256(cls.module).hexdigest(), len(cls.module))
        cls.sources_table = {hashlib.sha256(cls.kernel).hexdigest(): cls.kernel,
                             hashlib.sha256(cls.old_kernel).hexdigest(): cls.old_kernel}
        # the manifest module record must be matched by file size and hash
        cls.matching_blob = B.pack_manifest([FakeBuild.make("GOLD.CKM")._replace(
            size=len(cls.module), sha256=hashlib.sha256(cls.module).digest())], EV, LV)
        cls.matching_kernel = fixture_kernel("upd_match", cls.matching_blob).read_bytes()
        cls.sources_table[hashlib.sha256(cls.matching_kernel).hexdigest()] = cls.matching_kernel

    def files(self, kernel: bytes, modules=True):
        f = {"/System/VMM.ELF": (hashlib.sha256(kernel).hexdigest(), len(kernel))}
        if modules:
            f["/system/Modules/GOLD.CKM"] = self.mod_record
        return f

    def errors(self, files):
        return self.mu.kmod_closure_errors(files, FakeSources(self.sources_table), OUT / "closure")

    def test_include_equals_sfc_include_and_modules_are_not_deferrable(self):
        self.assertEqual(self.mu.INCLUDE, self.bi.SFC_INCLUDE)
        self.assertIn("/system/modules/", self.mu.INCLUDE)
        self.assertIn("/system/modules/", self.mu.UPDATE_INCLUDE)
        self.assertIn("/system/fatresz", self.mu.INCLUDE)
        self.assertFalse("/System/fatresz".casefold().startswith(self.mu.DEFERRABLE))
        self.assertTrue(self.mu.restart_path("/System/fatresz"))
        self.assertNotIn("/system/modules/", self.mu.DEFERRABLE)
        self.assertFalse("/system/modules/CIRRUS.CKM".casefold().startswith(self.mu.DEFERRABLE))
        self.assertTrue(self.mu.restart_path("/System/Modules/CIRRUS.CKM"))

    def test_target_closure_against_the_target_kernels_own_manifest(self):
        self.assertEqual(self.errors(self.files(self.matching_kernel)), [])
        self.assertTrue(self.errors(self.files(self.matching_kernel, modules=False)))             # listed module absent
        self.assertTrue(self.errors(self.files(self.kernel)))                                      # module bytes differ
        extra = {**self.files(self.matching_kernel), "/system/modules/STRAY.CKM": ("c" * 64, 3)}
        self.assertTrue(self.errors(extra))
        self.assertEqual(self.errors(self.files(self.old_kernel, modules=False)), [])             # pre-K1 kernel, no module
        self.assertTrue(self.errors(self.files(self.old_kernel)))                                  # pre-K1 kernel with a .CKM
        self.assertTrue(self.errors({"/System/VMM.ELF": ("d" * 64, 5), "/system/Modules/GOLD.CKM": self.mod_record}))  # bytes unknown, module present
        self.assertEqual(self.errors({"/System/VMM.ELF": ("d" * 64, 5)}), [])                      # unknown, no module: nothing to prove

    def test_an_intermediate_target_with_mismatching_modules_stops_the_build_before_signing(self):
        ok, bad = self.files(self.matching_kernel), self.files(self.matching_kernel, modules=False)
        self.mu.check_module_closure([ok, ok], FakeSources(self.sources_table), OUT / "closure")
        with self.assertRaises(SystemExit) as c:
            self.mu.check_module_closure([ok, bad, ok], FakeSources(self.sources_table), OUT / "closure")
        self.assertIn("target 2/3", str(c.exception))
        source = (ROOT / "scripts/make_update.py").read_text()
        body = source[source.index("def build_packages"):source.index("def plan_split")]
        self.assertLess(body.index("check_module_closure([new_files]"), body.index("write_package(builder"))
        self.assertLess(body.index("check_module_closure([files for files, _ in parts]"), body.index("write_package(builder", body.index("parts = plan_split")))
        self.assertGreater(body.index("check_module_closure([new_files]"), body.index("defer_files"))   # after defer/split

    def test_the_splitter_keeps_the_kernel_and_its_modules_together(self):
        def entry(path):
            return ("replace", 10, "x" * 64, path)
        changes = [entry("/System/VMM.ELF"), entry("/system/Modules/CIRRUS.CKM"), entry("/System/fatresz"), entry("/System/Fonts/a.ttf"),
                   entry("/System/DOS/UNIFIED.IMG"), entry("/System/Wallpapers/w.png")]
        core, pool = self.mu.split_core_pool(changes)
        self.assertEqual([e[3] for e in core][:2], ["/System/VMM.ELF", "/system/Modules/CIRRUS.CKM"])
        self.assertIn("/System/fatresz", [e[3] for e in core])
        self.assertEqual({e[3] for e in pool}, {"/System/Fonts/a.ttf", "/System/DOS/UNIFIED.IMG", "/System/Wallpapers/w.png"})
        # even a deferrable prefix that would swallow the modules cannot move them
        old = self.mu.DEFERRABLE
        try:
            self.mu.DEFERRABLE = old + ("/system/modules/", "/system/fatresz")
            core, pool = self.mu.split_core_pool(changes)
            self.assertIn("/system/Modules/CIRRUS.CKM", [e[3] for e in core])
            self.assertNotIn("/system/Modules/CIRRUS.CKM", [e[3] for e in pool])
            self.assertIn("/System/fatresz", [e[3] for e in core])
            self.assertNotIn("/System/fatresz", [e[3] for e in pool])
        finally:
            self.mu.DEFERRABLE = old

    def test_defer_cannot_separate_the_kernel_from_its_modules(self):
        """--defer of the modules alone leaves the OLD module files with the NEW kernel: closure fails."""
        new_kernel_files = self.files(self.matching_kernel)
        old_module_files = {"/system/Modules/GOLD.CKM": ("e" * 64, 99)}
        mixed = {"/System/VMM.ELF": new_kernel_files["/System/VMM.ELF"], **old_module_files}
        self.assertTrue(self.errors(mixed))

    def test_manual_defer_rejects_partial_atomic_group_before_reading_the_image(self):
        kernel, module, helper = "/System/VMM.ELF", "/system/Modules/GOLD.CKM", "/System/fatresz"
        old = {kernel: ("a" * 64, 10), module: ("b" * 64, 20), helper: ("c" * 64, 30)}
        new = {kernel: ("d" * 64, 11), module: ("e" * 64, 21), helper: ("f" * 64, 31)}
        # Both review directions, module-only and every complementary subset.
        for defer in ((helper,), (kernel,), (module,), (kernel, module), (kernel, helper), (module, helper)):
            with self.subTest(defer=defer), mock_patch.object(self.mu, "mcopy_out") as read:
                overrides = {}
                with self.assertRaisesRegex(SystemExit, "--defer splits the atomic kernel/modules/FATRESZ group") as c:
                    self.mu.defer_files(Path("unused.img"), new, old, defer, overrides)
                for path in (kernel, module, helper):
                    self.assertIn(path, str(c.exception))
                read.assert_not_called()
                self.assertEqual(overrides, {})
        # Membership includes removed and newly added files, not just replacements.
        for path in (kernel, module, helper):
            for before, after in (({p: r for p, r in old.items() if p != path}, new),
                                  (old, {p: r for p, r in new.items() if p != path})):
                with self.subTest(path=path, present=path in after):
                    with self.assertRaisesRegex(SystemExit, "atomic kernel/modules/FATRESZ group"):
                        self.mu.defer_files(Path("unused.img"), after, before, (path.swapcase(),), {})

    def test_manual_defer_accepts_all_or_no_changed_members(self):
        kernel, module, helper = "/System/VMM.ELF", "/system/Modules/GOLD.CKM", "/System/fatresz"
        old = {kernel: ("a" * 64, 10), module: ("b" * 64, 20), helper: ("c" * 64, 30)}
        new = {kernel: ("d" * 64, 11), module: ("e" * 64, 21), helper: ("f" * 64, 31)}
        # A broad prefix or multiple case-insensitive prefixes select the whole group.
        for defer in (("/sYsTeM/",), (kernel.swapcase(), "/SYSTEM/MODULES/", helper.swapcase()),
                      ("/System/Fonts/",), (helper,)):
            target = new if defer != (helper,) else {**old, helper: new[helper]}
            sfc = self.mu.sfc_list_text(target).encode("ascii")
            target = {**target, "/System/SFC.LST": (hashlib.sha256(sfc).hexdigest(), len(sfc))}
            with self.subTest(defer=defer), mock_patch.object(self.mu, "mcopy_out", return_value=sfc):
                overrides = {}
                result = self.mu.defer_files(Path("unused.img"), target, old, defer, overrides)
                expected = new if defer == ("/System/Fonts/",) else old
                for path in old:
                    self.assertEqual(result[path], expected[path])
                self.assertEqual(overrides["/System/SFC.LST"].split(b"; partial update ", 1)[0],
                                 self.mu.sfc_list_text(result).encode("ascii"))

    # -- build_image ---------------------------------------------------------
    def image_fixture(self, where, kernel_bytes, modules):
        d = OUT / where
        shutil.rmtree(d, ignore_errors=True)
        (d / "modules").mkdir(parents=True)
        (d / "VMM.ELF").write_bytes(kernel_bytes)
        for name, data in modules.items():
            (d / "modules" / name).write_bytes(data)
        return d / "VMM.ELF"

    def test_module_payloads(self):
        k = self.image_fixture("img_ok", self.matching_kernel, {"GOLD.CKM": self.module, "GOLD.dbg": b"debug"})
        sources, dirs, records = self.bi.module_payloads(k)
        self.assertEqual(sorted(sources), ["/system/Modules/GOLD.CKM"])                         # .dbg stays out
        self.assertEqual(dirs, {"/system/Modules"})
        self.assertEqual(records[0]["name"], "GOLD.CKM")
        self.assertEqual((records[0]["class"], records[0]["providers"], records[0]["ids"]),
                         ("display", ["fixture"], ["pci:1234:0001"]))
        self.assertEqual(records[0]["sha256"], hashlib.sha256(self.module).hexdigest())
        recs = self.bi.payload_records(sources)
        self.assertTrue(recs[0]["path"].casefold().startswith(self.bi.SFC_INCLUDE))             # in the SFC identity

    def test_module_payload_refusals(self):
        for where, kernel, modules in (
            ("img_missing", self.matching_kernel, {}),
            ("img_stray", self.matching_kernel, {"GOLD.CKM": self.module, "STRAY.CKM": b"x"}),
            ("img_wrong", self.matching_kernel, {"GOLD.CKM": b"other"}),
            ("img_pre_k1", self.old_kernel, {"GOLD.CKM": self.module}),
        ):
            with self.assertRaises((SystemExit, ValueError), msg=where):
                self.bi.module_payloads(self.image_fixture(where, kernel, modules))
        s, d, r = self.bi.module_payloads(self.image_fixture("img_pre_k1_empty", self.old_kernel, {}))
        self.assertEqual((s, d, r), ({}, set(), []))

    def test_attempt_store_sectors_are_zero(self):
        vol = OUT / "volume.img"
        vol.write_bytes(bytes(20 * 512))
        self.bi.initialize_attempt_store(vol)
        self.assertEqual(vol.read_bytes()[10 * 512:12 * 512], bytes(1024))
        self.assertEqual((self.bi.ATTEMPT_STORE_SECTOR, self.bi.ATTEMPT_STORE_SECTORS), (10, 2))
        self.assertEqual(self.bi.BOOTSTAT_SECTOR + 1, self.bi.ATTEMPT_STORE_SECTOR)
        data = bytearray(20 * 512)
        data[11 * 512 + 3] = 1
        vol.write_bytes(data)
        with self.assertRaises((SystemExit, ValueError)):
            self.bi.initialize_attempt_store(vol)
        src = (ROOT / "scripts/build_image.py").read_text()
        self.assertIn("attempt-store sectors (CKA1, KM11) are zero", src)                      # the T1 check on the final volume
        self.assertLess(src.index("initialize_bootstat(volume)"), src.index("initialize_attempt_store(volume)"))

    def test_image_build_wires_modules_after_the_kernel_and_checks_the_disk(self):
        src = (ROOT / "scripts/build_image.py").read_text()
        call = src.index('metadata["modules"] = module_payloads(kernel)')
        self.assertLess(src.index('sources.update({"/system/VMM.ELF": installed_kernel'), call)
        self.assertLess(call, src.index("stage_sfc(scratch"))
        self.assertLess(src.index("check_payloads(candidate"), src.index("check_modules_image(candidate"))
        self.assertIn('metadata["modules"]', src)


class SymbolMap(unittest.TestCase):
    def test_module_entries_resolve_offsets(self):
        mb = link(where="symmap")
        sm = load("symbol_map_under_test", ROOT / "scripts/symbol_map.py")
        mod = sm.ckm_module("/System/Modules/FIXTURE.CKM", mb.path)
        self.assertEqual((mod["kind"], mod["name"], mod["symbols_from"]), ("ckm", "FIXTURE.CKM", "dbg"))
        self.assertEqual(mod["sha256"], mb.sha256.hex())
        resolver = sm.Resolver({"format": 1, "identity": "i", "image_sha256": "s", "modules": [mod]})
        row = next(r for r in mod["symbols"] if r[2] == "fixture_call")
        self.assertEqual(resolver.resolve_module("FIXTURE.CKM", row[0] + 3), "FIXTURE.CKM!fixture_call+0x3")
        self.assertEqual(resolver.resolve_module("FIXTURE.CKM", row[0]), "FIXTURE.CKM!fixture_call")
        self.assertEqual(resolver.resolve_module("FIXTURE.CKM", 0x100000), "FIXTURE.CKM+0x100000")
        self.assertIsNone(resolver.resolve_module("OTHER.CKM", 0))
        import io
        out = io.StringIO()
        sm.symbolize([f"[panic] eip=0100abcd FIXTURE.CKM+0x{row[0] + 3:x} unloaded"], resolver, out)
        self.assertIn("FIXTURE.CKM!fixture_call+0x3", out.getvalue())
        # an image map: only a module with its .dbg sidecar is listed
        (OUT / "nodbg").mkdir(exist_ok=True)
        shutil.copy(mb.path, OUT / "nodbg/FIXTURE.CKM")
        self.assertIsNone(sm.ckm_module("/System/Modules/FIXTURE.CKM", OUT / "nodbg/FIXTURE.CKM"))

    def test_lookup_cli(self):
        mb = link(where="symmap2")
        sm = load("symbol_map_under_test2", ROOT / "scripts/symbol_map.py")
        mod = sm.ckm_module("/System/Modules/FIXTURE.CKM", mb.path)
        target = OUT / "symmap2/symbol-map.json.gz"
        sm.write_map(target, {"format": 1, "identity": "i", "image_sha256": "s", "modules": [mod]})
        row = next(r for r in mod["symbols"] if r[2] == "fixture_call")
        r = sh(sys.executable, "-B", ROOT / "scripts/symbol_map.py", "lookup", "--map", target, f"FIXTURE.CKM+0x{row[0] + 1:x}")
        self.assertIn("FIXTURE.CKM!fixture_call+0x1", r.stdout)


class FolderAndUpdateAgent(unittest.TestCase):
    def test_folder_90_modules(self):
        folders = json.loads((ROOT / "config/native-layout-folders.json").read_text())["folders"]
        row = next(f for f in folders if f["id"] == 90)
        self.assertEqual((row["key"], row["path"], row["policy"], row["view_kind"], row["compatibility"]),
                         ("MODULES", "Y/Modules", "SEALED", "machine", ["/System/Modules"]))
        self.assertEqual(len({f["id"] for f in folders}), len(folders))
        self.assertIn("#define FOLDER_ID_MODULES 90u", (SRC / "include/ciuki/folder_path.h").read_text())
        self.assertIn('{90,"/CiukiOS/System/Modules","/System/Modules"}', (ROOT / "src/shared/native_machine_locations.inc").read_text())
        self.assertIn("/system/modules/", (ROOT / "config/cd-components.json").read_text())

    def test_update_agent_applies_ckm_at_restart(self):
        OUT.mkdir(parents=True, exist_ok=True)     # fx-xddxinteg round 4: also when this test runs first on a clean tree
        c = OUT / "upd.c"
        c.write_text('#include <stdio.h>\n#include <ciuki/update.h>\nint main(void) {\n'
                     '  int ok = update_restart_path("/System/Modules/CIRRUS.CKM") && update_restart_path("/CiukiOS/System/Modules/cirrus.ckm")\n'
                     '    && update_restart_path("/System/Win32/driver.sys") && !update_restart_path("/System/Fonts/Unused.ttf");\n'
                     '  return ok ? 0 : 1; }\n')
        sh("clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L",
           "-I", SRC / "include", "-I", SRC / "fs", c, SRC / "fs/update_manifest.c", "-o", OUT / "upd")
        self.assertEqual(subprocess.run([OUT / "upd"]).returncode, 0)
        self.assertIn('".ckm"', (SRC / "fs/update_manifest.c").read_text())


class KernelBuildWiring(unittest.TestCase):
    def test_modules_are_not_linked_into_the_kernel(self):
        # fx-kmod K2 (directive "Implementation K2", KM1): every graphics family is a module.
        self.assertEqual([m["name"] for m in BK["MODULES"]],
                         ["CIRRUS.CKM", "TRIDENT.CKM", "CHIPSHQV.CKM", "NEOMAGIC.CKM", "RIVA128.CKM", "S3.CKM",
                          "SAVAGE.CKM", "MATROX.CKM", "MACH64.CKM", "RAGE128.CKM", "RADEON.CKM", "NVIDIA.CKM",
                          "SIS.CKM", "UNICHROM.CKM", "TDFX.CKM", "INTEL.CKM", "VOODOO.CKM", "VMSVGA.CKM"])
        self.assertEqual({m["class"] for m in BK["MODULES"]}, {"display", "addin"})
        for m in BK["MODULES"]:   # one descriptor per module, in its family directory
            self.assertEqual(sum(Path(r).name == "module.c" for r in m["sources"]), 1, m["name"])
            for rel in m["sources"]:
                self.assertTrue((SRC / rel).is_file(), rel)
        # fx-xddxinteg round 4 (KM1): the X.Org Cirrus DDX, its port recipe and glue, inside the module.
        self.assertLessEqual({"drivers/video/cirrus/driver.c", "drivers/video/cirrus/ddx.c",
                              "drivers/video/cirrus/module.c"}, set(BK["MODULE_SOURCES"]))
        # Every native DDX port is in its family's module (no native port stays built in).
        self.assertEqual(set(BK["MODULE_RECIPES"]),
                         {"drivers/video/cirrus/build.py", "drivers/video/trident/build.py", "drivers/video/riva128/build.py",
                          "drivers/video/s3virge/build.py", "drivers/video/s3savage/build.py", "drivers/video/matrox/build.py",
                          "drivers/video/mach64/build.py", "drivers/video/rage128/build.py", "drivers/video/sis/build.py",
                          "drivers/video/tdfx/build.py", "drivers/video/i740/build.py", "drivers/video/vmwaresvga/ddx/build.py",
                          "drivers/video/nv2d/ddx/build.py", "drivers/video/intelddx/build.py",
                          "drivers/video/unichrome/build.py",
                          "drivers/video/radeon2d/build.py",    # fx-r300 continuation 18: the ATI 6.14.6 KMS composition
                          "drivers/video/unichrome/msddx/build.py"})   # fx-chromeh6 part 3: modesetting 0.9.0 for Chrome9
        # The combined DRI1/Linux objects and the staged whole modules join their family's module.
        self.assertEqual({k for m in BK["MODULES"] for k in m.get("prebuilt", ())},
                         {"mach64_dri1", "radeon_dri1", "radeon_kms", "nouveau_drm", "nouveau61", "tdfx_linux", "i915", "vmwgfx",
                          "via_drm", "via_ddx", "historical_s3v", "historical_trident",
                          "intel_uxa", "i810_drm",   # fx-intelops round 4: UXA and the Linux v6.1.100 i810 DRM module
                          "chrome9"})                # fx-chromeh6 part 3: the staged Chrome9 module
        intel = next(m for m in BK["MODULES"] if m["name"] == "INTEL.CKM")
        self.assertEqual(intel["prebuilt"], ["i915", "intel_uxa", "i810_drm"])
        self.assertIn("drivers/video/intelddx/build.py", intel["recipes"])
        self.assertTrue({"drivers/video/intelddx/driver.c", "drivers/video/intelddx/owner.c"} <= set(intel["sources"]))
        self.assertNotIn("drivers/video/i810/driver.c", intel["sources"])
        via = next(m for m in BK["MODULES"] if m["name"] == "UNICHROM.CKM")
        # fx-chromeh6 part 3: the staged Chrome9 module with its kernel owner (CHROME9_LINK).
        self.assertTrue(BK["CHROME9_LINK"])
        self.assertEqual(via["prebuilt"], ["via_drm", "via_ddx", "chrome9"])
        self.assertIn("drivers/video/unichrome/chrome9_owner.c", via["sources"])
        # fx-chromeh6 part 3 (D2): OpenChrome's port and the Chrome9 owner's modesetting DDX.
        self.assertEqual(via["recipes"], ["drivers/video/unichrome/build.py", "drivers/video/unichrome/msddx/build.py"])
        self.assertIn("drivers/video/unichrome/ddx.c", via["sources"])
        text = (ROOT / "scripts/build_kernel.py").read_text()
        self.assertIn("if xddx_ports:", text)                     # a native port built in fails the build
        self.assertIn('kmod["libraries"].get("xserver", [])', text)   # the one X server, exported
        self.assertIn("if rel in MODULE_SOURCES:", text)
        self.assertIn("if recipe_path in MODULE_RECIPES:", text)
        self.assertIn('"--no-undefined"', text)
        self.assertLess(text.index("build_modules(OUT, OBJ"), text.index("run([\"nasm\", \"-f\", \"bin\", str(SRC / \"probes\" / \"payload.asm\")"))
        self.assertIn("check_vmm_manifest(elf, kmod[\"manifest\"], OUT)", text)

    def test_a_weak_reference_to_a_localized_kernel_definition_fails(self):
        """fx-kmod K2: link_server localizes what it does not keep; a weak kernel reference to such a name
        (xddx_references in fbdev.c) must fail the build instead of resolving to 0."""
        user = cc("extern unsigned scan(unsigned) __attribute__((weak));\n"
                  "unsigned call(unsigned x) { return scan ? scan(x) : 0; }\n", "weak_user")
        owner = cc("unsigned scan(unsigned x) { return x + 1; }\n", "weak_owner")
        self.assertEqual(BK["kernel_undefined"]([user]), {"scan"})
        hidden = OUT / "src/weak_owner_local.o"
        sh("llvm-objcopy", "--localize-symbol=scan", owner, hidden)
        bad, good = OUT / "src/weak_bad.o", OUT / "src/weak_good.o"
        sh("ld.lld", "-m", "elf_i386", "-r", "-o", bad, user, hidden)
        sh("ld.lld", "-m", "elf_i386", "-r", "-o", good, user, owner)
        BK["check_weak_resolved"](good, [user, owner])
        BK["check_weak_resolved"](good, [user, hidden], {"scan"})
        with self.assertRaises(SystemExit) as c:
            BK["check_weak_resolved"](bad, [user, hidden], {"scan"})
        self.assertIn("scan", str(c.exception))
        text = (ROOT / "scripts/build_kernel.py").read_text()
        # fx-vialand (review r1 finding 6): one llvm-nm pass feeds the guard and the kept set.
        self.assertIn("server_defined = xddx_recipe[\"server_globals\"](server_objects)", text)
        self.assertIn("kernel_defined = kernel_defined_symbols(objs)", text)
        self.assertIn("(kernel_undefined(objs) - kernel_defined) & server_defined", text)
        self.assertLess(text.index("server_keep = set("), text.index("kmod_build.check_weak_references(kernel_weak_undefined(objs)"))

    def test_a_name_defined_by_the_kernel_and_the_server_fails(self):
        """fx-vialand (review r1 finding 6): link_server keeps the kernel's global and localizes the server's
        copy, so a name both define binds two definitions (xddx_dri1_resume did). Only the reviewed
        strcmp/strncmp pair may be defined twice, and DRI's weak provider check must bind to xddx/drm.c."""
        self.assertEqual(BK["SERVER_KERNEL_SHARED"], frozenset({"strcmp", "strncmp"}))
        self.assertEqual(BK["SERVER_DRM_PROVIDER"], ("xddx_drm_available", "xddxsrv_xddx_drm.o"))
        kernel = cc("int strcmp(const char *a, const char *b) { return a != b; }\n"
                    "int twice(int x) { return x + 1; }\n", "guard_kernel")
        drm = cc("int xddx_drm_available(void) { return 1; }\n"
                 "int strcmp(const char *a, const char *b) { return a == b; }\n", "xddxsrv_xddx_drm")
        server = cc("int twice(int x) { return x + 2; }\n", "guard_server_twice")
        other = cc("int xddx_drm_available(void) { return 0; }\n", "guard_server_provider")
        user = cc("extern int xddx_drm_available(void) __attribute__((weak));\n"
                  "int provider(void) { return xddx_drm_available ? xddx_drm_available() : 0; }\n", "guard_server_user")
        check, glob = BK["check_server_link_names"], BK["kernel_defined_symbols"]
        check(glob([kernel]) - {"twice"}, glob([drm, user]), [drm, user])   # strcmp twice: the reviewed pair
        with self.assertRaises(SystemExit) as c:
            check(glob([kernel]), glob([drm, user, server]), [drm, user, server])
        self.assertIn("twice", str(c.exception))
        for objects in ([user], [user, other], [drm, user, other]):   # absent, elsewhere, defined twice
            with self.assertRaises(SystemExit) as c:
                check(set(), glob(objects), objects)
            self.assertIn("xddx_drm_available", str(c.exception))
        linked, unlinked = OUT / "src/guard_linked.o", OUT / "src/guard_unlinked.o"
        sh("ld.lld", "-m", "elf_i386", "-r", "-o", linked, user, drm)
        sh("ld.lld", "-m", "elf_i386", "-r", "-o", unlinked, user)
        BK["check_server_provider_linked"](linked)
        with self.assertRaises(SystemExit) as c:
            BK["check_server_provider_linked"](unlinked)
        self.assertIn("xddx_drm_available", str(c.exception))
        text = (ROOT / "scripts/build_kernel.py").read_text()
        self.assertLess(text.index("check_server_link_names(kernel_defined, server_defined, server_objects)"),
                        text.index("server_keep = set("))
        self.assertLess(text.index("check_server_provider_linked(server_obj)"), text.index("objs.append(server_obj)"))

    def test_private_output_directory_option(self):
        help_text = sh(sys.executable, "-B", ROOT / "scripts/build_kernel.py", "--help").stdout
        self.assertIn("--out", help_text)
        self.assertIn("--modules-only", help_text)

    def test_the_module_stage_end_to_end_on_a_fixture_descriptor(self):
        """exports + schemas + versions + compile + link + checks + manifest, into a private directory;
        the loader's own validator (kmod_elf.c) accepts the result (see LoaderAgreement).
        fx-kmod K2: the port imports the kernel's one X server (library exports) instead of
        linking a private copy, and the descriptor compiles after the export table."""
        res = self.run_stage("stage_fixture")
        self.assertEqual([m.name for m in res["modules"]], ["CIRRUS.CKM"])
        out = OUT / "stage_fixture"
        for f in ("modules/CIRRUS.CKM", "modules/CIRRUS.dbg", "modules/exports.tsv", "modules/manifest.bin",
                  "kmod-generated/kmod_exports.c", "kmod-generated/kmod_schemas.c", "kmod-generated/kmod_versions.h",
                  "kmod-generated/kmod_manifest.c"):
            self.assertTrue((out / f).is_file(), f)
        # fx-xddxinteg round 4: the DDX module (its import set: test_kmod_exports.py RealTree).
        imports = res["modules"][0].imports
        self.assertIn("bootinfo_get", imports)   # round 5: the accessor, not g_boot
        self.assertNotIn("g_boot", imports)
        # fx-kmod K2: the server's names are imports now (xf86*, screenInfo, ...), the
        # kernel's names stay imports, and the module shrinks to its own code.
        self.assertIn("xf86Screens", imports)
        self.assertIn("klog", imports)
        self.assertIn("xserver", res["libraries"])
        self.assertLessEqual(set(res["libraries"]["xserver"]), set(imports))
        self.assertLess(res["modules"][0].ro_pages, 45)
        man = B.parse_manifest((out / "modules/manifest.bin").read_bytes())
        self.assertEqual([(d[3], d[12]) for d in man["devices"]], CIRRUS_DEVICES)
        self.assertEqual(B.parse_manifest((out / "modules/manifest.bin").read_bytes())["modules"][0]["name"], "CIRRUS.CKM")

    @staticmethod
    def run_stage(where):
        out = OUT / where
        shutil.rmtree(out, ignore_errors=True)
        fixture = OUT / "src" / "cirrus" / "module.c"   # fx-kmod K2: module.c compiles after the export table
        fixture.parent.mkdir(parents=True, exist_ok=True)
        fixture.write_text(CIRRUS_MODULE_FIXTURE)
        rel = Path("../../") / fixture.relative_to(ROOT)
        spec = [{"name": "CIRRUS.CKM", "class": "display",
                 "sources": ["drivers/video/cirrus/driver.c", "drivers/video/cirrus/ddx.c", rel.as_posix()],
                 "recipes": ["drivers/video/cirrus/build.py"]}]
        return BK["build_modules"](out, out / "obj", {"id": "t", "hex": "00000000", "version": "0.0.0", "full": "0.0.0",
                                                         "epoch": 0, "number": 0, "dirty": 1}, modules=spec)


# The DDX driver's matches[] in order with each record's framebuffer BAR byte
# (CKM_FB_BAR(1) = 2 for the Laguna GD5462/5464/5464BD, upstream lg_driver.c 492-499).
CIRRUS_DEVICES = [(0x0038, 0), (0x0040, 0), (0x004c, 0), (0x00a0, 0), (0x00a4, 0), (0x00a8, 0), (0x00ac, 0),
                  (0x00b8, 0), (0x00bc, 0), (0x00d0, 2), (0x00d4, 2), (0x00d5, 2), (0x00d6, 0)]

CIRRUS_MODULE_FIXTURE = r'''
/* A stand-in for drivers/video/cirrus/module.c (lane display) with the same declarations. */
#include <ciuki/kmod.h>
#include <ciuki/display_driver.h>
#if __has_include(<kmod_versions.h>)
#include <kmod_versions.h>
#else
#define KMOD_EXPORTS_VERSION 0
#define KMOD_LAYOUT_VERSION 0
#endif
extern const struct display_driver cirrus_driver;
void cirrus_module_exit(void);
static const struct ckm_provider provs[1] = { { CKM_DISPLAY, 0, &cirrus_driver } };
CKM_PROVIDER(cirrus, .index = 0, .class_id = CKM_DISPLAY, .id = "cirrus", .name = "Cirrus Logic GD54xx (X.Org DDX)",
             .attempt_files = { "accel.cfg" });
CKM_PCI_IDS(cirrus, CKM_PCI_ID(0, 0x1013, 0x0038, 3, 255), CKM_PCI_ID(0, 0x1013, 0x0040, 3, 255),
            CKM_PCI_ID(0, 0x1013, 0x004c, 3, 255), CKM_PCI_ID(0, 0x1013, 0x00a0, 3, 255),
            CKM_PCI_ID(0, 0x1013, 0x00a4, 3, 255), CKM_PCI_ID(0, 0x1013, 0x00a8, 3, 255),
            CKM_PCI_ID(0, 0x1013, 0x00ac, 3, 255), CKM_PCI_ID(0, 0x1013, 0x00b8, 3, 255),
            CKM_PCI_ID(0, 0x1013, 0x00bc, 3, 255), CKM_PCI_ID_BAR(0, 0x1013, 0x00d0, 3, 255, 1),
            CKM_PCI_ID_BAR(0, 0x1013, 0x00d4, 3, 255, 1), CKM_PCI_ID_BAR(0, 0x1013, 0x00d5, 3, 255, 1),
            CKM_PCI_ID(0, 0x1013, 0x00d6, 3, 255));
CKM_MODULE = { CKM_MAGIC, sizeof(struct ckm_module_info), CKM_CONTRACT, KMOD_EXPORTS_VERSION, KMOD_LAYOUT_VERSION,
               "CIRRUS.CKM", 0, cirrus_module_exit, 1, provs };
'''

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "%(elf)s"
const struct ckm_export kmod_exports[] = {
#include "fx_exports.inc"
};
const uint32_t kmod_exports_count = sizeof(kmod_exports) / sizeof(kmod_exports[0]);
const uint32_t kmod_exports_version = 0x%(ev)08xu, kmod_layout_version = 0x%(lv)08xu;
static bool exported_code(uint32_t a, void *c) { (void)c; return a >= 0x20000000u && a < 0x20100000u; }
static uint8_t *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
    uint8_t *b = aligned_alloc(16, (*n + 15) & ~(size_t)15);
    if (fread(b, 1, *n, f) != *n) exit(2);
    fclose(f);
    return b;
}
int main(int argc, char **argv)
{
    size_t n, mn;
    uint8_t *file = slurp(argv[1], &n), *man = slurp(argv[2], &mn);
    static struct kmod_elf e;
    struct kmod_error err;
    struct kmod_manifest m;
    if (!kmod_manifest_parse(man, mn, &m)) { puts("manifest parse failed"); return 1; }
    if (kmod_elf_check(file, (uint32_t)n, &e, &err)) { printf("check: %%s %%s\n", kmod_reason_name(err.reason), err.field); return 1; }
    if (e.ro_pages != m.modules[0].ro_pages || e.rw_pages != m.modules[0].rw_pages) { puts("layout differs from the manifest"); return 1; }
    if (kmod_elf_imports(&e, kmod_export_find, 0, 0, 0, &err)) { printf("imports: %%s %%s\n", kmod_reason_name(err.reason), err.symbol); return 1; }
    uint8_t *ro = aligned_alloc(4096, e.ro_pages * 4096u), *rw = e.rw_pages ? aligned_alloc(4096, e.rw_pages * 4096u) : 0;
    if (kmod_elf_place(&e, 0x01000000u, ro, 0xC8000000u, rw, kmod_export_find, 0, &err)) { printf("place: %%s\n", kmod_reason_name(err.reason)); return 1; }
    struct kmod_validate_ctx v = { .manifest = &m, .module = 0, .ro_va = 0x01000000u, .rw_va = 0xC8000000u, .ro_buf = ro,
        .schemas = kmod_schemas, .schema_count = kmod_schema_count, .class_schema = kmod_class_schema,
        .exports_version = kmod_exports_version, .layout_version = kmod_layout_version, .exported_code = exported_code };
    struct kmod_info_copy info;
    if (kmod_elf_validate(&e, &v, &info, &err)) { printf("validate: %%s %%s\n", kmod_reason_name(err.reason), err.field); return 1; }
    puts("agree");
    return 0;
}
'''


def build_harness(stage: Path, out: Path) -> Path:
    """The loader's check/imports/place/validate (core/kmod_elf.c, kmod_manifest.c) against the
    export table and schemas of a module stage."""
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    ex = B.read_exports_tsv(stage / "modules/exports.tsv")
    meta = ex.pop("")
    lines = [f'{{"{n}",(const void *)(uintptr_t)0x{0x20000000 + i * 16:x},0x{ex[n]["version"]:08x}u,{1 if ex[n]["kind"] == "code" else 2}}},'
             for i, n in enumerate(sorted(ex))]
    (out / "fx_exports.inc").write_text("\n".join(lines) + "\n")
    (out / "harness.c").write_text(HARNESS % {"elf": SRC / "core/kmod_elf.c", "ev": meta["kmod_exports_version"],
                                               "lv": meta["kmod_layout_version"]})
    sh("clang", "-std=c17", "-O1", "-g", "-Wall", "-I", SRC / "include", "-I", out, out / "harness.c",
       stage / "kmod-generated/kmod_schemas.c", SRC / "core/kmod_manifest.c", "-o", out / "harness")
    return out / "harness"


class LoaderAgreement(unittest.TestCase):
    """The loader's own code (core/kmod_elf.c, kmod_manifest.c) accepts what the build produces:
    check, imports, manifest parse, placement and the descriptor/schema/manifest validation."""

    @classmethod
    def setUpClass(cls):
        cls.out = OUT / "agree"
        cls.res = KernelBuildWiring.run_stage("agree_stage")
        stage = OUT / "agree_stage"
        build_harness(stage, cls.out)
        cls.stage = stage

    def run_harness(self, module: Path, manifest: Path):
        return subprocess.run([self.out / "harness", module, manifest], capture_output=True, text=True)

    def test_loader_accepts_the_built_module(self):
        r = self.run_harness(self.stage / "modules/CIRRUS.CKM", self.stage / "modules/manifest.bin")
        self.assertEqual((r.returncode, r.stdout.strip()), (0, "agree"), r.stdout + r.stderr)

    def test_loader_refuses_what_the_build_would_refuse(self):
        data = (self.stage / "modules/CIRRUS.CKM").read_bytes()
        for name, bad in (("wx", patch(data, ".text", flags=7)), ("rela", patch(data, ".rel.text", type=B.SHT_RELA)),
                          ("tls", patch(data, ".rodata", flags=B.SHF_ALLOC | B.SHF_TLS))):
            f = self.out / f"bad_{name}.ckm"
            f.write_bytes(bad)
            r = self.run_harness(f, self.stage / "modules/manifest.bin")
            self.assertNotEqual(r.returncode, 0, name)
            self.assertIn("check:", r.stdout)
            with self.assertRaises(B.ModuleError):
                B.module_layout(B.Elf(bad))

    def test_the_loader_parser_refuses_a_truncated_manifest(self):
        blob = (self.stage / "modules/manifest.bin").read_bytes()
        f = self.out / "short.bin"
        f.write_bytes(blob[:-4])
        r = self.run_harness(self.stage / "modules/CIRRUS.CKM", f)
        self.assertNotEqual(r.returncode, 0)


class RealModuleStage(unittest.TestCase):
    """The real display and add-in descriptors through the complete module stage."""

    def test_voodoo_private_initialization(self):
        # Exercise the actual module stage, not only the private library
        # helper: missing recipe integration would leave hardware/math
        # imports unresolved here. Reuse this class's server object cache.
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='voodoo-stage-', dir=OUT) as folder:
            out = Path(folder)
            spec = [m for m in BK['MODULES'] if m['name'] == 'VOODOO.CKM']
            BK['build_modules'](out, OUT / 'real_stage/obj',
                {'id':'t', 'hex':'00000000', 'version':'0.0.0', 'full':'0.0.0',
                 'epoch':0, 'number':0, 'dirty':1}, modules=spec)
            manifest = B.parse_manifest((out / 'modules/manifest.bin').read_bytes())
            self.assertEqual([(m['name'], m['class_id']) for m in manifest['modules']], [('VOODOO.CKM', 4)])
            names = subprocess.check_output(['llvm-nm', '-g', '--defined-only', out / 'modules/VOODOO.CKM'], text=True)
            self.assertEqual([line.split()[-1] for line in names.splitlines()], ['ckm_module'])

    @unittest.skipUnless((SRC / "drivers/video/cirrus/module.c").is_file(), "drivers/video/cirrus/module.c not written yet")
    def test_real_descriptor(self):
        # fx-kmod K2: the module stage on the real CIRRUS.CKM spec alone (every family's
        # real module goes through the loader in tests/host/test_kmod_built_modules.py,
        # on the canonical build's output).
        out = OUT / "real_stage"
        shutil.rmtree(out, ignore_errors=True)
        spec = [m for m in BK["MODULES"] if m["name"] == "CIRRUS.CKM"]
        BK["build_modules"](out, out / "obj", {"id": "t", "hex": "00000000", "version": "0.0.0", "full": "0.0.0",
                                                "epoch": 0, "number": 0, "dirty": 1}, modules=spec)
        man = B.parse_manifest((out / "modules/manifest.bin").read_bytes())
        self.assertEqual(man["modules"][0]["name"], "CIRRUS.CKM")
        self.assertEqual(man["modules"][0]["class_id"], 1)
        # fx-xddxinteg round 4: the real module.c's records, and the loader's own validation
        # (KM9 step 11: id, name, attempt files, BAR, matches[] in order) on the real module.
        self.assertEqual([(d[3], d[12]) for d in man["devices"]], CIRRUS_DEVICES)
        self.assertEqual(man["providers"][0]["name"], "Cirrus Logic GD54xx (X.Org DDX)")
        harness = build_harness(out, OUT / "real_agree")
        r = subprocess.run([harness, out / "modules/CIRRUS.CKM", out / "modules/manifest.bin"], capture_output=True, text=True)
        self.assertEqual((r.returncode, r.stdout.strip()), (0, "agree"), r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=1)
