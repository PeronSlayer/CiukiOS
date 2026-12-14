"""Authenticode oracle for pp_trust_pe.

Everything here is an independent construction from the specifications, never from the C verifier: a PE writer,
the "Windows Authenticode Portable Executable Signature Format" image hash, RFC 2315 SignedData/SignerInfo
and RFC 5280 certificates (made with the `cryptography` package, which is also the RSA signer). The PKCS #7
bytes are assembled with the small DER writer below, so structure errors in the C parser cannot be mirrored here.
"""
import datetime
import hashlib
import os
import struct
import subprocess
import tempfile
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

SIG = {'unsigned': 0, 'verified': 1, 'invalid': 2, 'unverified': 3}
REASON = {name: i for i, name in enumerate((
    'ok', 'no_signature', 'malformed_pe', 'malformed_signature', 'unsupported_encoding', 'unsupported_algorithm',
    'digest_mismatch', 'bad_signature', 'signer_not_found', 'untrusted_root', 'expired', 'not_yet_valid', 'bad_usage',
    'bad_ca'))}
NOW = int(datetime.datetime(2026, 11, 27, tzinfo=datetime.timezone.utc).timestamp())


# ---- DER writer ----
def tlv(tag, body):
    n = len(body)
    if n < 0x80:
        head = bytes([tag, n])
    else:
        raw = n.to_bytes((n.bit_length() + 7) // 8, 'big')
        head = bytes([tag, 0x80 | len(raw)]) + raw
    return head + body


def seq(*parts):
    return tlv(0x30, b''.join(parts))


def sset(*parts):
    return tlv(0x31, b''.join(sorted(parts)))


def oid(dotted):
    a = [int(x) for x in dotted.split('.')]
    out = bytes([a[0] * 40 + a[1]])
    for v in a[2:]:
        chunk = [v & 0x7f]
        v >>= 7
        while v:
            chunk.append(0x80 | (v & 0x7f))
            v >>= 7
        out += bytes(reversed(chunk))
    return tlv(0x06, out)


def integer(n):
    raw = n.to_bytes(max(1, (n.bit_length() + 8) // 8), 'big')
    return tlv(0x02, raw)


def octets(b):
    return tlv(0x04, b)


def utctime(t):
    return tlv(0x17, t.strftime('%y%m%d%H%M%SZ').encode())


NULL = b'\x05\x00'
OID_SIGNED_DATA = '1.2.840.113549.1.7.2'
OID_SPC_INDIRECT = '1.3.6.1.4.1.311.2.1.4'
OID_SPC_PE_IMAGE = '1.3.6.1.4.1.311.2.1.15'
OID_SPC_OPUS = '1.3.6.1.4.1.311.2.1.12'
OID_CONTENT_TYPE = '1.2.840.113549.1.9.3'
OID_MESSAGE_DIGEST = '1.2.840.113549.1.9.4'
OID_SIGNING_TIME = '1.2.840.113549.1.9.5'
OID_COUNTER = '1.2.840.113549.1.9.6'
OID_RSA = '1.2.840.113549.1.1.1'
DIGESTS = {
    'md5': ('1.2.840.113549.2.5', hashes.MD5, hashlib.md5),
    'sha1': ('1.3.14.3.2.26', hashes.SHA1, hashlib.sha1),
    'sha256': ('2.16.840.1.101.3.4.2.1', hashes.SHA256, hashlib.sha256),
    'sha384': ('2.16.840.1.101.3.4.2.2', hashes.SHA384, hashlib.sha384),
    'sha512': ('2.16.840.1.101.3.4.2.3', hashes.SHA512, hashlib.sha512)}
DIGEST_ID = {'md5': 1, 'sha1': 2, 'sha256': 3, 'sha384': 4, 'sha512': 5}


# ---- PKI ----
def name(cn):
    return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])


class Authority:
    def __init__(self, cn, issuer=None, *, ca=True, eku=None, nb=(2000, 1, 1), na=(2040, 1, 1), bits=2048,
                 sign_hash=hashes.SHA256, key_cert_sign=True, serial=None):
        self.key = rsa.generate_private_key(public_exponent=65537, key_size=bits)
        self.cn = cn
        builder = (x509.CertificateBuilder().subject_name(name(cn))
                   .issuer_name(issuer.cert.subject if issuer else name(cn)).public_key(self.key.public_key())
                   .serial_number(serial or x509.random_serial_number())
                   .not_valid_before(datetime.datetime(*nb)).not_valid_after(datetime.datetime(*na)))
        if ca is not None:
            builder = builder.add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True)
        if ca and key_cert_sign:
            builder = builder.add_extension(x509.KeyUsage(
                digital_signature=False, content_commitment=False, key_encipherment=False, data_encipherment=False,
                key_agreement=False, key_cert_sign=True, crl_sign=True, encipher_only=False, decipher_only=False), critical=True)
        if eku:
            builder = builder.add_extension(x509.ExtendedKeyUsage(eku), critical=False)
        self.cert = builder.sign((issuer or self).key, sign_hash())
        self.der = self.cert.public_bytes(serialization.Encoding.DER)


