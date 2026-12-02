"""NetWare NCP packet signatures: an independent Python oracle and the cases that compare apps/libprint/pointprint_ncp_sign.c with it.

The signing hash of ncpfs 2.2.6-9 lib/ncpsign.c (nwsign) is the compression function of MD4 (RFC 1320: the same three rounds, shifts,
constants 0x5a827999 and 0x6ed9eba1 and word orders, the state added back at the end) applied to a 64-byte block from a caller's state.
The oracle is therefore written from RFC 1320, not from ncpsign.c, and is checked against the RFC's published test vectors: MD4 of a
short message equals the compression of its padded block from the standard initial state, and the state bytes of ncpfs' initial value
are RFC 1320's A, B, C, D in little-endian order. The signature layer (root, total length, first 52 bytes, running value) is the
protocol of lib/ncpsign.c and lib/ncplib.c and is transcribed on its own here."""
# SPDX-License-Identifier: MIT
import random
import struct
import subprocess

M = 0xFFFFFFFF
IV = bytes.fromhex("0123456789abcdeffedcba9876543210")   # A=0x67452301 B=0xefcdab89 C=0x98badcfe D=0x10325476, little endian


def rol(x, s):
    return ((x << s) | (x >> (32 - s))) & M


def md4_compress(state, block):
    a0, b0, c0, d0 = struct.unpack("<4I", state)
    x = struct.unpack("<16I", block)
    a, b, c, d = a0, b0, c0, d0
    f = lambda x_, y, z: (x_ & y) | (~x_ & M & z)
    g = lambda x_, y, z: (x_ & y) | (x_ & z) | (y & z)
    h = lambda x_, y, z: x_ ^ y ^ z
    for k in range(0, 16, 4):                     # round 1: [A B C D k s] with s = 3 7 11 19
        a = rol((a + f(b, c, d) + x[k]) & M, 3)
        d = rol((d + f(a, b, c) + x[k + 1]) & M, 7)
        c = rol((c + f(d, a, b) + x[k + 2]) & M, 11)
        b = rol((b + f(c, d, a) + x[k + 3]) & M, 19)
    for k in range(4):                            # round 2: words k, k+4, k+8, k+12; s = 3 5 9 13
        a = rol((a + g(b, c, d) + x[k] + 0x5A827999) & M, 3)
        d = rol((d + g(a, b, c) + x[k + 4] + 0x5A827999) & M, 5)
        c = rol((c + g(d, a, b) + x[k + 8] + 0x5A827999) & M, 9)
        b = rol((b + g(c, d, a) + x[k + 12] + 0x5A827999) & M, 13)
    for k in (0, 2, 1, 3):                        # round 3: words k, k+8, k+4, k+12; s = 3 9 11 15
        a = rol((a + h(b, c, d) + x[k] + 0x6ED9EBA1) & M, 3)
        d = rol((d + h(a, b, c) + x[k + 8] + 0x6ED9EBA1) & M, 9)
        c = rol((c + h(d, a, b) + x[k + 4] + 0x6ED9EBA1) & M, 11)
        b = rol((b + h(c, d, a) + x[k + 12] + 0x6ED9EBA1) & M, 15)
    return struct.pack("<4I", (a + a0) & M, (b + b0) & M, (c + c0) & M, (d + d0) & M)


def md4(message):
    padded = message + b"\x80" + b"\0" * ((55 - len(message)) % 64) + struct.pack("<Q", 8 * len(message))
    state = IV
    for i in range(0, len(padded), 64):
        state = md4_compress(state, padded[i:i + 64])
    return state


# RFC 1320 appendix A.5 test suite
RFC1320 = {b"": "31d6cfe0d16ae931b73c59d7e0c089c0", b"a": "bde52cb31de33e46245e05fbdbd6fb24", b"abc": "a448017aaf21d8525fc10ae87aa6729d",
           b"message digest": "d9130a8164549fe818874806e1c7014b", b"abcdefghijklmnopqrstuvwxyz": "d79e1c308aa5bbcdeea8ed63df412da9"}


def block_of(root, total, packet):
    return (bytes(root) + struct.pack("<I", total) + bytes(packet[:52])).ljust(64, b"\0")


def root_of(stored, key):
    return md4_compress(IV, (bytes(stored) + bytes(key) + b"Authorized NetWare Client").ljust(64, b"\0"))[:8]


class Signer:
    def __init__(self, root):
        self.root, self.last = bytes(root), IV

    def request(self, total, packet):
        self.last = md4_compress(self.last, block_of(self.root, total, packet))
        return self.last[:8]

    def reply(self, total, packet):
        return md4_compress(self.last, block_of(self.root, total, packet))[:8]


def sign_cases(test, binary):
    for message, digest in RFC1320.items():
        test.assertEqual(md4(message).hex(), digest, message)
    test.assertEqual(IV, struct.pack("<4I", 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476))
    rng = random.Random(0x4e43)
    rand = lambda n: bytes(rng.getrandbits(8) for _ in range(n))
    lines, expected = [], []
    for message, digest in RFC1320.items():          # the C hash from the standard initial state over the padded block
        block = (message + b"\x80").ljust(56, b"\0") + struct.pack("<Q", 8 * len(message))
        lines.append("H %s %s" % (IV.hex(), block.hex()))
        expected.append(digest)
    for _ in range(40):
        state, block = rand(16), rand(64)
        lines.append("H %s %s" % (state.hex(), block.hex()))
        expected.append(md4_compress(state, block).hex())
    for _ in range(30):
        stored, key = rand(16), rand(8)
        lines.append("R %s %s" % (stored.hex(), key.hex()))
        expected.append(root_of(stored, key).hex())
    for case in range(12):                            # a connection: signed requests chain, replies are checked against the running value
        stored, key = rand(16), rand(8)
        root = root_of(stored, key)
        signer = Signer(root)
        lines.append("S %s" % root.hex())
        expected.append("-")
        for _ in range(10):
            size = rng.choice([1, 2, 7, 13, 51, 52, 53, 60, 120, 300, 520])
            packet = rand(size)
            total = 6 + size
            lines.append("Q %d %s" % (total, packet.hex()))
            expected.append(signer.request(total, packet).hex())
            rsize = rng.choice([2, 3, 4, 10, 52, 53, 100, 530])
            rpacket = rand(rsize)
            good = signer.reply(6 + rsize, rpacket)
            lines.append("V %d %s %s" % (6 + rsize, rpacket.hex(), good.hex()))
            expected.append("0")
            bad = bytearray(good)
            bad[rng.randrange(8)] ^= 1 << rng.randrange(8)
            lines.append("V %d %s %s" % (6 + rsize, rpacket.hex(), bytes(bad).hex()))
            expected.append("1")
            lines.append("V %d %s %s" % (7 + rsize, rpacket.hex(), good.hex()))     # the total length is part of what is signed
            expected.append("1")
            if rsize > 52:                              # bytes past the 52nd are not signed
                tail = bytearray(rpacket)
                tail[60 % rsize] ^= 0xFF if rsize <= 60 else 0
                lines.append("V %d %s %s" % (6 + rsize, bytes(tail).hex(), good.hex()))
                expected.append("0" if rsize > 60 else "1")
    result = subprocess.run([str(binary)], input="\n".join(lines) + "\n", capture_output=True, text=True, timeout=120)
    test.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-2000:])
    got = result.stdout.split()
    test.assertEqual(len(got), len(expected), result.stdout[-500:])
    for i, (g, e) in enumerate(zip(got, expected)):
        test.assertEqual(g, e, "vector %d: %s" % (i, lines[i][:90]))
    return len(lines)
