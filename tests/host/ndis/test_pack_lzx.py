"""Authored CAB LZX encoder vectors. No original miniport executes."""
import os
import random
import struct
import unittest

import test_pack_cab as cab
from test_pack_cab import LIMIT, cabinet, checksum


class Bits:
    def __init__(self):
        self.data = bytearray()
        self.word = self.used = 0

    def put(self, value, count):
        assert 0 <= value < 1 << count
        for shift in range(count - 1, -1, -1):
            self.word = (self.word << 1) | ((value >> shift) & 1)
            self.used += 1
            if self.used == 16:
                self.data += struct.pack('<H', self.word)
                self.word = self.used = 0

    def align(self, force=False):
        if self.used or force:
            self.put(0, 16 - self.used)


def codes(lengths):
    result, code = {}, 0
    for width in range(1, max(lengths) + 1):
        for symbol, n in enumerate(lengths):
            if n == width:
                result[symbol] = (code, width)
                code += 1
        code <<= 1
    return result


def lengths(bits, before, after, runs=True):
    pre = [4] * 12 + [5] * 8  # complete 20-symbol alphabet
    table = codes(pre)
    for n in pre:
        bits.put(n, 4)
    at = 0
    while at < len(after):
        run = 1
        while (runs and at + run < len(after) and after[at + run] == after[at]
               and before[at + run] == before[at]):
            run += 1
        if after[at] == 0 and run >= 4:
            if run >= 20:
                run = min(run, 51)
                bits.put(*table[18])
                bits.put(run - 20, 5)
            else:
                run = min(run, 19)
                bits.put(*table[17])
                bits.put(run - 4, 4)
        elif run >= 4:
            run = min(run, 5)
            bits.put(*table[19])
            bits.put(run - 4, 1)
            bits.put(*table[(before[at] - after[at]) % 17])
        else:
            run = 1
            bits.put(*table[(before[at] - after[at]) % 17])
        at += run


