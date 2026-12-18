"""Protocol v3 production harness; deterministic frames are host evidence only."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import unittest
from .test_desktop import ROOT, SHELL_SOURCES, load, CONTROL_INCLUDES
from .frame_review import capture


def build_fixture(work, env, substitute=None):
    work.mkdir(parents=True, exist_ok=True)
    binary = work / 'v3-test'
    sources = [ROOT / 'apps/desktop' / n for n in ('protocol.c', 'client.c', 'input.c', 'compositor.c', 'theme.c')]
    sources += SHELL_SOURCES
    sources += [ROOT / 'apps/libdeskui' / n for n in ('icons.c', 'icon_map.c', 'iconx.c', 'fileicon.c', 'v3.c')]
    sources += [ROOT / 'tests/host/desktop' / n for n in ('fake.c', 'v3_test.c')]
    sources += [ROOT/'tests/host/fullscreen_model_client.c']
    if substitute:  # fx-modeseam round 2: an earlier revision of a desktop unit (comparison builds)
        sources = [substitute.get(source, source) for source in sources]
    subprocess.run(['cc', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-include',
                    str(ROOT / 'tests/host/desktop/replay_base.h'), '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    '-I', str(ROOT / 'apps/desktop'), '-I', str(ROOT / 'src/kernel/include'),
                    *(str(s) for s in sources), '-ldl', '-o', str(binary)], check=True, env=env)
    return binary


class DesktopV3Tests(unittest.TestCase):
    def test_protocol_lifecycle_input_shell_and_frames(self):
        out = ROOT / 'build/codex/f5-09-frames'
        out.mkdir(parents=True, exist_ok=True)
        work = ROOT / 'build/host/desktop-v3'
        work.mkdir(parents=True, exist_ok=True)
        portrait = work / 'portrait.xrgb'
        converter = load('v3_portrait', ROOT / 'apps/desktop/convert_portrait.py')
        portrait.write_bytes(converter.convert(ROOT / 'assets/brand/ciuki-logo.png'))
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        binary = build_fixture(work, env)
        result = subprocess.run([str(binary), str(portrait), str(out)], env=env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-ddraw8 LEASE_EVENT', result.stdout)
        self.assertIn('PASS fx-glerror desktop:', result.stdout)
        self.assertIn('PASS fx-hlblack3 holder dialog:', result.stdout)
        self.assertIn('PASS fx-hlquit CDS holder dialog:', result.stdout)
        self.assertIn('RESULT fx-w32resize desktop failures=0', result.stdout)   # fx-w32resize
        self.assertIn('PASS fx-w32resize desktop:', result.stdout)
        self.assertIn('PASS fx-mouseaccel volatile mouse tuple/speed', result.stdout)
        self.assertIn('PASS fx-mouseaccel normal/shutdown motion:', result.stdout)
        self.assertIn('PASS fx-mouseaccel desktop logon/lock gate:', result.stdout)
        self.assertIn('PASS fx-followups1 Win32 tooltips fade in on show', result.stdout)
        self.assertIn('PASS fx-gamekeys v3 slow client', result.stdout)
        self.assertIn('PASS fx-bksp desktop TEXT routing', result.stdout)
        self.assertIn('PASS fx-q3keys stale Alt chord', result.stdout)
        self.assertIn('PASS fx-scperf round 3 desktop: COVER route', result.stdout)
        self.assertIn('PASS fx-scperf round 3 desktop: a quiet client', result.stdout)
        self.assertIn('PASS fx-alttab CDS (Quake III)', result.stdout)
        self.assertIn('PASS fx-alttab return paths', result.stdout)
        self.assertIn('PASS fx-alttab DirectDraw:', result.stdout)
        self.assertIn('PASS fx-alttab round 2 Worms:', result.stdout)
        self.assertIn('PASS fx-q3tab Quake III\'s hidden console', result.stdout)
        self.assertIn('PASS fx-q3tab activation class', result.stdout)
        self.assertIn('PASS fx-deskfocus desktop: capture, clip, relative and hidden pointer kept across windows of the same program', result.stdout)   # fx-deskfocus
        self.assertIn('PASS fx-deskfocus round 2 desktop: the pointer state follows the thread input', result.stdout)   # fx-deskfocus round 2
        self.assertIn('PASS fx-deskfocus round 3 desktop: a capture asked by a background thread input is accepted and dormant', result.stdout)   # fx-deskfocus round 3
        self.assertIn('PASS fx-sshchk round 5 SETTING_CHANGED', result.stdout)
        self.assertIn('PASS fx-sshchk round 6 SETTING_CHANGED from a Win32 broadcast', result.stdout)
        self.assertIn('PASS fx-sshchk round 7 SETTING_CHANGED topics', result.stdout)
        self.assertIn('PASS fx-sshchk round 8 SYSCOLORS', result.stdout)
        self.assertIn('PASS fx-q3resp resident desktop snapshots', result.stdout)
        self.assertIn('PASS fx-ghl: a program that reads nothing', result.stdout)
        self.assertIn('PASS fx-t23logs X1 desktop:', result.stdout)
        self.assertIn('PASS fx-xprocwin round 2 foreground lock', result.stdout)
        self.assertIn('PASS fx-fglock fullscreen:', result.stdout)
        self.assertIn('PASS fx-hlreturn round 3 desktop: DESK_FG_MAY', result.stdout)
        self.assertIn('PASS fx-hlreturn round 4 desktop: a refused exclusive window is shown', result.stdout)
        self.assertIn('PASS fx-hlreturn round 6 desktop: a window shown for its display mode', result.stdout)
        self.assertIn('PASS fx-hlupd12u foreground: a program the shell started', result.stdout)
        self.assertIn('PASS fx-xprocwin round 3: programs\' Win32 menus are active menus', result.stdout)
        self.assertIn('PASS fx-xprocwin round 4: USER\'s caption frame is the desktop\'s at 96/120/144 DPI', result.stdout)
        self.assertIn('PASS fx-xprocwin round 5: a program\'s SPI appearance write is mapped back', result.stdout)
        self.assertIn('PASS fx-wormsmouse round 6 desktop: an accepted DESK_V3_WARP is answered with the window at the new position', result.stdout)
        self.assertIn('PASS fx-wormsmouse round 7 desktop: DESK_V3_WINDOW_AT below a window passed over answers the next window down the desktop', result.stdout)
        self.assertIn('PASS fx-wormsupd12u desktop: the holder\'s own lease release (a mode change) keeps its capture and its route, resets its clip; Alt+Tab releases it', result.stdout)
        (ROOT / 'build/codex/f5-09-v3.log').write_text(result.stdout + result.stderr)
        record = {}
        for theme in ('ciuki-blue', 'platinum'):
            for case in ('overlapped', 'popup', 'tool', 'topmost', 'alt-tab', 'alt-tab-committed', 'alt-enter', 'ctrl-alt-del', 'programs-folder', 'crash', 'crash-details', 'restart',*[f'refuse-{i}' for i in range(1,8)],'native-fault','native-fault-details'):
                name = f'{theme}-{case}'
                data = (out / (name + '.xrgb')).read_bytes()
                self.assertEqual(len(data), 800 * 600 * 4)
                record[name] = hashlib.sha256(data).hexdigest()
                capture('f5-09-' + name, data, 800, 600)
        # fx-resize (2026-12-09): ten frames (overlapped, topmost, alt-tab-committed, alt-enter, ctrl-alt-del in both
        # themes) re-pinned for the sizing border without a grip; old/new differ only in the 11x11 box of a window's
        # bottom right frame corner (293,238 or 313,262). docs/validation/fx-resize.md.
        goldens = ROOT / 'tests/host/desktop/v3-goldens.json'
        self.assertEqual(record, json.loads(goldens.read_text()))

    def production_presenter_adapter(self, hlmode_only=False):
        out=ROOT/'build/codex/f5-09-frames'
        out.mkdir(parents=True,exist_ok=True)
        work=ROOT/'build/host/desktop-v3';work.mkdir(parents=True,exist_ok=True)
        portrait=work/'portrait.xrgb'
        converter=load('adapter_portrait',ROOT/'apps/desktop/convert_portrait.py')
        portrait.write_bytes(converter.convert(ROOT/'assets/brand/ciuki-logo.png'))
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0')
        common=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-ffunction-sections','-fdata-sections',
                '-DDESKTOP_ADAPTER_FIXTURE','-I'+str(ROOT/'src/kernel/include')]
        obj=work/'presenter.o'
        subprocess.run([*common,'-Dmain=presenter_baseline_main','-c',
                        str(ROOT/'tests/host/display_present_test.c'),'-o',str(obj)],check=True,env=env)
        sources=[ROOT/'apps/desktop'/n for n in ('protocol.c','client.c','input.c','compositor.c','theme.c','win32_presenter.c')]
        sources+=SHELL_SOURCES
        sources+=[ROOT/'apps/libdeskui'/n for n in ('icons.c','icon_map.c','iconx.c','fileicon.c','v3.c')]
        sources+=[ROOT/'tests/host/desktop'/n for n in ('fake.c','v3_test.c')]
        sources+=[ROOT/'src/kernel/vm'/n for n in ('vga_presenter.c','virtual_vga.c')]
        binary=work/'presenter-adapter-test'
        subprocess.run([*common,'-D_POSIX_C_SOURCE=200809L','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                        '-I'+str(ROOT/'apps/desktop'),*(str(p) for p in sources),str(obj),
                        '-pthread','-Wl,--gc-sections','-o',str(binary)],check=True,env=env)
        args=[binary,'--hlmode-only'] if hlmode_only else [binary,portrait,out]
        result=subprocess.run(args,capture_output=True,text=True,env=env,timeout=30)
        (ROOT/'build/codex/f5-09b2-presenter.log').write_text(result.stdout+result.stderr)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_production_presenter_adapter(self):
        self.production_presenter_adapter()

    def test_hlmode_transient_and_terminal_lease_replies(self):
        self.production_presenter_adapter(hlmode_only=True)

    def test_guest_fixture_and_predicate_dry_run(self):
        import copy
        import sys
        import tempfile
        work=ROOT/'build/host/desktop-v3';work.mkdir(parents=True,exist_ok=True)
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0')
        common=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-ffunction-sections','-fdata-sections',
                '-DDESKTOP_ADAPTER_FIXTURE','-DDESKTOP_GUEST_FIXTURE','-I'+str(ROOT/'src/kernel/include')]
        obj=work/'guest-presenter.o'
        subprocess.run([*common,'-Dmain=presenter_baseline_main','-c',str(ROOT/'tests/host/display_present_test.c'),'-o',str(obj)],check=True,env=env)
        peer=work/'guest-peer.o'
        subprocess.run([*common,'-DDESKTOP_V3_HOST','-Dentry=desktop_v3_peer_entry','-Dmemset=peer_memset','-Dmemcpy=peer_memcpy',
                        '-I'+str(ROOT/'sdk/win32/include'),'-c',str(ROOT/'src/probes/desktop_v3/peer.c'),'-o',str(peer)],check=True,env=env)
        io=work/'guest-io.o'
        subprocess.run([*common,'-I'+str(ROOT/'sdk/win32/include'),'-c',str(ROOT/'apps/w32srv/posix_io.c'),'-o',str(io)],check=True,env=env)
        sources=[ROOT/'apps/desktop'/n for n in ('protocol.c','client.c','input.c','compositor.c','theme.c','win32_presenter.c','v3_fixture.c','win32_registry.c')]
        sources+=SHELL_SOURCES
        sources+=[ROOT/'apps/libdeskui'/n for n in ('icons.c','icon_map.c','iconx.c','fileicon.c','v3.c')]
        sources+=[ROOT/'tests/host/desktop'/n for n in ('fake.c','v3_test.c')]
        sources+=[ROOT/'src/kernel/vm'/n for n in ('vga_presenter.c','virtual_vga.c')]
        sources+=[ROOT/'apps/w32srv'/f'{n}.c' for n in ('registry','storage','directory','defaults')]
        binary=work/'guest-fixture-test'
        subprocess.run([*common,'-D_POSIX_C_SOURCE=200809L','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                        '-I'+str(ROOT/'apps/desktop'),'-I'+str(ROOT/'sdk/win32/include'),
                        '-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),*(str(p) for p in sources),str(obj),str(peer),str(io),
                        '-pthread','-no-pie','-Wl,--gc-sections','-o',str(binary)],check=True,env=env)
        with tempfile.TemporaryDirectory(dir=work) as directory:
            result=subprocess.run([binary,directory],capture_output=True,text=True,env=env,timeout=30)
        (ROOT/'build/codex/f5-09b2-guest-fixture.log').write_text(result.stdout+result.stderr)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        sys.path.insert(0,str(ROOT/'scripts/test'))
        from evidence import Parser, EvidenceError
        case=next(c for c in json.loads((ROOT/'tests/suites/f2-desktop.json').read_text())['cases'] if c['id']=='desktop-v3-integration-qemu-t23')
        # The unchanged isolation battery uses its production kernel controller
        # and deterministic host scheduling; append actual guest-fixture phases.
        kernel=work/'guest-isolation-controller'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/proc/desktop_test.c'),
                        str(ROOT/'tests/host/proc/signal_legacy.c'),str(ROOT/'src/kernel/lib/sha256.c'),
                        str(ROOT/'src/kernel/lib/fmt.c'),str(ROOT/'src/kernel/probes/selector.c'),
                        '-o',str(kernel)],check=True,env=env)
        baseline=subprocess.run([kernel,'--isolation-records'],capture_output=True,text=True,env=env,timeout=30)
        self.assertEqual(baseline.returncode,0,baseline.stdout+baseline.stderr)
        (ROOT/'build/codex/f5-09b2-isolation-model.log').write_text(baseline.stdout+baseline.stderr)
        parser=Parser('12345678','crash-isolation')
        seq=0
        import re
        for output,excluded in ((baseline.stdout,{'END'}),(result.stdout,{'BEGIN'})):
            for line in output.splitlines():
                if not line.startswith('CIUKI_TEST ') or any(f'event={e} ' in line for e in excluded):continue
                seq+=1
                line=re.sub(r'seq=[0-9]+',f'seq={seq:06d}',line)
                parser.feed((line+'\n').encode())
        expected=copy.deepcopy(case['expected'])
        parser.check(expected)
        self.assertEqual(len([r for r in parser.records if r.get('case')=='desktop-v3']),8)
        for row in [r for r in parser.records if r.get('case')=='desktop-v3']:
            row['errors']='1'
            with self.assertRaises(EvidenceError):parser.check(expected)
            row['errors']='0'

    def test_add_remove_page(self):
        out = ROOT / 'build/codex/f5-09-frames'
        out.mkdir(parents=True, exist_ok=True)
        work = ROOT / 'build/host/desktop-v3'
        work.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        icons = load('v3_control_icons', ROOT / 'tests/host/desktop/icon_assets.py')
        ft = load('v3_control_ft', ROOT / 'sdk/freetype/build.py')
        library = ft.host()
        sources = ['tests/host/desktop/v3_control_test.c', 'apps/control/app.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds_name.c', 'src/kernel/lib/sha256.c', 'apps/desktop/power_policy.c', 'apps/systools/devctl.c', 'apps/systools/profiles.c', 'apps/control/driver_pack_ui.c', 'apps/control/display.c',
                   'apps/control/fonts.c', 'sdk/libfont/font.c', 'apps/libdeskui/text_ttf.c', 'apps/desktop/protocol.c',
                   *(f'apps/desktop/{n}.c' for n in ('settings', 'sounds', 'wallpaper', 'image', 'compositor', 'theme')),
                   *(f'apps/libdeskui/{n}.c' for n in ('draw', 'widgets', 'list', 'menu', 'dialog', 'controls', 'commdlg', 'textarea', 'icons', 'icon_map', 'iconx', 'fileicon'))]
        binary = work / 'v3-control-test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-D_POSIX_C_SOURCE=200809L',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', *icons.defines(),
                        '-I', str(ROOT / 'apps/control'), '-I', str(ROOT / 'apps/libdeskui'),
                        '-I', str(ROOT / 'src/kernel/include'), '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *CONTROL_INCLUDES, *ft.includes(), *(str(ROOT / s) for s in sources), str(library), '-pthread', '-lm', '-o', str(binary)],
                       check=True, env=env)
        result = subprocess.run([str(binary), str(out)], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        (ROOT / 'build/codex/f5-09-control.log').write_text(result.stdout + result.stderr)
        record = {}
        for theme in ('ciuki-blue', 'platinum'):
            name = theme + '-add-remove'
            data = (out / (name + '.xrgb')).read_bytes()
            self.assertEqual(len(data), 560 * 436 * 4)
            record[name] = hashlib.sha256(data).hexdigest()
            capture('f5-09-' + name, data, 560, 436)
        # fx-integ18: reviewed both themes with the merged First/Next inventory controls.
        # fx-sshchk: re-reviewed; an unknown size is an empty Size cell (no "0 KB").
        # fx-appwiz: reviewed both themes; Remove is disabled until a row is selected.
        self.assertEqual(record, json.loads((ROOT / 'tests/host/desktop/v3-control-goldens.json').read_text()))
