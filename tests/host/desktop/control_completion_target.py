"""Compile cp changes with production i686 SDK flags; no image or SDK build."""
# SPDX-License-Identifier: MIT
import json
import os
import runpy
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
SDK = ROOT / 'build/tools/ciuki-sdk'
OUT = ROOT / 'build/host/cp-completion-target'
OUT.mkdir(parents=True, exist_ok=True)
manifest = json.loads((SDK / 'manifest.json').read_text())
clang = manifest['tools']['clang']['path']
resource = subprocess.check_output([clang, '-print-resource-dir'], text=True).strip()
flags = [clang, *manifest['flags'], '--sysroot='+str(SDK / 'sysroot'), '-nostdinc',
         '-isystem', str(SDK / 'sysroot/include'), '-isystem', resource+'/include',
         '-I'+str(ROOT/'sdk/sysroot-overlay/include'),
         '-include', str(ROOT / 'src/kernel/include/ciuki/abi.h'),
         '-idirafter'+str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'sdk/win32/include'),
         '-I', str(ROOT / 'apps/desktop'), '-O2', '-Wall', '-Wextra', '-Werror']
flags += ['-I'+str(ROOT/'third_party/bearssl/inc'),'-I'+str(ROOT/'third_party/bearssl/src')]
for source in ('apps/control/certificates.c', *runpy.run_path(str(ROOT/'apps/control/certificate_sources.py'))['CRYPTO'], 'apps/control/app.c', 'apps/control/main.c', 'apps/control/printing.c', 'apps/control/provider.c','apps/control/dialup.c','apps/control/display.c','apps/control/multimedia.c','sdk/pe/pe.c',
               'apps/libprint/print.c', 'apps/libprint/render.c', 'apps/libprint/dialog.c',
               'apps/desktop/client.c','apps/desktop/compositor.c','apps/desktop/input.c',
               'apps/desktop/protocol.c','apps/desktop/settings.c','apps/desktop/shell.c','apps/desktop/desktop.c','sdk/libciuki/net_status.c','sdk/libciuki/posix.c'):
    target = OUT / (source.replace('/', '_')+'.o')
    subprocess.run([*flags, '-c', str(ROOT / source), '-o', str(target)], check=True,
                   env={**os.environ, 'TMPDIR': str(OUT)})
# Kernel units use their canonical freestanding flags; no link/image build.
import runpy
kernel=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))
for source in ('core/pager.c','core/system_settings.c','core/power.c','core/power_quiesce.c','core/power_source.c','drivers/media_dev.c','drivers/fbdev.c','drivers/video/registry.c','fs/pagefile.c','fs/vfs.c','fs/mount.c'):
    path=ROOT/'src/kernel'/source
    subprocess.run(['clang',*kernel['CFLAGS'],'-I',str(ROOT/'src/kernel/include'),'-c',str(path),'-o',str(OUT/('kernel_'+source.replace('/','_')+'.o'))],check=True)
acpi=runpy.run_path(str(ROOT/'src/kernel/acpi/build.py'))
for source in ('events.c','platform.c'):
    subprocess.run(['clang',*kernel['CFLAGS'],*acpi['flags'](ROOT/'build/host/acpi'),'-c',str(ROOT/'src/kernel/acpi'/source),'-o',str(OUT/('kernel_acpi_'+source+'.o'))],check=True)
# Compile changed browser front-end units against prepared upstream headers.
# fx-redsc: the shared host folder through the recipe, holding its lock for the
# whole run (sdk/netsurf/build.py, fx-redsb), so a parallel rebuild cannot
# delete it while these units compile against its headers.
recipe=runpy.run_path(str(ROOT/'sdk/netsurf/build.py'))
recipe['build'](host=True)
base=ROOT/'build/external/netsurf-host'
ns=base/'source/netsurf'
overlay=OUT/'browser-headers'
headers=overlay/'frontends/framebuffer/ciuki';headers.mkdir(parents=True,exist_ok=True)
port_link=overlay/'ciuki_port'
if not port_link.exists():port_link.symlink_to(ROOT/'sdk/netsurf/port',target_is_directory=True)
for header in (ROOT/'sdk/netsurf/port').glob('*.h'):
    target=headers/header.name
    if not target.exists():target.symlink_to(header)

