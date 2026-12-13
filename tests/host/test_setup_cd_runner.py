"""fx-setupcd Round 2: canonical runner dispatch/argv and scripted host boundary.
No QEMU, systemd scope, image build or i386 adapter is executed here.
"""
# SPDX-License-Identifier: MIT
import base64
import copy
import hashlib
import io
import json
import os
from contextlib import contextmanager
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'scripts/test'))
import run as runner
import resources as res
import setup_cd
from test_runner import FakeHost


def real_case():
    return copy.deepcopy(json.loads((ROOT/'tests/suites/f9-setup-real.json').read_text())['cases'][0])


def welcome_frame(width=640,height=480):
    ref=json.loads((ROOT/setup_cd.REFERENCE).read_text());bits=base64.b64decode(ref['mask'])
    pixels=bytearray(b'\xc0\xc0\xc0'*width*height)
    x,y,w,h=ref['box'];dx=(width-640)//2;dy=(height-480)//2
    for j in range(h):
        for i in range(w):
            if bits[j*w+i]:
                k=3*((y+j+dy)*width+x+i+dx);pixels[k:k+3]=b'\0\0\0'
    return b'P6\n%d %d\n255\n'%(width,height)+pixels


class DefinitionTests(unittest.TestCase):
    def test_suite_is_loadable_and_selectable_through_the_canonical_runner(self):
        suite=runner.load_suite('f9-setup-real')
        selected=runner.select_cases(suite,[real_case()['id']])
        cases=[c for c in selected['cases'] if not c.get('_smoke')]
        self.assertEqual(len(cases),1)
        self.assertEqual(runner.case_kind(cases[0]),setup_cd.KIND)
        self.assertTrue(any(c.get('_smoke') for c in selected['cases']))

    def test_command_line_boots_the_canonical_iso_and_blank_disk_without_a_request(self):
        case=real_case();profile=runner.load(ROOT/'tests/profiles/qemu-desktop-2002.json')
        args,request=runner.qemu_args('qemu',profile,case,'12345678',Path('/run/run.qcow2'),Path('/bios.bin'))
        self.assertIsNone(request);self.assertNotIn('-fw_cfg',args)
        self.assertEqual(args[args.index('-boot')+1],'order=d')
        self.assertIn('ide-cd,drive=setup-iso,bus=ide.1,unit=0',args)
        drives=[args[i+1] for i,v in enumerate(args) if v=='-drive']
        self.assertEqual(len(drives),2)
        self.assertIn('file=/run/run.qcow2,format=qcow2,if=ide,index=0',drives[0])
        self.assertIn(str(ROOT/setup_cd.ISO),drives[1]);self.assertIn('readonly=on',drives[1])
        self.assertNotIn('ciukios.img',' '.join(args))

    def test_mutations_wrong_media_and_missing_evidence_are_refused(self):
        for change in ({'selector':'f0:boot'}, {'patches':[]}, {'iso':'other.iso'}, {'blank_disk_bytes':1024},
                       {'test_request':'f0:boot'}, {'boot_menu':{'key':'s'}}, {'expected':{}}):
            with self.subTest(change=change),self.assertRaises(res.Refusal):runner.case_kind({**real_case(),**change})

    def test_menu_and_forbidden_records(self):
        case=real_case();p=setup_cd.Parser('12345678',setup_cd.KIND,case['expected'])
        class QMP:
            commands=[]
            def command(self,name,args):self.commands.append((name,args))
        q=QMP();p.select_menu(q);self.assertFalse(q.commands)
        p.feed(b'SELECT_READY\r\n');p.select_menu(q);p.select_menu(q)
        self.assertEqual(q.commands,[('send-key',{'keys':[{'type':'qcode','data':'n'}],'hold-time':100})])
        for text in case['expected']['serial_contains']:p.feed(text.encode()+b'\n')
        self.assertTrue(p.desktop_seen);self.assertTrue(p.check())
        p.feed(b'[console] [setup] status=stopped reason=source_read\n')
        with self.assertRaises(runner.EvidenceError):p.check()
        p=setup_cd.Parser('12345678',setup_cd.KIND,case['expected']);p.feed(b'CIUKI_TEST event=END status=PASS\n')
        self.assertIsNotNone(p.failure)

    def test_zero_digest_and_map_checks(self):
        self.assertEqual(setup_cd.zero_sha(8192),hashlib.sha256(bytes(8192)).hexdigest())
        class Host:
            entries=[]
            def checker(self,args,directory):return {'returncode':0,'output':json.dumps(self.entries)}
        h=Host()
        for entries in ([],[{'start':1,'length':8192,'zero':True}],[{'start':0,'length':1,'zero':True}]):
            h.entries=entries
            with self.assertRaises(runner.EvidenceError):setup_cd.verify_disk(h,Path('disk'),Path('.'),8192,'qemu-img',runner.sha)
        h.entries=[{'start':0,'length':4096,'zero':True},{'start':4096,'length':4096,'zero':True}]
        self.assertTrue(setup_cd.verify_disk(h,Path('disk'),Path('.'),8192,'qemu-img',runner.sha)['unchanged'])

    def test_welcome_heading_pixels_centered_and_splash_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            shot=Path(temp)/'screen.ppm'
            for geometry in ((640,480),(800,600),(1024,768)):
                shot.write_bytes(welcome_frame(*geometry))
                self.assertFalse(setup_cd.observe_screen(shot,{'reference':setup_cd.REFERENCE},ROOT,runner.read_ppm)['failures'])
            for colour in (b'\0\0\0',b'\xff\xff\xff'):
                shot.write_bytes(b'P6\n640 480\n255\n'+colour*640*480)
                self.assertTrue(setup_cd.observe_screen(shot,{'reference':setup_cd.REFERENCE},ROOT,runner.read_ppm)['failures'])


