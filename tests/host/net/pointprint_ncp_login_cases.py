"""NetWare bindery password encryption: an independent Python oracle of the Dr. Dobb's Journal 11/93 algorithm (as in ncpfs
2.2.6-9 lib/nwcrypt.c) and the cases that compare apps/libprint/pointprint_ncp_login.c with it. The oracle is written from the
algorithm's description with its own table transcription (a hex-digit string, one nibble per entry)."""
# SPDX-License-Identifier: MIT
import random
import subprocess

NIBBLES = "780864e45c17bfa8f8cc941e46240ab92fb1d2195e7002660738293f7fcf64a023abd83a17cf189d9194e4c55c8b239e7769efc8d1a6ed077a01f54b7bec95d1bd135de630bbf3649da3149483be5052cbd5d5d2d9aca0b3536951ee0e82d2204f859686babf0728c73a1425f7ace593e712e1f4a6c6f430c036f87b2dc6aa8d"
KEYS = bytes.fromhex("48934667983de68db7107a265ab9b1356b0fd570aefbad11f447dca7eccf50c0")


def shuffle(lon, data):
    data = bytes(data).rstrip(b"\0")
    temp = [0] * 32
    pos = 0
    while len(data) - pos >= 32:
        for i in range(32):
            temp[i] ^= data[pos + i]
        pos += 32
    rest = data[pos:]
    if rest:
        for i in range(32):          # the remainder repeats with a period of one more than its length: a key byte marks each wrap
            m = i % (len(rest) + 1)
            temp[i] ^= KEYS[i] if m == len(rest) else rest[m]
    for i in range(32):
        temp[i] ^= lon[i % 4]
    acc = 0
    for _ in range(2):
        for i in range(32):
            b = ((temp[i] + acc) ^ (temp[(i + acc) % 32] - KEYS[i])) & 255
            acc += b
            temp[i] = b
    return bytes(int(NIBBLES[temp[2 * i]], 16) | int(NIBBLES[temp[2 * i + 1]], 16) << 4 for i in range(16))


def encrypt(key, stored):
    k = list(shuffle(key[:4], stored)) + list(shuffle(key[4:8], stored))
    for i in range(16):
        k[i] ^= k[31 - i]
    return bytes(k[i] ^ k[15 - i] for i in range(8))


def proof(object_id, password, key):
    upper = bytes(c - 32 if 97 <= c <= 122 else c for c in password.encode("latin-1"))
    return encrypt(key, shuffle(object_id.to_bytes(4, "big"), upper))


def login_cases(test, binary):
    """The C library against the oracle for random object IDs, keys and passwords of every length 0..127 plus corner cases."""
    rng = random.Random(0x4e57)
    vectors = []
    for length in range(0, 128):
        pw = "".join(chr(rng.choice(list(range(33, 127)) + [0xe9, 0xfc])) for _ in range(length))
        vectors.append((rng.getrandbits(32) or 1, bytes(rng.getrandbits(8) for _ in range(8)), pw))
    vectors += [(1, bytes(8), ""), (0xffffffff, b"\xff" * 8, "x" * 31), (0x01000102, bytes(range(8)), "p" * 32),
                (0x01000102, bytes(range(8)), "p" * 33), (0x7, bytes(range(8, 16)), "Secret"), (0x7, bytes(range(8, 16)), "SECRET"),
                (0x7, bytes(range(8, 16)), "secret"), (0x7, bytes(range(8, 16)), "a" * 64), (0x7, bytes(range(8, 16)), "a" * 96)]
    lines = "".join("%08x %s %s\n" % (i, k.hex(), p.encode("latin-1").hex() or "-") for i, k, p in vectors)
    result = subprocess.run([str(binary)], input=lines, capture_output=True, text=True, timeout=120)
    test.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-2000:])
    out = result.stdout.splitlines()
    test.assertEqual(out[-1], "PASS NetWare login codec", out[-3:])
    rows = out[:-1]
    test.assertEqual(len(rows), len(vectors))
    for (object_id, key, pw), row in zip(vectors, rows):
        test.assertEqual(row, "%s %s" % (shuffle(object_id.to_bytes(4, "big"), bytes(c - 32 if 97 <= c <= 122 else c for c in pw.encode("latin-1"))).hex(),
                                          proof(object_id, pw, key).hex()), (hex(object_id), key.hex(), pw))
    return len(vectors)
