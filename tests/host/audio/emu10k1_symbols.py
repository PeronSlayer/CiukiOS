#!/usr/bin/env python3
"""Check the linked namespace of every included upstream EMU translation unit."""
from pathlib import Path
import runpy
import subprocess
import sys
from symbol_namespace import (defined_symbols, foreign_hits, foreign_objects, foreign_roots,
                              own_object_filter)

root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1])
recipe = runpy.run_path(str(root / 'src/kernel/drivers/emu10k1/build.py'))
objects = [out / ('emu10k1_' + p.stem + '_i686.o') for p in recipe['sources']()]
assert all(p.is_file() for p in objects), objects


own, _ = defined_symbols(objects)
assert not {name: paths for name, paths in own.items() if len(paths) != 1}
assert all(name.startswith(('emu_linux_', 'emu10k1_')) for name in own), sorted(own)
# fx-testfix: the units under test (host, i686 and canonical-build objects of the
# same sources) are not foreign; one nm per batch, only own names kept.
others = foreign_objects(foreign_roots(root, out), exclude_under=[],
                         is_own=own_object_filter('emu10k1', [p.stem for p in recipe['sources']()],
                                                  extra_names=('emu10k1_test.o',)))
foreign, skipped = foreign_hits(others, own.keys())
assert not foreign, {name: paths[:3] for name, paths in sorted(foreign.items())}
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
    # fx-irqchain: the submit is a latch; round 2: its cancel (upstream's cancel_work_sync) and the release's cancel-and-wait
    'clock_worker': '''g_tsc_per_ms ktime_cycles kwork_current kwork_init kwork_latch_cancel kwork_latch_cancel_sync
        kwork_latch_raise kwork_yield''',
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
      f'{len(others)} other objects/libraries ({skipped} unreadable foreign objects skipped), all internal references resolved; '
      f'{len(external)} audited native imports')
