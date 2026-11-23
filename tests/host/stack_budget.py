#!/usr/bin/env python3
"""Worst-case i686 stack of the desktop's Mesa paths (fx-d3dsav round 6).

Lead decision 2026-11-23 03:25 item 2: the native Mesa limit is set from a
measured budget instead of the half-stack rule on swrast's frames. The
desktop (apps/desktop, a native program) calls the static Mesa 7.11.2 savage
driver from its main thread (anim3d.c -> anim3d_mesa.c -> sdk/mesa
compositor.c; no other thread), whose stack is 1 MiB (abi.h
CIUKI_MAIN_STACK_BASE..CIUKI_MAIN_STACK_LIMIT; the reservation below it is a
guard). The budget is the longest chain, in the frame sizes of the exact
i686 SDK code (clang -fstack-usage, which counts pushes and locals but not
the 4-byte return address, added per frame here):

  desktop  main -> any anim3d.c function (static direct-call graph of the
           desktop's own units, compiled with the SDK flags), plus the
           largest backend frame (anim3d_mesa.c) and its exchange callback;
  mesa     the larger of
             - the executed paths (a host run of the desktop's animation
               stream, tests/host/mesa_anim3d_test.c, through Mesa built with
               -finstrument-functions: every caller->callee pair actually
               taken, indirect calls through the GL dispatch, the tnl
               pipeline and the driver's function tables included) joined
               with every direct call the i686 objects can make from those
               functions (paths the run did not take: errors, fallbacks);
             - a software fallback: the deepest executed chain plus the
               deepest static chain from any swrast/swsetup/tnl entry point
               (all reachable only through function pointers);
  libc     the deepest chain of the SDK archives (prologue frame sizes and
           direct calls) from any external function those Mesa functions
           call.

Recursion: each strongly connected component of a call graph is charged
with all its frames once (an upper bound for any simple chain through it)
and reported; deeper recursion is not modelled. Host-only analysis; nothing here runs i686 code.
"""
# SPDX-License-Identifier: MIT
import ast
import collections
import importlib.util
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
_ABI = (ROOT / 'src/kernel/include/ciuki/abi.h').read_text()
STACK = (int(re.search(r'#define CIUKI_MAIN_STACK_LIMIT (0x[0-9a-f]+)', _ABI).group(1), 16)
         - int(re.search(r'#define CIUKI_MAIN_STACK_BASE (0x[0-9a-f]+)', _ABI).group(1), 16))
MARGIN = 256 * 1024          # recorded minimum free stack, see docs/design/direct3d-savage-qualification.md 9.2
RETURN = 4                   # i686 return address, not in -fstack-usage
FALLBACK_PREFIXES = ('_swrast_', '_swsetup_', 'swrast_', '_tnl_')


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def norm(path):
    """Source path relative to the checkout (.su and DWARF spell it as compiled)."""
    p = str(path)
    for prefix in (str(ROOT) + '/', './'):
        if p.startswith(prefix):
            return p[len(prefix):]
    return p


def object_graph(folder):
    """Frames (.su) and direct calls (call/jmp relocations) of i686 objects."""
    folder = Path(folder)
    frames, files, defined, kinds = {}, {}, {}, {}
    calls, external = collections.defaultdict(set), collections.defaultdict(set)
    for su in folder.glob('*.su'):
        stem = su.name[:-3]
        for row in su.read_text().splitlines():
            fields = row.split('\t')
            if len(fields) != 3 or fields[0].count(':') < 2:
                continue
            file, _, func = fields[0].rsplit(':', 2)
            frames[(stem, func)] = int(fields[1])
            files[(stem, func)] = norm(file)
            kinds[(stem, func)] = fields[2]
    raw = collections.defaultdict(set)
    for obj in sorted(folder.glob('*.o')):
        stem = obj.name[:-2]
        for row in subprocess.check_output(['llvm-nm', '--defined-only', str(obj)], text=True).splitlines():
            q = row.split()
            if len(q) == 3 and q[1] in 'TW':
                defined.setdefault(q[2], (stem, q[2]))
        current, pending = None, False
        for line in subprocess.check_output(['llvm-objdump', '-dr', '--no-show-raw-insn', str(obj)], text=True).splitlines():
            m = re.match(r'^[0-9a-f]+ <(.+)>:$', line)
            if m:
                current, pending = m.group(1), False
                continue
            if re.search(r'\t(?:calll|call|jmpl|jmp)\s', line):
                pending = True
                continue
            m = re.search(r'R_386_(?:PC32|PLT32)\s+(\S+)', line)
            if m and current and pending:
                target = m.group(1)
                raw[(stem, current)].add((stem, target[6:] if target.startswith('.text.') else target))
            if line.strip():
                pending = False
    for source, targets in raw.items():
        for stem, name in targets:
            if (stem, name) in frames:
                calls[source].add((stem, name))
            elif name in defined:
                calls[source].add(defined[name])
            else:
                external[source].add(name)
    return frames, files, calls, external, kinds


