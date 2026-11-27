"""Pure host checks for the lead's QMP input plan; never starts QEMU."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import unittest
import tempfile
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'scripts/test'))
spec = importlib.util.spec_from_file_location('netsurf_probe', ROOT / 'scripts/test/netsurf_probe.py')
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)


class ProbeTests(unittest.TestCase):
    def test_logon_boot_reaches_navigation_and_actions(self):
        """Replay boot/QMP boundaries through main without starting a VM."""
        parent=ROOT/'build/test-runs';parent.mkdir(parents=True,exist_ok=True)
        boots=(b'[supervisor] bootstrap: trusted logon pid=17\n'
               b'[security] session 1 desktop pid=18 pgid=18 uid=1\n',
               b'[security] session 1 desktop pid=18 pgid=18 uid=1\n',
               b'[supervisor] bootstrap: spawning /Programs/desktop\n')
        for boot in boots:
            with self.subTest(boot=boot),tempfile.TemporaryDirectory(dir=parent) as folder:
                base=Path(folder);run=base/'probe';image=base/'image';image.write_bytes(b'host image')
                actions=base/'actions.json';plan=[{'text':'Ciuki test'},{'keys':['alt','left']}]
                actions.write_text(json.dumps(plan));client=Mock();process=Mock()
                process.poll.return_value=None
                def create_overlay(command,**kwargs):
                    self.assertEqual(command[0],'qemu-img');Path(command[-1]).touch()
                def start(command,**kwargs):
                    self.assertEqual(command[0],'qemu-system-i386')
                    (run/'q').touch();(run/'serial.log').write_bytes(boot)
                    return process
                # A bounded fake clock makes the original wait fail promptly.
                ticks=iter(range(1000))
                with patch.object(probe.resources,'common_lock',return_value=base/'lock'), \
                     patch.object(probe.resources,'ExclusiveLock'),patch.object(probe.resources,'preflight'), \
                     patch.object(probe.subprocess,'run',side_effect=create_overlay), \
                     patch.object(probe.subprocess,'Popen',side_effect=start), \
                     patch.object(probe.qmp,'QMP',return_value=client), \
                     patch.object(probe.time,'sleep'),patch.object(probe.time,'monotonic',side_effect=lambda:next(ticks)), \
                     patch.object(probe,'tap') as tap,patch.object(probe,'click') as click, \
                     patch.object(probe,'ppm_to_png'),patch.object(probe,'perform',wraps=probe.perform) as perform, \
                     contextlib.redirect_stdout(io.StringIO()):
                    probe.main(['--image',str(image),'--run',str(run),'--seconds','1',
                                '--boot-timeout','5','--url','https://example.com','--actions',str(actions)])
                click.assert_any_call(client,430,112)
                typed=[call.args[1] for call in tap.call_args_list]
                self.assertEqual(typed[3:3+len(probe.url_keys('https://example.com'))],
                                 probe.url_keys('https://example.com'))
                self.assertIn(('ret',),typed)
                self.assertEqual([call.args[1] for call in perform.call_args_list],plan)
                client.command.assert_any_call('quit')
                self.assertFalse((run/'disk.qcow2').exists())

    def test_start_route_follows_the_shell_menu(self):
        """fx-bc-ux1 round 2: the Start menu opens on its first row, CiukiOS Update, so Right no
        longer opened Programs; Programs opens by its access key P and the NetSurf click follows
        the Programs submenu model (tests/host/desktop/shell_menu.py)."""
        spec = importlib.util.spec_from_file_location('probe_shell_menu', ROOT / 'tests/host/desktop/shell_menu.py')
        menu = importlib.util.module_from_spec(spec); spec.loader.exec_module(menu)
        # sdk/netsurf/build.py installs /Programs/netsurf (image_programs reads only literal paths).
        programs = sorted({*menu.image_programs(ROOT), 'netsurf'})
        self.assertIn('update', programs)
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            probe.main(['--dry-run'])
        plan = json.loads(output.getvalue())
        self.assertEqual(plan['route'][:3], ['meta_l', 'p', 'menu-click'])
        x, y = plan['menu']
        self.assertTrue(menu.SUBMENU_X[0] <= x < menu.SUBMENU_X[1])
        self.assertLess(abs(y - menu.submenu_row_y(programs, 'netsurf')), menu.SUB_ROW // 2)
        source = (ROOT / 'scripts/test/netsurf_probe.py').read_text()
        self.assertIn("tap(client, ('meta_l',));time.sleep(.5)\n                tap(client, ('p',))", source)
        # control_display_probe: access keys and first letters only, no Down counts or pointer moves.
        spec = importlib.util.spec_from_file_location('probe_control_display', ROOT / 'scripts/test/control_display_probe.py')
        display = importlib.util.module_from_spec(spec); spec.loader.exec_module(display)
        self.assertEqual([keys for _, keys, _ in display.ROUTE], [['meta_l'], ['s'], ['a'], ['right'], ['ret']])

    def test_boot_markers(self):
        self.assertTrue(probe.desktop_started(b'[supervisor] bootstrap: trusted logon pid=7\n'))
        for line in (b'',b'[supervisor] trusted logon unavailable: -2\n',
                     b'[security] session 1 logon pid=2\n',b'bootstrap: trusted logon pid=0\n'):
            self.assertFalse(probe.desktop_started(line))

    def test_urls_without_qemu(self):
        for url in ('http://example.com', 'https://example.com'):
            output = io.StringIO()
            with patch.object(probe.subprocess, 'Popen', side_effect=AssertionError('QEMU prohibited')), \
                 patch.object(probe.subprocess, 'run', side_effect=AssertionError('QEMU prohibited')), \
                 contextlib.redirect_stdout(output):
                probe.main(['--dry-run', '--url', url])
            plan = json.loads(output.getvalue())
            self.assertEqual(plan['url'], url)
            self.assertEqual(plan['screenshots'], 20)
            self.assertEqual(plan['nic'], 'i82559er')
            self.assertEqual(plan['typing'][url.index(':')], ['shift', 'semicolon'])
            self.assertEqual(plan['route'][-1], 'ret')

    def test_invalid_urls(self):
        for url in ('file:///secret', 'https://user:password@example.com/',
                    'http:///missing-host', 'http://example.com/\n', 'https://example.com/' + 'x' * 4096):
            with self.subTest(url=url[:40]), self.assertRaises(ValueError):
                probe.url_keys(url)

    def test_private_form_navigation_plan(self):
        plan=[{'url':'https://example.com/form'},{'click':[300,200]},
              {'text':'Ciuki test'},{'keys':['tab']},{'keys':['ret']},
              {'wait':1},{'keys':['alt','left']}]
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'actions.json';path.write_text(json.dumps(plan))
            self.assertEqual(probe.load_actions(path),plan)
            client=unittest.mock.Mock()
            args=unittest.mock.Mock(bar_x=430,bar_y=112)
            with patch.object(probe,'click') as click,patch.object(probe,'tap') as tap,patch.object(probe.time,'sleep'):
                for step in plan:probe.perform(client,step,args)
            click.assert_any_call(client,300,200)
            tap.assert_any_call(client,['alt','left'])
            for bad in ([{'wait':61}],[{'click':[1024,0]}],[{'keys':['ret,system_reset']}],
                        [{'url':'file:///x'}],[{'wait':0,'keys':['ret']}],[{'wait':60}]*6):
                path.write_text(json.dumps(bad))
                with self.subTest(plan=bad),self.assertRaises(ValueError):probe.load_actions(path)
