"""Focused production V3 first-paint regression. No guest or image build."""
import os
from pathlib import Path
import subprocess
import unittest
from tests.host.desktop.test_desktop import SHELL_SOURCES
ROOT=Path(__file__).resolve().parents[2]

class Stfiles(unittest.TestCase):
    def test_dos_key_wait(self):
        out=ROOT/'build/host/stfiles';out.mkdir(parents=True,exist_ok=True)
        subprocess.run(['python3','-B',str(ROOT/'tests/host/vm/prepare_lifecycle.py'),str(ROOT),str(ROOT/'build/host')],check=True)
        pool=subprocess.check_output(['python3','-B',str(ROOT/'tests/host/vm/pool_build.py'),str(ROOT),str(ROOT/'build/host/vm')],text=True).strip()
        flags=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
               '-I'+str(ROOT/'src/kernel/include')]
        objects=[]
        for unit in ('vm_source','opl3','mixer'):
            obj=out/(unit+'.o');objects.append(str(obj))
            subprocess.run([*flags,'-include',str(ROOT/'tests/host/vm_audio_shim.h'),'-c',
                            str(ROOT/f'src/kernel/audio/{unit}.c'),'-o',str(obj)],check=True)
        sources=['tests/host/dosvm_test.c','tests/host/dosvm_uaddr_model.c','src/kernel/net/ipx_config.c',
                 'src/kernel/net/bridge.c','src/kernel/vm/dosvm_ipx.c','src/kernel/vm/dosvm_ne2000.c',
                 'src/kernel/lib/fmt.c','src/kernel/lib/sha256.c','src/kernel/vm/virtual_vga.c',
                 'src/kernel/vm/virtual_vga_bios.c','src/kernel/vm/vga_x86.c','src/kernel/vm/vga_presenter.c']
        binary=out/'dos-key-wait'
        subprocess.run([*flags,'-Wno-pointer-to-int-cast','-ffunction-sections','-fdata-sections',
                        '-Wl,--gc-sections','-I'+str(ROOT/'build/host'),
                        *(str(ROOT/s) for s in sources),*objects,pool,'-pthread','-Wl,-u,pool_fixture_start',
                        '-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=60,env=dict(os.environ,CIUKI_VM_BATCHPAUSE='1'))

    def test_v3_first_paints(self):
        out=ROOT/'build/host/stfiles';out.mkdir(parents=True,exist_ok=True)
        binary=out/'v3-first-paints'
        sources=[ROOT/'apps/desktop'/n for n in ('protocol.c','client.c','input.c','compositor.c','theme.c')]
        sources+=SHELL_SOURCES
        sources+=[ROOT/'apps/libdeskui'/n for n in ('icons.c','icon_map.c','iconx.c','fileicon.c','v3.c')]
        sources+=[ROOT/'tests/host/desktop'/n for n in ('fake.c','v3_test.c')]
        subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-include',
                        str(ROOT/'tests/host/desktop/replay_base.h'),'-O1','-g','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'apps/desktop'),'-I'+str(ROOT/'src/kernel/include'),
                        *map(str,sources),'-o',str(binary)],check=True)
        subprocess.run([str(binary),'--stfiles-only'],check=True,timeout=60,env=dict(os.environ))

if __name__=='__main__':unittest.main()
