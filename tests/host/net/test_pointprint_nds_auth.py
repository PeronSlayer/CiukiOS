"""fx-pointprint continuation 23: NDS authentication (apps/libprint/pointprint_nds_auth.c) against an authored directory-server model, with independent checks.

The script generates two RSA key pairs (a server's and a user's, 512 bits, deterministic), writes them as NDS key blobs (the ncpfs layout: header 1,0,0,0,3,0,1,0, tagged chunks, MA check)
and runs the C test (pointprint_nds_auth_test.c). It then recomputes independently, with Python big integers and its own port of the ncpfs hashes and block cipher (written from the
ncpfs source, not from the C port): the primitive vectors, the RSA relation of the key fixtures, and the whole FinishAuthentication transcript (the user's proof: y_i^e = H^h_i * c_i mod n)."""
import hashlib, os, random, subprocess, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pointprint-nds-auth'


def _tables():
    # the two 256-byte tables of lib/ndscrypt.c, transcribed from the source text
    hashdata = [0xBD,0x56,0xEA,0xF2,0xA2,0xF1,0xAC,0x2A,0xB0,0x93,0xD1,0x9C,0x1B,0x33,0xFD,0xD0,0x30,0x04,0xB6,0xDC,0x7D,0xDF,0x32,0x4B,0xF7,0xCB,0x45,0x9B,0x31,0xBB,0x21,0x5A,
        0x41,0x9F,0xE1,0xD9,0x4A,0x4D,0x9E,0xDA,0xA0,0x68,0x2C,0xC3,0x27,0x5F,0x80,0x36,0x3E,0xEE,0xFB,0x95,0x1A,0xFE,0xCE,0xA8,0x34,0xA9,0x13,0xF0,0xA6,0x3F,0xD8,0x0C,
        0x78,0x24,0xAF,0x23,0x52,0xC1,0x67,0x17,0xF5,0x66,0x90,0xE7,0xE8,0x07,0xB8,0x60,0x48,0xE6,0x1E,0x53,0xF3,0x92,0xA4,0x72,0x8C,0x08,0x15,0x6E,0x86,0x00,0x84,0xFA,
        0xF4,0x7F,0x8A,0x42,0x19,0xF6,0xDB,0xCD,0x14,0x8D,0x50,0x12,0xBA,0x3C,0x06,0x4E,0xEC,0xB3,0x35,0x11,0xA1,0x88,0x8E,0x2B,0x94,0x99,0xB7,0x71,0x74,0xD3,0xE4,0xBF,
        0x3A,0xDE,0x96,0x0E,0xBC,0x0A,0xED,0x77,0xFC,0x37,0x6B,0x03,0x79,0x89,0x62,0xC6,0xD7,0xC0,0xD2,0x7C,0x6A,0x8B,0x22,0xA3,0x5B,0x05,0x5D,0x02,0x75,0xD5,0x61,0xE3,
        0x18,0x8F,0x55,0x51,0xAD,0x1F,0x0B,0x5E,0x85,0xE5,0xC2,0x57,0x63,0xCA,0x3D,0x6C,0xB4,0xC5,0xCC,0x70,0xB2,0x91,0x59,0x0D,0x47,0x20,0xC8,0x4F,0x58,0xE0,0x01,0xE2,
        0x16,0x38,0xC4,0x6F,0x3B,0x0F,0x65,0x46,0xBE,0x7E,0x2D,0x7B,0x82,0xF9,0x40,0xB5,0x1D,0x73,0xF8,0xEB,0x26,0xC7,0x87,0x97,0x25,0x54,0xB1,0x28,0xAA,0x98,0x9D,0xA5,
        0x64,0x6D,0x7A,0xD4,0x10,0x81,0x44,0xEF,0x49,0xD6,0xAE,0x2E,0xDD,0x76,0x5C,0x2F,0xA7,0x1C,0xC9,0x09,0x69,0x9A,0x83,0xCF,0x29,0x39,0xB9,0xE9,0x4C,0xFF,0x43,0xAB]
    cryptdata = [0xD9,0x78,0xF9,0xC4,0x19,0xDD,0xB5,0xED,0x28,0xE9,0xFD,0x79,0x4A,0xA0,0xD8,0x9D,0xC6,0x7E,0x37,0x83,0x2B,0x76,0x53,0x8E,0x62,0x4C,0x64,0x88,0x44,0x8B,0xFB,0xA2,
        0x17,0x9A,0x59,0xF5,0x87,0xB3,0x4F,0x13,0x61,0x45,0x6D,0x8D,0x09,0x81,0x7D,0x32,0xBD,0x8F,0x40,0xEB,0x86,0xB7,0x7B,0x0B,0xF0,0x95,0x21,0x22,0x5C,0x6B,0x4E,0x82,
        0x54,0xD6,0x65,0x93,0xCE,0x60,0xB2,0x1C,0x73,0x56,0xC0,0x14,0xA7,0x8C,0xF1,0xDC,0x12,0x75,0xCA,0x1F,0x3B,0xBE,0xE4,0xD1,0x42,0x3D,0xD4,0x30,0xA3,0x3C,0xB6,0x26,
        0x6F,0xBF,0x0E,0xDA,0x46,0x69,0x07,0x57,0x27,0xF2,0x1D,0x9B,0xBC,0x94,0x43,0x03,0xF8,0x11,0xC7,0xF6,0x90,0xEF,0x3E,0xE7,0x06,0xC3,0xD5,0x2F,0xC8,0x66,0x1E,0xD7,
        0x08,0xE8,0xEA,0xDE,0x80,0x52,0xEE,0xF7,0x84,0xAA,0x72,0xAC,0x35,0x4D,0x6A,0x2A,0x96,0x1A,0xD2,0x71,0x5A,0x15,0x49,0x74,0x4B,0x9F,0xD0,0x5E,0x04,0x18,0xA4,0xEC,
        0xC2,0xE0,0x41,0x6E,0x0F,0x51,0xCB,0xCC,0x24,0x91,0xAF,0x50,0xA1,0xF4,0x70,0x39,0x99,0x7C,0x3A,0x85,0x23,0xB8,0xB4,0x7A,0xFC,0x02,0x36,0x5B,0x25,0x55,0x97,0x31,
        0x2D,0x5D,0xFA,0x98,0xE3,0x8A,0x92,0xAE,0x05,0xDF,0x29,0x10,0x67,0x6C,0xBA,0xC9,0xD3,0x00,0xE6,0xCF,0xE1,0x9E,0xA8,0x2C,0x63,0x16,0x01,0x3F,0x58,0xE2,0x89,0xA9,
        0x0D,0x38,0x34,0x1B,0xAB,0x33,0xFF,0xB0,0xBB,0x48,0x0C,0x5F,0xB9,0xB1,0xCD,0x2E,0xC5,0xF3,0xDB,0x47,0xE5,0xA5,0x9C,0x77,0x0A,0xA6,0x20,0x68,0xFE,0x7F,0xC1,0xAD]
    assert sorted(hashdata) == list(range(256)) and sorted(cryptdata) == list(range(256))   # both tables are permutations: a transcription slip would break that
    return hashdata, cryptdata


