"""fx-kmod KM4: the export, schema and type-graph generator (scripts/kmod_exports.py).

Fixtures are small headers compiled by the real target compiler (clang, i686),
never a Python re-implementation of C layout. The type-graph cases are the
ones docs/design/kernel-modules.md section 6 lists: an ops callback that gains
an argument, an enum value that changes, a member type that changes at the same
size and a schema-root change all change the version; renaming a parameter or
a typedef does not. The last class runs the generator on the real headers.

Run: python3 -B tests/host/test_kmod_exports.py   (scripts/test/host_kmod_tests.sh does, under the lock)
SPDX-License-Identifier: GPL-2.0-only
"""
import re
import runpy
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "scripts"))
import kmod_exports as K  # noqa: E402

OUT = ROOT / "build/host/kmod/build/tests/exports"
CFLAGS = ["--target=i686-unknown-elf", "-ffreestanding", "-fno-pic", "-std=c17", "-mno-sse", "-fno-builtin"]

BASE = r'''
#include <ciuki/ckm_export.h>
typedef unsigned int u32;
typedef struct { int pa; int pb; } pair_t;
struct opaque;
enum color { RED, GREEN = 5 };
struct inner { int a; char b[3]; };
struct node { struct node *next; int value; };
struct sub { void (*fn)(int); const char *label; };
struct CKM_SCHEMA(CKM_DISPLAY) drv {
    const char *id, *name;
    const struct inner *tbl CKM_COUNTED_BY(ntbl);
    u32 ntbl, bar;
    int (*probe)(const struct inner *, enum color);
    const char *files[2];
    const struct sub *subops;
    pair_t pr;
    struct { int p; int q; } anon_named;
    struct { int r; };
};
CKM_EXPORT int exp_fn(struct drv *o, const struct inner *i, int count);
CKM_EXPORT int exp_node(struct node *n, struct opaque *op);
CKM_EXPORT extern const struct inner exp_table[4];
CKM_EXPORT_AS(foo) void real_foo(int);
void foo(int);
CKM_EXPORT_RETAINS(tbl, tbl_release) int tbl_add(void (*cb)(void *), void *ctx);
CKM_EXPORT void tbl_release(void *);
unsigned tbl_references(unsigned lo, unsigned hi);
struct ckm_module_info { int a; };
struct ckm_provider { const void *ops; };
'''


def analyse(header: str, name: str = "t", libc=frozenset()):
    d = OUT / name
    d.mkdir(parents=True, exist_ok=True)
    (d / "api.h").write_text(header)
    unit = K.SCAN_PRELUDE + K.UNIT_PRELUDE + f'#include "{(d / "api.h").resolve()}"\n'
    return K.analyse(unit, ROOT, CFLAGS, ["-I", str(K.SRC / "include")], d / "w", set(libc))


def version(header: str, symbol: str, name: str = "t") -> int:
    return analyse(header, name)["exports"][symbol]["version"]


