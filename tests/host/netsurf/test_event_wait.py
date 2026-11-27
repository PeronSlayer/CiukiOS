"""DNS publication, connection deadlines and bounded response progress."""
# SPDX-License-Identifier: MIT
import os
import re
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class EventWaitTests(unittest.TestCase):
    def test_browser_probe_progress_budget(self):
        self.compile_run('browser-progress', ['tests/host/netsurf/browser_progress_test.c'], [], 'undefined')

    def test_response_progress(self):
        self.response_progress("address,undefined")

    def test_response_progress_ubsan(self):
        self.response_progress("undefined")

    def response_progress(self, sanitizer):
        from tests.host.netsurf.test_local import recipe
        recipe().build(host=True)
        self.compile_run("response-progress", ["tests/host/netsurf/response_progress_test.c",
                         "sdk/netsurf/port/http.c", "sdk/netsurf/port/tls.c", "sdk/netsurf/port/dns.c"],
                         ["-include", str(ROOT / "sdk/netsurf/port/host_network.h"),
                          "-I", str(ROOT / "third_party/bearssl/inc"),
                          "-I", str(ROOT / "build/external/netsurf-host/source/netsurf/frontends/framebuffer/ciuki"),
                          "-L", str(ROOT / "build/external/netsurf-host/prefix/lib"), "-lbearssl", "-lz",
                          "-Wl,--wrap=clock_gettime,--wrap=recv,--wrap=close,--wrap=poll"], sanitizer)

    def test_tls_record_pattern_turns(self):
        """fx-chunked: acceptance case beta-download-chunked failed on every
        image since img26: 32 MiB over HTTPS with the fixture's chunked
        framing (three TLS records per 4 KiB block) ran at ~80 KB/s with the
        browser CPU-bound and the server reset the connection, while the
        Content-Length route (one record per block) ran at ~400 KB/s. The
        transport decrypted one TLS record per UI turn. Real BearSSL on both
        sides, the fixture's record pattern, turns per MiB measured."""
        from tests.host.netsurf.test_local import recipe
        from tests.host.netsurf.test_network import certificates
        recipe().build(host=True)
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="netsurf-records-", dir=parent) as tmp:
            folder = Path(tmp)
            certificates(folder)
            subprocess.run(["openssl", "x509", "-in", str(folder / "ca.pem"), "-outform", "DER",
                            "-out", str(folder / "ca.der")], check=True, capture_output=True)
            binary = folder / "records"
            subprocess.run(["clang", "-std=c17", "-DCIUKI_HOST", "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE",
                            "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-pthread",
                            "-I", str(ROOT), "-I", str(ROOT / "src/kernel/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            "-include", str(ROOT / "sdk/netsurf/port/host_network.h"),
                            "-I", str(ROOT / "third_party/bearssl/inc"),
                            "-I", str(ROOT / "build/external/netsurf-host/source/netsurf/frontends/framebuffer/ciuki"),
                            str(ROOT / "tests/host/netsurf/tls_record_turns_test.c"),
                            *(str(ROOT / "sdk/netsurf/port" / name) for name in ("http.c", "tls.c", "dns.c")),
                            "-L", str(ROOT / "build/external/netsurf-host/prefix/lib"), "-lbearssl", "-lz",
                            "-Wl,--wrap=send,--wrap=recv,--wrap=close", "-o", str(binary)], check=True)
            result = subprocess.run([binary, folder / "ca.der", folder / "valid.der", folder / "valid-key.der"],
                                    capture_output=True, text=True, timeout=120,
                                    env={**os.environ, "TMPDIR": tmp, "ASAN_OPTIONS": "detect_leaks=1"})
            print(result.stdout, end="", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_dns_completion(self):
        self.compile_run("dns", ["tests/host/netsurf/dns_test.c", "sdk/netsurf/port/dns.c"],
                         ["-Wl,--wrap=getaddrinfo,--wrap=freeaddrinfo,--wrap=calloc,--wrap=free,--wrap=pthread_create"])

    def test_connection_deadlines(self):
        self.compile_run("deadlines", ["tests/host/netsurf/net_wait_test.c"],
                         ["-include", str(ROOT / "sdk/netsurf/port/host_network.h"),
                          "-I", str(ROOT / "third_party/bearssl/inc")])

    def compile_run(self, name, sources, extra, sanitizer="address,undefined"):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="netsurf-wait-", dir=parent) as tmp:
            binary = Path(tmp) / name
            if name == "deadlines":
                source = (ROOT / "sdk/netsurf/port/fetch_ciuki.c").read_text()
                match = re.search(r"^static int event_wait\([^\n]+\)\n\{", source, re.M)
                self.assertIsNotNone(match)
                end, depth = match.end(), 1
                while depth:
                    depth += (source[end] == "{") - (source[end] == "}")
                    end += 1
                (Path(tmp) / "fetch_event_wait.inc").write_text(source[match.start():end])
                sources = [*sources, "tests/host/desktop/native_event_channel_host.c"]
            subprocess.run(["clang", "-std=c17", "-DCIUKI_HOST", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize="+sanitizer, "-fno-sanitize-recover=undefined", "-pthread",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            "-I", tmp, "-I", str(ROOT), "-I", str(ROOT / "src/kernel/include"),
                            "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                            *(str(ROOT / p) for p in sources), *extra, "-o", str(binary)], check=True)
            result = subprocess.run([binary], capture_output=True, text=True, timeout=15, env={**os.environ, "TMPDIR":tmp})
            print(result.stdout, end="", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