def lzx_frames(frames, kind=1, window=15, intel=None, tokens=None, runs=True, continuous=False):
    """One LZX block per frame; tokens are literals or (length, slot, distance)."""
    slots = 50 if window == 21 else 42 if window == 20 else window * 2
    count = 256 + slots * 8
    width = (count - 1).bit_length()
    short = (1 << width) - count
    main = [width - 1] * short + [width] * (count - short)
    length = [7] * 7 + [8] * 242
    main_codes, length_codes = codes(main), codes(length)
    old_main, old_length = [0] * count, [0] * 249
    result, history, repeats = [], bytearray(), [1, 1, 1]
    for index, plain in enumerate(frames):
        bits = Bits()
        if index == 0:
            bits.put(int(intel is not None), 1)
            if intel is not None:
                bits.put(intel >> 16, 16)
                bits.put(intel & 65535, 16)
        block_header = not continuous or index == 0
        block_bytes = sum(map(len, frames)) if continuous else len(plain)
        if block_header:
            bits.put(kind, 3)
            bits.put(block_bytes >> 8, 16)
            bits.put(block_bytes & 255, 8)
        if kind == 3:
            if block_header:
                bits.align(force=True)
                bits.data += struct.pack('<III', *repeats)
            bits.data += plain
            # The last raw block's odd pad is permitted; no bit alignment
            # beyond the payload is required for a short final frame.
            if (not continuous or index + 1 == len(frames)) and block_bytes & 1:
                bits.data += b'\0'
            history += plain
        else:
            if block_header and kind == 2:
                for _ in range(8):
                    bits.put(3, 3)
            if block_header:
                lengths(bits, old_main[:256], main[:256], runs)
                lengths(bits, old_main[256:], main[256:], runs)
                lengths(bits, old_length, length, runs)
            old_main, old_length = main[:], length[:]
            start = len(history)
            for token in tokens[index] if tokens is not None else plain:
                if isinstance(token, int):
                    bits.put(*main_codes[token])
                    history.append(token)
                    continue
                n, slot, distance = token
                bits.put(*main_codes[256 + slot * 8 + min(n - 2, 7)])
                if n >= 9:
                    bits.put(*length_codes[n - 9])
                extra = lambda s: 0 if s < 4 else min(s // 2 - 1, 17)
                if slot < 3:
                    assert repeats[slot] == distance
                    if slot:
                        repeats[slot], repeats[0] = repeats[0], repeats[slot]
                else:
                    value = distance - sum(1 << extra(s) for s in range(slot)) + 2
                    if kind == 2 and extra(slot) >= 3:
                        bits.put(value >> 3, extra(slot) - 3)
                        bits.put(value & 7, 3)
                    else:
                        bits.put(value, extra(slot))
                    repeats = [distance, *repeats[:2]]
                for _ in range(n):
                    history.append(history[-distance])
            assert history[start:] == plain
            bits.align()
        result.append(bytes(bits.data))
    return result


def lzx_cab(frames, payloads, window=15, member=None, reserve=(0, 0, 0), checksums=True):
    plain = b''.join(frames)
    files = member or [('one.dat', 0, 0, len(plain))]
    data = bytearray(cabinet([(plain, 0, 0, 0)], files, reserve, checksums))
    folder_at = 36 + (4 + reserve[0] if any(reserve) else 0)
    start = struct.unpack_from('<I', data, folder_at)[0]
    struct.pack_into('<HH', data, folder_at + 4, len(frames), (window << 8) | 3)
    blocks = bytearray()
    for frame, payload in zip(frames, payloads, strict=True):
        sizes = struct.pack('<HH', len(payload), len(frame))
        check = checksum(payload) ^ checksum(sizes) if checksums else 0
        blocks += struct.pack('<I', check) + sizes + b'D' * reserve[2] + payload
    data[start:] = blocks
    struct.pack_into('<I', data, 8, len(data))
    return bytes(data)


def translated(plain, filesize):
    result = bytearray(plain)
    for start in range(0, len(plain), 32768):
        at, limit = start, min(start + 32768, len(plain)) - 10
        while at < limit:
            if result[at] == 0xe8:
                value = struct.unpack_from('<i', result, at + 1)[0]
                if -at <= value < filesize:
                    value = value - at if value >= 0 else value + filesize
                    struct.pack_into('<I', result, at + 1, value & 0xffffffff)
                at += 5
            else:
                at += 1
    return bytes(result)


class LzxTests(unittest.TestCase):
    # Share the instrumented fixture/assertions; the original stored/MSZIP
    # test class remains independently discoverable in test_pack_cab.py.
    setUpClass = classmethod(cab.CabinetTests.setUpClass.__func__)
    run_cab = cab.CabinetTests.run_cab
    good = cab.CabinetTests.good
    bad = cab.CabinetTests.bad

    def test_blocks_windows_members_and_e8(self):
        rng = random.Random(99812)
        plain = bytearray(rng.randbytes(70003))
        for at, value in ((1, 1234), (100, -99), (32765, 42), (32768, 999), (69990, -69989)):
            plain[at] = 0xe8
            struct.pack_into('<i', plain, at + 1, value)
        frames = [bytes(plain[i:i + 32768]) for i in range(0, len(plain), 32768)]
        for window in range(15, 22):
            for kind in (1, 2, 3):
                for intel in (None, 100000):
                    payloads = lzx_frames(frames, kind, window, intel)
                    expected = bytes(plain) if intel is None else translated(plain, intel)
                    data = lzx_cab(frames, payloads, window,
                                   [('dir/mini.sys', 0, 32761, 33001), ('all.dat', 0, 0, len(plain))], (7, 3, 5))
                    self.good(data, expected[32761:65762], 'MINI.SYS')
                    self.good(data, expected, 'all.dat')

    def test_matches_repeats_aligned_offsets_and_limit(self):
        rng = random.Random(776)
        for kind in (1, 2):
            for window in range(15, 22):
                # Every available position slot, with a live history and an
                # explicit offset, plus R0/R1/R2 and overlapping match copies.
                slots = 50 if window == 21 else 42 if window == 20 else window * 2
                prefix = rng.randbytes((1 << window) - 1)
                tokens = []
                repeats = [1, 1, 1]
                for slot in range(3, slots):
                    extra = lambda s: 0 if s < 4 else min(s // 2 - 1, 17)
                    distance = sum(1 << extra(s) for s in range(slot)) - 2
                    for added in (0, (1 << extra(slot)) // 2, (1 << extra(slot)) - 1):
                        for selected in (slot, 1, 2, 0):
                            d = distance + added if selected == slot else repeats[selected]
                            tokens.append((9, selected, d))
                            if selected >= 3:
                                repeats = [d, *repeats[:2]]
                            elif selected:
                                repeats[selected], repeats[0] = repeats[0], repeats[selected]
                for n in (2, 3, 8, 10, 128, 257):
                    tokens.append((n, 0, repeats[0]))
                # Fill a whole-frame prefix; the final frame retains one
                # literal from it, then the authored offset matrix.
                prefix += b'X'
                frames = [prefix[i:i + 32768] for i in range(0, len(prefix), 32768)]
                # Build suffix independently from this complete prefix.
                history = bytearray(prefix)
                for n, _, d in tokens:
                    for _ in range(n):
                        history.append(history[-d])
                frames.append(bytes(history[len(prefix):]))
                token_frames = [list(f) for f in frames[:-1]] + [tokens]
                self.good(lzx_cab(frames, lzx_frames(frames, kind, window, tokens=token_frames), window), bytes(history))
        # Exact 4 MiB expansion using a one-byte initial history, persistent
        # repeat offsets and maximum-length matches. No source-size exception.
        frames, token_frames = [], []
        for frame in range(LIMIT // 32768):
            remaining = 32768 - (frame == 0)
            tokens = [65] if frame == 0 else []
            while remaining:
                n = min(257, remaining)
                if n == 1:
                    tokens.append(65)
                else:
                    tokens.append((n, 0, 1))
                remaining -= n
            frames.append(b'A' * 32768)
            token_frames.append(tokens)
        self.good(lzx_cab(frames, lzx_frames(frames, tokens=token_frames)), b'A' * LIMIT)

    def test_refusals_and_allocator_cleanup(self):
        frames = [b'A' * 100]
        valid_payload = lzx_frames(frames, 3)[0]
        valid = lzx_cab(frames, [valid_payload])
        r = self.run_cab(valid, env=dict(os.environ, PACK_TEST_NO_ALLOC='1'))
        self.assertEqual(r.returncode, 1, r.stderr)
        self.assertEqual(r.stdout, b'')
        r = self.run_cab(cabinet([(b'raw', 0, 0, 0)], [('one.dat', 0, 0, 3)]),
                         env=dict(os.environ, PACK_TEST_NO_ALLOC='1'))
        self.assertEqual((r.returncode, r.stdout), (0, b'raw'), r.stderr)
        for at in (1, 2):
            r = self.run_cab(valid, env=dict(os.environ, PACK_TEST_FAIL_ALLOC=str(at)))
            self.assertEqual(r.returncode, 1, r.stderr)
            self.assertEqual(r.stdout, b'')
        for window in (0, 14, 22, 31, 255):
            broken = bytearray(valid)
            struct.pack_into('<H', broken, 42, (window << 8) | 3)
            self.bad(broken)
        for flags in (0x10, 0x20, 0x40, 0x80, 0x2000, 0x8000):
            broken = bytearray(valid)
            struct.pack_into('<H', broken, 42, 0x0f03 | flags)
            self.bad(broken)
        for n in range(len(valid_payload)):
            self.bad(lzx_cab(frames, [valid_payload[:n]]))
        self.bad(lzx_cab(frames, [valid_payload + b'junk']))
        for at in (len(valid) - 2, struct.unpack_from('<I', valid, 36)[0]):
            broken = bytearray(valid)
            broken[at] ^= 1
            self.bad(broken)
        for kind in (0, 4, 5, 6, 7):
            bits = Bits()
            bits.put(0, 1)
            bits.put(kind, 3)
            bits.put(0, 16)
            bits.put(100, 8)
            bits.align()
            self.bad(lzx_cab(frames, [bytes(bits.data)]))
        self.bad(lzx_cab([b'A', b'B'], lzx_frames([b'A', b'B'], 3)))
        # Every read failure must free a selected decoder workspace.
        for at in range(1, 100):
            r = self.run_cab(valid, env=dict(os.environ, PACK_TEST_FAIL_READ=str(at)))
            self.assertIn(r.returncode, (0, 1), r.stderr)
            if not r.returncode:
                self.assertEqual(r.stdout, frames[0])
                break
        else:
            self.fail('read callback count exceeded')
        r = self.run_cab(valid, env=dict(os.environ, PACK_TEST_FAIL_WRITE='1'))
        self.assertEqual(r.returncode, 1, r.stderr)

    def test_block_frame_independence_and_malformed_trees(self):
        frames = [b'A' * 32768, b'B' * 32768, b'C' * 101]
        for kind in (1, 2, 3):
            for runs in (False, True):
                payloads = lzx_frames(frames, kind, runs=runs, continuous=True)
                self.good(lzx_cab(frames, payloads), b''.join(frames))
        # Multiple raw LZX blocks within one CAB frame, including mandatory
        # odd-block alignment. Their lengths need not equal the frame length.
        bits = Bits()
        bits.put(0, 1)
        for plain in (b'abc', b'defg', b'hijkl'):
            bits.put(3, 3)
            bits.put(0, 16)
            bits.put(len(plain), 8)
            bits.align(force=True)
            bits.data += struct.pack('<III', 1, 1, 1) + plain
            if len(plain) & 1:
                bits.data += b'\0'
        self.good(lzx_cab([b'abcdefghijkl'], [bytes(bits.data)]), b'abcdefghijkl')
        # An odd raw block may end at a CAB frame boundary. Its alignment
        # byte may be in either adjacent CFDATA payload, with identical output.
        bits = Bits()
        bits.put(0, 1)
        for plain in (b'abc', b'D' * 32765):
            bits.put(3, 3)
            bits.put(len(plain) >> 8, 16)
            bits.put(len(plain) & 255, 8)
            bits.align(force=True)
            bits.data += struct.pack('<III', 1, 1, 1) + plain + b'\0'
        # No folder-level Intel bit precedes a later raw block.
        next_bits = Bits()
        next_bits.put(3, 3)
        next_bits.put(0, 16)
        next_bits.put(4, 8)
        next_bits.align(force=True)
        next_frame = bytes(next_bits.data) + struct.pack('<III', 1, 1, 1) + b'next'
        for pad_here in (False, True):
            payloads = [bytes(bits.data) if pad_here else bytes(bits.data[:-1]),
                        next_frame if pad_here else b'\0' + next_frame]
            self.good(lzx_cab([b'abc' + b'D' * 32765, b'next'], payloads), b'abc' + b'D' * 32765 + b'next')
        for mode in ('empty', 'incomplete', 'oversubscribed', 'run-overflow', 'zero-block',
                     'long-block', 'empty-main', 'empty-length-match', 'offset-before-history', 'frame-overrun'):
            bits = Bits()
            bits.put(0, 1)
            bits.put(1, 3)
            bits.put(0, 16)
            bits.put(0 if mode == 'zero-block' else 101 if mode == 'long-block' else 100, 8)
            if mode in ('empty', 'incomplete', 'oversubscribed', 'run-overflow'):
                pre = ([0] * 20 if mode == 'empty' else [1] + [0] * 19 if mode == 'incomplete'
                       else [1, 1, 1] + [0] * 17 if mode == 'oversubscribed' else [0] * 18 + [1, 1])
                for n in pre:
                    bits.put(n, 4)
                if mode == 'run-overflow':
                    # Five 51-zero runs leave one entry; the sixth overflows.
                    for _ in range(6):
                        bits.put(0, 1)
                        bits.put(31, 5)
            else:
                main = [0] * 496 if mode == 'empty-main' else [8] * 16 + [9] * 480
                length = [0] * 249
                lengths(bits, [0] * 256, main[:256])
                lengths(bits, [0] * 240, main[256:])
                lengths(bits, [0] * 249, length)
                table = codes(main) if mode != 'empty-main' else {}
                if mode == 'empty-length-match':
                    bits.put(*table[263])  # length footer needed, tree empty
                elif mode == 'offset-before-history':
                    bits.put(*table[256])  # R0=1, no previous output
                elif mode == 'frame-overrun':
                    bits.put(*table[65])
                    for _ in range(50):
                        bits.put(*table[256])  # 1 + 2*50 > 100
            bits.align()
            self.bad(lzx_cab([b'A' * 100], [bytes(bits.data)]))


if __name__ == '__main__':
    unittest.main()
