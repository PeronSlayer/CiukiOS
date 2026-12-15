"""Four negative controls against production sources unchanged since Round 2.

Run after modules.py and desktop_input_run.py, sequentially with nice -n 19.
Only disposable source copies are changed; no production injector or edit.
Compile/link failures never count as a detected regression.
"""
# SPDX-License-Identifier: MIT
import importlib.util
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import modules
import desktop_object
import desktop_input_run
ROOT=modules.ROOT
BASE=ROOT/'build/host/isodevices/modules'
FS=['src/kernel/fs/'+n+'.c' for n in ('fs_port','blkreq','cache','path','fat','vfs','fs_ro','iso9660','partition')]
USB=['tests/host/isodevices/usb_device.c','tests/host/usb/input_queue.c',
     *('src/kernel/usb/'+n+'.c' for n in ('usb_core','ehci','uhci','ohci','usb_interrupt','usb_hub','usb_hid','hid_report','hid_input','usb_storage')),
     'tests/host/usb/hid_support.c','src/kernel/lib/sha256.c','src/kernel/fs/blkreq.c','src/kernel/lib/fmt.c']

def copy_source(folder,name,old=None,new=None,replacements=None):
    original=ROOT/name;text=original.read_text()
    if old is not None:
        assert text.count(old)==1,(name,old)
        # These are mutations of the exact reviewed Round-2 production code.
        assert subprocess.check_output(['git','show','100698f74:'+name],cwd=ROOT)==original.read_bytes()
        text=text.replace(old,new)
    def include(match):
        if not match[1].endswith(('.c','.h','.inc')):return match[0]
        path=original.parent/match[1]
        if not path.is_file():return match[0]
        path=path.resolve()
        return '"'+str((replacements or {}).get(path,path))+'"'
    text=re.sub(r'"([^"\n]+)"',include,text)
    target=folder/(name.replace('/','_'));target.write_text(text);return target

def expect_failure(label,command,needle,folder):
    result=subprocess.run(list(map(str,command)),cwd=ROOT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    (folder/(label+'.log')).write_text(result.stdout)
    assert result.returncode and needle in result.stdout,(label,result.returncode,result.stdout[-4000:])
    assert 'error: ' not in result.stdout,(label,'compile failure')
    print('PASS negative control',label,'detected:',needle,flush=True)

def shared(folder,replacement):
    objects=[replacement if name==replacement.parent.name else BASE/name/'module.o' for name in ('audio','net','usb','disk')]
    binary=folder/'shared-test'
    flags=[f for f in modules.FLAGS if f not in ('-DFS_HOST','-pthread')]
    modules.run('clang',*flags,ROOT/'tests/host/isodevices/shared_test.c',ROOT/'tests/host/isodevices/pirq.c',
                ROOT/'tests/host/entropy/unavailable_stub.c',*objects,'-Wl,--gc-sections','-o',binary)
    return binary

def main():
    parent=ROOT/'build/host/isodevices';parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='negative-',dir=parent) as tmp:
        folder=Path(tmp);modules.OUT=folder
        usb=copy_source(folder,'src/kernel/usb/usb_core.c',
            'if (h->irq_status) { usb_host_quarantine(h, "interrupt_host_error"); return; }',
            'if (h->irq_status) { return; }')
        obj=modules.module('usb',[usb if p=='src/kernel/usb/usb_core.c' else p for p in USB],flags=['-DCIUKI_USB_HOST'])
        expect_failure('usb-teardown',[shared(folder,obj),'0','0'],'m.host.quarantined && !m.host.ready',folder)
        ata=copy_source(folder,'src/kernel/drivers/ata.c','if (c->dma.armed) ata_dma_irq(c);','if (c->dma.armed) (void)c;')
        fixture=copy_source(folder,'tests/host/ata_test.c',replacements={(ROOT/'src/kernel/drivers/ata.c'):ata})
        disk=copy_source(folder,'tests/host/isodevices/disk_device.c',replacements={(ROOT/'tests/host/ata_test.c'):fixture})
        obj=modules.module('disk',[disk,'src/kernel/lib/fmt.c','tests/host/entropy/unavailable_stub.c',*FS,'src/kernel/lib/sha256.c'],
                           flags=['-I',str(ROOT/'tests/host/ata_amd_linux')])
        expect_failure('disk-completion',[shared(folder,obj),'0','0'],'channels[0].dma.irq_status&ATA_BM_IRQ',folder)
        native=copy_source(folder,'apps/setup/native.c','N.mouse_x+=e[i].value;N.mouse_y+=e[i].value2;','(void)e[i];')
        expect_failure('setup-pointer',[sys.executable,'-B',__file__,'--setup-control',native,folder],
                       'ui.mouse_x==ST_W/2+3',folder)
        source=copy_source(folder,'apps/desktop/input.c','desk_input(d,e);','(void)e;')
        desktop_object.sources=[str(source) if p=='apps/desktop/input.c' else p for p in desktop_object.sources]
        obj=desktop_object.build()
        desktop_input_run.OUT=folder/'desktop-input'
        expect_failure('desktop-consumer',[desktop_input_run.build(obj)],'desktop->keys[e->code]',folder)
if __name__=='__main__':
    if len(sys.argv)>1:
        assert len(sys.argv)==4 and sys.argv[1]=='--setup-control'
        modules.OUT=Path(sys.argv[3])
        spec=importlib.util.spec_from_file_location('setup_gate',ROOT/'tests/host/setup/run.py')
        setup=importlib.util.module_from_spec(spec);spec.loader.exec_module(setup)
        setup.SOURCES=[sys.argv[2] if p=='apps/setup/native.c' else p for p in setup.SOURCES]
        # Reuse the positive driver modules: only native.c is mutated here.
        modules.build=lambda:[BASE/name/'module.o' for name in ('audio','net','usb','disk')]
        setup.main()
    else:main()
