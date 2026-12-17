"""fx-updateux focused host qualification; no guest build or QEMU.
Default keeps ASan/UBSan and leak detection. --ubsan is a separately reported
supplement for sandboxes in which LeakSanitizer cannot inspect processes.
"""
from pathlib import Path
import argparse
import hashlib
import json
import os
import runpy
import subprocess
import types
import unittest

ROOT=Path(__file__).resolve().parents[2]
GROUPS=('storage','proc','abi','ui','target','notice','services','manifest','splash','open')

def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ubsan',action='store_true')
    # Without --group every group runs in turn (the host runner executes a module without
    # unittest cases as a plain script, without arguments).
    parser.add_argument('--group',choices=GROUPS)
    args=parser.parse_args(argv)
    for group in (args.group,) if args.group else GROUPS:
        qualify(types.SimpleNamespace(group=group,ubsan=args.ubsan))
    return 0

def qualify(args):
    out=ROOT/'build/codex/updateux';out.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ,TMPDIR=str(out))
    sanitize='undefined' if args.ubsan else 'address,undefined'
    def run(command):
        subprocess.run([str(c) for c in command],cwd=ROOT,env=env,check=True)
    def private_fat(*bits):
        # fx-redssys: tests/host/fs/fake.c opens the images read-write and writes in place; on
        # the shared build/host/fs set a parallel host_fs_tests.sh mount saw this module's
        # writes (ordered-write: fat_mount -117, hostfull8). A private set of the same images.
        run(['python3','-B','tests/host/fs/fixtures.py','--out',out/'fat'])
        return [out/'fat'/f'fat{n}.img' for n in bits]
    flags=['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',f'-fsanitize={sanitize}',
           '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
           '-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread','-I','src/kernel/include','-I','src/kernel/fs']
    if args.group=='target':
        target=runpy.run_path(str(ROOT/'scripts/build_kernel.py'))['CFLAGS']
        files=['fs/update.c','fs/update_manifest.c','fs/update_boot.c','fs/vfs.c','proc/posixpath.c',
               'proc/process.c','proc/syscalls_sysvc.c','proc/win32/loader.c','core/console.c']
        for name in files:
            extra=['-DCIUKI_SPLASH_BIN="/dev/null"'] if name=='core/console.c' else []
            run(['clang',*target,'-I','src/kernel/include',*extra,'-c','src/kernel/'+name,
                 '-o',out/(name.replace('/','_')+'.o')])
        for source in ('apps/update/update_main.c','apps/accessories/update_gui.c','apps/desktop/recovery.c'):
            # ciuki-update includes the machine trust store (trust_store.h, BearSSL), as its
            # build does through build_desktop.py's upload flags (fx-updatedist round 3).
            bearssl=['-I','third_party/bearssl/inc'] if source=='apps/update/update_main.c' else []
            run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-Wall','-Wextra','-Werror','-Wno-macro-redefined',
                 '-I','src/kernel/include','-I','apps/libdeskui','-I','apps/desktop','-I','apps/accessories',*bearssl,
                 '-idirafter','sdk/sysroot-overlay/include','-include','unistd.h','-fsyntax-only',source])
        print('PASS target: 9 production objects with canonical i686 flags/frame limits; 3 app entry points checked')
    elif args.group=='splash':
        splash=runpy.run_path(str(ROOT/'scripts/convert_splash.py'))['build'](out/'splash.rgb565')
        run([*flags,f'-DCIUKI_SPLASH_BIN="{splash}"',f'-DCIUKI_TEST_SANS_CFN="{ROOT}/assets/fonts/native/CIUKIOS.CFN"',
             'tests/host/splash_progress_test.c','-o',out/'splash'])
        frames=out/'splash-frames';frames.mkdir(exist_ok=True)
        run([out/'splash',frames])
        from PIL import Image
        for raw in frames.glob('*.raw'):
            Image.frombytes('RGB',(1024,768),raw.read_bytes(),'raw','BGRX').save(raw.with_suffix('.png'))
            raw.unlink()
    elif args.group=='open':
        run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror','-Wno-macro-redefined',
             f'-fsanitize={sanitize}','-fno-sanitize-recover=all','-DFS_HOST','-I','src/kernel/include','-I','apps/libdeskui',
             '-I','apps/desktop','-I','apps/accessories','-idirafter','sdk/sysroot-overlay/include',
             'tests/host/desktop/update_open_test.c','apps/sysrecovery/scanreport.c','-o',out/'open'])
        run([out/'open'])
    elif args.group=='manifest':
        recipe=runpy.run_path(str(ROOT/'src/kernel/lib/bearssl/build.py'))
        sources=['tests/host/update/update_test.c','src/kernel/fs/update_manifest.c','src/kernel/fs/update_delta.c',
                 'src/kernel/fs/update_sign.c','src/kernel/lib/sha256.c',*recipe['sources']()]
        run([*flags,*recipe['flags'](),*recipe['includes'](kernel=False),*sources,'-o',out/'manifest'])
        run([out/'manifest'])
    elif args.group=='services':
        model=runpy.run_path(str(ROOT/'tests/host/security/test_system_services.py'))
        sources=['tests/host/security/system_services_test.c','tests/host/proc/signal_legacy.c',
                 'tests/host/security/component_sfc_check.c','apps/sysrecovery/sfc.c','tests/host/security/update_stubs.c',
                 'tests/host/proc/media_legacy.c','tests/host/proc/desktop_legacy.c',
                 'src/kernel/fs/fs_port.c','src/kernel/fs/blkreq.c','src/kernel/fs/cache.c',
                 'src/kernel/fs/path.c','src/kernel/fs/fat.c','src/kernel/fs/vfs.c',
                 'src/kernel/fs/fs_ro.c','src/kernel/fs/iso9660.c','tests/host/fs/fake.c',
                 'src/kernel/probes/f2_probes_files.c','src/kernel/lib/sha256.c',
                 'src/kernel/net/ipx_config.c','src/kernel/ndis/package.c','src/kernel/lib/tzrule.c',*model['OWNER']]
        run([*flags,'-Wno-macro-redefined',*sources,'-o',out/'services'])
        run([out/'services',*private_fat(32,16)])
    elif args.group=='notice':
        run([*flags,'-I','apps/desktop','tests/host/desktop/notify_center_test.c','-o',out/'notice'])
        run([out/'notice'])
    elif args.group=='storage':
        sources=[f'src/kernel/fs/{n}.c' for n in ('fs_port','blkreq','cache','partition','path','fat','vfs','fs_ro','iso9660','ntfs_fs','ntfs_ro','mount','update','update_manifest','update_delta')]
        sources += ['src/kernel/core/bootlog.c','src/kernel/core/blackbox.c','src/kernel/drivers/blkpart.c',
                    'src/kernel/probes/fat_probes.c','src/kernel/lib/sha256.c','src/kernel/lib/fmt.c',
                    'tests/host/fs/fake.c','tests/host/fs/scan.c','tests/host/fs/test_update_apply.c']
        run([*flags,*sources,'-o',out/'storage'])
        run([out/'storage',*private_fat(32,12,16)])
    elif args.group=='proc':
        run([*flags,'tests/host/proc/proc_test.c','tests/host/proc/signal_legacy.c',
             'tests/host/proc/desktop_legacy.c','-o',out/'proc'])
        run([out/'proc'])
    elif args.group=='abi':
        run(['python3','scripts/test/abi_layout_dump.py','--output',out/'abi.json'])
        run([*flags,'-DW32_HOST_MODEL','-I','sdk/win32/include','tests/host/abi_layout_test.c',
             'sdk/win32/input/formats.c','-o',out/'abi'])
        run([out/'abi',out/'abi.json'])
    else:
        model=runpy.run_path(str(ROOT/'tests/host/desktop/test_accessories.py'))
        icons=runpy.run_path(str(ROOT/'tests/host/desktop/icon_assets.py'))
        sources=[*model['TESTS']['update'],*model['TOOLKIT'],'apps/accessories/acc.c','tests/host/desktop/update_test.c']
        run([*flags,*model['INCLUDES'],*icons['defines'](),*sources,'-lm','-o',out/'ui'])
        frames=out/'frames';frames.mkdir(exist_ok=True)
        l10n=runpy.run_path(str(ROOT/'scripts/l10n.py'))
        entries=[e for e in l10n['parse_po']((ROOT/'apps/accessories/po/it.po').read_text()) if not e.obsolete]
        catalog=out/'locale/it/LC_MESSAGES/accessories.mo';catalog.parent.mkdir(parents=True,exist_ok=True)
        catalog.write_bytes(l10n['mo_bytes'](entries[0].strs[0],entries[1:]))
        env['CIUKI_LOCALE_DIR']=str(out/'locale')
        run([out/'ui',frames])
        from PIL import Image
        hashes={raw.name:hashlib.sha256(raw.read_bytes()).hexdigest() for raw in frames.glob('*.xrgb')}
        (out/'frame-hashes.json').write_text(json.dumps(hashes,indent=2,sort_keys=True)+'\n')
        for name,digest in hashes.items():
            expected=model['RENDERS'].get(name,'PIN-FROM-FIRST-RUN')
            if expected!='PIN-FROM-FIRST-RUN':assert digest==expected,name
        for raw in frames.glob('*.xrgb'):
            width,height=map(int,raw.with_suffix('.size').read_text().split())
            Image.frombytes('RGB',(width,height),raw.read_bytes(),'raw','BGRX').save(raw.with_suffix('.png'))
            raw.unlink();raw.with_suffix('.size').unlink()


class UpdateUxGroups(unittest.TestCase):
    """The same groups under unittest (python3 -m unittest tests.host.test_updateux, or discover)."""


for _group in GROUPS:
    setattr(UpdateUxGroups,'test_'+_group,lambda self,group=_group: qualify(types.SimpleNamespace(group=group,ubsan=False)))

if __name__=='__main__':
    raise SystemExit(main())
