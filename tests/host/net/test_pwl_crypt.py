"""fx-pointprint c23: the sealed password list against an independent oracle (Python hmac/hashlib)."""
import hashlib, hmac, os, struct, subprocess, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pwl-crypt'


def oracle(key, nonce, uid, count, entry, plain):
    enc = hmac.new(key, b'CiukiOS PWL v2 encrypt', hashlib.sha256).digest()
    mac = hmac.new(key, b'CiukiOS PWL v2 authenticate', hashlib.sha256).digest()
    stream = b''.join(hmac.new(enc, nonce + struct.pack('>I', i), hashlib.sha256).digest() for i in range((len(plain) + 31) // 32))
    ct = bytes(a ^ b for a, b in zip(plain, stream))
    head = b'PWL2' + struct.pack('<II', uid, count) + nonce
    return head + ct + hmac.new(mac, head + ct, hashlib.sha256).digest()


class PwlCrypt(unittest.TestCase):
    def test_pwl_crypt(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'pwl-crypt-test'
        cmd = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-I', str(ROOT / 'src/kernel/include'),
               str(ROOT / 'tests/host/net/pwl_crypt_test.c'), str(ROOT / 'src/kernel/fs/pwl_crypt.c'), str(ROOT / 'src/kernel/lib/sha256.c'), '-o', str(binary)]
        subprocess.run(cmd, check=True)
        subprocess.run([binary], check=True, timeout=60)
        # the C bytes equal the independent implementation's for the test's fixed key, nonce and list
        key = bytes((i * 7 + 1) & 255 for i in range(32)); nonce = bytes(0xa0 + i for i in range(16))
        plain = bytearray((i * 13 + 5) & 255 for i in range(300)); plain[10:29] = b'secret-password-one'
        got = subprocess.run([binary, 'vector'], check=True, timeout=60, capture_output=True, text=True).stdout.strip()
        self.assertEqual(got, oracle(key, nonce, 1000, 3, 100, bytes(plain)).hex())
        print('PASS pwl_crypt matches the independent HMAC-SHA-256 construction byte for byte', flush=True)


if __name__ == '__main__':
    unittest.main()