def archive_graph(archives):
    """Frames from each function's prologue (pushes, alignment, sub esp) and
    direct calls, for SDK archives built without -fstack-usage."""
    frames, calls = {}, collections.defaultdict(set)
    for archive in archives:
        text = subprocess.check_output(['llvm-objdump', '-dr', '--no-show-raw-insn', str(archive)], text=True, errors='replace')
        current, prologue, subbed, pending = None, 0, False, False
        for line in text.splitlines():
            m = re.match(r'^[0-9a-f]+ <(.+)>:$', line)
            if m:
                current, prologue, subbed, pending = m.group(1), 12, False, False
                frames.setdefault(current, 0)
                continue
            if current is None:
                continue
            ins = ' '.join(line.split('\t')[1:]).strip() if '\t' in line else ''
            if prologue and ins:
                prologue -= 1
                if not subbed and re.match(r'pushl\s+%e', ins):
                    frames[current] += 4
                m = re.match(r'andl\s+\$-0x([0-9a-f]+), %esp', ins)
                if m and not subbed:
                    frames[current] += int(m.group(1), 16) - 4
                m = re.match(r'subl\s+\$0x([0-9a-f]+), %esp', ins)
                if m and not subbed:
                    frames[current] += int(m.group(1), 16)
                    subbed = True
            if re.search(r'\b(?:call|jmp)', ins):
                pending = True
                continue
            m = re.search(r'R_386_(?:PC32|PLT32)\s+(\S+)', line)
            if m and pending:
                calls[current].add(m.group(1).replace('.text.', ''))
            if ins:
                pending = False
    return frames, calls


def longest(successors, cost, roots, targets=None):
    """Upper bound of the stack of any simple call chain from ROOTS (ending in
    TARGETS when given): the graph's strongly connected components (Tarjan,
    iterative) are condensed, each component costs all its frames once (a
    simple chain visits a function at most once; deeper recursion is not
    modelled and the components are reported), then the longest path of the
    condensed DAG. Deterministic: independent of set order.
    Returns ({root: (bytes, chain)}, [recursive components])."""
    index, low, comp_of, stack, on, comps = {}, {}, {}, [], set(), []
    succ = lambda n: sorted(successors(n))
    for root in sorted(roots):
        if root in index:
            continue
        work = [(root, iter(succ(root)))]
        index[root] = low[root] = len(index); stack.append(root); on.add(root)
        while work:
            n, it = work[-1]
            for m in it:
                if m not in index:
                    index[m] = low[m] = len(index); stack.append(m); on.add(m)
                    work.append((m, iter(succ(m))))
                    break
                if m in on:
                    low[n] = min(low[n], index[m])
            else:
                work.pop()
                if work:
                    low[work[-1][0]] = min(low[work[-1][0]], low[n])
                if low[n] == index[n]:
                    members = []
                    while True:
                        m = stack.pop(); on.discard(m); comp_of[m] = len(comps); members.append(m)
                        if m == n:
                            break
                    comps.append(sorted(members))
    weight = [sum(cost(m) + RETURN for m in c) for c in comps]
    recursive = [c for c in comps if len(c) > 1 or c[0] in successors(c[0])]
    best = {}
    for i, c in enumerate(comps):          # Tarjan emits components in reverse topological order
        nexts = sorted({comp_of[m] for n in c for m in successors(n)} - {i})
        reach = [best[j] for j in nexts if best.get(j)]
        tail = max(reach, key=lambda x: (x[0], [str(k) for k in x[1]])) if reach else None
        if targets is None or any(n in targets for n in c):
            tail = tail or (0, [])
        best[i] = None if tail is None else (weight[i] + tail[0], c + tail[1])
    return {r: best[comp_of[r]] for r in roots if best.get(comp_of[r])}, recursive


def desktop_sources():
    """The desktop program's units, read from apps/desktop/build_desktop.py."""
    text = (ROOT / 'apps/desktop/build_desktop.py').read_text()
    shell = ast.literal_eval(re.search(r'^SHELL = (\[.*?\])$', text, re.M).group(1))
    block = re.search(r'"desktop": (\[.*?\]),\n\s*"demo"', text, re.S).group(1)
    block = re.sub(r'#[^\n]*', '', block).replace('*SHELL,', '').replace('*SHELL', '')
    files = [f for f in ast.literal_eval(block) if f] + shell
    files += ['../libdeskui/' + p.name for p in sorted((ROOT / 'apps/libdeskui').glob('*.c'))]
    out = []
    for f in files:
        source = (ROOT / 'apps/desktop' / f).resolve()
        if source not in out:
            out.append(source)
    assert any(s.name == 'anim3d_mesa.c' for s in out) and any(s.name == 'desktop.c' for s in out), out
    return out


