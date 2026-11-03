"""Pure host checks for the lead's QMP input plan; never starts QEMU."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import unittest
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'scripts/test'))
spec = importlib.util.spec_from_file_location('netsurf_probe', ROOT / 'scripts/test/netsurf_probe.py')
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)


class ProbeTests(unittest.TestCase):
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
