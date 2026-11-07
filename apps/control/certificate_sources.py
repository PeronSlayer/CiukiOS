"""Shared production/host source inventory for certificate and key admission.

BearSSL is already pinned and licensed by the browser port. Use its portable
prime-curve/i31 implementations here too, without a browser-build dependency.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
CRYPTO = ['third_party/bearssl/src/' + name for name in (
    'codec/pemenc.c', 'codec/dec32le.c', 'codec/enc32le.c', 'hash/sha1.c', 'mac/hmac.c',
    'symcipher/aes_ct.c', 'symcipher/aes_ct_dec.c', 'symcipher/aes_ct_cbcdec.c',
    'symcipher/des_ct.c', 'symcipher/des_ct_cbcdec.c', 'symcipher/des_support.c',
    'codec/ccopy.c', 'x509/x509_decoder.c', 'x509/skey_decoder.c', 'codec/pemdec.c',
    'codec/dec32be.c', 'codec/enc32be.c', 'hash/sha2small.c',
    'ec/ec_prime_i31.c', 'ec/ec_secp256r1.c', 'ec/ec_secp384r1.c',
    'ec/ec_secp521r1.c', 'rsa/rsa_i31_modulus.c', 'rsa/rsa_i31_pkcs1_sign.c', 'rsa/rsa_i31_pkcs1_vrfy.c',
    'rsa/rsa_i31_priv.c', 'rsa/rsa_i31_pub.c', 'rsa/rsa_pkcs1_sig_pad.c', 'rsa/rsa_pkcs1_sig_unpad.c',
    'int/i32_div32.c')]
CRYPTO += [str(p.relative_to(ROOT)) for p in sorted((ROOT/'third_party/bearssl/src/int').glob('i31_*.c'))]
