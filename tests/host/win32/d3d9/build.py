"""Compile the actual pinned Wine sources for native renderer conformance.

This does not execute PE32 or qualify its calling convention. The Windows
boundary is the fixture; Wine COM and WineD3D implementation code are retained.
"""
# SPDX-License-Identifier: MIT
import json
import re
import subprocess
import unittest
from pathlib import Path
from scripts.win32 import wine9_d3d as wine_d3d
from tests.host.win32.d3d9 import module_family

ROOT = wine_d3d.ROOT
HERE = Path(__file__).resolve().parent
OUT = ROOT / 'build/host/win32/d3d9/native'
SOURCE = wine_d3d.OUTPUT / 'source'


def ensure_source():
    """Use the production recipe when its disposable source/objects were
    pruned by cached_build. Native conformance needs its generated headers
    and shader parsers as well as the four graphics source directories."""
    required = [SOURCE / 'dlls' / module / 'Makefile.in' for module in wine_d3d.MODULES]
    required += [wine_d3d.OUTPUT / 'objects/include/config.h',
                 wine_d3d.OUTPUT / 'objects/libs/vkd3d/libs/vkd3d-shader/hlsl.tab.c']
    if all(path.is_file() for path in required):
        return
    if not wine_d3d.ARCHIVE.is_file():
        raise unittest.SkipTest('missing pinned Wine 9 archive: ' + str(wine_d3d.ARCHIVE) +
                                '; produce native inputs with python3 scripts/win32/wine9_d3d.py --keep')
    wine_d3d.build()
    # build() also dropped the cache record: output of the recorded recipe is current again.
    # A recipe under change has no record to compare with yet.
    if json.loads(wine_d3d.RECORD.read_text())['recipe_sha256'] == wine_d3d.recipe_key():
        wine_d3d.cached_build(keep=True)


