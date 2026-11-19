"""Regressions for every finding of fx-bc-w16ui-review-1436.md."""
import os
from pathlib import Path
import subprocess
import unittest
from scripts.win16 import fixtures
from tests.host.win16 import test_execution as execution
ROOT=execution.ROOT
OUT=execution.OUT/'review1436'

class Review1436(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True,exist_ok=True)
        (OUT/'keeper.exe').write_bytes(execution.program())
        # The existing fixture setup also provides its real NE DLL chain.
        # Do not run its old post-exit inspection harness here.
        model={'header':{'flags':0x8001,'autodata':2,'heap':64,'stack':0,'cs':1,'ip':0,'ss':0,'sp':0},
            'modules':['DEPDLL','KERNEL'],'resident':[['FIXDLL',0],['Bark',1],['WEP',2]],
            'entries':[{'kind':'fixed','segment':1,'offset':24,'flags':1},{'kind':'fixed','segment':1,'offset':32,'flags':1}],
            'segments':[{'flags':0x40,'hex':'6800006800006840009a00000000b80100cb'+'90'*6+'b8efbecb'+'90'*4+'b80100ca0200',
                'allocation':64,'relocs':[dict(source=10,type=3,flags=1,target1=2,target2=4)]},
                {'flags':0x41,'zero':True,'allocation':128}]}
        dll=fixtures.synthetic({'model':model});(OUT/'fixdll.dll').write_bytes(dll)
        (OUT/'depdll.dll').write_bytes(dll.replace(b'DEPDLL',b'KERNEL').replace(b'FIXDLL',b'DEPDLL'))
        # Merge review (fx-bc-w16rt cycles): DEPDLL imports FIXDLL back.
        (OUT/'cycdll.dll').write_bytes(dll.replace(b'DEPDLL',b'SWAPPD').replace(b'FIXDLL',b'DEPDLL').replace(b'SWAPPD',b'FIXDLL'))
        sources=[ROOT/'tests/host/win16/review1436_test.c',ROOT/'tests/host/win16/ui_host_endpoints.c',
            *sorted((ROOT/'sdk/win16/host').glob('*.c')),*sorted((ROOT/'sdk/win16/ui').glob('*.c')),
            *sorted((ROOT/'sdk/win16/rt').glob('*.c')),ROOT/'sdk/win16/ne/ne.c']
        sources=[s for s in sources if s.name!='main.c']
        cls.flags=['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win16/rt')]
        subprocess.run([*cls.flags,*map(str,sources),'-o',str(OUT/'lifecycle')],check=True)

    def run_case(self,name):
        subprocess.run(['nice','-n','19',str(OUT/'lifecycle'),name,*map(str,[OUT/'keeper.exe',OUT/'fixdll.dll',OUT/'depdll.dll'])],check=True,env=os.environ)

    def test_dependency_unload(self):self.run_case('unload')
    def test_cycle_unload_runs_every_wep(self):
        subprocess.run(['nice','-n','19',str(OUT/'lifecycle'),'cycle',*map(str,[OUT/'keeper.exe',OUT/'fixdll.dll',OUT/'cycdll.dll'])],check=True,env=os.environ)
    def test_sequential_tasks(self):self.run_case('tasks')
    def test_failed_initialization(self):self.run_case('failedinit')
    def test_argument_span(self):self.run_case('stack')
    def test_native_search(self):
        subprocess.run([*self.flags,'-ffunction-sections','-fdata-sections',str(ROOT/'tests/host/win16/native_open_test.c'),
            str(ROOT/'sdk/win32/kernel32/paths.c'),str(ROOT/'sdk/win16/host/search.c'),'-Wl,--gc-sections','-o',str(OUT/'native-open')],check=True)
        subprocess.run(['nice','-n','19',str(OUT/'native-open')],check=True)
    def test_trace_names_obey_the_kernel_demand_grammar(self):
        """fx-wormsinst: every literal name the host passes to ops.trace/demand
        must be a token of the kernel's demand grammar (sdk/win32/services/
        ciuki.c: letters, digits, . _ - @ ? $ : #). The undefined-dynalink
        trace used "(undefined dynalink)", which the grammar rejects: the
        trial log showed only `demand op=overflow` and the import stayed
        unnamed."""
        import re
        text=(ROOT/'sdk/win16/host/run.c').read_text()
        for call in re.finditer(r'ops\.(?:trace|demand)\([^;]*?"([^"]*)"',text):
            self.assertRegex(call[1],r'^[A-Za-z0-9._@?$:#-]*$',call[0])
    def test_host_stop_records(self):
        """fx-wormsw16: every stop of the PE host (main.c host_stop) writes
        the win16-stop record with its step and error, for every program;
        an IS5 stub keeps the is5boot fallback after it. The trial machine's
        stub exited with 8 and no record."""
        subprocess.run([*self.flags,'-ffunction-sections','-fdata-sections',str(ROOT/'tests/host/win16/host_stop_test.c'),
            str(ROOT/'sdk/win16/host/search.c'),'-Wl,--gc-sections','-o',str(OUT/'host-stop')],check=True)
        out=subprocess.run(['nice','-n','19',str(OUT/'host-stop')],check=True,capture_output=True,text=True).stdout
        self.assertIn('PASS win16 host stop records',out)
