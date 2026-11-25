#!/usr/bin/env python3
"""fx-svga: the Linux stable v6.1.100 vmwgfx port (src/kernel/drivers/
video/vmwaresvga/vmwgfx; round 2: the whole module with TTM/GEM, resources,
the execbuf verifier and clients through vmw_ioctls[]) built for the host from
the unmodified upstream units and the CiukiOS glue, run against the
independent SVGA II model of tests/host/vmwgfx_svga_model.h
(vmwgfx_port_test.c), one scenario per run.

Also checks: the three fx-svga imports (Linux vmwgfx, Mesa 21.3.9 svga/winsys,
xf86-video-vmware 13.4.0) against their recorded hashes; every protocol
number of the model against the vendored header line it cites; that the i686
kernel object (scripts/build_kernel.py flags, frame limit included) exports
only vmw_port_* and needs nothing but the kernel's string/stack-protector
symbols. Default ASan+UBSan with leak detection; --ubsan for UBSan only; --m32 for
the 32-bit (ILP32, i686-like) host build.
Host evidence only: no QEMU, VMware or VirtualBox session."""
from pathlib import Path
import hashlib
import importlib.util
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / 'src/kernel/drivers/video/vmwaresvga/vmwgfx'
JOBS = 8   # parallel compiles (the runner itself is one host test at a time)
IMPORTS = ('third_party/linux-vmwgfx-6.1.100', 'third_party/xf86-video-vmware-13.4.0')
# Mesa 21.3.9 svga driver and winsys live in the shared MG21 tree of
# fx-gpuplat (third_party/mesa-21.3.9, UPSTREAM.json; fx-svga round 2).
MESA = ROOT / 'third_party/mesa-21.3.9'
MESA_SVGA = ('src/gallium/drivers/svga/', 'src/gallium/winsys/svga/')
SCENARIOS = ('qemu', 'no3d', 'old3d', 'vbox', 'vbox-async', 'cberror', 'fifo-reserve', 'fifo-bounce',
             'fifo-noirq', 'gb', 'irq-attached', 'nodma', 'loadfail', 'wedged', 'bug',
             # round 2: clients through the module's ioctl table, TTM/GMR/MOB, resources, verifier
             'gb-client', 'legacy-client', 'verifier', 'client-exit',
             # round 3: the module side of CG_DRM_IOCTL_PRESENT (decision S11.2)
             'present', 'wedged-client')
HEADERS = {'mesa': ROOT / 'third_party/mesa-21.3.9/src/gallium/drivers/svga/include',
           'linux': ROOT / 'third_party/linux-vmwgfx-6.1.100/drivers/gpu/drm/vmwgfx/device_include'}


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def check_hashes():
    for rel in IMPORTS:
        base = ROOT / rel
        rows = [l.split(None, 1) for l in (base / 'SHA256SUMS').read_text().splitlines() if l.strip()]
        listed = set()
        for digest, name in rows:
            name = name.strip()
            assert hashlib.sha256((base / name).read_bytes()).hexdigest() == digest, f'{rel}/{name}'
            listed.add(name)
        meta = {'SHA256SUMS', 'UPSTREAM.json', 'NOTICE.txt', 'PATCHES.md'}
        # ciuki/ holds the CiukiOS glue of a DDX import (PATCHES.md), not upstream bytes.
        present = {str(p.relative_to(base)) for p in base.rglob('*')
                   if p.is_file() and not str(p.relative_to(base)).startswith('ciuki/')} - meta
        assert present == listed, f'{rel}: unlisted {sorted(present - listed)[:5]} missing {sorted(listed - present)[:5]}'
        print(f'{rel}: {len(rows)} files match their recorded upstream hashes PASS', flush=True)
    # Round 3 (design S7): the units shared with fx-gpuplat's linuxdrm layer
    # come from its import, which records their upstream hashes.
    recipe = load('vmw_port', PORT / 'build.py')
    drm = recipe.LINUXDRM
    drm_sums = {name.strip(): digest for digest, name in
                (l.split(None, 1) for l in (drm / 'SHA256SUMS').read_text().splitlines() if l.strip())}
    for rel in recipe.SHARED_UNITS:
        assert not (ROOT / IMPORTS[0] / rel).exists(), f'{rel} still duplicated in {IMPORTS[0]}'
        assert hashlib.sha256((drm / rel).read_bytes()).hexdigest() == drm_sums[rel], rel
    print(f'{drm.relative_to(ROOT)}: the {len(recipe.SHARED_UNITS)} shared units match its recorded upstream hashes PASS',
          flush=True)
    import json
    upstream = json.loads((MESA / 'UPSTREAM.json').read_text())
    assert upstream['archive_sha256'] == '91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c'
    svga = {rel: digest for rel, digest in upstream['files'].items() if rel.startswith(MESA_SVGA)}
    present = {str(p.relative_to(MESA)) for prefix in MESA_SVGA for p in (MESA / prefix).rglob('*') if p.is_file()}
    assert present == set(svga), f'mesa svga: unlisted {sorted(present - set(svga))[:5]} missing {sorted(set(svga) - present)[:5]}'
    for rel, digest in svga.items():
        assert hashlib.sha256((MESA / rel).read_bytes()).hexdigest() == digest, rel
    print(f'third_party/mesa-21.3.9 (shared MG21 tree): {len(svga)} svga driver/winsys files match '
          'UPSTREAM.json PASS', flush=True)


