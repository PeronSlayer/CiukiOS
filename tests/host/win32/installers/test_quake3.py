"""f7: the original Quake III Arena demo (1.11) to its first rendered menu frames on the host.

quake3.exe runs unmodified on the confined i386 H1 adapter in its game mode
(`game-exec`, tests/host/win32/installers/h1_game.c): the production PE
DLLs of this tree (build/apps/win32: kernel32, user32, gdi32, opengl32 with
the software renderer, dinput, dsound, wsock32, winmm, ole32 and the reused
Wine DLLs) load it, the H1 file and registry services serve C:\\Q3Ademo, and
h1_game.c stands in for the desktop (window surfaces, focus, the full-screen
lease), the thread message queue and the display query. No QEMU, no image.

The game files are the id Software demo payload and are never committed:
the test looks for the installed tree (quake3.exe, demoq3/pak0.pk3) in
$CIUKI_Q3A_DEMO, build/downloads/win32/q3a-demo-installed/Q3Ademo or
build/lead-scratch/q3-installed/Q3Ademo, and skips without it. Run:
  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_quake3
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import time
import unittest

from scripts.win32 import installer_fixture as fixture
from . import host_services, test_flow_fixtures

ROOT = Path(__file__).resolve().parents[4]
OUT = test_flow_fixtures.OUT / 'quake3'
EXE_SHA256 = '2c0dd4d06e3282e0abc41ebc8e84e2d9868a17182ac175b232a9bb604a8269a3'
PAK_SIZE = 46853694
CANDIDATES = ('build/downloads/win32/q3a-demo-installed/Q3Ademo', 'build/lead-scratch/q3-installed/Q3Ademo')


def file_icon_tool():
    """tests/host/desktop/file_icon_tool.py (fx-exeicons), loaded by path."""
    import importlib.util
    spec = importlib.util.spec_from_file_location('file_icon_tool', ROOT / 'tests/host/desktop/file_icon_tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def game_tree():
    """The installed demo tree, or None (never fetched or copied into tracked files)."""
    paths = ([Path(os.environ['CIUKI_Q3A_DEMO'])] if os.environ.get('CIUKI_Q3A_DEMO') else []) + \
        [ROOT / c for c in CANDIDATES]
    for path in paths:
        exe, pak = path / 'quake3.exe', path / 'demoq3/pak0.pk3'
        if exe.is_file() and pak.is_file() and pak.stat().st_size == PAK_SIZE and \
                hashlib.sha256(exe.read_bytes()).hexdigest() == EXE_SHA256:
            return path
    return None


def tga_pixels(data):
    """Uncompressed 24/32-bit TGA (Quake III screenshot): width, height, RGB rows bottom-up."""
    idlen, cmap, kind = data[0], data[1], data[2]
    width, height, bpp = struct.unpack_from('<HHB', data, 12)
    if cmap or kind != 2 or bpp not in (24, 32):
        raise ValueError('not an uncompressed true-colour TGA')
    step = bpp // 8
    pixels = data[18 + idlen:]
    return width, height, [(pixels[i + 2], pixels[i + 1], pixels[i]) for i in range(0, width * height * step, step)]


class Quake3DemoTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.game = game_tree()
        if cls.game is None:
            raise unittest.SkipTest('Quake III Arena demo tree absent (install it from Q3ADemo.exe; see '
                                    'docs/validation/f7-quake3-demo-2026-10-25.md)')
        OUT.mkdir(parents=True, exist_ok=True)
        try:
            fixture.build(test_flow_fixtures.OUT / 'fixtures')
        except FileNotFoundError as error:
            raise unittest.SkipTest(str(error)) from error

    def run_game(self, arguments, timeout):
        program = test_flow_fixtures.h1_program(test_flow_fixtures.OUT / 'fixtures', self)
        library, _, _ = host_services.build_bridge(test_flow_fixtures.OUT / 'services')
        root = OUT / 'root'
        shutil.rmtree(root, ignore_errors=True)
        service = host_services.Services(root, library, program)
        service.request_timeout = timeout
        target = root / 'C/Q3Ademo/demoq3'
        target.mkdir(parents=True)
        for name in ('quake3.exe', 'demoq3/pak0.pk3'):
            done = subprocess.run(['cp', '--reflink=auto', '--', str(self.game / name), str(root / 'C/Q3Ademo' / name)])
            self.assertEqual(done.returncode, 0, name)
        frames = OUT / 'q3-frames'
        shutil.rmtree(frames, ignore_errors=True)
        work = Path.cwd()
        os.chdir(OUT)  # the adapter writes PPM frames into ./q3-frames when it exists
        try:
            began = time.monotonic()
            child = service.start_adapter(['game-exec', 'C:\\Q3Ademo\\quake3.exe',
                                           '"C:\\Q3Ademo\\quake3.exe" ' + arguments], 'quake3', cwd='C:\\Q3Ademo')
            code, output = child.finish(timeout)
            seconds = time.monotonic() - began
        finally:
            os.chdir(work)
        (OUT / 'adapter.log').write_text(output)
        log = (target / 'qconsole.log').read_text(errors='replace') if (target / 'qconsole.log').is_file() else ''
        (OUT / 'qconsole.log').write_text(log)
        return code, output, log, seconds, root

    @staticmethod
    def gl_profile(output):
        """The adapter's GL call profile: (frames, total calls, [(name, calls)] descending)."""
        total = re.search(r'^GAME gl total=(\d+) names=\d+ frames=(\d+)', output, re.M)
        calls = [(m[1], int(m[2])) for m in re.finditer(r'^GAME gl name=(\S+) calls=(\d+)', output, re.M)]
        return (int(total[2]), int(total[1]), calls) if total else (0, 0, calls)

    @staticmethod
    def profile_text(output, top=12):
        frames, total, calls = Quake3DemoTests.gl_profile(output)
        if not frames:
            return 'no GL profile'
        return f'{total / frames:.0f} GL calls/frame: ' + ', '.join(
            f'{name} {count / frames:.1f}' for name, count in calls[:top])

    def test_failed_fullscreen_lease(self):
        code, output, log, _, _ = self.run_game(
            '+set logfile 2 +set ciuki_lease_eio 1 +set ciuki_close_after_eio 1 '
            '+wait 80 +quit', 90)
        self.assertIn('GAME lease injected result=-5', output)
        self.assertRegex(log, r'calling CDS:.*failed')
        self.assertIn(code, (0, 1), output[-4000:] + log[-4000:])
        self.assertNotIn('GAME watchdog:', output)
        self.assertTrue('kind=window' in output or 'GAME close after failed lease' in output,
                        output[-4000:] + log[-4000:])

    def test_menu_frames_through_opengl32_and_the_lease(self):
        # Quake III's "wait N" counts Cbuf_Execute calls and Com_Frame makes
        # two per frame (qcommon/common.c), so 200 waits are about 100 frames.
        # Startup commands other than +set skip the id logo cinematic
        # (Com_Init: "cinematic idlogo.RoQ" only without them), so the
        # screenshot is the main menu at any frame rate.
        code, output, log, seconds, root = self.run_game('+set logfile 2 +wait 200 +screenshot +wait 5 +quit', 300)
        self.assertEqual(code, 0, output[-4000:] + log[-4000:])
        self.assertNotIn('REPORT action=1', output)
        # Display settings, pixel format, context and extensions (win_glimp.c GLW_* messages).
        for line in ('...calling LoadLibrary( \'C:\\WINDOWS\\SYSTEM\\opengl32.dll\' ): succeeded',
                     '...calling CDS: ok', '...created window@0,0 (640x480)', '...hardware acceleration found',
                     '...creating GL context: succeeded', '...making context current: succeeded',
                     '...using GL_ARB_multitexture', '...using GL_EXT_compiled_vertex_array',
                     'MODE: 3, 640 x 480 fullscreen',
                     'GL_RENDERER: CiukiOS', '----- finished R_Init -----', 'Loading vm file vm/ui.qvm.'):
            self.assertIn(line, log)
        self.assertNotIn('Low Desktop Color Depth', output)
        # The pixel format Quake III asked for first (32-bit colour, 24-bit depth,
        # 8-bit stencil) exists since f7-08; the device gamma ramp is accepted in
        # full screen (GDI ramp -> opengl32 W32_DISPLAY_GAMMA on the lease), so
        # the game uses hardware gamma with overbright bits.
        self.assertRegex(log, r'PIXELFORMAT: color\(32-bits\) Z\(24-bit\) stencil\(8-bits\)')
        self.assertRegex(log, r'GAMMA: hardware w/ \d overbright bits')
        # Frames reach the display lease (W32_DISPLAY_FRAME) at the mode the game set.
        frames = [int(n) for n in re.findall(r'^GAME frame n=(\d+) kind=lease size=640x480x32 ', output, re.M)]
        summary = re.search(r'^GAME summary frames=(\d+) .* refused_frames=(\d+) gamma_records=(\d+) first_to_last_ms=(\d+)', output, re.M)
        self.assertTrue(frames and summary, output[-3000:])
        count, refused, gamma, span = (int(summary[i]) for i in (1, 2, 3, 4))
        self.assertGreaterEqual(gamma, 1)
        self.assertGreaterEqual(count, 80)
        self.assertEqual(refused, 0)
        # The GL call profile (export-table thunks of h1_game.c): the menu is
        # drawn with textured quads through the vertex arrays and
        # glDrawElements; the extension entry points fetched with
        # wglGetProcAddress are counted too.
        frames, total, calls = self.gl_profile(output)
        self.assertGreaterEqual(frames, count)
        named = dict(calls)
        for name in ('glDrawElements', 'glBindTexture', 'glTexCoordPointer', 'glVertexPointer', 'glColorPointer',
                     'glLockArraysEXT', 'glUnlockArraysEXT', 'glClear', 'glReadPixels', 'glTexImage2D'):
            self.assertIn(name, named, calls[:30])
        self.assertGreater(named['glDrawElements'], count)
        self.assertEqual(named['glReadPixels'], 1)  # the screenshot
        self.assertGreater(total, 20 * count)
        # The menu screenshot (glReadPixels through opengl32): the red "SINGLE
        # PLAYER" item and the black background of the main menu.
        shots = sorted((root / 'C/Q3Ademo/demoq3/screenshots').glob('shot*.tga'))
        self.assertTrue(shots, log[-2000:])
        width, height, pixels = tga_pixels(shots[0].read_bytes())
        self.assertEqual((width, height), (640, 480))
        red = sum(1 for r, g, b in pixels if r > 150 and g < 90 and b < 90)
        black = sum(1 for r, g, b in pixels if r < 16 and g < 16 and b < 16)
        self.assertGreater(red, 2000)
        self.assertGreater(black, width * height // 3)
        rate = count * 1000 / span if span else 0
        print(f'\nQuake III menu on the H1 host: {count} frames in {span} ms ({rate:.1f} frames/s), '
              f'run {seconds:.1f} s, screenshot {shots[0].name}: red {red} black {black}; '
              + self.profile_text(output))

    def test_console_typing_through_window_messages(self):
        """Typing in the console the way the desktop delivers keys (KEY down
        with TEXT, then KEY up, on consecutive lease frames): Quake III reads
        WM_KEYDOWN/WM_CHAR (win_wndproc.c) and echoes the entered line as
        "]text" (Console_Key). In QEMU every other keystroke was lost."""
        text = 'echo ciuki typing q3dm17 demo001'
        for pacing in ('+set ciuki_keys_gap 3', '+set ciuki_keys_gap 0', '+set ciuki_keys_burst 1'):
            code, output, log, seconds, root = self.run_game(
                f'+set logfile 2 +set ciuki_keys "{text}" {pacing} +wait 1200 +quit', 600)
            self.assertEqual(code, 0, output[-4000:] + log[-4000:])
            self.assertIn('GAME keys done', output, output[-3000:])
            # Outside a game the console prepends a backslash (Console_Key) and
            # echoes the line as "]\\text".
            echoed = re.findall(r'^\]\\?(.*)$', log, re.M)
            print(f'\nQuake III console typing on the H1 host ({pacing[5:]}): echoed {echoed}, run {seconds:.0f} s')
            self.assertEqual(echoed, [text], log[-3000:])   # the typed line, complete and in order

    def test_timedemo_demo001_headless(self):
        """The arena demo as a timedemo (every demo frame rendered once, as fast
        as the renderer goes), to the console's "N frames, S seconds: R fps"
        line; "nextdemo quit" ends the program when the demo completes
        (cl_main.c CL_DemoCompleted, CL_NextDemo). Minutes to an hour on the
        software renderer: opt in with CIUKI_Q3A_TIMEDEMO=1 (a mode number,
        e.g. 0 for 320x240, selects r_mode; the default 3 is 640x480)."""
        mode = os.environ.get('CIUKI_Q3A_TIMEDEMO', '')
        if not mode:
            self.skipTest('set CIUKI_Q3A_TIMEDEMO=1 (or an r_mode number) for the timedemo evidence run')
        mode = mode if mode.isdigit() and mode != '1' else '3'
        code, output, log, seconds, root = self.run_game(
            f'+set logfile 2 +set r_mode {mode} +set nextdemo quit +set timedemo 1 +demo demo001', 3500)
        self.assertEqual(code, 0, output[-4000:] + log[-4000:])
        self.assertNotIn('REPORT action=1', output)
        result = re.search(r'^(\d+) frames, ([\d.]+) seconds: ([\d.]+) fps', log, re.M)
        self.assertTrue(result, log[-3000:])
        summary = re.search(r'^GAME summary frames=(\d+) .* refused_frames=(\d+) gamma_records=\d+ first_to_last_ms=(\d+) .* lease=(\S+)',
                            output, re.M)
        self.assertTrue(summary, output[-3000:])
        self.assertEqual(int(summary[2]), 0)
        for line in ('Loading vm file vm/cgame.qvm.', 'CL_InitCGame:'):
            self.assertIn(line, log)
        frames, total, calls = self.gl_profile(output)
        mode_line = re.search(r'^MODE: .*$', log, re.M)
        print(f'\nQuake III timedemo demo001 on the H1 host ({mode_line[0] if mode_line else "?"}): '
              f'{result[1]} frames, {result[2]} s: {result[3]} fps (console); presented {summary[1]} frames '
              f'in {summary[3]} ms, run {seconds:.0f} s; ' + self.profile_text(output, 24))
        (OUT / 'timedemo-profile.txt').write_text(
            f'{result[0]}\n' + '\n'.join(f'{name} {count} {count / frames:.2f}' for name, count in calls) + '\n')


INSTALLER = ROOT / 'third_party/games/q3a-demo-installer/Q3ADemo.exe'
INSTALLER_SHA256 = '6af96cb1b5c97535c9923d8855ca85ec21b21b65b48738b2c5e674e17c65835d'
PROGRAMS = 'Quake 3 Arena Demo'
SHORTCUTS = {'quake3.lnk', 'readme.lnk', 'Remove Quake 3 Arena Demo.lnk', 'Extras/Announcements & News.lnk',
             'Extras/Challenge Ladders & Leagues.lnk', 'Extras/Current Player Statistics & Rankings.lnk',
             'Extras/Discussion Forums.lnk', 'Extras/Team (Clan) Listings.lnk',
             'Extras/Play Quake 3 Arena on Mplayer.com.lnk', 'Extras/Help/HELP!.lnk'}


class Quake3InstallerTests(unittest.TestCase):
    """fx-q3vise: the original Q3ADemo.exe (Installer VISE 3.x) from its
    Welcome page to its exit on the H1 adapter in game mode, with the
    production builtins, the reused Wine DLLs and the w32srv registry of the
    image. h1_game.c presses Enter (Y on the licence page) on each untitled
    wizard page that has stayed unchanged for 4 s. At the end the VISE engine
    opens each Start-menu folder it filled (ShellExecuteEx, no verb) and polls
    FindWindow("CabinetWClass", path or name) for up to 5 s per shortcut
    without pumping messages; on the T23 (image 6c3b7800) ten such waits made
    the installer "not responding" until End Task. On Windows 98 Explorer's
    folder window answers at once."""

    def test_install_to_the_end(self):
        if not INSTALLER.is_file() or hashlib.sha256(INSTALLER.read_bytes()).hexdigest() != INSTALLER_SHA256:
            self.skipTest('Q3ADemo.exe absent or differs from third_party/games/q3a-demo-installer/UPSTREAM.json')
        OUT.mkdir(parents=True, exist_ok=True)
        try:
            fixture.build(test_flow_fixtures.OUT / 'fixtures')
        except FileNotFoundError as error:
            raise unittest.SkipTest(str(error)) from error
        program = test_flow_fixtures.h1_program(test_flow_fixtures.OUT / 'fixtures', self)
        library, _, _ = host_services.build_bridge(test_flow_fixtures.OUT / 'services')
        root = OUT / 'installer-root'
        shutil.rmtree(root, ignore_errors=True)
        service = host_services.Services(root, library, program)
        service.request_timeout = 600
        # sec-user-02: the image ships the installer in the protected store
        # (scripts/q3a_demo.py); the desktop shortcut uses it as working directory.
        folder = root / 'C/Programs/Installers/Quake III Arena Demo'
        folder.mkdir(parents=True)
        done = subprocess.run(['cp', '--reflink=auto', '--', str(INSTALLER), str(folder)])
        self.assertEqual(done.returncode, 0)
        image = 'C:\\Programs\\Installers\\Quake III Arena Demo\\Q3ADemo.exe'
        began = time.monotonic()
        child = service.start_adapter(['game-exec', image, f'"{image}" +set ciuki_installer 4000 +set ciuki_installer_max 8 '
                                       '+set ciuki_installer_keys .y +set ciuki_installer_untitled 1'],
                                      'Q3ADemo', cwd='C:\\Programs\\Installers\\Quake III Arena Demo')
        code, output = child.finish(600)
        seconds = time.monotonic() - began
        (OUT / 'installer.log').write_text(output)
        self.assertEqual(code, 0, output[-4000:])
        self.assertIn('TERMINATE 0', output)
        for marker in ('GAME watchdog:', 'REPORT action='):
            self.assertNotIn(marker, output)
        # The game is installed (the same 1.11 executable as the game tests).
        self.assertEqual(hashlib.sha256((root / 'C/Q3Ademo/quake3.exe').read_bytes()).hexdigest(), EXE_SHA256)
        self.assertEqual((root / 'C/Q3Ademo/demoq3/pak0.pk3').stat().st_size, PAK_SIZE)
        menu = root / 'C/WINDOWS/Start Menu/Programs' / PROGRAMS
        self.assertEqual({p.relative_to(menu).as_posix() for p in menu.rglob('*.lnk')}, SHORTCUTS)
        # Each Start-menu folder is opened once, in Files (the desktop's
        # DESK_V3_LAUNCH), as Explorer opens it once and then only activates it.
        launches = re.findall(r'^GAME launch title=files argument=(.+) ms=(\d+)$', output, re.M)
        base = '/WINDOWS/Start Menu/Programs/' + PROGRAMS
        self.assertEqual(sorted(path for path, _ in launches), [base, base + '/Extras', base + '/Extras/Help'])
        # From the first folder to the Finished page (the last untitled window)
        # the engine no longer waits: ten five-second FindWindow loops before.
        # An untitled create: 36 payload bytes, or 44 with the versioned
        # hidden-at-create state record (fx-hiddencreate).
        pages = [int(ms) for ms in re.findall(r'^GAME desktop op=2 window=\d+ generation=\d+ bytes=(?:52|60)(?: [a-z]+=\S+)* ms=(\d+)$', output, re.M)]
        end = pages[-1] - int(launches[0][1])
        self.assertLess(end, 10000, output[-4000:])
        # The FindWindow polling cost 710,110 w32srv requests on the H1 host before.
        requests = int(re.search(r'^STATS kernel_records=\d+ kernel_enosys=\d+ server_requests=(\d+)', output, re.M)[1])
        self.assertLess(requests, 50000)
        print(f'\nQuake III installer (VISE) on the H1 host: run {seconds:.0f} s, first folder to Finished page '
              f'{end} ms, {requests} w32srv requests, {len(launches)} folders opened')
        # fx-exeicons: the shortcut the installer created shows the game's own
        # icon (quake3.exe's first icon group), through libdeskui's service.
        tool = file_icon_tool()
        binary = tool.build(OUT / 'icons')
        game = tool.extract_fnv(binary, root / 'C/Q3Ademo/quake3.exe')
        self.assertIsNotNone(game)
        shortcut = tool.resolve(binary, root / 'C', '/WINDOWS/Start Menu/Programs/' + PROGRAMS + '/quake3.lnk')
        self.assertEqual((shortcut['own'], shortcut.get('loaded')), ('1', '1'), shortcut)
        if shortcut['file'].lower() == '/q3ademo/quake3.exe' and shortcut['index'] == '0':
            self.assertEqual(shortcut['fnv'], game)
        print(f"quake3.lnk icon: {shortcut['file']},{shortcut['index']} fnv={shortcut['fnv']} (quake3.exe: {game})")
        shutil.rmtree(root, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()
