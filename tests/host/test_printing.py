"""G31 shared native spool and production Printers UI host tests."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import hashlib
import json
import os
import runpy
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class PrintingTests(unittest.TestCase):
    def run_case(self, ui):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="printing-", dir=parent) as scratch:
            sources = ["tests/host/desktop/printers_test.c" if ui else "tests/host/printing_test.c", "apps/libprint/print.c"]
            if ui:
                sources += ["apps/files/model.c", "apps/libprint/render.c", "apps/libprint/dialog.c", "apps/accessories/acc.c", "apps/accessories/viewer_model.c", "apps/accessories/viewer_stb.c"]
                sources += ["apps/libprint/pointprint_connect.c", "apps/libprint/pointprint_native.c",
                            "apps/libprint/pointprint.c", "apps/libprint/pointprint_package.c",
                            "apps/libprint/pointprint_binary.c", "sdk/pe/pe.c", "sdk/win16/ne/ne.c", "src/kernel/lib/sha256.c"]
                sources += ["apps/libprint/pointprint_" + name + ".c" for name in
                            ("local", "inf", "media", "cab", "copy", "stage", "package_stage", "package_native", "store", "install", "client")]
                sources += ["apps/logon/logon_proto.c"]   # continuation 17: the installer broker client
                sources += ["apps/libprint/nwcred.c", "apps/libprint/netprint_netware.c", "apps/libprint/netprint_order.c",
                            "apps/libprint/pointprint_ncp.c", "apps/libprint/pointprint_ncp_ipx.c", "apps/libprint/pointprint_ncp_login.c",
                            "apps/libprint/pointprint_ncp_sign.c", "apps/libprint/pointprint_ipx_sock.c"]   # continuation 21: Enter Network Password for NetWare
                sources += ["apps/libprint/netprint_nds.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds.c", "apps/libprint/pointprint_nds_conn.c", "apps/libprint/pointprint_nds_login.c",
                            "apps/libprint/pointprint_nds_auth.c"]   # fx-pointprint c25: Service for NDS behind the NetWare provider
                sources += ["third_party/bearssl/src/" + n for n in ("int/i31_add.c", "int/i31_bitlen.c", "int/i31_decmod.c", "int/i31_decode.c", "int/i31_decred.c", "int/i31_encode.c", "int/i31_fmont.c",
                    "int/i31_iszero.c", "int/i31_modpow.c", "int/i31_montmul.c", "int/i31_mulacc.c", "int/i31_muladd.c", "int/i31_ninv31.c", "int/i31_reduce.c", "int/i31_rshift.c",
                    "int/i31_sub.c", "int/i31_tmont.c", "int/i32_div32.c", "int/i31_moddiv.c", "codec/dec32be.c", "codec/enc32be.c", "codec/ccopy.c")]
                sources += ["apps/libprint/pointprint_kwaj.c"] + ["sdk/win32/lz32/mspack/" + name + ".c" for name in
                            ("kwajd", "lzssd", "mszipd")]
                sources += ["sdk/win32/lz32/mspack/lzxd.c"] + ["sdk/libzip/" + name + ".c" for name in
                            ("inflate", "inftrees", "inffast", "zutil", "adler32", "crc32")]
                sources += ["apps/libdeskui/" + s + ".c" for s in ("draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon")]
                sources += ["apps/desktop/compositor.c", "apps/desktop/theme.c", "apps/desktop/protocol.c"]
                sources += ["apps/w32srv/"+n+".c" for n in ("registry","storage","defaults","directory","protocol","posix_io")]
            else:
                sources += ["apps/libprint/render.c"]
            binary = Path(scratch) / "printing"
            flags = ["clang", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-pthread", "-I", str(ROOT / "src/kernel/include")]
            if ui:
                flags += ["-I", str(ROOT / "sdk/win32/include")]
                flags += ["-DHAVE_INTTYPES_H=1", "-I", str(ROOT / "sdk/win32/lz32/mspack")]
                flags += ["-I", str(ROOT / "third_party/bearssl/inc"), "-I", str(ROOT / "third_party/bearssl/src"), "-Wno-sign-compare", "-Wno-implicit-fallthrough"]
            env = dict(os.environ, TMPDIR=scratch)
            if ui:
                env.setdefault('CIUKI_PR_FRAMES', str(Path(scratch)/'frames'))
                Path(env['CIUKI_PR_FRAMES']).mkdir(parents=True,exist_ok=True)
                media = Path(scratch)/'media'; (media/'disk').mkdir(parents=True)
                vectors = runpy.run_path(str(ROOT/'tests/host/net/pointprint_binary_cases.py'))
                (media/'disk'/'SOURCE.DLL').write_bytes(vectors['ne']())
                vectors = runpy.run_path(str(ROOT/'tests/host/net/pointprint_media_cases.py'))
                (media/'Printer.INF').write_bytes(vectors['media_inf']().replace(b'Authored Printer', b'Authored Laser Printer'))
                env['CIUKI_PR_MEDIA'] = str(media/'Printer.INF')
            if not ui:
                flags.append("-Wl,--wrap=open")  # printing_test.c counts the library's opens
            subprocess.run([*flags, *(str(ROOT / s) for s in sources), "-o", str(binary)], check=True, env=env)
            result=subprocess.run([str(binary)], env=env)
            if ui:
                expected=json.loads((ROOT/'tests/host/desktop/cxsmb-printer-goldens.json').read_text())
                actual={name:hashlib.sha256((Path(env['CIUKI_PR_FRAMES'])/(name+'.xrgb')).read_bytes()).hexdigest() for name in expected}
                self.assertEqual(actual,expected)
            result.check_returncode()
    def test_user_connections(self):
        """fx-pointprint continuation 19: per-user printer connections over the production libprint, machine folder unwritable."""
        import shutil
        scratch = Path(tempfile.mkdtemp(prefix="cpc-", dir="/tmp"))   # short: the profile root is limited to 96 bytes
        try:
            machine = scratch / "spool"; profiles = scratch / "profiles"
            machine.mkdir(); (profiles / "alice").mkdir(parents=True); (profiles / "bob").mkdir()
            binary = scratch / "connections-test"
            flags = ["clang", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                     "-fno-sanitize-recover=undefined", "-pthread", "-I", str(ROOT / "src/kernel/include"),
                     f'-DCP_ROOT="{machine}"', f'-DCP_PROFILES="{profiles}/"']
            sources = ["tests/host/print_connections_test.c", "apps/libprint/print.c", "apps/libprint/render.c"]
            subprocess.run([*flags, *(str(ROOT / s) for s in sources), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env=dict(os.environ, TMPDIR=str(scratch)), timeout=300)
        finally:
            os.chmod(scratch / "spool", 0o755) if (scratch / "spool").exists() else None
            shutil.rmtree(scratch, ignore_errors=True)
    def spool_wait(self, spool_source):
        """Build apps/printers/spool.c (or a given source) over libprint, in a scratch queue."""
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="spool-wait-", dir=parent) as scratch:
            shim = Path(scratch) / "shim/ciuki"
            shim.mkdir(parents=True)
            # The target header's declarations; ciuki/abi.h itself collides with the host's signal.h.
            (shim / "channel.h").write_text("#include <stdint.h>\n"
                                            "struct ciuki_timespec { int64_t tv_sec; int32_t tv_nsec; uint32_t reserved; };\n"
                                            "int ciuki_wait_word(uint32_t *,uint32_t,const struct ciuki_timespec *,int);\n"
                                            "int ciuki_wake_word(uint32_t *,uint32_t);\n")
            binary = Path(scratch) / "spool-wait"
            root = Path(scratch) / "spool"
            subprocess.run(["clang", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-pthread",
                            f'-DCP_ROOT="{root}"', "-DCP_RETRY_MS=300u", "-DCP_IDLE_RESCAN_MS=1000u", "-Dmain=printspool_main",
                            "-Wl,--wrap=opendir", "-Wl,--wrap=closedir", "-Wl,--wrap=kill", "-Wl,--wrap=fsync",
                            "-I", str(Path(scratch) / "shim"), "-I", str(ROOT / "src/kernel/include"),
                            str(spool_source), str(ROOT / "apps/libprint/print.c"),
                            str(ROOT / "tests/host/print_spool_wait_test.c"), "-o", str(binary)],
                           check=True, env=dict(os.environ, TMPDIR=scratch))
            return subprocess.run([str(binary)], env=dict(os.environ, TMPDIR=scratch), timeout=60,
                                  capture_output=True, text=True)
    def test_spool_waits_for_jobs(self):
        # The test scales the intervals; production keeps the 15 s retry and the 60 s safety rescan.
        header = (ROOT / "apps/libprint/print.h").read_text()
        self.assertIn("#define CP_RETRY_MS 15000u", header)
        self.assertIn("#define CP_IDLE_RESCAN_MS 60000u", header)
        result = self.spool_wait(ROOT / "apps/printers/spool.c")
        print(result.stdout, result.stderr)
        self.assertEqual(result.returncode, 0)
    def test_spool_and_drivers(self):
        self.run_case(False)
    def test_printers_ui(self):
        self.run_case(True)
if __name__ == "__main__":
    unittest.main()