def strip_comments(text):
    """Blank C comments, keeping line numbers."""
    return re.sub(r'/\*.*?\*/', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text, flags=re.S)


def enum_value(lines, index, name):
    """Value of an enumerator on line index (0-based): explicit, or counted
    from the closest explicit enumerator above it in the same enum."""
    def explicit(line):
        m = re.search(r'\b(\w+)\s*=\s*(.+?),?\s*$', line)
        return m
    count = 0
    i = index
    while i >= 0:
        line = lines[i]
        if '{' in line:
            return count - 1 if count else 0
        m = explicit(line)
        if m and (i != index or m.group(1) == name):
            return evaluate(m.group(2)) + count
        if re.search(r'^\s*\w+\s*,', line):
            count += 1
        i -= 1
    raise AssertionError(f'no enum start for {name}')


def evaluate(expr):
    expr = expr.strip().rstrip(',').strip()
    m = re.fullmatch(r'\(?\s*(0x[0-9A-Fa-f]+|\d+)\s*(?:<<\s*(\d+))?\s*\)?[uUlL]*', expr)
    if m:
        return int(m.group(1), 0) << int(m.group(2) or 0)
    m = re.fullmatch(r'(?:SVGA3D_)?MAKE_HWVERSION\((\d+),\s*(\d+)\)|SVGA3D_MAKE_HWVERSION\((\d+),\s*(\d+)\)', expr)
    if m:
        a, b = [int(x) for x in m.groups() if x is not None]
        return a << 16 | (b & 0xff)
    m = re.fullmatch(r'\(\(uint32\)\s*-(\d+)\)', expr)      # ((uint32)-1): SVGA_GMR_NULL, SVGA3D_INVALID_ID
    if m:
        return (1 << 32) - int(m.group(1))
    m = re.fullmatch(r'\(1\s*<<\s*(\d+)\)', expr)              # enumerators written (1 << n)
    if m:
        return 1 << int(m.group(1))
    m = re.fullmatch(r'(\d+)\s*\+\s*(\d+)', expr)
    if m:
        return int(m.group(1)) + int(m.group(2))
    if expr == 'SVGA_MAKE_ID(SVGA_VERSION_2)':
        return 0x900000 << 8 | 2
    raise ValueError(expr)


def check_citations():
    text = (ROOT / 'tests/host/vmwgfx_svga_model.h').read_text()
    rows = re.findall(r'#define (\w+) (0x[0-9a-fA-F]+|\d+)u\s+/\* (mesa|linux):(\S+):(\d+) (\w+) \*/', text)
    assert len(rows) >= 100, len(rows)
    cache = {}
    for name, value, root, header, line, upstream in rows:
        key = (root, header)
        if key not in cache:
            raw = (HEADERS[root] / header).read_text(errors='replace')
            cache[key] = (raw.splitlines(), strip_comments(raw).splitlines())
        raw_lines, lines = cache[key]
        n = int(line) - 1
        assert upstream in raw_lines[n], f'{name}: {root}:{header}:{line} does not name {upstream}'
        assert name == upstream, f'{name} cites {upstream}'
        src = lines[n]
        m = re.search(r'#define\s+' + upstream + r'\s+(.+)$', src)
        if m:
            expr = m.group(1).strip()
            alias = re.fullmatch(r'[A-Za-z_]\w*', expr)
            if alias:
                other = [r for r in rows if r[0] == expr]
                assert other, f'{name}: alias {expr} not in the model'
                got = int(other[0][1], 0)
            else:
                got = evaluate(expr)
        else:
            got = enum_value(lines, n, upstream)
        assert got == int(value, 0), f'{name}: model {value}, {root}:{header}:{line} gives {got:#x}'
    print(f'model protocol numbers: {len(rows)} constants match the vendored header lines they cite PASS', flush=True)


