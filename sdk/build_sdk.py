#!/usr/bin/env python3
"""Build a pinned, offline CiukiOS SDK; never execute target configure probes."""
from __future__ import annotations
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tarfile
import time
import sys
sys.dont_write_bytecode=True

ROOT=Path(__file__).resolve().parent.parent
OUT=ROOT/'build/tools/ciuki-sdk'
ABI=ROOT/'src/kernel/include/ciuki/abi.h'

def digest(path): return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def run(cmd, **kw): return subprocess.run([str(x) for x in cmd],check=True,**kw)
def flags():
    spec=importlib.util.spec_from_file_location('kernel_build',ROOT/'scripts/build_kernel.py')
    m=importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return [x for x in m.CFLAGS if x not in ('-mno-80387',)]+['-ffunction-sections','-fdata-sections','-D__CIUKIOS__=1','-D_DEFAULT_SOURCE=1','-D__DYNAMIC_REENT__',f'-ffile-prefix-map={ROOT}=.',f'-fdebug-prefix-map={ROOT}=.','-fdebug-compilation-dir=.']

def generate(inc,lib,work):
    abi=ABI.read_text(); shutil.copy2(ABI,inc/'ciuki/abi.h')
    shutil.copy2(ABI.parent/'firmware_abi.h',inc/'ciuki/firmware_abi.h')
    shutil.copy2(ABI.with_name('input_abi.h'),inc/'ciuki/input_abi.h')
    for name in ('tzrule.h','tzdata.h'): shutil.copy2(ABI.with_name(name),inc/'ciuki'/name) # G1
    shutil.copy2(ROOT/'apps/desktop/protocol.h',inc/'ciuki/desktop.h')
    calls=re.findall(r'CIUKI_SYS_(\w+)\s*=\s*(\d+)',abi)
    defs=['/* Generated from ciuki/abi.h. */']
    for n,v in calls: defs.append(f'#define CIUKI_SYS_{n} {v}')
    for name in ('CIUKI_IMAGE_BASE','CIUKI_PAGE_SIZE'):
        value=re.search(r'^#define '+name+r' (\S+)',abi,re.M)[1]
        (lib/'abi.ld').open('a').write(f'{name} = {value};\n')
    (work/'abi-asm.h').write_text('\n'.join(defs)+'\n')
    asm=['#include "abi-asm.h"','.text']
    hdr=['#ifndef CIUKI_RAW_H','#define CIUKI_RAW_H','#include <stdint.h>']
    for name,value in calls:
        if name.startswith('RESERVED'): continue
        symbol='ciuki_raw_'+name.lower()
        hdr.append(f'uint32_t {symbol}(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);')
        asm+= [f'.section .text.{symbol},"ax",@progbits',f'.globl {symbol}',f'.type {symbol},@function',symbol+':',
            'pushl %ebp','pushl %edi','pushl %esi','pushl %ebx',f'movl $CIUKI_SYS_{name},%eax']
        for reg,off in zip(('ebx','ecx','edx','esi','edi','ebp'),range(20,44,4)): asm.append(f'movl {off}(%esp),%{reg}')
        asm+=['int $0x80','popl %ebx','popl %esi','popl %edi','popl %ebp','ret',f'.size {symbol},.-{symbol}']
    asm+=['.section .text.ciuki_syscall,"ax",@progbits','.globl ciuki_syscall','.type ciuki_syscall,@function','ciuki_syscall:',
        'pushl %ebp','pushl %edi','pushl %esi','pushl %ebx','movl 20(%esp),%eax']
    for reg,off in zip(('ebx','ecx','edx','esi','edi','ebp'),range(24,48,4)): asm.append(f'movl {off}(%esp),%{reg}')
    asm+=['int $0x80','popl %ebx','popl %esi','popl %edi','popl %ebp','ret','.size ciuki_syscall,.-ciuki_syscall',
        '.section .text.__ciuki_sigreturn,"ax",@progbits','.globl __ciuki_sigreturn','.type __ciuki_sigreturn,@function','__ciuki_sigreturn:',
        'leal -4(%esp),%ebx','movl $CIUKI_SYS_SIGRETURN,%eax','int $0x80','ud2','.size __ciuki_sigreturn,.-__ciuki_sigreturn',
        '.section .note.GNU-stack,"",@progbits']
    (work/'syscalls.S').write_text('\n'.join(asm)+'\n'); (inc/'ciuki/raw.h').write_text('\n'.join(hdr+['#endif'])+'\n')

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--archive',type=Path,default=ROOT/'build/downloads/newlib/newlib-4.5.0.20241231.tar.gz')
    ap.add_argument('--jobs',type=int,choices=(1,2),default=2)
    args=ap.parse_args(); start=time.monotonic()
    ft_spec=importlib.util.spec_from_file_location('sdk_freetype',ROOT/'sdk/freetype/build.py')
    ft=importlib.util.module_from_spec(ft_spec); ft_spec.loader.exec_module(ft)
    ft_src=ft.source()  # Fail before removing an installed SDK if the pin is unavailable.
    gl_spec=importlib.util.spec_from_file_location('sdk_libgl',ROOT/'sdk/libgl/build.py')
    gl=importlib.util.module_from_spec(gl_spec); gl_spec.loader.exec_module(gl)
    gl_recipe=gl.recipe()
    pins=json.loads((ROOT/'config/sdk-pins.json').read_text()); source=pins['newlib']
    if not args.archive.is_file() or digest(args.archive)!=source['sha256']:
        ap.error('missing newlib archive or SHA-256 mismatch; no download/fallback is permitted')
    if not re.fullmatch('[0-9a-f]{40}',source['commit']): ap.error('upstream commit must be immutable')
    patch_paths=sorted((ROOT/'sdk/newlib/patches').glob('*.patch'))
    hashes={p.name:digest(p) for p in patch_paths}
    if hashes!=source['patches']: ap.error('unrecorded or changed newlib patch')
    tool_pins=json.loads((ROOT/'config/toolchain.json').read_text()); tool_info={}
    for tool in ('clang','ld.lld','nasm','llvm-ar','llvm-ranlib','llvm-readelf','llvm-objdump','llvm-size'):
        path=Path(shutil.which(tool) or tool).absolute()
        version=run([path,'-v' if tool=='nasm' else '--version'],capture_output=True,text=True).stdout.strip()
        major=re.search(r'(?:version |LLD |LLVM version )(\d+)',version)
        expected=tool_pins['nasm_major' if tool=='nasm' else 'ld_lld_major' if tool=='ld.lld' else 'clang_major']
        if not major or int(major[1])!=expected: ap.error(f'{tool} does not match pinned major {expected}')
        if version!=pins['tools'][tool]['version'] or digest(path)!=pins['tools'][tool]['sha256']:
            ap.error(f'{tool} differs from config/sdk-pins.json; lead must qualify an updated pin')
        tool_info[tool]={'path':str(path),'version':version,'sha256':digest(path)}
    if OUT.exists(): shutil.rmtree(OUT)
    work=OUT/'work'; work.mkdir(parents=True)
    tmp=work/'temp'; tmp.mkdir(); os.environ['TMPDIR']=str(tmp)
    inc=OUT/'sysroot/include'; lib=OUT/'sysroot/lib'; lib.mkdir(parents=True); inc.mkdir(parents=True)
    with tarfile.open(args.archive) as archive: archive.extractall(work,filter='data')
    src=work/source['directory']; build=work/'newlib-build'; build.mkdir()
    env=os.environ.copy(); env['TMPDIR']=str(tmp); env['CIUKI_NEWLIB_PORT']='yes'
    env['SOURCE_DATE_EPOCH']=source['source_date_epoch'].__str__()
    env.pop('CPATH',None); env.pop('C_INCLUDE_PATH',None); env.pop('LIBRARY_PATH',None)
    for patch in patch_paths: run(['patch','--batch','--fuzz=0','-p1','-i',patch],cwd=src,stdout=subprocess.DEVNULL)
    shutil.copytree(ROOT/'sdk/sysroot-overlay/include',src/'newlib/libc/include',dirs_exist_ok=True)
    shutil.copy2(ABI,src/'newlib/libc/include/ciuki/abi.h')
    shutil.copy2(ABI.parent/'firmware_abi.h',src/'newlib/libc/include/ciuki/firmware_abi.h')
    shutil.copy2(ABI.with_name('input_abi.h'),src/'newlib/libc/include/ciuki/input_abi.h')
    cflags=flags()
    cc=work/'target-cc'; cc.write_text('#!/bin/sh\nexec '+shlex.join([tool_info['clang']['path'],*cflags,'-fuse-ld=lld','-nostdinc','-isystem',str(Path(run([tool_info['clang']['path'],'-print-resource-dir'],capture_output=True,text=True).stdout.strip())/'include'),'-isystem',str(src/'newlib/libc/include'),'-Wno-error','-Wno-deprecated-non-prototype','-Dasm=__asm__'])+' "$@"\n'); cc.chmod(0o755)
    env.update(CC=str(cc),CC_FOR_TARGET=str(cc),AR=tool_info['llvm-ar']['path'],AR_FOR_TARGET=tool_info['llvm-ar']['path'],RANLIB=tool_info['llvm-ranlib']['path'],RANLIB_FOR_TARGET=tool_info['llvm-ranlib']['path'],AS=str(cc),AS_FOR_TARGET=str(cc),LD=tool_info['ld.lld']['path'],LD_FOR_TARGET=tool_info['ld.lld']['path'],CFLAGS='-O2 -g')
    configure=json.loads((ROOT/'sdk/newlib/recipe.json').read_text())['configure']+[f'--prefix={OUT}/work/install']
    log=OUT/'build.log'
    with log.open('w') as output:
        for cmd in ([src/'newlib/configure',*configure],['make',f'-j{args.jobs}','V=1'],['make','install']):
            print('[sdk]',cmd[0],flush=True); run(cmd,cwd=build,env=env,stdout=output,stderr=subprocess.STDOUT)
    shutil.copytree(src/'newlib/libc/include',inc,dirs_exist_ok=True)
    shutil.copy2(build/'newlib.h',inc/'newlib.h'); shutil.copy2(src/'newlib/libc/include/_newlib_version.h',inc/'_newlib_version.h')
    for name in ('libc.a','libm.a'): shutil.copy2(build/name,lib/name)
    generate(inc,lib,work)
    shutil.copy2(ROOT/'sdk/ciuki.ld',lib/'ciuki.ld')
    resource=Path(run([tool_info['clang']['path'],'-print-resource-dir'],capture_output=True,text=True).stdout.strip())/'include'
    ft_flags=[*cflags,'-nostdinc','-isystem',str(resource),'-I',str(inc)]
    ft_library=ft.build(work/'freetype',cc=tool_info['clang']['path'],ar=tool_info['llvm-ar']['path'],flags=ft_flags,env=env)
    ft.install_headers(inc,ft_src)
    shutil.copy2(ft_library,lib/'libfreetype.a')
    gl_library=gl.build(work/'libgl',cc=tool_info['clang']['path'],ar=tool_info['llvm-ar']['path'],flags=ft_flags,env=env)
    gl.install_headers(inc)
    shutil.copy2(gl_library,lib/'libgl.a')
    def compile(path,obj,extra=()):
        run([tool_info['clang']['path'],*cflags,'-Werror','-nostdinc','-isystem',str(resource),'-I',inc,'-I',work,*extra,'-c',path,'-o',obj],env=env)
    compile(ROOT/'sdk/crt/crt0.S',lib/'crt0.o')
    objects={}
    for family in ('crt','libciuki','libpthread','libfont','libreg','libzip'):
        objects[family]=[]
        for path in sorted((ROOT/'sdk'/family).glob('*.c')):
            extra=ft.includes(ft_src) if family=='libfont' else ()
            if family=='libzip': extra=('-DUSE_FILE32API',)
            if family=='libciuki' and path.name=='posix.c':
                extra=('-I',ROOT/'src/kernel/include')
            if family=='libciuki' and path.name=='locale.c':
                extra=('-I',src/'newlib/libc/locale')
            obj=work/(family+'_'+path.stem+'.o'); compile(path,obj,extra); objects[family].append(obj)
    # Preserve applications' -lfont link interface: its archive owns the minimal
    # engine as well. libfreetype.a is available for future validated GDI users.
    objects['libfont'].extend(work/'freetype'/name for name in ft.OBJECTS)
    obj=work/'syscalls.o'; compile(work/'syscalls.S',obj); objects['libciuki'].append(obj)
    # f9-02 libdisk: the stub and canonical MBR code are assembled from
    # src/boot by the pinned nasm into a generated source; digests go to
    # the manifest. Header installed as <libdisk.h>.
    disk_include=('-I',ROOT/'sdk/libdisk/include','-I',ROOT/'sdk/libdisk')
    run(['python3',ROOT/'sdk/libdisk/gen_boot.py','--out',work/'libdisk_boot.c','--nasm',tool_info['nasm']['path'],
         '--manifest',work/'libdisk_boot.json'],env=env)
    objects['libdisk']=[]
    for path in sorted((ROOT/'sdk/libdisk').glob('*.c'))+[work/'libdisk_boot.c']:
        obj=work/('libdisk_'+path.stem+'.o'); compile(path,obj,disk_include); objects['libdisk'].append(obj)
    shutil.copy2(ROOT/'sdk/libdisk/include/libdisk.h',inc/'libdisk.h')
    # Production Setup archive, including the shared Control Panel codecs.
    setup_include=('-DCIUKI_CONFIG_USER','-I',ROOT/'src/kernel/include','-I',ROOT/'sdk/libdisk/include','-I',ROOT/'sdk/libsetup/include')
    objects['libsetup']=[]
    setup_sources=sorted((ROOT/'sdk/libsetup').glob('*.c'))+[ROOT/'apps/control/configuration.c',ROOT/'src/kernel/net/config.c',ROOT/'apps/desktop/settings_io.c']
    for path in setup_sources:
        obj=work/('libsetup_'+path.stem+'.o'); compile(path,obj,setup_include); objects['libsetup'].append(obj)
    for name in ('setup_txn.h','setup_inf.h'):
        shutil.copy2(ROOT/'sdk/libsetup/include'/name,inc/name)
    shutil.copy2(ROOT/'sdk/libzip/ciukizip.h',inc/'ciukizip.h')
    for name,objs in [('libciuki',objects['crt']+objects['libciuki']),('libpthread',objects['libpthread']),('libfont',objects['libfont']),('libreg',objects['libreg']),('libdisk',objects['libdisk']),('libsetup',objects['libsetup']),('libzip',objects['libzip'])]:
        run([tool_info['llvm-ar']['path'],'rcsD',lib/(name+'.a'),*objs])
    helpers=work/'helpers.o'; compile(ROOT/'sdk/newlib/helpers.c',helpers)
    run([tool_info['llvm-ar']['path'],'rcsD',lib/'libcompiler.a',helpers])
    binpath=OUT/'bin'; binpath.mkdir(); shutil.copy2(ROOT/'sdk/bin/ciuki-cc',binpath/'ciuki-cc'); (binpath/'ciuki-cc').chmod(0o755)
    # Persist the actual recipe before wrapper inspection.
    manifest={'tools':tool_info,'newlib':source,'configure':configure,'flags':cflags,'newlib_compile_extra_flags':['-Wno-error','-Wno-deprecated-non-prototype','-Dasm=__asm__'],'port':'CiukiOS equivalent configure.host + libciuki hooks',
              'sdk_repository':str(ROOT),'input_abi_sha256':digest(ABI.with_name('input_abi.h')),'abi_sha256':digest(ABI),'patches':hashes,'runtime_qualification':'not_run'}
    notice_dir=OUT/'licenses'; notice_dir.mkdir()
    shutil.copy2(src/'COPYING.NEWLIB',notice_dir/'COPYING.NEWLIB')
    shutil.copy2(ROOT/'sdk/LICENSE',notice_dir/'SDK-MIT.txt')
    shutil.copy2(ROOT/'sdk/libdisk/NOTICE',notice_dir/'libdisk.txt')
    shutil.copy2(ROOT/'sdk/libsetup/NOTICE',notice_dir/'libsetup.txt')
    (notice_dir/'libzip.txt').write_text((ROOT/'sdk/libzip/LICENSE').read_text()+'\n'+
         (ROOT/'docs/licenses/zlib-1.3.1-minizip-NOTICES.txt').read_text())
    manifest['zip_backend']={'name':'minizip + zlib inflate','version':'1.3.1',
         'link_flags':['-lzip'],'headers':['ciukizip.h'],'compile_flags':['-DUSE_FILE32API'],
         'notice':'licenses/libzip.txt','upstream':'sdk/libzip/UPSTREAM.md'}
    ft.notices(notice_dir)
    gl.notices(notice_dir)
    manifest['opengl_backend']={'name':'TinyGL front-end with the shared opengl32 engine',**gl_recipe,'notice':'sdk/libgl/LICENSE-TinyGL.txt','engine_notice':'licenses/opengl-engine-LGPL-2.1.txt'}
    manifest['font_backend']={'name':'FreeType',**ft.recipe(),'notice':'licenses/FreeType-FTL.txt',
                             'source_files':{str(p.relative_to(ft_src)):digest(p) for p in sorted(ft_src.rglob('*')) if p.is_file() and p.name!='ciuki-source-hashes.json'}}
    inventory=[]
    # make's compile commands identify every compiled newlib file (a superset of linked members).
    dependency_text='\n'.join(p.read_text() for p in build.rglob('*.Po'))
    paths=set(re.findall(re.escape(str(src))+r'/([^\s]+\.[cSh])(?:\s|$)',log.read_text()+'\n'+dependency_text))
    paths={str((src/p).resolve().relative_to(src)) for p in paths if (src/p).is_file() and (src/p).resolve().is_relative_to(src)}
    for rel in sorted(paths):
        path=src/rel
        if not path.is_file(): continue
        contents=path.read_text(errors='replace')
        comments=re.findall(r'/\*.*?\*/',contents,re.S)
        notice='\n\n'.join(c for c in comments if re.search('copyright|licens|permission|public domain|warranty|redistribut',c,re.I))
        dst=notice_dir/'newlib'/rel; dst.parent.mkdir(parents=True,exist_ok=True)
        dst.write_text(notice or 'No inline notice; consult COPYING.NEWLIB and retained upstream source.\n')
        inventory.append({'source':rel,'sha256':digest(path),'notice':str(dst.relative_to(OUT)),'notice_sha256':digest(dst)})
    manifest['compiled_file_licenses']=inventory
    manifest['sdk_compiled_file_licenses']=[{'source':str(p.relative_to(ROOT)),'sha256':digest(p),'notice':'licenses/libzip.txt' if 'libzip' in p.parts and p.name!='ciukizip.c' else 'sdk/libgl/LICENSE-TinyGL.txt' if 'libgl/vendor' in str(p) else 'licenses/libdisk.txt' if 'libdisk' in p.parts else 'licenses/SDK-MIT.txt'} for p in sorted((ROOT/'sdk').rglob('*')) if p.suffix in ('.c','.S') and 'tests' not in p.parts]
    manifest['sdk_compiled_file_licenses'].extend({'source':str(p.relative_to(ROOT)),'sha256':digest(p),'notice':'licenses/libsetup.txt'} for p in setup_sources if 'sdk' not in p.parts)
    manifest['generated_stub_license']={'source':'work/syscalls.S','abi_sha256':digest(ABI),'notice':'licenses/SDK-MIT.txt'}
    # f9-02: libdisk embeds boot-code bytes assembled from GPL-2.0-only
    # sources and mkfs.fat 4.2's FAT32 boot program (format.c). Preserve the
    # origins/notices under the owner's accepted mixed-licence policy.
    manifest['libdisk_boot']={'generated':'work/libdisk_boot.c','code':json.loads((work/'libdisk_boot.json').read_text()),
         'notice':'licenses/libdisk.txt','format_boot_program_license':'GPL-3.0-or-later',
         'format_boot_program':'mkfs.fat 4.2 FAT32 boot program bytes in sdk/libdisk/format.c (dosfstools)'}
    manifest['license_scope']={'runtime':'newlib per-file notices; SDK MIT; zlib/minizip zlib licence; FreeType FTL; TinyGL acknowledgment licence; exact ABI header GPL-2.0-only (contract issue documented)',
         'tools_build_only':'LLVM Apache-2.0 WITH LLVM-exception; NASM BSD; upstream configure/build licenses retained in source',
         'excluded':'libgloss, libnosys, libc/sys board ports, POSIX/unix/signal sample wrappers'}
    manifest['files']={str(p.relative_to(OUT)):digest(p) for p in sorted((OUT/'sysroot').rglob('*')) if p.is_file()}
    manifest['sdk_sources']={str(p.relative_to(ROOT)):digest(p) for p in sorted((ROOT/'sdk').rglob('*')) if p.is_file() and '__pycache__' not in str(p)}
    for name in ('apps/control/configuration.c','apps/control/configuration.h','apps/desktop/settings_io.c','apps/desktop/settings_io.h','apps/desktop/settings.h','apps/desktop/catalog.h','src/kernel/net/config.c','src/kernel/include/ciuki/net_config.h',
                 'src/shared/native_locations.h','src/shared/native_machine_locations.inc'):  # fx-folderids: sdk/private/machine_folders.h
        manifest['sdk_sources'][name]=digest(ROOT/name)
    manifest['sdk_sources']['config/sdk-pins.json']=digest(ROOT/'config/sdk-pins.json')
    manifest['sdk_sources']['docs/licenses/zlib-1.3.1-minizip-NOTICES.txt']=digest(ROOT/'docs/licenses/zlib-1.3.1-minizip-NOTICES.txt')
    manifest['sdk_sources']['src/kernel/include/ciuki/firmware_abi.h']=digest(ABI.parent/'firmware_abi.h')
    (OUT/'manifest.json').write_text(json.dumps(manifest,indent=2,sort_keys=True)+'\n')
    run([binpath/'ciuki-cc','--self-test'],env=env)
    run(['python3',ROOT/'sdk/tests/check_sdk.py'],env=env)
    # fx-redsd item 3: the manifest records content only. Every payload recipe
    # (Lua, desktop, TinyCC, Setup, the image) pins its SHA-256, so a timing
    # field made each identical `make sdk` stale all of them. The time goes
    # to the build log only.
    build_seconds=round(time.monotonic()-start,3)
    linked={}
    for mapfile in (OUT/'tests').glob('*.elf.map'):
        members=sorted(set(re.findall(r'([^\s/]+\.a)\(([^)]+)\)',mapfile.read_text())))
        linked[mapfile.name.removesuffix('.map')]=[{'archive':a,'member':o,'source_notices':['licenses/SDK-MIT.txt','sdk/libgl/LICENSE-TinyGL.txt','licenses/opengl-engine-LGPL-2.1.txt'] if a=='libgl.a' else ['licenses/SDK-MIT.txt','licenses/libdisk.txt'] if a=='libdisk.a' else ['licenses/SDK-MIT.txt','licenses/libsetup.txt'] if a=='libsetup.a' else ['licenses/SDK-MIT.txt','licenses/FreeType-FTL.txt'] if a in ('libfont.a','libfreetype.a') else ['licenses/SDK-MIT.txt','licenses/libzip.txt'] if a=='libzip.a' else ['licenses/SDK-MIT.txt'] if a in ('libciuki.a','libpthread.a','libreg.a','libcompiler.a') else [entry['notice'] for entry in inventory if Path(entry['source']).stem==o.removeprefix('libc_a-').removeprefix('libm_a-').removesuffix('.o')]} for a,o in members]
    manifest['linked_file_licenses']=linked
    manifest['test_evidence']=json.loads((OUT/'tests/host-checks.json').read_text())
    manifest['installed_bytes']=sum(p.stat().st_size for p in (OUT/'sysroot').rglob('*') if p.is_file())
    manifest['license_files']={str(p.relative_to(OUT)):digest(p) for p in notice_dir.rglob('*') if p.is_file()}
    (OUT/'manifest.json').write_text(json.dumps(manifest,indent=2,sort_keys=True)+'\n')
    print(f"[sdk] complete: {build_seconds} seconds; {manifest['installed_bytes']} installed bytes",flush=True)

if __name__=='__main__': main()
