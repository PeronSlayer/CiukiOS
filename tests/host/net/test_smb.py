"""fx-bc nw1: sequential SMB wire, production VFS, UI and i686 checks."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import importlib.util
import os
import hashlib
import json
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
# The suite runs this file as a script: scripts.win32 needs the tree root
# on the import path (sys.path[0] is tests/host/net).
sys.path.insert(0, str(ROOT))
OUT = ROOT / "build/host/fx-bc-nw1"


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class SMBTests(unittest.TestCase):
    def test_tcp_transport(self):
        OUT.mkdir(parents=True, exist_ok=True)
        lwip = Path(os.environ.get('CIUKI_LWIP_SOURCE', ROOT/'build/external/lwip-2.2.1'))
        command = ['clang', '-std=c17', '-DFS_HOST', '-DLWIP_HOST', '-D_POSIX_C_SOURCE=200809L',
                   '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all', '-I'+str(ROOT/'src/kernel/include'),
                   '-I'+str(ROOT/'src/kernel/net/lwip'), '-I'+str(lwip/'src/include'),
                   str(ROOT/'tests/host/net/network_tcp_test.c'), '-o', str(OUT/'network-tcp-test')]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        subprocess.run([OUT/'network-tcp-test'], check=True, timeout=60,
                       env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_signing(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'signing'
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   str(ROOT/'tests/host/net/smb_signing_test.c'), str(ROOT/'apps/files/smb_client.c'),
                   '-lcrypto', '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        subprocess.run([binary], check=True, timeout=60,
                       env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_mpr_shipped_imports(self):
        # Check real static AND delayed dependencies, not a hand-picked export list.
        from scripts.win32 import mpr, census
        flags = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding',
                 '-fno-builtin', '-fno-stack-protector', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]
        out = OUT/'mpr-pe'
        mpr.build(out, 0x73000000, flags)
        exports = {n for e in census.PE((out/'mpr.dll').read_bytes()).exports() for n in e['names']}
        peers = sorted((ROOT/'build/win32/upper/pe').glob('*.dll'))
        self.assertTrue(any(p.name.lower() == 'shlwapi.dll' for p in peers), 'shipped shlwapi fixture required')
        required = set()
        for peer in peers:
            pe = census.PE(peer.read_bytes())
            for entry in pe.imports() + pe.imports(True):
                if entry['dll'].lower() == 'mpr.dll':
                    required.update(entry['symbols'])
        self.assertTrue({'WNetGetLastErrorW', 'WNetRestoreConnectionW'} <= required)
        self.assertFalse(required - exports, 'shipped DLL imports missing: ' + str(sorted(required-exports)))
        # fx-inst-sysfacts: the whole Windows 98 SE export list (Inno Setup
        # imports WNetGetUniversalNameA statically).
        self.assertFalse(mpr.WIN98_SE_EXPORTS - exports, sorted(mpr.WIN98_SE_EXPORTS - exports))

    def test_mpr(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sources = ['tests/host/net/mpr_test.c', 'sdk/win32/mpr/router.c', 'sdk/win32/mpr/surface.c', 'sdk/win32/services/bytes.c',
                   'sdk/win32/shell/strings.c', 'sdk/win32/kernel32/text.c',
                   'src/kernel/fs/network_provider.c', 'src/kernel/fs/vfs_network.c']
        command = ['clang', '-std=c17', '-DFS_HOST', '-DW32_HOST_MODEL', '-D_POSIX_C_SOURCE=200809L',
                   '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all', '-pthread', '-I'+str(ROOT/'src/kernel/include'),
                   '-I'+str(ROOT/'sdk/win32/include'), *[str(ROOT/s) for s in sources], '-o', str(OUT/'mpr-test')]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        subprocess.run([OUT/'mpr-test'], check=True, timeout=60, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        from scripts.win32 import mpr
        flags = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin',
                 '-fno-stack-protector', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]
        record = mpr.build(OUT/'mpr-pe', 0x73000000, flags)
        self.assertEqual(record['name'], 'mpr.dll')

    def build_run(self, name, sources, *, ui=False):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / name
        flags = ["-std=c17", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread", "-I"+str(ROOT/"src/kernel/include")]
        if ui:
            flags += ["-I" + str(ROOT / "src/kernel/include"), "-I" + str(ROOT / "sdk/win32/include")]
            flags += load("nw1_icons", "tests/host/desktop/icon_assets.py").defines()
        command = ["clang", *flags, *[str(ROOT / s) for s in sources], "-o", str(binary)]
        print("COMMAND:", " ".join(command), flush=True)
        subprocess.run(command, check=True)
        with tempfile.TemporaryDirectory(prefix=name + "-", dir=OUT) as directory:
            command = [str(binary)] + ([directory] if name != "wire" else [])
            print("COMMAND: ASAN_OPTIONS=detect_leaks=1", " ".join(command), flush=True)
            result = subprocess.run(command, capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"), timeout=60)
            print(result.stdout + result.stderr, end="", flush=True)
            if ui:
                review = load("nw1_frames", "tests/host/desktop/frame_review.py")
                digests = {}
                for frame in Path(directory).glob("*.xrgb"):
                    review.capture(frame.stem, frame.read_bytes(), 760, 520)
                    digests[frame.stem] = hashlib.sha256(frame.read_bytes()).hexdigest()
                self.assertEqual(digests, json.loads((ROOT / "tests/host/desktop/network-drives-goldens.json").read_text()))
            self.assertEqual(result.returncode, 0, "Host assertions and sanitizer completion are separate: " + result.stdout + result.stderr)

    def test_wire(self):
        self.build_run("wire", ["tests/host/net/smb_client_test.c", "apps/files/smb_client.c"])

    def test_files_media_space(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "files-media-space"
        command = ["clang", "-std=c17", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                   "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread", "-I"+str(ROOT/"src/kernel/include"),
                   str(ROOT/"tests/host/net/media_space_test.c"), "-o", str(binary)]
        subprocess.run(command, check=True)
        subprocess.run([binary], check=True, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"), timeout=60)

    def test_files_shared(self):
        self.build_run("files-shared", ["tests/host/net/files_shared_test.c"])

    def test_provider(self):
        # Keep this script's leak detection enabled. Restricted hosts may run
        # the emitted binaries separately with their explicitly allowed option.
        for name, sources in (
            ("network-provider-test", ["tests/host/net/network_provider_test.c", "src/kernel/fs/network_provider.c", "src/kernel/fs/vfs_network.c"]),
            ("network-smb-test", ["tests/host/net/network_smb_test.c", "src/kernel/fs/network_provider.c",
                                  "src/kernel/fs/vfs_network.c", "src/kernel/fs/network_smb.c", "apps/files/smb_client.c"]),
            # fx-gap61 round 3 NW-12: DFS links followed by the redirector on the same server.
            ("network-dfs-test", ["tests/host/net/network_dfs_test.c", "src/kernel/fs/network_provider.c",
                                  "src/kernel/fs/vfs_network.c", "src/kernel/fs/network_smb.c", "apps/files/smb_client.c"]),
        ):
            OUT.mkdir(parents=True, exist_ok=True)
            command = ["clang", "-std=c17", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                       "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread", "-I"+str(ROOT/"src/kernel/include"),
                       *[str(ROOT/s) for s in sources], "-o", str(OUT/name)]
            print("COMMAND:", " ".join(command), flush=True)
            subprocess.run(command, check=True)
            subprocess.run([OUT/name], check=True, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"), timeout=60)

    def test_threads_asan(self):
        """fx-pointprint c22: the redirector used from several threads (the spooler's per-connection helpers), under ASan/UBSan."""
        OUT.mkdir(parents=True, exist_ok=True)
        command = ["clang", "-std=c17", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                   "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread", "-I"+str(ROOT/"src/kernel/include"),
                   str(ROOT/"tests/host/net/network_threads_test.c"), str(ROOT/"tests/host/net/network_threads_logon_abi.c"), str(ROOT/"src/kernel/fs/network_provider.c"),
                   str(ROOT/"src/kernel/fs/vfs_network.c"), "-o", str(OUT/"network-threads-test")]
        print("COMMAND:", " ".join(command), flush=True)
        subprocess.run(command, check=True)
        subprocess.run([OUT/"network-threads-test"], check=True, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1"), timeout=60)

    def test_threads_tsan(self):
        """fx-pointprint c22: the same multi-thread redirector test under ThreadSanitizer."""
        OUT.mkdir(parents=True, exist_ok=True)
        command = ["clang", "-std=c17", "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                   "-fsanitize=thread", "-pthread", "-I"+str(ROOT/"src/kernel/include"),
                   str(ROOT/"tests/host/net/network_threads_test.c"), str(ROOT/"tests/host/net/network_threads_logon_abi.c"), str(ROOT/"src/kernel/fs/network_provider.c"),
                   str(ROOT/"src/kernel/fs/vfs_network.c"), "-o", str(OUT/"network-threads-tsan")]
        print("COMMAND:", " ".join(command), flush=True)
        subprocess.run(command, check=True)
        subprocess.run([OUT/"network-threads-tsan"], check=True, timeout=60)

    def test_unc_regression(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="unc-baseline-", dir=OUT) as directory:
            directory = Path(directory)
            cases = [("after", ROOT / "apps/files/model.c", 0)]
            baseline = os.environ.get("CIUKI_SMB_BASELINE")
            if baseline:
                old = directory / "old-model.c"
                old.write_bytes(subprocess.check_output(["git", "show", baseline + ":apps/files/model.c"], cwd=ROOT))
                cases.insert(0, ("before", old, 17))
            for name, model, expected in cases:
                command = ["clang", "-std=c17", "-O1", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                           "-I" + str(ROOT / "apps/files"), "-I" + str(ROOT / "src/kernel/include"),
                           str(ROOT / "tests/host/net/smb_paths_test.c"), str(model), "-o", str(directory / name)]
                print("COMMAND:", " ".join(command), flush=True)
                subprocess.run(command, check=True)
                result = subprocess.run([directory / name], capture_output=True, text=True)
                print(name + ": " + result.stdout, end="", flush=True)
                self.assertEqual(result.returncode, expected, result.stdout + result.stderr)

    def test_vfs(self):
        self.build_run("vfs-test", ["tests/host/net/smb_vfs_test.c", "apps/files/smb_client.c"])

    def test_ui(self):
        toolkit = ["draw", "widgets", "list", "menu", "dialog", "controls", "commdlg", "textarea", "icons", "icon_map", "iconx", "fileicon"]
        self.build_run("ui", ["tests/host/desktop/files_network_test.c", "tests/host/desktop/fake_vfs.c",
                             "apps/files/model.c", "apps/files/app.c", "apps/files/transfer.c", "apps/desktop/autoplay_content.c",
                             "apps/desktop/compositor.c", "apps/desktop/theme.c"] +
                       ["apps/libdeskui/" + s + ".c" for s in toolkit], ui=True)

    def test_target(self):
        OUT.mkdir(parents=True, exist_ok=True)
        cc = ROOT / "build/tools/ciuki-sdk/bin/ciuki-cc"
        for name in ("apps/files/smb_client.c", "apps/files/vfs.c", "apps/files/model.c", "apps/files/app.c", "apps/files/files.c", "apps/libdeskui/widgets.c", "apps/terminal/network.c", "apps/terminal/internet.c", "apps/terminal/app.c", "apps/terminal/commands.c"):
            command = [str(cc), "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "sdk/sysroot-overlay/include"),
                       "-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "sdk/win32/include"),
                       "-c", str(ROOT / name), "-o", str(OUT / (Path(name).stem + "-i686.o"))]
            print("COMMAND:", " ".join(command), flush=True)
            subprocess.run(command, check=True)
        print("PASS all ten changed native translation units compile for i686", flush=True)
        kernel = load("nw1_kernel", "scripts/build_kernel.py")
        lwip = Path(os.environ.get("CIUKI_LWIP_SOURCE", ROOT/"build/external/lwip-2.2.1"))
        for name in ("src/kernel/fs/network_provider.c", "src/kernel/fs/network_smb.c", "src/kernel/fs/vfs_network.c", "src/kernel/net/smb_protocol.c", "src/kernel/fs/vfs.c", "src/kernel/fs/path.c",
                     "src/kernel/fs/network_runtime.c", "src/kernel/net/network_tcp.c", "src/kernel/proc/posixpath.c", "src/kernel/proc/fdtable.c", "src/kernel/proc/win32/files.c",
                     "src/kernel/proc/secure_console.c", "src/kernel/drivers/net_dev.c", "src/kernel/drivers/net.c", "src/kernel/vm/dos_file.c", "src/kernel/vm/dos_unified.c", "src/kernel/vm/dos_unified_ifs.c"):
            command = ["clang", *kernel.CFLAGS, "-I", str(ROOT/"src/kernel/include"),
                       "-I", str(ROOT/"src/kernel/net/lwip"), "-I", str(lwip/"src/include"), "-I", str(ROOT/"src/kernel/net/lwip/libc"), "-c", str(ROOT/name),
                       "-o", str(OUT/(Path(name).stem+"-kernel.o"))]
            print("COMMAND:", " ".join(command), flush=True)
            subprocess.run(command, check=True)


if __name__ == "__main__":
    unittest.main()
