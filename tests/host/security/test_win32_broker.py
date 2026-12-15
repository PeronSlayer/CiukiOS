"""H07: production broker, streaming libreg adapter and owned restart journals."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]

RESTART_WORK_SOURCES=['tests/host/security/restart_work_test.c','apps/registry/broker.c','apps/registry/restart.c',
                      'apps/registry/restart_store.c','apps/registry/restart_posix.c','apps/registry/restart_work.c',
                      'apps/w32srv/registry.c','apps/w32srv/storage.c','apps/w32srv/defaults.c','apps/w32srv/directory.c',
                      'apps/w32srv/posix_io.c','sdk/libreg/registry.c','sdk/libreg/storage.c','sdk/libreg/transport.c',
                      'src/kernel/lib/sha256.c','apps/desktop/win32_restart.c']


def run_restart_work(case,mode,marker,test='tests/host/security/restart_work_test.c'):
    """fx-instacc round 2 (tests/host/security/restart_work_test.c): the production REGISTRY broker, the
    schema-2 journals, the restart engine and the desktop driver on a temporary C: tree. fx-instacc round 4:
    mode None runs restart_review4_test.c (the round 2 review findings, one process per case)."""
    import tempfile
    out=ROOT/'build/host/security/restart-work'
    out.mkdir(parents=True,exist_ok=True)
    program=out/('restart-'+(mode or Path(test).stem.replace('restart_','').replace('_test','')))
    env=dict(os.environ,TMPDIR=str(out))
    subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                    '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
                    str(ROOT/test),*[str(ROOT/s) for s in RESTART_WORK_SOURCES[1:]],'-o',str(program)],check=True,env=env)
    # The fixtures prefix the engine's absolute paths with this directory; the engine
    # keeps machine_dir/journal_root in 128 bytes (production: "/System/Security/
    # Restart"). A worktree's longer root pushed <dir>/<case>/System/Security/Restart
    # past it and rw_init refused every case, so the program sees a short symlink
    # (/tmp/crw*/d, no data) to the temporary directory, which stays under build/.
    with tempfile.TemporaryDirectory(dir=out) as directory, tempfile.TemporaryDirectory(prefix='crw',dir='/tmp') as link:
        short=os.path.join(link,'d');os.symlink(directory,short)
        result=subprocess.run([str(program),*([mode] if mode else []),short],capture_output=True,text=True,env=env,timeout=300)
    (out/((mode or Path(test).stem.replace('restart_','').replace('_test',''))+'.log')).write_text(result.stdout+result.stderr)
    case.assertEqual(result.returncode,0,result.stdout[-4000:]+result.stderr[-4000:])
    case.assertIn(marker,result.stdout)
    return result.stdout


class Win32BrokerTests(unittest.TestCase):
    def session_service_startup(self,sanitizers):
        out=ROOT/'build/host/security/session-services'
        out.mkdir(parents=True,exist_ok=True)
        program=out/('kernel-'+sanitizers.replace(',','-'))
        env=dict(os.environ,TMPDIR=str(out))
        sources=['tests/host/win32/kernel_core_test.c','src/kernel/fs/path.c',
                 'tests/host/proc/signal_legacy.c','tests/host/proc/desktop_legacy.c']
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize='+sanitizers,'-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True,env=env)
        for mode,marker in [('--service-records','W32 service records:'),
                            ('--session-services','fx-t26 W32 session services:')]:
            with self.subTest(mode=mode):
                result=subprocess.run([str(program),mode],capture_output=True,text=True,env=env,timeout=60)
                print(result.stdout,end='')
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn(marker,result.stdout)

    def test_session_service_startup(self):
        self.session_service_startup('address,undefined')

    def test_session_service_startup_ubsan(self):
        self.session_service_startup('undefined')

    def test_broker_and_restart(self):
        out=ROOT/'build/host/security/win32-broker'
        out.mkdir(parents=True,exist_ok=True)
        program=out/'broker'
        env=dict(os.environ,TMPDIR=str(out))
        sources=['tests/host/security/win32_broker_test.c','apps/registry/broker.c','apps/registry/restart.c',
                 'apps/w32srv/registry.c','apps/w32srv/storage.c','apps/w32srv/defaults.c','apps/w32srv/directory.c',
                 'sdk/libreg/registry.c','sdk/libreg/transport.c','apps/desktop/firstboot_games.c']
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-DCIUKI_REG_REMOTE','-DCIUKI_REG_TRANSPORT_FAKE','-Wno-misleading-indentation',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-Wl,--wrap=realloc',   # fx-sshchk round 3: memory exhaustion growing the hive mounts
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True,env=env)
        result=subprocess.run([str(program)],capture_output=True,text=True,env=env,timeout=120)
        print(result.stdout,end='')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('H07 broker production: PASS',result.stdout)
        self.assertIn('fx-gamesquit broker token:',result.stdout)
        self.assertIn('fx-instacc restart journal: batch all-or-none',result.stdout)
        self.assertIn('fx-instacc round 3 rj_reconcile: run again re-queues',result.stdout)
        self.assertIn('fx-instacc round 5 journal epochs: unknown boot runs nothing',result.stdout)

    def test_restart_journal_engine(self):
        """fx-instacc round 2: admission, boot step, replay and approval on the production broker and journals."""
        run_restart_work(self,'engine','fx-instacc restart journals engine: PASS')

    def test_restart_uncertain_reconciliation(self):
        """fx-instacc round 3: uncertain hand-offs answered by their initiator (Yes / No / Later)."""
        out=run_restart_work(self,'uncertain','fx-instacc restart journals uncertain: PASS')
        for line in ('PASS uncertain hand-offs listed for their initiator only','PASS Yes marks the job finished',
                     'PASS No re-queues the job'):
            self.assertIn(line,out)
        self.assertRegex(out,r'(?m)^\[user \d+\] \[win32\] restart uncertain job=\d+ answer=finished error=0$')
        self.assertRegex(out,r'(?m)^\[user \d+\] \[win32\] restart uncertain job=\d+ answer=again error=0$')

    def test_restart_review_findings(self):
        """fx-instacc round 4: the 13 findings of the round 2 design-conformance review (build/codex/review-round2.md),
        one case each; every case fails on the round 3 sources (eee72e96a) and passes here."""
        out=run_restart_work(self,None,'fx-instacc review findings: 13/13 PASS (round 5 sources)',
                             test='tests/host/security/restart_review4_test.c')
        for n in range(1,14):
            self.assertRegex(out,r'(?m)^CASE %d PASS '%n)

    def test_restart_review_round4_defects(self):
        """fx-instacc round 5: the defects D1-D12 of the round 4 design-conformance review (build/codex/review-round4.md)
        that the broker, journals, engine and desktop driver carry, one case each; every case fails on the round 4
        sources (30f89bb2c) and passes here. The kernel halves (D1, D2, D4, D9) are in the kernel harnesses."""
        out=run_restart_work(self,None,'fx-instacc review round 4 defects: 10/10 PASS (round 5 sources)',
                             test='tests/host/security/restart_review5_test.c')
        for n in (1,2,3,5,6,7,8,10,11,12):
            self.assertRegex(out,r'(?m)^CASE D%d PASS '%n)

    def test_restart_review_round5_points(self):
        """fx-instacc round 6: the points of the round 5 review (build/codex/review-round5.md, items 1-9) that the
        broker, journals, engine and w32srv registry carry, one case each (R4, R6, R7 in independent variants);
        every case fails on the round 5 sources (d54b507a7) and passes here. The kernel halves (items 1, 3, 9) are in
        the kernel harnesses (H04 file_enforcement_test.c, kernel_core_test.c)."""
        out=run_restart_work(self,None,'fx-instacc review round 5 points: 11/11 PASS (round 6 sources)',
                             test='tests/host/security/restart_review6_test.c')
        for case in ('R2','R4a','R4b','R5','R6a','R6b','R6c','R7a','R7b','R7c','R8'):
            self.assertRegex(out,r'(?m)^CASE %s PASS '%case)

    def test_restart_review_round6_defects(self):
        """fx-instacc round 7: the three defects of the fourth design-conformance review (b3163d15c): RegReplaceKey's
        reserved-subtree accounting and combined limit (R7-1a/b/c), a deleted account's unindexed journal retired with a
        full machine journal (R7-2), depth never reserved (R7-3); every case fails on the round 6 sources (b3163d15c)
        and passes here. A passing case exits through exit(), so LeakSanitizer checks each case's process."""
        out=run_restart_work(self,None,'fx-instacc fourth review defects: 5/5 PASS',
                             test='tests/host/security/restart_review7_test.c')
        for case in ('R7-1a','R7-1b','R7-1c','R7-2','R7-3'):
            self.assertRegex(out,r'(?m)^CASE %s PASS '%case)

    def test_restart_object_pins(self):
        """fx-inuse round 2: the kernel keys a restart pin on the object (the slot while it still names the object the
        pin recorded). A bound object replaced in place outside the namespace is not fenced and the broker cancels its
        job as unpinned in the same boot; objects in place stay pinned and are applied. The kernel half (a reused slot,
        defragmentation leaving pinned objects in place, the migration carrying a relocated object's pin) is H04
        test_pin_identity."""
        out=run_restart_work(self,None,'fx-inuse restart pins keyed on the object: 2/2 PASS',
                             test='tests/host/security/restart_inuse_test.c')
        for case in ('INUSE-P1','INUSE-P2'):
            self.assertRegex(out,r'(?m)^CASE %s PASS '%case)

    def test_kernel_isolation(self):
        out=ROOT/'build/host/security/win32-isolation'
        out.mkdir(parents=True,exist_ok=True)
        program=out/'kernel'
        env=dict(os.environ,TMPDIR=str(out))
        sources=['tests/host/win32/kernel_core_test.c','src/kernel/fs/path.c',
                 'tests/host/proc/signal_legacy.c','tests/host/proc/desktop_legacy.c']
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True,env=env)
        result=subprocess.run([str(program),'--security'],capture_output=True,text=True,env=env,timeout=60)
        print(result.stdout,end='')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('H07 kernel:',result.stdout)

    def test_production_registry_adapter(self):
        out=ROOT/'build/host/security/registry-adapter'
        out.mkdir(parents=True,exist_ok=True)
        env=dict(os.environ,TMPDIR=str(out))
        flags=['-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
               '-ffunction-sections','-fdata-sections','-fsanitize=address,undefined','-fno-sanitize-recover=all']
        include=['-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include')]
        sources=['apps/registry/broker.c','apps/registry/kernel_adapter.c','apps/registry/server.c',
                 'apps/w32srv/registry.c','apps/w32srv/storage.c','apps/w32srv/defaults.c','apps/w32srv/directory.c',
                 'sdk/libreg/registry.c','sdk/libreg/storage.c','sdk/libreg/transport.c']
        objects=[]
        for name in sources:
            obj=out/(name.replace('/','_')+'.o')
            subprocess.run(['clang',*flags,*include,'-c',str(ROOT/name),'-o',str(obj)],check=True,env=env)
            objects.append(str(obj))
        program=out/'adapter'
        subprocess.run(['clang',*flags,*include,'-Wl,--gc-sections',
                        str(ROOT/'tests/host/security/registry_adapter_test.c'),
                        str(ROOT/'tests/host/proc/signal_legacy.c'),str(ROOT/'src/kernel/lib/sha256.c'),
                        str(ROOT/'src/kernel/lib/tzrule.c'),str(ROOT/'src/kernel/lib/fmt.c'),
                        str(ROOT/'src/kernel/probes/selector.c'),*objects,'-o',str(program)],check=True,env=env)
        result=subprocess.run([str(program)],capture_output=True,text=True,env=env,timeout=60)
        print(result.stdout,end='')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('H07 production adapter:',result.stdout)
        self.assertIn('fx-acceptwake REGISTRY:',result.stdout)
        self.assertIn('fx-acceptwake REGISTRY wait bound:',result.stdout)
        self.assertIn('fx-acc12 registry fairness:',result.stdout)
        self.assertIn('fx-gamesquit REGISTRY token:',result.stdout)
        self.assertIn('fx-gamesquit REGISTRY dead client:',result.stdout)
        self.assertIn('fx-xf5 CIUKI_SECURITY_SERVICE_FILE:',result.stdout)   # round 3: call 101 operation 22

    def test_durable_restart_storage_and_quarantine(self):
        out=ROOT/'build/host/security/restart-store'
        out.mkdir(parents=True,exist_ok=True)
        program=out/'store'
        env=dict(os.environ,TMPDIR=str(out))
        sources=['tests/host/security/restart_store_test.c','apps/registry/broker.c','apps/registry/restart.c',
                 'apps/registry/restart_store.c','apps/registry/restart_quarantine.c','apps/registry/restart_posix.c',
                 'apps/w32srv/registry.c','apps/w32srv/storage.c','apps/w32srv/defaults.c','apps/w32srv/directory.c',
                 'sdk/libreg/registry.c','sdk/libreg/storage.c','sdk/libreg/transport.c','src/kernel/lib/sha256.c']
        # Hardware inventory is not used by this private store fixture.
        stub=out/'hardware.c'
        stub.write_text('#include <stdint.h>\nstruct rt; struct rt *reg_hardware(uint64_t p){(void)p;return 0;}\n')
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
                        *[str(ROOT/s) for s in sources],str(stub),'-o',str(program)],check=True,env=env)
        result=subprocess.run([str(program)],capture_output=True,text=True,env=env,timeout=120)
        print(result.stdout,end='')
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('H07 restart storage production: PASS',result.stdout)
