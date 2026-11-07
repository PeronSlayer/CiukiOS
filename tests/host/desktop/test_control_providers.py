"""Actual nw2 store and Control Panel bridge, including isolated-lane refusal.

The sibling tree is read only. On integration local apps/netshare wins.
Run with nice -n 19, one host job at a time.
"""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import importlib.util

ROOT=Path(__file__).resolve().parents[3]
SERVICE=Path(os.environ.get('CIUKI_NETSHARE_TREE',ROOT if (ROOT/'apps/netshare/share.h').is_file() else ROOT.parent/'CiukiOS-wt-fx-bc-nw2'))
SOURCES=[SERVICE/'apps/netshare'/f'{n}.c' for n in ('config','secrets','auth')]
SOURCES += [ROOT/'third_party/bearssl/src/symcipher'/f'{n}.c' for n in ('des_ct','des_ct_cbcenc','des_support')]
FLAGS=['-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
       '-fsanitize=address,undefined','-fno-sanitize-recover=all',
       '-I'+str(ROOT/'apps/control'),'-I'+str(SERVICE/'apps/netshare'),
       '-I'+str(ROOT/'third_party/bearssl/src'),'-I'+str(ROOT/'third_party/bearssl/inc')]

class ProviderTests(unittest.TestCase):
    def test_toolkit(self):
        spec=importlib.util.spec_from_file_location('cp_completion',ROOT/'tests/host/desktop/test_control_completion.py')
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        module.RECORD=os.environ.get('CIUKI_RECORD_PROVIDER_GOLDENS')=='1'
        for baseline in (True,False):
            module.BASELINE=baseline
            module.ControlCompletionTests().harness('providers','tests/host/desktop/provider_control_test.c',
                ['apps/control/provider.c',*SOURCES],
                ['-DCP_NETSHARE_HEADER="'+str(SERVICE/'apps/netshare/share.h')+'"',
                 # Private Round-2 field rename only; Performance is not
                 # entered by this baseline Network/Passwords fixture.
                 *(['-Dmin_mb=min_kib','-Dmax_mb=max_kib'] if baseline else []),
                 '-I'+str(SERVICE/'apps/netshare'),'-I'+str(ROOT/'third_party/bearssl/src'),'-I'+str(ROOT/'third_party/bearssl/inc')],
                baseline_marker='du_get(&ui,CP_PROVIDER_OPEN)',
                baseline_files=('accounts.inc','users.inc','network.inc','internet.inc'))
    def test_real_password_list(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-provider-',dir=parent) as directory:
            work=Path(directory);binary=work/'test'
            subprocess.run(['clang',*FLAGS,'-DCP_NETSHARE_HEADER="'+str(SERVICE/'apps/netshare/share.h')+'"',
                str(ROOT/'apps/control/provider.c'),str(ROOT/'tests/host/desktop/control_provider_test.c'),
                *map(str,SOURCES),'-o',str(binary)],check=True)
            subprocess.run([binary,work/'sharing.cfg'],check=True,env={**os.environ,'NS_TEST_SECURITY':directory})
    def test_target_bridge(self):
        import json
        sdk=ROOT/'build/tools/ciuki-sdk';manifest=json.loads((sdk/'manifest.json').read_text())
        clang=manifest['tools']['clang']['path'];resource=subprocess.check_output([clang,'-print-resource-dir'],text=True).strip()
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-provider-target-',dir=parent) as directory:
            objects=[]
            for i,source in enumerate([ROOT/'apps/control/provider.c',*SOURCES]):
                obj=Path(directory)/f'{i}.o';objects.append(obj)
                subprocess.run([clang,*manifest['flags'],'--sysroot='+str(sdk/'sysroot'),'-nostdinc',
                    '-isystem',str(sdk/'sysroot/include'),'-isystem',resource+'/include',
                    '-idirafter'+str(ROOT/'src/kernel/include'),'-O2','-Wall','-Wextra','-Werror',
                    '-I'+str(ROOT/'third_party/bearssl/src'),'-I'+str(ROOT/'third_party/bearssl/inc'),
                    '-DCP_NETSHARE_HEADER="'+str(SERVICE/'apps/netshare/share.h')+'"','-c',str(source),'-o',str(obj)],check=True)
            symbols={}
            for obj in objects:
                for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
                    fields=line.split()
                    if len(fields)==3 and fields[1].isupper() and fields[1] not in ('W','V'):
                        self.assertNotIn(fields[2],symbols,fields[2]);symbols[fields[2]]=obj
            print(f'PASS provider i686: {len(objects)} units, {len(symbols)} unique strong external symbols')

if __name__=='__main__':unittest.main()
