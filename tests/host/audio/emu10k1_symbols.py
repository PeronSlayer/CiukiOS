#!/usr/bin/env python3
"""Check the linked namespace of every included upstream EMU translation unit."""
from collections import defaultdict
from pathlib import Path
import runpy
import subprocess
import sys

root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1])
recipe = runpy.run_path(str(root / 'src/kernel/drivers/emu10k1/build.py'))
objects = [out / ('emu10k1_' + p.stem + '_i686.o') for p in recipe['sources']()]
assert all(p.is_file() for p in objects), objects


def symbols(paths, strict=True):
    result = defaultdict(list)
    for path in paths:
        run = subprocess.run(['nm', '-g', '--defined-only', str(path)], text=True, capture_output=True)
        if run.returncode != 0 and not strict:
            continue  # other suites' empty or half-written scratch objects (as crystal/maestro3)
        assert run.returncode == 0, (path, run.stderr)
        for line in run.stdout.splitlines():
            row = line.split()
            if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V'):
                result[row[2]].append(str(path))
    return result


own = symbols(objects)
assert not {name: paths for name, paths in own.items() if len(paths) != 1}
assert all(name.startswith(('emu_linux_', 'emu10k1_')) for name in own), sorted(own)
others = [p for base in (out, out.parent / 'f0/obj') for glob in ('*.o', '*.a')
          for p in base.rglob(glob) if not p.name.startswith('emu10k1_')]
collisions = own.keys() & symbols(others, strict=False).keys()
assert not collisions, sorted(collisions)
unresolved = set()
for path in objects:
    for line in subprocess.check_output(['nm', '-u', str(path)], text=True).splitlines():
        fields = line.split()
        if len(fields) == 2:
            unresolved.add(fields[1])
external = unresolved - own.keys()
# Audited native platform imports: no Linux, DRM or xddx service is implicit.
# A new dependency requires recording its owner here and in the lane report.
native_imports = {
    'audio': '''ac97_codec_unpatch audio audio_capture_close audio_capture_open
        audio_capture_read audio_dma audio_dma_codec_mute audio_dma_codec_prepare
        audio_hw_deadline audio_hw_read audio_hw_write audio_pci_read audio_pci_write''',
    'locking': 'crit_begin crit_end crit_label kmutex_init kmutex_lock kmutex_unlock',
    'clock_worker': 'g_tsc_per_ms ktime_cycles kwork_current kwork_init kwork_queue kwork_yield',
    'memory': '''kfree kmalloc ledger_move mm_pin mm_unpin native_layout_active
        pmm_alloc_contig pmm_alloc_normal_run pmm_free pmm_free_owned''',
    'registry': '''registry_activate registry_claim registry_get registry_quarantine
        registry_quiesce registry_release''',
    'vfs': 'vfs_close vfs_open vfs_read vfs_stat vfs_table_destroy vfs_table_init',
    'lib': 'ksnprintf kvsnprintf memcpy memset strlen strncmp __stack_chk_fail __stack_chk_guard',
}
allowed = set(' '.join(native_imports.values()).split())
assert external <= allowed, sorted(external - allowed)
print(f'EMU10K1 nm PASS: {len(objects)} units, {len(own)} globals, '
      f'{len(others)} other objects/libraries, all internal references resolved; '
      f'{len(external)} audited native imports')
