#!/usr/bin/env python3
"""Sequential SDK static-link, stack-frame and external-symbol checks.

Compile/link only: never execute an i686 target or build a kernel/image.
The stack budget (round 6) runs one host replay of the desktop's animation
stream through instrumented host Mesa (tests/host/stack_budget.py).
"""
from pathlib import Path
import argparse
import importlib.util
import json
import os
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[2]
# fx-d3dsav round 5: native programs allowed to link sdk/mesa, with the reason.
# PE builders mention the shared core but produce no native executable.
# voodoo.py lists sdk/mesa/build.py as a dependency of its separate Mesa 6
# PE module; its build passes the literal 'pe' target (fx-voodoo12).
PE_BUILDERS={'scripts/win32/opengl32.py', 'scripts/win32/voodoo.py'}
NATIVE_USERS={
    'apps/desktop/build_desktop.py': 'fx-anim3d: the window animations draw through the complete Mesa 7.11.2 '
        'savage driver over the DRM node (anim3d_mesa.c registers the Savage family alone)',
}
# fx-d3dsav round 6 (lead decision 2026-11-23 03:25 item 2): the bound is the
# measured worst-case chain of the desktop's Mesa paths against the desktop's
# main-thread stack (1 MiB, abi.h CIUKI_MAIN_STACK_BASE..LIMIT; the desktop
# calls Mesa from no other thread) with a recorded free margin
# (tests/host/stack_budget.py; design record direct3d-savage-qualification.md
# section 9.2). It replaces round 5's half-stack rule on swrast's frames.
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
import stack_budget
def definitions(path):
    seen={}
    for row in subprocess.check_output(['nm','-A','-g','--defined-only',str(path)],text=True).splitlines():
        parts=row.rsplit(None,2)
        if len(parts)!=3 or parts[1] not in ('T','D','B','R','S','C'):continue
        if parts[2] in seen:raise RuntimeError('duplicate strong external '+parts[2]+' in '+str(path))
        seen[parts[2]]=row
    return seen