class TypeGraphVersions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.base = analyse(BASE, "base")

    def changed(self, old: str, new: str, symbol: str = "exp_fn", expect: bool = True):
        self.assertEqual(BASE.count(old), 1, old)
        v = version(BASE.replace(old, new), symbol, "variant")
        if expect:
            self.assertNotEqual(v, self.base["exports"][symbol]["version"], f"{old!r} -> {new!r} must change {symbol}")
        else:
            self.assertEqual(v, self.base["exports"][symbol]["version"], f"{old!r} -> {new!r} must not change {symbol}")

    def test_callback_gains_an_argument(self):
        # a function-pointer member of a reached record: same size, same offset
        self.changed("int (*probe)(const struct inner *, enum color);",
                     "int (*probe)(const struct inner *, enum color, int);")

    def test_enum_value_changes(self):
        self.changed("GREEN = 5", "GREEN = 6")

    def test_member_type_changes_at_the_same_size(self):
        self.changed("struct inner { int a; char b[3]; };", "struct inner { unsigned a; char b[3]; };")

    def test_return_and_parameter_types(self):
        self.changed("int exp_fn(struct drv *o,", "long exp_fn(struct drv *o,")
        self.changed("const struct inner *i, int count)", "const struct inner *i, unsigned count)")

    def test_member_added_offset_array_extent_bitfield(self):
        self.changed("int a; char b[3]; };", "int a; char b[4]; };")
        self.changed("struct inner { int a;", "struct inner { char pad; int a;")
        self.changed("struct node { struct node *next; int value; };", "struct node { struct node *next; int value; int more; };",
                     "exp_node")

    def test_schema_root_change_changes_the_layout_version(self):
        other = analyse(BASE.replace("u32 ntbl, bar;", "u32 ntbl, bar, extra;"), "variant")
        self.assertNotEqual(other["layout_version"], self.base["layout_version"])
        self.assertNotEqual(other["exports_version"], self.base["exports_version"] ^ 0xFFFFFFFF)   # smoke: both defined
        self.assertNotEqual(version(BASE.replace("u32 ntbl, bar;", "u32 ntbl, bar, extra;"), "exp_fn", "variant"),
                            self.base["exports"]["exp_fn"]["version"])      # the root is reached through exp_fn

    def test_renaming_a_parameter_or_a_typedef_does_not_change_it(self):
        self.changed("int exp_fn(struct drv *o, const struct inner *i, int count);",
                     "int exp_fn(struct drv *renamed, const struct inner *other, int n);", expect=False)
        self.changed("typedef unsigned int u32;", "typedef unsigned int u32_renamed;\n#define u32 u32_renamed", expect=False)
        self.changed("typedef struct { int pa; int pb; } pair_t;", "typedef struct { int pa; int pb; } pair_alias_t;\n"
                     "#define pair_t pair_alias_t", expect=False)

    def test_a_typedef_that_changes_its_target_does_change_it(self):
        self.changed("typedef unsigned int u32;", "typedef unsigned short u32;")

    def test_calling_convention_and_noreturn_are_part_of_the_type(self):
        self.changed("CKM_EXPORT int exp_fn(", "CKM_EXPORT __attribute__((regparm(2))) int exp_fn(")
        self.changed("CKM_EXPORT int exp_fn(", "CKM_EXPORT __attribute__((noreturn)) int exp_fn(")

    def test_variadic_flag(self):
        self.changed("const struct inner *i, int count)", "const struct inner *i, int count, ...)")

    def test_opaque_struct_is_by_tag_only(self):
        # `struct opaque` is never defined: only its tag is hashed
        self.changed("struct opaque *op", "struct other_opaque *op", "exp_node")
        v = version(BASE + "\nstruct unrelated { int x; };\n", "exp_node", "variant")
        self.assertEqual(v, self.base["exports"]["exp_node"]["version"])

    def test_self_referential_records_terminate(self):
        self.assertIn("exp_node", self.base["exports"])

    def test_object_export_version_covers_its_type(self):
        self.changed("extern const struct inner exp_table[4];", "extern const struct inner exp_table[8];", "exp_table")

    def test_comments_and_declaration_order_are_not_hashed(self):
        shuffled = BASE.replace("CKM_EXPORT void tbl_release(void *);", "").replace(
            "unsigned tbl_references(unsigned lo, unsigned hi);",
            "unsigned tbl_references(unsigned lo, unsigned hi);\n/* a comment */\nCKM_EXPORT void tbl_release(void *);")
        self.assertEqual(version(shuffled, "exp_fn", "variant"), self.base["exports"]["exp_fn"]["version"])
        self.assertEqual(version(shuffled, "tbl_release", "variant"), self.base["exports"]["tbl_release"]["version"])

    def test_export_as_takes_the_version_of_the_imported_name(self):
        e = self.base["exports"]["foo"]
        self.assertEqual((e["target"], e["kind"]), ("real_foo", "code"))
        changed = BASE.replace("void foo(int);", "void foo(long);")
        self.assertNotEqual(version(changed, "foo", "variant"), e["version"])

    def test_the_exports_version_covers_every_pair(self):
        other = analyse(BASE.replace("GREEN = 5", "GREEN = 6"), "variant")
        self.assertNotEqual(other["exports_version"], self.base["exports_version"])