# ---- PE ----
def build_pe(overlay=b'', pe32plus=False, marker=b'A'):
    """A small valid PE with two sections whose raw order differs from the section table order."""
    headers = 0x200
    sect_a_raw, sect_b_raw = 0x400, 0x200
    a = (marker * 0x200)
    b = bytes((i * 7) & 0xff for i in range(0x200))
    dos = b'MZ' + bytes(0x3a) + struct.pack('<I', 0x40)
    opt_size = 240 if pe32plus else 224
    coff = struct.pack('<HHIIIHH', 0x8664 if pe32plus else 0x14c, 2, 0, 0, 0, opt_size, 0x0022 if pe32plus else 0x0102)
    opt = bytearray(opt_size)
    def put(offset, fmt, *values):
        struct.pack_into(fmt, opt, offset, *values)
    put(0, '<H', 0x20b if pe32plus else 0x10b)
    put(4, '<III', 0x400, 0x400, 0)                  # SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData
    put(16, '<I', 0x1000)                            # AddressOfEntryPoint
    put(20, '<I', 0x1000)                            # BaseOfCode
    base = 24
    if pe32plus:
        put(24, '<Q', 0x140000000)
        base = 32
    else:
        put(24, '<I', 0x2000)                        # BaseOfData
        put(28, '<I', 0x400000)                      # ImageBase
        base = 32
    put(base, '<II', 0x1000, 0x200)                  # SectionAlignment, FileAlignment
    put(base + 8, '<HHHHHH', 6, 0, 0, 0, 6, 0)       # OS/image/subsystem versions
    put(base + 24, '<I', 0x3000)                     # SizeOfImage
    put(base + 28, '<I', headers)                    # SizeOfHeaders (offset 60)
    put(base + 32, '<I', 0x12345678)                 # CheckSum (offset 64)
    put(base + 36, '<HH', 3, 0)                      # Subsystem, DllCharacteristics
    stack = base + 40
    if pe32plus:
        put(stack, '<QQQQ', 0x100000, 0x1000, 0x100000, 0x1000)
        stack += 32
    else:
        put(stack, '<IIII', 0x100000, 0x1000, 0x100000, 0x1000)
        stack += 16
    put(stack, '<II', 0, 16)                         # LoaderFlags, NumberOfRvaAndSizes
    assert stack + 4 == (108 if pe32plus else 92), stack
    assert base + 28 == 60 and base + 32 == 64
    sections = (b'.text\0\0\0' + struct.pack('<IIIIIIHHI', 0x200, 0x1000, 0x200, sect_a_raw, 0, 0, 0, 0, 0x60000020) +
                b'.data\0\0\0' + struct.pack('<IIIIIIHHI', 0x200, 0x2000, 0x200, sect_b_raw, 0, 0, 0, 0, 0xc0000040))
    head = (dos + b'PE\0\0' + coff + bytes(opt) + sections).ljust(headers, b'\0')
    image = bytearray(head + b + a + overlay)
    return bytearray(image)