def check(sdk):
    sdk=Path(sdk).resolve()
    spec=importlib.util.spec_from_file_location('mesa_build',ROOT/'sdk/mesa/build.py')
    mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
    out=ROOT/'build/codex/mesa-sdk';out.mkdir(parents=True,exist_ok=True)
    lib=mesa.build(out,sdk=sdk)
    source=out/'link.c';image=out/'link.elf'
    source.write_text('#include "ciuki_mesa.h"\n#include "drivers/nouveau/admission.h"\nint main(void) { struct cm_display d={0}; struct cm_context *c=cm_create(&d,0); if(c) cm_destroy(c); if(cm_nouveau_admission_triangle(0,0,0)!=-22) return 1; return cm_get_proc("glBegin")==0; }\n')
    subprocess.run([str(sdk/'bin/ciuki-cc'),'-I',str(ROOT/'sdk/mesa'),str(source),str(lib),'-o',str(image)],check=True)
    assert not subprocess.check_output(['nm','-u',str(image)],text=True).strip(),'undefined symbols in final ELF'
    symbols=definitions(lib)
    for other in sorted((sdk/'sysroot/lib').glob('*.a')):
        # Existing SDK archives can contain their own selectable implementations;
        # compare every external definition with Mesa's namespace.
        for row in subprocess.check_output(['nm','-A','-g','--defined-only',str(other)],text=True).splitlines():
            parts=row.rsplit(None,2)
            if len(parts)==3 and parts[1] in ('T','D','B','R','S','C') and parts[2] in symbols:
                raise RuntimeError('Mesa duplicates '+parts[2]+' from '+str(other))
    frames=[]
    for usage in sorted(out.glob('*.su')):
        for row in usage.read_text().splitlines():
            fields=row.split('\t')
            if len(fields)==3:frames.append({'function':fields[0],'bytes':int(fields[1]),'kind':fields[2]})
    assert frames,'compiler stack-usage records missing'
    frames.sort(key=lambda x:x['bytes'],reverse=True)
    (out/'stack-summary.json').write_text(json.dumps({'largest_frames':frames[:12],'dynamic_frames':sum('dynamic' in x['kind'] for x in frames),'functions':len(frames)},indent=2)+'\n')
    print('Mesa SDK: final ELF32 link, zero undefined symbols, no duplicate strong externals against SDK archives PASS')
    print('Largest single target stack frame:',frames[0]['bytes'],'bytes;',sum('dynamic' in x['kind'] for x in frames),'dynamic-frame records; see stack-summary.json')
    # fx-q3cpu round 6 (item 7) asserted that no native program links this
    # configuration, because it was upstream's POSIX one (main/config.h
    # MAX_WIDTH 16384, for Linux's 8 MiB thread stacks). fx-anim3d made the
    # desktop link it (window animations through the Savage DRM), so a native
    # thread with a 1 MiB stack can now reach swrast. fx-d3dsav round 5 (lead
    # decision 2026-11-23 02:20 item 2): the native SDK configuration takes
    # Mesa's own Windows limits, as the PE build (compat/sdk_limits.h), and
    # the check is now (a) the SDK ships no Mesa archive, (b) the native
    # programs that link it are exactly the listed ones, each with its
    # reason, (c) those limits are in force and (d) the measured worst-case
    # chain of the desktop's Mesa paths leaves the recorded margin of the
    # desktop's 1 MiB main-thread stack free (round 6; stack_budget.py).
    # fx-redsd item 2 (integration line) made the desktop link a documented
    # exception whose structural safety conditions are checked here as well
    # (desktop_exception below, docs/validation/fx-redsd.md item 2).
    shipped=[p.name for p in (sdk/'sysroot/lib').glob('*mesa*')]
    assert not shipped,'the SDK ships a native Mesa archive: '+str(shipped)
    users=[]
    for tree in ('apps','sdk/libgl','sdk/win32','scripts'):
        for path in (ROOT/tree).rglob('*'):
            if path.suffix in ('.c','.h','.sh','.py','.mk','.json') and path.is_file() and str(path.relative_to(ROOT)) not in PE_BUILDERS:
                text=path.read_text(errors='ignore')
                if 'ciuki_mesa.h' in text or 'libmesa-' in text or "sdk/mesa/build.py" in text:
                    users.append(str(path.relative_to(ROOT)))
    users=sorted(u for u in users if not u.startswith(('sdk/win32/opengl32/','tests/')))
    assert users==sorted(NATIVE_USERS),'native programs linking Mesa: '+str(users)+' (allowed: '+str(sorted(NATIVE_USERS))+')'
    assert sorted(NATIVE_MESA_EXCEPTIONS)==sorted(NATIVE_USERS),'every native Mesa user needs its exception check'
    for user in users: NATIVE_MESA_EXCEPTIONS[user](out)
    cc,flags,env=mesa.compile_flags(sdk=sdk)
    probe=out/'limits.c'
    probe.write_text('#include "main/mtypes.h"\n'
                     '#include "main/config.h"\n'
                     '_Static_assert(MAX_WIDTH == 4096 && MAX_HEIGHT == 4096, "MAX_WIDTH");\n'
                     '_Static_assert(MAX_TEXTURE_LEVELS == 13 && MAX_3D_TEXTURE_LEVELS == 9 && '
                     'MAX_CUBE_TEXTURE_LEVELS == 13 && MAX_TEXTURE_RECT_SIZE == 4096, "texture limits");\n'
                     '#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__)\n'
                     '#error "the legacy Windows ICD/WGL paths must stay out"\n'
                     '#endif\n'
                     'int limits_probe;\n')
    subprocess.run([cc,*flags,'-std=gnu99','-c',str(probe),'-o',str(out/'limits.o')],check=True,env=env)
    swrast=[f for f in frames if f['bytes']>4096 and '_swrast_' in Path(f['function'].split(':')[0]).as_posix().replace('/','_')]
    assert swrast,'swrast frames missing from the stack-usage records'
    print('Mesa SDK configuration: no SDK archive; native users',users,"with their reasons; main/config.h's Windows limits "
          f'(MAX_WIDTH 4096, 13/9/13 levels); swrast frames over 4 KiB: {len(swrast)} together '
          f'{sum(f["bytes"] for f in swrast)} bytes, largest {swrast[0]["bytes"]} bytes PASS')
    b=stack_budget.budget(sdk,out,ROOT/'build/host/mesa-stack')
    (out/'stack-budget.json').write_text(json.dumps(b,indent=1)+'\n')
    m=b['mesa']
    assert not b['dynamic_frames'],b['dynamic_frames']
    assert not b['libc']['not_in_archives'],b['libc']['not_in_archives']
    assert b['total']<=b['stack']-b['margin_required'],(b['total'],b['stack'],b['margin_required'])
    print(f"Desktop Mesa stack budget (i686 frames + return addresses): desktop main->anim3d {b['desktop']['bytes']}, "
          f"backend {b['backend']['bytes']}, Mesa {m['bytes']} (executed {m['executed']['bytes']}, with every direct call "
          f"{m['closure']['bytes']}, software fallback {m['fallback']['bytes']} after the executed chain), libc {b['libc']['bytes']}: "
          f"worst case {b['total']} of {b['stack']} bytes, {b['free']} free (>= {b['margin_required']} required), all frames static PASS")


