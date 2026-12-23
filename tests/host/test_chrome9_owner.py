#!/usr/bin/env python3
"""fx-chromeh6 part 3: the production kernel owner of the VX900 Chrome9 HD
(src/kernel/drivers/video/unichrome/chrome9_owner.c, UNICHROM.CKM's second
provider, PCI 1106:7122) binding the whole Chrome9 DRM module
(chrome9_port.o, rxrbln/via-chrome9 f27a5925 on the shared Linux DRM layer)
against the independent VX900 register model (tests/host/
chrome9_vx900_model.h), one scenario per process (chrome9_owner_test.c):
detection and refusals, claims and register windows, the module bound with
the owner's accessors (MMIO windows, VGA ports, CF8/CFC, CLFLUSH or WBINVD)
on the layer's platform with BAR2 through the platform ioremap, the
render3d service and adapter registration, lease revocation by registry and
scanout generation, a hung engine retained, the stop order and the firmware
hand-back state, a second activation, and UNICHROM.CKM's records and exit.

The owner object is also compiled with the kernel CFLAGS (frame limit) and
its undefined symbols are checked against the kernel's CKM_EXPORT table and
the module's own chrome9_port_* names.

Default ASan+UBSan with leak detection; --ubsan for UBSan only; --m32 for
the 32-bit (ILP32, i686-like) host build. At most two parallel compiles.
--module-stage instead runs scripts/build_kernel.py's module stage for
UNICHROM.CKM alone (the layer library, the staged Chrome9 module, the
family's combined objects and DDX port, the export table, link_module):
the module's imports resolved against the export table, sequentially.
Host evidence only: no QEMU, no VX900."""
from pathlib import Path
import importlib.util
import json
import os
import re
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OWNER = ROOT / 'src/kernel/drivers/video/unichrome/chrome9_owner.c'
SCENARIOS = ('bind', 'fe33', 'pool', 'nopool', 'ddxlog', 'dos', 'lease', 'fbgen', 'wbinvd', 'polled', 'hang', 'refusals', 'module',
             'noedid', 'refused',
             # fx-chromeh6 part 4: the Chrome9 Gallium client's lease, PRESENT and window present
             'client',
             # fx-chromeh6 part 6 (review r1 finding 6): a non-cursor probe error does not rebind
             'probeerr')


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


port = load('test_chrome9_port', ROOT / 'tests/host/test_chrome9_port.py')
# Part 3 obligation 4c: the owner presents through the modesetting DDX
# composition (msddx/ and the shared xddx server), built as that runner does.
ddx = load('test_chrome9_ddx', ROOT / 'tests/host/test_chrome9_ddx.py')


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def kernel_exports():
    """The names the kernel marks CKM_EXPORT in its headers (<ciuki/
    ckm_export.h>: the attribute precedes the declaration; scripts/
    kmod_exports.py builds the module export table from the same markers
    through the clang AST): each marked declaration up to its ';' or body,
    the declared name being the identifier before its parameter list, array
    bound, initializer or ';'; for CKM_EXPORT_AS(name) the exported name
    (the checked kfree/pmm_free replacements of <ciuki/kmod.h>)."""
    names = set()
    marker = re.compile(r'\bCKM_EXPORT(?:_RETAINS\([^)]*\)|_AS\(\s*(\w+)\s*\))?(?!\w)')
    for path in (ROOT / 'src/kernel').rglob('*.h'):
        if 'third_party' in path.parts or path.name == 'ckm_export.h':
            continue
        text = path.read_text(errors='replace')
        if 'CKM_EXPORT' not in text:
            continue
        text = re.sub(r'/\*.*?\*/|//[^\n]*', ' ', text, flags=re.S)
        for m in marker.finditer(text):
            if m.group(1):          # CKM_EXPORT_AS(name): the module imports the export's name
                names.add(m.group(1))
                continue
            decl = re.split(r'[;{]', text[m.end():], maxsplit=1)[0]
            decl = re.sub(r'__attribute__\s*\(\((?:[^()]|\([^()]*\))*\)\)', ' ', decl)
            head = re.match(r'([^(=\[]*)', decl).group(1)
            found = re.findall(r'\b([A-Za-z_]\w*)\s*$', head)
            if found:
                names.add(found[0])
    return names