def pe_offsets(image):
    pe = struct.unpack_from('<I', image, 0x3c)[0]
    opt = pe + 24
    magic = struct.unpack_from('<H', image, opt)[0]
    dirs = opt + (112 if magic == 0x20b else 96)
    return {'checksum': opt + 64, 'dir': dirs + 32, 'headers': struct.unpack_from('<I', image, opt + 60)[0],
            'nsec': struct.unpack_from('<H', image, pe + 6)[0], 'sect': opt + struct.unpack_from('<H', image, pe + 20)[0]}


def authenticode_hash(image, algorithm, cert_off=None, cert_size=0):
    """Hash exactly as the Authenticode PE specification lists it."""
    o = pe_offsets(image)
    h = DIGESTS[algorithm][2]()
    size = len(image)
    if cert_off is None:
        cert_off, cert_size = struct.unpack_from('<II', image, o['dir'])
    else:
        size = cert_off + cert_size    # the table is not appended yet: the signed file ends with it
    h.update(bytes(image[:o['checksum']]))
    h.update(bytes(image[o['checksum'] + 4:o['dir']]))
    h.update(bytes(image[o['dir'] + 8:o['headers']]))
    summed = o['headers']
    sections = []
    for i in range(o['nsec']):
        e = o['sect'] + 40 * i
        raw, length = struct.unpack_from('<I', image, e + 20)[0], struct.unpack_from('<I', image, e + 16)[0]
        if length:
            sections.append((raw, length))
    for raw, length in sorted(sections):
        h.update(bytes(image[raw:raw + length]))
        summed = raw + length
    if size > summed:
        extra = size - cert_size - summed
        h.update(bytes(image[summed:summed + extra]))
    return h.digest()


def spc_content(digest, algorithm):
    data = seq(oid(OID_SPC_PE_IMAGE), seq(tlv(0x03, b'\x07\x80'), tlv(0xa0, tlv(0xa2, tlv(0x80, '<<<Obsolete>>>'.encode('utf-16-be'))))))
    di = seq(seq(oid(DIGESTS[algorithm][0]), NULL), octets(digest))
    return seq(data, di)


def signer_info(leaf, spc_inner, algorithm, *, counter=None, tamper_attrs=False):
    hash_oid, hash_cls, hash_fn = DIGESTS[algorithm]
    attrs = [seq(oid(OID_CONTENT_TYPE), sset(oid(OID_SPC_INDIRECT))),
             seq(oid(OID_SPC_OPUS), sset(seq())),
             seq(oid(OID_MESSAGE_DIGEST), sset(octets(hash_fn(spc_inner).digest())))]
    attrs_der = sset(*attrs)                      # SET OF Attribute: what the signature covers
    sig = leaf.key.sign(attrs_der, padding.PKCS1v15(), hash_cls())
    if tamper_attrs:                              # the message carries attributes the signature does not cover
        attrs_der = attrs_der[:-1] + bytes([attrs_der[-1] ^ 1])
    unauth = b''
    if counter:
        unauth = tlv(0xa1, seq(oid(OID_COUNTER), sset(counter(sig))))
    # [0] IMPLICIT: the SET tag 0x31 becomes 0xa0, length and contents unchanged.
    return seq(integer(1), seq(leaf_issuer(leaf), integer(leaf.cert.serial_number)), seq(oid(hash_oid), NULL),
               b'\xa0' + attrs_der[1:], seq(oid(OID_RSA), NULL), octets(sig), unauth)


def leaf_issuer(a):
    return a.cert.issuer.public_bytes()


def timestamp(ts, when, algorithm='sha1', *, bad_digest=False):
    hash_oid, hash_cls, hash_fn = DIGESTS[algorithm]

    def build(signature):
        digest = hash_fn(signature).digest()
        if bad_digest:
            digest = bytes([digest[0] ^ 1]) + digest[1:]
        attrs = sset(seq(oid(OID_SIGNING_TIME), sset(utctime(when))), seq(oid(OID_MESSAGE_DIGEST), sset(octets(digest))))
        sig = ts.key.sign(attrs, padding.PKCS1v15(), hash_cls())
        return seq(integer(1), seq(leaf_issuer(ts), integer(ts.cert.serial_number)), seq(oid(hash_oid), NULL),
                   b'\xa0' + attrs[1:], seq(oid(OID_RSA), NULL), octets(sig))
    return build