HT, CT = _tables()


def hash1(state, data):
    """nwhash1: state is a bytearray of hashlen bytes."""
    n = len(state)
    hp, hp1 = 0, 1 % n
    for byte in data:
        state[hp] = HT[state[hp1] ^ state[hp]] ^ byte
        hp = hp1
        hp1 = hp1 + 1
        if hp1 == n:
            hp1 = 0
    for _ in range(hp):
        state[:] = state[1:] + state[:1]
    return state


def hash2(data):
    s = bytearray(0x42)

    def put(c):
        base = s[0x40]
        s[base + 0x10] = c
        s[base + 0x20] = s[base] ^ c
        s[base + 0x30] ^= HT[(c ^ s[0x41]) & 255]
        s[0x41] = s[base + 0x30]
        s[0x40] = (s[0x40] + 1) & 15
        if s[0x40] == 0:
            cc = 0
            for _ in range(18):
                for j in range(48, 0, -1):
                    s[48 - j] ^= HT[(cc + j) & 255]
                    cc = s[48 - j]
    for b in data:
        put(b)
    i = 16 - s[0x40]
    for _ in range(i):
        put(i)
    for k in range(0x30, 0x40):
        put(s[k])
    return s


def ror16(v, c): return ((v & 0xffff) >> c) | ((v << (16 - c)) & 0xffff)
def rol16(v, c): return ((v << c) & 0xffff) | ((v & 0xffff) >> (16 - c))


