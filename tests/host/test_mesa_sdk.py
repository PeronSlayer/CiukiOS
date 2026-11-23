#!/usr/bin/env python3
"""Sequential SDK static-link, stack-frame and external-symbol checks.

Compile/link only: never execute an i686 target or build a kernel/image.
"""
from pathlib import Path
import argparse
import importlib.util
import json
import os
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[2]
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
    source.write_text('#include "ciuki_mesa.h"\nint main(void) { struct cm_display d={0}; struct cm_context *c=cm_create(&d,0); if(c) cm_destroy(c); return cm_get_proc("glBegin")==0; }\n')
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
    # fx-q3cpu round 6 (item 7): this native configuration is upstream's POSIX one
    # (main/config.h MAX_WIDTH 16384, as Linux with its 8 MiB thread stacks).
    # The SDK ships no Mesa archive (native GL is libgl.a, the scalar engine) and
    # no SDK build script links sdk/mesa. Mesa's swrast runs in Win32 threads,
    # through opengl32.dll, whose PE build takes upstream's Windows limits
    # (tests/host/test_mesa_pe_stack.py; docs/validation/fx-q3cpu.md 12.6).
    # fx-anim3d (2026-11) added one native user, the desktop's window
    # animations; fx-redsd made it a documented exception whose safety
    # conditions are checked here (desktop_exception below,
    # docs/validation/fx-redsd.md item 2).
    shipped=[p.name for p in (sdk/'sysroot/lib').glob('*mesa*')]
    assert not shipped,'the SDK ships a native Mesa archive: '+str(shipped)
    users=[]
    for tree in ('apps','sdk/libgl','sdk/win32','scripts'):
        for path in (ROOT/tree).rglob('*'):
            if path.suffix in ('.c','.h','.sh','.py','.mk','.json') and path.is_file() and 'win32/opengl32.py' not in str(path):
                text=path.read_text(errors='ignore')
                if 'ciuki_mesa.h' in text or 'libmesa-' in text or "sdk/mesa/build.py" in text:
                    users.append(str(path.relative_to(ROOT)))
    users=[u for u in users if not u.startswith(('sdk/win32/opengl32/','tests/'))]
    unexpected=[u for u in users if u not in NATIVE_MESA_EXCEPTIONS]
    assert not unexpected,'native code links Mesa: '+str(unexpected)
    for user in users: NATIVE_MESA_EXCEPTIONS[user](out)
    print('Mesa SDK configuration: no SDK archive; native links only through the documented exceptions '+str(users)+' (otherwise swrast reachable only from Win32 threads via opengl32.dll) PASS')


# fx-redsd item 2: the desktop's window animations (fx-anim3d) link the native
# Mesa savage driver through sdk/mesa/compositor.c. The native configuration
# keeps upstream's POSIX MAX_WIDTH (16384), so swrast's pixel paths have frames
# of 64-320 KiB (stack-summary.json), and the desktop's UI thread is a native
# main thread: CIUKI_MAIN_STACK_BASE..LIMIT, 1 MiB, no growth (the 3 MiB below
# it is a PROT_NONE guard; src/kernel/proc/thread.c allocate_stack). The link
# is safe while these conditions hold; each is checked:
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
# 4. the worst software-fallback chain these calls can reach (a savage
#    fallback rasterises in swrast: one triangle function, the span writer and
#    the colour conversion it may call, Mesa's error formatter, plus 64 KiB
#    for frames under 4 KiB) fits in half of the 1 MiB main-thread stack,
#    measured from the compiler's -fstack-usage records of this very build
#    (the desktop links the same sdk/mesa/build.py output, built with --sdk).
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
    ap.add_argument('--sdk',type=Path,default=ROOT/'build/tools/ciuki-sdk')
    check(ap.parse_args().sdk)