def kernel_object():
    recipe = load('vmw_port', PORT / 'build.py')
    kflags = load('bk', ROOT / 'scripts/build_kernel.py').CFLAGS
    out = ROOT / 'build/host/vmwgfx-port-i686'
    out.mkdir(parents=True, exist_ok=True)
    def compile_unit(c):
        o = out / (c.parent.name + '_' + c.stem + '.o')
        subprocess.run(['clang', *kflags, *recipe.flags(c), *recipe.includes(), '-c', str(c), '-o', str(o)], check=True)
        return o
    with ThreadPoolExecutor(JOBS) as pool:
        objs = list(pool.map(compile_unit, recipe.sources()))
    combined = recipe.combine(lambda cmd: subprocess.run(cmd, check=True), objs, out / 'vmwgfx_port.o')
    nm = subprocess.run(['llvm-nm', '--defined-only', '-g', str(combined)], capture_output=True, text=True, check=True).stdout
    exported = sorted(l.split()[-1] for l in nm.splitlines() if l.strip())
    undefined = sorted(l.split()[-1] for l in subprocess.run(['llvm-nm', '-u', str(combined)], capture_output=True,
                       text=True, check=True).stdout.splitlines() if l.strip())
    assert exported and all(n.startswith('vmw_port_') for n in exported), exported
    assert 'vmw_port_test_bug' not in exported and 'vmw_port_test_debug' not in exported
    allowed = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', '__stack_chk_fail', '__stack_chk_guard'}
    assert set(undefined) <= allowed, sorted(set(undefined) - allowed)
    dis = subprocess.run(['llvm-objdump', '-d', str(combined)], capture_output=True, text=True, check=True).stdout
    # Mnemonic column only (a hex address such as `fadd:` is not an instruction).
    assert not re.search(r'%xmm\d|\t(?:fld|fst|fstp|fadd|fmul|fdiv)\w*\s', dis), 'FPU/SIMD in the port object'
    print(f'i686 kernel object: {len(objs)} units with the kernel flags (frame limit), exports {len(exported)} vmw_port_* '
          f'symbols, needs only {undefined}, no FPU/SIMD PASS', flush=True)


def host_build(san, out, m32=False):
    """m32: a 32-bit host build (ILP32 like the i686 kernel), so the module's
    sizeof(unsigned long) == 4 paths run: VMW_PPN_SIZE 4, PPN32 GMR remaps,
    SVGA3D_MOBFMT_PT_* page tables (vmwgfx_drv.h, vmwgfx_mob.c)."""
    recipe = load('vmw_port', PORT / 'build.py')
    out.mkdir(parents=True, exist_ok=True)
    common = ['-O1', '-g', '-fsanitize=' + san, '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-fPIC']
    if m32:
        common = ['-m32', '-march=pentiumpro', *common]
    def compile_unit(c):
        flags = list(recipe.flags(c))
        if c.parent != PORT:
            # GNU C defines left shifts into the sign bit, which Linux relies on
            # (gcc.gnu.org/onlinedocs/gcc/Integers-implementation.html); the
            # check stays on for the glue.
            flags.append('-fno-sanitize=shift-base')
        o = out / (c.parent.name + '_' + c.stem + '.o')
        subprocess.run(['clang', *common, '-ffreestanding', '-fno-builtin', '-Werror', '-Wall', '-DCIUKI_VMW_HOST_TEST',
                        *flags, *recipe.includes(), '-c', str(c), '-o', str(o)], check=True)
        return o
    with ThreadPoolExecutor(JOBS) as pool:
        objs = list(pool.map(compile_unit, recipe.sources()))
    script = out / 'vmw_port.map'
    script.write_text('{ global: vmw_port_*; local: *; };\n')
    lib = out / 'libvmwgfx_port.so'
    subprocess.run(['clang', *common, '-shared', '-Wl,-Bsymbolic', f'-Wl,--version-script={script}',
                    *map(str, objs), '-o', str(lib)], check=True)
    binary = out / 'vmwgfx_port_test'
    subprocess.run(['clang', *common, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-DCIUKI_VMW_HOST_TEST',
                    '-I', str(PORT), '-I', str(ROOT / 'tests/host'),
                    '-I', str(ROOT / 'third_party/linux-vmwgfx-6.1.100/include/uapi/drm'),
                    str(ROOT / 'tests/host/vmwgfx_port_test.c'),
                    str(lib), '-pthread', f'-Wl,-rpath,{out}', '-o', str(binary)], check=True)
    return binary


def main():
    ubsan = '--ubsan' in sys.argv
    m32 = '--m32' in sys.argv
    san = 'undefined' if ubsan else 'address,undefined'
    out = ROOT / 'build/host' / ('vmwgfx-port-' + ('m32-' if m32 else '') + ('ubsan' if ubsan else 'sanitize'))
    check_hashes()
    check_citations()
    if not ubsan and not m32:
        kernel_object()
    binary = host_build(san, out, m32)
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    for scenario in SCENARIOS:
        if only and scenario not in only:
            continue
        result = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env, timeout=300)
        sys.stdout.write(result.stdout)
        if result.returncode:
            sys.stdout.write(result.stderr)
            raise SystemExit(f'scenario {scenario}: exit {result.returncode}')
    print(f'PASS vmwgfx port ({san}{", 32-bit" if m32 else ""}): {len(only) if only else len(SCENARIOS)} scenarios', flush=True)


if __name__ == '__main__':
    main()