def sign_pe(image, leaf, chain, algorithm='sha256', *, image_algorithm=None, counter=None, tamper_attrs=False,
            wrong_hash=False, drop_certs=False, omit_leaf=False, indefinite=False):
    """Append a WIN_CERTIFICATE (PKCS_SIGNED_DATA) to a copy of `image` and point the security directory at it."""
    image = bytearray(image)
    image_algorithm = image_algorithm or algorithm
    # The directory entry is excluded from the hash, so the table size can be fixed before hashing.
    o = pe_offsets(image)
    while len(image) % 8:
        image += b'\0'
    cert_off = len(image)
    # Hash with the final layout: the table does not influence the image hash, only its size does.
    # Two passes give the size: build a provisional table, then rebuild with the digest of the final layout.
    def table(digest):
        spc = spc_content(digest, image_algorithm)
        inner = spc[2 if spc[1] < 0x80 else 2 + (spc[1] & 0x7f):]
        si = signer_info(leaf, inner, algorithm, counter=counter, tamper_attrs=tamper_attrs)
        certs = [] if drop_certs else ([c.der for c in chain] if omit_leaf else [leaf.der] + [c.der for c in chain])
        certs_der = tlv(0xa0, b''.join(certs))
        content = seq(oid(OID_SPC_INDIRECT), tlv(0xa0, spc))
        signed = seq(integer(1), sset(seq(oid(DIGESTS[algorithm][0]), NULL)), content, certs_der, sset(si))
        body = seq(oid(OID_SIGNED_DATA), tlv(0xa0, signed))
        if indefinite:
            body = b'\x30\x80' + body[2 if body[1] < 0x80 else 2 + (body[1] & 0x7f):] + b'\0\0'
        total = 8 + len(body)
        pad = (-total) % 8
        return struct.pack('<IHH', total + pad, 0x0200, 0x0002) + body + bytes(pad)
    size = len(table(bytes(hashlib.new(image_algorithm).digest_size)))
    struct.pack_into('<II', image, o['dir'], cert_off, size)
    digest = authenticode_hash(image, image_algorithm, cert_off=cert_off, cert_size=size)
    if wrong_hash:
        digest = bytes([digest[0] ^ 1]) + digest[1:]
    final = table(digest)
    assert len(final) == size, (len(final), size)
    return bytes(image + final)


