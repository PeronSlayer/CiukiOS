"""Production shell dispatcher and desktop restart driver; no emulator."""
import json
import re
import sys
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[4]
def verify_restart_predicates(text):
    """Feed actual shared-C publisher output to the unchanged suite parser."""
    sys.path.insert(0,str(ROOT/'scripts/test'))
    import evidence
    case=next(c for c in json.loads((ROOT/'tests/suites/f5-core.json').read_text())['cases']
              if c['id']=='w32-restart-qemu-t23')
    records=re.findall(r'^case=\S+ errors=\d+ checked=\d+$',text,re.M)[:6]
    assert len(records)==6, text
    body=[('BEGIN','')]+[('DATA',r) for r in records]+[('END','status=PASS')]
    lines=[f'CIUKI_TEST v=1 run=12345678 seq={i:06d} probe=w32-restart event={event}'+(' '+fields if fields else '')
           for i,(event,fields) in enumerate(body,1)]
    def parse(rows):
        parser=evidence.Parser('12345678','w32-restart')
        for line in rows:
            assert len(line)<=240
            parser.feed(line.encode())
        parser.check(case['expected'])
    parse(lines)
    negatives=0
    for record in records:
        marker=record.split()[0]+' '
        for good,bad in (('checked=1','checked=0'),('errors=0','errors=1')):
            changed=[line.replace(good,bad) if marker in line else line for line in lines]
            try:
                parse(changed)
            except evidence.EvidenceError:
                negatives+=1
            else:
                raise AssertionError('suite accepted missing/failed restart evidence: '+marker)
    assert negatives==12
    (ROOT/'build/codex/f5-07d-predicate-dry-run.log').write_text('\n'.join(lines)+'\n')

class ShellTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out=ROOT/'build/host/win32/shell';cls.out.mkdir(parents=True,exist_ok=True)
        cls.binary=cls.out/'shell'
        sources=['apps/w32srv/'+n+'.c' for n in ('registry','storage','directory','defaults','protocol','posix_io','progman','restart','shell_fs')]
        sources+=['src/probes/win32_restart/exercise.c','apps/desktop/protocol.c','apps/desktop/win32_restart.c','tests/host/win32/shell/shell_test.c']
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-D_POSIX_C_SOURCE=200809L','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),*[str(ROOT/s) for s in sources],'-o',str(cls.binary)],check=True)
    def run_case(self,mode):
        with tempfile.TemporaryDirectory(dir=self.out) as path:
            p=subprocess.run([self.binary,mode,path],capture_output=True,text=True,timeout=20,
                env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        (self.out/(mode+'.log')).write_text(p.stdout+p.stderr)
        if mode=='fixture':verify_restart_predicates(p.stdout)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS',p.stdout)
    def test_command_transcripts_and_conversation_ownership(self):self.run_case('dde')
    def test_wininit_order_faults_bounds_and_interrupted_replay(self):self.run_case('wininit')
    def test_runonce_order_commit_failure_and_deletion(self):self.run_case('runonce')
    def test_runonceex_sections_between_machine_and_user_runonce(self):self.run_case('runonceex')  # fx-inst-shellreboot
    def test_common_and_personal_program_groups(self):self.run_case('groups')  # sec-user-05
    def test_secured_session_w32srv_keeps_no_v1_pass(self):self.run_case('secured')  # fx-instacc: acc-installer-restart 1eeb69bb
    def test_restart_of_a_secured_session_is_processed(self):
        """fx-instacc round 2 (lead decision 1 (a)): the owned journals process the secured restart on the production
        broker and desktop driver ("[win32] restart begin flags=2", ONCE.EXE, EX.EXE, "restart complete handed=3");
        a standard user's restart leaves the machine work pending (notice), an administrator is asked to approve it."""
        import importlib.util
        spec=importlib.util.spec_from_file_location('fx_instacc_broker',ROOT/'tests/host/security/test_win32_broker.py')
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        out=module.run_restart_work(self,'session','fx-instacc restart journals session: PASS')
        for line in ('PASS secured restart processed','PASS standard user\'s restart: machine work left pending',
                     'PASS EWX_REBOOT in a logon session'):
            self.assertIn(line,out)
        self.assertRegex(out,r'(?m)^\[user \d+\] \[win32\] restart begin flags=2$')
        self.assertRegex(out,r'(?m)^\[user \d+\] \[win32\] restart complete handed=3$')
        self.assertRegex(out,r'(?m)^\[console\] \[win32\] restart complete value=0$')
    def test_end_session_accept_veto_force_timeout_and_desktop(self):self.run_case('session')

    def test_restart_guest_fixture_and_predicate_dry_run(self):self.run_case('fixture')
