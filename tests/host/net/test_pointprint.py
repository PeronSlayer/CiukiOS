"""fx-pointprint components. These are not the complete P1-P8 acceptance suite.

Independently authored DRIVER_INFO_3/RAP bytes and filesystem copy failures.
No H1 adapter, vendor execution, QEMU, or whole-image build.
"""
# SPDX-License-Identifier: MIT
import errno
import hashlib
import os
import select
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
# The authored helper family uses sibling imports in both direct/discovery
# runs and the dotted unittest invocation used by the complete host sweep.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from pointprint_download_peer import download_case

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pointprint'
CAB_SOURCES = ['apps/libprint/pointprint_cab.c', 'sdk/win32/lz32/mspack/lzxd.c', 'apps/libprint/pointprint_kwaj.c',
               'sdk/win32/lz32/mspack/kwajd.c', 'sdk/win32/lz32/mspack/lzssd.c', 'sdk/win32/lz32/mspack/mszipd.c'] + [
    'sdk/libzip/' + name + '.c' for name in (
        'inflate', 'inftrees', 'inffast', 'zutil', 'adler32', 'crc32')]


def driver3(*, environment='Windows 4.0', dependencies=None, driver='UNIDRV.DLL'):
    """Period DWORD + nine relative pointers, Unicode strings, revision 0."""
    if dependencies is None:
        dependencies = ['UNIDRV.DLL', 'MODEL.DRV', 'UNIHELP.HLP', 'EXTRA.DAT']
    result = bytearray(40)
    values = ['Authored Laser Printer', environment, driver, 'MODEL.DRV', 'UNIDRV.DLL',
              'UNIHELP.HLP', '\0'.join(dependencies) + '\0\0', '', 'RAW']
    for index, text in enumerate(values):
        struct.pack_into('<I', result, 4 + 4 * index, len(result))
        result.extend((text if index == 6 else text + '\0').encode('utf-16le'))
    return result


def rap52(*, source=r'\\win98\PRINTER$', dependencies=None):
    if dependencies is None:
        dependencies = ['UNIDRV.DLL', 'MODEL.DRV', 'UNIHELP.HLP', 'EXTRA.DAT']
    converter = 0x300
    result = bytearray(36 + len(dependencies) * 4)
    struct.pack_into('<H', result, 0, 0x400)
    struct.pack_into('<H', result, 34, len(dependencies))
    strings = ['Authored Laser Printer', 'UNIDRV.DLL', 'MODEL.DRV', '', source, 'RAW', 'UNIHELP.HLP', 'UNIDRV.DLL']
    fields = list(zip(range(2, 34, 4), strings))
    fields += [(36 + 4 * index, text) for index, text in enumerate(dependencies)]
    for offset, text in fields:
        struct.pack_into('<I', result, offset, len(result) + converter)
        result.extend(text.encode('ascii') + b'\0')
    return bytearray(struct.pack('<HHH', 0, converter, len(result))) + result


class PointPrintTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.binary = OUT / 'pointprint-test'
        sources = ['tests/host/net/pointprint_test.c', 'apps/libprint/pointprint.c',
                   'apps/libprint/pointprint_copy.c', 'apps/libprint/pointprint_stage.c',
                   'src/kernel/lib/sha256.c']
        cls.flags = ['-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-DHAVE_INTTYPES_H=1', '-I' + str(ROOT / 'sdk/win32/lz32/mspack'),
                     '-I' + str(ROOT / 'src/kernel/include')]
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.local_binary = OUT / 'pointprint-local-test'
        sources = ['tests/host/net/pointprint_local_test.c', 'apps/libprint/pointprint_local.c',
                   'apps/libprint/pointprint_connect.c', 'apps/libprint/pointprint_native.c',
                   'apps/libprint/pointprint_package_native.c', 'apps/libprint/pointprint_package_stage.c',
                   'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_binary.c',
                   'apps/libprint/pointprint_media.c', 'apps/libprint/pointprint_inf.c',
                   'apps/libprint/pointprint_copy.c', 'apps/libprint/pointprint_stage.c',
                   'apps/libprint/pointprint.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c', 'src/kernel/lib/sha256.c'] + CAB_SOURCES
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.local_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.store_binary = OUT / 'pointprint-store-test'
        sources = ['tests/host/net/pointprint_store_test.c', 'apps/libprint/pointprint_store.c',
                   'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_package_stage.c',
                   'apps/libprint/pointprint_binary.c', 'apps/libprint/pointprint.c',
                   'sdk/pe/pe.c', 'sdk/win16/ne/ne.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, '-Wl,--wrap=write,--wrap=fsync,--wrap=rename,--wrap=close',
                   *(str(ROOT / source) for source in sources), '-o', str(cls.store_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.inf_binary = OUT / 'pointprint-inf-test'
        sources = ['tests/host/net/pointprint_inf_test.c', 'apps/libprint/pointprint_inf.c',
                   'apps/libprint/pointprint.c', 'apps/libprint/pointprint_copy.c',
                   'apps/libprint/pointprint_stage.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.inf_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.infmodels_binary = OUT / 'pointprint-infmodels-test'
        sources = ['tests/host/net/pointprint_infmodels_test.c', 'apps/libprint/pointprint_inf.c',
                   'apps/libprint/pointprint.c', 'apps/libprint/pointprint_copy.c',
                   'apps/libprint/pointprint_stage.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.infmodels_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.media_binary = OUT / 'pointprint-media-test'
        sources = ['tests/host/net/pointprint_media_test.c', 'apps/libprint/pointprint_media.c',
                   'apps/libprint/pointprint_inf.c', 'apps/libprint/pointprint.c',
                   'apps/libprint/pointprint_copy.c', 'apps/libprint/pointprint_stage.c',
                   'src/kernel/lib/sha256.c'] + CAB_SOURCES
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.media_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.registry_binary = OUT / 'pointprint-registry-test'
        sources = ['tests/host/net/pointprint_registry_test.c', 'apps/libprint/pointprint_registry.c',
                   'apps/libprint/pointprint.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.registry_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.install_binary = OUT / 'pointprint-install-test'
        sources = ['tests/host/net/pointprint_install_test.c', 'apps/libprint/pointprint_install.c',
                   'apps/libprint/pointprint_store.c', 'apps/libprint/pointprint_stage.c', 'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_package_stage.c',
                   'apps/libprint/pointprint_binary.c', 'apps/libprint/pointprint.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c',
                   'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.install_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.trust_binary = OUT / 'pointprint-trust-test'
        bear = ROOT / 'third_party/bearssl'
        bear_sources = [bear / 'src' / n for n in (
            'rsa/rsa_i31_pkcs1_vrfy.c', 'rsa/rsa_i31_pub.c', 'rsa/rsa_pkcs1_sig_unpad.c',
            'int/i31_add.c', 'int/i31_bitlen.c', 'int/i31_decmod.c', 'int/i31_decode.c', 'int/i31_decred.c',
            'int/i31_encode.c', 'int/i31_fmont.c', 'int/i31_iszero.c', 'int/i31_modpow.c', 'int/i31_montmul.c',
            'int/i31_mulacc.c', 'int/i31_muladd.c', 'int/i31_ninv31.c', 'int/i31_reduce.c', 'int/i31_rshift.c',
            'int/i31_sub.c', 'int/i31_tmont.c', 'int/i32_div32.c', 'int/i31_modpow2.c', 'hash/md5.c', 'hash/sha1.c', 'hash/sha2small.c',
            'hash/sha2big.c', 'codec/dec32be.c', 'codec/dec32le.c', 'codec/enc32be.c', 'codec/enc32le.c',
            'codec/dec64be.c', 'codec/enc64be.c', 'codec/ccopy.c', 'int/i31_moddiv.c')]
        sources = ['tests/host/net/pointprint_trust_test.c', 'apps/libprint/pointprint_trust.c', 'apps/libprint/pointprint_roots.c',
                   'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_binary.c', 'apps/libprint/pointprint.c',
                   'sdk/pe/pe.c', 'sdk/win16/ne/ne.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-implicit-fallthrough',
                   '-I', str(bear / 'inc'), '-I', str(bear / 'src'),
                   *(str(ROOT / source) for source in sources), *map(str, bear_sources), '-o', str(cls.trust_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.broker_binary = OUT / 'pointprint-broker-test'
        sources = ['tests/host/net/pointprint_broker_test.c', 'apps/libprint/pointprint_broker.c', 'apps/libprint/pointprint_install.c',
                   'apps/libprint/pointprint_registry.c', 'apps/libprint/pointprint_roots.c',
                   'apps/libprint/pointprint_trust.c', 'apps/libprint/pointprint_store.c', 'apps/libprint/pointprint_stage.c',
                   'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_package_stage.c',
                   'apps/libprint/pointprint_binary.c', 'apps/libprint/pointprint.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c',
                   'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-implicit-fallthrough',
                   '-I', str(bear / 'inc'), '-I', str(bear / 'src'),
                   *(str(ROOT / source) for source in sources), *map(str, bear_sources), '-o', str(cls.broker_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.channel_binary = OUT / 'pointprint-channel-test'
        sources = ['tests/host/net/pointprint_channel_test.c', 'apps/printbroker/server.c', 'apps/printbroker/registry_w32r.c',
                   'apps/libprint/pointprint_service.c', 'apps/libprint/pointprint_client.c', 'apps/logon/logon_proto.c',
                   'apps/libprint/pointprint_broker.c', 'apps/libprint/pointprint_install.c',
                   'apps/libprint/pointprint_registry.c', 'apps/libprint/pointprint_roots.c',
                   'apps/libprint/pointprint_trust.c', 'apps/libprint/pointprint_store.c', 'apps/libprint/pointprint_stage.c',
                   'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_package_stage.c',
                   'apps/libprint/pointprint_binary.c', 'apps/libprint/pointprint.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c',
                   'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-implicit-fallthrough', '-Wno-macro-redefined',   # abi.h's _SC_* beside glibc's unistd.h
                   '-I', str(bear / 'inc'), '-I', str(bear / 'src'), '-I', str(ROOT / 'apps/logon'), '-I', str(ROOT / 'apps/libprint'),
                   *(str(ROOT / source) for source in sources), *map(str, bear_sources), '-o', str(cls.channel_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.registry_broker_binary = OUT / 'pointprint-registry-broker-test'
        sources = ['tests/host/net/pointprint_registry_broker_test.c', 'apps/printbroker/registry_w32r.c', 'apps/registry/broker.c',
                   'apps/registry/restart.c', 'apps/w32srv/registry.c', 'apps/w32srv/storage.c', 'apps/w32srv/defaults.c',
                   'apps/w32srv/directory.c', 'sdk/libreg/registry.c', 'sdk/libreg/transport.c', 'apps/libprint/pointprint.c',
                   'src/kernel/lib/sha256.c', 'apps/libprint/netprint_order.c']
        command = ['clang', *cls.flags, '-DCIUKI_REG_REMOTE', '-DCIUKI_REG_TRANSPORT_FAKE', '-DCP_ORDER_W32R', '-Wno-misleading-indentation',
                   '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-macro-redefined', '-I', str(ROOT / 'sdk/win32/include'),
                   '-I', str(ROOT / 'apps/libprint'), *(str(ROOT / source) for source in sources), '-o', str(cls.registry_broker_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.ncpipx_binary = OUT / 'pointprint-ncpipx-test'
        sources = ['tests/host/net/pointprint_ncpipx_test.c', 'apps/libprint/pointprint_ncp_ipx.c', 'apps/libprint/pointprint_ncp.c',
                   'apps/libprint/pointprint_ncp_login.c', 'apps/libprint/pointprint_ncp_sign.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.ncpipx_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.nds_binary = OUT / 'pointprint-nds-test'
        sources = ['tests/host/net/pointprint_nds_test.c', 'apps/libprint/pointprint_nds.c', 'apps/libprint/pointprint_nds_name.c', 'apps/libprint/pointprint_ncp_ipx.c', 'apps/libprint/pointprint_ncp.c',
                   'apps/libprint/pointprint_ncp_login.c', 'apps/libprint/pointprint_ncp_sign.c']
        command = ['clang', *cls.flags, '-Wno-macro-redefined', *(str(ROOT / source) for source in sources), '-o', str(cls.nds_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.nwprint_binary = OUT / 'pointprint-nwprint-test'
        sources = ['tests/host/net/netprint_netware_test.c', 'apps/libprint/netprint_netware.c', 'apps/libprint/netprint.c', 'apps/libprint/nwcred.c', 'apps/libprint/netprint_order.c',
                   'apps/libprint/pointprint_ncp_ipx.c', 'apps/libprint/pointprint_ncp.c', 'apps/libprint/pointprint_ncp_login.c',
                   'apps/libprint/pointprint_ncp_sign.c', 'apps/libprint/pointprint_ipx_sock.c',
                   'apps/libprint/netprint_nds.c', 'apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds.c', 'apps/libprint/pointprint_nds_name.c', 'apps/libprint/pointprint_nds_conn.c',          # c25: the provider links Service for NDS
                   'apps/libprint/pointprint_nds_login.c', 'apps/libprint/pointprint_nds_auth.c']
        command = ['clang', *cls.flags, '-Wno-macro-redefined', '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-implicit-fallthrough', '-I', str(bear / 'inc'), '-I', str(bear / 'src'),
                   *(str(ROOT / source) for source in sources), *map(str, bear_sources), '-o', str(cls.nwprint_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.ipxsock_binary = OUT / 'pointprint-ipxsock-test'
        sources = ['tests/host/net/pointprint_ipxsock_test.c', 'tests/host/net/pointprint_ipxsock_abi.c', 'apps/libprint/pointprint_ipx_sock.c',
                   'apps/libprint/pointprint_ncp_ipx.c', 'apps/libprint/pointprint_ncp.c', 'apps/libprint/pointprint_ncp_login.c',
                   'apps/libprint/pointprint_ncp_sign.c']
        command = ['clang', *cls.flags, '-Wno-macro-redefined', *(str(ROOT / source) for source in sources), '-o', str(cls.ipxsock_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.ncpsign_binary = OUT / 'pointprint-ncpsign-test'
        sources = ['tests/host/net/pointprint_ncpsign_test.c', 'apps/libprint/pointprint_ncp_sign.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.ncpsign_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.ncplogin_binary = OUT / 'pointprint-ncplogin-test'
        sources = ['tests/host/net/pointprint_ncplogin_test.c', 'apps/libprint/pointprint_ncp_login.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.ncplogin_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.ncp_binary = OUT / 'pointprint-ncp-test'
        sources = ['tests/host/net/pointprint_ncp_test.c', 'apps/libprint/pointprint_ncp.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.ncp_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.cab_binary = OUT / 'pointprint-cab-test'
        sources = ['tests/host/net/pointprint_cab_test.c', 'apps/libprint/pointprint.c',
                   'src/kernel/lib/sha256.c'] + CAB_SOURCES
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.cab_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.binary_audit = OUT / 'pointprint-binary-test'
        sources = ['tests/host/net/pointprint_binary_test.c', 'apps/libprint/pointprint_binary.c',
                   'apps/libprint/pointprint.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.binary_audit)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.binary_link = OUT / 'pointprint-link-test'
        sources[0] = 'tests/host/net/pointprint_link_test.c'
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.binary_link)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.package_binary = OUT / 'pointprint-package-test'
        sources = ['tests/host/net/pointprint_package_test.c', 'apps/libprint/pointprint_package.c',
                   'apps/libprint/pointprint_package_stage.c', 'apps/libprint/pointprint_stage.c', 'apps/libprint/pointprint_binary.c',
                   'apps/libprint/pointprint.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.package_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.router_binary = OUT / 'pointprint-router-test'
        sources = ['tests/host/net/pointprint_router_test.c', 'src/kernel/fs/network_provider.c',
                   'src/kernel/fs/network_print_runtime.c', 'apps/libprint/pointprint.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, '-DFS_HOST', '-DW32_HOST_MODEL', '-ffunction-sections',
                   '-fdata-sections', '-Wl,--gc-sections', '-pthread',
                   *(str(ROOT / source) for source in sources), '-o', str(cls.router_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

        cls.download_binary = OUT / 'pointprint-download-test'
        sources = ['tests/host/net/pointprint_download_test.c', 'apps/files/smb_client.c',
                   'apps/libprint/pointprint.c', 'apps/libprint/pointprint_smb.c',
                   'apps/libprint/pointprint_rpc.c', 'apps/libprint/pointprint_copy.c',
                   'apps/libprint/pointprint_stage.c', 'apps/libprint/pointprint_download.c',
                   'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.download_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        cls.smb_binary = OUT / 'pointprint-smb-test'
        sources = ['tests/host/net/pointprint_smb_test.c', 'apps/files/smb_client.c',
                   'apps/libprint/pointprint.c', 'apps/libprint/pointprint_smb.c',
                   'apps/libprint/pointprint_rpc.c', 'src/kernel/lib/sha256.c']
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.smb_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        cls.nt_binary = OUT / 'pointprint-nt-test'
        sources[0] = 'tests/host/net/pointprint_nt_test.c'
        command = ['clang', *cls.flags, *(str(ROOT / source) for source in sources), '-o', str(cls.nt_binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)

    def nt_peer(self, fault='ok', expected=0, cancel=0):
        """Independent byte peer: validates SMB, RPC context, NDR parameters.

        No helper from the production encoder is used for expected bytes.
        The selected printer and driver share remain distinct throughout.
        """
        process = subprocess.Popen([self.nt_binary, str(-expected), str(cancel)], stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
        def exact(n):
            result = b''
            while len(result) < n:
                self.assertTrue(select.select([process.stdout], [], [], 10)[0], 'peer timeout')
                part = os.read(process.stdout.fileno(), n - len(result))
                if not part:
                    self.assertFalse(result, 'partial SMB request')
                    return None
                result += part
            return result
        pending = bytearray()
        request_stub = bytearray()
        methods = []
        opened = pipe_closed = printer_closed = False
        ndr = bytes.fromhex('045d888aeb1cc9119fe808002b10486002000000')
        handle = struct.pack('<I', 0) + bytes(range(1, 17))
        query = model_query = 0
        request_fragments = 0
        def rpc_response(call_id, body, *, bind=False):
            nonlocal pending
            if not bind and call_id == 4 and fault == 'rpc-fault':
                pending.extend(struct.pack('<BBBB4sHHI', 5, 0, 3, 3, b'\x10\0\0\0', 32, 0, call_id) +
                               struct.pack('<IHBBII', 0, 0, 0, 0, 5, 0))
                return
            if bind:
                bodies = [body]
            else:
                # Deliberately split inside DWORDs/UTF-16 strings.
                bodies = ([body[:3], body[3:19]] + [body[at:at+4096] for at in range(19, len(body), 4096)]
                          if len(body) > 19 else [body])
            for index, part in enumerate(bodies):
                flags = (1 if index == 0 else 0) | (2 if index + 1 == len(bodies) else 0)
                extra = b'' if bind else struct.pack('<IHBB', 0, 0, 0, 0)  # hint is advisory
                msg = bytearray(struct.pack('<BBBB4sHHI', 5, 0, 12 if bind else 2, flags,
                                            b'\x10\0\0\0', 16 + len(extra) + len(part), 0, call_id) + extra + part)
                if not bind and call_id == 4 and index == 0:
                    if fault == 'rpc-call': struct.pack_into('<I', msg, 12, 999)
                    if fault == 'rpc-context': struct.pack_into('<H', msg, 20, 1)
                    if fault == 'rpc-endian': msg[4] = 0
                    if fault == 'rpc-auth': struct.pack_into('<H', msg, 10, 8)
                    if fault == 'rpc-length': struct.pack_into('<H', msg, 8, 65535)
                    if fault == 'rpc-first': msg[3] &= ~1
                if not bind and call_id == 4 and index == 1 and fault == 'rpc-repeat-first': msg[3] |= 1
                if not bind and call_id == 4 and fault == 'rpc-truncated' and index + 1 == len(bodies): msg = msg[:-2]
                if not bind and call_id == 4 and fault == 'rpc-no-last': msg[3] &= ~2
                pending.extend(msg)
        def ndr_string(s):
            n = len(s) + 1
            value = struct.pack('<IIII', 0x20000, n, 0, n) + (s + '\0').encode('utf-16le')
            return value + bytes(-len(value) % 4)
        try:
            while True:
                hdr = exact(4)
                if hdr is None: break
                self.assertEqual(hdr[:2], b'\0\0')
                q = exact(int.from_bytes(hdr[1:], 'big'))
                self.assertEqual(q[:4], b'\xffSMB')
                self.assertEqual(struct.unpack_from('<HHH', q, 24), (77, 1, 33))
                command = q[4]
                reply = bytearray(q[:32]); reply[9] |= 0x80
                if command == 0xa2:
                    self.assertFalse(opened)
                    self.assertIn(b'\\spoolss\0', q)
                    self.assertEqual(struct.unpack_from('<I', q, 33 + 35)[0], 1)  # FILE_OPEN
                    opened = True
                    reply += bytes([34]) + bytes(70)
                    struct.pack_into('<H', reply, 38, 91)
                    if fault == 'pipe-denied': struct.pack_into('<I', reply, 5, 0x00050001)
                elif command == 0x25:
                    self.assertEqual(q[32], 16)
                    self.assertEqual(q[59:65], b'\x02\0\x01\0[\0')
                    at = struct.unpack_from('<H', q, 53)[0]
                    self.assertEqual(q[at:at+2], b'\0\0')
                    self.assertIn(b'\\PIPE\\\0', q)
                    reply += bytes([10]) + bytes(22)
                    if fault == 'pipe-state': struct.pack_into('<I', reply, 5, 0x00050001)
                elif command == 0x2f:
                    self.assertEqual(struct.unpack_from('<H', q, 37)[0], 91)
                    n, at = struct.unpack_from('<HH', q, 53)
                    pdu = q[at:at+n]
                    self.assertEqual(len(pdu), n)
                    self.assertEqual(struct.unpack_from('<H', pdu, 8)[0], n)
                    call_id = struct.unpack_from('<I', pdu, 12)[0]
                    if pdu[2] == 11:
                        self.assertEqual(pdu[32:52], bytes.fromhex('785634123412cdabef000123456789ab01000000'))
                        self.assertEqual(pdu[52:72], ndr)
                        body = struct.pack('<HHIH', 4280, 128 if fault == 'small-fragments' else 4280, 0, 6) + b'13579\0'
                        body += bytes(-len(body) % 4)
                        body += struct.pack('<IHH', 1, 2 if fault == 'bind-reject' else 0, 0) + ndr
                        if fault == 'bind-syntax': body = body[:-1] + b'\1'
                        rpc_response(call_id, body, bind=True)
                    else:
                        self.assertEqual(pdu[2], 0)
                        op = struct.unpack_from('<H', pdu, 22)[0]
                        request_fragments += 1
                        self.assertLessEqual(n, 128 if fault == 'small-fragments' else 4280)
                        self.assertEqual(pdu[20:22], b'\0\0')
                        if pdu[3] & 1: self.assertFalse(request_stub)
                        request_stub.extend(pdu[24:])
                        if pdu[3] & 2:
                            stub = bytes(request_stub); request_stub.clear(); methods.append(op)
                            if op == 1:
                                self.assertEqual(stub, ndr_string(r'\\ntpeer\LASER') + struct.pack('<IIII', 0, 0, 0, 8))
                                rpc_response(call_id, handle + struct.pack('<I', 5 if fault == 'printer-denied' else 0))
                            elif op == 11:
                                query += 1
                                prefix = handle + ndr_string('Windows 4.0') + struct.pack('<I', 3)
                                self.assertEqual(stub[:len(prefix)], prefix)
                                info = driver3(environment='Windows NT x86' if fault == 'nt-driver' else 'Windows 4.0')
                                if fault == 'max-buffer': info.extend(bytes(65536 - len(info)))
                                if query == 1:
                                    self.assertEqual(stub[len(prefix):], bytes(8))
                                    needed = 65537 if fault == 'oversize' else len(info)
                                    code = 1797 if fault == 'no-win9x' else 122
                                    rpc_response(call_id, struct.pack('<III', 0, needed, code))
                                else:
                                    offered = (len(info) + 3) & ~3
                                    self.assertEqual(stub[len(prefix):], struct.pack('<II', 0x20004, offered) + bytes(offered) + struct.pack('<I', offered))
                                    info += bytes(offered - len(info))
                                    if fault == 'ndr-count': offered += 4
                                    body = struct.pack('<II', 0x20004, offered) + info + struct.pack('<II', len(info), 122 if fault == 'changed-size' else 0)
                                    rpc_response(call_id, body)
                            elif op == 8:
                                model_query += 1
                                self.assertEqual(fault, 'no-win9x')
                                prefix = handle + struct.pack('<I', 2)
                                self.assertEqual(stub[:24], prefix)
                                model = 'Authored Laser Printer\0'.encode('utf-16le')
                                info = bytearray(84)
                                struct.pack_into('<I', info, 16, 84)
                                # NT-only defaults follow the model; the result
                                # must contain no defaults or downloadable files.
                                info += model
                                struct.pack_into('<I', info, 28, len(info))
                                info += b'NT SETTINGS MUST NOT BE IMPORTED\0'
                                offered = (len(info) + 3) & ~3
                                if model_query == 1:
                                    self.assertEqual(stub[24:], bytes(8))
                                    rpc_response(call_id, struct.pack('<III', 0, len(info), 122))
                                else:
                                    self.assertEqual(stub[24:], struct.pack('<II', 0x20004, offered) + bytes(offered) + struct.pack('<I', offered))
                                    info += bytes(offered - len(info))
                                    rpc_response(call_id, struct.pack('<II', 0x20004, offered) + info + struct.pack('<II', len(info), 0))
                            elif op == 29:
                                self.assertEqual(stub, handle); printer_closed = True
                                rpc_response(call_id, bytes(20) + struct.pack('<I', 5 if fault == 'printer-close' else 0))
                            else: self.fail(f'unexpected spoolss method {op}')
                    reply += bytes([6]) + bytes(14)
                    struct.pack_into('<H', reply, 37, n)
                elif command == 0x2e:
                    self.assertEqual(struct.unpack_from('<H', q, 37)[0], 91)
                    count = min(struct.unpack_from('<H', q, 43)[0], len(pending), 11)
                    data = pending[:count]; del pending[:count]
                    reply += bytes([12]) + bytes(26)
                    struct.pack_into('<HH', reply, 43, count, 59)
                    struct.pack_into('<H', reply, 57, count)
                    reply += data
                elif command == 4:
                    self.assertEqual(struct.unpack_from('<H', q, 33)[0], 91)
                    self.assertFalse(pipe_closed); pipe_closed = True
                    reply += bytes(3)
                    if fault == 'pipe-close': struct.pack_into('<I', reply, 5, 0x00050001)
                else: self.fail(f'unexpected SMB command {command:#x}')
                process.stdin.write(len(reply).to_bytes(4, 'big') + reply)
            process.stdin.close()
            status = process.wait(timeout=10)
            stderr = process.stderr.read().decode()
            self.assertEqual(status, 0, stderr)
            self.assertIn('PASS NT discovery', stderr)
            if opened and fault != 'pipe-denied': self.assertTrue(pipe_closed)
            if not expected:
                self.assertEqual(methods, [1, 11, 11, 29]); self.assertTrue(printer_closed)
                if fault in ('max-buffer', 'small-fragments'): self.assertGreater(request_fragments, 4)
            elif expected == -1:
                self.assertEqual(methods, [1, 11, 8, 8, 29]); self.assertTrue(printer_closed)
            elif fault in ('oversize', 'no-win9x', 'nt-driver', 'changed-size', 'printer-close'):
                self.assertTrue(printer_closed)
        finally:
            if process.poll() is None: process.kill(); process.wait()
            for pipe in (process.stdin, process.stdout, process.stderr):
                if not pipe.closed: pipe.close()

    def test_nt_spoolss_transport(self):
        for fault, error in {'ok': 0, 'small-fragments': 0, 'max-buffer': 0, 'pipe-denied': errno.EACCES,
                             'pipe-state': errno.EACCES, 'printer-denied': errno.EACCES,
                             'bind-reject': errno.EOPNOTSUPP, 'bind-syntax': errno.EPROTO,
                             'no-win9x': -1, 'oversize': errno.EOVERFLOW,
                             'nt-driver': errno.EOPNOTSUPP, 'ndr-count': errno.EPROTO,
                             'changed-size': errno.ESTALE, 'printer-close': errno.EACCES,
                             'pipe-close': errno.EACCES, 'rpc-call': errno.EPROTO,
                             'rpc-context': errno.EPROTO, 'rpc-endian': errno.EPROTO,
                             'rpc-auth': errno.EPROTO, 'rpc-length': errno.EPROTO,
                             'rpc-first': errno.EPROTO, 'rpc-repeat-first': errno.EPROTO,
                             'rpc-fault': errno.EACCES, 'rpc-truncated': errno.ECONNRESET,
                             'rpc-no-last': errno.ECONNRESET}.items():
            with self.subTest(fault=fault): self.nt_peer(fault, error)
        for count in (1, 3, 8, 30):
            with self.subTest(cancel=count): self.nt_peer(expected=errno.ECANCELED, cancel=count)

    def run_binary(self, *args):
        result = subprocess.run([str(self.binary), *map(str, args)], text=True,
                                capture_output=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def metadata(self, kind, data, error=0):
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            path = Path(directory) / 'response'
            path.write_bytes(data)
            return self.run_binary(kind, path, -error)

    def test_nt_metadata(self):
        output = self.metadata('nt', driver3())
        self.assertIn('COUNT 4\n', output)
        self.assertIn('SOURCE \\\\ntpeer\\print$\\win40\\0\n', output)
        self.assertIn('DRIVER unidrv.dll\n', output)
        self.assertNotIn('Windows NT', output)
        self.metadata('nt', driver3(driver=r'C:\WINDOWS\SYSTEM\UNIDRV.DLL'))
        for environment in ('Windows NT x86', 'Windows x64', 'windows 4.0'):
            with self.subTest(environment=environment):
                self.metadata('nt', driver3(environment=environment), errno.EOPNOTSUPP)
        for size in range(40):
            self.metadata('nt', driver3()[:size], errno.EINVAL)
        good = driver3()
        for offset in (4, 8, 12, 16, 20, 24, 28, 32, 36):
            for pointer in (1, 38, 41, len(good), 0xfffffff0):
                data = good.copy()
                struct.pack_into('<I', data, offset, pointer)
                self.metadata('nt', data, errno.EPROTO)
        self.metadata('nt', good + bytes(65537), errno.EINVAL)
        data = good.copy()
        # No terminator inside the dependent-file allocation.
        at = struct.unpack_from('<I', data, 28)[0]
        self.metadata('nt', data[:at] + b'X\0', errno.EPROTO)
        self.metadata('nt', driver3(dependencies=[]))
        data = driver3(dependencies=[])
        at = struct.unpack_from('<I', data, 28)[0]
        self.metadata('nt', data[:at] + b'\0\0', errno.EPROTO)
        # A missing final empty entry must not use the next scalar field's
        # terminator (the monitor is intentionally an empty string here).
        data = driver3()
        end = struct.unpack_from('<I', data, 32)[0]
        struct.pack_into('<H', data, end - 2, ord('x'))
        self.metadata('nt', data, errno.EPROTO)
        self.metadata('nt', driver3(dependencies=['a.dat'] * 129), errno.E2BIG)
        self.metadata('nt', driver3(dependencies=[f'f{i}.dat' for i in range(129)]), errno.E2BIG)
        self.assertIn('COUNT 128\n', self.metadata('nt', driver3(dependencies=[f'f{i}.dat' for i in range(125)])))
        self.metadata('nt', driver3(dependencies=[f'f{i}.dat' for i in range(126)]), errno.E2BIG)
        for name in ('..\\bad.dll', 'NUL.dll', 'gdi32.dll', 'a~1.drv', 'x:ads'):
            self.metadata('nt', driver3(driver=name), errno.EACCES if name == 'gdi32.dll' else errno.EINVAL)

    def test_win98_rap_metadata(self):
        output = self.metadata('rap', rap52())
        self.assertIn('SOURCE \\\\win98\\PRINTER$\n', output)
        self.assertIn('COUNT 4\n', output)
        self.metadata('rap', rap52(source=r'\\samba\print$\WIN40\0'))
        for source in (r'\\peer\C$', r'\\peer\PRINTER$\..\secret', r'C:\SYSTEM', r'\\peer\printer$\x'):
            self.metadata('rap', rap52(source=source), errno.EINVAL)
        good = rap52()
        for status, error in ((5, errno.EACCES), (86, errno.EACCES), (50, errno.EOPNOTSUPP),
                              (124, errno.EOPNOTSUPP), (234, errno.EOVERFLOW), (2152, errno.ENOENT)):
            data = good.copy(); struct.pack_into('<H', data, 0, status)
            self.metadata('rap', data, error)
        for offset in (2, 6, 10, 14, 18, 22, 26, 30, 36):
            data = good.copy(); struct.pack_into('<I', data, 6 + offset, 1)
            self.metadata('rap', data, errno.EPROTO)
        # A missing model terminator may not borrow the driver's NUL.
        data = good.copy()
        model_end = struct.unpack_from('<I', data, 6 + 6)[0] - 0x300
        data[6 + model_end - 1] = ord('X')
        self.metadata('rap', data, errno.EPROTO)
        data = good.copy(); struct.pack_into('<H', data, 6 + 34, 129)
        self.metadata('rap', data, errno.E2BIG)
        for size in range(6, 42):
            self.metadata('rap', good[:size], errno.EPROTO)

    def test_filenames_and_signing_policy(self):
        self.run_binary('policy')

    def test_smb_rap_fragments(self):
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            path = Path(directory) / 'response'
            for fault, error in {'ok': 0, 'overlap': errno.EPROTO, 'hole': errno.EPROTO, 'total': errno.EPROTO,
                                 'offset': errno.EPROTO, 'param-size': errno.EPROTO, 'truncated': errno.ECONNRESET}.items():
                with self.subTest(fault=fault):
                    path.write_bytes(rap52())
                    result = subprocess.run([self.smb_binary, path, fault, str(-error)], capture_output=True, text=True, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for status, error in ((5, errno.EACCES), (50, errno.EOPNOTSUPP), (2152, errno.ENOENT)):
                data = rap52(); struct.pack_into('<H', data, 0, status); path.write_bytes(data)
                result = subprocess.run([self.smb_binary, path, 'ok', str(-error)], capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def copy_case(self, fault, error, *, oversized=False, total=False, missing=False):
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            root = Path(directory); source = root / 'source'; source.mkdir()
            metadata = root / 'metadata'
            metadata.write_bytes(driver3(dependencies=['UNIDRV.DLL', 'MODEL.DRV', 'UNIHELP.HLP', 'EXTRA.DAT', 'FIFTH.DAT']) if total else driver3())
            contents = {'unidrv.dll': b'Authored copy fixture, not an executable.\n' * 1100,
                        'model.drv': bytes(range(256)) * 35, 'unihelp.hlp': b'Authored help\0', 'extra.dat': b''}
            if total:
                contents['fifth.dat'] = b''
            for name, data in contents.items():
                path = source / name; path.write_bytes(data)
                if total:
                    with path.open('r+b') as file:
                        file.truncate(8 * 1024 * 1024)
            if oversized:
                with (source / 'unidrv.dll').open('r+b') as file:
                    file.truncate(8 * 1024 * 1024 + 1)
            if missing:
                (source / 'extra.dat').unlink()
            output = self.run_binary('copy', metadata, source, root, fault, -error)
            if not error:
                stage = Path(next(line.removeprefix('STAGED ') for line in output.splitlines() if line.startswith('STAGED ')))
                for name, data in contents.items():
                    self.assertEqual((stage / name).read_bytes(), data)
                record = (stage / 'manifest.pp').read_bytes()
                self.assertEqual(record[:8], b'PPST\x01\0\0\0')
                count, size = struct.unpack_from('<II', record, 8)
                self.assertEqual((count, size), (4, sum(map(len, contents.values()))))
                self.assertEqual(len(record), 80 + count * 100)
                digests = []
                for offset in range(80, len(record), 100):
                    name = record[offset:offset + 64].split(b'\0', 1)[0].decode()
                    size = struct.unpack_from('<I', record, offset + 64)[0]
                    digest = record[offset + 68:offset + 100]
                    self.assertEqual(size, len(contents[name]))
                    self.assertEqual(digest, hashlib.sha256(contents[name]).digest())
                    digests.append(struct.pack('<I', size) + digest)
                package = b'CiukiOS Point and Print package 1' + record[16:48] + record[8:16] + b''.join(digests)
                self.assertEqual(hashlib.sha256(package).digest(), record[48:80])

    def test_staging_actual_bytes(self):
        self.copy_case('ok', 0)
        self.copy_case('short-positive', 0)

    def test_inf_source_resolution(self):
        from pointprint_inf_cases import inf_cases
        inf_cases(self, self.inf_binary)

    def test_binary_inspection(self):
        from pointprint_binary_cases import binary_cases
        binary_cases(self, self.binary_audit, OUT)
        from pointprint_binary_cases import link_cases
        link_cases(self, self.binary_link, OUT)

    def test_source_media_copy(self):
        from pointprint_media_cases import media_cases
        media_cases(self, self.media_binary)

    def test_local_source_media(self):
        from pointprint_local_cases import local_cases
        local_cases(self, self.local_binary, OUT)

    def test_mounted_disk_sets(self):
        from pointprint_disks_cases import disk_cases
        disk_cases(self, self.local_binary, OUT)

    def test_registry_projection(self):
        from pointprint_registry_cases import registry_cases
        registry_cases(self, self.registry_binary)

    def test_authenticode_verifier(self):
        from pointprint_trust_cases import run_cases
        count = run_cases(self, self.trust_binary)
        self.assertGreater(count, 300)

    def test_authenticode_package(self):
        from pointprint_trust_cases import package_cases
        self.assertGreater(package_cases(self, self.trust_binary), 5)

    def test_install_sequencing(self):
        import runpy
        import tempfile
        ne = runpy.run_path(str(ROOT / 'tests/host/net/pointprint_binary_cases.py'))['ne']()
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='install-', dir=OUT) as scratch:
            driver = Path(scratch) / 'driver.drv'
            driver.write_bytes(bytes(ne))
            work = Path(scratch) / 'work'
            work.mkdir()
            result = subprocess.run([str(self.install_binary), str(driver), str(work)], capture_output=True, text=True)
            self.assertEqual((result.returncode, result.stdout), (0, 'PASS P4 install sequencing\n'), result.stderr)

    def test_nds_slice(self):
        """Continuation 22: NDS ping, name completion and resolve name over the fragment transport against an authored directory-server model."""
        result = subprocess.run([str(self.nds_binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS P3 NDS slice', result.stdout)

    def test_netware_print_provider(self):
        """Continuation 20: the spooler's NetWare provider over the authored NetWare server model (guest/user login, job file, abort, chain, signing)."""
        result = subprocess.run([str(self.nwprint_binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS P3 NetWare provider', result.stdout)

    def test_inf_model_list(self):
        """Continuation 22: the Have Disk page's model list of an INF."""
        result = subprocess.run([str(self.infmodels_binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS pp_inf_models', result.stdout)

    def test_netware_ipx_endpoint(self):
        """Continuation 19: the AF_IPX socket behind pp_ipx_ops against a model of the kernel's IPX datagram socket."""
        result = subprocess.run([str(self.ipxsock_binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS P3 NetWare AF_IPX endpoint', result.stdout)

    def test_netware_login_codec(self):
        """Continuation 19: shuffle/nw_encrypt, the login proof and the 23/23 and 23/24 bodies against an independent oracle."""
        from pointprint_ncp_login_cases import login_cases
        self.assertGreater(login_cases(self, self.ncplogin_binary), 130)

    def test_netware_sign_codec(self):
        """Continuation 20: the packet-signature hash, root, request chain and reply check against an oracle written from RFC 1320."""
        from pointprint_ncp_sign_cases import sign_cases
        self.assertGreater(sign_cases(self, self.ncpsign_binary), 300)

    def test_netware_ncp_codec(self):
        from pointprint_ncp_cases import ncp_cases
        self.assertGreater(ncp_cases(self, self.ncp_binary), 150)

    def test_broker_core(self):
        import runpy
        import tempfile
        ne = runpy.run_path(str(ROOT / 'tests/host/net/pointprint_binary_cases.py'))['ne']()
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='broker-', dir=OUT) as scratch:
            driver = Path(scratch) / 'driver.drv'
            driver.write_bytes(bytes(ne))
            work = Path(scratch) / 'work'
            work.mkdir()
            result = subprocess.run([str(self.broker_binary), str(driver), str(work)], capture_output=True, text=True)
            self.assertEqual((result.returncode, result.stdout), (0, 'PASS P6 deferred printer\nPASS P6 broker core\n'), result.stderr)

    def test_broker_channel(self):
        """Continuation 17: client, SYSTEM service loop, commit core, store and W32R registry adapter end to end."""
        import runpy
        import tempfile
        ne = runpy.run_path(str(ROOT / 'tests/host/net/pointprint_binary_cases.py'))['ne']()
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='channel-', dir=OUT) as scratch:
            driver = Path(scratch) / 'driver.drv'
            driver.write_bytes(bytes(ne))
            result = subprocess.run([str(self.channel_binary), str(driver)], capture_output=True, text=True)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS P1/P2/P6/P8 broker channel', result.stdout)

    def test_netware_ipx_transport(self):
        """Continuation 18: SAP lookup, NCP service connection over IPX, bindery reads and one print job against a model."""
        result = subprocess.run([str(self.ncpipx_binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS P3 NetWare IPX transport', result.stdout)

    def test_registry_broker_admission(self):
        """Continuation 18: the SYSTEM print role through the production registry broker and Win32 hive."""
        result = subprocess.run([str(self.registry_broker_binary)], capture_output=True, text=True)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS P6/P8 registry broker admission', result.stdout)

    def test_period_trust_roots(self):
        from pointprint_trust_cases import root_cases
        root_cases(self, self.trust_binary)

    def test_kwaj_expansion(self):
        from pointprint_media_cases import kwaj, kwaj_mszip, qbasic_lzss
        binary = OUT / 'pointprint-kwaj-test'
        sources = ['tests/host/net/pointprint_kwaj_test.c', 'apps/libprint/pointprint_kwaj.c',
                   'sdk/win32/lz32/mspack/kwajd.c', 'sdk/win32/lz32/mspack/lzssd.c', 'sdk/win32/lz32/mspack/mszipd.c']
        command = ['clang', *self.flags, *(str(ROOT / s) for s in sources), '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        text = (bytes(range(256)) * 300)[:70000]
        vectors = {'mszip': (kwaj(4, kwaj_mszip(text), len(text)), len(text)),
                   'lzss': (kwaj(2, qbasic_lzss(list(b'ABCDEFG') + [(4096 - 18, 3)] * 5), 22), 22),
                   'copy': (kwaj(0, text[:900]), 900), 'xor': (kwaj(1, bytes(b ^ 255 for b in text[:900])), 900)}
        with tempfile.TemporaryDirectory(prefix='kwaj-', dir=OUT) as tmp:
            for name, (data, size) in vectors.items():
                path = Path(tmp) / (name + '.kwj')
                path.write_bytes(data)
                result = subprocess.run([str(binary), str(path), str(size)], text=True, capture_output=True, timeout=300)
                self.assertEqual(result.returncode, 0, (name, result.stdout, result.stderr))
                self.assertIn('PASS KWAJ expansion', result.stdout)

    def test_source_cabinets(self):
        from pointprint_cab_cases import cab_cases
        cab_cases(self, self.cab_binary, self.media_binary)

    def test_cabinet_sets(self):
        from pointprint_cabset_cases import cabset_cases
        count = cabset_cases(self, self.cab_binary, self.media_binary)
        print(f'PASS {count} linked cabinet set / link / media calls', flush=True)

    def test_package_snapshots(self):
        from pointprint_package_cases import package_cases
        package_cases(self, self.package_binary, OUT)

    def test_persistent_package_store(self):
        from pointprint_store_cases import store_cases
        store_cases(self, self.store_binary, OUT)

    def test_smb_driver_share_download(self):
        for dialect in ('nt', 'lanman'):
            for fault, error in {'ok': 0, 'share-denied': errno.EACCES, 'alias-client': errno.EOPNOTSUPP,
                                 'missing': errno.ENOENT, 'directory': errno.EOPNOTSUPP,
                                 'short-info': errno.EPROTO, 'unsupported-info': errno.EOPNOTSUPP,
                                 'short-file': errno.EIO, 'mutation': errno.ESTALE,
                                 'size-change': errno.ESTALE, 'stamp-change': errno.ESTALE,
                                 'oversize': errno.EFBIG, 'listing-change': errno.ESTALE,
                                 'close-denied': errno.EACCES, 'cancel': errno.ECANCELED,
                                 'deadline': errno.ETIMEDOUT}.items():
                with self.subTest(dialect=dialect, fault=fault):
                    download_case(self, self.download_binary, OUT, rap52, dialect=dialect, fault=fault, error=error)
        for fault, error in {'delete-pending': errno.ESTALE, 'invalid-boolean': errno.EPROTO,
                             'name-length': errno.EPROTO, 'reparse': errno.EOPNOTSUPP}.items():
            with self.subTest(fault=fault):
                download_case(self, self.download_binary, OUT, rap52, fault=fault, error=error)
        for source in (r'\\fileserver\PRINTER$', r'\\win98\print$\win40\0'):
            with self.subTest(source=source):
                download_case(self, self.download_binary, OUT, rap52, source=source)
        for fault, error in {'ok': 0, 'listing-change': errno.ESTALE, 'mutation': errno.ESTALE,
                             'share-denied': errno.EACCES, 'cancel': errno.ECANCELED}.items():
            with self.subTest(discovery='spoolss', fault=fault):
                download_case(self, self.download_binary, OUT, rap52, dialect='nt-spoolss',
                              driver_listing=driver3, fault=fault, error=error)

    def test_router_session_discovery(self):
        subprocess.run([self.router_binary], check=True, timeout=30)

    def test_native_source_descriptors(self):
        sources = ['tests/host/net/pointprint_native_test.c',
                   'tests/host/proc/signal_legacy.c', 'tests/host/proc/media_legacy.c',
                   'tests/host/proc/desktop_legacy.c', 'tests/host/fs/fake.c',
                   'src/kernel/probes/f2_probes_files.c', 'src/kernel/fs/network_print_source.c',
                   'src/kernel/fs/network_print_runtime.c', 'apps/libprint/pointprint_native.c',
                   'apps/libprint/pointprint_copy.c', 'apps/libprint/pointprint_stage.c',
                   'apps/libprint/pointprint.c', 'apps/libprint/pointprint_inf.c',
                   'apps/libprint/pointprint_media.c', 'apps/libprint/pointprint_binary.c',
                   'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_package_stage.c',
                   'apps/libprint/pointprint_package_native.c', 'sdk/pe/pe.c', 'sdk/win16/ne/ne.c',
                   'apps/libprint/pointprint_store.c', 'apps/libprint/pointprint_connect.c', 'apps/libprint/pointprint_local.c',
                   'src/kernel/lib/sha256.c'] + CAB_SOURCES + [
            'src/kernel/fs/' + n + '.c' for n in (
                'fs_port', 'blkreq', 'cache', 'path', 'fat', 'vfs', 'fs_ro', 'iso9660',
                'network_provider', 'vfs_network')]
        binary = OUT / 'pointprint-native-test'
        command = ['clang', *self.flags, '-I' + str(ROOT / 'src/kernel/fs'),
                   '-DFS_HOST', '-ffunction-sections', '-fdata-sections',
                   '-Wl,--gc-sections', '-pthread', *(str(ROOT / source) for source in sources),
                   '-o', str(binary)]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        from pointprint_binary_cases import ne
        from pointprint_cab_cases import cabinet
        with tempfile.TemporaryDirectory(prefix='native-package-', dir=OUT) as tmp:
            fixture = Path(tmp) / 'authored.drv'
            payload = ne()
            fixture.write_bytes(payload)
            cab = Path(tmp) / 'authored.cab'
            cab.write_bytes(cabinet([('SOURCE.DLL', payload, 0)], (1,)))
            subprocess.run([binary, str(fixture), str(cab)], check=True, timeout=60)

    def test_kernel_compile(self):
        """Object-only kernel qualification; does not build a kernel/image."""
        output = OUT / 'kernel'; output.mkdir(exist_ok=True)
        flags = ['--target=i686-unknown-elf', '-march=pentiumpro', '-ffreestanding', '-fno-pic',
                 '-fno-pie', '-fno-builtin', '-nostdlib', '-mno-sse', '-mno-sse2', '-mno-mmx',
                 '-mno-80387', '-mno-red-zone', '-fno-omit-frame-pointer', '-fno-strict-aliasing',
                 '-fstack-protector-strong', '-mstack-protector-guard=global', '-mstack-alignment=4',
                 '-std=c17', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                 '-Wframe-larger-than=4096', '-I' + str(ROOT / 'src/kernel/include')]
        sources = ('src/kernel/net/pointprint_metadata.c', 'src/kernel/net/pointprint_rpc.c',
                   'src/kernel/net/pointprint_smb.c', 'src/kernel/net/smb_protocol.c',
                   'src/kernel/fs/network_provider.c', 'src/kernel/fs/network_smb.c',
                   'src/kernel/fs/network_print_runtime.c', 'src/kernel/fs/network_print_source.c',
                   'src/kernel/drivers/net_dev.c', 'src/kernel/proc/fdtable.c', 'src/kernel/proc/posixpath.c')
        defined, referenced = set(), set()
        for source in sources:
            obj = output / (Path(source).stem + '.o')
            command = ['clang', *flags, '-c', str(ROOT / source), '-o', str(obj)]
            print('COMMAND:', ' '.join(command), flush=True)
            subprocess.run(command, check=True)
            symbols = subprocess.check_output(['llvm-nm', '--extern-only', '--defined-only', str(obj)], text=True)
            names = {line.split()[-1] for line in symbols.splitlines() if line.strip()}
            self.assertFalse(defined & names, f'duplicate kernel symbols in {source}: {defined & names}')
            defined |= names
            undefined = subprocess.check_output(['llvm-nm', '--extern-only', '--undefined-only', str(obj)], text=True)
            referenced |= {line.split()[-1] for line in undefined.splitlines() if line.strip()}
        self.assertTrue({'network_print_user', 'np_print_discover', 'smb_file_snapshot',
                         'pp_smb_discover_nt', 'pp_rpc_discover_nt', 'pp_driver_info3'} <= defined)
        private = {name for name in referenced if name.startswith(('pp_', 'smb_', 'np_'))}
        self.assertFalse(private - defined, f'unresolved printing/network services: {private - defined}')

    def test_copy_failure_cleanup(self):
        faults = {'initial-stale': errno.ESTALE, 'stale': errno.ESTALE, 'snapshot': errno.EACCES,
                  'cancel': errno.ECANCELED, 'cancel-sealed': errno.ECANCELED, 'logoff': errno.EACCES,
                  'open': errno.EACCES, 'read': errno.EIO, 'short': errno.EIO, 'overread': errno.EPROTO,
                  'mutate': errno.ESTALE, 'append': errno.ESTALE, 'generation': errno.ESTALE,
                  'size': errno.ESTALE, 'inspect': errno.EIO, 'close': errno.EIO, 'begin': errno.ENOSPC,
                  'sink-open': errno.ENOSPC, 'disk-full': errno.ENOSPC, 'fsync': errno.EIO,
                  'seal': errno.EIO, 'oversize': errno.EFBIG, 'snapshot-timeout': errno.ETIMEDOUT,
                  'open-timeout': errno.ETIMEDOUT, 'read-timeout': errno.ETIMEDOUT,
                  'budget': errno.ETIMEDOUT, 'clock-back': errno.ETIMEDOUT, 'collision': errno.EEXIST}
        for fault, error in faults.items():
            with self.subTest(fault=fault):
                self.copy_case(fault, error)
        self.copy_case('ok', errno.EFBIG, oversized=True)
        self.copy_case('ok', errno.EFBIG, total=True)
        self.copy_case('ok', errno.ENOENT, missing=True)

    def test_target_compile(self):
        candidates = [ROOT / 'build/tools/ciuki-sdk/sysroot/include']
        common = ROOT / '.git'
        if common.is_file():
            main = Path(common.read_text().split(':', 1)[1].strip()).parents[2]
            candidates.append(main / 'build/tools/ciuki-sdk/sysroot/include')
        if os.environ.get('CIUKI_POINTPRINT_SYSROOT'):
            candidates.insert(0, Path(os.environ['CIUKI_POINTPRINT_SYSROOT']))
        sysroot = next((p for p in candidates if (p / 'reent.h').is_file()), None)
        self.assertIsNotNone(sysroot, 'prepared native SDK headers required; no SDK/image build in this suite')
        resource = Path(subprocess.check_output(['clang', '-print-resource-dir'], text=True).strip()) / 'include'
        flags = ['--target=i686-unknown-elf', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx',
                 '-std=c17', '-O2', '-Wframe-larger-than=4096', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                 '-DHAVE_INTTYPES_H=1', '-I' + str(ROOT / 'sdk/win32/lz32/mspack'),
                 '-D__CIUKIOS__=1', '-D_DEFAULT_SOURCE=1', '-D__DYNAMIC_REENT__', '-nostdinc',
                 '-isystem', str(resource), '-I' + str(ROOT / 'sdk/sysroot-overlay/include'),
                 '-I' + str(ROOT / 'src/kernel/include'), '-isystem', str(sysroot)]
        defined, referenced = set(), set()
        for source in ('apps/libprint/pointprint.c', 'apps/libprint/pointprint_copy.c',
                       'apps/libprint/pointprint_stage.c', 'apps/libprint/pointprint_rpc.c',
                       'apps/libprint/pointprint_smb.c', 'apps/libprint/pointprint_download.c',
                       'apps/libprint/pointprint_native.c', 'apps/libprint/pointprint_inf.c',
                       'apps/libprint/pointprint_media.c', 'apps/libprint/pointprint_binary.c',
                       'apps/libprint/pointprint_package.c', 'apps/libprint/pointprint_package_stage.c',
                       'apps/libprint/pointprint_package_native.c',
                       'apps/libprint/pointprint_store.c', 'apps/libprint/pointprint_connect.c', 'apps/libprint/pointprint_local.c',
                       'sdk/pe/pe.c', 'sdk/win16/ne/ne.c', 'apps/files/smb_client.c', *CAB_SOURCES):
            command = ['clang', *flags, '-c', str(ROOT / source), '-o', str(OUT / (Path(source).stem + '.o'))]
            print('COMMAND:', ' '.join(command), flush=True)
            subprocess.run(command, check=True)
            obj = OUT / (Path(source).stem + '.o')
            symbols = subprocess.check_output(['llvm-nm', '--extern-only', '--defined-only', str(obj)], text=True)
            names = {line.split()[-1] for line in symbols.splitlines() if line.strip()}
            self.assertFalse(defined & names, f'duplicate native symbols in {source}: {defined & names}')
            defined |= names
            symbols = subprocess.check_output(['llvm-nm', '--extern-only', '--undefined-only', str(obj)], text=True)
            referenced |= {line.split()[-1] for line in symbols.splitlines() if line.strip()}
        # Compile the real native UI too: its security/entropy/worker binding
        # is excluded by __i386__ in hosted UI execution. No H1 or image build.
        command = ['clang', *flags, '-c', str(ROOT / 'apps/printers/main.c'),
                   '-o', str(OUT / 'printers-main.o')]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        self.assertTrue({'pp_inf_resolve', 'pp_inf_metadata', 'pp_native_download',
                         'pp_package_open', 'pp_stage_package', 'pp_native_package', 'pp_manifest_check',
                         'pp_store_put', 'pp_store_get', 'pp_store_recover',
                         'pp_cab_open', 'pp_cab_read', 'lzxd_decompress', 'inflate',
                         'pp_media_describe', 'pp_native_media_package', 'pp_connect_open', 'pp_connect_media',
                         'pp_inf_layout_name', 'pp_local_media_package', 'pp_connect_local_media',
                         'pp_binary_open', 'pp_binary_export', 'pp_binary_link', 'pe_parse', 'ne_parse'} <= defined)
        self.assertFalse({name for name in referenced if name.startswith(('pp_', 'pe_', 'ne_', 'lzxd_'))} - defined)


if __name__ == '__main__':
    unittest.main()
