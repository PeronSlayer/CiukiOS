"""Executable host/RUN integration with an independent instruction oracle."""
import os
import runpy
from pathlib import Path
import subprocess
import unittest
from scripts.win16 import fixtures
from tests.host.win16.test_native_build import I686

ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/host/win16/execution'

def program(with_library=False):
    code=bytearray()
    relocs=[]
    def call(module,ordinal):
        offset=len(code)+1
        code.extend(b'\x9a\0\0\0\0')
        relocs.append(dict(source=offset,type=3,flags=1,target1=module,target2=ordinal))
    call(1,91)
    code.extend(b'\x5d\x68\0\0')
    call(1,30)
    code.extend(b'\x68\0\0')
    call(2,5)
    if with_library:call(3,1)
    call(1,3)
    code.extend(b'\xb8\x07\x4c\xcd\x21')
    code.extend(b'\x90'*(128-len(code)))
    code.extend(b'\xb8\x78\x56\xba\x34\x12\xca\x0a\0')
    code.extend(b'\x90'*(160-len(code)))
    code.extend(b'\x1e\x68\xbc\x02\x68\0\0')
    call(1,56)
    code.extend(b'\x90'*(224-len(code)));code.extend(b'\xcd\x2f')
    return fixtures.synthetic({'model':{'header':{'heap':128,'stack':128,'sp':256},
        'modules':['KERNEL','USER']+(['FIXDLL'] if with_library else []),'segments':[
            {'flags':0x40,'hex':code.hex(),'allocation':256,'relocs':relocs},
            {'flags':0x41,'zero':True,'allocation':1024}],
        'resident':[['RUNTEST',0],['Main',1]]}})

class Execution(unittest.TestCase):
    def test_kernel_i686(self):
        OUT.mkdir(parents=True,exist_ok=True)
        flags=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
        for unit in ('proc/win32/win16_dos','proc/win32/win16','proc/win32/diagnostics',
                     'proc/win32/records','proc/win32/syscall','proc/win32/message','vm/dos_file'):
            subprocess.run(['nice','-n','19','clang',*flags,'-I'+str(ROOT/'src/kernel/include'),
                '-c',str(ROOT/'src/kernel'/f'{unit}.c'),'-o',str(OUT/(unit.replace('/','_')+'.o'))],check=True)

    def test_protected_dos_files(self):
        OUT.mkdir(parents=True,exist_ok=True)
        units=['fs/fs_port','fs/blkreq','fs/cache','fs/path','fs/fat','fs/vfs','fs/fs_ro','fs/native_namespace',
               'vm/dos_file','vm/dos_file_volume','vm/dos_unified','vm/dos_unified_ifs']
        binary=OUT/'dos-protected'
        subprocess.run(['nice','-n','19','clang','-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-std=c17',
            '-Wall','-Wextra','-Werror','-g','-O1','-fsanitize=address,undefined',
            '-fno-sanitize-recover=undefined','-fno-omit-frame-pointer','-pthread',
            '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'src/kernel/fs'),
            '-Wl,--wrap=vfs_read,--wrap=vfs_write',
            '-Wl,--wrap=malloc,--wrap=calloc,--wrap=aligned_alloc,--wrap=free',
            *[str(ROOT/'src/kernel'/f'{unit}.c') for unit in units],
            str(ROOT/'tests/host/dos_file_api_test.c'),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary),'--win16'],check=True)

    def test_winmem32(self):
        OUT.mkdir(parents=True,exist_ok=True)
        binary=OUT/'winmem32'
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win32/include'),
            str(ROOT/'tests/host/win16/winmem_test.c'),str(ROOT/'sdk/win16/host/winmem.c'),
            str(ROOT/'sdk/win16/rt/sel16.c'),str(ROOT/'sdk/win16/rt/ldt16.c'),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary)],check=True)

    def test_production_dispatcher(self):
        OUT.mkdir(parents=True,exist_ok=True)
        data=program(with_library=True)
        if isinstance(data,tuple): data=data[0]
        image=OUT/'runtest.exe';image.write_bytes(data)
        dll=OUT/'fixdll.dll'
        dll.write_bytes(fixtures.synthetic({'model':{
            'header':{'flags':0x8001,'autodata':2,'heap':64,'stack':0,'cs':1,'ip':0,'ss':0,'sp':0},
            'modules':['DEPDLL','KERNEL'],'resident':[['FIXDLL',0],['Bark',1],['WEP',2],['DRIVERPROC',1]],
            'entries':[{'kind':'fixed','segment':1,'offset':24,'flags':1},
                       {'kind':'fixed','segment':1,'offset':32,'flags':1}],
            'segments':[{'flags':0x40,'hex':('6800006800006840009a00000000b80100cb'+'90'*6+'b8efbecb'+'90'*4+'b80100ca0200'),
                         'allocation':64,'relocs':[dict(source=10,type=3,flags=1,target1=2,target2=4)]},
                        {'flags':0x41,'zero':True,'allocation':128}]}}))
        dep=OUT/'depdll.dll'
        dep.write_bytes(dll.read_bytes().replace(b'DEPDLL',b'KERNEL').replace(b'FIXDLL',b'DEPDLL'))
        sources=[ROOT/'tests/host/win16/host_execution_test.c',ROOT/'tests/host/win16/ui_host_endpoints.c',
                 *sorted((ROOT/'sdk/win16/host').glob('*.c')),
                 *sorted((ROOT/'sdk/win16/ui').glob('*.c')),
                 *sorted((ROOT/'sdk/win16/rt').glob('*.c')),ROOT/'sdk/win16/ne/ne.c']
        sources=[s for s in sources if s.name not in ('platform.c','main.c')]
        flags=['-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win16/rt')]
        binary=OUT/'execution'
        subprocess.run(['nice','-n','19','clang','-std=c17','-O1','-g','-DW32_HOST_MODEL',
            '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            *flags,*map(str,sources),'-o',str(binary)],check=True)
        subprocess.run(['nice','-n','19',str(binary),str(image),str(dll),str(dep)],check=True,env=os.environ)

    def test_i686_host(self):
        OUT.mkdir(parents=True,exist_ok=True)
        for source in sorted((ROOT/'sdk/win16/host').glob('*.c')):
            subprocess.run(['nice','-n','19','clang',*I686,'-I'+str(ROOT/'sdk/win32/include'),
                '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win16/rt'),'-c',str(source),
                '-o',str(OUT/(source.stem+'.o'))],check=True)