def schedule(key):
    b = bytearray(128)
    b[0:8] = key
    for i in range(120):
        b[i + 8] = CT[(b[i] + b[i + 7]) & 255]
    b[120] = CT[b[120]]
    for i in range(119, -1, -1):
        b[i] = CT[b[i + 1] ^ b[i + 8]]
    return [b[2 * i] | b[2 * i + 1] << 8 for i in range(64)]


def enc_block(k, blk):
    i = [int.from_bytes(blk[2 * x:2 * x + 2], 'little') for x in range(4)]
    p = 0
    for j in (3, 2, 1):
        for _ in range(6 if j == 2 else 5):
            i[0] = rol16(i[0] + k[p] + (i[3] & i[2]) + (~i[3] & i[1] & 0xffff), 1); p += 1
            i[1] = rol16(i[1] + k[p] + (i[0] & i[3]) + (~i[0] & i[2] & 0xffff), 2); p += 1
            i[2] = rol16(i[2] + k[p] + (i[1] & i[0]) + (~i[1] & i[3] & 0xffff), 3); p += 1
            i[3] = rol16(i[3] + k[p] + (i[2] & i[1]) + (~i[2] & i[0] & 0xffff), 5); p += 1
        if j > 1:
            i[0] = (i[0] + k[i[3] & 63]) & 0xffff
            i[1] = (i[1] + k[i[0] & 63]) & 0xffff
            i[2] = (i[2] + k[i[1] & 63]) & 0xffff
            i[3] = (i[3] + k[i[2] & 63]) & 0xffff
    return b''.join(x.to_bytes(2, 'little') for x in i)


def dec_block(k, blk):
    i = [int.from_bytes(blk[2 * x:2 * x + 2], 'little') for x in range(4)]
    p = 64
    for j in (3, 2, 1):
        for _ in range(6 if j == 2 else 5):
            p -= 1; i[3] = (ror16(i[3], 5) - (~i[2] & i[0] & 0xffff) - (i[2] & i[1]) - k[p]) & 0xffff
            p -= 1; i[2] = (ror16(i[2], 3) - (~i[1] & i[3] & 0xffff) - (i[1] & i[0]) - k[p]) & 0xffff
            p -= 1; i[1] = (ror16(i[1], 2) - (~i[0] & i[2] & 0xffff) - (i[0] & i[3]) - k[p]) & 0xffff
            p -= 1; i[0] = (ror16(i[0], 1) - (~i[3] & i[1] & 0xffff) - (i[3] & i[2]) - k[p]) & 0xffff
        if j > 1:
            i[3] = (i[3] - k[i[2] & 63]) & 0xffff
            i[2] = (i[2] - k[i[1] & 63]) & 0xffff
            i[1] = (i[1] - k[i[0] & 63]) & 0xffff
            i[0] = (i[0] - k[i[3] & 63]) & 0xffff
    return b''.join(x.to_bytes(2, 'little') for x in i)


def encrypt_blocks(key, data):
    k = schedule(key); chain = bytes(8); out = b''
    for o in range(0, len(data) - len(data) % 8, 8):
        chain = enc_block(k, bytes(a ^ b for a, b in zip(chain, data[o:o + 8])))
        out += chain
    return out