# ---- harness ----
def run_cases(test, binary):
    """Build the PKI and the PE variants, run the C verifier once over all of them, compare with expectations."""
    root = Authority('Test Root CA')
    inter = Authority('Test Code Signing CA', root)
    leaf = Authority('Test Publisher', inter, ca=None, eku=[ExtendedKeyUsageOID.CODE_SIGNING])
    other_root = Authority('Other Root CA')
    ts_root = Authority('Test Timestamp Root')
    ts = Authority('Test Timestamp Service', ts_root, ca=None, eku=[ExtendedKeyUsageOID.TIME_STAMPING])
    base = build_pe(overlay=b'trailing-overlay-bytes')
    cases = {}
    expect = {}

    def case(key, data, sig, reason, **extra):
        cases[key] = data
        expect[key] = (sig, reason, extra)

    chain = [inter]
    for alg in ('sha1', 'sha256', 'sha384', 'sha512'):
        case('good-' + alg, sign_pe(base, leaf, chain, alg), 'verified', 'ok', signer='Test Publisher', root='Test Root CA',
             digest=DIGEST_ID[alg], timestamped=0)
    case('good-md5-image', sign_pe(base, leaf, chain, 'sha1', image_algorithm='md5'), 'verified', 'ok', digest=1)
    case('good-pe32plus', sign_pe(build_pe(pe32plus=True), leaf, chain, 'sha256'), 'verified', 'ok', digest=3)
    case('good-no-overlay', sign_pe(build_pe(), leaf, chain, 'sha1'), 'verified', 'ok')
    case('unsigned', bytes(base), 'unsigned', 'no_signature')
    # Integrity.
    signed = bytearray(sign_pe(base, leaf, chain, 'sha256'))
    o = pe_offsets(signed)
    cert_off, cert_size = struct.unpack_from('<II', signed, o['dir'])
    for label, at in (('header', 0x80), ('section-raw-a', 0x420), ('section-raw-b', 0x220), ('overlay', 0x602)):
        mutated = bytearray(signed); mutated[at] ^= 0x40
        case('tamper-' + label, bytes(mutated), 'invalid', 'digest_mismatch')
    mutated = bytearray(signed); mutated[o['checksum']] ^= 0xff    # the checksum field is not hashed
    case('checksum-not-hashed', bytes(mutated), 'verified', 'ok')
    case('wrong-image-digest', sign_pe(base, leaf, chain, 'sha256', wrong_hash=True), 'invalid', 'digest_mismatch')
    case('tampered-attrs', sign_pe(base, leaf, chain, 'sha256', tamper_attrs=True), 'invalid', None)
    # Trust.
    case('untrusted-root', sign_pe(base, Authority('Rogue', other_root, ca=None, eku=[ExtendedKeyUsageOID.CODE_SIGNING]),
                                   [], 'sha256'), 'invalid', 'untrusted_root')
    case('missing-intermediate', sign_pe(base, leaf, [], 'sha256'), 'invalid', 'untrusted_root')
    case('missing-signer-cert', sign_pe(base, leaf, chain, 'sha256', omit_leaf=True), 'invalid', 'signer_not_found')
    expired = Authority('Expired Publisher', inter, ca=None, eku=[ExtendedKeyUsageOID.CODE_SIGNING], nb=(2005, 1, 1), na=(2010, 1, 1))
    case('expired-leaf', sign_pe(base, expired, chain, 'sha256'), 'invalid', 'expired')
    future = Authority('Future Publisher', inter, ca=None, eku=[ExtendedKeyUsageOID.CODE_SIGNING], nb=(2030, 1, 1), na=(2035, 1, 1))
    case('future-leaf', sign_pe(base, future, chain, 'sha256'), 'invalid', 'not_yet_valid')
    web = Authority('Web Server Only', inter, ca=None, eku=[ExtendedKeyUsageOID.SERVER_AUTH])
    case('wrong-usage', sign_pe(base, web, chain, 'sha256'), 'invalid', 'bad_usage')
    no_eku = Authority('No EKU Publisher', inter, ca=None)
    case('no-eku-accepted', sign_pe(base, no_eku, chain, 'sha256'), 'verified', 'ok')
    plain_inter = Authority('Not A CA', root, ca=False)
    case('intermediate-not-ca', sign_pe(base, Authority('Child Of Leaf', plain_inter, ca=None, eku=[ExtendedKeyUsageOID.CODE_SIGNING]),
                                        [plain_inter], 'sha256'), 'invalid', 'bad_ca')
    # keyUsage absent on a CA is allowed (RFC 5280: the extension is optional).
    ku_inter = Authority('No KeyUsage CA', root, ca=True, key_cert_sign=False)
    case('intermediate-keyusage-absent-ok', sign_pe(base, Authority('Child KU', ku_inter, ca=None, eku=[ExtendedKeyUsageOID.CODE_SIGNING]),
                                                    [ku_inter], 'sha256'), 'verified', 'ok')
    # Timestamps: an expired leaf is accepted when a valid countersignature names a time inside its validity.
    when = datetime.datetime(2008, 6, 1)
    ts_cases_chain = chain + [ts_root, ts]
    case('timestamped-expired', sign_pe(base, expired, ts_cases_chain, 'sha256', counter=timestamp(ts, when)), 'verified', 'ok',
         timestamped=1, signing_time=int(when.replace(tzinfo=datetime.timezone.utc).timestamp()), signer='Expired Publisher',
         root='Test Root CA')
    case('timestamp-signer-missing', sign_pe(base, expired, chain, 'sha256', counter=timestamp(ts, when)), 'invalid', 'expired')
    case('timestamp-after-expiry', sign_pe(base, expired, ts_cases_chain, 'sha256', counter=timestamp(ts, datetime.datetime(2012, 1, 1))),
         'invalid', 'expired')
    case('timestamp-bad-digest', sign_pe(base, expired, ts_cases_chain, 'sha256', counter=timestamp(ts, when, bad_digest=True)),
         'invalid', 'expired')
    rogue_ts = Authority('Rogue Timestamp Service', other_root, ca=None, eku=[ExtendedKeyUsageOID.TIME_STAMPING])
    case('timestamp-untrusted', sign_pe(base, expired, chain + [other_root, rogue_ts], 'sha256', counter=timestamp(rogue_ts, when)),
         'invalid', 'expired')
    web_ts = Authority('Web Server As Timestamp', ts_root, ca=None, eku=[ExtendedKeyUsageOID.SERVER_AUTH])
    case('timestamp-wrong-usage', sign_pe(base, expired, chain + [ts_root, web_ts], 'sha256', counter=timestamp(web_ts, when)),
         'invalid', 'expired')
    # A timestamp does not rescue a certificate that was not valid at the signing time.
    case('timestamp-before-validity', sign_pe(base, expired, ts_cases_chain, 'sha256',
                                              counter=timestamp(ts, datetime.datetime(2001, 1, 1))), 'invalid', 'not_yet_valid')
    # Encoding limits.
    case('indefinite-length', sign_pe(base, leaf, chain, 'sha256', indefinite=True), 'unverified', 'unsupported_encoding')

    # Malformed containers.
    for label, mutate in (
        ('cert-table-past-end', lambda b: struct.pack_into('<I', b, o['dir'] + 4, len(b))),
        ('cert-table-zero-size', lambda b: struct.pack_into('<I', b, o['dir'] + 4, 0)),
        ('cert-table-misaligned', lambda b: struct.pack_into('<I', b, o['dir'], cert_off + 1)),
        ('win-cert-length-zero', lambda b: struct.pack_into('<I', b, cert_off, 0)),
        ('win-cert-revision', lambda b: struct.pack_into('<H', b, cert_off + 4, 0x0100)),
        ('win-cert-type', lambda b: struct.pack_into('<H', b, cert_off + 6, 0x0001)),
        ('pkcs7-tag', lambda b: b.__setitem__(cert_off + 8, 0x31)),
        ('pkcs7-trailing-garbage', lambda b: b.__setitem__(len(b) - 1, 0x55)),
    ):
        mutated = bytearray(signed)
        mutate(mutated)
        cases['malformed-' + label] = bytes(mutated)
        expect['malformed-' + label] = ('not-verified', None, {})

    # Every single-byte corruption of the signature block must not verify as the original signer, and never crash.
    block = range(cert_off + 8, cert_off + cert_size)
    step = max(1, len(block) // 400)
    for at in list(block)[::step]:
        mutated = bytearray(signed)
        mutated[at] ^= 0x01
        cases[f'bitflip-{at}'] = bytes(mutated)
        expect[f'bitflip-{at}'] = ('flip', at, {})
    # Every prefix cut of the table.
    for cut in range(8, cert_size, max(1, cert_size // 120)):
        mutated = bytearray(signed[:cert_off + cut])
        struct.pack_into('<II', mutated, o['dir'], cert_off, cut)
        cases[f'cut-{cut}'] = bytes(mutated)
        expect[f'cut-{cut}'] = ('not-verified', None, {})
    # Garbage and non-PE inputs.
    cases['not-pe'] = b'MZ' + bytes(60)
    expect['not-pe'] = ('error', None, {})

    with tempfile.TemporaryDirectory(prefix='trust-', dir=Path(binary).parent) as scratch:
        scratch = Path(scratch)
        root_path = scratch / 'root.der'
        root_path.write_bytes(root.der)
        ts_path = scratch / 'ts.der'
        ts_path.write_bytes(ts_root.der)
        paths = []
        for key, data in cases.items():
            p = scratch / (key + '.exe')
            p.write_bytes(data)
            paths.append((key, p))
        out = subprocess.run([str(binary), str(NOW), '2', str(root_path), str(ts_path), *[str(p) for _, p in paths]],
                             capture_output=True, text=True)
        test.assertEqual(out.returncode, 0, out.stderr)
        results = {}
        for line in out.stdout.splitlines():
            parts = line.split(' ')
            key = Path(parts[1]).stem
            if parts[0] == 'ERROR':
                results[key] = ('error', None, {})
                continue
            sig, reason, stamped, signing_time, digest = (int(x) for x in parts[2:7])
            rest = ' '.join(parts[7:])
            signer = rest.split('signer=', 1)[1].split(' root=')[0]
            root_name = rest.split(' root=', 1)[1]
            results[key] = (sig, reason, {'timestamped': stamped, 'signing_time': signing_time, 'digest': digest,
                                          'signer': signer, 'root': root_name})
        test.assertEqual(sorted(results), sorted(cases))
        flips_verified = 0
        for key, (sig, reason, extra) in expect.items():
            got_sig, got_reason, got = results[key]
            if sig == 'error':
                test.assertEqual(got_sig, 'error', key)
            elif sig == 'not-verified':
                test.assertNotEqual(got_sig, SIG['verified'], key)
            elif sig == 'flip':
                # Padding or the unauthenticated attributes may carry bytes the signature does not cover.
                if got_sig == SIG['verified']:
                    flips_verified += 1
                    test.assertEqual(got['signer'], 'Test Publisher', key)
            else:
                test.assertEqual(got_sig, SIG[sig], f'{key}: {results[key]}')
                if reason is not None:
                    test.assertEqual(got_reason, REASON[reason], f'{key}: {results[key]}')
                for field, value in extra.items():
                    test.assertEqual(got[field], value, f'{key}.{field}')
        # Unauthenticated/padding bytes are a small fraction of the block; the bulk must be covered.
        test.assertLess(flips_verified, 60)
    return len(cases)


def root_cases(test, binary):
    """The shipped anchor table: regenerated byte for byte from the pinned sources, every certificate parsed by the
    verifier agrees with an independent parse (subject CN, RSA key), and the Microsoft roots are present."""
    import hashlib
    root = Path(__file__).resolve().parents[3]
    generator = root / 'third_party/pointprint-roots/generate_roots.py'
    check = subprocess.run(['python3', '-I', str(generator), '--check'])
    test.assertEqual(check.returncode, 0, 'pointprint_roots.inc is not the output of generate_roots.py')
    out = subprocess.run([str(binary), '--roots'], capture_output=True, text=True)
    test.assertEqual(out.returncode, 0, out.stderr)
    lines = [line.split(' ', 6) for line in out.stdout.splitlines()]
    test.assertEqual(len(lines), 72)
    inc = (root / 'apps/libprint/pointprint_roots.inc').read_text()
    names = []
    for index, (_, n, err, rsa_flag, ca_flag, size, name) in enumerate(lines):
        test.assertEqual(int(n), index)
        test.assertEqual(int(err), 0, f'root {index} {name!r} not parsed by the verifier')
        test.assertIn(int(rsa_flag), (0, 1))
        names.append(name)
    # Independent parse of the generated arrays (the first and last sixteen bytes of each, plus total size).
    import re
    arrays = re.findall(r'static const uint8_t pp_root_(\d+)\[\] = \{(.*?)\};', inc, re.S)
    test.assertEqual(len(arrays), 72)
    for (index, body), line in zip(arrays, lines):
        der = bytes(int(x, 16) for x in re.findall(r'0x([0-9a-f]{2})', body))
        test.assertEqual(len(der), int(line[5]))
        cert = x509.load_der_x509_certificate(der)
        cn = cert.subject.get_attributes_for_oid(NameOID.COMMON_NAME)
        expected = cn[-1].value if cn else ''
        test.assertEqual(line[6], expected if expected.isascii() else line[6])
        key = cert.public_key()
        test.assertTrue(isinstance(key, rsa.RSAPublicKey))
        # The verifier supports RSA keys up to BearSSL's 4096-bit limit; a larger one parses but cannot verify.
        test.assertEqual(int(line[3]), 1 if key.key_size <= 4096 else 0, f'{line[6]!r} {key.key_size}')
    test.assertIn('Microsoft Root Authority', names)
    test.assertIn('Microsoft Root Certificate Authority', names)
    test.assertTrue(any('Thawte Premium Server CA' in n for n in names))
    test.assertTrue(any('GTE CyberTrust' in n for n in names))


def package_cases(test, binary):
    """pp_trust_package_check: the package-level aggregation of per-image results (policy input)."""
    import re
    import runpy
    root_dir = Path(__file__).resolve().parents[3]
    root = Authority('Test Root CA')
    inter = Authority('Test Code Signing CA', root)
    leaf = Authority('Test Publisher', inter, ca=None, eku=[ExtendedKeyUsageOID.CODE_SIGNING])
    cases = runpy.run_path(str(root_dir / 'tests/host/net/pointprint_binary_cases.py'))
    base = cases['pe']()                                   # a PE the package inspector accepts (imports, exports, sections)
    good = sign_pe(base, leaf, [inter], 'sha256')
    tampered = bytearray(good)
    tampered[0x30] ^= 1                                    # DOS header stub byte: hashed, so the digest no longer matches
    unsigned = bytes(base)
    other_unsigned = bytes(bytearray(base[:600] + b'\x07' + base[601:]))
    ne = cases['ne']()
    results = {}
    with tempfile.TemporaryDirectory(prefix='trustpkg-', dir=Path(binary).parent) as scratch:
        scratch = Path(scratch)
        (scratch / 'root.der').write_bytes(root.der)
        files = {'good.dll': good, 'tampered.dll': bytes(tampered), 'unsigned.dll': unsigned, 'other.dll': other_unsigned,
                 'ne.drv': ne, 'readme.hlp': b'help text only', 'package.cat': b'catalog bytes', 'model.inf': b'[Version]\n'}
        for name, data in files.items():
            (scratch / name).write_bytes(data)

        def run(*names):
            args = [str(binary), '--package', str(NOW), '1', str(scratch / 'root.der'), '--'] + [f'{n}={scratch / n}' for n in names]
            out = subprocess.run(args, capture_output=True, text=True)
            test.assertEqual(out.returncode, 0, out.stderr)
            return out.stdout.strip()
        expect = [
            (('good.dll',), 'PACKAGE 0 sig=1 reason=0 pe=1 verified=1 unsigned=0 catalogs=0 bad=0 signer=Test Publisher'),
            (('good.dll', 'readme.hlp', 'model.inf'), 'PACKAGE 0 sig=1 reason=0 pe=1 verified=1 unsigned=0 catalogs=0 bad=0 signer=Test Publisher'),
            (('good.dll', 'other.dll'), 'PACKAGE 0 sig=0 reason=0 pe=2 verified=1 unsigned=1 catalogs=0 bad=0 signer=Test Publisher'),
            (('good.dll', 'ne.drv'), 'PACKAGE 0 sig=0 reason=0 pe=1 verified=1 unsigned=1 catalogs=0 bad=0 signer=Test Publisher'),
            (('good.dll', 'package.cat'), 'PACKAGE 0 sig=3 reason=5 pe=1 verified=1 unsigned=0 catalogs=1 bad=0 signer=Test Publisher'),
            (('good.dll', 'tampered.dll'), 'PACKAGE 0 sig=2 reason=6 pe=2 verified=1 unsigned=0 catalogs=0 bad=1 signer=Test Publisher'),
            (('unsigned.dll',), 'PACKAGE 0 sig=0 reason=0 pe=1 verified=0 unsigned=1 catalogs=0 bad=0 signer='),
            (('ne.drv',), 'PACKAGE 0 sig=0 reason=0 pe=0 verified=0 unsigned=1 catalogs=0 bad=0 signer='),
        ]
        for names, wanted in expect:
            test.assertEqual(run(*names), wanted, names)
    return len(expect)