def build_wine(sanitize=False):
    ensure_source()
    out = OUT.with_name('native-ubsan' if sanitize=='undefined' else 'native-sanitized') if sanitize else OUT
    out.mkdir(parents=True, exist_ok=True)
    flags = ['-std=c17', '-D_GNU_SOURCE', '-DWINE_NO_TRACE_MSGS', '-D__WINESRC__', '-D_WIN64', '-DWINE_UNIX_LIB',
        '-fshort-wchar', '-ffunction-sections', '-fdata-sections', '-O1', '-g',
        '-Wno-pragma-pack', '-Wno-attributes', '-Wno-macro-redefined', '-Wno-format',
        '-I' + str(wine_d3d.OUTPUT / 'objects/include'), '-I' + str(SOURCE / 'include'),
        '-I' + str(SOURCE / 'libs/vkd3d/include'),
        '-include', str(HERE / 'native_platform.h')]
    if sanitize:
        # COM vtables intentionally alias IUnknown and the concrete interface.
        # Native C cannot use function-type UBSan as a Windows COM ABI oracle.
        flags += ['-fsanitize=' + ('undefined' if sanitize=='undefined' else 'address,undefined'), '-fno-sanitize=function', '-fno-sanitize-recover=all']
    objects = []
    for module in ('wined3d', 'd3d8', 'd3d9', 'ddraw'):
        source = SOURCE / 'dlls' / module
        files = re.findall(r'^\s*(\w+\.c)(?:\s*\\)?$', (source / 'Makefile.in').read_text(), re.M)
        for name in files:
            obj = out / (module + '-' + name[:-2] + '.o')
            # fx-d3d89: wined3d_gl.h too (its extension enum indexes gl_info->supported[] in every wined3d unit)
            headers = ('wined3d_private.h', 'wined3d_gl.h') if module == 'wined3d' else (module + '_private.h',)
            if obj.exists() and obj.stat().st_mtime > max((source / name).stat().st_mtime,
                    *((source / h).stat().st_mtime for h in headers),
                    max((HERE / 'native_platform.h').stat().st_mtime, Path(__file__).stat().st_mtime, (SOURCE/'include/wine/rbtree.h').stat().st_mtime)):
                objects.append(obj)
                continue
            subprocess.run(['clang', *flags, '-I' + str(source),
                '-DDllMain=' + module + '_native_DllMain',
                '-include', str(HERE.parent / 'gl/aliases.h'),
                '-c', str(source / name), '-o', str(obj)], check=True)
            objects.append(obj)
    # Exact upstream shader compiler, including generated parser inputs.
    vkd = SOURCE / 'libs/vkd3d'
    vflags = [*flags, '-D_WIN32', '-DWINE_NO_NAMELESS_EXTENSION', '-DNONAMELESSUNION', '-DHAVE_SYNC_ADD_AND_FETCH=1', '-DHAVE_SYNC_BOOL_COMPARE_AND_SWAP=1', '-DHAVE_SYNC_VAL_COMPARE_AND_SWAP=1', '-DLIBVKD3D_SOURCE', '-DLIBVKD3D_SHADER_SOURCE', '-DLIBVKD3D_UTILS_SOURCE',
        '-I'+str(vkd / 'include/private'), '-I'+str(vkd / 'libs/vkd3d'),
        '-I'+str(vkd / 'libs/vkd3d-shader'),
        '-I'+str(wine_d3d.OUTPUT / 'objects/libs/vkd3d/libs/vkd3d-shader')]
    files = re.findall(r'^\s*(libs/[\w/-]+\.c)(?:\s*\\)?$', (vkd / 'Makefile.in').read_text(), re.M)
    sources = [vkd / n for n in files if '/vkd3d/' not in n]
    sources += sorted((wine_d3d.OUTPUT / 'objects/libs/vkd3d/libs/vkd3d-shader').glob('*.c'))
    for source in sources:
        obj = out / ('vkd3d-' + source.stem + '.o')
        if not obj.exists() or obj.stat().st_mtime < max(source.stat().st_mtime, max((HERE / 'native_platform.h').stat().st_mtime, Path(__file__).stat().st_mtime, (SOURCE/'include/wine/rbtree.h').stat().st_mtime)):
            subprocess.run(['clang', *vflags, '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    normalized = []
    for module in ('wined3d', 'd3d8', 'd3d9', 'ddraw'):
        group = [o for o in objects if o.name.startswith(module + '-')]
        symbols = subprocess.check_output(['llvm-nm', '--extern-only', '--defined-only', *map(str, group)], text=True)
        defs = sorted(set(re.findall(r'^[0-9a-f]+ [TDBR] (\w+)$', symbols, re.M)))
        guids = [n for n in defs if n.startswith(('IID_', 'CLSID_', 'GUID_', 'LIBID_', 'DIID_'))]
        mapping = out / (module + '-symbols.txt')
        mapping.write_text(''.join(n + ' ' + module + '_native_' + n + '\n'
            for n in defs if n not in guids and module != 'wined3d'))
        for obj in group:
            dest = obj.with_name(obj.stem + '-normalized.o')
            subprocess.run(['llvm-objcopy', '--redefine-syms=' + str(mapping),
                *['--weaken-symbol=' + n for n in guids], str(obj), str(dest)], check=True)
            normalized.append(dest)
    normalized += [o for o in objects if o.name.startswith('vkd3d-')]
    library = out / 'libwine-native.a'
    library.unlink(missing_ok=True)
    subprocess.run(['llvm-ar', 'rcs', str(library), *map(str, normalized)], check=True)
    return flags, library




# fx-d3dbeta round 2: the NV04-NV2x classic nouveau configurations (chipset, render node).
NOUVEAU={'nv04':(0x04,True),'nv11':(0x11,True),'nv25':(0x25,True),'nv11-norender':(0x11,False)}


def i915_kernel(sanitize):
    """fx-d3dbeta round 2: the 64-bit host build of the Linux v6.1.100 i915
    module and the shared linuxdrm layer (tests/host/test_i915_port.py
    kernel_side, two compile jobs unless I915_JOBS says otherwise), kept
    while no file of the port, the layer or their recipes is newer."""
    import importlib.util
    import os
    os.environ.setdefault('I915_JOBS', '2')
    spec = importlib.util.spec_from_file_location('i915_port_runner', ROOT/'tests/host/test_i915_port.py')
    port = importlib.util.module_from_spec(spec); spec.loader.exec_module(port)
    san = 'address,undefined' if sanitize is True else 'undefined'
    out = ROOT/'build/host'/('d3d-i915-port-sanitize' if sanitize is True else 'd3d-i915-port')
    module, layer = out/'i915_port.o', out/'linuxdrm.o'
    inputs = [f for d in (port.PORT, port.LAYER) for f in d.rglob('*') if f.is_file()] + [ROOT/'tests/host/test_i915_port.py']
    newest = max(f.stat().st_mtime for f in inputs)
    if not (module.is_file() and layer.is_file() and min(module.stat().st_mtime, layer.stat().st_mtime) >= newest):
        module, layer, _, _ = port.kernel_side(san, out)
    return [module, layer]


def gallium_test_module(sanitize=False):
    """fx-d3dbeta round 2: a test copy of the host Gallium module (sdk/gallium/build.py, plain tier) whose
    CONTROL_REF wire is gallium_wire_arena.c in place of drm_wire.o (the production wire on arena copies
    below 4 GiB); exported boundary as link_module's plus cm_test_wire_arena. The production module and
    drm_wire.c are unchanged. The module is the plain tier under every runner tier (a sanitized runner
    checks its own units; the Gallium sanitizer tier is ASan, which a UBSan-only runner cannot load)."""
    import importlib.util
    import shutil
    spec=importlib.util.spec_from_file_location('gallium_build',ROOT/'sdk/gallium/build.py')
    gallium=importlib.util.module_from_spec(spec);spec.loader.exec_module(gallium)
    del sanitize
    folder=ROOT/'build/host/gallium-core'
    gallium.build(folder,sanitize=False,jobs=2,module=False)
    out=OUT.parent/'gallium-test';out.mkdir(parents=True,exist_ok=True)
    obj,cmd=gallium.glue_command(folder,HERE/'gallium_wire_arena.c',False)
    wire=out/'gallium_wire_arena.o'
    cmd=[str(wire) if c==str(obj) else c for c in cmd]
    i=cmd.index('-MMD');del cmd[i:i+3]   # -MMD -MF <dep>
    subprocess.run(cmd,check=True)
    glue=out/'libciuki-gallium-glue.a'
    shutil.copy(folder/'lib/libciuki-gallium-glue.a',glue)
    assert 'drm_wire.o' in subprocess.check_output(['llvm-ar','t',str(glue)],text=True).split()
    subprocess.run(['llvm-ar','d',str(glue),'drm_wire.o'],check=True)
    subprocess.run(['llvm-ar','rcsD',str(glue),str(wire)],check=True)
    exports=out/'exports.map'
    exports.write_text('{\n  global:\n    cm_*;\n  local:\n    cm_drivers;\n    cm_device_staging;\n    *;\n};\n')
    module=out/'libciuki-gallium-d3d.so'
    subprocess.run(['clang++','-shared','-o',str(module),'-Wl,--version-script='+str(exports),'-Wl,--no-undefined',
        '-Wl,--gc-sections','-Wl,--whole-archive',str(glue),'-Wl,--no-whole-archive',
        '-Wl,--start-group',*map(str,gallium.archives(folder)[1:]),'-Wl,--end-group','-lm','-pthread','-ldl'],check=True)
    return module


def build_runner(sanitize=False, mga=False, driver=None, color=None):
    driver=driver or ("mga" if mga else "savage")
    if color and driver not in ('savage','vsa100'):
        raise ValueError('--color is modeled by the Savage and VSA-100 boundaries only')
    import importlib.util
    from scripts.win32 import gdi32
    out = OUT.with_name('native-ubsan' if sanitize=='undefined' else 'native-sanitized') if sanitize else OUT
    flags, library = build_wine(sanitize)
    objects=[]
    for version in (7,8,9):
        obj=out/f'scene{version}.o'
        subprocess.run(['clang',*flags,f'-DD3D_VERSION={version}',f'-Dscene=scene{version}',
            '-c',str(HERE/'scene.c'),'-o',str(obj)],check=True)
        objects.append(obj)
    # fx-d3dsav round 14: the upstream backport regressions (backport.c per version, backport_wined3d.c).
    for version in (7,8,9):
        obj=out/f'backport{version}.o'
        subprocess.run(['clang',*flags,f'-DD3D_VERSION={version}',f'-Dbackport=backport{version}',
            '-c',str(HERE/'backport.c'),'-o',str(obj)],check=True)
        objects.append(obj)
    # fx-gtatexconv: GTA III's first-run texture conversion on D3D8 (rwconv.c).
    obj=out/'rwconv8.o'
    subprocess.run(['clang',*flags,'-DD3D_VERSION=8','-c',str(HERE/'rwconv.c'),'-o',str(obj)],check=True)
    objects.append(obj)
    obj=out/'backport_wined3d.o'
    subprocess.run(['clang',*flags,'-I'+str(SOURCE/'dlls/wined3d'),'-c',str(HERE/'backport_wined3d.c'),'-o',str(obj)],check=True)
    objects.append(obj)
    # fx-d3dhl: the Half-Life-class DirectX 6 sequence (IDirectDraw4/IDirect3D3).
    for name in ('scene6','scene5','provider'): # 5: its software renderer on the same DirectDraw
        obj=out/(name+'.o')
        subprocess.run(['clang',*flags,'-c',str(HERE/(name+'.c')),'-o',str(obj)],check=True)
        objects.append(obj)
    for source in (HERE/'platform.c',SOURCE/'libs/dxguid/dxguid.c',SOURCE/'libs/uuid/uuid.c'):
        obj=out/(source.stem+'.o')
        subprocess.run(['clang',*flags,'-I'+str(SOURCE/'dlls/wined3d'),'-c',str(source),'-o',str(obj)],check=True)
        if source.stem in ('uuid','dxguid'):
            symbols=subprocess.check_output(['llvm-nm','--extern-only','--defined-only',str(obj)],text=True)
            names=re.findall(r'^[0-9a-f]+ [RDB] (\w+)$',symbols,re.M)
            subprocess.run(['llvm-objcopy',*['--weaken-symbol='+n for n in names],str(obj)],check=True)
        objects.append(obj)
    def load(name,path):
        spec=importlib.util.spec_from_file_location(name,ROOT/path);m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
    mesa=load('mesa_build','sdk/mesa/build.py');tiny=load('tinygl_build','sdk/libgl/build.py')
    lib=mesa.build(ROOT/'build/host'/('mesa-d3d-ubsan' if sanitize=='undefined' else 'mesa-savage-sanitize' if sanitize else 'mesa-savage'),sanitize=('undefined' if sanitize=='undefined' else 'address,undefined') if sanitize else None)
    small=tiny.host_tinygl(sanitize=bool(sanitize) and sanitize!='undefined')
    cflags=['-std=c17','-O1','-g','-D_GNU_SOURCE','-D__user=','-DW32_HOST_MODEL','-DCIUKI_MESA_HOST',
        '-Wall','-Wextra','-Werror','-Wno-unused-function','-I'+str(ROOT),'-I'+str(ROOT/'src/kernel/include'),
        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'sdk/libgl/vendor/include'),'-I'+str(ROOT/'sdk/mesa'),
        '-I'+str(ROOT/'tests/host'),'-I'+str(ROOT/'third_party/linux-savage-drm'),'-I'+str(ROOT/'third_party/libdrm-headers')]
    if sanitize:cflags+=['-fsanitize=' + ('undefined' if sanitize=='undefined' else 'address,undefined'),'-fno-sanitize=function','-fno-sanitize-recover=undefined']
    families={'savage':('s3savage',[]),'mga':('matrox',['-I'+str(ROOT/'third_party/linux-dri1-drm/mga')]),
        'i810':('i810',['-DCIUKI_MESA_VERIFIER_ONLY']), 'sis':('sis',[]),
        'unichrome':('unichrome',['-I'+str(ROOT/'third_party/linux-dri1-drm/via')]),'r128':('rage128',[])}
    module=[]
    link=[]
    if driver=='savage':
        link += ['-Wl,--wrap=wined3d_buffer_load','-Wl,--wrap=wined3d_device_context_set_samplers',
                 '-Wl,--wrap=_mesa_validate_all_lighting_tables','-Wl,--wrap=GetTickCount']
    if driver in module_family.FAMILIES:
        # fx-i740 round 7: a family whose GL is a module DLL (module_family.py):
        # its host module object, its boundary and its production kernel units;
        # the classic core stays linked as the one opengl32 always contains.
        obj,kernel=module_family.build(driver,out,sanitize,jobs=2)
        module=[obj]
        units=[module_family.boundary(driver),ROOT/'src/kernel/drivers/video/drm/drm.c',*kernel]
    elif driver=='mach64':
        # fx-d3d89: the drm.git mach64 DRI1 module port (its own recipe, flags and upstream
        # -fno-sanitize=shift, as tests/host/test_mesa_mach64_wgl.py builds it) under the Mach64
        # boundary; mesa_owner.c gives the owner's client layout (mach64_mesa_layout).
        import runpy
        port=runpy.run_path(str(ROOT/'src/kernel/drivers/video/mach64/mesa/build.py'))
        san=(['-fsanitize='+('undefined' if sanitize=='undefined' else 'address,undefined'),
              '-fno-sanitize=function','-fno-sanitize-recover=undefined'] if sanitize else [])
        for source in port['sources']():
            obj=out/('mach64_port_'+source.stem+'.o')
            upstream=[] if source.name=='port.c' else ['-fno-sanitize=shift']
            subprocess.run(['clang','-std=gnu11','-D_GNU_SOURCE','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
                *san,*upstream,*port['flags'](),*port['includes'](),'-c',str(source),'-o',str(obj)],check=True)
            module.append(obj)
        units=[HERE/'mesa_mach64_boundary.c',ROOT/'src/kernel/drivers/video/drm/drm.c',
            ROOT/'src/kernel/drivers/video/mach64/mesa_owner.c',ROOT/'src/kernel/drivers/video/drm/dri1_irq.c']
    elif driver in ('radeon','r200'):
        # fx-d3d89 round 2 (item 6): the Linux v4.4 radeon verifier port under the kernel's own
        # radeon2d/mesa_owner.c, as tests/host/test_mesa_radeon_wgl.py builds them; R100 (RV200)
        # or R200 (-DD3D_RADEON_R200) in one boundary.
        import runpy
        port=runpy.run_path(str(ROOT/'src/kernel/drivers/video/radeon2d/mesa/build.py'))
        san=(['-fsanitize='+('undefined' if sanitize=='undefined' else 'address,undefined'),
              '-fno-sanitize=function','-fno-sanitize-recover=undefined'] if sanitize else [])
        for source in port['sources']():
            obj=out/('radeon_port_'+source.stem+'.o')
            subprocess.run(['clang','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
                *san,'-fno-sanitize=shift',*port['flags'](),*port['includes'](),'-c',str(source),'-o',str(obj)],check=True)
            module.append(obj)
        cflags+=['-I'+str(ROOT/'third_party/linux-dri1-drm/radeon')]+(['-DD3D_RADEON_R200'] if driver=='r200' else [])
        units=[HERE/'mesa_radeon_boundary.c',ROOT/'src/kernel/drivers/video/drm/drm.c',
            ROOT/'src/kernel/drivers/video/radeon2d/mesa_owner.c',ROOT/'src/kernel/drivers/video/drm/dri1_irq.c']
    elif driver in ('tdfx','vsa100'):
        # fx-d3d89 round 2 (item 6): the Linux tdfx module (admission) under the kernel's own
        # tdfx/mesa_owner.c, verifier and transport, as tests/host/test_mesa_tdfx_wgl.py builds
        # them; Voodoo3 (16 bpp) or the VSA-100 (-DD3D_TDFX_NAPALM, 32 bpp), one chip per binary.
        import runpy
        linux=runpy.run_path(str(ROOT/'src/kernel/drivers/video/tdfx/linux/build.py'))
        san=(['-fsanitize='+('undefined' if sanitize=='undefined' else 'address,undefined'),
              '-fno-sanitize=function','-fno-sanitize-recover=undefined'] if sanitize else [])
        for source in linux['sources']():
            obj=out/('tdfx_linux_'+source.stem+'.o')
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',*san,*linux['flags'](),
                *linux['includes'](),'-c',str(source),'-o',str(obj)],check=True)
            module.append(obj)
        cflags+=['-DD3D_TDFX_NAPALM'] if driver=='vsa100' else []
        units=[HERE/'mesa_tdfx_boundary.c',ROOT/'src/kernel/drivers/video/drm/drm.c']
        units+=[ROOT/'src/kernel/drivers/video/tdfx'/n for n in ('mesa_drm.c','mesa_owner.c','mesa_transport.c')]
        # fx-d3d89 round 3 (item 3): the caps gdi32 ranks pixel formats from, answering the boundary's
        # CIUKI_R3D_QUERY; round 4: the system OpenGL's (tdfx3d_backend.c system_gl_caps, render3d_transport.c
        # render3d_filter_query), the native encoder's caps staying D16.
        units+=[ROOT/'src/kernel/drivers/video/tdfx/tdfx3d_backend.c']
        units+=[ROOT/'src/kernel/drivers/video'/n for n in ('render3d.c','render3d_scalar.c','render3d_transport.c')]
    elif driver in NOUVEAU:
        # fx-d3dbeta round 2: NV04-NV2x, the classic nouveau_vieux driver of the classic core over the
        # Linux v3.3 nouveau DRM stand-in (mesa_nouveau_mock.h) behind drm.c; the capability screen on a
        # render client under the Linux v6.1.100 render-node permission (fx-nvops's render minor), or,
        # for nv11-norender, this tree's nv2d driver table without one (no HAL).
        chipset,render=NOUVEAU[driver]
        cflags+=['-I'+str(ROOT/'third_party/libdrm-nouveau/include/drm'),f'-DD3D_NV_CHIPSET={chipset:#x}']
        if not render:cflags.append('-DD3D_NOUVEAU_NO_RENDER_NODE')
        units=[HERE/'mesa_nouveau_boundary.c',ROOT/'src/kernel/drivers/video/drm/drm.c']
    elif driver in ('i915gen2','i915e7221','i915g'):
        # fx-d3dbeta round 2: Intel gen2 (855GM), the classic Mesa 7.11.2 i915 driver's i830 context of the classic
        # core, through the i915 wire's 64-bit seam (--wrap: mesa_i915_boundary.c) into drm.c, the linuxdrm adapter,
        # the intel2d i915 platform and the Linux v6.1.100 i915 module on the gen2 model, as
        # tests/host/mesa_i915_wgl_kernel_test.c and tests/host/mesa_i915_kernel_test.c link them.
        module=i915_kernel(sanitize)
        cflags+=['-I'+str(ROOT/'third_party/libdrm-intel/include/drm'),'-Wno-unused-parameter']   # the model's hooks, as its own tests build it
        if not sanitize:cflags+=['-fsanitize=undefined','-fno-sanitize=function','-fno-sanitize-recover=undefined']
        link=['-Wl,--wrap=cm_i915_wire_control']
        # The E7221 (0x258a): the one gen3 chip the classic driver serves (its i915 context), on the gen3 model.
        if driver=='i915e7221':cflags.append('-DD3D_I915_GEN3=1')
        # fx-d3dbeta round 2: the 915G (0x2582), gen3 on the Gallium i915 module (ciukigl-i915.dll; gallium_test_module).
        if driver=='i915g':
            cflags+=['-DD3D_I915_GEN3=1','-DD3D_I915_GALLIUM=1',f'-DD3D_GALLIUM_MODULE="{gallium_test_module(sanitize)}"']
            link.append('-ldl')
        units=[HERE/'mesa_i915_boundary.c',ROOT/'src/kernel/drivers/video/drm/drm.c',
            ROOT/'src/kernel/drivers/video/linuxdrm/adapter.c',ROOT/'src/kernel/drivers/video/intel2d/i915_platform.c',
            ROOT/'src/kernel/drivers/video/intel2d/engine.c',ROOT/'tests/host/i915_admission_stubs.c',
            ROOT/'tests/host/display_driver_stubs.c',ROOT/'tests/host/i915_aperture_host.c']
    else:
        folder,extra=families[driver];cflags+=extra
        units=[HERE/('mesa_boundary.c' if driver=='savage' else 'mesa_'+driver+'_boundary.c'),
            ROOT/'src/kernel/drivers/video/drm/drm.c',ROOT/('src/kernel/drivers/video/'+folder+'/mesa_drm.c')]
        # fx-legacydrm round 6: Matrox's DRI1 interrupt core (as tests/host/test_mesa_mga_wgl.py links it)
        if driver=='mga':units.append(ROOT/'src/kernel/drivers/video/drm/dri1_irq.c')
    if color:cflags.append(f'-DD3D_COLOR_BITS={color}')
    units+=list((ROOT/'sdk/win32/opengl32').glob('*.c'))
    units+=[ROOT/'sdk/win32/gdi32'/n for n in gdi32.SOURCES if n not in ('compiler.c','compiler.S')]
    units+=[ROOT/'sdk/win32/services/bytes.c',ROOT/'tests/host/win32/gdi32/support.c',ROOT/'tests/host/win32/no_environment.c',ROOT/'sdk/libgl/software/renderer.c']
    from scripts.win32 import ddraw
    units += [ROOT/'sdk/win32/ddraw'/n for n in ddraw.SOURCES if n != 'native.c']
    units += [HERE/'public_bridge.c']
    # fx-d3d89 round 4: kernel32's critical sections are the core's (sdk/win32/ntdll/critical.c, renamed core_*).
    units += [HERE/'core_critical.c']
    binary=out/('d3d_mesa_'+driver+(str(color) if color else ''))
    # fx-d3dsav round 14: one calloc or malloc (platform.c) and one wglMakeCurrent (mesa_common.inc) may be made
    # to fail; WineD3D's streaming-buffer uploads are counted (backport_wined3d.c).
    subprocess.run(['clang',*cflags,*map(str,units),*map(str,objects),*map(str,module),str(library),str(lib),str(small),'-Wl,--gc-sections','-Wl,--wrap=calloc','-Wl,--wrap=malloc','-Wl,--wrap=wglMakeCurrent','-Wl,--wrap=wined3d_streaming_buffer_upload',*link,'-lm','-pthread','-o',str(binary)],check=True)
    return binary

