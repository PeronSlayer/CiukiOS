"""Check every whole object, before GC, including uncalled ALSA endpoints."""
from collections import defaultdict
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1]).resolve()
objects = [out / (u + '_i686.o') for u in ('intel8x0', 'via82xx', 'services', 'codec', 'native')]


def defined(paths, strict=True):
    symbols = defaultdict(list)
    for path in paths:
        result = subprocess.run(['nm', '-g', '--defined-only', str(path)],
                                check=strict, text=True, capture_output=True)
        if result.returncode != 0:
            continue  # other suites' empty or half-written scratch objects (as crystal/maestro3)
        for line in result.stdout.splitlines():
            row = line.split()
            if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V'):
                symbols[row[2]].append(str(path))
    return symbols


own = defined(objects)
assert not {k: v for k, v in own.items() if len(v) > 1}, 'duplicate in port'
assert all(k.startswith('audioroute') for k in own), sorted(own)
# The same host tree contains independent native/Crystal/Maestro3 libraries.
# Exclude both host and target forms of these four units, not other libraries.
others = [p for base in (root / 'build/host', root / 'build/f0/obj')
          for suffix in ('*.o', '*.a') for p in base.rglob(suffix)
          if out not in p.resolve().parents]
foreign = defined(others, strict=False)
assert not own.keys() & foreign.keys(), sorted(own.keys() & foreign.keys())
shared = {'__stack_chk_fail', '__stack_chk_guard', 'memcpy', 'memset', 'strlen',
          'strncmp', 'ksnprintf', 'ac97_codec_lookup', 'kmutex_init',
          'crit_begin', 'crit_end', 'crit_label', 'kmutex_lock', 'kmutex_unlock',
          'kmalloc', 'kfree', 'registry_valid', 'registry_get', 'registry_claim',
          'registry_activate', 'registry_quiesce', 'registry_release', 'registry_quarantine',
          'audio_pci_read', 'audio_pci_write', 'audio_pci_routed', 'ac97_platform_admit',
          'audio_hw_read', 'audio_dma_codec_prepare', 'audio_dma_codec_mute',
          'pmm_alloc_dma_run', 'pmm_free', 'pmm_free_owned', 'ledger_move',
          'mm_pin', 'mm_pin_valid', 'mm_unpin', 'vmm_dma_uncached', 'pci_count',
          'pci_get', 'audio', 'g_boot', 'via82xx_match', 'ac97_platform_resources', 'udelay', 'pmm_alloc_normal_run'}
undefined = set()
for obj in objects:
    for line in subprocess.check_output(['nm', '-u', str(obj)], text=True).splitlines():
        row = line.split()
        if len(row) == 2:
            undefined.add(row[1])
assert undefined <= own.keys() | shared, sorted(undefined - own.keys() - shared)
print(f'audioroute nm PASS: {len(objects)} full units, {len(own)} globals; '
      f'{len(others)} other objects/libraries, no collisions; '
      'all private references resolved, shared kernel imports allowlisted')
