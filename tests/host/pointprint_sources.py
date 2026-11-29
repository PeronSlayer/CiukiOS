# SPDX-License-Identifier: MIT
"""fx-pointprint round c27: the Point and Print / NetWare units apps/printers/main.c links, in one list.

Host fixtures that build the Printers application (tests/host/test_printing.py, tests/host/desktop/test_control_ui.py) take this list instead of
repeating it, so a unit added to build_desktop.py's "printers" image reaches every fixture once. Paths are relative to the repository root."""

POINTPRINT = [
    "apps/libprint/pointprint_connect.c", "apps/libprint/pointprint_native.c", "apps/libprint/pointprint.c", "apps/libprint/pointprint_package.c",
    "apps/libprint/pointprint_binary.c", "sdk/pe/pe.c", "sdk/win16/ne/ne.c", "src/kernel/lib/sha256.c",
    *["apps/libprint/pointprint_" + n + ".c" for n in ("local", "inf", "media", "cab", "copy", "stage", "package_stage", "package_native", "store", "install", "client")],
    "apps/logon/logon_proto.c",                       # continuation 17: the installer broker client
    "apps/libprint/w16render.c",                      # c30: the driver's Setup dialog (cp_setup_start) and the default DEVMODE
    "apps/libprint/nwcred.c", "apps/libprint/netprint_netware.c", "apps/libprint/netprint_order.c",
    "apps/libprint/pointprint_ncp.c", "apps/libprint/pointprint_ncp_ipx.c", "apps/libprint/pointprint_ncp_login.c",
    "apps/libprint/pointprint_ncp_sign.c", "apps/libprint/pointprint_ipx_sock.c",   # continuation 21: Enter Network Password for NetWare
    "apps/libprint/netprint_nds.c", "apps/libprint/netware_config.c", "apps/libprint/pointprint_nds.c", "apps/libprint/pointprint_nds_name.c",
    "apps/libprint/pointprint_nds_conn.c", "apps/libprint/pointprint_nds_login.c", "apps/libprint/pointprint_nds_auth.c",   # c25: Service for NDS behind the NetWare provider
    *["third_party/bearssl/src/" + n for n in (
        "int/i31_add.c", "int/i31_bitlen.c", "int/i31_decmod.c", "int/i31_decode.c", "int/i31_decred.c", "int/i31_encode.c", "int/i31_fmont.c",
        "int/i31_iszero.c", "int/i31_modpow.c", "int/i31_montmul.c", "int/i31_mulacc.c", "int/i31_muladd.c", "int/i31_ninv31.c", "int/i31_reduce.c", "int/i31_rshift.c",
        "int/i31_sub.c", "int/i31_tmont.c", "int/i32_div32.c", "int/i31_moddiv.c", "codec/dec32be.c", "codec/enc32be.c", "codec/ccopy.c")],
    "apps/libprint/pointprint_kwaj.c", *["sdk/win32/lz32/mspack/" + n + ".c" for n in ("kwajd", "lzssd", "mszipd", "lzxd")],
    *["sdk/libzip/" + n + ".c" for n in ("inflate", "inftrees", "inffast", "zutil", "adler32", "crc32")],
]
# The registry service units printers_test.c links (they include the CiukiOS runtime headers, so a fixture that builds with the SDK sysroot leaves them out).
W32SRV = ["apps/w32srv/" + n + ".c" for n in ("registry", "storage", "defaults", "directory", "protocol", "posix_io")]