# fx-redsd item 2: the desktop's window animations (fx-anim3d) link the native
# Mesa savage driver through sdk/mesa/compositor.c, and the desktop's UI thread
# is a native main thread: CIUKI_MAIN_STACK_BASE..LIMIT, 1 MiB, no growth (the
# 3 MiB below it is a PROT_NONE guard; src/kernel/proc/thread.c
# allocate_stack). Since fx-d3dsav round 5 the native configuration takes
# Mesa's Windows limits (MAX_WIDTH 4096, checked by the probe above), so
# swrast's pixel-path frames, sized by MAX_WIDTH, are smaller than the POSIX
# ones fx-redsd measured.
# The link is safe while these conditions hold; each is checked:
# 1. only the `desktop` target links the archive (build_desktop.py);
# 2. only anim3d_mesa.c includes sdk/mesa headers, and only compositor.h and
#    driver.h: no desktop code calls GL; desk_gpu_mesa is used by anim3d.c,
#    which starts no thread (Mesa runs on the UI thread alone);
# 3. compositor.c calls only the GL entry points in COMPOSITOR_GL (textured
#    quads, sub-image uploads, a scissored colour clear, state) and enables
#    only GL_TEXTURE_2D, GL_BLEND and GL_SCISSOR_TEST: never glCopyPixels,
#    glDrawPixels, glReadPixels, glAccum, glBitmap, zoom, depth or stencil,
#    the only callers of swrast's large pixel-path frames (checked in the Mesa
#    source: _swrast_read_rgba_span, the zoomed span writers);
# 4. fx-redsd's coarse bound: the worst software-fallback chain these calls can
#    reach (a savage fallback rasterises in swrast: one triangle function, the
#    span writer and the colour conversion it may call, Mesa's error formatter,
#    plus 64 KiB for frames under 4 KiB) fits in half of the 1 MiB main-thread
#    stack, from the compiler's -fstack-usage records of this very build (the
#    desktop links the same sdk/mesa/build.py output, built with --sdk). The
#    measured bound is fx-d3dsav round 6's stack budget (stack_budget.py,
#    called by check() after this one), which must also hold.
COMPOSITOR_GL={'glBegin','glBindTexture','glBlendFunc','glClear','glClearColor','glColor4ub','glDeleteTextures',
               'glDepthMask','glDisable','glDrawBuffer','glEnable','glEnd','glFinish','glFlush','glGenTextures',
               'glGetError','glGetIntegerv','glLoadIdentity','glMatrixMode','glOrtho','glPixelStorei','glReadBuffer',
               'glScissor','glTexCoord2f','glTexEnvi','glTexImage2D','glTexParameteri','glTexSubImage2D','glVertex2f',
               'glViewport'}
COMPOSITOR_ENABLES={'GL_TEXTURE_2D','GL_BLEND','GL_SCISSOR_TEST'}
def abi_value(name):
    import re
    m=re.search(r'^#define '+name+r' (0x[0-9a-fA-F]+|\d+)',(ROOT/'src/kernel/include/ciuki/abi.h').read_text(),re.M)
    assert m,name+' missing from abi.h'
    return int(m[1],0)
