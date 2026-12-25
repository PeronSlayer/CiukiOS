"""fx-netgaps host gates; sequential. No image build, QEMU or i386 H1."""
from pathlib import Path
import os
import subprocess
import tempfile
import shlex
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/netgaps"
SAN = dict(os.environ)
SAN.setdefault("ASAN_OPTIONS", "detect_leaks=1")
SAN.setdefault("UBSAN_OPTIONS", "halt_on_error=1")


def run(command, **kwargs):
    print("COMMAND:", " ".join(map(str, command)), flush=True)
    subprocess.run(command, check=True, cwd=ROOT, env=SAN, **kwargs)


class NetworkGapsTests(unittest.TestCase):
    def test_redirector_and_signing(self):
        OUT.mkdir(parents=True, exist_ok=True)
        flags = ["clang", "-std=c17", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread", "-Isrc/kernel/include"]
        provider = ["src/kernel/fs/network_provider.c", "src/kernel/fs/vfs_network.c"]
        smb = provider + ["src/kernel/fs/network_smb.c", "apps/files/smb_client.c"]
        for fixture, sources, extra in (
            ("network_provider_test", provider, []), ("network_smb_test", smb, []), ("network_dfs_test", smb, []),
            ("smb_client_test", ["apps/files/smb_client.c"], []), ("smb_signing_test", ["apps/files/smb_client.c"], ["-lcrypto"]),
        ):
            with self.subTest(fixture=fixture):
                binary = OUT / fixture
                run([*flags, "tests/host/net/"+fixture+".c", *sources, *extra, "-o", binary])
                run([binary], timeout=60)

    @staticmethod
    def browser_binary():
        """Relink the prepared host core with every changed production unit.

        This gate deliberately neither rebuilds dependencies nor stamps the
        canonical host recipe. A missing prepared core is an explicit failure.
        """
        base = ROOT / "build/external/netsurf-host"
        source = base / "source/netsurf"
        overlay = OUT / "include"
        for parent in (overlay / "frontends/framebuffer", overlay / "framebuffer"):
            parent.mkdir(parents=True, exist_ok=True)
            link = parent / "ciuki"
            if not link.exists():
                link.symlink_to(ROOT / "sdk/netsurf/port")
        flags = ["clang", "-std=c17", "-D_DEFAULT_SOURCE", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                 "-Wno-unused-parameter", "-Wno-unused-function", "-DCIUKI_NETSURF", "-DCIUKI_HOST", "-D__ciuki__", "-Dnsframebuffer",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-include", "sdk/netsurf/port/host_network.h",
                 "-I"+str(overlay), "-I.", "-Isrc/kernel/include", "-I"+str(source), "-I"+str(source / "include"), "-I"+str(source / "frontends"),
                 "-I"+str(source / "frontends/framebuffer/ciuki"), "-I"+str(base / "native-headers"), "-I"+str(base / "prefix/include")]
        replacements = {"content_fetchers_ciuki.o": "sdk/netsurf/port/fetch_ciuki.c",
                        "frontends_framebuffer_ciuki_chrome.o": "sdk/netsurf/port/chrome.c",
                        "frontends_framebuffer_ciuki_help_fetch.o": "sdk/netsurf/port/help_fetch.c",
                        "frontends_framebuffer_ciuki_help_embed.o": "sdk/netsurf/port/help_embed.c",
                        # fx-netgaps round 1 added these to the frontend build (sdk/netsurf/build.py S_FRONTEND): a host
                        # tree prepared from the current recipe has them, so they are replaced like the units above.
                        "frontends_framebuffer_ciuki_pac.o": "sdk/netsurf/port/pac.c",
                        "frontends_framebuffer_ciuki_offline_cache.o": "sdk/netsurf/port/offline_cache.c",
                        "frontends_framebuffer_ciuki_autodial.o": "sdk/netsurf/port/autodial.c"}
        objects = [p for p in sorted((source / "build/Linux-framebuffer").glob("*.o")) if p.name not in replacements]
        if not objects:
            raise RuntimeError("Prepared NetSurf host core required")
        units = list(replacements.values()) + ["apps/control/dialup.c", "tests/host/netsurf/netgaps_peer.c"]
        # Link current chrome before the prepared libdeskui archive.
        units.append("apps/libdeskui/widgets.c")
        for unit in units:
            obj = OUT / (Path(unit).parent.name + "-" + Path(unit).stem + ".o")
            run([*flags, "-c", unit, "-o", obj])
            objects.append(obj)
        libraries = [p for p in sorted((base / "prefix/lib").glob("*.a")) if p.name != "libnsfb.a"]
        binary = OUT / "browser"
        command = [*map(str, objects), "-Wl,--start-group", *map(str, libraries), "-Wl,--end-group",
                   "-Wl,--whole-archive", str(base / "prefix/lib/libnsfb.a"), "-Wl,--no-whole-archive", "-lm", "-pthread", "-Wl,--wrap=socket,--wrap=connect,--wrap=close,--wrap=getsockopt,--wrap=send,--wrap=recv", "-o", str(binary)]
        response = OUT / "browser-link.rsp"
        response.write_text("\n".join(shlex.quote(s) for s in command)+"\n")
        run(["clang", "-fsanitize=address,undefined", "@"+str(response)])
        return binary, base

    def test_browser_pac_failover_and_offline_restart(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary, base = self.browser_binary()
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            directory = Path(directory)
            profile = directory / "profile"
            profile.mkdir()
            settings = directory / "internet.cfg"
            wire = directory / "wire.log"
            pac = "http://127.0.0.1:18080/proxy.pac"
            script = ("function FindProxyForURL(url,host){"
                      "if(shExpMatch(url,'*/direct*'))return 'DIRECT';"
                      "return 'PROXY 127.0.0.1:18081; PROXY 127.0.0.1:18080';}")
            preference=f"pac_url={pac}\ncache_mb=2\nproxy=127.0.0.1\nport=18080\n"
            settings.write_text(preference)
            (profile / "Proxy.cfg").write_text("proxy=127.0.0.1\nport=18080\nproxy_user=User\nproxy_password=Secret\n")
            def browse(url, pac_script=script, error=False):
                capture = directory / "page.xrgb"
                result = subprocess.run([binary, "-w", "640", "-h", "480", "-f", "ram",
                    "--ciuki-resources="+str(base / "stage/system/netsurf"), "--ciuki-profile="+str(profile),
                    "--ciuki-capture="+str(capture), "--ciuki-capture-wait=300", url], cwd=ROOT,
                    env={**SAN, "CIUKI_SETTINGS": str(directory / "desktop.cfg"), "CIUKI_NETGAPS_WIRE": str(wire),
                         "CIUKI_NETGAPS_PAC": pac_script}, capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("NetSurf error page:", result.stderr)
                self.assertEqual("Error occurred fetching page" in result.stderr, error, result.stderr)
                self.assertTrue(capture.exists(), result.stderr)
                return capture.read_bytes(), result.stderr
            url = "http://127.0.0.1:18082/page"
            online, log = browse(url)
            requests = wire.read_text()
            self.assertIn("connect=18081", requests, log)
            self.assertIn("GET http://127.0.0.1:18082/page ", requests)
            self.assertIn("GET /proxy.pac ", requests)
            self.assertTrue(list((profile / "Temporary Internet Files").glob("*.tif")), log)
            self.assertIn("Proxy-Authorization: Basic VXNlcjpTZWNyZXQ=", requests)
            pac_request=requests.split("GET /proxy.pac ",1)[1].split("\n\n",1)[0]
            self.assertNotIn("Authorization:", pac_request)
            self.assertNotIn("Cookie:", requests)
            settings.write_text(preference+"work_offline=1\n")
            offline, _ = browse(url)
            self.assertEqual(wire.read_text(), requests, "Offline restart made a network request")
            self.assertEqual(online, offline, "Offline document differs after process restart")
            settings.write_text(preference)
            browse("http://127.0.0.1:18082/direct")
            self.assertIn("GET /direct ", wire.read_text())
            direct=wire.read_text().rsplit("GET /direct ",1)[1].split("\n\n",1)[0]
            self.assertNotIn("Authorization:", direct)
            # Exhausting a list that omitted DIRECT must not contact origin.
            count=wire.read_text().count("connect=18082")
            browse(url, "function FindProxyForURL(){return 'PROXY 127.0.0.1:18081';}", error=True)
            self.assertEqual(wire.read_text().count("connect=18082"), count)
            browse(url, "function FindProxyForURL(){throw new Error('broken PAC');}", error=True)
            browse(url, "function FindProxyForURL(){return 'DIRECT';}"+" "*65536, error=True)
            # A failed configuration download likewise cannot silently bypass it.
            settings.write_text("pac_url=http://127.0.0.1:18081/proxy.pac\n")
            browse(url, error=True)
            self.assertEqual(wire.read_text().count("connect=18082"), count)
            settings.write_text(preference+"work_offline=1\n")
            before=wire.read_text();browse("http://127.0.0.1:18082/missing",error=True)
            self.assertEqual(wire.read_text(),before)
            # Explicit Never recheck reuses the persisted public response online.
            settings.write_text(preference+"cache_check=3\n")
            browse(url)
            self.assertEqual(wire.read_text(),before)

    def test_automatic_dial(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "autodial"
        run(["clang", "-std=c17", "-D_GNU_SOURCE", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I.", "-Isrc/kernel/include", "-include", "tests/host/desktop/replay_base.h",
             "tests/host/netsurf/autodial_test.c", "sdk/netsurf/port/autodial.c", "apps/control/dialup.c", "-pthread", "-o", binary])
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            run([binary, directory], timeout=30)

    def test_pac_and_temporary_internet_files(self):
        OUT.mkdir(parents=True, exist_ok=True)
        flags = ["clang", "-std=c17", "-DCIUKI_HOST", "-D_GNU_SOURCE", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I.", "-Ithird_party/quickjs-ng"]
        quickjs = ROOT / "build/external/netsurf-host/prefix/lib/libquickjs.a"
        self.assertTrue(quickjs.exists(), "Prepared host QuickJS archive required")
        binary = OUT / "policy"
        run([*flags, "tests/host/netsurf/netgaps_test.c", "sdk/netsurf/port/pac.c", "sdk/netsurf/port/offline_cache.c",
             "src/kernel/lib/sha256.c", quickjs, "-lm", "-pthread", "-o", binary])
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            run([binary, directory], timeout=30)


if __name__ == "__main__":
    unittest.main()
