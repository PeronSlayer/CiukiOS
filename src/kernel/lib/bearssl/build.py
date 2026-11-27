"""fx-ota: the BearSSL 0.6 subset the kernel links for update-package
signature verification (ECDSA P-256 / SHA-256, DER signatures): the i31
big-integer core, the P-256 m31 curve and the ASN.1 verifier. The sources
are third_party/bearssl (upstream verbatim, MIT; see README.ciuki there).
The kernel is freestanding: inner.h wants <string.h> and <limits.h>, which
the lwIP libc shims (src/kernel/net/lwip/libc) and clang's own headers give.
Shared with the host tests (tests/host/update/)."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
BEARSSL = ROOT / "third_party/bearssl"
SOURCES = (
    "src/ec/ec_p256_m31.c",
    "src/ec/ecdsa_i31_vrfy_asn1.c",
    "src/ec/ecdsa_i31_vrfy_raw.c",
    "src/ec/ecdsa_i31_bits.c",
    "src/ec/ecdsa_atr.c",
    "src/ec/ec_secp256r1.c", "src/ec/ec_secp384r1.c", "src/ec/ec_secp521r1.c",
    "src/int/i31_add.c", "src/int/i31_bitlen.c", "src/int/i31_decmod.c", "src/int/i31_decode.c",
    "src/int/i31_decred.c", "src/int/i31_encode.c", "src/int/i31_fmont.c", "src/int/i31_iszero.c",
    "src/int/i31_moddiv.c", "src/int/i31_modpow.c", "src/int/i31_montmul.c", "src/int/i31_mulacc.c",
    "src/int/i31_muladd.c", "src/int/i31_ninv31.c", "src/int/i31_reduce.c", "src/int/i31_rshift.c",
    "src/int/i31_sub.c", "src/int/i31_tmont.c",
    "src/int/i32_div32.c",
    "src/codec/dec32be.c", "src/codec/enc32be.c", "src/codec/ccopy.c",
)


def sources():
    files = [BEARSSL / name for name in SOURCES]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"bearssl kernel subset: missing {missing}")
    return files


def includes(kernel=True):
    """Header search for the subset: the public API, the private inner.h and,
    for the freestanding kernel only, the string.h shim (a host test uses
    its libc). BR_USE_URANDOM etc. are never defined."""
    flags = ["-I", str(BEARSSL / "inc"), "-I", str(BEARSSL / "src")]
    if kernel:
        flags += ["-I", str(ROOT / "src/kernel/net/lwip/libc")]
    return flags


def flags():
    """The subset is pure integer code; the kernel's -O2 is fine and the
    sources carry their own notices. Warnings upstream does not clear under
    -Wextra are silenced for these files only."""
    return ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-implicit-fallthrough"]