class Tables(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.res = analyse(BASE, "tables", libc={"memcpy", "__udivdi3", "__stack_chk_guard"})

    def test_names_are_sorted_and_unique(self):
        c = K.render_exports_c(self.res)
        names = re.findall(r'^\s+\{ "([^"]+)", kx_', c, re.M)
        self.assertEqual(names, sorted(names))
        self.assertEqual(len(names), len(set(names)))
        self.assertIn("const uint32_t kmod_exports_count = %du;" % len(names), c)
        tsv = K.parse_tsv(K.render_tsv(self.res))
        meta = tsv.pop("")
        self.assertEqual(sorted(tsv), names)
        self.assertEqual(meta["kmod_exports_version"], self.res["exports_version"])

    def test_the_libc_set_is_exported_with_synthesized_prototypes(self):
        for name in ("memcpy", "__udivdi3"):
            self.assertIn(name, self.res["exports"])
        self.assertEqual(self.res["exports"]["__stack_chk_guard"]["kind"], "data")

    def test_replacement_symbols_are_not_exported_under_their_own_name(self):
        self.assertNotIn("real_foo", self.res["exports"])
        c = K.render_exports_c(self.res)
        self.assertRegex(c, r'extern char kx_\d+\[\] __asm__\("real_foo"\);')

    def test_output_is_deterministic(self):
        again = analyse(BASE, "tables2", libc={"memcpy", "__udivdi3", "__stack_chk_guard"})
        self.assertEqual(K.render_exports_c(again), K.render_exports_c(self.res))
        self.assertEqual(K.render_schemas_c(again), K.render_schemas_c(self.res))

    def test_mutable_data_exports_need_a_reviewed_name(self):
        with self.assertRaises(K.ExportError):
            analyse(BASE + "\nCKM_EXPORT extern int g_mutable_thing;\n", "bad_data")
        # const data is fine; the reviewed names are accepted
        analyse(BASE + "\nCKM_EXPORT extern const int g_read_only;\n", "ok_data")

    def test_retains_needs_a_scanner_and_an_exported_release(self):
        with self.assertRaises(K.ExportError):
            analyse(BASE.replace("unsigned tbl_references(unsigned lo, unsigned hi);", ""), "no_scanner")
        with self.assertRaises(K.ExportError):
            analyse(BASE.replace("CKM_EXPORT void tbl_release(void *);", "void tbl_release(void *);"), "no_release")
        ok = analyse(BASE.replace("tbl_release)", "none)"), "none_release")
        self.assertEqual(ok["exports"]["tbl_add"]["retains"], ("tbl", "none"))

    def test_marker_header_drift_is_detected(self):
        bad = OUT / "ckm_export_bad.h"
        OUT.mkdir(parents=True, exist_ok=True)
        bad.write_text("#define CKM_EXPORT\n")
        with self.assertRaises(K.ExportError):
            K.check_marker_header(bad)
        K.check_marker_header(K.SRC / "include/ciuki/ckm_export.h")


class Schemas(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.res = analyse(BASE, "schemas")
        cls.root = cls.res["schemas"][0]
        cls.fields = {f["name"]: f for f in cls.root["fields"]}

    def test_roots_and_class_table(self):
        self.assertEqual(self.root["name"], "drv")
        self.assertEqual(self.res["classes"], {1: 0})
        self.assertIn("CKM_SCHEMA_NONE,\n    0u,\n    CKM_SCHEMA_NONE,\n    CKM_SCHEMA_NONE,", K.render_schemas_c(self.res))

    def test_pointer_kinds(self):
        f = self.fields
        self.assertEqual(f["id"]["kind"], K.FIELD_STRING)
        self.assertEqual(f["probe"]["kind"], K.FIELD_CODE)
        self.assertEqual(f["subops"]["kind"], K.FIELD_DATA)
        self.assertNotEqual(f["subops"]["schema"], K.SCHEMA_NONE)      # nested: struct sub holds code and string pointers
        self.assertEqual(self.res["schemas"][f["subops"]["schema"]]["name"], "sub")

    def test_counted_array(self):
        t = self.fields["tbl"]
        self.assertEqual((t["kind"], t["elem"], t["count_size"]), (K.FIELD_ARRAY, 8, 4))
        self.assertEqual(t["count_off"], self.fields["ntbl"]["offset"])
        self.assertEqual(t["schema"], K.SCHEMA_NONE)                   # struct inner holds no pointer

    def test_inline_pointer_arrays_are_one_field_per_element(self):
        self.assertEqual([n for n in self.fields if n.startswith("files")], ["files[0]", "files[1]"])
        self.assertEqual(self.fields["files[1]"]["offset"], self.fields["files[0]"]["offset"] + 4)

    def test_u32_members_of_the_root_only(self):
        """The loader's manifest agreement (KM9 step 11) looks these up by name."""
        for name in ("ntbl", "bar", "r"):          # r: a member of an anonymous struct
            self.assertEqual(self.fields[name]["kind"], K.FIELD_U32, name)
            self.assertEqual((self.fields[name]["elem"], self.fields[name]["schema"]), (4, K.SCHEMA_NONE))
        nested = {f["name"]: f for f in self.res["schemas"][1]["fields"]}
        self.assertFalse([n for n, f in nested.items() if f["kind"] == K.FIELD_U32])
        self.assertNotIn("pr", self.fields)         # a record member is not a 4-byte integer

    def test_fields_are_in_offset_order(self):
        offs = [f["offset"] for f in self.root["fields"]]
        self.assertEqual(offs, sorted(offs))

    def test_untyped_pointers_are_refused(self):
        with self.assertRaises(K.ExportError):
            analyse(BASE.replace("u32 ntbl, bar;", "u32 ntbl, bar;\n    void *context;"), "void_ptr")

    def test_schema_depth_is_bounded(self):
        chain = "".join(f"struct l{i} {{ const struct l{i + 1} *next; }};\n" for i in range(1, 6)) + "struct l6 { int (*f)(void); };\n"
        deep = BASE.replace("struct sub {", "".join(f"struct l{i};\n" for i in range(1, 7)) + chain + "struct sub {").replace(
            "const struct sub *subops;", "const struct sub *subops;\n const struct l1 *chain;")
        with self.assertRaises(K.ExportError):
            analyse(deep, "deep")


LIB_C = r'''
int lib_code(int x) { return x + 1; }
const int lib_table[2] = { 1, 2 };
int lib_mutable = 3;
int lib_unused(void) { return 0; }
'''


class LibraryExports(unittest.TestCase):
    """fx-kmod K2: a shared layer the kernel links once (the X server, the Linux DRM layer)
    exports exactly the names the modules import, versioned over its interface headers."""

    @classmethod
    def setUpClass(cls):
        import subprocess
        cls.dir = OUT / "library"
        (cls.dir / "inc").mkdir(parents=True, exist_ok=True)
        (cls.dir / "lib.c").write_text(LIB_C)
        (cls.dir / "inc/lib.h").write_text("int lib_code(int);\n")
        cls.obj = cls.dir / "lib.o"
        subprocess.run(["clang", *CFLAGS, "-c", str(cls.dir / "lib.c"), "-o", str(cls.obj)], check=True)

    def spec(self, name="lib"):
        return {"name": name, "objects": [self.obj], "interface": [self.dir / "inc"], "flags": ["-DX=1"]}

    def test_only_imported_names_with_kinds(self):
        out = K.library_exports([self.spec()], {"lib_code", "lib_table", "not_defined"})
        self.assertEqual(len(out), 1)
        ex = out[0]["exports"]
        self.assertEqual(sorted(ex), ["lib_code", "lib_table"])        # never an unused definition
        self.assertEqual((ex["lib_code"]["kind"], ex["lib_table"]["kind"]), ("code", "data"))

    def test_mutable_data_needs_review(self):
        with self.assertRaises(K.ExportError) as c:
            K.library_exports([self.spec()], {"lib_mutable"})
        self.assertIn("lib_mutable", str(c.exception))
        saved = dict(K.LIBRARY_REVIEWED_DATA)
        try:
            K.LIBRARY_REVIEWED_DATA["lib"] = {"lib_mutable"}
            self.assertIn("lib_mutable", K.library_exports([self.spec()], {"lib_mutable"})[0]["exports"])
        finally:
            K.LIBRARY_REVIEWED_DATA.clear(); K.LIBRARY_REVIEWED_DATA.update(saved)

    def test_first_library_wins_a_name(self):
        out = K.library_exports([self.spec("one"), self.spec("two")], {"lib_code"})
        self.assertEqual([sorted(lib["exports"]) for lib in out], [["lib_code"], []])

    def test_interface_change_changes_every_version(self):
        before = K.library_exports([self.spec()], {"lib_code", "lib_table"})[0]
        header = self.dir / "inc/lib.h"
        old = header.read_text()
        try:
            header.write_text(old + "int lib_more(void);\n")
            after = K.library_exports([self.spec()], {"lib_code", "lib_table"})[0]
        finally:
            header.write_text(old)
        self.assertNotEqual(before["basis"], after["basis"])
        for n in ("lib_code", "lib_table"):
            self.assertNotEqual(before["exports"][n]["version"], after["exports"][n]["version"], n)
        flags = dict(self.spec(), flags=["-DX=2"])
        self.assertNotEqual(K.interface_basis(flags), before["basis"])   # the compile flags count too
        self.assertEqual(K.library_exports([self.spec()], {"lib_code"})[0]["exports"]["lib_code"]["version"],
                         before["exports"]["lib_code"]["version"])       # reproducible


class RealTree(unittest.TestCase):
    """The generator on the real kernel headers and the real marker set."""

    @classmethod
    def setUpClass(cls):
        cflags, libc = K.default_cflags()
        cls.res = K.generate(OUT / "real", OUT / "real/exports.tsv", cflags, ["-I", str(K.SRC / "include")], libc,
                             work=OUT / "real/w")

    def test_cirrus_imports_are_exported(self):
        # fx-xddxinteg round 4: CIRRUS.CKM is the X.Org Cirrus DDX (driver.c, ddx.c, module.c and
        # the combined port object), measured from the built module (test_kmod_build.py: 53 imports).
        # fx-xddxinteg round 5: the boot record through the read-only accessor bootinfo_get, not g_boot.
        cirrus = """__divdi3 __stack_chk_fail __stack_chk_guard __udivdi3 bootinfo_get display_accel_disabled
        display_driver_select display_pixel_mismatch dos_video_firmware_mode dos_video_hardware_mode fbdev_accel_probe
        fbdev_get framebuffer_write_drain cpu_tsc_available ktime_ticks ktime_tsc_per_ms klog kpreempt_point ktime_cycles ledger_move
        memcmp memcpy memmove memset native_layout_active pci_count pci_get pmm_alloc_normal_run pmm_free
        pmm_free_owned registry_activate registry_claim registry_get registry_quarantine registry_quiesce
        registry_release registry_valid strlen udelay vfs_close vfs_commit vfs_open vfs_stat vfs_table_destroy
        vfs_table_init vfs_truncate vfs_write vmm_cache_alias_ok vmm_release_mmio vmm_replace_framebuffer
        vmm_replace_mmio vmm_reserve_mmio vmm_revoke_mmio""".split()
        self.assertEqual(len(cirrus), 53)
        self.assertEqual([n for n in cirrus if n not in self.res["exports"]], [])
        # fx-kmod K2: the 64-bit tick and calibration words are read through accessors (a module
        # reading them as two loads could tear); the data itself is no longer exported.
        for name in ("g_ticks", "g_tsc_per_ms", "g_cpu_tsc"):
            self.assertNotIn(name, self.res["exports"])
            self.assertNotIn(name, K.REVIEWED_DATA)
        for name in ("ktime_ticks", "ktime_tsc_per_ms", "cpu_tsc_available"):
            self.assertEqual(self.res["exports"][name]["kind"], "code", name)
        # KM4 prefers an accessor to a mutable data export: g_boot is not exported, bootinfo_get is a function.
        self.assertNotIn("g_boot", K.REVIEWED_DATA)
        self.assertNotIn("g_boot", self.res["exports"])
        self.assertEqual(self.res["exports"]["bootinfo_get"]["kind"], "code")

    def test_libc_set_and_checked_frees(self):
        _, libc = K.default_cflags()
        self.assertEqual([n for n in libc if n not in self.res["exports"]], [])
        self.assertEqual(self.res["exports"]["kfree"]["target"], "kmod_checked_kfree")
        self.assertEqual(self.res["exports"]["pmm_free_owned"]["target"], "kmod_checked_pmm_free_owned")
        self.assertNotIn("kmod_checked_kfree", self.res["exports"])

    def test_graphics_wait_point_is_exported(self):
        # fx-kstall: loadable hardware owners must reach the presenter's
        # audited scheduling boundary, without importing mutable CPU data.
        self.assertEqual(self.res["exports"]["fbdev_hw_wait_point"]["kind"], "code")
        self.assertNotIn("g_tsc_per_ms", self.res["exports"])

    def test_presenter_stop_authority_is_exported(self):
        for name in ("fbdev_stop_task", "fbdev_change_stopping"):
            self.assertEqual(self.res["exports"][name]["kind"], "code")
            self.assertIsNone(self.res["exports"][name]["retains"])

    def test_registry_aperture_services_are_exported_without_retained_callbacks(self):
        for name in ("registry_replace_mmio", "registry_mmio_view_open",
                     "registry_mmio_view_valid", "registry_mmio_view_close",
                     "fbdev_change_take_aperture", "fbdev_aperture_quiesce", "fbdev_aperture_restore"):
            entry = self.res["exports"][name]
            self.assertEqual(entry["kind"], "code", name)
            self.assertIsNone(entry["retains"], name)

    def test_intel_display_owner_imports_are_exported(self):
        # fx-intelops round 11 (lead decision 1 of R10.8): INTEL.CKM's i810/i815 DDX owner
        # (intelddx/owner.c) runs fbdev's change transaction and the i81x GTT handover; its i810 3D
        # owner (i810/i8103d_owner.c) reads the native engine's GTT backing.
        ex = self.res["exports"]
        for name in ("fbdev_change_begin", "fbdev_change_commit", "fbdev_change_end",
                     "ciuki_agp_i81x_handover_end", "i810_gtt_region"):
            self.assertEqual(ex[name]["kind"], "code", name)
            self.assertIsNone(ex[name]["retains"], name)
        # begin keeps the owner's context and callbacks until a successful end (KM10.7).
        self.assertEqual(ex["ciuki_agp_i81x_handover_begin"]["kind"], "code")
        self.assertEqual(ex["ciuki_agp_i81x_handover_begin"]["retains"],
                         ("ciuki_agp_i81x", "ciuki_agp_i81x_handover_end"))
        self.assertIn("ciuki_agp_i81x_references", self.res["scanners"])

    def test_retains_registrations_are_paired(self):
        ex = self.res["exports"]
        for name, (table, release) in {n: e["retains"] for n, e in ex.items() if e["retains"]}.items():
            self.assertIn(f"{table}_references", self.res["scanners"], name)
            self.assertTrue(release == "none" or release in ex, name)
        for name in ("irq_chain_add", "ktimer_arm", "task_create_kernel", "kwork_queue", "hangdiag_display_reporter",
                     "gameport_admit_borrowed", "kwork_latch_raise", "fbdev_native_publish"):
            self.assertIsNotNone(ex[name]["retains"], name)
        # fx-irqchain round 2: a module's work latch is retained by the kwork table and released by
        # the cancel-and-wait; the cancel and the flush are plain exports.
        self.assertEqual(ex["kwork_latch_raise"]["retains"], ("kwork", "kwork_latch_cancel_sync"))
        for name in ("kwork_latch_cancel", "kwork_latch_flush", "kwork_latch_cancel_sync"):
            self.assertIn(name, ex)
            self.assertIsNone(ex[name]["retains"], name)
        self.assertEqual(ex["fbdev_native_publish"]["retains"], ("fbdev_native", "fbdev_native_withdraw"))
        # One retained KMS ownership record for every Linux DRM provider.
        self.assertEqual(ex["fbdev_native_attach"]["retains"], ("fbdev_native", "fbdev_native_withdraw"))
        self.assertNotIn("display_kms_scanout_register", ex)
        self.assertNotIn("display_kms_scanout_unregister", ex)
        self.assertEqual(ex["display_kms_register"]["retains"], ("display_slot", "display_kms_unregister"))

    def test_addin_schema_matches_the_loader_contract(self):
        root = self.res["schemas"][self.res["classes"][K.CLASS_VALUES["CKM_ADDIN"]]]
        self.assertEqual(root["name"], "display_addin")
        fields = {f["name"]: f for f in root["fields"]}
        for name in ("bind", "query", "stop", "call", "process_exit", "display_event", "power_down", "user_fault",
                     "user_step", "user_access"):
            self.assertEqual(fields[name]["kind"], K.FIELD_CODE, name)
        self.assertEqual(fields["matches"]["kind"], K.FIELD_ARRAY)
        self.assertEqual(fields["matches"]["elem"], 6)
        self.assertEqual(fields["matches"]["count_size"], 4)

    def test_display_schema_matches_the_loader_contract(self):
        root = self.res["schemas"][self.res["classes"][K.CLASS_VALUES["CKM_DISPLAY"]]]
        self.assertEqual(root["name"], "display_driver")
        names = {f["name"]: f for f in root["fields"]}
        for key, kind in (("id", K.FIELD_STRING), ("name", K.FIELD_STRING), ("matches", K.FIELD_ARRAY),
                          ("attempt_files[0]", K.FIELD_STRING), ("attempt_files[2]", K.FIELD_STRING),
                          ("attempt_3d_mask", K.FIELD_U32), ("framebuffer_bar", K.FIELD_U32), ("match_count", K.FIELD_U32),
                          ("probe", K.FIELD_CODE)):
            self.assertEqual(names[key]["kind"], kind, key)
        self.assertEqual((names["matches"]["elem"], names["matches"]["count_size"]), (6, 4))
        self.assertEqual(set(self.res["classes"]), {K.CLASS_VALUES["CKM_DISPLAY"], K.CLASS_VALUES["CKM_ADDIN"]})

    def test_only_marked_symbols_resolve(self):
        # Not marked: invisible to modules (KM4). (fx-kmod K2 marked kmalloc for the family modules.)
        self.assertNotIn("kheap_in_use", self.res["exports"])
        self.assertNotIn("pmm_init", self.res["exports"])
        self.assertNotIn("vmm_init", self.res["exports"])
        self.assertIn("kmalloc", self.res["exports"])

    def test_generated_units_compile_with_the_kernel_flags(self):
        import subprocess
        for unit in ("kmod_exports.c", "kmod_schemas.c"):
            r = subprocess.run(["clang", *K.default_cflags()[0], "-I", str(K.SRC / "include"), "-c",
                                str(OUT / "real" / unit), "-o", str(OUT / "real" / (unit + ".o"))], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
        self.assertRegex((OUT / "real/kmod_versions.h").read_text(), r"KMOD_EXPORTS_VERSION 0x[0-9a-f]{8}u")


if __name__ == "__main__":
    unittest.main(verbosity=1)
