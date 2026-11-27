"""fx-beta-download: isolated UI acceptance fixtures, never canonical image writes.

The existing f6:browser probe supplies fixture DNS and its gated CA, then the
acceptance timeline drives real dialogs by QMP. No browser Save is simulated
by the runner. Increasing payload counts renew the probe/step/runner idle budgets.
"""
import hashlib
import re
from pathlib import Path
import struct

ROUTES = {'small': 1024, 'large': 32 * 1024 * 1024, 'chunked': 32 * 1024 * 1024,
          'cancel': 32 * 1024 * 1024, 'truncated': 32 * 1024 * 1024,
          'empty': 0, 'empty-chunked': 0, 'duplicate': 1024, 'denied': 1024, 'full': 8 * 1024 * 1024 + 1}
BLOCK = (b'Ciuki download fixture. Classic computing, one woof at a time.\n' * 128)[:4096]


class ProgressBudget:
    """Only increasing, bounded payload counts renew a download idle budget.

    Receive and Save have independent counters. Repeated logs, readiness,
    unrelated output and backwards/over-quota values never buy more time.
    Both the outer runner and the acceptance steps use this same policy.
    """
    pattern = re.compile(r'^(?:\[console\] )?\[netsurf\] download event=progress phase=(receive|save) bytes=([1-9][0-9]{0,8})$')

    def __init__(self, start=0):
        self.scan = start
        self.bytes = {'receive': 0, 'save': 0}

    def observe(self, rows, now, deadline, seconds, phase=None):
        for row in rows[self.scan:]:
            match = self.pattern.fullmatch(row['text'])
            if not match:
                continue
            name, count = match[1], int(match[2])
            if self.bytes[name] < count <= 256 * 1024 * 1024:
                self.bytes[name] = count
                if phase is None or name == phase:
                    deadline = max(deadline, now + seconds)
        self.scan = len(rows)
        return deadline
EXISTING = b'Ciuki existing destination\n'


def digest(size):
    h = hashlib.sha256()
    while size:
        piece = BLOCK[:min(size, len(BLOCK))]
        h.update(piece)
        size -= len(piece)
    return h.hexdigest()


def validate(spec):
    if not isinstance(spec, dict) or set(spec) != {'route'} or spec['route'] not in ROUTES:
        raise ValueError('browser_download: route is ' + ', '.join(ROUTES))


def selector(case):
    validate(case['browser_download'])
    return 'f6:browser run={run_id} url=https://fixture.test/dl/' + case['browser_download']['route']


def stage(host, case, image, overlay, directory):
    """Full disk and duplicate fixtures only in an offline run overlay.

    mtools writes the exported FAT slice; no whole image copy/conversion.
    The filler is sparse on the host and is removed immediately after mcopy.
    """
    import dos_games
    import dos_fixtures
    from win32_inventory import FatVolume
    route = case['browser_download']['route']
    if route not in ('duplicate', 'full'):
        return {'route': route, 'staged': False}
    offset, size = dos_games.partition(image)
    with host.export_writable(overlay, directory, offset, size) as volume:
        if route == 'duplicate':
            dos_games.copy_files(volume, {'/Documents/beta-duplicate.txt': EXISTING}, directory)
            return {'route': route, 'staged': True, 'sha256': hashlib.sha256(EXISTING).hexdigest()}
        with open(volume, 'rb') as stream:
            fat = FatVolume(stream)
            free = free_clusters(fat)
            reserve = 4 * 1024 * 1024
            fill = free * fat.cluster_bytes - reserve
            if fill <= 0:
                raise ValueError('full-disk fixture requires at least 4 MiB initially free')
        filler = Path(directory) / 'download-fill.bin'
        try:
            with filler.open('wb') as stream:
                stream.truncate(fill)
            import native_paths  # img53L: the physical spelling on a layout-1 image
            dos_fixtures.run(['mcopy', '-i', volume, filler, '::' + native_paths.detect(volume).physical('/Documents/BETAFILL.BIN')])
        finally:
            filler.unlink(missing_ok=True)
        with open(volume, 'rb') as stream:
            remaining = free_clusters(FatVolume(stream)) * fat.cluster_bytes
        if not 3 * 1024 * 1024 <= remaining <= reserve:
            raise ValueError('full-disk fixture free-space readback outside 3..4 MiB')
        return {'route': route, 'staged': True, 'free_bytes': remaining}


def free_clusters(fat):
    width, mask = (2, 0xffff) if fat.kind == 16 else (4, 0x0fffffff)
    fmt = '<H' if width == 2 else '<I'
    return sum(not (struct.unpack_from(fmt, fat.fat, c * width)[0] & mask)
               for c in range(2, fat.clusters + 2))