def kernel_object():
    """chrome9_owner.c with the kernel CFLAGS; its imports are kernel
    exports, the module's chrome9_port_* or the kernel's stack protector."""
    bk = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
    out = ROOT / 'build/host/chrome9-owner-i686'
    out.mkdir(parents=True, exist_ok=True)
    obj = out / 'chrome9_owner.o'
    run(['clang', *bk['CFLAGS'], '-I', ROOT / 'src/kernel/include', '-c', OWNER, '-o', obj])
    undefined = subprocess.run(['nm', '-u', str(obj)], capture_output=True, text=True, check=True).stdout.split()
    undefined = sorted({n for n in undefined if n not in ('U', 'w')})
    exports = kernel_exports()
    # chrome9_port_* (the module) and chrome9_ddx_* (msddx/, the DDX port
    # object) are UNICHROM.CKM's own; the kernel libc (64-bit division).
    # fx-chromeh6 part 4: the shared layer library's seam (linuxdrm.h, the
    # library exports of scripts/kmod_exports.py, fx-kmod K2) the owner's
    # PRESENT copy calls: linuxdrm_ioctl, linuxdrm_bo_vmap_object/vunmap.
    seam = (ROOT / 'src/kernel/drivers/video/linuxdrm/linuxdrm.h').read_text()
    library = {n for n in undefined if n.startswith('linuxdrm_') and not n.startswith('linuxdrm__')
               and re.search(r'\b' + n + r'\s*\(', seam)}
    missing = [n for n in undefined if n not in exports and not n.startswith(('chrome9_port_', 'chrome9_ddx_'))
               and n not in bk['KERNEL_LIBC'] and n not in library]
    assert not missing, f'chrome9_owner.o imports outside the export table: {missing}'
    dis = subprocess.run(['llvm-objdump', '-d', str(obj)], capture_output=True, text=True, check=True).stdout
    owners = re.findall(r'^[0-9a-f]+ <(\w+)>:\n((?:(?!^[0-9a-f]+ <).*\n)*)', dis, re.M)
    for name, body in owners:
        if re.search(r'%xmm\d|\t(?:fld|fst|fstp|fadd|fmul|fdiv|sfence|lfence|mfence)\w*\s', body):
            raise SystemExit(f'FPU/SIMD in {name}')
        if '\tclflush' in body and name != 'chrome9_clflush_range':
            raise SystemExit(f'CLFLUSH outside chrome9_clflush_range: {name}')
    assert any(name == 'chrome9_clflush_range' and '\tclflush' in body for name, body in owners)
    used = [n for n in undefined if n in exports]
    assert library == {'linuxdrm_ioctl', 'linuxdrm_bo_vmap_object', 'linuxdrm_bo_vunmap'}, sorted(library)
    print(f'i686 owner object: kernel CFLAGS (frame limit), {len(used)} imports all in the CKM_EXPORT table, '
          f'{len(library)} of the layer library seam ({", ".join(sorted(library))}), '
          f'{sum(n.startswith("chrome9_port_") for n in undefined)} chrome9_port_* from the module, '
          f'{sum(n.startswith("chrome9_ddx_") for n in undefined)} chrome9_ddx_* from the DDX port, CLFLUSH only in '
          'chrome9_clflush_range, no FPU/SIMD PASS', flush=True)


class _Commands:
    """build_kernel.run echoes each command ('+ ...'): dropped, the stage's
    own '[build-kernel]' lines kept, so the kept output stays bounded."""
    def __init__(self, sink):
        self.sink, self.part, self.dropped = sink, '', 0

    def write(self, text):
        self.part += text
        *lines, self.part = self.part.split('\n')
        for line in lines:
            if line.startswith('+ '):
                self.dropped += 1
            else:
                self.sink.write(line[:2000] + '\n')
        return len(text)

    def flush(self):
        self.sink.flush()


def module_stage():
    """KM14 steps 2-5 for UNICHROM.CKM alone, through scripts/build_kernel.py
    itself (build_modules with modules=[its MODULES entry]): the shared layer
    library, the family's combined objects (via_drm, via_ddx) and the staged
    Chrome9 module (stage_chrome9) as its prebuilt objects, the OpenChrome DDX
    port against the one X server, the export table generated from the marked
    kernel headers plus the libraries' names the module imports, then the
    descriptor, kmod_build.link_module (unexported imports, sections, FPU
    audit) and the manifest. Sequential compiles (one clang at a time), output
    in build/host/chrome9-owner-kmod."""
    import contextlib
    bk = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
    out = ROOT / 'build/host/chrome9-owner-kmod'
    obj = out / 'obj'
    obj.mkdir(parents=True, exist_ok=True)
    spec = next(m for m in bk['MODULES'] if m['name'] == 'UNICHROM.CKM')
    assert bk['CHROME9_LINK'] and 'chrome9' in spec['prebuilt'], spec['prebuilt']
    assert 'drivers/video/unichrome/chrome9_owner.c' in spec['sources']
    sink = _Commands(sys.stdout)
    with contextlib.redirect_stdout(sink):
        lib, symbols = bk['build_linuxdrm_library'](obj)
        prebuilt = {'chrome9': bk['stage_chrome9'](obj / 'chrome9', (lib, symbols))['module']}
        for key, rel in (('via_drm', 'drivers/video/unichrome/via_drm/build.py'),
                         ('via_ddx', 'drivers/video/unichrome/via_drm/ddx_build.py')):
            # build_family_objects' combined(): the recipe's units with the
            # kernel flags, combined by the recipe
            recipe = runpy.run_path(str(ROOT / 'src/kernel' / rel))
            objects = []
            for c in recipe['sources']():
                o = obj / (key + '_' + c.stem + '.o')
                bk['run'](['clang', *bk['CFLAGS'], *recipe['flags'](), *recipe['includes'](), '-c', str(c), '-o', str(o)])
                objects.append(o)
            prebuilt[key] = recipe['combine'](bk['run'], objects, obj / (key + '.o'))
        ident = {'id': 'host-chrome9', 'hex': '00000000', 'version': '0.0.0', 'full': '0.0.0+host', 'epoch': 0,
                 'number': 0, 'dirty': 1}
        res = bk['build_modules'](out, obj, ident, modules=[spec], prebuilt=prebuilt, linuxdrm=(lib, symbols))
        providers, records = bk['check_display_stub_capacity'](res['manifest'])
    module = res['modules'][0]
    imports = set(module.imports)
    assert not any(n.startswith('chrome9_port_') for n in imports), 'chrome9_port_* left unresolved'
    for n in ('chrome9_driver', 'chrome9_owner_module_release', 'chrome9_port_create'):
        assert n in module.globals_before, n
    for n in ('linuxdrm_ciuki_register', 'linuxdrm_kernel_init', 'linuxdrm_kernel_owner_hooks', 'registry_claim',
              'registry_quiesce', 'vmm_replace_mmio', 'render3d_init', 'display_attempt_marker'):
        assert n in imports, n
    layer = sorted(n for n in imports if n.startswith('linuxdrm_'))
    print(f'module stage: UNICHROM.CKM linked by kmod_build.link_module with chrome9_owner.c and the staged Chrome9 '
          f'module ({len(imports)} imports, all in the generated export table, {len(layer)} of them layer names; '
          f'chrome9_port_* resolved inside the module); manifest {providers} display providers, {records} PCI '
          f'records; {sink.dropped} build commands PASS', flush=True)


