"""Sequential f2-46 host harness using production libdeskui and pinned Lua."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import importlib.util as _review_util  # optional PNG review copies (frame_review.py, any import mode)
_review_spec = _review_util.spec_from_file_location("frame_review", __file__.rsplit("/", 1)[0] + "/frame_review.py")
_review = _review_util.module_from_spec(_review_spec); _review_spec.loader.exec_module(_review)
capture = _review.capture
ROOT = Path(__file__).resolve().parents[3]

# fx-sshcmd round 2: sources the command modules need beside the Terminal's
# own (one line per module; host-compilable files only).
TERMINAL_EXTRA = [
    ROOT / 'apps/desktop/power_policy.c',   # admin_system.c POWERCFG, settings.c power applet
    ROOT / 'apps/desktop/settings.c', ROOT / 'apps/desktop/sounds.c', ROOT / 'apps/desktop/console_bridge.c',   # settings.c: desktop.cfg (cfg_parse/cfg_format), sound schemes, bridge wire
]


class TerminalTests(unittest.TestCase):
    def test_pause_function_keys(self):
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-pause-', dir=parent) as temp:
            binary, env = self.build_fixture(Path(temp), 'terminal_test')
            for key in ('f1', 'f10', 'shift-f1', 'shift-f10', 'tab', 'menu', 'dead-key'):
                with self.subTest(key=key):
                    result = subprocess.run([str(binary), key], env=env, capture_output=True, text=True, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn(f'terminal pause {key}: PASS', result.stdout)
                    print(result.stdout.strip())

    def test_application(self):
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-', dir=parent) as temp:
            temp = Path(temp)
            binary, env = self.build_fixture(temp, 'terminal_test')
            frame = temp / "terminal.xrgb"
            env["CIUKI_TERMINAL_FRAME"] = str(frame)
            env["CIUKI_TERMINAL_SECRET_FRAME"] = str(temp / "secret.xrgb")
            env["CIUKI_TERMINAL_SELECTION"] = str(temp / "selection")
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('terminal: PASS', result.stdout)
            print(result.stdout.strip())
            capture("terminal-password", (temp / "secret.xrgb").read_bytes(), 80 * 7 + 24, 25 * 16 + 8)
            capture("terminal", frame.read_bytes(), 80 * 7 + 24, 25 * 16 + 8)
            selections = {}
            for selected in sorted(temp.glob("selection-*.xrgb")):
                pixels = selected.read_bytes()
                selections[selected.stem] = hashlib.sha256(pixels).hexdigest()
                capture("terminal-" + selected.stem, pixels, 80 * 7 + 24, 25 * 16 + 8)
            review = ROOT / "build/host/f2-68"
            review.mkdir(parents=True, exist_ok=True)
            (review / "terminal-selection-goldens.json").write_text(json.dumps(selections, indent=2, sort_keys=True) + "\n")
            pins = ROOT / "tests/host/desktop/terminal-selection-goldens.json"
            self.assertTrue(pins.exists(), json.dumps(selections, indent=2))
            self.assertEqual(selections, json.loads(pins.read_text()))

    def build_fixture(self, temp, fixture):
        spec = importlib.util.spec_from_file_location('terminal_lua', ROOT / 'apps/lua/build_lua.py')
        lua = importlib.util.module_from_spec(spec); spec.loader.exec_module(lua)
        archive = ROOT / 'build/downloads/newlib/lua-5.4.8.tar.gz'
        pin = json.loads((ROOT / 'config/sdk-pins.json').read_text())['lua']['source']['sha256']
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), pin)
        source = lua.extract(archive, temp, 'lua-5.4.8') / 'src'
        upstream = sorted(p for p in source.glob('*.c') if p.name not in ('lua.c', 'luac.c'))
        toolkit = ['draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon']
        sources = [*(ROOT / f'apps/libdeskui/{s}.c' for s in toolkit),
                   *(ROOT / f'apps/terminal/{s}.c' for s in ('app', 'core', 'admin', 'admin_users', 'admin_system', 'settings', 'console', 'console_io', 'commands', 'format', 'script', 'lua')),
                   ROOT / 'apps/tasks/model.c', ROOT / 'apps/files/model.c', *TERMINAL_EXTRA,
                   ROOT / 'apps/desktop/compositor.c', ROOT / 'apps/desktop/theme.c',
                   ROOT / 'tests/host/desktop/fake_vfs.c', ROOT / f'tests/host/desktop/{fixture}.c', *upstream]
        if fixture in ('terminal_console_test', 'terminal_system_test'):
            sources.append(ROOT / 'tests/host/desktop/console_pipes.c')
        binary = temp / 'terminal'
        env = dict(os.environ, TMPDIR=str(temp), TZ='UTC0')
        if fixture == 'terminal_test':
            env['ASAN_OPTIONS'] = 'detect_leaks=1'  # fx-bc-axq: LeakSanitizer runs on the host
        flags = ['clang', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-D_POSIX_C_SOURCE=200809L', '-DLUA_COMPAT_5_3', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                 '-I', str(source), '-I', str(ROOT / 'src/kernel/include')]
        if fixture == 'sshrun_test':
            include = temp / 'include/ciuki'; include.mkdir(parents=True)
            for name in ('spawn.h', 'proc.h', 'security.h', 'recovery.h', 'power.h'):
                (include / name).write_bytes((ROOT / 'sdk/sysroot-overlay/include/ciuki' / name).read_bytes())
            (include / 'runtime.h').write_text('#include <stdint.h>\nuint32_t ciuki_syscall(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n')
            flags = [flags[0], '-I', str(include.parent), *flags[1:]]
            flags += ['-I', str(ROOT / 'sdk/win32/include'), '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                      '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'), '-Wl,--wrap=stat,--wrap=waitpid']
            sources += [ROOT / 'apps/sshd/shell' / name for name in ('line.c', 'paths.c', 'builtins.c', 'run.c')]
            sources.append(ROOT / 'apps/desktop/console_bridge_desktop.c')
        if fixture == 'terminal_disk_test':
            sources += [ROOT / 'apps/terminal/diskcmds.c', ROOT / 'apps/terminal/diskpart.c']
        if fixture == 'terminal_native_test':
            include = temp / 'include'; include.mkdir()
            (include / 'ciuki').symlink_to(ROOT / 'sdk/sysroot-overlay/include/ciuki', target_is_directory=True)
            flags = [flags[0], '-I', str(include), *flags[1:],
                      '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                      '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                      '-Wl,--wrap=write']
            sources += [ROOT / 'apps/terminal/native_commands.c', *sorted((ROOT / 'sdk/libreg').glob('*.c'))]
        subprocess.run([*flags, *(str(s) for s in sources), '-lm', '-o', str(binary)], check=True, env=env)
        return binary, env


    def test_native_terminal(self):
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-native-', dir=parent) as scratch:
            binary, env = self.build_fixture(Path(scratch), 'terminal_native_test')
            child = Path(scratch) / 'child'
            # A standalone native fixture: it has no GUI or library state to
            # inherit from the ASan/UBSan-instrumented controller process.
            subprocess.run(['clang', '-std=c11', '-D_POSIX_C_SOURCE=200809L',
                            '-DTERM_NATIVE_FIXTURE', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/desktop/terminal_native_test.c'), '-o', str(child)], check=True)
            result = subprocess.run([str(binary), scratch, str(child)], env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('terminal-native: PASS', result.stdout)
            print(result.stdout.strip())

    def test_disk_commands(self):
        # fx-sshdisk: DISKPART, CHKDSK, DEFRAG, FSUTIL, DIR footer and VOL serial.
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-disk-', dir=parent) as scratch:
            binary, env = self.build_fixture(Path(scratch), 'terminal_disk_test')
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('terminal-disk: PASS', result.stdout)
            print(result.stdout.strip())
        for name in ('diskcmds.c', 'diskpart.c', 'diskcmds_native.c'):
            self.assertIn(f'../terminal/{name}', (ROOT / 'apps/desktop/build_desktop.py').read_text())

    def test_console(self):
        """fx-sshcmd: cmd, the console front-end the SSH session runs (pty and stream, /C, new commands)."""
        parent = ROOT / 'build/host'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='terminal-console-', dir=parent) as temp:
            binary, env = self.build_fixture(Path(temp), 'terminal_console_test')
            env['ASAN_OPTIONS'] = 'detect_leaks=1'
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('terminal-console: PASS', result.stdout)
            print(result.stdout.strip())

    def test_console_registration(self):
        """fx-sshcmd: cmd is built from the Terminal's engine and installed in C:\\WINDOWS\\COMMAND."""
        build = (ROOT / 'apps/desktop/build_desktop.py').read_text()
        self.assertIn('sources["cmd"] = ["../terminal/console_main.c", "../terminal/console.c"', build)
        self.assertIn('"/WINDOWS/COMMAND/cmd": DESKTOP / "cmd"', (ROOT / 'scripts/build_image.py').read_text())
        shell = (ROOT / 'apps/sshd/shell/main.c').read_text()
        self.assertIn('SSH_CMD_PATH', shell)
        self.assertIn('#define SSH_CMD_PATH "/WINDOWS/COMMAND/cmd"', (ROOT / 'apps/sshd/shell/remote_commands.h').read_text())

    def test_registration(self):
        for path in ('apps/build_apps.py', 'scripts/build_image.py'):
            self.assertIn('terminal', (ROOT / path).read_text())
        shell = (ROOT / 'apps/desktop/shell.c').read_text()
        # fx-gap61 axr3: the entry gained a sixth field (the Start menu folder label), so the check names the first five
        self.assertIn('{"terminal", N_("Terminal"), "utilities-terminal", "programs", NULL', shell)
        self.assertIn('"terminal"', (ROOT / 'tests/host/desktop/shell_menu.py').read_text())
        self.assertIn('{"program:terminal", "utilities-terminal"}', (ROOT / 'apps/libdeskui/icon_map.c').read_text())
        self.assertIn('liblua.a', (ROOT / 'apps/desktop/build_desktop.py').read_text())

if __name__ == '__main__':
    unittest.main()
