"""fx-logoncursor: system scenes use the production desktop renderer."""
import os
import json
import runpy
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
SOURCES = ('tests/host/security/logon_frame_test.c', 'apps/logon/frame.c', 'apps/logon/ui.c',
           'apps/logon/logon_proto.c', 'apps/logon/render_hooks.c', 'apps/libdeskui/screen.c', 'apps/libdeskui/draw.c',
           # fx-cursors: the compositor decodes .cur/.ani pointers (pointer_image.h)
           # with the libdeskui ICO/CUR decoder, as libdeskui.a links it.
           'apps/libdeskui/keymap.c', 'apps/libdeskui/iconx.c', 'apps/desktop/compositor.c', 'apps/desktop/protocol.c',
           'apps/desktop/theme.c', 'apps/desktop/firstboot.c')


class LogonFrameTests(unittest.TestCase):
    def test_native_loop(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'native-loop'
        sources = ['tests/host/security/logon_native_loop_test.c',
                   *(s for s in SOURCES if not s.startswith('tests/'))]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                        '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'), '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *(str(ROOT / s) for s in sources), '-pthread', '-o', str(program)], check=True)
        subprocess.run([str(program)], check=True)

    def test_syscall_dispatch(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'pointer-dispatch'
        subprocess.run(['clang', '-std=c17', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-flto', '-fuse-ld=lld', '-mllvm', '-inline-threshold=10000',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/security/pointer_dispatch_test.c'), '-o', str(program)], check=True)
        subprocess.run([str(program)], check=True)

    def test_display_read_dispatch(self):
        # fx-hlquit: read(display) reaches the desktop descriptor layer through the real dispatcher.
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'display-read-dispatch'
        subprocess.run(['clang', '-std=c17', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-flto', '-fuse-ld=lld', '-mllvm', '-inline-threshold=10000',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/security/display_read_dispatch_test.c'), '-o', str(program)], check=True)
        subprocess.run([str(program)], check=True, timeout=120)

    def test_i686(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        sdk = ROOT / 'build/tools/ciuki-sdk'
        cc = sdk / 'bin/ciuki-cc'
        self.assertTrue(cc.is_file(), 'prepared SDK required; no image build is performed')
        include = out / 'include/ciuki'
        include.mkdir(parents=True, exist_ok=True)
        (include / 'abi.h').write_bytes((ROOT / 'src/kernel/include/ciuki/abi.h').read_bytes())
        flags = ['-O2', '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                 '-I', str(include.parent), '-I', str(ROOT / 'sdk/sysroot-overlay/include'),
                 '-I', str(ROOT / 'sdk/libreg/include'), '-I', str(ROOT / 'sdk/private'),
                 '-idirafter' + str(ROOT / 'src/kernel/include')]
        for source in ('apps/desktop/desktop.c', 'apps/desktop/input.c', 'apps/desktop/firstboot_native.c',
                       'apps/desktop/compositor.c'):
            subprocess.run([str(cc), *flags, '-c', str(ROOT / source), '-o',
                            str(out / (Path(source).stem + '.o'))], check=True)
        sources = ['apps/logon/ui_main.c', 'apps/logon/client_ciuki.c',
                   *(s for s in SOURCES if not s.startswith('tests/') and s != 'apps/desktop/firstboot.c')]
        # fx-acctpics: the shipped LOGON_UI links libdeskui.a (build_logon.py) for the account pictures.
        # Build this test's archive from the same units as build_desktop.py,
        # rather than depending on a desktop built from another source state.
        objects = []
        for source in (*sorted((ROOT / 'apps/libdeskui').glob('*.c')),
                       *(ROOT / 'apps/desktop' / name for name in ('protocol.c', 'compositor.c', 'theme.c'))):
            obj = out / ('deskui_' + source.stem + '.o')
            subprocess.run([str(cc), *flags, '-c', str(source), '-o', str(obj)], check=True)
            objects.append(obj)
        libdeskui = out / 'libdeskui.a'
        libdeskui.unlink(missing_ok=True)
        ar = json.loads((sdk / 'manifest.json').read_text())['tools']['llvm-ar']['path']
        subprocess.run([ar, 'rcsD', str(libdeskui), *map(str, objects)], check=True)
        subprocess.run([str(cc), *flags, *(str(ROOT / s) for s in sources), str(libdeskui), '-Wl,--gc-sections',
                        '-o', str(out / 'logon-ui')], check=True)
        # A static link can succeed with unresolved weak shell hooks. Shipped
        # LOGON_UI must satisfy the same strict ELF check as the app builder.
        checker = runpy.run_path(str(ROOT / 'sdk/tests/check_sdk.py'))
        checker['inspect'](out / 'logon-ui')
        # fx-hostred: a0d8ed70e (the canonical build of 09e80a3cf stopped in
        # apps/logon) made the app builder accept the restore-frame record's
        # two weak hooks (check_sdk.py OPTIONAL_WEAK): LOGON links the
        # compositor without desktop.c, and both calls are guarded
        # (compositor.c fx-restoreframe). Those two may stay undefined, weak,
        # while the app builder allows them; any other undefined symbol, or a
        # strong one, still fails.
        hooks = {'desk_restore_outside_collect', 'desk_restore_outside_line'} & checker['OPTIONAL_WEAK']
        undefined = [line.split() for line in subprocess.check_output(['nm', '-u', str(out / 'logon-ui')],
                                                                     text=True).splitlines() if line.strip()]
        self.assertEqual([u for u in undefined if u[0] != 'w' or u[-1] not in hooks], [])
        # Reused compositor embeds upstream region code with internal linkage.
        # Neither it nor any new toolkit definition may collide with the SDK.
        def exports(path):
            lines = subprocess.check_output(['nm', '-g', '--defined-only', str(path)], text=True).splitlines()
            return {line.split()[-1] for line in lines if len(line.split()) >= 3}
        symbols = exports(out / 'compositor.o')
        self.assertFalse(any(s.startswith('pixman_region') for s in symbols))
        # fx-l10n: the header-only intl runtime (sdk/libciuki/intl_runtime.h)
        # defines weak symbols on purpose; a weak definition yields to the
        # SDK's and cannot collide, so only strong definitions are compared.
        weak = {line.split()[-1] for line in subprocess.check_output(
                    ['nm', '-g', '--defined-only', str(out / 'compositor.o')], text=True).splitlines()
                if len(line.split()) >= 3 and line.split()[-2] in ('W', 'V')}
        sdk_symbols = set().union(*(exports(p) for p in (sdk / 'sysroot/lib').glob('*.a')))
        self.assertFalse((symbols - weak) & sdk_symbols, sorted((symbols - weak) & sdk_symbols))
        kernel_flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        for source in ('grants', 'syscalls_file'):
            subprocess.run(['clang', *kernel_flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                            str(ROOT / f'src/kernel/proc/{source}.c'), '-o', str(out / (source + '.o'))], check=True)
        print('i686 logon link, desktop/input/firstboot/grants compilation and nm symbol audit PASS')

    def test_shared_frames(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'frames'
        command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                   '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                   *(str(ROOT / source) for source in SOURCES),
                   str(ROOT / 'tests/host/security/trusted_render_grant.c'), '-pthread', '-o', str(program)]
        subprocess.run(command, check=True)
        subprocess.run([str(program)], check=True, env=dict(os.environ))

    def test_latency(self):
        """fx-logon-latency: settle re-query, hover/typing damage-only redraw,
        static-layer cache invalidation and the T23 first-frame cost bound."""
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'latency'
        sources = ['tests/host/security/logon_latency_test.c', *(s for s in SOURCES if not s.startswith('tests/'))]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *(str(ROOT / s) for s in sources), '-pthread', '-o', str(program)], check=True)
        subprocess.run([str(program)], check=True)

    def _program(self, name, test_source):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / name
        sources = [test_source, *(s for s in SOURCES if not s.startswith('tests/'))]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *(str(ROOT / s) for s in sources), '-pthread', '-o', str(program)], check=True)
        return out, program

    def test_motion(self):
        """fx-animfluid: the logon's screen changes dissolve at 60 Hz (12-14
        frames, exact final frame, content-only damage, restart without a
        jump), the progress marquee repaints only its track, and every
        dissolve leaves one "[logon] transition" record."""
        _, program = self._program('motion', 'tests/host/security/logon_motion_test.c')
        result = subprocess.run([str(program)], capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('logon motion: PASS', result.stdout)

    def test_repaint_areas(self):
        """fx-logonui: clock, caret, typing, focus and hover repaint only their
        controls; partial repaints equal full ones; plain motion paints nothing."""
        _, program = self._program('repaint', 'tests/host/security/logon_repaint_test.c')
        result = subprocess.run([str(program)], capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('logon repaint: PASS', result.stdout)
        for event in ('keystroke', 'caret-blink', 'tab-focus', 'hover-tile', 'hover-link', 'hover-bar-icon',
                      'hover-button', 'clock-minute'):
            line = next(l for l in result.stdout.splitlines() if l.startswith('REPAINT ' + event + ' '))
            painted = int(line.split('painted_px=')[1].split()[0])
            self.assertLess(painted, 640 * 480 // 8, line)

    def test_screens_layout(self):
        """fx-logonui: every session screen in English and Italian, three
        palettes and two themes: no text or control outside its region, no
        overlap, no clipped caption, reachable at every screen size, every
        palette's text at least 4.5:1. CIUKI_LOGONUI_FRAMES=<dir> keeps PNGs."""
        out, program = self._program('screens', 'tests/host/security/logon_screens.c')
        locale = out / 'locale'
        l10n = runpy.run_path(str(ROOT / 'scripts/l10n.py'))
        l10n['compile_all'](ROOT, locale)
        portrait = out / 'portrait.xrgb'
        portrait.write_bytes(runpy.run_path(str(ROOT / 'apps/desktop/convert_portrait.py'))['convert'](
            ROOT / 'assets/brand/ciuki-logo.png'))
        shots = os.environ.get('CIUKI_LOGONUI_FRAMES')
        base = {k: v for k, v in os.environ.items() if k not in ('LC_ALL', 'LC_MESSAGES', 'LANG', 'CIUKI_LOCALE_DIR')}
        languages = {'en': {'LC_ALL': 'C'}, 'it': {'LC_MESSAGES': 'it_IT.UTF-8', 'CIUKI_LOCALE_DIR': str(locale)}}
        sizes = '640x480,800x600,1024x768,1280x1024,1366x768,1920x1080'
        runs = [(language, palette, 'Ciuki Blue') for language in languages for palette in ('0', '1', '2')]
        runs += [(language, '0', 'Platinum') for language in languages]
        for language, palette, theme in runs:
            with self.subTest(language=language, palette=palette, theme=theme):
                target = '-'
                if shots and palette == '0' and theme == 'Ciuki Blue':
                    target = out / ('frames-' + language)
                    target.mkdir(exist_ok=True)
                    for old in target.glob('*.xrgb'):
                        old.unlink()
                result = subprocess.run([str(program), str(target), str(portrait),
                                         '1024x768,800x600' if target != '-' else sizes, palette, theme],
                                        env={**base, **languages[language]}, capture_output=True, text=True, timeout=600)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('PASS logon screens rendered', result.stdout)
                if target != '-':
                    from PIL import Image
                    Path(shots).mkdir(parents=True, exist_ok=True)
                    for frame in sorted(target.glob('*.xrgb')):
                        name, size = frame.stem.rsplit('-', 1)
                        w, h = map(int, size.split('x'))
                        Image.frombytes('RGB', (w, h), frame.read_bytes(), 'raw', 'BGRX').save(
                            Path(shots) / f'{name}-{size}-{language}.png')
                    # the layout and mapping checks also run at every size
                    result = subprocess.run([str(program), '-', str(portrait), sizes, palette, theme],
                                            env={**base, **languages[language]}, capture_output=True, text=True, timeout=600)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_sessionend_glue(self):
        """fx-sessionend: the desktop glue (session_screen.c) covers, steps
        aside for a program's own prompt, binds no frame for an unchanged
        state, maps the card's controls to the existing actions and holds
        the card after Log Off until LOGON or the interim gate takes over."""
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'sessionend-glue'
        sources = ['tests/host/security/sessionend_glue_test.c', 'apps/desktop/session_screen.c', 'apps/desktop/session_compose.c',
                   *(s for s in SOURCES if not s.startswith('tests/') and s != 'apps/logon/render_hooks.c')]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *(str(ROOT / s) for s in sources), '-pthread', '-o', str(program)], check=True)
        result = subprocess.run([str(program)], env={**os.environ, 'LC_ALL': 'C'}, capture_output=True, text=True, timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS session-end glue', result.stdout)

    def test_sessionend_screens(self):
        """fx-sessionend: the desktop's session-end card in every state and
        LOGON_UI's session-end screens, English and Italian: layout, mapping,
        a hand-over that changes only the status (none for Log Off), stable
        medallion and title, partial repaints, keyboard. Frames for review
        with CIUKI_SESSIONEND_FRAMES=<dir> (PNG per state, size and language,
        plus contact sheets)."""
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'sessionend'
        sources = ['tests/host/security/sessionend_screens.c', 'apps/desktop/session_compose.c',
                   *(s for s in SOURCES if not s.startswith('tests/'))]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *(str(ROOT / s) for s in sources), '-pthread', '-o', str(program)], check=True)
        locale = out / 'locale'
        l10n = runpy.run_path(str(ROOT / 'scripts/l10n.py'))
        l10n['compile_all'](ROOT, locale)
        portrait = out / 'portrait.xrgb'
        portrait.write_bytes(runpy.run_path(str(ROOT / 'apps/desktop/convert_portrait.py'))['convert'](
            ROOT / 'assets/brand/ciuki-logo.png'))
        shots = os.environ.get('CIUKI_SESSIONEND_FRAMES')
        base = {k: v for k, v in os.environ.items() if k not in ('LC_ALL', 'LC_MESSAGES', 'LANG', 'CIUKI_LOCALE_DIR')}
        languages = {'en': {'LC_ALL': 'C'}, 'it': {'LC_MESSAGES': 'it_IT.UTF-8', 'CIUKI_LOCALE_DIR': str(locale)}}
        for language, env in languages.items():
            with self.subTest(language=language):
                result = subprocess.run([str(program), '-', str(portrait), '640x480,800x600,1024x768,1280x1024,1366x768,1920x1080'],
                                        env={**base, **env}, capture_output=True, text=True, timeout=600)
                print(result.stdout, end='')
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('PASS session-end screens rendered', result.stdout)
                self.assertIn('HANDOVER handover-logoff differ_px=0 outside_status_px=0', result.stdout)
                if not shots:
                    continue
                target = out / ('sessionend-' + language)
                target.mkdir(exist_ok=True)
                for old in target.glob('*.xrgb'):
                    old.unlink()
                result = subprocess.run([str(program), str(target), str(portrait), '800x600,1024x768'],
                                        env={**base, **env}, capture_output=True, text=True, timeout=600)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                from PIL import Image
                Path(shots).mkdir(parents=True, exist_ok=True)
                for frame in sorted(target.glob('*.xrgb')):
                    name, size = frame.stem.rsplit('-', 1)
                    w, h = map(int, size.split('x'))
                    Image.frombytes('RGB', (w, h), frame.read_bytes(), 'raw', 'BGRX').save(
                        Path(shots) / f'{name}-{size}-{language}.png')


if __name__ == '__main__':
    unittest.main()