def is_probable_prime(n, rng):
    if n < 2: return False
    for p in (2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37):
        if n % p == 0: return n == p
    d, r = n - 1, 0
    while d % 2 == 0: d //= 2; r += 1
    for _ in range(24):
        a = rng.randrange(2, n - 1); x = pow(a, d, n)
        if x in (1, n - 1): continue
        for _ in range(r - 1):
            x = pow(x, 2, n)
            if x == n - 1: break
        else: return False
    return True


def gen_prime(bits, rng, e=65537):
    while True:
        p = rng.getrandbits(bits) | (1 << (bits - 1)) | (1 << (bits - 2)) | 1
        if is_probable_prime(p, rng) and (p - 1) % e != 0: return p


def chunk(tag, value, length=None):
    data = value if isinstance(value, bytes) else value.to_bytes(length, 'little')
    assert len(data) < 256
    return tag.encode() + bytes([len(data), 0]) + data


def blob(chunks):
    """header, the chunks, the MA chunk (hash of everything before the last 20 bytes) and an 8-byte trailer chunk, as checkkey expects."""
    ma_data = bytes(8)
    body = b''.join(chunks) + chunk('MA', ma_data) + chunk('ZZ', bytes(4))
    h = bytearray(8); hash1(h, body[:len(body) - 20])
    body = b''.join(chunks) + chunk('MA', bytes(h)) + chunk('ZZ', bytes(4))
    return bytes([1, 0, 0, 0, 3, 0, 1, 0]) + len(body).to_bytes(2, 'little') + body


def make_keys(seed):
    rng = random.Random(seed)
    p, q = gen_prime(256, rng), gen_prime(256, rng)
    if p < q: p, q = q, p
    n, e = p * q, 65537
    d = pow(e, -1, (p - 1) * (q - 1))
    pub = blob([chunk('NN', n, 64), chunk('EN', e, 3)])
    priv = blob([chunk('PN', p, 32), chunk('QN', q, 32), chunk('DP', d % (p - 1), 32), chunk('DQ', d % (q - 1), 32), chunk('CR', pow(q, -1, p), 32)])
    return dict(p=p, q=q, n=n, e=e, d=d, pub=pub, priv=priv)


