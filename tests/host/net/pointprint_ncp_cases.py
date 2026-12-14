"""Independent oracle for the NetWare NCP bindery codec (function 23, subfunctions 53/55/60/61).

Layouts from ncpfs 2.2.6-9 (Debian source, lib/ncplib.c sha256 fba8486f402211c3ba65386200a01e11020a989a848a812d74c0b9cae2efeb8f):
ncp_get_bindery_object_id (subfn 53: word-hl type, pstring name; reply 54 bytes: dword-hl id, word-hl type, 48-byte name),
NWScanObject (subfn 55: dword-hl last id, word-hl type, pstring pattern; reply id, type, name[48], flags@54, security@55,
has-properties@56), ncp_scan_property (subfn 60: word-hl type, pstring name, dword-hl last id, pstring pattern; reply
name[16], flags@16, security@17, dword-hl instance@18, value-available@22, more@23), NWReadPropertyValue (subfn 61: word-hl
type, pstring name, byte segment, pstring property; reply 128 bytes, more@128, flags@129). The body is preceded by a
big-endian length of (subfunction byte + arguments): fill_size() there stores packet_size - 3 with the 6-byte header offset.
This file never reads the C sources.
"""
import errno
import os
import struct
import subprocess


def pstr(s):
    return bytes([len(s)]) + s.encode()


def body(sub, args):
    return struct.pack('>H', 1 + len(args)) + bytes([sub]) + args


def req_get(t, n):
    return body(53, struct.pack('>H', t) + pstr(n))


def req_scan(last, t, p):
    return body(55, struct.pack('>IH', last, t) + pstr(p))


def req_scanprop(t, n, last, p):
    return body(60, struct.pack('>H', t) + pstr(n) + struct.pack('>I', last) + pstr(p))


def req_read(t, n, seg, p):
    return body(61, struct.pack('>H', t) + pstr(n) + bytes([seg]) + pstr(p))


def pad(s, n):
    return s.encode().ljust(n, b'\0')


def run_binary(binary, *args, env=None):
    out = subprocess.run([str(binary), *map(str, args)], capture_output=True, text=True, timeout=60,
                         env=dict(os.environ, **(env or {})))
    return out


