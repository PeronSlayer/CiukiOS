"""fx-pointprint round c25: NDS on a connection (apps/libprint/pointprint_nds_conn.c) against the combined directory-server model, with independent checks.

Builds and runs pointprint_nds_conn_test.c (it prints its own PASS lines and a few hex dumps), then recomputes with Python big integers and the independent ports of the login test:
the signing root that FinishAuthentication carries (unwrapped with the server's private exponent: the wrapped key is the 8 random bytes the client chose), the change-password
request (unwrapped; the old and new password hashes from the shuffle without upper-casing, the private key re-sealed under the new hash with the 10-byte header rewritten as ncpfs
does) and the verify-password request (the seed sealed under the hash of the password exactly as typed)."""
import importlib.util, os, subprocess, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pointprint-nds-conn'
_spec = importlib.util.spec_from_file_location('nds_login_py', ROOT / 'tests/host/net/test_pointprint_nds_login.py')
L = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(L)
A = L.A
LOGIN_ENTROPY = 4 + 1024 + 33


def unwrap(wrapped, server):
    """Reverse of rsa_crypt2 with the server's private exponent: the data and the 28 key bytes."""
    assert wrapped[:8] == bytes([1, 0, 0, 0, 9, 0, 2, 0]) and wrapped[12:28] == bytes([65, 0, 0, 0, 1, 0, 0, 0, 1, 0, 9, 0, 53, 0, 28, 0])
    block = pow(int.from_bytes(wrapped[28:84], 'little'), server['d'], server['n']).to_bytes(56, 'little')
    assert block[0] == 11 and block[29:40] == bytes([11]) * 11 and block[40:45] == L.hash_n(5, block[1:40]) and block[45:47] == L.hash_n(2, block[:45])
    assert int.from_bytes(wrapped[84:88], 'little') == len(wrapped) - 88 and int.from_bytes(wrapped[8:12], 'little') == len(wrapped) - 88 + 76
    return L.decrypt_sk(block[1:29], wrapped[88:]), block[1:29]


def build(binary, test, extra):
    """Compile `test` with the NDS sources and BearSSL's integer core into `binary`."""
    bear = ROOT / 'third_party/bearssl'
    sources = [bear / 'src' / n for n in (
        'int/i31_add.c', 'int/i31_bitlen.c', 'int/i31_decmod.c', 'int/i31_decode.c', 'int/i31_decred.c', 'int/i31_encode.c', 'int/i31_fmont.c', 'int/i31_iszero.c',
        'int/i31_modpow.c', 'int/i31_montmul.c', 'int/i31_mulacc.c', 'int/i31_muladd.c', 'int/i31_ninv31.c', 'int/i31_reduce.c', 'int/i31_rshift.c', 'int/i31_sub.c',
        'int/i31_tmont.c', 'int/i32_div32.c', 'int/i31_moddiv.c', 'codec/dec32be.c', 'codec/enc32be.c', 'codec/ccopy.c')]
    libs = ('pointprint_nds.c', 'pointprint_nds_name.c', 'pointprint_ncp_ipx.c', 'pointprint_ncp.c', 'pointprint_ncp_login.c', 'pointprint_ncp_sign.c') + extra
    command = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
               '-Wno-sign-compare', '-Wno-implicit-fallthrough', '-Wno-macro-redefined', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(bear / 'inc'), '-I', str(bear / 'src'),
               '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'tests/host/net'),
               str(ROOT / 'tests/host/net' / test), *(str(ROOT / 'apps/libprint' / n) for n in libs), *map(str, sources), '-o', str(binary)]
    print('COMMAND:', ' '.join(command), flush=True)
    subprocess.run(command, check=True)


def write_keys(fixture):
    server, user = L.make_small_keys(7001), A.make_keys(2025)
    other = A.make_keys(2024)
    fixture.write_text(''.join(f'{name} {value.hex()}\n' for name, value in (
        ('srv_pub', other['pub']), ('srv_priv', other['priv']), ('usr_pub', user['pub']), ('usr_priv', user['priv']), ('lsrv_pub', server['pub']), ('lsrv_priv', server['priv']))))
    return server, user


