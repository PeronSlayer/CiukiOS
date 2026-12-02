"""fx-pointprint continuation 24: the NDS password login and attribute reads (apps/libprint/pointprint_nds_login.c) against an authored directory-server model, with independent checks.

The script generates the key fixtures (a 448-bit server key, because ncpfs wraps a 56-byte block; the 512-bit user keys of the authentication test), runs the C test
(pointprint_nds_login_test.c), and recomputes independently, with Python big integers and its own port of ncpfs' nwcrypt.c shuffle and of __NWEncryptWithSK / rsa_crypt2 / the
FinishLogin reply: the password hashes, the block-encryption vectors, the unwrapping of the client's request with the server's private exponent, and the whole server reply
(from the user's key, the password hash and the request's random bytes). The tables of nwcrypt.c were extracted mechanically from the source text."""
import importlib.util, os, subprocess, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pointprint-nds-login'
_spec = importlib.util.spec_from_file_location('nds_auth_py', ROOT / 'tests/host/net/test_pointprint_nds_auth.py')
A = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(A)      # the hashes, the block cipher and the key blob writer of the authentication test

ENCRYPT_TABLE = [
    0x7, 0x8, 0x0, 0x8, 0x6, 0x4, 0xE, 0x4, 0x5, 0xC, 0x1, 0x7, 0xB, 0xF, 0xA, 0x8,
    0xF, 0x8, 0xC, 0xC, 0x9, 0x4, 0x1, 0xE, 0x4, 0x6, 0x2, 0x4, 0x0, 0xA, 0xB, 0x9,
    0x2, 0xF, 0xB, 0x1, 0xD, 0x2, 0x1, 0x9, 0x5, 0xE, 0x7, 0x0, 0x0, 0x2, 0x6, 0x6,
    0x0, 0x7, 0x3, 0x8, 0x2, 0x9, 0x3, 0xF, 0x7, 0xF, 0xC, 0xF, 0x6, 0x4, 0xA, 0x0,
    0x2, 0x3, 0xA, 0xB, 0xD, 0x8, 0x3, 0xA, 0x1, 0x7, 0xC, 0xF, 0x1, 0x8, 0x9, 0xD,
    0x9, 0x1, 0x9, 0x4, 0xE, 0x4, 0xC, 0x5, 0x5, 0xC, 0x8, 0xB, 0x2, 0x3, 0x9, 0xE,
    0x7, 0x7, 0x6, 0x9, 0xE, 0xF, 0xC, 0x8, 0xD, 0x1, 0xA, 0x6, 0xE, 0xD, 0x0, 0x7,
    0x7, 0xA, 0x0, 0x1, 0xF, 0x5, 0x4, 0xB, 0x7, 0xB, 0xE, 0xC, 0x9, 0x5, 0xD, 0x1,
    0xB, 0xD, 0x1, 0x3, 0x5, 0xD, 0xE, 0x6, 0x3, 0x0, 0xB, 0xB, 0xF, 0x3, 0x6, 0x4,
    0x9, 0xD, 0xA, 0x3, 0x1, 0x4, 0x9, 0x4, 0x8, 0x3, 0xB, 0xE, 0x5, 0x0, 0x5, 0x2,
    0xC, 0xB, 0xD, 0x5, 0xD, 0x5, 0xD, 0x2, 0xD, 0x9, 0xA, 0xC, 0xA, 0x0, 0xB, 0x3,
    0x5, 0x3, 0x6, 0x9, 0x5, 0x1, 0xE, 0xE, 0x0, 0xE, 0x8, 0x2, 0xD, 0x2, 0x2, 0x0,
    0x4, 0xF, 0x8, 0x5, 0x9, 0x6, 0x8, 0x6, 0xB, 0xA, 0xB, 0xF, 0x0, 0x7, 0x2, 0x8,
    0xC, 0x7, 0x3, 0xA, 0x1, 0x4, 0x2, 0x5, 0xF, 0x7, 0xA, 0xC, 0xE, 0x5, 0x9, 0x3,
    0xE, 0x7, 0x1, 0x2, 0xE, 0x1, 0xF, 0x4, 0xA, 0x6, 0xC, 0x6, 0xF, 0x4, 0x3, 0x0,
    0xC, 0x0, 0x3, 0x6, 0xF, 0x8, 0x7, 0xB, 0x2, 0xD, 0xC, 0x6, 0xA, 0xA, 0x8, 0xD,
]
ENCRYPT_KEYS = [
    0x48, 0x93, 0x46, 0x67, 0x98, 0x3D, 0xE6, 0x8D,
    0xB7, 0x10, 0x7A, 0x26, 0x5A, 0xB9, 0xB1, 0x35,
    0x6B, 0xF, 0xD5, 0x70, 0xAE, 0xFB, 0xAD, 0x11,
    0xF4, 0x47, 0xDC, 0xA7, 0xEC, 0xCF, 0x50, 0xC0,
]
assert len(ENCRYPT_TABLE) == 256 and len(ENCRYPT_KEYS) == 32 and max(ENCRYPT_TABLE) < 16


