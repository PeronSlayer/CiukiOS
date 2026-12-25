"""Check every whole object, before GC, including uncalled ALSA endpoints."""
from pathlib import Path
import subprocess
import sys
from symbol_namespace import (defined_symbols, foreign_hits, foreign_objects, foreign_roots,
                              own_object_filter)

root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1]).resolve()
units = ('intel8x0', 'via82xx', 'services', 'codec', 'native')
objects = [out / (u + '_i686.o') for u in units]


own, _ = defined_symbols(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}, 'duplicate in port'
assert all(k.startswith('audioroute') for k in own), sorted(own)
# The same host tree contains independent native/Crystal/Maestro3 libraries.
# Exclude the units under test in every form (host, i686 check and the canonical
# kernel build's audioroute_<unit>.o), not other libraries. fx-testfix: one nm
# per batch, only own names kept.
others = foreign_objects(foreign_roots(root, out), exclude_under=[out],
                         is_own=own_object_filter('audioroute', units))
foreign, skipped = foreign_hits(others, own.keys())
assert not foreign, {name: paths[:3] for name, paths in sorted(foreign.items())}
shared = {'__stack_chk_fail', '__stack_chk_guard', 'memcpy', 'memset', 'strlen',
          'strncmp', 'ksnprintf', 'ac97_codec_lookup', 'kmutex_init',
          'crit_begin', 'crit_end', 'crit_label', 'kmutex_lock', 'kmutex_unlock',
          'kmalloc', 'kfree', 'registry_valid', 'registry_get', 'registry_claim',
          'registry_activate', 'registry_quiesce', 'registry_release', 'registry_quarantine',
          'audio_pci_read', 'audio_pci_write', 'audio_pci_routed', 'ac97_platform_admit',
          'audio_hw_read', 'audio_dma_codec_prepare', 'audio_dma_codec_mute',
          'pmm_alloc_dma_run', 'pmm_free', 'pmm_free_owned', 'ledger_move',
          'mm_pin', 'mm_pin_valid', 'mm_unpin', 'vmm_dma_uncached', 'pci_count',
          'pci_get', 'audio', 'g_boot', 'via82xx_match', 'ac97_platform_resources', 'udelay', 'pmm_alloc_normal_run',
          'klog'}
undefined = set()
for obj in objects:
    for line in subprocess.check_output(['nm', '-u', str(obj)], text=True).splitlines():
        row = line.split()
        if len(row) == 2:
            undefined.add(row[1])
assert undefined <= own.keys() | shared, sorted(undefined - own.keys() - shared)
print(f'audioroute nm PASS: {len(objects)} full units, {len(own)} globals; '
      f'{len(others)} other objects/libraries ({skipped} unreadable foreign objects skipped), no collisions; '
      'all private references resolved, shared kernel imports allowlisted')