class NdsConn(unittest.TestCase):
    def test_nds_in_the_provider(self):
        """The NetWare print provider with Service for NDS (netprint_nds_test.c): every path, the credential list, the configuration."""
        OUT.mkdir(parents=True, exist_ok=True)
        fixture = OUT / 'provider-keys.txt'
        write_keys(fixture)
        binary = OUT / 'netprint-nds-test'
        build(binary, 'netprint_nds_test.c', ('netprint_netware.c', 'netprint_nds.c', 'netware_config.c', 'nwcred.c', 'netprint_order.c', 'netprint.c', 'pointprint_ipx_sock.c'))
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
        run = subprocess.run([binary, str(fixture)], timeout=300, capture_output=True, text=True, env=env)
        print(run.stdout, end='')
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('PASS P3 NDS in the NetWare provider', run.stdout)

    def test_nds_connection(self):
        OUT.mkdir(parents=True, exist_ok=True)
        server, user = L.make_small_keys(7001), A.make_keys(2025)
        other = A.make_keys(2024)
        fixture = OUT / 'keys.txt'
        fixture.write_text(''.join(f'{name} {value.hex()}\n' for name, value in (
            ('srv_pub', other['pub']), ('srv_priv', other['priv']), ('usr_pub', user['pub']), ('usr_priv', user['priv']), ('lsrv_pub', server['pub']), ('lsrv_priv', server['priv']))))
        binary = OUT / 'pointprint-nds-conn-test'
        bear = ROOT / 'third_party/bearssl'
        sources = [bear / 'src' / n for n in (
            'int/i31_add.c', 'int/i31_bitlen.c', 'int/i31_decmod.c', 'int/i31_decode.c', 'int/i31_decred.c', 'int/i31_encode.c', 'int/i31_fmont.c', 'int/i31_iszero.c',
            'int/i31_modpow.c', 'int/i31_montmul.c', 'int/i31_mulacc.c', 'int/i31_muladd.c', 'int/i31_ninv31.c', 'int/i31_reduce.c', 'int/i31_rshift.c', 'int/i31_sub.c',
            'int/i31_tmont.c', 'int/i32_div32.c', 'int/i31_moddiv.c', 'codec/dec32be.c', 'codec/enc32be.c', 'codec/ccopy.c')]
        libs = ('pointprint_nds.c', 'pointprint_nds_name.c', 'pointprint_ncp_ipx.c', 'pointprint_ncp.c', 'pointprint_ncp_login.c', 'pointprint_ncp_sign.c')
        command = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
                   '-Wno-sign-compare', '-Wno-implicit-fallthrough', '-Wno-macro-redefined', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(bear / 'inc'), '-I', str(bear / 'src'),
                   '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'tests/host/net'),
                   str(ROOT / 'tests/host/net/pointprint_nds_conn_test.c'), *(str(ROOT / 'apps/libprint' / n) for n in libs), *map(str, sources), '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
        run = subprocess.run([binary, str(fixture)], check=True, timeout=300, capture_output=True, text=True, env=env)
        print('\n'.join(l for l in run.stdout.splitlines() if l.startswith('PASS')), flush=True)
        lines = {l.split(' ', 1)[0]: bytes.fromhex(l.split(' ', 1)[1].strip()) for l in run.stdout.splitlines() if l.split(' ', 1)[0] in (
            'sign_signbuf', 'sign_rnd', 'sign_root', 'verify_request', 'change_request', 'change_entropy', 'change_login_request')}
        self.assertEqual(len(lines), 7)
        # 1. the signing key: the 8 bytes the client drew (entropy bytes 4..11 of the authentication part), wrapped for the server
        root, b2 = unwrap(lines['sign_signbuf'], server)
        self.assertEqual(root, lines['sign_root']); self.assertEqual(len(root), 8)
        self.assertEqual(b2, lines['sign_rnd'][:28])
        # 2. the verify request: version 1, the entry (big endian), the length, the wrapped seed under the hash of the password exactly as typed (lower case: not upper-cased)
        v = lines['verify_request']
        self.assertEqual(v[:4], (1).to_bytes(4, 'little')); self.assertEqual(v[4:8], bytes([0x01, 0x00, 0x00, 0x0b])); self.assertEqual(int.from_bytes(v[8:12], 'little'), len(v) - 12)
        plain, _ = unwrap(v[12:], server)
        seed = bytes([0x12, 0x34, 0x56, 0x78]); pseudo = (0x02000a4f).to_bytes(4, 'big')
        self.assertEqual(plain, L.encrypt_sk(L.shuffle(pseudo, b'secr3t!'), seed))
        self.assertEqual(L.decrypt_sk(L.shuffle(pseudo, b'secr3t!'), plain), seed)
        # 3. the change request (the last one the model saw is SECR3T! -> NEWPASS9 with the grace flag run before; the first one is dumped): version 0, the entry, the wrapped message
        c = lines['change_request']
        self.assertEqual(c[:4], bytes(4)); self.assertEqual(c[4:8], bytes([0x01, 0x00, 0x00, 0x0b])); self.assertEqual(int.from_bytes(c[8:12], 'little'), len(c) - 12)
        msg, _ = unwrap(c[12:], server)
        old_hash = L.shuffle(pseudo, b'SECR3T!'); new_hash = L.shuffle(pseudo, b'NEWPASS9')
        self.assertEqual(msg[:4], seed); self.assertEqual(msg[4:20], old_hash); self.assertEqual(int.from_bytes(msg[20:24], 'little'), 8); self.assertEqual(msg[24:40], new_hash)
        key = L.decrypt_sk(new_hash, msg[40:])
        klen = int.from_bytes(key[6:8], 'little')
        self.assertEqual(key[:4], (1).to_bytes(4, 'little')); self.assertEqual(int.from_bytes(key[4:6], 'little'), 2)
        self.assertEqual(key[8:], user['priv'][10:10 + klen]); self.assertEqual(len(key), 8 + klen)
        # the FinishLogin request that fetched the private key with the OLD hash: the proof is the seed under the old password's hash, and no login data was asked for (flags 1)
        q = lines['change_login_request']
        self.assertEqual(q[:4], (2).to_bytes(4, 'little')); self.assertEqual(q[4:8], (1).to_bytes(4, 'little'))
        wrapped = q[16:]
        cb, b2 = unwrap(wrapped, server)
        self.assertEqual(L.decrypt_sk(old_hash, cb[1036:]), seed)
        print('PASS NDS connection matches the independent implementation: the wrapped signing root, the verify and change requests (hashes without upper-casing, the key re-sealed under the new hash), the old-hash proof', flush=True)


if __name__ == '__main__':
    unittest.main()
