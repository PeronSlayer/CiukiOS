"""Production firstboot engine, game registration, render goldens; no guest."""
import hashlib
import importlib.util
import json
import os
import errno
import re
from pathlib import Path
import subprocess
import tempfile
import sys
import unittest
ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT/'scripts/test'))
import firstboot_budget
import setup_install
import iso_selftest

class FirstbootTests(unittest.TestCase):
    def test_native_services(self):
        out=ROOT/'build/host';out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='firstboot-native-',dir=out) as temp:
            d=Path(temp).resolve();inc=d/'include/ciuki';inc.mkdir(parents=True)
            for name in ('devices.h','registry.h','display.h'):
                (inc/name).write_bytes((ROOT/'sdk/sysroot-overlay/include/ciuki'/name).read_bytes())
            binary=d/'native-test'
            sources=['tests/host/desktop/firstboot_native_test.c','apps/desktop/firstboot.c','apps/desktop/firstboot_games.c',
                     'apps/desktop/sounds.c','sdk/libreg/registry.c','sdk/libreg/storage.c','sdk/libreg/hardware.c','sdk/libreg/transport.c',
                     'apps/libdeskui/screen.c','apps/libdeskui/draw.c','apps/libdeskui/iconx.c','apps/desktop/compositor.c',
                     'apps/desktop/protocol.c','apps/desktop/theme.c','apps/logon/logon_proto.c']
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-D_POSIX_C_SOURCE=200809L',
                            '-fsanitize='+os.environ.get('CIUKI_FIRSTBOOT_SANITIZERS','address,undefined'),
                            '-fno-sanitize-recover=undefined','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                            '-Wl,--wrap=fsync','-Wl,--wrap=lgn_client_call','-Wl,--wrap=reg_set_int32',f'-DFB_ROOT="{d}"','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                            '-I'+str(d/'include'),'-I'+str(ROOT/'src/kernel/include'),'-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),
                            # fx-netgaps round 2: logon_session.c's network_logon.inc includes win32_adapter.h (<w32/server.h>)
                            '-I'+str(ROOT/'sdk/win32/include'),
                            *map(lambda s:str(ROOT/s),sources),'-o',str(binary)],check=True)
            checked=subprocess.run([binary],check=True,text=True,capture_output=True)
            print(checked.stdout,end='')
            self.assertIn('[firstboot] summary=ready\n',checked.stderr)
            self.assertIn('[firstboot] state=done\n',checked.stderr)
            self.assertIn('[firstboot] step=games result=failed ms=5000\n',checked.stderr)
            alternating=checked.stderr.split('isofix2 alternating query errors begin\n')[1].split('isofix2 alternating query errors end\n')[0]
            self.assertCountEqual(alternating.splitlines(), [
                f'[firstboot] games game_id=1 errno={errno.EBUSY}',
                f'[firstboot] games game_id=2 errno={errno.EBUSY}',
                f'[firstboot] games game_id=5 errno={errno.EBUSY}',
                f'[firstboot] games game_id=1 errno={errno.EIO}'])

    def test_engine_registration_and_frames(self):
        out=ROOT/'build/host';out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='firstboot-',dir=out) as temp:
            d=Path(temp);(d/'registry').mkdir()
            spec=importlib.util.spec_from_file_location('fb_portrait',ROOT/'apps/desktop/convert_portrait.py')
            converter=importlib.util.module_from_spec(spec);spec.loader.exec_module(converter)
            portrait=d/'portrait.xrgb';portrait.write_bytes(converter.convert(ROOT/'assets/brand/ciuki-logo.png'))
            inc=d/'include/ciuki';inc.mkdir(parents=True)
            for name in ('devices.h','registry.h','display.h'):
                (inc/name).write_bytes((ROOT/'sdk/sysroot-overlay/include/ciuki'/name).read_bytes())
            sources=['apps/desktop/firstboot.c','apps/desktop/firstboot_games.c','tests/host/desktop/firstboot_test.c',
                     'apps/libdeskui/draw.c','apps/desktop/theme.c','apps/desktop/settings.c',
                     'sdk/libreg/registry.c','sdk/libreg/storage.c','sdk/libreg/hardware.c','sdk/libreg/transport.c']
            binary=d/'firstboot-test'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-D_POSIX_C_SOURCE=200809L',
                            '-fsanitize='+os.environ.get('CIUKI_FIRSTBOOT_SANITIZERS','address,undefined'),
                            '-fno-sanitize-recover=undefined','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                            '-I'+str(d/'include'),'-I'+str(ROOT/'src/kernel/include'),
                            *map(lambda s:str(ROOT/s),sources),'-o',str(binary)],check=True)
            subprocess.run([sys.executable,'-B',str(ROOT/'scripts/l10n.py'),'compile','--out',str(d/'locale')],check=True,stdout=subprocess.DEVNULL)
            checked=subprocess.run([binary,d/'registry',portrait],text=True,capture_output=True,env=dict(os.environ,CIUKI_LOCALE_DIR=str(d/'locale')))
            self.assertEqual(checked.returncode,0,checked.stdout+checked.stderr)
            print(checked.stdout,end='')
            # Compare the production C lookup and actual generated runner
            # steps, so changing either side independently fails the oracle.
            limits={name:int(ms) for name,ms in re.findall(r'^FIRSTBOOT_LIMIT (\w+) (\d+)$',checked.stdout,re.M)}
            timing={name:int(ms) for name,ms in re.findall(r'^FIRSTBOOT_TIMING (\w+) (\d+)$',checked.stdout,re.M)}
            self.assertEqual(limits,firstboot_budget.STEP_LIMITS_MS)
            self.assertEqual(timing,firstboot_budget.TIMING_MS)
            budget=(sum(limits.values())+timing['runner_margin_ms']+999)//1000
            for suite in ('f9-setup-install','f9-setup-matrix','f9-iso-selftest'):
                for case in json.loads((ROOT/'tests/suites'/f'{suite}.json').read_text())['cases']:
                    if case.get('variant')=='sata-cd':continue
                    if suite=='f9-iso-selftest':
                        steps=iso_selftest.steps({**case,'_iso_phase':'firstboot'})
                    else:
                        steps=setup_install.steps({**case,'_install_phase':'firstboot'})
                    summary=next(s for s in steps if s['name']=='wizard-finish')
                    self.assertEqual(summary['timeout'],budget,case['id'])
                    self.assertGreater(case['timeout'],summary['timeout'],case['id'])
            actual={p.stem:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted((d/'registry').glob('*.frame'))}
            # fx-redsui (2026-11-24): 'summary' re-pinned for fx-uismall's text ("Installation complete. Records: SETUP.LOG and
            # HARDWARE.TXT in the system folder." instead of the C:\\SYSTEM path); diff confined to that paragraph, reviewed.
            golden=ROOT/'tests/host/desktop/firstboot-goldens.json'
            if os.environ.get('CIUKI_RECORD_FIRSTBOOT'):
                golden.write_text(json.dumps(actual,indent=2,sort_keys=True)+'\n')
            self.assertEqual(actual,json.loads(golden.read_text()))
            self.assertEqual(len(actual),7)
            spec=importlib.util.spec_from_file_location('fb_review',ROOT/'tests/host/desktop/frame_review.py')
            review=importlib.util.module_from_spec(spec);spec.loader.exec_module(review)
            for p in (d/'registry').glob('*.frame'):review.capture('firstboot-'+p.stem,p.read_bytes(),640,480)
            fixtures={p.stem:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted((d/'registry').glob('setupui-*.xrgb'))}
            self.assertEqual(len(fixtures),42)
            pins=ROOT/'tests/host/desktop/firstboot-setupui-goldens.json'
            if os.environ.get('CIUKI_RECORD_FIRSTBOOT'):pins.write_text(json.dumps(fixtures,indent=2,sort_keys=True)+'\n')
            self.assertEqual(fixtures,json.loads(pins.read_text()))
            for p in (d/'registry').glob('setupui-*.xrgb'):
                width,height=map(int,p.stem.rsplit('-',1)[1].split('x'))
                review.capture('firstboot-'+p.stem,p.read_bytes(),width,height)

if __name__=='__main__':unittest.main()
