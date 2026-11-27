"""fx-updateux: stable SSH disposition and consent, including unchanged identity.
No network connection or deployment journal is written by these tests.
"""
from pathlib import Path
import contextlib
import io
import os
import struct
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'scripts'))
import ciuki_deploy as deploy
import make_update as make

TARGET='aa'*32

class UpdateReportingTests(unittest.TestCase):
    def setUp(self):
        (ROOT/'build/codex').mkdir(parents=True,exist_ok=True)
        self.temp=tempfile.TemporaryDirectory(dir=ROOT/'build/codex')
        self.folder=Path(self.temp.name)
        self.package=self.folder/'fixture.cup'
        manifest=f'cup=1\nversion=fixture\ntarget_identity={TARGET}\n'.encode()
        self.package.write_bytes(struct.pack('<4sIII',b'CUP1',len(manifest),2,0)+manifest+b'OK')
        self.d=deploy.Deploy.__new__(deploy.Deploy)
        self.d.args=types.SimpleNamespace(remote_dir='/Documents/Updates',restart=False,
            reboot_command='ciuki-reboot',timeout=1,no_confirm=False)
        self.commands=[];self.d.step=lambda *args,**kw:None
        self.d.scp=lambda *args:None
        self.d.collect=lambda *args:self.folder
        self.d.wait_ssh=lambda *args:True

    def tearDown(self):self.temp.cleanup()

    def run_case(self,disposition,identity=TARGET,refused=False):
        def ssh(command,**kw):
            self.commands.append(command)
            if command.startswith('ciuki-update stage'):
                result=f'disposition={disposition}\n' if disposition is not None else ''
                return subprocess.CompletedProcess(command,1 if refused else 0,
                    result+'reason=close Telegram before retrying\n','')
            return subprocess.CompletedProcess(command,0,f'identity={identity}\nstate=none\n','')
        self.d.ssh=ssh
        with patch.object(deploy,'DEPLOY_DIR',self.folder):
            return self.d.deploy_one(self.package,'1/1')

    def test_live_never_restarts(self):
        ok,text=self.run_case('applied-live');self.assertTrue(ok);self.assertIn('applied-live',text)
        self.assertNotIn('ciuki-reboot',self.commands)

    def test_pending_requires_user_and_does_not_confirm(self):
        ok,text=self.run_case('waiting-user');self.assertTrue(ok);self.assertTrue(self.d.pending)
        self.assertIn('waiting-user',text);self.assertNotIn('ciuki-reboot',self.commands)
        self.assertNotIn('ciuki-update confirm',self.commands)

    def test_explicit_unattended_restart(self):
        self.d.args.restart=True
        ok,_=self.run_case('waiting-user');self.assertTrue(ok)
        self.assertIn('ciuki-reboot',self.commands);self.assertIn('ciuki-update confirm',self.commands)

    def test_legacy_agent_defaults_to_consent(self):
        ok,text=self.run_case(None);self.assertTrue(ok);self.assertIn('waiting-user',text)
        self.assertNotIn('ciuki-reboot',self.commands)

    def test_unknown_disposition_is_refused(self):
        ok,_=self.run_case('unexpected');self.assertFalse(ok)
        self.assertNotIn('ciuki-reboot',self.commands)

    def test_refused(self):
        ok,text=self.run_case('refused',refused=True);self.assertFalse(ok)
        self.assertIn('close Telegram before retrying',text);self.assertNotIn('ciuki-reboot',self.commands)

    def test_live_identity_mismatch_is_failure(self):
        ok,_=self.run_case('applied-live',identity='bb'*32);self.assertFalse(ok)

    def test_classification_at_build_time(self):
        cases={'/System/VMM.ELF':True,'/System/Settings/trial.cfg':True,
            '/System/DOS/UNIFIED.IMG':False,'/WINDOWS/SYSTEM/DRIVER.VXD':True,
            '/Programs/Telegram/Telegram':False,'/Library/closed.so':False,
            '/System/Win32/shared.dll':False,'/System/NetSurf/default.css':False,
            '/System/Win32/driver.sys':True,'/System/Fonts/unused.ttf':False,'/System/icons/new.png':False,'/Help/new.txt':False}
        for path,restart in cases.items():
            with self.subTest(path=path):self.assertEqual(make.restart_path(path),restart)
        entries=[('add',1,'aa'*32,'/Programs/Telegram/Telegram')]
        live=make.manifest_text('fixture','unknown',TARGET,TARGET,entries)
        self.assertIn('apply=live\nrestart_files=0\n',live)
        mixed=make.manifest_text('fixture','unknown',TARGET,TARGET,[*entries,('replace',1,'bb'*32,'/System/VMM.ELF')])
        self.assertIn('apply=restart\nrestart_files=1\n',mixed)

    def test_pending_does_not_advance_manifest_or_split_series(self):
        self.d.args.package=[str(self.package),str(self.package)]
        self.d.args.image=str(self.folder/'ciukios.img')
        self.d.deploy_one=lambda *args:(setattr(self.d,'pending',True) or (True,'waiting-user'))
        self.d.finish=lambda ok,text:(ok,text)
        with patch.object(deploy,'INSTALLED',self.folder/'installed.json'):
            ok,text=self.d.run()
        self.assertTrue(ok);self.assertEqual(text,'waiting-user')
        self.assertFalse((self.folder/'installed.json').exists())

if __name__=='__main__':unittest.main()