def desktop_exception(out):
    import re
    build=(ROOT/'apps/desktop/build_desktop.py').read_text()
    assert build.count('mesa_lib')==2 and '[str(mesa_lib), "-lm"] if name == "desktop"' in build,\
        'build_desktop.py must link the Mesa archive into the desktop target alone'
    includes={}
    for path in (ROOT/'apps').rglob('*'):
        if path.suffix in ('.c','.h','.inc') and path.is_file():
            found=re.findall(r'#\s*include\s*"[^"]*sdk/mesa/([^"]+)"',path.read_text(errors='ignore'))
            if found: includes[str(path.relative_to(ROOT))]=sorted(found)
    assert includes=={'apps/desktop/anim3d_mesa.c':['compositor.h','driver.h']},'sdk/mesa headers outside anim3d_mesa.c: '+str(includes)
    users=sorted(str(p.relative_to(ROOT)) for p in (ROOT/'apps').rglob('*.c') if 'desk_gpu_mesa' in p.read_text(errors='ignore'))
    assert users==['apps/desktop/anim3d.c','apps/desktop/anim3d_mesa.c'],'desk_gpu_mesa users: '+str(users)
    for name in users:
        assert 'pthread_create' not in (ROOT/name).read_text(),name+' starts a thread: Mesa must stay on the UI thread'
    comp=(ROOT/'sdk/mesa/compositor.c').read_text()
    calls=set(re.findall(r'\b(gl[A-Z]\w*)\s*\(',comp))
    assert calls<=COMPOSITOR_GL,'compositor.c GL entry points outside the reviewed set: '+str(sorted(calls-COMPOSITOR_GL))
    enables=set(re.findall(r'glEnable\s*\(\s*(\w+)\s*\)',comp))
    assert enables<=COMPOSITOR_ENABLES,'compositor.c enables '+str(sorted(enables-COMPOSITOR_ENABLES))
    swrast=ROOT/'third_party/mesa-7.11.2/src/mesa/swrast'
    def callers(symbol):
        return sorted({p.name for p in swrast.glob('*.[ch]') if re.search(r'\b'+symbol+r'\s*\(',p.read_text(errors='ignore'))})
    assert set(callers('_swrast_read_rgba_span'))<={'s_span.c','s_span.h','s_readpix.c','s_accum.c','s_copypix.c'},callers('_swrast_read_rgba_span')
    for zoom in ('_swrast_write_zoomed_rgba_span','_swrast_write_zoomed_rgb_span','_swrast_write_zoomed_z_span','_swrast_write_zoomed_stencil_span'):
        assert set(callers(zoom))<={'s_zoom.c','s_zoom.h','s_drawpix.c','s_copypix.c'},(zoom,callers(zoom))
    frames={}
    for usage in out.glob('*.su'):
        for row in usage.read_text().splitlines():
            fields=row.split('\t')
            if len(fields)==3: frames[fields[0]]=int(fields[1])
    def largest(pattern):
        hits=[b for f,b in frames.items() if re.search(pattern,f)]
        assert hits,'no stack-usage record for '+pattern
        return max(hits)
    chain={'rasteriser':largest(r'swrast/s_(tritemp\.h|triangle\.c|aatritemp\.h|aatriangle\.c|linetemp\.h|aalinetemp\.h|lines\.c|points\.c)'),
           'span writer':largest(r':_swrast_write_rgba_span$'),'colour conversion':largest(r':_mesa_convert_colors$'),
           'error report':largest(r':_mesa_error$'),'frames under 4 KiB':64*1024}
    stack=abi_value('CIUKI_MAIN_STACK_LIMIT')-abi_value('CIUKI_MAIN_STACK_BASE')
    assert stack==abi_value('CIUKI_THREAD_STACK_DEFAULT'),'the native main stack is no longer the 1 MiB default'
    total=sum(chain.values())
    assert total<=stack//2,'desktop Mesa fallback chain '+str(chain)+' = '+str(total)+' bytes exceeds half of the '+str(stack)+'-byte UI thread stack'
    print('Mesa in the desktop (fx-anim3d, documented exception): desktop target only, compositor.h/driver.h only, UI thread only,',
          len(calls),'reviewed GL entry points, no pixel/accum/zoom/depth/stencil path; worst fallback chain',total,'of',stack,'stack bytes',chain,'PASS')
NATIVE_MESA_EXCEPTIONS={'apps/desktop/build_desktop.py':desktop_exception}


class MesaSdkTests(unittest.TestCase):
    """The same checks under unittest; the SDK of this checkout (make sdk) or $CIUKI_SDK."""
    def test_static_link_frames_and_externals(self):
        sdk=Path(os.environ.get('CIUKI_SDK',ROOT/'build/tools/ciuki-sdk'))
        if not (sdk/'manifest.json').is_file():
            raise unittest.SkipTest('SDK absent; make sdk is a mandatory prerequisite')
        check(sdk)


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--sdk',type=Path,default=Path(os.environ.get('CIUKI_SDK',ROOT/'build/tools/ciuki-sdk')))
    check(ap.parse_args().sdk)