def desktop_objects(sdk, out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    for source in desktop_sources():
        obj = out / (str(source.relative_to(ROOT)).replace('/', '_') + '.o')
        subprocess.run([str(Path(sdk) / 'bin/ciuki-cc'), '-O2', '-Wall', '-Wextra', '-ffunction-sections', '-fdata-sections',
                        '-fstack-usage', *[a for p in ('sdk/sysroot-overlay/include', 'src/kernel/include', 'apps/desktop',
                                                       'apps/libdeskui', 'apps/files', 'sdk/win32/include') for a in ('-I', str(ROOT / p))],
                        '-c', str(source), '-o', str(obj)], check=True, capture_output=True)
    return out


def dynamic_edges(out):
    """Host run of the desktop's animation stream through instrumented Mesa
    (the native SDK limits forced, as the desktop's library): edges between
    (source, function) keys, and the entry functions."""
    out = Path(out)
    mesa = module('mesa_build_stack', ROOT / 'sdk/mesa/build.py')
    lib = mesa.build(out / 'mesa', extra_flags=('-finstrument-functions', '-fno-pic', '-include', str(ROOT / 'sdk/mesa/compat/sdk_limits.h')))
    binary = out / 'mesa_anim3d_stack'
    subprocess.run(['clang', '-std=c17', '-D_GNU_SOURCE', '-D__user=', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                    '-fno-pic', '-no-pie',
                    *[a for p in [str(ROOT), str(ROOT / 'sdk/mesa'), str(ROOT / 'tests/host'), str(ROOT / 'src/kernel/include'), *mesa.includes()] for a in ('-I', p)],
                    str(ROOT / 'tests/host/mesa_anim3d_test.c'), str(ROOT / 'src/kernel/drivers/video/drm/drm.c'),
                    str(ROOT / 'src/kernel/drivers/video/s3savage/mesa_drm.c'), str(ROOT / 'tests/host/stack_trace_hook.c'),
                    str(lib), '-lm', '-pthread', '-lstdc++', '-o', str(binary)], check=True)
    trace = out / 'edges.txt'
    trace.unlink(missing_ok=True)
    subprocess.run([str(binary)], check=True, env=dict(os.environ, STACK_TRACE_EDGES=str(trace)), stdout=subprocess.DEVNULL)
    head, *rows = trace.read_text().splitlines()
    assert head.endswith('overflow 0'), head
    pairs = [tuple(int(x, 16) for x in r.split()) for r in rows]
    addresses = sorted({x for p in pairs for x in p if x})
    names = {}
    for row in subprocess.check_output(['nm', '--defined-only', str(binary)], text=True).splitlines():
        q = row.split()
        if len(q) == 3 and q[1] in 'tTwW':
            names.setdefault(int(q[0], 16), q[2])
    text = subprocess.run(['llvm-symbolizer', '--obj=' + str(binary), '--no-inlines', '-f'], input=''.join(hex(a) + '\n' for a in addresses),
                          capture_output=True, text=True, check=True).stdout
    blocks = [b.split('\n') for b in text.strip().split('\n\n')]
    assert len(blocks) == len(addresses)
    key = {a: (norm(b[1].rsplit(':', 2)[0]), names.get(a, b[0])) for a, b in zip(addresses, blocks)}
    edges = [(key[a] if a else None, key[b]) for a, b in pairs]
    return edges, head


def budget(sdk, mesa_objects, work):
    """The worst-case chain and its parts (bytes); see the module text."""
    work = Path(work)
    frames, files, calls, external, kinds = object_graph(mesa_objects)
    by_source = {(files[k], k[1]): k for k in frames}

    def i686(source_key):
        file, name = source_key
        # Itanium complete-object constructors/destructors alias the base ones.
        for candidate in (name, name.replace('C1E', 'C2E', 1), name.replace('D1E', 'D2E', 1)):
            if (file, candidate) in by_source:
                return by_source[(file, candidate)]
        return ('inlined:' + file, name)       # inlined in the i686 build: its frame is its caller's
    edges, trace_head = dynamic_edges(work / 'dynamic')
    executed = collections.defaultdict(set)
    roots = set()
    for a, b in edges:
        if a is None:
            roots.add(i686(b))
        else:
            executed[i686(a)].add(i686(b))
    # Every compositor entry the desktop backend can call (anim3d_mesa.c), executed or not.
    roots |= {k for k in frames if files[k] == 'sdk/mesa/compositor.c' and k[1].startswith('cm_comp_')}
    cost = lambda k: frames.get(k, 0)
    run, run_cycles = longest(lambda n: executed.get(n, ()), cost, roots)
    closure, closure_cycles = longest(lambda n: executed.get(n, set()) | calls.get(n, set()), cost, roots)
    fallback_roots = [k for k in frames if k[1].startswith(FALLBACK_PREFIXES)]
    fallback, fallback_cycles = longest(lambda n: calls.get(n, ()), cost, fallback_roots)
    run_top = max(run.values())
    closure_top = max(closure.values())
    fallback_top = max(fallback.values())
    mesa_bytes = max(closure_top[0], run_top[0] + fallback_top[0])
    # Externals reachable from the desktop's Mesa functions.
    seen, todo = set(), list(roots)
    while todo:
        n = todo.pop()
        if n not in seen:
            seen.add(n)
            todo += list(executed.get(n, ())) + list(calls.get(n, ()))
    externals = set().union(*(external.get(n, set()) for n in seen)) | {'open', 'ciuki_devctl'}
    sysroot = Path(sdk) / 'sysroot/lib'
    lframes, lcalls = archive_graph(sorted(sysroot.glob('lib*.a')))
    libc, libc_cycles = longest(lambda n: [m for m in lcalls.get(n, ()) if m in lframes], lambda n: lframes.get(n, 0),
                                [e for e in externals if e in lframes])
    unknown = sorted(e for e in externals if e not in lframes)
    libc_top = max(libc.values())
    # The desktop above Mesa.
    dframes, dfiles, dcalls, _, dkinds = object_graph(desktop_objects(sdk, work / 'desktop'))
    anim = {k for k in dframes if dfiles[k] == 'apps/desktop/anim3d.c'}
    backend = {k for k in dframes if dfiles[k] == 'apps/desktop/anim3d_mesa.c'}
    main = [k for k in dframes if k[1] == 'main' and dfiles[k] == 'apps/desktop/desktop.c']
    assert len(main) == 1 and anim and backend
    found, desk_cycles = longest(lambda n: dcalls.get(n, ()), lambda n: dframes.get(n, 0), main, targets=anim)
    assert main[0] in found, 'main reaches no anim3d.c function through direct calls'
    desk = found[main[0]]
    exchange = [k for k in backend if k[1] == 'exchange']
    backend_bytes = max(dframes[k] for k in backend) + RETURN + sum(dframes[k] + RETURN for k in exchange)
    total = desk[0] + backend_bytes + mesa_bytes + libc_top[0]
    # A frame that is not static (alloca, variable-length arrays) has no bound here.
    fallback_seen, todo = set(), list(fallback_roots)
    while todo:
        n = todo.pop()
        if n not in fallback_seen:
            fallback_seen.add(n)
            todo += list(calls.get(n, ()))
    dynamic = sorted({k[1] for k in seen | fallback_seen if kinds.get(k, 'static') != 'static'} |
                     {k[1] for k in desk[1] if dkinds.get(k, 'static') != 'static'})
    def names(chain, frame_of, file_of):
        return [[k[1], file_of.get(k, k[0]), frame_of.get(k, 0)] for k in chain]
    return {
        'stack': STACK, 'margin_required': MARGIN, 'total': total, 'free': STACK - total, 'dynamic_frames': dynamic,
        'desktop': {'bytes': desk[0], 'depth': len(desk[1]), 'chain': names(desk[1], dframes, dfiles), 'recursive_components': len(desk_cycles),
                    'units': len(desktop_sources())},
        'backend': {'bytes': backend_bytes, 'functions': {k[1]: dframes[k] for k in sorted(backend)}},
        'mesa': {'bytes': mesa_bytes,
                 'executed': {'bytes': run_top[0], 'depth': len(run_top[1]), 'chain': names(run_top[1], frames, files),
                              'trace': trace_head, 'edges': len(edges), 'recursive_components': [[k[1] for k in c] for c in run_cycles]},
                 'closure': {'bytes': closure_top[0], 'depth': len(closure_top[1]), 'chain': names(closure_top[1], frames, files),
                             'recursive_components': [[k[1] for k in c] for c in closure_cycles], 'functions': len(seen)},
                 'fallback': {'bytes': fallback_top[0], 'depth': len(fallback_top[1]), 'chain': names(fallback_top[1], frames, files),
                              'recursive_components': [[k[1] for k in c] for c in fallback_cycles]}},
        'libc': {'bytes': libc_top[0], 'depth': len(libc_top[1]), 'chain': [[n, 'sdk', lframes.get(n, 0)] for n in libc_top[1]],
                 'externals': len(externals), 'not_in_archives': unknown, 'recursive_components': libc_cycles},
    }
