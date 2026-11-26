"""Deterministic solid corresponding-source archives; upstream archives stay intact."""
import io
import lzma
import tarfile


def write(output, entries, epoch):
    """entries: iterable of (archive path, bytes, executable), sorted by path."""
    with lzma.open(output, "wb", format=lzma.FORMAT_XZ,
                   preset=9 | lzma.PRESET_EXTREME) as compressed:
        with tarfile.open(fileobj=compressed, mode="w|", format=tarfile.PAX_FORMAT) as archive:
            for name, data, executable in entries:
                info = tarfile.TarInfo(name)
                info.mode = 0o755 if executable else 0o644
                info.size = len(data)
                info.mtime = epoch
                archive.addfile(info, io.BytesIO(data))
