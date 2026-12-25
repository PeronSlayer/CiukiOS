"""fx-scstart: structural integrity of a private installer medium before a run.

Tracked suites never record the size or hash of a commercial file, so a
damaged private copy (an owner's disc copied with read errors) can only be
recognised by its structure. An acceptance case names such files in
`pending.intact` with the format the program itself reads; a copy that fails
the check makes the case NOT_RUN ("required pending ...: damaged private
copy ...") before its image is mastered or QEMU starts, instead of a failure
the operating system did not cause.

Formats:

* `mpq`: a Blizzard MoPaQ 1.0 archive, alone or appended to a program (the
  StarCraft and Diablo discs' INSTALL.EXE). The archive is found as Storm's
  SFileOpenArchive finds it (the StarCraft disc's INSTALL.EXE, VA 0x419b68,
  docs/validation/fx-scrun.md): at every 512-byte boundary, "MPQ\\x1a" with a
  header of at least 32 bytes whose archive size is the file size minus the
  offset. The hash and block tables are decrypted with the MoPaQ 1.0 keys
  (the hash of "(hash table)" and "(block table)", hash type 3: 0xC3AF3770
  and 0xEC83B3A3). Every used hash entry (block index neither 0xFFFFFFFF,
  free, nor 0xFFFFFFFE, deleted) must name an entry of the block table, and
  every existing block (flag 0x80000000) must lie inside the archive;
  otherwise no file of the archive can be found, and the installer's own
  script cannot be read (fx-scstart: INSTALL.EXE then exits 1 before its
  first window).
  Format: StormLib, Ladislav Zezula, src/StormLib.h (TMPQHeader v1 fields
  and MPQ_HEADER_SIZE_V1 0x20, positions "relative to the beginning of the
  archive"; HASH_ENTRY_FREE 0xFFFFFFFF, HASH_ENTRY_DELETED 0xFFFFFFFE;
  TMPQBlock and MPQ_FILE_EXISTS 0x80000000; MPQ_KEY_HASH_TABLE 0xC3AF3770,
  MPQ_KEY_BLOCK_TABLE 0xEC83B3A3),
  https://github.com/ladislav-zezula/StormLib/blob/master/src/StormLib.h;
  the encryption table and hash are the ones
  tests/host/win32/installers/test_starcraft.py builds its synthetic
  archives with.

Each check reads only the header search and the two tables (a few tens of
KiB, in 1 MiB windows for the search) and keeps nothing of the file.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import struct

FORMATS = ('mpq',)
MPQ_SIGNATURE = b'MPQ\x1a'
MPQ_HEADER = struct.Struct('<4sIIHHIIII')   # v1: id, header, archive, version, sector shift, hash/block pos, sizes
MPQ_FREE, MPQ_DELETED, MPQ_EXISTS = 0xFFFFFFFF, 0xFFFFFFFE, 0x80000000
MPQ_ALIGN = 512
WINDOW = 1 << 20
# A table larger than this is not a 1998 installer's (StarCraft's has 1024 entries).
MPQ_TABLE_MAX = 1 << 20


def _mpq_crypt_table():
    """The MoPaQ 1.0 encryption table (0x500 words)."""
    table, seed = [0] * 0x500, 0x00100001
    for index in range(0x100):
        for step in range(5):
            seed = (seed * 125 + 3) % 0x2AAAAB
            high = (seed & 0xFFFF) << 16
            seed = (seed * 125 + 3) % 0x2AAAAB
            table[index + step * 0x100] = high | (seed & 0xFFFF)
    return table


MPQ_TABLE = _mpq_crypt_table()


def mpq_hash(text, kind):
    a, b = 0x7FED7FED, 0xEEEEEEEE
    for c in text.upper().encode('ascii'):
        a = (MPQ_TABLE[kind * 0x100 + c] ^ (a + b)) & 0xFFFFFFFF
        b = (c + a + b + (b << 5) + 3) & 0xFFFFFFFF
    return a


def mpq_decrypt(data, key):
    """Decrypted 32-bit words of DATA (a multiple of 4 bytes)."""
    words, out, key2 = struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4]), [], 0xEEEEEEEE
    for word in words:
        key2 = (key2 + MPQ_TABLE[0x400 + (key & 0xFF)]) & 0xFFFFFFFF
        value = word ^ ((key + key2) & 0xFFFFFFFF)
        out.append(value)
        key = ((((~key) << 21) + 0x11111111) | (key >> 11)) & 0xFFFFFFFF
        key2 = (value + key2 + (key2 << 5) + 3) & 0xFFFFFFFF
    return out


def mpq_encrypt(data, key):
    """The inverse of mpq_decrypt (host tests author archives with it)."""
    words, out, key2 = struct.unpack('<%dI' % (len(data) // 4), data), [], 0xEEEEEEEE
    for word in words:
        key2 = (key2 + MPQ_TABLE[0x400 + (key & 0xFF)]) & 0xFFFFFFFF
        out.append(word ^ ((key + key2) & 0xFFFFFFFF))
        key = ((((~key) << 21) + 0x11111111) | (key >> 11)) & 0xFFFFFFFF
        key2 = (word + key2 + (key2 << 5) + 3) & 0xFFFFFFFF
    return struct.pack('<%dI' % len(out), *out)


def _mpq_header(handle, size):
    """(offset, header fields) of the archive Storm would open, or None."""
    for start in range(0, size, WINDOW):
        handle.seek(start)
        window = handle.read(WINDOW + MPQ_HEADER.size)
        for at in range(0, min(WINDOW, len(window)), MPQ_ALIGN):
            if window[at:at + 4] != MPQ_SIGNATURE or len(window) < at + MPQ_HEADER.size:
                continue
            fields = MPQ_HEADER.unpack_from(window, at)
            if fields[1] >= MPQ_HEADER.size and fields[2] == size - (start + at):
                return start + at, fields
    return None


def check_mpq(path):
    """None for an archive whose tables decrypt, else the reason (one line)."""
    with open(path, 'rb') as handle:
        handle.seek(0, 2)
        size = handle.tell()
        found = _mpq_header(handle, size)
        if not found:
            return 'no MoPaQ archive header (MPQ\\x1a at a 512-byte boundary whose archive size reaches the end of the file)'
        offset, (_, _, archive, _, _, hash_at, block_at, hash_count, block_count) = found
        tables = (('hash', hash_at, hash_count), ('block', block_at, block_count))
        for name, at, count in tables:
            if not count or count > MPQ_TABLE_MAX or at + count * 16 > archive:
                return 'MoPaQ %s table at %d (%d entries) lies outside the %d-byte archive at %d' % (
                    name, offset + at, count, archive, offset)
        handle.seek(offset + hash_at)
        hashes = mpq_decrypt(handle.read(hash_count * 16), mpq_hash('(hash table)', 3))
        handle.seek(offset + block_at)
        blocks = mpq_decrypt(handle.read(block_count * 16), mpq_hash('(block table)', 3))
    if len(hashes) != hash_count * 4 or len(blocks) != block_count * 4:
        return 'MoPaQ tables truncated (the file ends inside them)'
    bad_hashes = sum(1 for i in range(hash_count) if hashes[i * 4 + 3] not in (MPQ_FREE, MPQ_DELETED) and
                     hashes[i * 4 + 3] >= block_count)
    bad_blocks = sum(1 for i in range(block_count) if blocks[i * 4 + 3] & MPQ_EXISTS and
                     blocks[i * 4] + blocks[i * 4 + 1] > archive)
    if bad_hashes or bad_blocks:
        return ('MoPaQ tables do not decrypt: %d of %d hash entries (table at %d) name no block of the %d-entry block '
                'table, %d existing blocks lie outside the archive' % (bad_hashes, hash_count, offset + hash_at,
                                                                      block_count, bad_blocks))
    return None


CHECKS = {'mpq': check_mpq}


def check(path, kind):
    """None when PATH is intact for format KIND, else the reason."""
    if kind not in CHECKS:
        raise ValueError('integrity format: ' + ', '.join(FORMATS))
    try:
        return CHECKS[kind](path)
    except OSError as error:
        return 'unreadable: %s' % (error.strerror or error.__class__.__name__)
