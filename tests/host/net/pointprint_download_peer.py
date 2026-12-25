"""Authored Win9x listing + NT/LANMAN disk peers for real download codecs.

Not a credential, router, installation or downloaded-driver execution oracle.
"""
# SPDX-License-Identifier: MIT
import os
import select
import struct
import subprocess
import tempfile
from pathlib import Path


def download_case(test, binary, output, rap_listing, *, dialect='nt', fault='ok', error=0, source=None, driver_listing=None):
    files = {'unidrv.dll': b'Authored driver file, not executable\0' * 1100,
             'model.drv': bytes(range(256)) * 35, 'unihelp.hlp': b'Authored help\0', 'extra.dat': b''}
    with tempfile.TemporaryDirectory(dir=output) as directory:
        command = [str(binary), str(Path(directory).resolve()), str(-error), dialect, fault]
        process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
        streams = [bytearray(), bytearray()]
        listings = opens = closes = reads = queries = 0
        current = None
        offset_zero = 0
        rpc_pending = bytearray()
        rpc_query = 0
        pipe_open = False
        handle = bytes.fromhex('000000000102030405060708090a0b0c0d0e0f10')
        ndr = bytes.fromhex('045d888aeb1cc9119fe808002b10486002000000')

        def exact(n):
            data = b''
            while len(data) < n:
                test.assertTrue(select.select([process.stdout], [], [], 10)[0], 'download peer timeout')
                part = os.read(process.stdout.fileno(), n - len(data))
                if not part:
                    test.assertFalse(data, 'truncated tagged write')
                    return None
                data += part
            return data

        def transaction(params, data):
            words = bytearray(20)
            struct.pack_into('<HH', words, 0, len(params), len(data))
            struct.pack_into('<HH', words, 6, len(params), 55 if params else 0)
            struct.pack_into('<HH', words, 12, len(data), 55 + len(params) if data else 0)
            return 10, words, params + data

        def spoolss(q):
            nonlocal listings, rpc_query, pipe_open
            command = q[4]
            if command == 0xa2:
                test.assertFalse(pipe_open)
                test.assertIn(b'\\spoolss\0', q)
                pipe_open = True; listings += 1; rpc_query = 0
                words = bytearray(68); struct.pack_into('<H', words, 5, 90)
                return 34, words, b''
            test.assertTrue(pipe_open)
            if command == 0x25:
                test.assertEqual(q[59:65], b'\x02\0\x01\0Z\0')
                return transaction(b'', b'')
            if command == 0x2f:
                test.assertEqual(struct.unpack_from('<H', q, 37)[0], 90)
                n, at = struct.unpack_from('<HH', q, 53)
                pdu = q[at:at+n]
                test.assertEqual(len(pdu), n)
                test.assertEqual(struct.unpack_from('<H', pdu, 8)[0], n)
                call_id = struct.unpack_from('<I', pdu, 12)[0]
                if pdu[2] == 11:
                    test.assertEqual(pdu[32:52], bytes.fromhex('785634123412cdabef000123456789ab01000000'))
                    test.assertEqual(pdu[52:72], ndr)
                    body = struct.pack('<HHIH', 4280, 4280, 0, 0) + bytes(2) + struct.pack('<IHH', 1, 0, 0) + ndr
                    response_type = 12
                else:
                    test.assertEqual((pdu[2], pdu[3]), (0, 3))
                    op = struct.unpack_from('<H', pdu, 22)[0]
                    stub = pdu[24:]
                    response_type = 2
                    if op == 1:
                        target = '\\\\win98\\LASER\0'.encode('utf-16le')
                        test.assertIn(target, stub)
                        test.assertEqual(stub[-4:], struct.pack('<I', 8))
                        body = handle + bytes(4)
                    elif op == 11:
                        rpc_query += 1
                        test.assertEqual(stub[:20], handle)
                        test.assertIn('Windows 4.0\0'.encode('utf-16le'), stub)
                        info = driver_listing()
                        if fault == 'listing-change' and listings == 3:
                            info = info.replace('Printer'.encode('utf-16le'), 'Printeq'.encode('utf-16le'))
                        if rpc_query == 1:
                            test.assertEqual(stub[-8:], bytes(8))
                            body = struct.pack('<III', 0, len(info), 122)
                        else:
                            test.assertEqual(rpc_query, 2)
                            offered = (len(info) + 3) & ~3
                            test.assertEqual(stub[-4:], struct.pack('<I', offered))
                            body = struct.pack('<II', 0x20004, offered) + info + bytes(offered-len(info)) + struct.pack('<II', len(info), 0)
                    elif op == 29:
                        test.assertEqual(stub, handle)
                        body = bytes(24)
                    else: test.fail(f'unexpected spoolss operation {op}')
                    body = struct.pack('<IHBB', 0, 0, 0, 0) + body
                rpc_pending.extend(struct.pack('<BBBB4sHHI', 5, 0, response_type, 3, b'\x10\0\0\0',
                                               16 + len(body), 0, call_id) + body)
                words = bytearray(12); struct.pack_into('<H', words, 4, n)
                return 6, words, b''
            if command == 0x2e:
                test.assertEqual(struct.unpack_from('<H', q, 37)[0], 90)
                n = min(struct.unpack_from('<H', q, 43)[0], 17, len(rpc_pending))
                body = rpc_pending[:n]; del rpc_pending[:n]
                words = bytearray(24); struct.pack_into('<HH', words, 10, n, 59)
                return 12, words, body
            test.assertEqual(command, 4)
            test.assertEqual(struct.unpack_from('<H', q, 33)[0], 90)
            test.assertFalse(rpc_pending)
            pipe_open = False
            return 0, b'', b''

        def respond(lane, q):
            nonlocal listings, opens, closes, reads, queries, current, offset_zero
            test.assertEqual(q[:4], b'\xffSMB')
            test.assertEqual(struct.unpack_from('<HHH', q, 24), (88, 1, 44) if lane else (77, 1, 33))
            reply = bytearray(q[:32]); reply[9] |= 0x80
            command = q[4]
            code = 0
            if lane == 0 and driver_listing:
                wc, words, body = spoolss(q)
            elif lane == 0:
                test.assertEqual(command, 0x25)
                at, n = struct.unpack_from('<HH', q, 53)[0], struct.unpack_from('<H', q, 51)[0]
                test.assertEqual(q[at:at+n], struct.pack('<H', 70) + b'zWrLh\0WzzzzzzzzN\0LASER\0' + struct.pack('<HH', 52, 65535) + b'z\0')
                listings += 1
                args = {'source': source} if source else {}
                payload = rap_listing(**args)
                if listings == 3 and fault == 'listing-change':
                    payload = rap_listing(source=r'\\other\PRINTER$')
                wc, words, body = transaction(payload[:6], payload[6:])
            elif command in (0xa2, 0x2d):
                test.assertIsNone(current)
                test.assertEqual(command, 0x2d if dialect == 'lanman' else 0xa2)
                if command == 0xa2:
                    test.assertEqual(struct.unpack_from('<I', q, 48)[0], 0x80000000)  # read-only
                    test.assertEqual(struct.unpack_from('<III', q, 64), (1, 1, 0x40))  # share-read, FILE_OPEN
                    start = 35 + 48
                else:
                    test.assertEqual(struct.unpack_from('<H', q, 39)[0], 0x20)  # deny write
                    test.assertEqual(struct.unpack_from('<H', q, 49)[0], 1)  # existing, never create
                    start = 35 + 30
                path = q[start:].split(b'\0', 1)[0].decode('ascii')
                prefix = '\\win40\\0\\' if driver_listing or (source and 'print$' in source) else '\\'
                test.assertTrue(path.startswith(prefix), path)
                name = path[len(prefix):]
                test.assertIn(name, files)
                test.assertNotIn('\\', name)
                current, offset_zero = name, 0
                opens += 1
                if command == 0xa2:
                    wc, words = 34, bytearray(68)
                    struct.pack_into('<H', words, 5, 91)
                    struct.pack_into('<I', words, 43, 0x80)
                    struct.pack_into('<QQ', words, 47, len(files[name]), len(files[name]))
                else:
                    wc, words = 15, bytearray(30)
                    struct.pack_into('<H', words, 4, 91)
                    struct.pack_into('<I', words, 12, len(files[name]))
                body = b''
                if fault == 'missing' and name == 'unihelp.hlp':
                    code, current = 2, None
            elif command == 0x32:
                test.assertIsNotNone(current)
                test.assertEqual(struct.unpack_from('<H', q, 61)[0], 7)  # by FID, never path
                at, n = struct.unpack_from('<H', q, 53)[0], struct.unpack_from('<H', q, 51)[0]
                test.assertEqual(n, 4)
                test.assertEqual(q[at:at+n], struct.pack('<HH', 91, 1 if dialect == 'lanman' else 0x107))
                queries += 1
                size = len(files[current])
                stamp = 0x12344ab1 if dialect == 'lanman' else 0x01bde00012345678
                if fault == 'size-change' and offset_zero: size += 1
                if fault == 'stamp-change' and offset_zero: stamp += 1
                if fault == 'oversize': size = 8 * 1024 * 1024 + 1
                attributes = 0x80
                if fault == 'directory': attributes = 0x10
                if fault == 'reparse': attributes = 0x400
                if dialect != 'lanman':
                    data = bytearray(72)
                    # Access time changes on every inspect and must not
                    # invalidate an otherwise stable file.
                    struct.pack_into('<Q', data, 8, queries)
                    struct.pack_into('<Q', data, 16, stamp)
                    struct.pack_into('<I', data, 32, attributes)
                    struct.pack_into('<QQ', data, 40, size, size)
                    if fault == 'delete-pending': data[60] = 1
                    if fault == 'invalid-boolean': data[61] = 3
                    if fault == 'name-length': struct.pack_into('<I', data, 68, 2)
                else:
                    data = bytearray(22)
                    struct.pack_into('<IIIH', data, 8, stamp, size, size, attributes)
                if fault == 'short-info': data = data[:-1]
                wc, words, body = transaction(b'\0\0', data)
                if fault == 'unsupported-info': code = 124
            elif command == 0x2e:
                test.assertIsNotNone(current)
                test.assertEqual(struct.unpack_from('<H', q, 37)[0], 91)
                offset, n = struct.unpack_from('<IH', q, 39)
                if offset == 0: offset_zero += 1
                data = files[current][offset:offset + min(n, 3001)]
                if fault == 'mutation' and offset_zero >= 2 and data:
                    data = bytes([data[0] ^ 1]) + data[1:]
                if fault == 'short-file': data = b''
                wc, words, body = 12, bytearray(24), data
                struct.pack_into('<HH', words, 10, len(data), 59)
                reads += 1
            elif command == 4:
                test.assertIsNotNone(current)
                test.assertEqual(struct.unpack_from('<H', q, 33)[0], 91)
                closes += 1
                wc, words, body = 0, b'', b''
                if fault == 'close-denied': code = 5
                else: current = None
            else:
                test.fail(f'unexpected disk command {command:#x}')
            if code:
                reply[5] = 1
                struct.pack_into('<H', reply, 7, code)
            reply += bytes([wc]) + words + struct.pack('<H', len(body)) + body
            process.stdin.write(b'\0' + len(reply).to_bytes(3, 'big') + reply)

        try:
            while True:
                tag = exact(3)
                if tag is None: break
                lane, size = tag[0], int.from_bytes(tag[1:], 'little')
                test.assertIn(lane, (0, 1))
                streams[lane].extend(exact(size))
                stream = streams[lane]
                if len(stream) >= 4:
                    length = int.from_bytes(stream[1:4], 'big')
                    test.assertLessEqual(len(stream), length + 4)
                    if len(stream) == length + 4:
                        request = bytes(stream[4:]); stream.clear(); respond(lane, request)
            result = process.wait(timeout=10)
            stderr = process.stderr.read().decode()
            test.assertEqual(result, 0, stderr)
            test.assertFalse(any(streams))
            if not error:
                test.assertEqual((listings, opens, closes), (3, 4, 4))
                test.assertGreater(reads, 10)
                stage = Path(next(line[7:] for line in stderr.splitlines() if line.startswith('STAGED ')))
                for name, content in files.items():
                    test.assertEqual((stage / name).read_bytes(), content)
                test.assertEqual(sorted(p.name for p in stage.iterdir()), sorted([*files, 'manifest.pp']))
            else:
                test.assertEqual(list(Path(directory).iterdir()), [])
                if fault in ('share-denied', 'alias-client'):
                    test.assertEqual((opens, closes), (0, 0))
                elif fault in ('short-info', 'invalid-boolean', 'name-length'):
                    # Malformed responses poison only the independent
                    # disk transport; its lease runs down the held FID.
                    test.assertEqual((opens, closes), (1, 0))
                elif fault == 'close-denied':
                    test.assertEqual((opens, closes), (1, 2))
                else:
                    test.assertEqual(opens, closes + (fault == 'missing'))
        finally:
            if process.poll() is None: process.kill(); process.wait()
            for pipe in (process.stdin, process.stdout, process.stderr): pipe.close()
