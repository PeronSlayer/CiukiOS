"""Authored LZH encodings and independent zlib DEFLATE media; no owner files."""
import os
import itertools
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/huffman'


class Bits:
    def __init__(self, lsb=False):
        self.bits = []
        self.lsb = lsb

    def put(self, value, count):
        self.bits.extend((value >> i) & 1 for i in (range(count) if self.lsb else range(count-1, -1, -1)))

    def data(self):
        result = bytearray((len(self.bits)+7)//8)
        for i, bit in enumerate(self.bits):
            result[i//8] |= bit << ((i % 8) if self.lsb else (7-i % 8))
        return bytes(result)


def codes(lengths):
    result = {}
    code = 0
    for width in range(1, 16):
        for symbol, length in enumerate(lengths):
            if length == width:
                result[symbol] = (code, width)
                code += 1
        code <<= 1
    return result


def lzh_header(kinds, varied=False):
    bits = Bits()
    for kind in (*kinds, 0):
        bits.put(kind, 4)
    alphabets = []
    for kind, size, width in zip(kinds, (16, 16, 32, 64, 256), (4, 4, 5, 6, 8)):
        lengths = [width] * size
        if varied and kind:
            lengths[:3] = [width-1, width+1, width+1]
        if kind:
            bits.put(lengths[0], 4)
            for before, after in zip(lengths, lengths[1:]):
                if kind == 3:
                    bits.put(after, 4)
                elif kind == 1:
                    if after == before:
                        bits.put(0, 1)
                    elif after == before+1:
                        bits.put(2, 2)
                    else:
                        bits.put(3, 2)
                        bits.put(after, 4)
                elif after-before in (-1, 0, 1):
                    bits.put(after-before+1, 2)
                else:
                    bits.put(3, 2)
                    bits.put(after, 4)
        alphabets.append(codes(lengths))
    return bits, alphabets


def lzh_literals(plain, kinds=(0, 0, 0, 0, 0), varied=False, run_size=32):
    bits, tables = lzh_header(kinds, varied)
    selected = 0
    for at in range(0, len(plain), run_size):
        block = plain[at:at+run_size]
        bits.put(*tables[selected][0])
        bits.put(*tables[2][len(block)-1])
        for byte in block:
            bits.put(*tables[4][byte])
        selected = int(len(block) != 32)
    return bits.data()


def lzh_matches(length, distance=1, seed=b'A'):
    bits, tables = lzh_header((0, 0, 0, 0, 0))
    plain = bytearray(seed)
    if seed:
        bits.put(0, 4)
        bits.put(len(seed)-1, 5)
        for byte in seed:
            bits.put(byte, 8)
    while len(plain) < length:
        count = min(17, length-len(plain))
        if count < 3:
            bits.put(0, 4)
            bits.put(count-1, 5)
            for _ in range(count):
                bits.put(65, 8)
                plain.append(65)
        else:
            bits.put(count-2, 4)
            bits.put(distance >> 6, 6)
            bits.put(distance & 63, 6)
            for _ in range(count):
                plain.append(plain[-distance] if distance and distance <= len(plain) else 32)
    return bytes(plain), bits.data()


def kwaj(method, plain, encoded, flags=1):
    optional = bytearray()
    if flags & 1:
        optional += struct.pack('<I', len(plain))
    if flags & 2:
        optional += b'xx'
    if flags & 4:
        optional += b'\x03\x00abc'
    if flags & 8:
        optional += b'..\\evil!\0'
    if flags & 16:
        optional += b'sys\0'
    if flags & 32:
        optional += b'\x04\x00x\0y\0'
    optional += b'PAD'
    return b'KWAJ\x88\xf0\x27\xd1'+struct.pack('<HHH', method, 14+len(optional), flags)+optional+encoded


def mszip(plain, level=6, strategy=zlib.Z_DEFAULT_STRATEGY):
    result = bytearray()
    for at in range(0, len(plain), 32768):
        history = plain[max(0, at-32768):at]
        extra = {'zdict': history} if history else {}
        compressor = zlib.compressobj(level, zlib.DEFLATED, -15, 8, strategy, **extra)
        encoded = b'CK'+compressor.compress(plain[at:at+32768])+compressor.flush()
        result += struct.pack('<H', len(encoded))+encoded
    return result+b'\0\0'


def huffman_put(bits, table, symbol):
    code, width = table[symbol]
    # RFC 1951 packs numeric fields low bit first, Huffman codes high bit
    # first. Bits(lsb=True) determines the bit position within the byte.
    for i in range(width-1, -1, -1):
        bits.put((code >> i) & 1, 1)


def fixed_frame(symbol, distance=None, extra=0):
    bits = Bits(True)
    bits.put(1, 1)
    bits.put(1, 2)
    table = codes([8]*144+[9]*112+[7]*24+[8]*8)
    huffman_put(bits, table, symbol)
    if distance is not None:
        huffman_put(bits, codes([5]*32), distance)
        bits.put(extra, 0 if distance < 4 else distance//2-1)
    huffman_put(bits, table, 256)
    data = b'CK'+bits.data()
    return struct.pack('<H', len(data))+data+b'\0\0'


def dynamic_frame(lengths, distance_lengths, sequence):
    bits = Bits(True)
    bits.put(1, 1)
    bits.put(2, 2)
    bits.put(len(lengths)-257, 5)
    bits.put(len(distance_lengths)-1, 5)
    bits.put(14, 4)  # 18 code-length entries, through symbol 1
    order = (16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1)
    # Complete alphabet for code lengths 0, 1, 16 and 18.
    alphabet = [0]*19
    for i in (0, 1, 16, 18):
        alphabet[i] = 2
    for i in order:
        bits.put(alphabet[i], 3)
    table = codes(alphabet)
    if sequence is None:
        for length in (*lengths, *distance_lengths):
            huffman_put(bits, table, length)
        huffman_put(bits, codes(lengths), 65)
        huffman_put(bits, codes(lengths), 256)
    else:
        for symbol, extra in sequence:
            huffman_put(bits, table, symbol)
            if symbol == 16:
                bits.put(extra, 2)
            elif symbol == 18:
                bits.put(extra, 7)
    data = b'CK'+bits.data()
    return struct.pack('<H', len(data))+data+b'\0\0'


class HuffmanMediaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.binary = OUT/'stream'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I.',
                        'tests/host/ndis/pack_stream_driver.c', '-o', str(cls.binary)], cwd=ROOT, check=True)
        cls.temporary = tempfile.TemporaryDirectory(dir=OUT)
        cls.source = Path(cls.temporary.name)/'source.kw_'

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def decode(self, source, expected=None):
        self.source.write_bytes(source)
        result = subprocess.run([self.binary, self.source], capture_output=True, env=dict(os.environ), timeout=60)
        if expected is None:
            self.assertNotEqual(result.returncode, 0, 'malformed source accepted')
        else:
            self.assertEqual(result.returncode, 0, result.stderr.decode(errors='replace'))
            self.assertEqual(result.stdout, expected)

    def test_lzh_alphabets_matches_and_limits(self):
        rng = random.Random(0x4c5a48)
        plain = bytes(rng.randrange(256) for _ in range(8273))
        for flags in range(64):
            kinds = tuple((flags >> (i % 3 * 2)) & 3 for i in range(5))
            self.decode(kwaj(3, plain, lzh_literals(plain, kinds, True), flags), plain)
        for kinds in itertools.product(range(4), repeat=5):
            sample=plain[:37]
            self.decode(kwaj(3, sample, lzh_literals(sample, kinds, True, 7)), sample)
        for distance, seed in ((1, b'A'), (2, b'AB'), (0, b''), (4095, b'')):
            plain, encoded = lzh_matches(8224, distance, seed)
            for flags in (0, 1, 63):
                self.decode(kwaj(3, plain, encoded, flags), plain)
        plain, encoded = lzh_matches(4*1024*1024)
        self.decode(kwaj(3, plain, encoded, 0), plain)
        self.decode(kwaj(3, plain, encoded, 1), plain)
        oversized, encoded = lzh_matches(4*1024*1024+1)
        self.decode(kwaj(3, oversized, encoded, 0))
        self.decode(kwaj(3, oversized, encoded, 1))

    def test_mszip_stored_fixed_dynamic_history_and_limits(self):
        rng = random.Random(0x4d535a49)
        random_frame = bytes(rng.randrange(256) for _ in range(32768))
        plains = [b'x', b'AB'*16384+b'AB'*16384+b'last', random_frame*3+b'end',
                  b'abcddcba'*32768, bytes(range(256))*270]
        block_types = set()
        for plain in plains:
            for level, strategy in ((0, zlib.Z_DEFAULT_STRATEGY), (6, zlib.Z_FIXED), (9, zlib.Z_DEFAULT_STRATEGY)):
                encoded = mszip(plain, level, strategy)
                block_types.add((encoded[4] >> 1) & 3)
                for flags in (0, 1, 63):
                    self.decode(kwaj(4, plain, encoded, flags), plain)
        self.assertEqual(block_types, {0, 1, 2})
        for flags in range(64):
            self.decode(kwaj(4, plains[1], mszip(plains[1]), flags), plains[1])
        # Distance 32768, including the maximum thirteen extra bits, reads
        # the previous frame through the shared history window.
        history = bytes(range(256))*128
        encoded = mszip(history, 0)[:-2]+fixed_frame(285, 29, 8191)
        self.decode(kwaj(4, history+history[:258], encoded), history+history[:258])
        lengths = [0]*257
        lengths[65] = lengths[256] = 1
        self.decode(kwaj(4, b'A', dynamic_frame(lengths, [0], None)), b'A')
        self.decode(kwaj(4, b'A', dynamic_frame(lengths, [1], None)), b'A')
        plain = b'A'*(4*1024*1024)
        for flags in (0, 1):
            self.decode(kwaj(4, plain, mszip(plain), flags), plain)
            self.decode(kwaj(4, plain+b'x', mszip(plain+b'x'), flags))

    def test_malformed_headers_trees_tokens_and_frame_boundaries(self):
        plain = bytes(range(32))*3
        for method, encoded in ((3, lzh_literals(plain)), (4, mszip(plain))):
            source = kwaj(method, plain, encoded)
            for cut in range(4, len(source)):
                self.decode(source[:cut])
            self.decode(source+b'\0')
            self.decode(kwaj(method, plain+b'x', encoded))
            self.decode(kwaj(method, plain[:-1], encoded))
        for kind in (4, 15):
            self.decode(kwaj(3, b'A', bytes([kind << 4, 0, 0])+b'\0'*100))
        # Explicit LZH lengths: zero/oversubscribed/incomplete alphabet;
        # delta-coded lengths underflow or exceed 15.
        for encoded in (b'\x30\0\0'+b'\0'*8, b'\x30\0\0'+b'\x11'*8,
                        b'\x30\0\0'+b'\xff'*8, b'\x20\0\0\0', b'\x10\0\0\xfa'):
            self.decode(kwaj(3, b'A', encoded))
        good = mszip(plain)
        for index in (0, 1, 2, 3):
            broken = bytearray(good)
            broken[index] ^= 0xff
            self.decode(kwaj(4, plain, broken))
        self.decode(kwaj(4, plain, good[:-2]))
        self.decode(kwaj(4, plain, good[:-2]+b'\0\0junk'))
        # CK + final reserved block; truncated stored data/bad complement;
        # fixed Huffman match with no initialized history and reserved codes.
        bad_frames = [b'\x07', b'\x01\x02\x00\x00\x00xx', b'\x03',
                      b'\x03\x02\x00', b'\x1b\x03\x00', b'\x03\x3e\x00']
        for frame in bad_frames:
            self.decode(kwaj(4, b'A', struct.pack('<H', len(frame)+2)+b'CK'+frame+b'\0\0'))
        for frame in (fixed_frame(286), fixed_frame(287), fixed_frame(257, 0),
                      fixed_frame(257, 30), fixed_frame(257, 31)):
            self.decode(kwaj(4, b'A', frame))
        lengths = [0]*257
        lengths[65] = lengths[256] = 1
        # Repeat-previous without a previous length; repeated lengths beyond
        # HLIT+HDIST; otherwise complete lengths with no end-of-block symbol.
        for sequence in ([(16, 0)], [(18, 127), (18, 127)], [(18, 127), (18, 109)]):
            self.decode(kwaj(4, b'A', dynamic_frame(lengths, [0], sequence)))
        # Each frame is bounded to its declared compressed extent, and every
        # non-final frame must produce a full 32 KiB history block.
        self.decode(kwaj(4, plain, good[:-2]+good))
        self.decode(kwaj(4, plain, struct.pack('<H', len(good)-3)+good[2:]))
        # A single DEFLATE frame cannot overrun the 32 KiB output limit.
        compressor = zlib.compressobj(wbits=-15)
        data = compressor.compress(b'x'*32769)+compressor.flush()
        self.decode(kwaj(4, b'x'*32769, struct.pack('<H', len(data)+2)+b'CK'+data+b'\0\0'))


if __name__ == '__main__':
    unittest.main()