form_tree=OUT/'form-source/netsurf/content/handlers/html';form_tree.mkdir(parents=True,exist_ok=True)
(form_tree/'form.c').write_bytes((ROOT/'build/external/netsurf-all-3.11/netsurf/content/handlers/html/form.c').read_bytes())
subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',str(ROOT/'sdk/netsurf/patches/0026-fx-bc-form-policy.patch')],cwd=OUT/'form-source',check=True)
for name in ('chrome','fetch_ciuki','form','surface','nsfb_surface','tls'):
    source=form_tree/'form.c' if name=='form' else ROOT/'sdk/netsurf/port'/f'{name}.c'
    if name=='nsfb_surface':
        # The production recipe copies this glue into libnsfb's source tree;
        # its "surface.h" is libnsfb's internal header, not the port header.
        source=OUT/'nsfb_glue.c';source.write_bytes((ROOT/'sdk/netsurf/port/nsfb_surface.c').read_bytes())
    nsflags=['-D__ciuki__','-DCIUKI_NETSURF','-Dnsframebuffer','-I'+str(overlay),'-I'+str(overlay/'frontends'),
        '-I'+str(ROOT),'-I'+str(base/'prefix/include'),'-I'+str(ns),'-I'+str(ns/'include'),
        '-I'+str(ns/'frontends'),'-I'+str(ns/'content/handlers'),'-I'+str(ns/'frontends/framebuffer/ciuki'),
        '-I'+str(base/'source/libnsfb/src'),
        '-I'+str(base/'source/libnsfb/include')]
    if name=='nsfb_surface':nsflags=['-I'+str(base/'source/libnsfb/src'),'-I'+str(base/'source/libnsfb/include'),*nsflags]
    subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST',
        '-include',str(ROOT/'tests/host/desktop/replay_base.h'),*(['-include',str(ROOT/'sdk/netsurf/port/host_network.h')] if name!='nsfb_surface' else []),
        '-I'+str(ROOT/'src/kernel/include'),'-I'+str(base/'native-headers'),*nsflags,
        '-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-c',str(source),'-o',str(OUT/f'host_browser_{name}.o')],check=True)
    subprocess.run([*flags,*nsflags,'-Wno-unused-parameter','-c',str(source),'-o',str(OUT/f'i686_browser_{name}.o')],check=True)
subprocess.run(['clang','--target=i686-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-O2','-Wall','-Wextra','-Werror','-I'+str(ROOT/'sdk/win32/include'),'-c',str(ROOT/'sdk/win32/audio/drivers.c'),'-o',str(OUT/'winmm-drivers.obj')],check=True)
print('PASS WinMM installable-driver production PE i686 compile')
# Each group is a separate final binary; host/target counterparts are never
# linked together. Audit strong exported definitions in the actual objects.
for group,pattern in (("panel/Print","apps_*.o"),("kernel","kernel_*.o"),("browser","i686_browser_*.o")):
    owners={}
    objects=sorted(OUT.glob(pattern))
    if group=="panel/Print":objects=[o for o in objects if o.name!="apps_desktop_desktop.c.o"]
    if group=="panel/Print":objects+=sorted(OUT.glob("sdk_*.o"))
    if group=='panel/Print':objects+=sorted(OUT.glob('third_party_*.o'))
    for obj in objects:
        output=subprocess.check_output(["nm","-g","--defined-only",str(obj)],text=True)
        for row in output.splitlines():
            fields=row.split()
            if len(fields)!=3 or fields[1] not in "ABCDGRST":continue
            symbol=fields[2]
            if symbol in owners:raise RuntimeError(f"duplicate {group} symbol {symbol}: {owners[symbol]}, {obj}")
            owners[symbol]=obj
    print(f"PASS nm {group}: {len(objects)} objects, {len(owners)} strong external definitions, no duplicates")
print('PASS cp completion: application/SDK/desktop, kernel and browser i686 compile; browser host compile and nm audits')
