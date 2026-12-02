#!/usr/bin/env python3
"""Sealed SYSTEM Point and Print installer broker (fx-pointprint continuation 17): /System/Services/printbroker."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/apps/printbroker'
SDK = ROOT / 'build/tools/ciuki-sdk'
# The kernel's fixed role image (security_role_image, CIUKI_SECURITY_ROLE_PRINT) and its SYSTEM-only store directory
# (the SEALED /System/PrintDrivers of user-security-kernel.md: only this service writes there).
IMAGE_PATH = '/System/Services/printbroker'
STORE_DIRECTORY = '/System/PrintDrivers'
SERVICE_SOURCES = ('server.c', 'registry_w32r.c', 'main.c')
SHARED_SOURCES = ('apps/accounts/kernel_sys_ciuki.c', 'src/kernel/lib/sha256.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c') + tuple(
    'apps/libprint/pointprint_' + name + '.c' for name in
    ('service', 'broker', 'install', 'registry', 'roots', 'trust', 'store', 'stage', 'package', 'package_stage', 'binary')) + (
    'apps/libprint/pointprint.c',)
BEARSSL = tuple('third_party/bearssl/src/' + n for n in (
    'rsa/rsa_i31_pkcs1_vrfy.c', 'rsa/rsa_i31_pub.c', 'rsa/rsa_pkcs1_sig_unpad.c',
    'int/i31_add.c', 'int/i31_bitlen.c', 'int/i31_decmod.c', 'int/i31_decode.c', 'int/i31_decred.c',
    'int/i31_encode.c', 'int/i31_fmont.c', 'int/i31_iszero.c', 'int/i31_modpow.c', 'int/i31_montmul.c',
    'int/i31_mulacc.c', 'int/i31_muladd.c', 'int/i31_ninv31.c', 'int/i31_reduce.c', 'int/i31_rshift.c',
    'int/i31_sub.c', 'int/i31_tmont.c', 'int/i32_div32.c', 'int/i31_modpow2.c', 'hash/md5.c', 'hash/sha1.c',
    'hash/sha2small.c', 'hash/sha2big.c', 'codec/dec32be.c', 'codec/dec32le.c', 'codec/enc32be.c', 'codec/enc32le.c',
    'codec/dec64be.c', 'codec/enc64be.c', 'codec/ccopy.c', 'int/i31_moddiv.c'))
CFLAGS = ['-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-implicit-fallthrough',
          '-Wframe-larger-than=4096', '-DHAVE_INTTYPES_H=1']


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def inputs():
    paths = [p for p in (ROOT / 'apps/printbroker').iterdir() if p.is_file() and p.suffix in ('.c', '.h', '.py')]
    paths += [ROOT / p for p in SHARED_SOURCES + BEARSSL]
    paths += [p for p in (ROOT / 'apps/libprint').glob('pointprint*.h')]
    paths += [ROOT / 'apps/libprint/pointprint_roots.inc', ROOT / 'apps/accounts/kernel_sys.h', ROOT / 'apps/accounts/account_rules.h',
              ROOT / 'sdk/libreg/transport.h', ROOT / 'sdk/private/registry_protocol.h', ROOT / 'sdk/win32/include/w32/server.h',
              ROOT / 'src/kernel/include/ciuki/abi.h', ROOT / 'src/kernel/include/ciuki/sha256.h', SDK / 'manifest.json']
    return {str(p.relative_to(ROOT)): digest(p) for p in sorted(set(paths))}


def command():
    bear = ROOT / 'third_party/bearssl'
    sources = [str(ROOT / 'apps/printbroker' / s) for s in SERVICE_SOURCES]
    sources += [str(ROOT / s) for s in SHARED_SOURCES + BEARSSL]
    # The registry transport comes from libreg (-lreg); the SDK headers precede the kernel-only declarations (as the registry
    # broker's build). The SDK is regenerated from this tree's abi.h, which carries this service's numbers.
    return [str(SDK / 'bin/ciuki-cc'), *CFLAGS, '-ffunction-sections', '-fdata-sections',
            '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'apps/accounts'), '-I' + str(ROOT / 'sdk/libreg'),
            '-I' + str(bear / 'inc'), '-I' + str(bear / 'src'),
            '-idirafter' + str(ROOT / 'src/kernel/include'), *sources, '-lreg', '-o', str(OUT / 'printbroker')]


def validate_payloads():
    module('printbroker_sdk_validator', ROOT / 'apps/lua/build_lua.py').validate_sdk()
    record = json.loads((OUT / 'manifest.json').read_text())
    if record['inputs'] != inputs():
        raise ValueError('stale print broker payload; run make apps')
    for name, expected in record['files'].items():
        if digest(OUT / name) != expected:
            raise ValueError('print broker payload changed: ' + name)
    actual = module('printbroker_elf_check', ROOT / 'sdk/tests/check_sdk.py').inspect(OUT / 'printbroker')
    if actual != record['elf']:
        raise ValueError('print broker ELF evidence mismatch')
    return record


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    expected = inputs()
    try:
        record = validate_payloads()
        print('[printbroker] inputs and output hashes unchanged')
        return record
    except (ValueError, OSError, KeyError):
        pass
    cmd = command()
    subprocess.run(cmd, check=True, cwd=ROOT)
    evidence = module('printbroker_elf_build', ROOT / 'sdk/tests/check_sdk.py').inspect(OUT / 'printbroker')
    record = {'inputs': expected, 'files': {'printbroker': digest(OUT / 'printbroker')}, 'elf': evidence,
              'image_path': IMAGE_PATH, 'store_directory': STORE_DIRECTORY,
              'command': cmd, 'guest_qualification': 'not_run'}
    (OUT / 'manifest.json').write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
    return record


def image_payloads():
    record = validate_payloads()
    sources = {IMAGE_PATH: OUT / 'printbroker'}
    directories = {'/System', '/System/Services', STORE_DIRECTORY}
    return sources, directories, {'manifest_sha256': digest(OUT / 'manifest.json'), 'elf': record['elf'], 'image_path': IMAGE_PATH}


if __name__ == '__main__':
    build()