class NdsAuth(unittest.TestCase):
    def test_nds_auth(self):
        OUT.mkdir(parents=True, exist_ok=True)
        server, user = make_keys(2024), make_keys(2025)
        fixture = OUT / 'keys.txt'
        fixture.write_text(''.join(f'{name} {value.hex()}\n' for name, value in (
            ('srv_pub', server['pub']), ('srv_priv', server['priv']), ('usr_pub', user['pub']), ('usr_priv', user['priv']))))
        binary = OUT / 'pointprint-nds-auth-test'
        bear = ROOT / 'third_party/bearssl'
        sources = [bear / 'src' / n for n in (
            'int/i31_add.c', 'int/i31_bitlen.c', 'int/i31_decmod.c', 'int/i31_decode.c', 'int/i31_decred.c', 'int/i31_encode.c', 'int/i31_fmont.c', 'int/i31_iszero.c',
            'int/i31_modpow.c', 'int/i31_montmul.c', 'int/i31_mulacc.c', 'int/i31_muladd.c', 'int/i31_ninv31.c', 'int/i31_reduce.c', 'int/i31_rshift.c', 'int/i31_sub.c',
            'int/i31_tmont.c', 'int/i32_div32.c', 'int/i31_moddiv.c', 'codec/dec32be.c', 'codec/enc32be.c', 'codec/ccopy.c')]
        command = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
                   '-Wno-sign-compare', '-Wno-implicit-fallthrough', '-Wno-macro-redefined', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(bear / 'inc'), '-I', str(bear / 'src'),
                   '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'tests/host/net'),
                   str(ROOT / 'tests/host/net/pointprint_nds_auth_test.c'), *(str(ROOT / 'apps/libprint' / n) for n in ('pointprint_nds.c', 'pointprint_nds_name.c', 'pointprint_ncp_ipx.c', 'pointprint_ncp.c', 'pointprint_ncp_login.c', 'pointprint_ncp_sign.c')),
                   *map(str, sources), '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
        run = subprocess.run([binary, str(fixture)], check=True, timeout=120, capture_output=True, text=True, env=env)
        print(run.stdout, end='')
        lines = {l.split(' ', 1)[0]: l.split(' ', 1)[1].strip() for l in run.stdout.splitlines() if ' ' in l and l.split(' ', 1)[0] in (
            'rsa_in', 'rsa_sig', 'begin_reply', 'finish_request', 'finish_rnd', 'finish_authid')}
        # the key fixtures are RSA keys, and the C private operation equals Python's x^d mod n
        x = int.from_bytes(bytes.fromhex(lines['rsa_in']), 'little')
        self.assertEqual(int.from_bytes(bytes.fromhex(lines['rsa_sig']), 'little'), pow(x, server['d'], server['n']))
        # primitive vectors against the independent port
        vec = subprocess.run([binary, str(fixture), 'vector'], check=True, timeout=120, capture_output=True, text=True, env=env).stdout.splitlines()
        data = bytes((i * 7 + 3) & 255 for i in range(300)); key = bytes([1, 2, 3, 4, 5, 6, 7, 8]); checked = 0
        for line in vec:
            f = line.split()
            if f[0] == 'hash1':
                hl, ln, hexv = int(f[1]), int(f[2]), f[3]
                st = bytearray(hl); hash1(st, data[:ln]); self.assertEqual(st.hex(), hexv, line); checked += 1
            elif f[0] == 'hash2':
                self.assertEqual(bytes(hash2(data[:int(f[1])])[:16]).hex(), f[2], line); checked += 1
            elif f[0] == 'enc':
                self.assertEqual(encrypt_blocks(key, data[:64]).hex(), f[1]); checked += 1
            elif f[0] == 'enc21':
                self.assertEqual(encrypt_blocks(key, data[:21]).hex(), f[1]); checked += 1
        self.assertGreater(checked, 100)
        # the whole FinishAuthentication transcript, independently: the identity, the second hash over header, identity and commitments, y^e = H^h * c
        req = bytes.fromhex(lines['finish_request']); authid = bytes.fromhex(lines['finish_authid'])
        self.assertEqual(req[:8], bytes(8))
        ll = int.from_bytes(req[8:12], 'little'); login = req[12:12 + ll]
        self.assertEqual(login[:4], b'\x01\0\0\0'); self.assertEqual(login[6:14], bytes([1, 2, 3, 4, 5, 6, 7, 8]))
        rest = req[12 + ll:]; al = int.from_bytes(rest[:4], 'little'); auth = rest[4:]
        self.assertEqual(al, len(auth)); self.assertEqual(auth[:4], b'\x01\0\0\0'); self.assertEqual(auth[4:8], (0x00100008).to_bytes(4, 'little'))
        nbn = int.from_bytes(auth[10:12], 'little') // 3; self.assertEqual(nbn, 66); self.assertEqual(len(auth), 12 + 6 * nbn)
        commits = [int.from_bytes(auth[12 + i * nbn:12 + (i + 1) * nbn], 'little') for i in range(3)]
        resps = [int.from_bytes(auth[12 + 3 * nbn + i * nbn:12 + 4 * nbn + i * nbn], 'little') for i in range(3)]
        H = int.from_bytes(bytes(hash2(login)[:16]), 'little')
        head = bytes(4) + (0x3c).to_bytes(4, 'little') + authid + ll.to_bytes(4, 'little')
        digest = hash2(head + login + auth[12:12 + 3 * nbn])
        n, e = user['n'], user['e']
        for i in range(3):
            h = digest[2 * i] | digest[2 * i + 1] << 8
            self.assertEqual(pow(resps[i], e, n), pow(H, h, n) * commits[i] % n, i)
        print('PASS NDS authentication matches the independent implementation: primitive vectors, the RSA relation of the fixtures and the user proof (y^e = H^h * c)', flush=True)


if __name__ == '__main__':
    unittest.main()
