"""Negative controls: the review regressions reject the reviewed defects.

Only temporary copies change; the production source and its sanitizer flags
are unchanged. Each mutation must build, then fail a behavioral assertion.
"""
import os
from pathlib import Path
import resource
import subprocess
import unittest
from tests.host.win16 import test_execution as execution
OUT=execution.OUT
ROOT=execution.ROOT

class ReviewedDefects(unittest.TestCase):
    def test_negative_controls(self):
        # Also creates the EXE/DLL/dependency and verifies the unmodified dispatcher.
        execution.Execution('test_production_dispatcher').test_production_dispatcher()
        directory=OUT/'review-negative';directory.mkdir(parents=True,exist_ok=True)
        cases=(
            ('escaped','run.c','s->escaped=(uint8_t)escapes_current(h,i);view(t,f);return 0;',
             's->escaped=1;view(t,f);return 0;'),
            # fx-win16beta: NE 2000h is a USE32 segment by default (Windows 98's KRNL386); dropping it from the
            # host's policy must fail the default-admission assertion of host_execution_test.c.
            ('use32','tasks.c','W16_LDR_ALLOW_OSFIXUP|W16_LDR_ALLOW_USE32;','W16_LDR_ALLOW_OSFIXUP;'),
            ('saved-selector','run.c','pin_frame(h,&saved,pins)','(w16_zero(pins,sizeof(pins)),0)'),
            ('x87','run.c','if(vector>=0x34 && vector<=0x3e)','if(0 && vector>=0x34 && vector<=0x3e)'),
        )
        for name,unit,before,after in cases:
            with self.subTest(defect=name):
                source=ROOT/'sdk/win16/host'/unit;text=source.read_text();self.assertIn(before,text)
                mutant=directory/(name+'.c');mutant.write_text(text.replace(before,after))
                sources=[ROOT/'tests/host/win16/host_execution_test.c',ROOT/'tests/host/win16/ui_host_endpoints.c',
                    *sorted((ROOT/'sdk/win16/host').glob('*.c')),*sorted((ROOT/'sdk/win16/ui').glob('*.c')),
                    *sorted((ROOT/'sdk/win16/rt').glob('*.c')),ROOT/'sdk/win16/ne/ne.c']
                sources=[mutant if s==source else s for s in sources if s.name!='main.c']
                binary=directory/name
                subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                    '-I'+str(ROOT/'sdk/win16/rt'),'-I'+str(ROOT/'sdk/win16/host'),
                    *map(str,sources),'-o',str(binary)],check=True)
                result=subprocess.run(['nice','-n','19',str(binary),str(OUT/'runtest.exe'),str(OUT/'fixdll.dll'),str(OUT/'depdll.dll')],
                    capture_output=True,text=True,timeout=30,env=os.environ,
                    preexec_fn=lambda:resource.setrlimit(resource.RLIMIT_CORE,(0,0)))
                self.assertNotEqual(result.returncode,0,name+' incorrectly passed')
                self.assertIn('Assertion',result.stderr,result.stderr)
                print(f'negative control {name}: rejected ({result.returncode})')
                mutant.unlink();binary.unlink()
        directory.rmdir()
