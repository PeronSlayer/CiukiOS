"""Join existing driver fixtures without colliding kernel platform symbols.

Each module keeps the complete production code and its own hardware model.
objcopy renames defined ELF globals and their references (never C source).
Defined platform state stays private; undefined host-boundary imports keep
their names. Device bridges use the explicit iso_* ABI. Real handler pointers
are registered directly in the common production IRQ registry.
"""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/host/isodevices/modules'
FLAGS=['-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-macro-redefined',
       '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
       '-ffunction-sections','-fdata-sections','-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread',
       '-I',str(ROOT/'src/kernel/include'),'-I',str(ROOT/'src/kernel/fs'),'-I',str(ROOT/'tests/host'),'-I',str(ROOT/'build/host')]
def run(*args):
    subprocess.run(list(map(str,args)),cwd=ROOT,check=True)
def module(name,sources,objects=(),flags=()):
    print("BUILD fixture module",name,flush=True)
    folder=OUT/name;folder.mkdir(parents=True,exist_ok=True)
    compiled=[]
    for i,source in enumerate(sources):
        obj=folder/f'{i}.o';run('clang',*FLAGS,*flags,'-c',ROOT/source,'-o',obj);compiled.append(obj)
    raw=folder/'raw.o';result=folder/'module.o'
    run('ld','-r',*compiled,*objects,'-o',raw)
    symbols=subprocess.check_output(['nm','-g','--defined-only',str(raw)],text=True)
    public={line.split()[-1] for line in symbols.splitlines() if line.strip() and line.split()[-1].startswith('iso_')}
    undefined={line.split()[-1] for line in subprocess.check_output(['nm','-u',str(raw)],text=True).splitlines() if line.strip()}
    prefix='iso_'+name+'_'
    prefixed=folder/'prefixed.o'
    # Prefix local COMDAT signatures too: ASan's switch-table groups must
    # not be coalesced with another fixture's private copy of the same unit.
    run('objcopy','--prefix-symbols='+prefix,raw,prefixed)
    mapping=folder/'symbols.map'
    mapping.write_text(''.join(f'{prefix}{n} {n}\n' for n in sorted(public|undefined|{'___asan_globals_registered'})))
    run('objcopy','--redefine-syms='+str(mapping),prefixed,result)
    for path in [*compiled,raw,prefixed]:path.unlink()
    return result

def build():
    OUT.mkdir(parents=True,exist_ok=True)
    # Use the same upstream-provider objects and compiler seam as audio/run.sh.
    objects_file=OUT/'audio-objects.txt'
    provider_flags=['-O1',next(f for f in FLAGS if f.startswith('-fsanitize=')),'-ffunction-sections','-fdata-sections']
    run('bash',ROOT/'tests/host/audio/run.sh','--objects',OUT/'audio-objects',objects_file,*provider_flags)
    # audio/run.sh --objects does not write the VM-creation model that
    # vm_creation_test.inc includes; generate it beside audioroute_ids.inc.
    run('python3','-B',ROOT/'tests/host/vm_creation_model.py',OUT/'audio-objects'/'vm_creation_model.inc')
    fs=['src/kernel/fs/'+n+'.c' for n in ('fs_port','blkreq','cache','path','fat','vfs','fs_ro','iso9660','partition')]
    audio=module('audio',['tests/host/isodevices/audio_device.c',*fs,'src/kernel/lib/sha256.c','tests/host/proc/signal_legacy.c'],
                 objects=objects_file.read_text().splitlines(),
                 # audio/run.sh --objects writes audioroute_ids.inc (included by
                 # audioroute_test.inc) into the objects directory, not build/host.
                 flags=['-I',str(OUT/'audio-objects')])
    # Only the namespaced library is a link input. Do not retain duplicate
    # unnamespaced provider copies where the canonical audio audit scans.
    for path in map(Path,objects_file.read_text().splitlines()):
        path.unlink();path.with_suffix('.d').unlink(missing_ok=True)
    objects_file.unlink();(OUT/'provider-flags.txt').unlink(missing_ok=True)
    net=module('net',['tests/host/isodevices/net_device.c','src/kernel/lib/fmt.c','tests/host/security/subject_fixture.c'])
    usb_sources=['tests/host/isodevices/usb_device.c','tests/host/usb/input_queue.c',
        *('src/kernel/usb/'+n+'.c' for n in ('usb_core','ehci','uhci','ohci','usb_interrupt','usb_hub','usb_hid','hid_report','hid_input','usb_storage')),
        'tests/host/usb/hid_support.c','src/kernel/lib/sha256.c','src/kernel/fs/blkreq.c','src/kernel/lib/fmt.c']
    usb=module('usb',usb_sources,flags=['-DCIUKI_USB_HOST'])
    disk=module('disk',['tests/host/isodevices/disk_device.c','src/kernel/lib/fmt.c',
                       'tests/host/entropy/unavailable_stub.c',*fs,'src/kernel/lib/sha256.c'],flags=['-I',str(ROOT/'tests/host/ata_amd_linux')])
    result=[audio,net,usb,disk]
    seen={}
    for obj in result:
        for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
            if not line.strip():continue
            name=line.split()[-1]
            if name=='___asan_globals_registered':continue  # one ASan ELF registration domain
            assert name not in seen, f'duplicate external symbol {name}: {seen.get(name)} and {obj}'
            seen[name]=obj
    print('PASS nm: isolated fixture modules,',len(seen),'distinct external definitions',flush=True)
    return result
if __name__=='__main__':
    objects=build()
    binary=OUT/'shared-test'
    common_flags=[f for f in FLAGS if f not in ('-DFS_HOST','-pthread')]
    run('clang',*common_flags,ROOT/'tests/host/isodevices/shared_test.c',ROOT/'tests/host/isodevices/pirq.c',
        ROOT/'tests/host/entropy/unavailable_stub.c',*objects,'-Wl,--gc-sections','-o',binary)
    for line in ('0','255'):
        for fault in range(3):run(binary,line,fault)