def ncp_cases(test, binary):
    cases = 0

    def req(*args):
        out = run_binary(binary, 'req', *args)
        test.assertEqual(out.returncode, 0, out.stderr)
        n, _, data = out.stdout.strip().partition(' ')
        return int(n), data
    # A hand-computed anchor: length 6 = subfunction + type(2) + length byte + "PQ".
    test.assertEqual(req('get', 3, 'PQ'), (8, '0006350003025051'))
    test.assertEqual(req_get(3, 'PQ').hex(), '0006350003025051')
    for t in (1, 3, 7, 0xffff):
        for name in ('PQ', 'LASER_QUEUE', 'X' * 47):
            test.assertEqual(req('get', t, name), (len(req_get(t, name)), req_get(t, name).hex())); cases += 1
            for seg in (1, 2, 255):
                for prop in ('Q_DIRECTORY', 'P' * 15):
                    want = req_read(t, name, seg, prop)
                    test.assertEqual(req('read', t, name, seg, prop), (len(want), want.hex())); cases += 1
        for last in (0, 0x12345678, 0xffffffff):
            for pat in ('*', 'SRV?', 'A' * 47):
                want = req_scan(last, t, pat)
                test.assertEqual(req('scan', last, t, pat), (len(want), want.hex())); cases += 1
            for pat in ('*', 'Q_*', 'A' * 15):
                want = req_scanprop(t, 'PQ', last, pat)
                test.assertEqual(req('scanprop', t, 'PQ', last, pat), (len(want), want.hex())); cases += 1
    bad = [
        (('get', 3, 'X' * 48), -errno.ENAMETOOLONG), (('get', 3, 'a*b'), -errno.EINVAL), (('get', 3, 'a?b'), -errno.EINVAL),
        (('get', 3, 'a b'), -errno.EINVAL), (('read', 3, 'PQ', 0, 'P'), -errno.EINVAL), (('read', 3, 'PQ', 256, 'P'), -errno.EINVAL),
        (('read', 3, 'PQ', 1, 'P' * 16), -errno.ENAMETOOLONG), (('read', 3, 'PQ', 1, 'P*'), -errno.EINVAL),
        (('scan', 0, 3, 'A' * 48), -errno.ENAMETOOLONG), (('scanprop', 3, 'PQ', 0, 'A' * 16), -errno.ENAMETOOLONG),
        (('scan', 0, 3, 'caf\xe9'), -errno.EINVAL)]
    for args, want in bad:
        test.assertEqual(req(*args)[0], want, args); cases += 1
    # Replies.
    def rep(kind, data):
        out = run_binary(binary, 'rep', kind, data.hex() if isinstance(data, bytes) else data)
        test.assertEqual(out.returncode, 0, out.stderr)
        return out.stdout.strip()
    obj = struct.pack('>IH', 0x0100002a, 3) + pad('LASER_QUEUE', 48)
    test.assertEqual(rep('get', obj), '0 0100002a 0003 LASER_QUEUE 0 0 0'); cases += 1
    test.assertEqual(rep('get', obj + b'extra'), '0 0100002a 0003 LASER_QUEUE 0 0 0'); cases += 1
    for cut in (0, 1, 53):
        test.assertTrue(rep('get', obj[:cut]).startswith(f'{-errno.EMSGSIZE} '), cut); cases += 1
    scan = obj + bytes([2, 0x31, 1])
    test.assertEqual(rep('scan', scan), '0 0100002a 0003 LASER_QUEUE 2 49 1'); cases += 1
    test.assertTrue(rep('scan', obj + bytes([0, 0, 2])).startswith(f'{-errno.EPROTO} ')); cases += 1
    test.assertTrue(rep('scan', obj[:6] + pad('', 48) + bytes([0, 0, 0])).startswith(f'{-errno.EPROTO} ')); cases += 1
    test.assertTrue(rep('scan', obj[:6] + b'A' * 48 + bytes([0, 0, 0])).startswith(f'{-errno.EPROTO} ')); cases += 1
    test.assertTrue(rep('scan', obj[:6] + b'AB\0C' + b'\0' * 44 + bytes([0, 0, 0])).startswith(f'{-errno.EPROTO} ')); cases += 1
    test.assertTrue(rep('scan', obj[:6] + b'A\x01B' + b'\0' * 45 + bytes([0, 0, 0])).startswith(f'{-errno.EPROTO} ')); cases += 1
    prop = pad('Q_DIRECTORY', 16) + bytes([1, 0x31]) + struct.pack('>I', 0xdeadbeef) + bytes([1, 0])
    test.assertEqual(rep('prop', prop), '0 Q_DIRECTORY 1 49 deadbeef 1 0'); cases += 1
    test.assertTrue(rep('prop', prop[:23]).startswith(f'{-errno.EMSGSIZE} ')); cases += 1
    test.assertTrue(rep('prop', pad('', 16) + prop[16:]).startswith(f'{-errno.EPROTO} ')); cases += 1
    seg = bytes(range(128)) + bytes([1, 0x40])
    test.assertEqual(rep('seg', seg), f'0 {bytes(range(128)).hex()} 1 64'); cases += 1
    test.assertTrue(rep('seg', seg[:129]).startswith(f'{-errno.EMSGSIZE} ')); cases += 1

    # Queue job calls (subfunctions 121 and 127). Layouts: Ralf Brown's Interrupt List (Int 21/AX=F217h/SF=79h, Table 02210
    # NetWare v3.11+ job structure, 280 bytes) and ncpfs 2.2.6 lib/queue.c (queue id hi-lo, job number lo-hi, 78-byte reply).
    def job_create(queue, desc, record=b''):
        out = run_binary(binary, 'job', 'create', queue, desc if desc else '', record.ljust(152, b'\0').hex())
        test.assertEqual(out.returncode, 0, out.stderr)
        n, _, data = out.stdout.strip().partition(' ')
        return int(n), data

    def oracle_create(queue, desc, record=b''):
        entry = bytearray(280)
        entry[0x16:0x1a] = b'\xff' * 4          # target server: any
        entry[0x1a:0x20] = b'\xff' * 6          # execution time: first opportunity
        entry[0x4e:0x4e + len(desc)] = desc.encode()
        entry[0x80:0x80 + len(record)] = record
        return body(121, struct.pack('>I', queue) + bytes(entry))
    for queue in (1, 0x0100002a, 0xffffffff):
        for desc, record in (('', b''), ('Test page', b''), ('D' * 49, bytes(range(152)))):
            want = oracle_create(queue, desc, record)
            test.assertEqual(len(want), 287)
            test.assertEqual(job_create(queue, desc, record), (287, want.hex())); cases += 1
    test.assertEqual(oracle_create(0x0100002a, 'Test page')[:9].hex(), '011d790100002a000000'[:18]); cases += 1   # length 285, subfunction 121, queue id
    for args in ((0, 'x'), (1, 'bad\x01name')):
        test.assertEqual(job_create(*args)[0], -errno.EINVAL, args); cases += 1
    def job_close(queue, number):
        out = run_binary(binary, 'job', 'close', queue, number, 'x', 'x')
        test.assertEqual(out.returncode, 0, out.stderr)
        n, _, data = out.stdout.strip().partition(' ')
        return int(n), data
    for queue, number in ((1, 1), (0x0100002a, 999), (0xffffffff, 0x01020304)):
        want = body(127, struct.pack('>I', queue) + struct.pack('<I', number))
        test.assertEqual(job_close(queue, number), (len(want), want.hex())); cases += 1
    test.assertEqual(job_close(0x0100002a, 0x00000203)[1], '00097f0100002a' + '03020000'); cases += 1
    test.assertEqual(job_close(0, 1)[0], -errno.EINVAL); test.assertEqual(job_close(1, 0)[0], -errno.EINVAL); cases += 2
    reply = bytearray(78)
    reply[0x20:0x26] = bytes([26, 11, 28, 10, 30, 0]); struct.pack_into('<I', reply, 0x26, 777); reply[0x2c:0x2e] = b'\x00\x01'
    reply[0x2e:0x30] = b'\x00\x00'; reply[0x30:0x30 + 8] = b'Q0000777'; reply[0x3e:0x42] = bytes([9, 8, 7, 6]); reply[0x42:0x46] = bytes([1, 0, 0, 0])
    def job_rep(data):
        out = run_binary(binary, 'job', 'rep', data.hex(), 'x', 'x')
        test.assertEqual(out.returncode, 0, out.stderr)
        return out.stdout.strip()
    test.assertEqual(job_rep(bytes(reply)), '0 777 1a0b1c0a1e00 0001 0000 Q0000777 09080706 01000000'); cases += 1
    test.assertEqual(job_rep(bytes(reply) + b'tail').split(' ')[:2], ['0', '777']); cases += 1
    test.assertTrue(job_rep(bytes(reply[:77])).startswith(f'{-errno.EMSGSIZE} ')); cases += 1
    zero = bytearray(reply); zero[0x26:0x2a] = bytes(4)
    test.assertTrue(job_rep(bytes(zero)).startswith(f'{-errno.EPROTO} ')); cases += 1
    unterminated = bytearray(reply); unterminated[0x30:0x3e] = b'A' * 14
    test.assertTrue(job_rep(bytes(unterminated)).startswith(f'{-errno.EPROTO} ')); cases += 1

    # Whole-value assembly.
    def value(t, name, prop, cap, replies, env=None):
        out = run_binary(binary, 'value', t, name, prop, cap, *[r.hex() for r in replies], env=env)
        test.assertEqual(out.returncode, 0, out.stderr)
        parts = out.stdout.strip().split(' ')
        return int(parts[0]), int(parts[1]), int(parts[2]), parts[3] if len(parts) > 3 else '', parts[4] if len(parts) > 4 else ''
    seg1 = bytes([0x41]) * 128 + bytes([1, 0]); seg2 = bytes([0x42]) * 128 + bytes([1, 0]); seg3 = bytes([0x43]) * 128 + bytes([0, 0])
    e, n, calls, data, last = value(3, 'PQ', 'Q_DIRECTORY', 512, [seg1, seg2, seg3]); cases += 1
    test.assertEqual((e, n, calls, data, last), (0, 384, 3, (seg1[:128] + seg2[:128] + seg3[:128]).hex(), req_read(3, 'PQ', 3, 'Q_DIRECTORY').hex()))
    e, n, calls, data, last = value(3, 'PQ', 'Q_DIRECTORY', 128, [seg3]); cases += 1
    test.assertEqual((e, n, calls), (0, 128, 1))
    e, n, calls, data, last = value(3, 'PQ', 'Q_DIRECTORY', 256, [seg1, seg2, seg3]); cases += 1
    test.assertEqual((e, n, data), (-errno.ENOSPC, 0, ''))
    e, n, calls, *_ = value(3, 'PQ', 'Q_DIRECTORY', 512, [seg1, seg2, seg3], env={'NCP_ERROR_AT': '2'}); cases += 1
    test.assertEqual((e, n, calls), (-errno.ENOENT, 0, 2))
    e, n, calls, *_ = value(3, 'PQ', 'Q_DIRECTORY', 512, [seg1, seg2, seg3], env={'NCP_POLL_FAIL_AT': '2'}); cases += 1
    test.assertEqual((e, n, calls), (-errno.ECANCELED, 0, 1))
    e, n, calls, *_ = value(3, 'PQ', 'Q_DIRECTORY', 512, [seg1[:100]]); cases += 1
    test.assertEqual((e, n, calls), (-errno.EMSGSIZE, 0, 1))
    e, n, calls, *_ = value(3, 'PQ', 'Q_DIRECTORY', 8192, [seg1]); cases += 1       # the server never stops saying "more"
    test.assertEqual((e, n, calls), (-errno.E2BIG, 0, 32))
    e, n, calls, *_ = value(3, 'X' * 48, 'Q_DIRECTORY', 512, [seg3]); cases += 1
    test.assertEqual((e, calls), (-errno.ENAMETOOLONG, 0))
    return cases
