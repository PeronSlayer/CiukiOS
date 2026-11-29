"""fx-pointprint round c26: the NetWare bindery Keyed Change Password body (apps/libprint/pointprint_ncp_login.c, NCP 23/75) against an independent Python port of ncpfs 2.2.6-9
lib/ncplib.c ncp_change_login_passwd and lib/nwcrypt.c newpassencrypt (the table is its own hex transcription of the ncpfs file, one byte per two digits), reusing the shuffle / nw_encrypt
oracle of pointprint_ncp_login_cases.py. The C program (pointprint_ncpchange_test.c) prints the body for each input line."""
# SPDX-License-Identifier: MIT
import importlib.util, random, subprocess, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pointprint-ncp-change'
_spec = importlib.util.spec_from_file_location('login_cases', ROOT / 'tests/host/net/pointprint_ncp_login_cases.py')
L = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(L)
NEWSHUFFLE = bytes.fromhex("0f0805070c020e090001060d03040b0a020c0e060f0001080d030a04090b05070502090f0c040d000e0a06080b0103070f0d02060708050900040c03010a0b0e050e020b0d0a0700080604010f0c030908020f0a0509060c000b010d0703040e0e080009040b02070c030a050d01060f0104080a0d0b070e050f03090002060c05030c080b020e0a04010d0006070f0906000b0e0d040c0f0702080a010503090b050a0e0f010c0006040209030d070807020a000e080f040c0b0901050d030607040f0905010c0b0003080e020a060d090408000a03010c050f07020b0e060d090504070e0803010d0b0c02000f060a090a0b0d05030f00010c080706040e02030e0f020d0c0405090600010b070a08")


def new_password_block(old, block):
    """newpassencrypt for one 8-byte block; `old` (a bytearray of 8) is rotated in place, as the C original does."""
    copy = list(block)
    for _ in range(16):
        ax = 0
        for di in range(8):
            x = copy[di] ^ old[di]
            hi = (NEWSHUFFLE[((x >> 4) & 0xf) + ax + 0x10] << 4) & 0xff
            lo = NEWSHUFFLE[(x & 0xf) + ax]
            copy[di] = hi | lo
            ax += 0x20
        ch = old[7]
        for bx in range(7, 0, -1):
            old[bx] = (((old[bx - 1] >> 4) & 0xf) | (old[bx] << 4)) & 0xff
        old[0] = (((ch >> 4) & 0xf) | (old[0] << 4)) & 0xff
        out = [0] * 8
        for di in range(16):
            pick = NEWSHUFFLE[di + 0x100]
            nib = (copy[pick // 2] >> 4) & 0xf if pick & 1 else copy[pick // 2] & 0xf
            out[di // 2] |= (nib << 4) if di & 1 else nib
        copy = out
    return bytes(copy)


def stored(object_id, password):
    upper = bytes(c - 32 if 97 <= c <= 122 else c for c in password)
    return L.shuffle(object_id.to_bytes(4, 'big'), upper)


def change_body(object_id, key, otype, name, old_pw, new_pw):
    old, new = stored(object_id, old_pw), stored(object_id, new_pw)
    crypt = L.encrypt(key, old)
    # the C original rotates oldpwd[0..8) in place (sixteen nibble rotations restore it) and then works on oldpwd + 8 separately
    r1 = bytearray(old[:8]); n1 = new_password_block(r1, new[:8]); assert bytes(r1) == old[:8]
    r2 = bytearray(old[8:]); n2 = new_password_block(r2, new[8:]); assert bytes(r2) == old[8:]
    length = min(len(new_pw), 63)
    length = ((length ^ old[0] ^ old[1]) & 0x7f) | 0x40
    args = crypt + otype.to_bytes(2, 'big') + bytes([len(name)]) + name.encode() + bytes([length]) + n1 + n2
    return bytes([(len(args) + 1) >> 8, (len(args) + 1) & 255, 75]) + args


class ChangePassword(unittest.TestCase):
    def test_change_body(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'ncpchange-test'
        command = ['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   str(ROOT / 'tests/host/net/pointprint_ncpchange_test.c'), str(ROOT / 'apps/libprint/pointprint_ncp_login.c'), '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True, timeout=300)
        rng = random.Random(0x4e5750)
        cases = []
        for length in range(1, 70):
            new = bytes(rng.choice(list(range(33, 127))) for _ in range(length))
            old = bytes(rng.choice(list(range(33, 127))) for _ in range(rng.randrange(0, 40)))
            cases.append((rng.getrandbits(32) or 1, bytes(rng.getrandbits(8) for _ in range(8)), rng.choice([1, 3, 0x4400]), 'U' + 'x' * rng.randrange(0, 46), old, new))
        cases += [(1, bytes(8), 1, 'A', b'', b'n'), (0x01000102, bytes(range(8)), 1, 'ALICE', b'secret', b'newsecret'), (0x01000102, bytes(range(8)), 1, 'ALICE', b'SECRET', b'NEWSECRET'),
                  (0x7, bytes(range(8, 16)), 1, 'BOB', b'a' * 127, b'b' * 127), (0xffffffff, b'\xff' * 8, 1, 'N' * 47, b'x' * 31, b'y' * 63), (0xffffffff, b'\xff' * 8, 1, 'N' * 47, b'x' * 32, b'y' * 64)]
        lines = ''.join('%08x %s %04x %s %s %s\n' % (i, k.hex(), t, n, o.hex() or '-', p.hex()) for i, k, t, n, o, p in cases)
        run = subprocess.run([str(binary)], input=lines, capture_output=True, text=True, timeout=300)
        self.assertEqual(run.returncode, 0, run.stdout[-2000:] + run.stderr[-2000:])
        rows = run.stdout.splitlines()
        self.assertEqual(rows[-1], 'PASS NetWare change-password codec', rows[-3:])
        rows = rows[:-1]
        self.assertEqual(len(rows), len(cases))
        for (i, k, t, n, o, p), row in zip(cases, rows):
            self.assertEqual(row, change_body(i, k, t, n, o, p).hex(), (hex(i), k.hex(), n, o, p))
        print('PASS NetWare change-password body matches the independent port of ncp_change_login_passwd for %d cases' % len(cases), flush=True)


if __name__ == '__main__':
    unittest.main()