def host_build(san, out, m32, harness=ROOT / 'tests/host/chrome9_owner_test.c', harness_flags=(), libraries=(),
               name='chrome9_owner_test'):
    """The owner's host binary. fx-chromeh6 part 4: tests/host/
    test_gallium_chrome9_e2e.py builds its harness (which includes
    chrome9_owner_test.c) with the same objects, plus the Gallium module."""
    module, lib, common = port.kernel_side(san, out, m32)
    composition = ddx.ddx_object(out, common)
    flags = [*common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-DCIUKI_CHROME9_HOST_TEST',
             '-I', port.PORT, '-I', ROOT / 'tests/host', '-I', port.UPSTREAM / 'linux/include/uapi/drm',
             '-I', ROOT / 'third_party/linux-drm-6.1.100/include/uapi/drm', '-I', ROOT / 'src/kernel/include']
    objects = []
    # the owner, the test (UNICHROM.CKM's module.c included), the real
    # adapter and DRM framework the owner registers with (as test_i915_owner)
    # and the kernel's kvsnprintf
    for source, extra in ((harness, list(harness_flags)),
                          (OWNER, ['-DCHROME9_OWNER_HOST_TEST']),
                          (ROOT / 'src/kernel/drivers/video/linuxdrm/adapter.c', ['-D__user=', '-I', ROOT]),
                          (ROOT / 'src/kernel/drivers/video/drm/drm.c', ['-D__user=', '-I', ROOT]),
                          # the kernel's formatter: the owner's X server log (ddx_log)
                          (ROOT / 'src/kernel/lib/fmt.c', [])):
        obj = out / (source.stem + '_owner.o')
        run(['clang', *flags, *extra, '-c', source, '-o', obj])
        objects.append(obj)
    binary = out / name
    link = [f for f in common if f not in ('-mllvm', '-asan-globals-live-support=0')]
    argv = ['clang', *link, *objects, composition, module, lib, *libraries, '-pthread', '-ldl', '-lm', '-o', binary]
    run(argv)
    # fx-chromeh6 part 6: the link command beside the binary, so
    # test_gallium_chrome9_e2e.py --controls relinks it against a control
    # copy of the Gallium module without compiling anything again.
    (out / (name + '.link.json')).write_text(json.dumps([str(a) for a in argv]) + '\n')
    return binary


def main():
    ubsan = '--ubsan' in sys.argv
    m32 = '--m32' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('chrome9-owner-' + ('m32-' if m32 else '') + ('ubsan' if ubsan else 'sanitize'))
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    if '--module-stage' in sys.argv:
        module_stage()
        return
    if not ubsan and not m32 and not only:
        kernel_object()
    binary = host_build(san, out, m32)
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    for scenario in SCENARIOS:
        if only and scenario not in only:
            continue
        result = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=600)
        sys.stdout.write(result.stdout[-20000:])
        if result.returncode:
            sys.stdout.write(result.stderr[-20000:])
            raise SystemExit(f'scenario {scenario}: exit {result.returncode}')
    print(f'PASS chrome9 owner ({san}{", 32-bit" if m32 else ""}): '
          f'{len(only) if only else len(SCENARIOS)} scenarios', flush=True)


if __name__ == '__main__':
    main()