def shuffle(lon, buf):
    """nwcrypt.c shuffle / shuffle1, from the C text."""
    buf = bytes(buf)
    while buf and buf[-1] == 0:
        buf = buf[:-1]
    temp = bytearray(32)
    d = 0; n = len(buf)
    while n >= 32:
        for s in range(32):
            temp[s] ^= buf[d]; d += 1
        n -= 32
    b2 = d
    if n > 0:
        for s in range(32):
            if d + n == b2:
                b2 = d; temp[s] ^= ENCRYPT_KEYS[s]
            else:
                temp[s] ^= buf[b2]; b2 += 1
    for s in range(32):
        temp[s] ^= lon[s & 3]
    b4 = 0
    for _ in range(2):
        for s in range(32):
            b3 = ((temp[s] + b4) ^ (temp[(s + b4) & 31] - ENCRYPT_KEYS[s])) & 255
            b4 = (b4 + b3) & 0xffff
            temp[s] = b3
    return bytes(ENCRYPT_TABLE[temp[2 * i]] | ENCRYPT_TABLE[temp[2 * i + 1]] << 4 for i in range(16))


def hash_n(n, data):
    st = bytearray(n); A.hash1(st, data); return bytes(st)


def key_from(src):
    st = bytearray(8)
    for _ in range(10): A.hash1(st, src)
    return bytes(st)


def encrypt_sk(src, data):
    """__NWEncryptWithSK."""
    filler = 8 - (len(data) + 5) % 8
    body = data + bytes([filler]) * filler
    body += hash_n(5, body)
    enc = A.encrypt_blocks(key_from(src), body)
    return (1).to_bytes(4, 'little') + (1).to_bytes(2, 'little') + (6).to_bytes(2, 'little') + len(enc).to_bytes(2, 'little') + len(data).to_bytes(2, 'little') + enc


def decrypt_sk(src, blob):
    assert blob[:8] == (1).to_bytes(4, 'little') + b'\x01\x00\x06\x00'
    body_len = int.from_bytes(blob[8:10], 'little'); plain_len = int.from_bytes(blob[10:12], 'little')
    assert len(blob) == 12 + body_len
    dec = decrypt_blocks(key_from(src), blob[12:])
    assert hash_n(5, dec[:-5]) == dec[-5:]
    return dec[:plain_len]


def decrypt_blocks(key, data):
    k = A.schedule(key); out = bytearray(); prev = bytes(8)
    for i in range(0, len(data) - len(data) % 8, 8):
        blk = bytes(data[i:i + 8])
        out += bytes(a ^ b for a, b in zip(A.dec_block(k, blk), prev)); prev = blk
    return bytes(out)


def make_small_keys(seed, bits=224):
    """A server key whose modulus fits 56 bytes."""
    import random
    rng = random.Random(seed)
    while True:
        p, q = A.gen_prime(bits, rng), A.gen_prime(bits, rng)
        if p == q: continue
        if p < q: p, q = q, p
        n, e = p * q, 65537
        if n.bit_length() > 448 or n.bit_length() < 445: continue
        try: d = pow(e, -1, (p - 1) * (q - 1))
        except ValueError: continue
        pub = A.blob([A.chunk('NN', n, 56), A.chunk('EN', e, 3)])
        priv = A.blob([A.chunk('PN', p, 28), A.chunk('QN', q, 28), A.chunk('DP', d % (p - 1), 28), A.chunk('DQ', d % (q - 1), 28), A.chunk('CR', pow(q, -1, p), 28)])
        return dict(p=p, q=q, n=n, e=e, d=d, pub=pub, priv=priv)


