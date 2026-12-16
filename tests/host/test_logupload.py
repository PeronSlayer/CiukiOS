"""fx-logupload: endpoint HTTP double behind an injected HTTPS transport."""
# SPDX-License-Identifier: MIT
import email.parser
import email.policy
import importlib.util
import io
import http.server
import os
from pathlib import Path
import runpy
import socket
import subprocess
import tempfile
import threading
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]


class LogUploadTarget(unittest.TestCase):
    def test_stack_frames(self):
        """Generate i686 code: syntax-only and native host builds miss guest frames."""
        sysroot = Path(os.environ.get("CIUKI_LOGUPLOAD_SYSROOT", ROOT / "build/tools/ciuki-sdk/sysroot"))
        self.assertTrue((sysroot / "include/reent.h").is_file(),
                        "prepared SDK headers required; CIUKI_LOGUPLOAD_SYSROOT may select a read-only SDK")
        flags = runpy.run_path(str(ROOT / "sdk/build_sdk.py"))["flags"]()
        self.assertIn("--target=i686-unknown-elf", flags)
        self.assertIn("-Wframe-larger-than=4096", flags)
        self.assertIn("-Werror", flags)
        resource = Path(subprocess.check_output(["clang", "-print-resource-dir"], text=True).strip()) / "include"
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="logupload-target-", dir=parent) as tmp:
            for source in ("apps/hwreport/upload.c", "apps/hwreport/upload_native.c", "apps/hwreport/collect_ui.c",
                           "apps/hwreport/collect.c", "apps/hwreport/bundle.c", "apps/hwreport/archive.c",
                           "apps/setup/app.c", "apps/setup/pages.c", "apps/setup/rescue.c", "apps/setup/native.c"):
                with self.subTest(source=source):
                    result = subprocess.run([
                        "clang", *flags, "-nostdinc",
                        "-I", str(ROOT / "sdk/sysroot-overlay/include"),
                        "-isystem", str(sysroot / "include"), "-isystem", str(resource),
                        "-idirafter", str(ROOT / "src/kernel/include"),
                        "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "sdk/win32/include"),
                        "-I", str(ROOT / "sdk/libsetup/include"), "-I", str(ROOT / "apps/setup"),
                        "-I", str(ROOT / "sdk/libzip"), "-I", str(ROOT / "third_party/bearssl/inc"),
                        "-DCIUKI_TLS_NO_TEST_HOOKS", "-c", str(ROOT / source),
                        "-o", str(Path(tmp) / (source.replace("/", "_") + ".o")),
                    ], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class LogUpload(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="logupload-", dir=parent)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / "upload"
        cls.native = Path(cls.temp.name) / "native"
        includes=Path(cls.temp.name) / "include"
        includes.mkdir()
        (includes / "ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
        flags = ["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                        "-I", str(ROOT / "src/kernel/include")]
        core = [str(ROOT / "apps/hwreport/upload.c"), str(ROOT / "sdk/netsurf/port/http.c")]
        subprocess.run([*flags, str(ROOT / "tests/host/logupload_test.c"), *core,
                        "-Wl,--wrap=malloc,--wrap=calloc,--wrap=free", "-lz", "-o", str(cls.binary)], check=True)
        subprocess.run(["clang", "-I", str(includes), *flags[1:], "-I", str(ROOT / "third_party/bearssl/inc"),
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        str(ROOT / "tests/host/logupload_native_test.c"), str(ROOT / "apps/hwreport/upload_native.c"), *core,
                        "-Wl,--wrap=socket,--wrap=connect,--wrap=fcntl,--wrap=close,--wrap=uname,--wrap=poll,--wrap=getsockopt,--wrap=clock_gettime,--wrap=nanosleep",
                        "-lz", "-o", str(cls.native)], check=True)

    def test_authenticated_transport_cases(self):
        subprocess.run([self.binary], check=True, timeout=30)

    def test_native_adapter(self):
        subprocess.run([self.native, str(Path(self.temp.name) / "CIUKILOG.ZIP")], check=True, timeout=30)

    def test_collector_window(self):
        spec=importlib.util.spec_from_file_location("logupload_accessories", ROOT / "tests/host/desktop/test_accessories.py")
        base=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(base)
        binary=Path(self.temp.name) / "collector"
        subprocess.run([*base.FLAGS, *base.INCLUDES,
                        "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        str(ROOT / "tests/host/logupload_ui_test.c"), str(ROOT / "apps/hwreport/upload.c"),
                        *(str(ROOT / s) for s in base.TOOLKIT), "-pthread", "-o", str(binary)], check=True)
        result = subprocess.run([binary], timeout=30, capture_output=True, text=True,
                                env={**os.environ,"LC_ALL":"C"})
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("event=finished error=-19 upload=1 code=-", result.stderr)
        self.assertIn("event=progress item=0", result.stderr)
        self.assertNotIn("A collector problem", result.stderr)
        self.assertNotIn("/mnt/f", result.stderr)
        self.assertIn("PASS logupload collector", result.stdout)

    def test_local_http_server_protocol(self):
        observed = []

        class Endpoint(http.server.BaseHTTPRequestHandler):
            code, reply = 200, b"OK ABCD1234\n"

            def do_POST(self):
                try:
                    assert self.path == "/report/upload.php?client=ciukios&lang=it"
                    assert self.headers["Host"] == "ciukios.com"
                    n = int(self.headers["Content-Length"])
                    assert n < 36 * 1024 * 1024
                    body = self.rfile.read(n)
                    message = email.parser.BytesParser(policy=email.policy.default).parsebytes(
                        ("Content-Type: " + self.headers["Content-Type"] + "\r\n\r\n").encode() + body)
                    parts = {p.get_param("name", header="Content-Disposition"): p for p in message.iter_parts()}
                    assert set(parts) == {"log", "client", "version", "lang", "description"}
                    assert parts["log"].get_filename() == "CIUKILOG.ZIP"
                    assert parts["log"].get_content_type() == "application/zip"
                    with zipfile.ZipFile(io.BytesIO(parts["log"].get_payload(decode=True))) as z:
                        assert len(z.infolist())<=10000
                        assert z.read("MANIFEST.TXT")==b"scrubbed log bytes\n"
                    assert parts["client"].get_content().strip() == "ciukios"
                    assert parts["lang"].get_content().strip() == "it"
                    assert "perché?" in parts["description"].get_content()
                    observed.append("ok")
                except Exception as e:
                    observed.append(e)
                self.send_response(self.code)
                self.send_header("Content-Type", "text/plain; charset=US-ASCII")
                self.send_header("Content-Length", str(len(self.reply)))
                self.end_headers()
                self.wfile.write(self.reply)

            def log_message(self, *_):
                pass

        try:
            server = http.server.HTTPServer(("127.0.0.1", 0), Endpoint)
        except PermissionError as e:
            self.skipTest(f"sandbox denies loopback socket: {e}; rerun outside sandbox")
        self.addCleanup(server.server_close)
        for status, body, expected in ((200, b"OK ABCD1234\n", 0), (400, b"ERR not_ciukilog\n", 11),
                                       (413, b"ERR too_big\n", 8), (429, b"ERR rate_limit\n", 13),
                                       (500, b"ERR server\n", 14)):
            Endpoint.code, Endpoint.reply = status, body
            worker = threading.Thread(target=server.handle_request, daemon=True)
            worker.start()
            subprocess.run([self.binary, "--http", str(server.server_port), str(expected)], check=True, timeout=20)
            worker.join(timeout=10)
            self.assertFalse(worker.is_alive())
        self.assertEqual(observed, ["ok"] * 5)


if __name__ == "__main__":
    unittest.main()