class RunnerBoundaryTests(unittest.TestCase):
    def setUp(self):
        scratch=ROOT/'build/runner-host-tests';scratch.mkdir(parents=True,exist_ok=True)
        self.temp=tempfile.TemporaryDirectory(dir=scratch);self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.image=self.root/setup_cd.ISO;self.image.parent.mkdir(parents=True);self.image.write_bytes(b'canonical ISO fixture')
        reference=self.root/setup_cd.REFERENCE;reference.parent.mkdir(parents=True);shutil.copyfile(ROOT/setup_cd.REFERENCE,reference)
        self.firmware=self.root/'bios.bin';self.firmware.write_bytes(b'firmware fixture')
        self.cgroup=self.root/'cgroup';self.cgroup.mkdir();(self.cgroup/'memory.events').write_text('oom 0\noom_kill 0\n')
        self.img=self.root/'fake-img';self.img.write_text('''#!/usr/bin/env python3
import json,pathlib,sys
if sys.argv[1]=='create':
    assert sys.argv[2:4]==['-f','qcow2'] and len(sys.argv)==6
    assert sys.argv[-1]==str(4096*1024**2)
    pathlib.Path(sys.argv[-2]).write_bytes(b'blank qcow2 fixture')
else:
    assert sys.argv[1:5]==['map','--output=json','-f','qcow2']
    print(json.dumps([{'start':0,'length':4096*1024**2,'zero':True}]))
''');self.img.chmod(0o755)
        self.script=self.root/'scenario.json';self.screen=self.root/'welcome.ppm';self.screen.write_bytes(welcome_frame())
        self.profile=runner.load(ROOT/'tests/profiles/qemu-desktop-2002.json')
        self.case=real_case();self.case['expected']['settle_seconds']=.05;self.case['timeout']=4
        self.identity=patch.object(runner,'git_identity',return_value={'revision':'fixture','dirty':False});self.identity.start();self.addCleanup(self.identity.stop)
        self.env=patch.dict(os.environ,CIUKI_FAKE_SCRIPT=str(self.script));self.env.start();self.addCleanup(self.env.stop)

    def run_setup(self,extra=(),changed=False):
        records=['SELECT_READY','L:SELECT_SOURCE=menu',*self.case['expected']['serial_contains'],*extra]
        self.script.write_text(json.dumps({'normal_boot':True,'records':records,'screen':str(self.screen)}))
        host=FakeHost(self.cgroup)
        if changed:
            original=host.checker
            def checker(args,directory,timeout=30):
                row=original(args,directory,timeout)
                if 'map' in args:row['output']=json.dumps([{'start':0,'length':setup_cd.SIZE,'zero':False}])
                return row
            host.checker=checker
            @contextmanager
            def exported(*args):yield self.image
            host.export_readonly=exported
        with res.ExclusiveLock(self.root/'shared.lock'),patch.object(runner,'NORMAL_BOOT_LOADER_SECONDS',4):
            result,directory=runner.run_case(self.root,'fixture',self.case,self.profile,self.image,
                str(ROOT/'tests/host/fake_qemu.py'),self.firmware,host=host,qemu_img=str(self.img))
        self.assertEqual(host.scope_pids(self.cgroup),[])
        if getattr(host,'tx',None) is not None:os.close(host.tx);os.close(host.rx)
        return result,directory

    def test_real_case_reaches_screen_keeps_serial_and_verifies_disk_after_teardown(self):
        result,directory=self.run_setup()
        self.assertEqual(result['outcome'],'pass',result['reason'])
        self.assertTrue(result['cleanup']['clean']);self.assertTrue(result['blank_disk']['unchanged'])
        self.assertEqual(result['image']['sha256'],result['image']['sha256_after'])
        self.assertEqual(set(p.name for p in directory.iterdir()),{'result.json','serial.log','screen.ppm'})
        self.assertEqual(result['selector'],None);self.assertTrue(result['normal_boot']['normal_menu_sent'])
        args=result['qemu']['arguments'];self.assertIn(str(self.image),args[args.index('-boot')+3])

    def test_main_dispatches_the_iso_for_real_setup_and_hdd_for_prerequisites(self):
        suite=runner.load_suite('f9-setup-real')
        (self.root/'tests/profiles').mkdir(parents=True,exist_ok=True);(self.root/'config').mkdir()
        for name in {c['profile'] for c in suite['cases']}:
            shutil.copyfile(ROOT/'tests/profiles'/f'{name}.json',self.root/'tests/profiles'/f'{name}.json')
        shutil.copyfile(ROOT/'config/toolchain.json',self.root/'config/toolchain.json')
        hdd=self.root/'build/f0/ciukios.img';hdd.write_bytes(b'canonical HDD fixture')
        calls=[]
        def boot(root,suite_name,case,profile,image,*args,**kwargs):
            calls.append((case['kind'] if 'kind' in case else 'probe',image))
            directory=self.root/'build/test-runs'/suite_name/str(len(calls));directory.mkdir(parents=True)
            return {'run_id':case['id'],'outcome':'pass','reason':'fixture'},directory
        with patch.object(runner,'ROOT',self.root),patch.object(runner,'load_suite',return_value=suite), \
             patch.object(res,'common_lock',return_value=self.root/'common.lock'), \
             patch.object(runner.Host,'preflight',return_value=3*res.GIB), \
             patch.object(runner,'run_case',side_effect=boot),patch.object(runner.shutil,'which',return_value='fake'), \
             patch.object(runner,'find_firmware',return_value=self.firmware),patch('sys.stdout',new_callable=io.StringIO):
            self.assertEqual(runner.main(['f9-setup-real','--case',self.case['id']]),0)
        self.assertEqual(calls[-1],(setup_cd.KIND,self.image))
        self.assertTrue(all(image==hdd for kind,image in calls[:-1]))

    def test_mismatched_evidence_image_is_refused_before_launch(self):
        with self.assertRaises(res.Refusal):
            runner.run_case(self.root,'fixture',self.case,self.profile,self.firmware,'fake',self.firmware)

    def test_stopped_setup_fails_and_keeps_serial(self):
        result,directory=self.run_setup(['[setup] status=stopped reason=source_read key=LICENSES'])
        self.assertEqual(result['outcome'],'fail');self.assertIn('status=stopped',result['reason'])
        self.assertTrue((directory/'serial.log').is_file());self.assertTrue(result['cleanup']['clean'])

    def test_changed_disk_fails_even_with_good_serial_and_screen(self):
        result,directory=self.run_setup(changed=True)
        self.assertEqual(result['outcome'],'fail');self.assertFalse(result['blank_disk']['unchanged'])
        self.assertIn('changed the blank destination',result['reason']);self.assertTrue(result['cleanup']['clean'])

    def test_boot_splash_cannot_pass_as_the_first_page(self):
        self.screen.write_bytes(b'P6\n640 480\n255\n'+b'\0\0\0'*640*480)
        result,directory=self.run_setup();self.assertEqual(result['outcome'],'fail')
        self.assertIn('Welcome heading text',result['reason'])

if __name__=='__main__':unittest.main(verbosity=2)