class NdsLogin(unittest.TestCase):
    def test_nds_login(self):
        OUT.mkdir(parents=True, exist_ok=True)
        server, user = make_small_keys(7001), A.make_keys(2025)
        other = A.make_keys(2024)
        fixture = OUT / 'keys.txt'
        fixture.write_text(''.join(f'{name} {value.hex()}\n' for name, value in (
            ('srv_pub', other['pub']), ('srv_priv', other['priv']), ('usr_pub', user['pub']), ('usr_priv', user['priv']), ('lsrv_pub', server['pub']), ('lsrv_priv', server['priv']))))
        binary = OUT / 'pointprint-nds-login-test'
        bear = ROOT / 'third_party/bearssl'
        sources = [bear / 'src' / n for n in (
            'int/i31_add.c', 'int/i31_bitlen.c', 'int/i31_decmod.c', 'int/i31_decode.c', 'int/i31_decred.c', 'int/i31_encode.c', 'int/i31_fmont.c', 'int/i31_iszero.c',
            'int/i31_modpow.c', 'int/i31_montmul.c', 'int/i31_mulacc.c', 'int/i31_muladd.c', 'int/i31_ninv31.c', 'int/i31_reduce.c', 'int/i31_rshift.c', 'int/i31_sub.c',
            'int/i31_tmont.c', 'int/i32_div32.c', 'int/i31_moddiv.c', 'codec/dec32be.c', 'codec/enc32be.c', 'codec/ccopy.c')]
        libs = ('pointprint_nds.c', 'pointprint_nds_name.c', 'pointprint_ncp_ipx.c', 'pointprint_ncp.c', 'pointprint_ncp_login.c', 'pointprint_ncp_sign.c')
        command = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
                   '-Wno-sign-compare', '-Wno-implicit-fallthrough', '-Wno-macro-redefined', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(bear / 'inc'), '-I', str(bear / 'src'),
                   '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'tests/host/net'),
                   str(ROOT / 'tests/host/net/pointprint_nds_login_test.c'), *(str(ROOT / 'apps/libprint' / n) for n in libs), *map(str, sources), '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
        run = subprocess.run([binary, str(fixture)], check=True, timeout=120, capture_output=True, text=True, env=env)
        print(run.stdout, end='')
        lines = {l.split(' ', 1)[0]: l.split(' ', 1)[1].strip() for l in run.stdout.splitlines() if ' ' in l and l.split(' ', 1)[0] in (
            'wrap_in', 'wrap_out', 'wrap_rnd', 'login_request', 'login_reply', 'login_entropy', 'login_cbuf', 'login_logindata')}
        vec = subprocess.run([binary, str(fixture), 'vector'], check=True, timeout=120, capture_output=True, text=True, env=env).stdout.splitlines()
        # 1. the password hashes: upper-case rule and nwcrypt.c's shuffle
        checked = 0
        for line in vec:
            f = line.split()
            if f[0] == 'pwhash':
                pseudo, up, pw, hexv = int(f[1]), int(f[2]), f[3], f[4]
                pw = b'' if pw == '-' else pw.encode()
                if up: pw = pw.upper()
                self.assertEqual(shuffle(pseudo.to_bytes(4, 'big'), pw).hex(), hexv, line); checked += 1
            elif f[0] == 'sk':
                n = int(f[1]); data = bytes((i * 11 + 5) & 255 for i in range(n)); src = bytes((i * 17 + 1) & 255 for i in range(16))
                self.assertEqual(encrypt_sk(src, data).hex(), f[3], line); checked += 1
        self.assertGreater(checked, 20)
        # 2. rsa_crypt2, independently: unwrap the C output with the server's private exponent
        w = bytes.fromhex(lines['wrap_out']); data = bytes.fromhex(lines['wrap_in']); rnd = bytes.fromhex(lines['wrap_rnd'])
        self.assertEqual(w[:8], bytes([1, 0, 0, 0, 9, 0, 2, 0])); self.assertEqual(w[12:28], bytes([65, 0, 0, 0, 1, 0, 0, 0, 1, 0, 9, 0, 53, 0, 28, 0]))
        c = int.from_bytes(w[28:84], 'little'); block = pow(c, server['d'], server['n']).to_bytes(56, 'little')
        b2 = rnd[:28]
        self.assertEqual(block[0], 11); self.assertEqual(block[1:29], b2); self.assertEqual(block[29:40], bytes([11]) * 11)
        self.assertEqual(block[40:45], hash_n(5, block[1:40])); self.assertEqual(block[45:47], hash_n(2, block[:45])); self.assertEqual(block[47:52], rnd[28:33])
        self.assertEqual(int.from_bytes(w[84:88], 'little'), len(w) - 88); self.assertEqual(int.from_bytes(w[8:12], 'little'), len(w) - 88 + 76)
        self.assertEqual(decrypt_sk(b2, w[88:]), data)
        self.assertEqual(w[88:], encrypt_sk(b2, data))
        # 3. the FinishLogin request: unwrap, the proof, the password, and the whole server reply recomputed
        req = bytes.fromhex(lines['login_request']); ent = bytes.fromhex(lines['login_entropy']); cbuf = bytes.fromhex(lines['login_cbuf'])
        self.assertEqual(req[:8], (2).to_bytes(4, 'little') + bytes(4)); self.assertEqual(req[8:12], bytes([0x01, 0x00, 0x00, 0x0b]))
        ln = int.from_bytes(req[12:16], 'little'); wrapped = req[16:]; self.assertEqual(ln, len(wrapped))
        cb = pow(int.from_bytes(wrapped[12 + 16:12 + 16 + 56], 'little'), server['d'], server['n']).to_bytes(56, 'little')
        b2 = cb[1:29]; plain = decrypt_sk(b2, wrapped[28 + 56 + 4:])
        self.assertEqual(plain, cbuf); self.assertEqual(plain[:4], ent[:4]); self.assertEqual(plain[4:8], (1024).to_bytes(4, 'little')); self.assertEqual(plain[8:1032], ent[4:1028])
        self.assertEqual(int.from_bytes(plain[1032:1036], 'little'), 28); proof = plain[1036:]
        stored = shuffle((0x02000a4f).to_bytes(4, 'big'), b'SECR3T!')
        self.assertEqual(decrypt_sk(stored, proof), bytes([0x12, 0x34, 0x56, 0x78]))                 # the seed the server sent, under the password hash
        self.assertEqual(proof, encrypt_sk(stored, bytes([0x12, 0x34, 0x56, 0x78])))
        rep = bytes.fromhex(lines['login_reply']); logindata = bytes.fromhex(lines['login_logindata'])
        self.assertEqual(rep[:8], logindata)
        n3 = (8 + 1024 + 5 + 7) & ~7
        self.assertEqual(int.from_bytes(rep[8:12], 'little'), 12 + n3); self.assertEqual(rep[12:20], (1).to_bytes(4, 'little') + (0x00060001).to_bytes(4, 'little')); self.assertEqual(int.from_bytes(rep[20:22], 'little'), n3)
        outer = decrypt_blocks(key_from(proof), rep[24:24 + n3])
        self.assertEqual(hash_n(5, outer[:n3 - 5]), outer[n3 - 5:]); self.assertEqual(outer[:4], plain[:4]); self.assertEqual(int.from_bytes(outer[4:8], 'little'), 1024)
        mid = bytes(a ^ b for a, b in zip(outer[8:8 + 1024], plain[8:8 + 1024]))
        self.assertEqual(mid[:8], (1).to_bytes(4, 'little') + (0x00060001).to_bytes(4, 'little')); inner_n = int.from_bytes(mid[8:10], 'little')
        inner = decrypt_blocks(key_from(stored), mid[12:12 + inner_n])
        self.assertEqual(inner[:4], (1).to_bytes(4, 'little')); self.assertEqual(int.from_bytes(inner[4:6], 'little'), 2)
        klen = int.from_bytes(inner[6:8], 'little'); self.assertEqual(inner[8:8 + klen], user['priv'][10:10 + klen])             # the user's private key, byte for byte
        print('PASS NDS login matches the independent implementation: shuffle and block-encryption vectors, the unwrapped request (key block, hashes, proof under the password hash) and the doubly sealed reply', flush=True)


if __name__ == '__main__':
    unittest.main()