if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    mode=parser.add_mutually_exclusive_group()
    mode.add_argument('--sanitize',action='store_true')
    mode.add_argument('--ubsan',action='store_true')
    family=parser.add_mutually_exclusive_group()
    family.add_argument('--mga',action='store_true',help='Alias for --driver mga')
    family.add_argument('--driver',choices=('savage','mga','sis','i810','unichrome','r128','mach64','radeon','r200','tdfx','vsa100',*NOUVEAU,'i915gen2','i915e7221','i915g',*module_family.FAMILIES),
        help='fx-i740 round 7: i740, riva128, sis315, s3v and trident are GL module families (module_family.py)')
    parser.add_argument('--version',type=int,choices=(5,6,7,8,9),action='append',help='Focused version; default runs 7, 8 and 9 (6: Half-Life-class DirectX 6 sequence)')
    parser.add_argument('--mode',help='Savage only: WxH display mode (default 320x240)')
    parser.add_argument('--color',type=int,choices=(16,32),help='Savage and VSA-100 only: colour depth (default 32)')
    parser.add_argument('--formats',action='store_true',help='Enumerate formats without drawing; not scene acceptance')
    parser.add_argument('--draw-only',action='store_true',help='D3D7 diagnostic: omit Flip, not presentation acceptance')
    parser.add_argument('--readback',action='store_true',help='D3D7 draw-only diagnostic: application render-target Lock')
    parser.add_argument('--texture',type=lambda x:int(x,0),help='D3DFORMAT input number/FourCC')
    parser.add_argument('--depth',type=lambda x:int(x,0),help='D3D8/9 depth D3DFORMAT number')
    parser.add_argument('--gl-refused',action='store_true',help='fx-d3dsav: the GL provider refuses WineD3D; the authored DirectDraw fallback')
    parser.add_argument('--windowed',action='store_true',help='fx-d3dsav round 2, Savage D3D8/9: windowed swapchain through the GPU window region; round 3: D3D7 windowed Blt; round 4: D3D7 target bound to the window drawable; round 6: every family, refused (then full screen) where the family renders no windows')
    parser.add_argument('--backport',action='store_true',help='fx-d3dsav round 14: focused regressions of the Wine upstream backports (backport.c)')
    parser.add_argument('--rwconv',action='store_true',help='fx-gtatexconv, D3D8: GTA III\'s first-run texture conversion (rwconv.c): its device, format questions and managed texture create/lock/read-back/release cycles between progress frames')
    parser.add_argument('--rwconv-draw',action='store_true',help='fx-gtatexconv: --rwconv with every converted texture also drawn once')
    parser.add_argument('--rwframe',action='store_true',help='fx-gtaperf D3D8 Savage texture transitions, indexed draws and local texture pressure at 640x480x16')
    parser.add_argument('--probe-cost',action='store_true',help='fx-d3dbeta (lead decision 2): one GL capability probe per process and display generation across Direct3DCreate8/9, DirectDrawCreateEx and the authored GetCaps')
    parser.add_argument('--ddraw-first',action='store_true',help='fx-d3dsav round 14, D3D7: a DirectDraw-first program\'s GetCaps CANRENDERWINDOWED (authored DirectDraw, then Wine\'s) per family and depth')
    parser.add_argument('--caps-mode-change',choices=('context','formats','none'),help='fx-gtad3d, Savage only (at --mode=1024x768): another program sets 640x480 while WineD3D creates its adapter (after the capability context is created, or before its pixel-format enumeration, the T23 trial\'s order); the Direct3D object must keep its HAL. Round 3, none: the same 1018x741 capability window with no mode change (GTA III alone, boot 187 pid 50); the adapter keeps its HAL and its one winediag ERR is the ORM_BACKBUFFER notice')
    parser.add_argument('--no-window-present',action='store_true',help='fx-d3dsav round 4, with --windowed: opengl32 refuses WineD3D\'s window-target probe (D3D7 keeps the upstream Blt route); round 5: a family without kernel window presents now refuses the window OPEN itself')
    args=parser.parse_args()
    if args.driver in NOUVEAU and not NOUVEAU[args.driver][1] and not args.gl_refused:
        parser.error(f'{args.driver}: no render minor, the probe screen is refused; run it with --gl-refused')
    if args.readback and (not args.draw_only or args.version!=[7]):
        parser.error('--readback requires --draw-only --version 7')
    if args.rwframe:
        if (args.driver not in (None,'savage') or args.mga or args.version not in (None,[8])
                or args.mode not in (None,'640x480') or args.color not in (None,16)
                or args.windowed or args.rwconv or args.rwconv_draw or args.gl_refused or args.formats
                or args.draw_only or args.texture is not None or args.depth is not None or args.backport
                or args.ddraw_first or args.probe_cost or args.caps_mode_change or args.no_window_present):
            parser.error('--rwframe requires the full-screen Savage D3D8 fixture at 640x480x16')
        args.version,args.mode,args.color=[8],'640x480',16
    binary=build_runner('undefined' if args.ubsan else args.sanitize,args.mga,args.driver,args.color)
    failed=False
    options=[]
    if args.formats:options.append('--formats')
    if args.draw_only:options.append('--draw-only')
    if args.readback:options.append('--readback')
    if args.texture is not None:options.append(f'--texture={args.texture}')
    if args.depth is not None:options.append(f'--depth={args.depth}')
    if args.mode:options.append('--mode='+args.mode)
    if args.gl_refused:options.append('--gl-refused')
    if args.windowed:options.append('--windowed')
    if args.backport:options.append('--backport')
    if args.rwframe:options.append('--rwframe')
    if args.rwconv or args.rwconv_draw:
        if args.version!=[8]:parser.error('--rwconv requires --version 8')
        options.append('--rwconv-draw' if args.rwconv_draw else '--rwconv')
    if args.ddraw_first:options.append('--ddraw-first')
    if args.probe_cost:options.append('--probe-cost')
    if args.caps_mode_change:
        if (args.driver or 'savage')!='savage' or args.mga or args.windowed or args.mode not in (None,'1024x768'):
            parser.error('--caps-mode-change models the Savage boundary at 1024x768, full screen')
        if not args.mode:options.append('--mode=1024x768')
        options.append('--caps-mode-change='+args.caps_mode_change)
    if args.no_window_present:
        if not args.windowed:parser.error('--no-window-present requires --windowed')
        options.append('--no-window-present')
    for version in args.version or (7,8,9):
        result=subprocess.run([str(binary),str(version),*options],timeout=120)
        label='probe cost' if args.probe_cost else 'formats' if args.formats else f'caps mode change ({args.caps_mode_change})' if args.caps_mode_change else 'upstream backport regressions' if args.backport else 'RenderWare texture conversion' if args.rwconv or args.rwconv_draw else 'DirectDraw-first caps' if args.ddraw_first else 'GL-refused fallback' if args.gl_refused else 'draw-only diagnostic' if args.draw_only and version==7 else 'acceptance'
        if args.rwframe:label='RenderWare indexed frame'
        print(f'D3D{version} {label}: '+('PASS' if result.returncode==0 else f'FAIL ({result.returncode})'),flush=True)
        failed |= result.returncode!=0
    raise SystemExit(1 if failed else 0)
