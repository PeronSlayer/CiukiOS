#!/usr/bin/env python3
"""Package an owner-approved canonical image and Setup CD as a SemVer release.

No builds or guest execution. --dry-run performs the audits without network or
release output. Without the --approved-* hashes it runs as a candidate dry run
(fx-relbeta): the canonical build outputs are audited and every artifact's
manifest is printed, but nothing can be published. See docs/release-process.md
for the approval and source contract and docs/validation/fx-relbeta.md.
"""

from __future__ import annotations

import argparse
import bz2
from contextlib import ExitStack, contextmanager
import fcntl
import gzip
import hashlib
import json
import lzma
import os
from pathlib import Path, PurePosixPath
import posixpath
import re
import shlex
import shutil
import stat
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import xml.etree.ElementTree as ET
import zipfile
import zlib

import ciuki_version
import report_destination
import release_gates

import build_cd
import build_dos_image
import build_games_disk
import build_games_edition
import private_payloads
import source_closure
import release_signing
import release_rebuild_check


ROOT = Path(__file__).resolve().parent.parent
REPO = os.environ.get("CIUKIOS_GITHUB_REPO", "PeronSlayer/CiukiOS")
SHA256 = re.compile(r"[0-9a-f]{64}")
COMMIT = re.compile(r"[0-9a-f]{40}")
RELEASE_TAG = re.compile(r"v(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)(?:-(?:alpha|beta|rc)\.[1-9][0-9]*)?")
STABLE_TAG = RELEASE_TAG
PUBLIC_FORBIDDEN = re.compile(r"\b(?:T23|E500|ThinkPad|Armada)\b|qemu-t23", re.IGNORECASE)
OVF = "http://schemas.dmtf.org/ovf/envelope/1"
RASD = "http://schemas.dmtf.org/wbem/wscim/1/cim-schema/2/CIM_ResourceAllocationSettingData"
VSSD = "http://schemas.dmtf.org/wbem/wscim/1/cim-schema/2/CIM_VirtualSystemSettingData"
DISK_FORMAT = "http://www.vmware.com/interfaces/specifications/vmdk.html#streamOptimized"
PRIVATE_ROOTS = ("legacy/local", "third_party/mswin98rskt", "third_party/drivers")
MAX_AUDIT_DEPTH = 6
MAX_LZMA_INPUT = 64 * 1024 * 1024
MAX_LZMA_OUTPUT = 256 * 1024 * 1024
MAX_LZMA_MEMORY = 64 * 1024 * 1024
MAX_XZ_MEMORY = 128 * 1024 * 1024  # Includes decoder overhead for preset-9's 64 MiB dictionary.
MAX_LZMA_SECONDS = 5
# Suffix aliases share the formats actually opened by the recursive reader.
TAR_FORMATS = {"tar": (".tar",), "gz": (".tar.gz", ".tgz"),
               "bz2": (".tar.bz2", ".tbz", ".tbz2"), "xz": (".tar.xz", ".txz")}
TAR_SUFFIXES = tuple(suffix for aliases in TAR_FORMATS.values() for suffix in aliases)
COMPRESSED_FORMATS = ((b"\x1f\x8b", gzip.open, ".gz"), (b"BZh", bz2.open, ".bz2"),
                      (b"\xfd7zXZ\0", lzma.open, ".xz"))
UNSUPPORTED_ARCHIVE_MAGIC = (b"7z\xbc\xaf\x27\x1c", b"Rar!\x1a\x07",
                             b"!<thin>\n", b"\x28\xb5\x2f\xfd", b"070701", b"070702",
                             b"\x60\xea", b"LZIP", b"\x1f\x9d")  # ARJ, lzip, compress
# fx-relaudit: Microsoft cabinets ([MS-CAB] 2011-03-04) and common-format ar
# archives (FreeBSD ar(5); GNU/SVR4 and BSD names) are read and their members
# audited. Thin ar archives name external files and stay unsupported.
CABINET_MAGIC = b"MSCF"
AR_MAGIC = b"!<arch>\n"
CAB_BLOCK = 32768                      # [MS-MCI] 2: at most 32 KB per MSZIP block
CAB_MSZIP_INPUT = CAB_BLOCK + 12       # [MS-MCI] 2: 32 KB + 12 bytes, signature included
CAB_ATTRIBUTES = 0x01 | 0x02 | 0x04 | 0x20 | 0x40 | 0x80   # [MS-CAB] 2.3 R H S A E U
MAX_CAB_OUTPUT = 256 * 1024 * 1024
MAX_AR_NAME = 4096
# fx-relbeta: tester-facing documents and the corresponding-source inventory,
# both read from the built commit.
TESTER_README = "docs/beta-testers.md"
RELEASE_SOURCES = "config/release-sources.json"
PUBLIC_TEST_KEYS = "config/release-public-test-keys.json"
SHIPPED = ("binary", "data", "no", "reference")
REPORT_PLACEHOLDER = re.compile(r"\[REPORT-DESTINATION(?::[^\]\n]*)?\]")
EMAIL = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}")
README_HEADINGS = ("Minimum hardware", "Install from the Setup CD", "Install the raw disk image",
                   "Run in a virtual machine", "Games edition", "Collect logs", "Send the logs")
README_TERMS = ("Collect logs for CiukiOS", "CIUKILOG.ZIP", "CMOV", "128 MB", "VBE 2.0", "E820", "IDE", "PS/2",
                "SHA256SUMS")
# Installed-byte checks include keys, owner logs and build-host paths. Source
# archives additionally have an unconditional private-key guard: public path
# examples are allowed, private key blocks and GnuPG homes are not.
PRIVATE_KEY = re.compile(rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----|PuTTY-User-Key-File-[0-9]+:")
SOURCE_PRIVATE_KEY = re.compile(rb"^[ \t]*-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----[ \t]*\r?$", re.MULTILINE)
HOST_PATH = re.compile(rb"/home/[a-z_][a-z0-9_.-]{0,31}/")
HOST_KIND = "build-host home path"
KEY_NAME = re.compile(r"id_(?:rsa|dsa|ecdsa|ed25519)|.+_host_key|.+\.ppk", re.IGNORECASE)
OWNER_LOG = re.compile(r"BOOT[0-9]?\.(?:LOG|L[0-9]{2})|BOOTLOG\.TXT|SELFTEST\.LOG|SCANDISK\.LOG|SFC\.LOG|"
                       r"SETUP\.(?:LOG|STS)|SSH\.LOG|NETSURF\.LOG|W?CRASH[0-9]+\.TXT|CIUKILOG\.(?:ZIP|GZ|TMP)|"
                       r"CIUKIREP\.TXT|AREAREPORT\.TXT|HARDWARE\.TXT", re.IGNORECASE)


class Refusal(ValueError):
    """An input cannot be published safely."""


def require(condition: object, message: str) -> None:
    if not condition:
        raise Refusal(message)


def command(*args: str, root: Path = ROOT) -> str:
    result = subprocess.run([str(a) for a in args], cwd=root, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    require(result.returncode == 0,
            f"{shlex.join(str(a) for a in args)} failed:\n{result.stderr.strip()}")
    return result.stdout.strip()


def digest(path: Path, algorithm: str = "sha256") -> str:
    result = hashlib.new(algorithm)
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


class KeyBody:
    """Bounded RFC 9580 field reader; never allocate a packet-sized buffer."""

    def __init__(self, stream, length):
        self.stream, self.end = stream, stream.tell() + length

    def take(self, length):
        if length < 0 or length > self.end - self.stream.tell():
            raise ValueError("truncated key field")
        data = self.stream.read(length)
        if len(data) != length:
            raise ValueError("truncated key field")
        return data

    def number(self, length=1):
        return int.from_bytes(self.take(length), "big")

    def mpi(self):
        bits = self.number(2)
        data = self.take((bits + 7) // 8)
        if bits and (not data or data[0].bit_length() != (bits - 1) % 8 + 1):
            raise ValueError("invalid MPI bit count")
        return (bits >> 8) + (bits & 255) + sum(data)

    def public_fields(self):
        version = self.number()
        if version not in (4, 6):
            raise ValueError("unsupported key version")
        self.take(4)
        algorithm = self.number()
        public_size = self.number(4) if version == 6 else None
        start = self.stream.tell()
        mpi_counts = {1: (2, 4), 2: (2, 4), 3: (2, 4), 16: (3, 1), 17: (4, 1)}
        native_sizes = {25: 32, 26: 56, 27: 32, 28: 57}
        if algorithm in mpi_counts:
            for _ in range(mpi_counts[algorithm][0]):
                self.mpi()
        elif algorithm in (18, 19, 22):
            oid_length = self.number()
            if oid_length in (0, 255):
                raise ValueError("invalid key OID")
            self.take(oid_length)
            self.mpi()
            if algorithm == 18:
                if (self.take(2) != b"\x03\x01" or self.number() not in (8, 9, 10)
                        or self.number() not in (7, 8, 9)):
                    raise ValueError("invalid key KDF")
        elif algorithm in native_sizes:
            self.take(native_sizes[algorithm])
        else:
            raise ValueError("unsupported key algorithm")
        if public_size is not None and self.stream.tell() - start != public_size:
            raise ValueError("invalid public-key size")
        return version, algorithm, mpi_counts, native_sizes


class PartialKeyStream:
    """Read only public fields across forbidden partial framing to identify it.

    KeyBody requests at most four 65535-bit MPIs (under 33 KiB in total),
    never a packet-sized allocation. This is only for distinguishing opaque
    binary data from a first key packet; an identified partial key refuses.
    """

    def __init__(self, stream, length):
        self.stream, self.remaining, self.partial, self.position = stream, length, True, 0

    def tell(self):
        return self.position

    def read(self, length):
        result = bytearray()
        while length:
            if not self.remaining:
                if not self.partial:
                    break
                first = self.stream.read(1)
                if not first:
                    break
                first = first[0]
                self.partial = 224 <= first < 255
                if first < 192:
                    self.remaining = first
                elif first < 224 or first == 255:
                    width = 1 if first < 224 else 4
                    extra = self.stream.read(width)
                    if len(extra) != width:
                        break
                    self.remaining = (((first - 192) << 8) + extra[0] + 192
                                      if width == 1 else int.from_bytes(extra, "big"))
                else:
                    self.remaining = 1 << (first & 0x1f)
                continue
            data = self.stream.read(min(length, self.remaining))
            if not data:
                break
            result.extend(data)
            length -= len(data)
            self.remaining -= len(data)
            self.position += len(data)
        return bytes(result)


def secret_key_body(stream, length) -> bool:
    """Recognize key structure, not cryptographic validity (9580 5.5.2/3/5).

    Encrypted fields cannot be decrypted here; validate their framing, S2K,
    IV and minimum ciphertext/trailer size. Never use a wall-clock cutoff on
    creation times: all unsigned four-octet timestamps are defined by 3.5.
    """
    body = KeyBody(stream, length)
    try:
        version, algorithm, mpi_counts, native_sizes = body.public_fields()
        usage = body.number()
        if usage == 0:
            if algorithm in native_sizes:
                checksum = sum(body.take(native_sizes[algorithm]))
            else:
                checksum = sum(body.mpi() for _ in range(mpi_counts.get(algorithm, (0, 1))[1]))
            if version == 4 and body.number(2) != checksum % 65536:
                return False
            return stream.tell() == body.end

        if version == 6 and usage not in (253, 254):
            return False
        parameter_size = body.number() if version == 6 else None
        start = stream.tell()
        cipher = body.number() if usage in (253, 254, 255) else usage
        blocks = {1: 8, 2: 8, 3: 8, 4: 8, 7: 16, 8: 16, 9: 16,
                  10: 16, 11: 16, 12: 16, 13: 16}
        if cipher not in blocks:
            return False
        aead = body.number() if usage == 253 else None
        if usage in (253, 254, 255):
            s2k_size = body.number() if version == 6 else None
            s2k_start = stream.tell()
            s2k = body.number()
            if s2k in (0, 1, 3):
                if body.number() not in (1, 2, 3, 8, 9, 10, 11, 12, 14):
                    return False
                body.take({0: 0, 1: 8, 3: 9}[s2k])
            elif s2k == 4:
                body.take(19)  # Argon2 salt, passes, parallelism and memory.
            else:
                return False
            if s2k_size is not None and stream.tell() - s2k_start != s2k_size:
                return False
        iv_size = {1: 16, 2: 15, 3: 12}.get(aead) if usage == 253 else blocks[cipher]
        if iv_size is None or (usage == 253 and blocks[cipher] != 16):
            return False
        body.take(iv_size)
        if parameter_size is not None and stream.tell() - start != parameter_size:
            return False
        # MPIs need at least their bit-count fields; native secrets have fixed
        # widths. Ciphertext also contains an AEAD tag, SHA1 or checksum.
        secret_min = native_sizes.get(algorithm, 2 * mpi_counts.get(algorithm, (0, 1))[1])
        trailer = 16 if usage == 253 else 20 if usage == 254 else 2
        return body.end - stream.tell() >= secret_min + trailer
    except ValueError:
        return False


def binary_secret_key(stream) -> bool:
    """Inspect an OpenPGP packet stream after any zero blocks (RFC 9580 4.2).

    Skip framed bodies, never search arbitrary binary bytes for tag values.
    A secret tag alone is not evidence: require a complete framed key body.
    Public packets can precede a secret subkey. No key bytes are logged.
    """
    end = stream.seek(0, os.SEEK_END)
    stream.seek(0)
    # Zero blocks do not establish a tar archive. Retain the raw-key check
    # at their boundary without interpreting arbitrary raster/audio tails
    # as containers or searching their bytes for incidental packet tags.
    while stream.tell() < end:
        offset = stream.tell()
        if stream.read(512) != b"\0" * 512:
            stream.seek(offset)
            break
    first_packet, recognized = True, False

    def malformed():
        # A tag-like raster prefix is not evidence. Once real public-key
        # fields (or a marker) identify the stream, broken framing refuses it.
        require(not recognized, "malformed OpenPGP packet stream")
        return False

    while stream.tell() < end:
        header = stream.read(1)[0]
        if not header & 0x80:
            return malformed()
        modern = bool(header & 0x40)
        tag = header & 0x3f if modern else (header >> 2) & 0x0f
        # A transferable key starts with a key/marker, possibly preceded by
        # ignorable extensions. Unrelated binary prefixes remain ordinary data
        # until actual public-key fields establish a key stream.
        if first_packet and tag < 40 and tag not in (5, 6, 7, 10, 14):
            return False
        if tag < 40 and tag not in (2, 5, 6, 7, 10, 12, 13, 14, 17, 21):
            require(not recognized, "unknown critical OpenPGP packet")
            return False
        # RFC 9580 4.3: unknown non-critical types 40..63 are skipped using
        # their lengths. Legacy headers only encode critical types 0..15.
        first_packet = False
        while True:
            partial = False
            if modern:
                first = stream.read(1)
                if not first:
                    return malformed()
                first = first[0]
                if first < 192:
                    length = first
                elif first < 224:
                    extra = stream.read(1)
                    if not extra:
                        return malformed()
                    length = ((first - 192) << 8) + extra[0] + 192
                elif first < 255:
                    length, partial = 1 << (first & 0x1f), True
                else:
                    extra = stream.read(4)
                    if len(extra) != 4:
                        return malformed()
                    length = int.from_bytes(extra, "big")
            else:
                kind = header & 3
                if kind == 3:  # Legacy indeterminate body consumes the file.
                    length = end - stream.tell()
                else:
                    extra = stream.read(1 << kind)
                    if len(extra) != 1 << kind:
                        return malformed()
                    length = int.from_bytes(extra, "big")
            if partial and tag in (5, 6, 7, 14):
                # Preserve the raster/opaque-data rule: tag bits alone are
                # insufficient, but even a first partial key is identifiable
                # from its public fields. Never skip its chunks once known.
                body_start = stream.tell()
                if not recognized:
                    try:
                        KeyBody(PartialKeyStream(stream, length), end - body_start).public_fields()
                        recognized = True
                    except ValueError:
                        pass
                    stream.seek(body_start)
                require(not recognized, "forbidden partial-length OpenPGP key packet")
            if length > end - stream.tell():
                return malformed()
            packet_end = stream.tell() + length
            body_start = stream.tell()
            if not recognized and not partial:
                try:
                    if tag in (5, 6, 7, 14):
                        KeyBody(stream, length).public_fields()
                        recognized = True
                    elif tag == 10:
                        recognized = length == 3 and stream.read(3) == b"PGP"
                except ValueError:
                    pass
                stream.seek(body_start)
            if tag in (5, 7):
                if secret_key_body(stream, length):
                    return True
                # GNU dummy/card stubs contain no secret MPIs, but subsequent
                # packets can. Resume at the framed boundary, not wherever the
                # body recognizer stopped (including unrecognized S2K fields).
            stream.seek(packet_end)
            if not partial:
                break
    return False


def digest_scan(path: Path, source: bool = False) -> tuple[str, set[str]]:
    """SHA-256 plus the private-data kinds found in the bytes (fx-relbeta).
    Blocks overlap by 64 bytes so a marker across a boundary is still seen."""
    result, kinds, tail = hashlib.sha256(), set(), b""
    with path.open("rb") as stream:
        if binary_secret_key(stream):
            kinds.add("private key")
        stream.seek(0)
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
            window = tail + block
            if (SOURCE_PRIVATE_KEY if source else PRIVATE_KEY).search(window):
                kinds.add("private key")
            if not source and HOST_PATH.search(window):
                kinds.add(HOST_KIND)
            tail = window[-64:]
    return result.hexdigest(), kinds


def host_path_spans(path: Path) -> list[tuple[int, int]]:
    """Byte ranges of every HOST_PATH match in a file (fx-relaudit round 2).
    Blocks overlap by 64 bytes; a match is recorded once, by its start."""
    spans, tail, base = {}, b"", 0
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            window = tail + block
            origin = base - len(tail)
            for match in HOST_PATH.finditer(window):
                spans.setdefault(origin + match.start(), origin + match.end())
            base += len(block)
            tail = window[-64:]
    return sorted(spans.items())


def host_paths_within(path: Path, extents: list[tuple[int, int]]) -> bool:
    """True when every host-path match of the file lies wholly inside one of
    the extents (lead decision 5: the allowed file's own bytes in a raw image)."""
    merged = []
    for start, end in sorted(extents):
        if merged and start <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], end)
        else:
            merged.append([start, end])
    spans = host_path_spans(path)
    return bool(spans) and all(any(a <= s and e <= b for a, b in merged) for s, e in spans)


def fat_file_extents(image: Path, name: str, size: int, root: Path = ROOT) -> list[tuple[int, int]]:
    """Raw byte ranges holding a FAT file's `size` content bytes, in file
    order: the cluster chain from mtools' mshowfat, placed with the volume's
    BPB (Microsoft FAT specification 1.03, sections 3-4: reserved sectors,
    FAT copies, root directory and data region; cluster 2 is the first data
    cluster). Slack after the last content byte is not part of the file."""
    volume = fat_volume(image)
    require(volume is not None, "payload is not a FAT image")
    offset = int(volume.rpartition("@@")[2]) if "@@" in volume else 0
    with image.open("rb") as stream:
        stream.seek(offset)
        boot = stream.read(512)
    per_cluster = boot[13] * 512
    reserved, fats = struct.unpack_from("<H", boot, 14)[0], boot[16]
    roots = struct.unpack_from("<H", boot, 17)[0]
    fat = struct.unpack_from("<H", boot, 22)[0] or struct.unpack_from("<I", boot, 36)[0]
    data = offset + (reserved + fats * fat) * 512 + (roots * 32 + 511) // 512 * 512
    listing = command("mshowfat", "-i", volume, "::/" + name, root=root)
    clusters = []
    for first, last in re.findall(r"<(\d+)(?:-(\d+))?>", listing):
        clusters += range(int(first), int(last or first) + 1)
    require(clusters and all(c >= 2 for c in clusters), f"no FAT cluster chain: {name}")
    extents, remaining = [], size
    for cluster in clusters:
        if remaining <= 0:
            break
        start = data + (cluster - 2) * per_cluster
        extents.append((start, start + min(per_cluster, remaining)))
        remaining -= per_cluster
    require(remaining <= 0 and len(extents) == len(clusters), f"FAT cluster chain differs from file size: {name}")
    return extents


def extent_digest(image: Path, extents: list[tuple[int, int]]) -> str:
    result = hashlib.sha256()
    with image.open("rb") as stream:
        for start, end in extents:
            stream.seek(start)
            while start < end:
                block = stream.read(min(1024 * 1024, end - start))
                require(block, "truncated FAT extent")
                result.update(block)
                start += len(block)
    return result.hexdigest()


def blank(path: Path) -> bool:
    with path.open("rb") as stream:
        return all(not block.strip(b"\0") for block in iter(lambda: stream.read(1024 * 1024), b""))


def readable_tar(path: Path) -> bool:
    try:
        # TarFile.open also accepts a zero end block as an empty tar. Require
        # a physical first header instead, without consuming extension data
        # or losing a damaged real archive to another format's recognizer.
        with path.open("rb") as source:
            header = source.read(512)
        tarfile.TarInfo.frombuf(header, tarfile.ENCODING, "surrogateescape")
        return (header[257:265] == tarfile.GNU_MAGIC
                or header[257:263] == b"ustar\0"
                or header[257:265] == b"\0" * 8)
    except (tarfile.HeaderError, ValueError, OSError):
        return False


def decode_one(source, dest, decoder, length: int | None = None) -> int:
    """Decode exactly one stream, with bounded buffers and no ignored input.

    High-level bz2/lzma readers discard invalid tails, gzip accepts zero
    padding, and ZipExtFile can stop before its declared compressed size.
    Their incremental decoders expose eof/unused_data instead. A second
    stream is refused too: checking concatenated output alone misses views
    beginning at later stream boundaries (the Round 15 split-content class).
    """
    pending, produced = b"", 0
    deflated = hasattr(decoder, "unconsumed_tail")
    while not decoder.eof:
        if deflated or decoder.needs_input:
            block, pending = pending, b""
            if not block:
                block = source.read(65536 if length is None else min(65536, length))
                if length is not None:
                    length -= len(block)
                if not block:
                    raise EOFError("truncated compressed archive")
        else:
            block = b""
        output = decoder.decompress(block, max_length=65536)
        dest.write(output)
        produced += len(output)
        if deflated:
            pending = decoder.unconsumed_tail
    if decoder.unused_data or pending or (source.read(1) if length is None else length):
        raise OSError("ignored bytes after compressed archive stream")
    return produced


@contextmanager
def open_compressed(path: Path, scratch: Path, signature: bytes):
    decoder = (zlib.decompressobj(31) if signature == b"\x1f\x8b" else
               bz2.BZ2Decompressor() if signature == b"BZh" else
               lzma.LZMADecompressor(format=lzma.FORMAT_XZ, memlimit=MAX_XZ_MEMORY))
    with path.open("rb") as source, tempfile.TemporaryFile(dir=scratch) as dest:
        try:
            decode_one(source, dest, decoder)
        except zlib.error as error:
            raise OSError("invalid gzip archive") from error
        dest.seek(0)
        yield dest


class PhysicalTarInfo(tarfile.TarInfo):
    """Retain extension headers which TarFile normally hides from iteration."""
    def _proc_member(self, archive):
        require(self.type != tarfile.GNUTYPE_SPARSE, "sparse tar archive refused")
        archive.physical_headers.append((self.offset, self))
        return super()._proc_member(archive)


class PhysicalTarFile(tarfile.TarFile):
    def __init__(self, *args, **kwargs):
        self.physical_headers = []
        super().__init__(*args, tarinfo=PhysicalTarInfo, **kwargs)


def lzma_alone_header(data: bytes) -> bool:
    """A possible FORMAT_ALONE header, requiring a bounded decode to identify.

    Dictionary and output sizes are arbitrary unsigned fields, not magic.
    FORMAT_AUTO's picky checks exclude streams FORMAT_ALONE can decode.
    """
    if len(data) < 14 or data[13] != 0 or data[0] >= 225:
        return False
    lc, lp = data[0] % 9, (data[0] // 9) % 5
    return lc + lp <= 4


def lzma_alone_hint(data: bytes) -> bool:
    """Retain earlier refusals of damaged, auto-identifiable containers.

    This hint is never used to exclude a stream from FORMAT_ALONE decoding.
    """
    dictionary = int.from_bytes(data[1:5], "little")
    valid_dictionary = dictionary in (0, 1, 0xffffffff) or any(
        dictionary == n << shift for n in (2, 3) for shift in range(31))
    size = int.from_bytes(data[5:13], "little")
    return valid_dictionary and (size == 0xffffffffffffffff or size < 1 << 38)


class UnrecognizedLzmaError(lzma.LZMAError):
    """A magic-less probe failed without any decoded output across streams."""


@contextmanager
def open_lzma_alone(path: Path, scratch: Path, *, repository_probe: bool = False):
    """Identify and decode .lzma with bounded memory, input, output and time.

    Spool into scratch, never RAM; only a complete decode identifies a new
    stream. Invalid non-magic data is not an archive, but truncation, resource
    limits and errors in already identified containers fail closed. Yield
    None for opaque data, or (decoded file, stream-end offsets). Offsets are
    spooled too, so many empty streams cannot grow an in-memory index. The
    caller enforces the release policy on the number of decoded streams.
    """
    with path.open("rb") as source, tempfile.TemporaryFile(dir=scratch) as dest, \
            tempfile.TemporaryFile(dir=scratch) as ends:
        # A non-magic binary header can declare a multi-GiB dictionary. Probe
        # it with a smaller window before calling it an archive. Before that
        # window fills, every possible valid back-reference still fits, so an
        # early data error proves it is invalid even with the declared window.
        # A successful or inconclusive oversized probe refuses the memory
        # limit; it never supplies rewritten content to the recursive audit.
        window = max(4096, MAX_LZMA_MEMORY - 1024 * 1024)
        start, consumed, produced, completed = time.monotonic(), 0, 0, 0
        pending = b""
        while True:
            require(time.monotonic() - start < MAX_LZMA_SECONDS, "LZMA archive time limit exceeded")
            # unused_data belongs to the next stream. Reuse it instead of
            # rereading overlapping chunks or counting those bytes twice.
            if len(pending) < 14:
                extra = source.read(min(14 - len(pending), MAX_LZMA_INPUT - consumed + 1))
                consumed += len(extra)
                require(consumed <= MAX_LZMA_INPUT, "LZMA archive input limit exceeded")
                pending += extra
            if not pending:
                break
            header = pending[:14]
            if completed and not lzma_alone_header(header):
                error = lzma.LZMAError if produced else UnrecognizedLzmaError
                raise error("invalid trailing LZMA stream")
            oversized = int.from_bytes(header[1:5], "little") > window
            decoder = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE, memlimit=MAX_LZMA_MEMORY)
            stream_input, stream_output = 0, 0
            try:
                while not decoder.eof:
                    require(time.monotonic() - start < MAX_LZMA_SECONDS, "LZMA archive time limit exceeded")
                    block = b""
                    if decoder.needs_input:
                        if pending:
                            block, pending = pending, b""
                        else:
                            chunk = 1 if repository_probe and not produced else 32768
                            block = source.read(min(chunk, MAX_LZMA_INPUT - consumed + 1))
                            consumed += len(block)
                            require(consumed <= MAX_LZMA_INPUT, "LZMA archive input limit exceeded")
                    if oversized and not stream_input:
                        block = block[:1] + window.to_bytes(4, "little") + block[5:]
                    stream_input += len(block)
                    if decoder.needs_input and not block:
                        size = int.from_bytes(header[5:13], "little")
                        if (not completed and not stream_output and stream_input < 18
                                and not lzma_alone_hint(header)
                                and MAX_LZMA_OUTPUT < size < 0xffffffffffffffff):
                            # Opaque ICO headers may fit the properties byte
                            # but cannot even initialize a range coder.
                            yield None
                            return
                        error = EOFError if produced else UnrecognizedLzmaError
                        raise error("truncated LZMA archive")
                    # Observe the first byte separately: a corrupt stream can
                    # otherwise raise within a large call and discard its output.
                    chunk = 1 if repository_probe and not produced else 32768
                    decoded = decoder.decompress(block, max_length=min(chunk, MAX_LZMA_OUTPUT - produced + 1))
                    produced += len(decoded)
                    stream_output += len(decoded)
                    require(produced <= MAX_LZMA_OUTPUT, "LZMA archive output limit exceeded")
                    require(time.monotonic() - start < MAX_LZMA_SECONDS, "LZMA archive time limit exceeded")
                    dest.write(decoded)
            except UnrecognizedLzmaError:
                raise
            except lzma.LZMAError as error:
                # Preserve ordinary-data classification for unrecognized
                # probes. Repository eligibility probes cannot ignore output;
                # across empty streams, only zero output can qualify for a pin.
                require("Memory usage limit" not in str(error), "LZMA archive memory limit exceeded")
                if ((repository_probe and produced) or completed or lzma_alone_hint(header)
                        or (oversized and stream_output + 32768 >= window)):
                    if not produced:
                        raise UnrecognizedLzmaError(str(error)) from error
                    raise
                yield None
                return
            require(not oversized, "LZMA archive memory limit exceeded")
            pending = decoder.unused_data
            del decoder  # Release this dictionary before allocating the next.
            completed += 1
            ends.write(dest.tell().to_bytes(8, "big"))
        dest.seek(0)
        ends.seek(0)
        yield dest, ends


def validate_zip_names(path: Path, archive: zipfile.ZipFile, *, source_member: bool) -> None:
    """Check both raw headers, including directories ZipFile.open never reads.

    ZipInfo.filename has already lost any NUL suffix. orig_filename retains
    the central name, but only the header bytes reveal local/central mismatch.
    Offsets and fixed header sizes follow APPNOTE 4.3.7 and 4.3.12; ZipFile
    supplies ZIP64/preamble-adjusted local offsets and central start offset.
    """
    with path.open("rb") as raw:
        central_offset = archive.start_dir
        for entry in archive.infolist():
            safe_name(entry.orig_filename, source_member=source_member)
            raw.seek(central_offset)
            central = raw.read(46)
            require(len(central) == 46 and central[:4] == b"PK\x01\x02", "invalid ZIP central header")
            length, extra, comment = struct.unpack_from("<HHH", central, 28)
            central_name = raw.read(length)
            require(len(central_name) == length, "truncated ZIP central name")
            central_offset = raw.tell() + extra + comment
            raw.seek(entry.header_offset)
            local = raw.read(30)
            require(len(local) == 30 and local[:4] == b"PK\x03\x04", "invalid ZIP local header")
            length = struct.unpack_from("<H", local, 26)[0]
            local_name = raw.read(length)
            require(len(local_name) == length, "truncated ZIP local name")
            require(not any(c < 32 or c == 127 for c in central_name + local_name),
                    "control-character ZIP name")
            require(local_name == central_name, "ZIP header name mismatch")
            flags = struct.unpack_from("<H", central, 8)[0]
            require((struct.unpack_from("<H", local, 6)[0] ^ flags) & 0x800 == 0,
                    "ZIP header name encoding mismatch")
            try:
                name = central_name.decode("utf-8" if flags & 0x800 else archive.metadata_encoding or "cp437")
            except UnicodeDecodeError as error:
                raise Refusal("invalid ZIP name encoding") from error
            require(not any(127 <= ord(c) <= 159 for c in name), "control-character ZIP name")
            safe_name(name, source_member=source_member)
            require(name == entry.orig_filename == entry.filename, "ZIP decoded name mismatch")


def zip_layout(path: Path, archive: zipfile.ZipFile):
    """Account for every physical ZIP record; return metadata/data views.

    Offsets must be physical, with no ZipFile preamble adjustment. APPNOTE
    descriptors and ZIP64 records are structural bytes, not arbitrary gaps.
    Unknown records, prefixes, holes, overlaps and trailers fail closed.
    """
    metadata, payloads = [], []
    with path.open("rb") as raw:
        def exact(length):
            data = raw.read(length)
            require(len(data) == length, "truncated ZIP archive record")
            return data

        def extras(offset, length, zip64=b""):
            end = offset + length
            seen64 = False
            while offset < end:
                require(end - offset >= 4, "invalid ZIP extra field")
                raw.seek(offset)
                kind, size = struct.unpack("<HH", exact(4))
                require(offset + 4 + size <= end, "truncated ZIP extra field")
                if kind == 1:
                    require(not seen64 and exact(size) == zip64, "invalid ZIP64 extra values")
                    seen64 = True
                else:
                    metadata.append((offset + 4, size))
                offset += 4 + size
            require(not zip64 or seen64, "missing ZIP64 extra field")

        cursor = 0
        for entry in sorted(archive.infolist(), key=lambda e: e.header_offset):
            require(entry.header_offset == cursor, "ZIP archive prefix, gap or overlap refused")
            raw.seek(cursor)
            header = exact(30)
            require(header[:4] == b"PK\x03\x04", "invalid ZIP local record")
            flags, method = struct.unpack_from("<HH", header, 6)
            require(flags == entry.flag_bits and method == entry.compress_type,
                    "ZIP local/central flags or method mismatch")
            require(not flags & 1, "encrypted ZIP archive refused")
            name, extra = struct.unpack_from("<HH", header, 26)
            compressed, size = struct.unpack_from("<II", header, 18)
            zip64 = b"".join(struct.pack("<Q", value) for declared, value in
                              ((size, 0 if flags & 8 else entry.file_size),
                               (compressed, 0 if flags & 8 else entry.compress_size)) if declared == 0xffffffff)
            extras(cursor + 30 + name, extra, zip64)
            data = cursor + 30 + name + extra
            payloads.append((data, entry))
            cursor = data + entry.compress_size
            if flags & 8:
                raw.seek(cursor)
                crc = exact(4)
                if crc == b"PK\x07\x08":
                    cursor += 4
                    crc = exact(4)
                wide = struct.unpack_from("<II", header, 18) == (0xffffffff, 0xffffffff)
                sizes = struct.unpack("<QQ" if wide else "<II", exact(16 if wide else 8))
                require(int.from_bytes(crc, "little") == entry.CRC
                        and sizes == (entry.compress_size, entry.file_size), "invalid ZIP data descriptor")
                cursor += 20 if wide else 12
            else:
                crc, compressed, size = struct.unpack_from("<III", header, 14)
                require(crc == entry.CRC and compressed in (entry.compress_size, 0xffffffff)
                        and size in (entry.file_size, 0xffffffff), "ZIP local/central size or CRC mismatch")
        require(cursor == archive.start_dir, "ZIP archive data/directory gap refused")
        start = cursor
        for entry in archive.infolist():
            raw.seek(cursor)
            header = exact(46)
            require(header[:4] == b"PK\x01\x02", "invalid ZIP central record")
            name, extra, comment = struct.unpack_from("<HHH", header, 28)
            compressed, size = struct.unpack_from("<II", header, 20)
            disk = struct.unpack_from("<H", header, 34)[0]
            offset = struct.unpack_from("<I", header, 42)[0]
            zip64 = b"".join(struct.pack("<Q", value) for declared, value in
                              ((size, entry.file_size), (compressed, entry.compress_size),
                               (offset, entry.header_offset)) if declared == 0xffffffff)
            if disk == 0xffff:
                zip64 += struct.pack("<I", 0)
            require(disk in (0, 0xffff), "multi-disk ZIP archive refused")
            extras(cursor + 46 + name, extra, zip64)
            metadata.append((cursor + 46 + name + extra, comment))
            # A local offset changed by ZipFile's concatenation support is
            # evidence of a preamble even when the first physical offset is 0.
            offset = struct.unpack_from("<I", header, 42)[0]
            require(offset == entry.header_offset or offset == 0xffffffff,
                    "ZIP archive adjusted local offset refused")
            cursor += 46 + name + extra + comment
        central_size = cursor - start
        raw.seek(cursor)
        signature = exact(4)
        wide = signature == b"PK\x06\x06"
        if wide:
            record = signature + exact(52)
            length = struct.unpack_from("<Q", record, 4)[0]
            require(length >= 44, "invalid ZIP64 archive record")
            disks = struct.unpack_from("<II", record, 16)
            counts = struct.unpack_from("<QQ", record, 24)
            size, offset = struct.unpack_from("<QQ", record, 40)
            require(disks == (0, 0) and counts == (len(archive.infolist()),) * 2
                    and (size, offset) == (central_size, start), "invalid ZIP64 directory bounds")
            metadata.append((cursor + 56, length - 44))
            raw.seek(cursor + 12 + length)
            locator = exact(20)
            require(locator[:4] == b"PK\x06\x07" and struct.unpack_from("<IQI", locator, 4) == (0, cursor, 1),
                    "invalid ZIP64 locator")
            cursor += 12 + length + 20
            signature = exact(4)
        require(signature == b"PK\x05\x06", "ZIP archive directory trailer refused")
        end = signature + exact(18)
        disk, central_disk, count, total, size, offset, comment = struct.unpack_from("<HHHHIIH", end, 4)
        require(disk == central_disk == 0 and count == total
                and (count == len(archive.infolist()) or wide and count == 0xffff)
                and (size == central_size or wide and size == 0xffffffff)
                and (offset == start or wide and offset == 0xffffffff), "invalid ZIP archive directory bounds")
        metadata.append((cursor + 22, comment))
        require(cursor + 22 + comment == path.stat().st_size, "ZIP archive comment trailer refused")
    return metadata, payloads


def git_bytes(root: Path, commit: str, path: str) -> bytes:
    result = subprocess.run(["git", "show", f"{commit}:{path}"], cwd=root,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    require(result.returncode == 0, f"missing {path} at source commit {commit}")
    return result.stdout


def git_json(root: Path, commit: str, path: str) -> dict:
    return json.loads(git_bytes(root, commit, path))


def safe_name(name: str, *, source_member: bool = False) -> str:
    require(isinstance(name, str) and name and not any(ord(c) < 32 or ord(c) == 127 for c in name),
            "empty or control-character payload path")
    if source_member:
        # Source tarballs stay intact under SOURCES/. POSIX filenames may use
        # colons (e.g. upstream fuzz corpora), unlike paths placed on the CD.
        require(not name.startswith(("/", "\\")) and "\\" not in name
                and not re.match(r"^[A-Za-z]:/", name), f"unsafe source path: {name}")
    name = name.replace("\\", "/")
    require(not name.startswith("//") and (source_member or ":" not in name), f"unsafe path: {name}")
    parts = name.lstrip("/").rstrip("/").split("/")
    require(all(p not in ("", ".", "..") for p in parts), f"unsafe path: {name}")
    lower = "/" + "/".join(parts).casefold() + "/"
    require(not any("/" + p + "/" in lower for p in PRIVATE_ROOTS)
            and "/mswin98rskt/" not in lower, f"private payload path: {name}")
    return "/".join(parts)


PRIVATE_DUPLICATE_KEYS = {"repository_path", "sha256", "size", "provenance", "private_path"}
# An upstream origin: a URL, or a package version such as "2.2" or "3.08a".
UPSTREAM_ORIGIN = re.compile(r"https?://[^\s/]+/\S*|\b[0-9]+(?:\.[0-9]+)+[a-z]?\b")


def under_root(path: str, roots, *, strict: bool = False) -> bool:
    """`path` is a root or lies below one (strict: only below one)."""
    folded = path.casefold()
    return any((not strict and folded == r.casefold().rstrip("/")) or folded.startswith(r.casefold().rstrip("/") + "/")
               for r in roots)


def validate_private_duplicate(row, roots) -> None:
    """fx-relaudit round 3: one explicit row for a public tracked file whose
    bytes equal a private-root file. `repository_path` is the public file
    (outside every private root), `private_path` the private file it
    duplicates (inside one), with the SHA-256, size and upstream provenance
    (URL or package and version) of those bytes."""
    def relative(value):
        return (isinstance(value, str) and value == value.strip() and not value.startswith("/")
                and "\\" not in value and not any(ord(c) < 32 or ord(c) == 127 for c in value)
                and all(p not in ("", ".", "..") for p in value.split("/")))
    try:
        public = (relative(row["repository_path"])
                  and safe_name(row["repository_path"], source_member=True) == row["repository_path"])
    except (Refusal, KeyError, TypeError):
        public = False
    require(isinstance(row, dict) and set(row) == PRIVATE_DUPLICATE_KEYS and public
            and not under_root(row["repository_path"], roots)
            and relative(row["private_path"]) and under_root(row["private_path"], roots, strict=True)
            and isinstance(row["sha256"], str) and SHA256.fullmatch(row["sha256"])
            and type(row["size"]) is int and row["size"] > 0
            and isinstance(row["provenance"], str) and UPSTREAM_ORIGIN.search(row["provenance"]),
            "invalid private-duplicate row (repository_path, sha256, size, provenance, private_path)")


def records(rows: list[dict]) -> dict[str, dict]:
    require(isinstance(rows, list) and rows, "missing payload records")
    result = {}
    for row in rows:
        name = safe_name(row["path"]).casefold()
        require(name not in result, f"duplicate payload path: {name}")
        require(isinstance(row.get("sha256"), str) and SHA256.fullmatch(row["sha256"])
                and type(row.get("size")) is int and row["size"] >= 0,
                f"invalid payload record: {name}")
        result[name] = row
    return result


def verify_file(path: Path, row: dict) -> None:
    require(path.is_file() and not path.is_symlink(), f"missing or linked payload: {path.name}")
    require(path.stat().st_size == row["size"] and digest(path) == row["sha256"],
            f"payload hash/size mismatch: {path.name}")


def fat_volume(image: Path) -> str | None:
    size = image.stat().st_size
    # FreeDOS's checked-in boot records are source, not volume images. Their
    # BPBs may still contain placeholders awaiting the filesystem installer.
    if size <= 1024:
        return None
    with image.open("rb") as stream:
        boot = stream.read(512)
        if len(boot) != 512 or boot[510:] != b"\x55\xaa":
            return None
        if boot[0] not in (0xEB, 0xE9) or struct.unpack_from("<H", boot, 11)[0] != 512:
            if boot[450] not in (1, 4, 6, 0x0B, 0x0C, 0x0E):
                return None
            offset = struct.unpack_from("<I", boot, 454)[0] * 512
            require(offset >= 512, "invalid FAT partition offset")
            stream.seek(offset)
            boot = stream.read(512)
        else:
            offset = 0
    require(len(boot) == 512 and struct.unpack_from("<H", boot, 11)[0] == 512
            and boot[13] in (1, 2, 4, 8, 16, 32, 64, 128), "invalid FAT BPB")
    reserved = struct.unpack_from("<H", boot, 14)[0]
    fat = struct.unpack_from("<H", boot, 22)[0] or struct.unpack_from("<I", boot, 36)[0]
    sectors = struct.unpack_from("<H", boot, 19)[0] or struct.unpack_from("<I", boot, 32)[0]
    available = size - offset
    if not ((sectors and available >= sectors * 512) or available > (reserved + fat) * 512):
        return None
    return str(image) + (f"@@{offset}" if offset else "")


def repository_fixture_name(name: str) -> bool:
    """Only ordinary test data may receive a repository decompression exception."""
    lower = name.casefold()
    suffixes = TAR_SUFFIXES + tuple(r[2] for r in COMPRESSED_FORMATS) + (
        ".zip", ".lzma", ".7z", ".rar", ".cab", ".ar", ".arj", ".lzip", ".lz", ".z",
        ".key", ".pem", ".asc", ".pgp", ".gpg", ".kbx", ".p12", ".pfx", ".der", ".ppk")
    return (name.startswith("tests/") and not lower.endswith(suffixes)
            and not KEY_NAME.fullmatch(PurePosixPath(name).name))


def cab_checksum(data: bytes, value: int = 0) -> int:
    """[MS-CAB] 3.1: XOR of little-endian 32-bit words; the remainder word is
    built from the last remainder byte backwards (libmspack cabd_checksum)."""
    end = len(data) & ~3
    for (word,) in struct.iter_unpack("<I", data[:end]):
        value ^= word
    return value ^ int.from_bytes(data[end:], "big")


def member_text(raw: bytes, utf8: bool, kind: str) -> str:
    """Decode an archive member name strictly; C0/C1 controls never pass."""
    try:
        text = raw.decode("utf-8" if utf8 else "ascii")
    except UnicodeDecodeError as error:
        raise Refusal(f"invalid {kind} name encoding") from error
    require(text and not any(ord(c) < 32 or 127 <= ord(c) <= 159 for c in text),
            f"empty or control-character {kind} name")
    return text


def cabinet_layout(path: Path) -> tuple[list, list[dict], list[dict]]:
    """Account for every byte of one [MS-CAB] cabinet; return (metadata views,
    folders, files). The header, folder table, file table and the data blocks
    of each folder are contiguous and end at cbCabinet, the file size. Reserved
    fields must be zero; application reserve areas are returned as metadata
    views. Cabinet sets (PREV/NEXT), split blocks, continued files, unknown
    flags, attributes or compression types, and folder bytes no file owns are
    refused. Quantum and LZX folders are laid out here but never decoded."""
    size = path.stat().st_size
    with path.open("rb") as raw:
        def exact(length):
            data = raw.read(length)
            require(len(data) == length, "truncated cabinet archive")
            return data

        (signature, reserved1, total, reserved2, files_offset, reserved3, minor, major,
         folder_count, file_count, flags, _set, _index) = struct.unpack("<4sIIIIIBBHHHHH", exact(36))
        require(signature == CABINET_MAGIC and not (reserved1 or reserved2 or reserved3)
                and (major, minor) == (1, 3), "invalid cabinet header")
        require(total == size, "cabinet size differs from the file (ignored or missing bytes)")
        require(not flags & ~0x0004, "cabinet set or unknown cabinet flags refused")
        metadata, header_reserve, folder_reserve, data_reserve = [], 0, 0, 0
        if flags & 0x0004:
            header_reserve, folder_reserve, data_reserve = struct.unpack("<HBB", exact(4))
            require(header_reserve <= 60000, "invalid cabinet reserve size")
            metadata.append((raw.tell(), header_reserve))
            exact(header_reserve)
        require(folder_count and file_count, "empty cabinet refused")
        folders = []
        for _ in range(folder_count):
            start, blocks, method = struct.unpack("<IHH", exact(8))
            # typeCompress: NONE and MSZIP carry no parameters; Quantum (2) and
            # LZX (3) keep their level/window in the high bits ([MS-CAB] 2.2).
            require(method in (0, 1) or method & 0x000F in (2, 3), "unknown cabinet compression")
            metadata.append((raw.tell(), folder_reserve))
            exact(folder_reserve)
            folders.append({"start": start, "blocks": blocks, "method": method, "data": [], "size": 0})
        require(raw.tell() == files_offset, "cabinet gap or overlap before the file table")
        files = []
        for _ in range(file_count):
            length, offset, folder, _date, _time, attributes = struct.unpack("<IIHHHH", exact(16))
            start = raw.tell()
            name, terminator, _ = raw.read(257).partition(b"\0")
            require(terminator, "unterminated or oversized cabinet member name")
            raw.seek(start + len(name) + 1)
            require(folder < folder_count, "cabinet file continued across cabinets or invalid folder")
            require(not attributes & ~CAB_ATTRIBUTES, "reserved cabinet file attributes refused")
            text = member_text(name, bool(attributes & 0x80), "cabinet")
            files.append({"name": text.replace("\\", "/"), "length": length, "offset": offset,
                          "folder": folder})
        cursor = raw.tell()
        # fx-relaudit round 3: one output budget for the whole cabinet, since
        # the audit decodes every folder into scratch before reading members.
        output = 0
        for folder in folders:
            require(folder["start"] == cursor, "cabinet data gap or overlap refused")
            for _ in range(folder["blocks"]):
                raw.seek(cursor)
                checksum, packed, unpacked = struct.unpack("<IHH", exact(8))
                metadata.append((cursor + 8, data_reserve))
                data = cursor + 8 + data_reserve
                require(0 < unpacked <= CAB_BLOCK, "split or oversized cabinet data block")
                require(packed == unpacked if folder["method"] == 0 else
                        2 < packed <= CAB_MSZIP_INPUT if folder["method"] == 1 else packed > 0,
                        "invalid cabinet data block size")
                folder["data"].append((cursor + 4, data, packed, checksum))
                folder["size"] += unpacked
                output += unpacked
                require(output <= MAX_CAB_OUTPUT, "cabinet output limit exceeded")
                cursor = data + packed
                require(cursor <= size, "truncated cabinet data block")
        require(cursor == size, "ignored bytes after cabinet data")
    for index, folder in enumerate(folders):
        position = 0
        for row in sorted((f for f in files if f["folder"] == index), key=lambda f: (f["offset"], f["length"])):
            require(row["offset"] == position, "cabinet folder gap or overlap refused")
            position += row["length"]
        require(position == folder["size"], "cabinet folder bytes outside its files refused")
    return [view for view in metadata if view[1]], folders, files


def decode_cabinet_folder(path: Path, folder: dict, dest) -> None:
    """Stored or MSZIP folder data, verified block by block ([MS-MCI] 2: one
    complete RFC 1951 stream per block after the CK signature, history kept
    across blocks). Every block must end exactly at its declared sizes."""
    require(folder["method"] in (0, 1),
            f"unsupported cabinet compression {folder['method']:#06x} (Quantum/LZX)")
    window = b""
    with path.open("rb") as raw:
        for sizes, offset, packed, checksum in folder["data"]:
            raw.seek(sizes)
            header = raw.read(4)
            raw.seek(offset)
            data = raw.read(packed)
            require(len(header) == 4 and len(data) == packed, "truncated cabinet data block")
            unpacked = struct.unpack("<HH", header)[1]
            require(not checksum or cab_checksum(header, cab_checksum(data)) == checksum,
                    "cabinet data checksum mismatch")
            if folder["method"] == 0:
                output = data
            else:
                require(data[:2] == b"CK", "invalid MSZIP block signature")
                decoder = zlib.decompressobj(-15, zdict=window) if window else zlib.decompressobj(-15)
                output = decoder.decompress(data[2:], unpacked + 1)
                require(decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail
                        and len(output) == unpacked, "invalid MSZIP block")
            dest.write(output)
            window = (window + output)[-CAB_BLOCK:]


def ar_layout(path: Path, *, source_member: bool) -> tuple[list, list[tuple[str, int, int]]]:
    """Common ar format (FreeBSD ar(5)): return (metadata views, members).

    Header fields are left-aligned digits padded with spaces; odd members end
    with a newline pad; the archive ends after the last member. GNU/SVR4 "/"
    and "/SYM64/" symbol tables come first, the "//" name table before every
    member; BSD "#1/N" names precede their data and "__.SYMDEF" tables come
    first. Tables are audited as metadata views. Duplicate names are refused."""
    size = path.stat().st_size
    metadata, members, names, table = [], [], set(), None
    symbol_tables = (b"/", b"/SYM64/", b"__.SYMDEF", b"__.SYMDEF SORTED", b"__.SYMDEF_64", b"__.SYMDEF_64 SORTED")
    with path.open("rb") as raw:
        require(raw.read(8) == AR_MAGIC, "invalid ar archive header")
        cursor, index = 8, 0
        while cursor < size:
            raw.seek(cursor)
            header = raw.read(60)
            require(len(header) == 60 and header[58:] == b"`\n", "invalid ar member header")
            for start, end, digits in ((16, 28, b"0123456789"), (28, 34, b"0123456789"),
                                       (34, 40, b"0123456789"), (40, 48, b"01234567"), (48, 58, b"0123456789")):
                value = header[start:end].rstrip(b" ")
                require(all(c in digits for c in value) and (value or start != 48), "invalid ar header field")
            length = int(header[48:58].rstrip(b" "))
            data, end = cursor + 60, cursor + 60 + length
            require(end <= size, "truncated ar member")
            field, name = header[:16].rstrip(b" "), None
            if field.startswith(b"#1/") and field[3:].isdigit():
                count = int(field[3:])
                require(count <= min(length, MAX_AR_NAME), "invalid BSD ar name length")
                name = raw.read(count).rstrip(b"\0")
                require(b"\0" not in name, "invalid BSD ar name")
                data, length = data + count, length - count
                if name in symbol_tables:
                    require(index == 0, "misplaced ar symbol table")
                    metadata.append((data, length))
                    name = None
            elif field in symbol_tables:
                require(index == 0, "misplaced ar symbol table")
                metadata.append((data, length))
            elif field == b"//":
                require(table is None and not members, "misplaced ar name table")
                table = (data, length)
                metadata.append(table)
            elif field[:1] == b"/" and field[1:].isdigit():
                offset = int(field[1:])
                require(table is not None and offset < table[1], "ar long name outside the name table")
                raw.seek(table[0] + offset)
                name, separator, _ = raw.read(min(MAX_AR_NAME + 2, table[1] - offset)).partition(b"/\n")
                require(separator, "unterminated ar long name")
            else:
                name = field[:-1] if field.endswith(b"/") else field
                require(b"/" not in name, "invalid ar member name")
            if name is not None:
                text = member_text(name, True, "ar")
                require(not text.startswith("/"), "absolute ar member name")
                safe_name(text, source_member=source_member)
                require(text not in names, "duplicate archive member")
                names.add(text)
                members.append((text, data, length))
            cursor = end
            if cursor & 1:
                raw.seek(cursor)
                require(raw.read(1) == b"\n", "invalid ar member padding")
                cursor += 1
            index += 1
    require(members, "empty ar archive refused")
    return [view for view in metadata if view[1]], members


def el_torito_catalog(data: bytes) -> bool:
    """A single-image El Torito 1.0 boot catalog (Phoenix/IBM, 1995, sections
    2.1-2.2): validation entry with word sum zero and key 55 AA, one
    initial/default entry with zero unused fields, then zero bytes only."""
    if len(data) != 2048:
        return False
    validation, initial = data[:32], data[32:64]
    return (validation[0] == 1 and validation[1] in (0, 1, 2, 0xEF) and validation[2:4] == b"\0\0"
            and validation[30:32] == b"\x55\xaa" and sum(struct.unpack("<16H", validation)) & 0xFFFF == 0
            and initial[0] in (0x88, 0x00) and initial[1] <= 4 and initial[5] == 0
            and not initial[12:].strip(b"\0") and not data[64:].strip(b"\0"))


def physical_path(disk: dict, logical: str) -> str:
    """Physical FAT path of a logical manifest path (fx-layout R3-4 placement)."""
    layout = disk.get("native_layout") or {}
    placement = layout.get("placement", {}) if layout.get("active_layout") else {}
    folded = {k.casefold(): v for k, v in placement.items()}
    return folded.get(logical.casefold(), logical)


def physical_payloads(disk: dict, image: Path, scratch: Path, root: Path = ROOT) -> list[dict]:
    """FAT records of a disk manifest in its image's physical layout.

    Layout-1 images keep logical names in the manifest and move the bytes:
    native_layout.placement names each moved payload, and the boot marker is
    an image file outside the payload list bound by marker_sha256. Layout 0
    returns the manifest rows unchanged (docs/validation/fx-layout.md R3-4)."""
    layout = disk.get("native_layout") or {}
    rows = disk["payloads"]
    if not layout.get("active_layout"):
        require(not layout.get("placement"), "native placement without an active layout")
        return rows
    placement, marker = layout.get("placement"), layout.get("marker")
    require(layout["active_layout"] == 1 and isinstance(placement, dict) and isinstance(marker, str)
            and isinstance(layout.get("marker_sha256"), str) and SHA256.fullmatch(layout["marker_sha256"]),
            "invalid native layout record")
    logical = {safe_name(r["path"]).casefold() for r in rows}
    moved = {}
    for source, target in placement.items():
        key = safe_name(source).casefold()
        require(key in logical and key not in moved and isinstance(target, str),
                "native placement does not name exactly one payload")
        moved[key] = "/" + safe_name(target)
    physical = [dict(r, path=moved.get(safe_name(r["path"]).casefold(), r["path"])) for r in rows]
    with tempfile.TemporaryDirectory(dir=scratch, prefix="layout-") as temporary:
        copy = Path(temporary) / "marker"
        volume = fat_volume(image)
        require(volume is not None, "payload is not a FAT image")
        command("mcopy", "-i", volume, "::/" + safe_name(marker), str(copy), root=root)
        require(digest(copy) == layout["marker_sha256"], "native layout marker differs from the manifest")
        physical.append({"path": "/" + safe_name(marker), "sha256": layout["marker_sha256"],
                         "size": copy.stat().st_size})
    return physical


def iso_catalog_name(cd: dict) -> str | None:
    """The El Torito catalog path given to xorriso (-c), if recorded."""
    arguments = cd.get("iso_command") or []
    if "-c" not in arguments:
        return None
    position = arguments.index("-c") + 1
    require(position < len(arguments), "invalid ISO command record")
    return safe_name(arguments[position]).casefold()


def component_catalogue(path: Path | None) -> dict[str, str]:
    """COMPONEN/SETUP.LST file records: ISO name -> logical install path
    (the CIUKICMP1 format checked by build_cd.iso_manifest_records)."""
    if path is None:
        return {}
    try:
        lines = path.read_text(encoding="ascii").splitlines()
    except UnicodeDecodeError as error:
        raise Refusal("invalid ISO component catalogue") from error
    require(lines and lines[0] == "CIUKICMP1", "unsupported ISO component catalogue")
    result = {}
    for line in lines[1:]:
        fields = line.split("\t")
        if fields[0] != "F":
            continue
        require(len(fields) == 6 and re.fullmatch(r"F[0-9]{7}\.BIN", fields[2]), "invalid ISO component file record")
        name = ("componen/" + fields[2]).casefold()
        require(name not in result, "duplicate ISO component file")
        result[name] = fields[5]
    return result


class PayloadAudit:
    """Read live payloads, including nested FAT/ZIP/tar containers, fail closed.

    Hash private files lazily by matching size. Short generic files are excluded
    from the content guard, as in build_dos_image; reserved names still apply.
    Scratch storage lives on disk, never in the host's tmpfs.

    fx-relbeta: installed bytes (scan=True) are also scanned for private keys, the
    owner's logs and build-host home paths. Those hits are collected in
    `findings` (paths only, never content) so one dry run reports all of them;
    `installed` holds the SHA-256 of every scanned file for the notice check.
    scan=False retains the unconditional source private-key guard at every
    nesting level, without classifying source examples as installed bytes.
    """

    def __init__(self, root: Path, private_roots: list[str], free: set[str],
                 allowed_text: dict[str, str] | None = None, *,
                 public_test_keys: dict | None = None,
                 repository_sources: set[str] | None = None,
                 private_duplicates: list[dict] | None = None):
        self.root = root
        self.free = free
        # fx-relaudit round 2 (lead decision 5): upstream host-path text is
        # allowed only in one exact installed file. Keys are the audit labels
        # (where + name, case-folded) of its copies on each medium, values the
        # SHA-256 of the exact text; only the host-path kind is excused.
        self.allowed_text = dict(allowed_text or {})
        require(all(isinstance(k, str) and isinstance(v, str) and SHA256.fullmatch(v)
                    for k, v in self.allowed_text.items()), "invalid allowed host-text labels")
        self.findings: list[str] = []
        self.installed: set[str] = set()
        self.private: dict[int, list[Path]] = {}
        # size -> SHA-256 -> repository-relative private paths with those bytes
        self.private_digests: dict[int, dict[str, set[str]]] = {}
        self.keyring_roots = release_signing.private_keyring_roots(root)
        self.public_test_keys = []
        self.compressed_fixtures = []
        # archive SHA-256 -> tar member-padding row (see tar_layout)
        self.tar_member_padding: dict[str, dict] = {}
        self.repository_sources = repository_sources
        self.allowlist_hits: list[dict] = []
        allowlist = root / PUBLIC_TEST_KEYS
        data = public_test_keys
        if data is None and allowlist.exists():
            require(not allowlist.is_symlink(), "linked public test-key allowlist")
            data = json.loads(allowlist.read_text())
        if data is not None:
            require(data.get("schema_version") == 1 and isinstance(data.get("keys"), list),
                    "invalid public test-key allowlist")
            for row in data["keys"]:
                require(isinstance(row, dict) and isinstance(row.get("member_sha256"), str)
                        and SHA256.fullmatch(row["member_sha256"])
                        and isinstance(row.get("provenance"), str) and bool(row["provenance"].strip()),
                        "invalid public test-key allowlist row")
                if "repository_path" in row:
                    require("archive_sha256" not in row and "member" not in row
                            and isinstance(row["repository_path"], str)
                            and safe_name(row["repository_path"], source_member=True) == row["repository_path"],
                            "invalid repository test-key allowlist row")
                else:
                    require(isinstance(row.get("archive_sha256"), str) and SHA256.fullmatch(row["archive_sha256"])
                            and isinstance(row.get("member"), str)
                            and safe_name(row["member"], source_member=True) == row["member"],
                            "invalid upstream test-key allowlist row")
                self.public_test_keys.append(row)
            fixtures = data.get("compressed_fixtures", [])
            require(isinstance(fixtures, list), "invalid compressed-fixture allowlist")
            for row in fixtures:
                require(isinstance(row, dict)
                        and isinstance(row.get("member_sha256"), str) and SHA256.fullmatch(row["member_sha256"])
                        and type(row.get("size")) is int and row["size"] > 0
                        and isinstance(row.get("provenance"), str) and bool(row["provenance"].strip()),
                        "invalid compressed-fixture allowlist row")
                if "image_path" in row:
                    require(not any(k in row for k in ("repository_path", "archive_sha256", "member"))
                            and isinstance(row["image_path"], str)
                            and row["image_path"].startswith("/")
                            and safe_name(row["image_path"][1:]) == row["image_path"][1:]
                            and PurePosixPath(row["image_path"]).parent == PurePosixPath("/CiukiOS/System/Win32/Fixtures")
                            and PurePosixPath(row["image_path"]).name != "fixtures.json",
                            "invalid image compressed-fixture allowlist row")
                elif "volume_path" in row:
                    # fx-relaudit round 2 (lead decision 3): one explicit row per
                    # pinned public payload whose bytes merely fit the
                    # magic-less LZMA-alone header; never a class rule.
                    # Round 3: `volume` names the FAT volume image that holds
                    # it (its path in the top-level medium).
                    require(not any(k in row for k in ("repository_path", "archive_sha256", "member", "image_path"))
                            and isinstance(row["volume_path"], str)
                            and not row["volume_path"].startswith("/")
                            and safe_name(row["volume_path"]) == row["volume_path"]
                            and isinstance(row.get("volume"), str)
                            and not row["volume"].startswith("/")
                            and safe_name(row["volume"]) == row["volume"],
                            "invalid pinned-payload allowlist row")
                elif "repository_path" in row:
                    require("archive_sha256" not in row and "member" not in row
                            and isinstance(row["repository_path"], str)
                            and safe_name(row["repository_path"], source_member=True) == row["repository_path"]
                            and repository_fixture_name(row["repository_path"]),
                            "invalid repository compressed-fixture allowlist row")
                else:
                    require(isinstance(row.get("archive_sha256"), str) and SHA256.fullmatch(row["archive_sha256"])
                            and isinstance(row.get("member"), str)
                            and safe_name(row["member"], source_member=True) == row["member"],
                            "invalid upstream compressed-fixture allowlist row")
                self.compressed_fixtures.append(row)
            # Lead decision 2026-12-24 (1.0.0-beta.1 dry run): one explicit row per pinned
            # upstream release archive whose own tar writer left stale buffer bytes in member
            # data padding (X.Org libXfont 1.4.1, 2009). The archive SHA-256 pins every byte and
            # the row names its repository path and the exact number of such members; never a
            # class rule. Headers and the end blocks keep every check.
            padding = data.get("tar_member_padding", [])
            require(isinstance(padding, list), "invalid tar member-padding allowlist")
            for row in padding:
                require(isinstance(row, dict)
                        and set(row) == {"archive_sha256", "repository_path", "padded_members", "provenance"}
                        and isinstance(row["archive_sha256"], str) and SHA256.fullmatch(row["archive_sha256"])
                        and isinstance(row["repository_path"], str)
                        and safe_name(row["repository_path"], source_member=True) == row["repository_path"]
                        and type(row["padded_members"]) is int and row["padded_members"] > 0
                        and isinstance(row["provenance"], str) and bool(row["provenance"].strip()),
                        "invalid tar member-padding allowlist row")
                require(row["archive_sha256"] not in self.tar_member_padding, "duplicate tar member-padding row")
                self.tar_member_padding[row["archive_sha256"]] = row
        roots = set(PRIVATE_ROOTS + build_dos_image.LOCAL_PAYLOAD_DIRS + tuple(private_roots))
        for relative in roots:
            require(not Path(relative).is_absolute() and ".." not in Path(relative).parts,
                    "private roots must be repository-relative")
            folder = root / relative
            for path in folder.rglob("*") if folder.is_dir() else ():
                if path.is_file() and not path.is_symlink() and path.stat().st_size >= 64:
                    self.private.setdefault(path.stat().st_size, []).append(path)
        # fx-relaudit round 3: a public tracked file whose bytes equal a
        # private-root file passes the private-content guard only through its
        # own row, and only as that file's source member (private_duplicate).
        self.private_duplicates = list(private_duplicates or [])
        for row in self.private_duplicates:
            validate_private_duplicate(row, roots)
        require(len({r["repository_path"] for r in self.private_duplicates}) == len(self.private_duplicates),
                "duplicate private-duplicate row")
        # Labels of the decoded stream of each top-level \SOURCES archive,
        # mapped to that archive's SHA-256 (the container of its members).
        self.decoded_sources: dict[str, str] = {}

    def private_duplicate(self, name: str, where: str, sha: str, size: int, scan: bool,
                          container_sha: str | None, owners: set[str]) -> bool:
        """fx-relaudit round 3: a public tracked file with the bytes of a
        private-root file passes only as itself: a direct source member
        `ciukios/<repository_path>` of the decoded stream of a top-level
        \\SOURCES archive (never installed, renamed or nested), with the row's
        SHA-256 and size, and only when the private files with those bytes are
        exactly the one the row names."""
        if scan or container_sha is None or self.decoded_sources.get(where) != container_sha:
            return False
        row = next((r for r in self.private_duplicates
                    if name == "ciukios/" + r["repository_path"] and r["sha256"] == sha
                    and r["size"] == size and owners == {r["private_path"]}), None)
        if row is None:
            return False
        self.allowlist_hits.append(dict(row, private_duplicate=True, path=where + name))
        return True

    def tracked_fixture(self, name: str) -> bool:
        # Release assembly supplies the selected tree at the built commit.
        # Standalone host audits default to HEAD, never to untracked files.
        if self.repository_sources is None:
            self.repository_sources = {p.removeprefix("ciukios/")
                                       for p in source_files(self.root, "HEAD", ["tests/"])}
        return name in self.repository_sources

    def key_path(self, name: str) -> None:
        lower = "/" + name.casefold().strip("/") + "/"
        parts = PurePosixPath(name.casefold()).parts
        require(not any(p == "." or "/" + p.casefold() + "/" in lower for p in self.keyring_roots),
                f"private keyring path: {name}")
        require(not (parts[-1] == "secring.gpg" or "private-keys-v1.d" in parts),
                f"private GnuPG key file: {name}")

    def file(self, path: Path, name: str, scratch: Path, depth: int = 0,
             scan: bool = True, where: str = "", container_sha: str | None = None, *,
             repository_path: str | None = None, repository_tree: bool = False,
             archive_sha: str | None = None, image_fixture_sha: str | None = None,
             interpret: bool = True, volume_member: bool = False, volume: str | None = None,
             host_text_extents: list[tuple[int, int]] | None = None) -> None:
        """Audit one payload. interpret=False keeps every identity and content
        check of the bytes but reads no container view: only for a structure
        the caller has already validated (the El Torito catalog) or a trusted
        top-level image the caller audits itself with fat() (fx-relaudit).

        volume_member: a direct member of a FAT volume (only fat() passes it).
        volume: that volume's path in its medium, when fat() knows it.
        host_text_extents: byte ranges of the raw image that hold the allowed
        host-text file (only the CD boot-image caller passes them)."""
        require(depth <= MAX_AUDIT_DEPTH, "payload nesting limit exceeded")
        name = safe_name(name, source_member=not scan and depth > 0)
        self.key_path(name)
        base = PurePosixPath(name).name.upper()
        if scan:
            sha, kinds = digest_scan(path)
            self.installed.add(sha)
            label = where + name
            if HOST_KIND in kinds and sha not in self.free:
                # fx-relaudit round 2 (lead decision 5): the exact upstream
                # text in its exact file, or the raw boot image's bytes inside
                # that file's extent; nowhere else, and no other kind.
                if self.allowed_text.get(label.casefold()) == sha:
                    kinds.discard(HOST_KIND)
                    self.allowlist_hits.append({"allowed_host_text": True, "path": label, "sha256": sha,
                                                "size": path.stat().st_size})
                elif host_text_extents is not None and host_paths_within(path, host_text_extents):
                    kinds.discard(HOST_KIND)
                    self.allowlist_hits.append({"allowed_host_text": True, "path": label, "sha256": sha,
                                                "size": path.stat().st_size,
                                                "extents": [list(e) for e in host_text_extents]})
            if sha not in self.free:
                self.findings += [f"{kind} in installed file: {label}" for kind in sorted(kinds)]
                if KEY_NAME.fullmatch(PurePosixPath(name).name):
                    self.findings.append(f"private key file name: {label}")
                if OWNER_LOG.fullmatch(base) and not blank(path):
                    self.findings.append(f"owner log on the media: {label}")
        else:
            sha, kinds = digest_scan(path, source=True)
            if kinds == {"private key"}:
                row = next((r for r in self.public_test_keys if r["member_sha256"] == sha and
                            (("repository_path" in r and r["repository_path"] == repository_path)
                             or ("archive_sha256" in r and r["member"] == name
                                 and r["archive_sha256"] == container_sha))), None)
                if row is not None:
                    self.allowlist_hits.append(dict(row, path=where + name))
                    kinds.clear()
            require(not kinds, f"private key in source archive: {where + name}")
        require(not build_dos_image.REGISTERED_DATA.fullmatch(base),
                f"commercial game data: {name}")
        require(base not in build_dos_image.LOCAL_PAYLOAD_NAMES or sha in self.free,
                f"unpinned game payload: {name}")
        size = path.stat().st_size
        if size in self.private:
            if size not in self.private_digests:
                owners: dict[str, set[str]] = {}
                for private in self.private[size]:
                    owners.setdefault(digest(private), set()).add(private.relative_to(self.root).as_posix())
                self.private_digests[size] = owners
            owners = self.private_digests[size].get(sha)
            require(not owners or sha in self.free
                    or self.private_duplicate(name, where, sha, size, scan, container_sha, owners),
                    f"private payload content: {name}")
        if not interpret:
            return
        inner = where + name + ":"
        # A compressed tar's members are pinned to the original archive, not
        # the intermediate uncompressed tar introduced by strict decoding.
        member_sha = archive_sha or sha
        with path.open("rb") as source:
            magic = source.read(512)
        compression = next((row for row in COMPRESSED_FORMATS if magic.startswith(row[0])), None)
        # A ZIP may be a legitimate member near a tar's end, not the outer
        # format. Select a signed compression or a tar header at offset zero
        # before ZipFile's backwards search; each reader validates its own
        # end and recurses into actual members. A ZIP found only by the
        # backwards search must still pass the no-prefix physical layout.
        is_tar = compression is None and readable_tar(path)
        # fx-relaudit: a cabinet or ar signature at offset zero selects its
        # reader. A ZIP directory that ZipFile's backwards search also finds
        # in the same bytes would be a second, unaudited view: refuse it.
        signature = next((m for m in (CABINET_MAGIC, AR_MAGIC)
                          if compression is None and not is_tar and magic.startswith(m)), None)
        if signature is not None:
            require(not zipfile.is_zipfile(path), f"ambiguous archive: {inner[:-1]}")
        # Detect containers before interpreting incidental bytes as a FAT BPB.
        if signature == AR_MAGIC:
            metadata, members = ar_layout(path, source_member=not scan)
            self.metadata_views(path, metadata, scratch, depth, scan, inner, member_sha)
            with path.open("rb") as source:
                for child, offset, length in members:
                    self.key_path(child)
                    source.seek(offset)
                    self.member(source, child, scratch, depth + 1, scan, inner, member_sha, length=length)
        elif signature == CABINET_MAGIC:
            # As for a magic-less LZMA fixture, only the trusted top-level image
            # audit supplies image_fixture_sha (fx-rcpkg); never nested children.
            row = next((r for r in self.compressed_fixtures
                        if scan and image_fixture_sha is not None and r.get("image_path") == "/" + name
                        and r["member_sha256"] == sha == image_fixture_sha and r["size"] == path.stat().st_size),
                       None)
            self.cabinet(path, scratch, depth, scan, where + name, member_sha, row)
        elif compression is None and not is_tar and zipfile.is_zipfile(path):
            with zipfile.ZipFile(path) as archive:
                validate_zip_names(path, archive, source_member=not scan)
                metadata, payloads = zip_layout(path, archive)
                self.metadata_views(path, metadata, scratch, depth, scan, inner, member_sha)
                self.zip_streams(path, payloads, scratch)
                names = set()
                for entry in archive.infolist():
                    self.key_path(safe_name(entry.filename, source_member=not scan))
                    child = safe_name(entry.filename, source_member=not scan).casefold()
                    require(child not in names, "duplicate archive member")
                    names.add(child)
                    require(not stat.S_ISLNK(entry.external_attr >> 16), "archive symlink refused")
                    if entry.is_dir():
                        require(entry.file_size == 0, "ZIP archive directory data refused")
                    else:
                        with archive.open(entry) as source:
                            self.member(source, entry.filename, scratch, depth + 1, scan, inner, member_sha)
        elif is_tar:
            with PhysicalTarFile.open(path, "r:") as archive:
                names = set()
                for entry in archive:
                    # Upstream tarballs commonly prefix names with './'.
                    child = entry.name.removeprefix("./")
                    if child in ("", ".") and entry.isdir():
                        continue
                    safe_name(child, source_member=not scan)
                    self.key_path(child)
                    require(child not in names, "duplicate tar member")
                    names.add(child)
                    require(entry.isfile() or entry.isdir() or entry.issym() or entry.islnk(),
                            "special tar member refused")
                    require(entry.sparse is None, "sparse tar archive refused")
                    if entry.issym() or entry.islnk():
                        target = posixpath.normpath(posixpath.join(
                            str(PurePosixPath(child).parent) if entry.issym() else "", entry.linkname))
                        require(not target.startswith(("/", "../")) and target != "..",
                                "unsafe source tar link")
                        safe_name(target, source_member=not scan)
                        self.key_path(target)
                    elif entry.isfile():
                        with archive.extractfile(entry) as source:
                            # Repository identity belongs only to direct members
                            # of the verified CIUKIOS source tree, never arbitrary
                            # nested upstream archives with a copied path.
                            repo = child[len("ciukios/"):] if repository_tree and child.startswith("ciukios/") else None
                            self.member(source, child, scratch, depth + 1, scan, inner, member_sha,
                                        repository_path=repo)
                self.tar_layout(path, archive, scratch, depth, scan, inner, member_sha)
        else:
            # Tracked public inputs also contain single-file compressed data
            # (GeoJSON and upstream patches), not just tarballs. Audit their
            # decompressed bytes, including renamed containers, with the same
            # depth/path/key guards rather than accepting them as opaque data.
            require(not magic.startswith(UNSUPPORTED_ARCHIVE_MAGIC),
                    f"unsupported archive: {inner[:-1]}")
            signed_container = (compression is not None
                                or magic.startswith((b"PK\x03\x04", b"PK\x05\x06", b"PK\x07\x08"))
                                or magic[257:262] == b"ustar")
            # A whole zero first block is raw data (Round 18), not evidence
            # for a magic-less LZMA container either. Its zero properties,
            # dictionary and size only describe degenerate empty streams.
            # Keep zero headers within an already recognized LZMA stream
            # subject to the existing complete-decode/multi-stream policy.
            alone = compression is None and magic != b"\0" * 512 and lzma_alone_header(magic)
            repository_probe = (alone and not signed_container and not scan and repository_path is not None
                                and any(r.get("repository_path") == repository_path
                                        and r["member_sha256"] == sha and r["size"] == size
                                        for r in self.compressed_fixtures)
                                and self.tracked_fixture(repository_path))
            # Only an explicitly eligible top-level fat() scan supplies this
            # declaration. Never pass it to recursive container children.
            image_row = next((r for r in self.compressed_fixtures
                              if scan and alone and not signed_container
                              and r.get("image_path") == "/" + name
                              and r["member_sha256"] == sha == image_fixture_sha
                              and r["size"] == size), None)
            # fx-relaudit round 2 (lead decision 3): a public payload pinned at
            # the built commit whose bytes merely fit the LZMA-alone header
            # needs its own explicit row (path inside its FAT volume, SHA-256,
            # size, provenance), and only a direct volume member matches it.
            # Round 3: and only inside the row's `volume` (see fat()).
            pinned_row = next((r for r in self.compressed_fixtures
                               if scan and alone and not signed_container and volume_member
                               and volume is not None and volume.casefold() == r.get("volume", "").casefold()
                               and r.get("volume_path") == name and r["member_sha256"] == sha
                               and r["size"] == size and sha in self.free), None)
            handled = False
            if compression or alone:
                _, opener, suffix = compression if compression else (b"", None, ".lzma")
                child = name[:-len(suffix)] if name.lower().endswith(suffix) else name + ".unpacked"
                try:
                    if alone:
                        # A failed probe leaves an explicitly pinned row opaque
                        # and listed. Successful decodes still recurse.
                        handled = self.lzma_members(path, child, scratch, depth + 1, scan, inner, sha,
                                                    repository_probe=repository_probe,
                                                    pinned=pinned_row is not None)
                        if handled is None:
                            self.allowlist_hits.append(dict(pinned_row, pinned_payload=True, path=where + name))
                            handled = True
                    else:
                        if compression[0] == b"\x1f\x8b":
                            self.gzip_metadata(path, scratch, depth, scan, inner, sha)
                        if depth == 0 and not scan and not where and name.casefold().startswith("sources/"):
                            # fx-relaudit round 3: the members of this decoded
                            # stream are the archive's own source members.
                            self.decoded_sources[inner + child + ":"] = sha
                        with open_compressed(path, scratch, compression[0]) as source:
                            self.member(source, child, scratch, depth + 1, scan, inner, sha,
                                        repository_tree=repository_tree, archive_sha=member_sha)
                        handled = True
                except (OSError, EOFError, lzma.LZMAError) as error:
                    # Upstream exceptions pin the original container and member.
                    # Repository pins are only for opaque data: fixed magic or
                    # any LZMA output excludes that exception, including output
                    # before decoding or trailing-data errors. Empty streams
                    # alone do not identify a magic-less container (Round 16).
                    row = next((r for r in self.compressed_fixtures
                                if not scan and r["member_sha256"] == sha and r["size"] == size
                                and (("member" in r and depth > 0 and r["member"] == name
                                     and r["archive_sha256"] == container_sha)
                                     or ("repository_path" in r and r["repository_path"] == repository_path
                                         and alone and isinstance(error, UnrecognizedLzmaError)
                                         and repository_probe))), None)
                    # Generated PE fixtures can emit incidental bytes before
                    # failing. Their separate image+manifest pin does not relax
                    # Round 16's zero-output rule for repository exceptions.
                    row = row or image_row
                    if row is None:
                        raise Refusal(f"unreadable compressed archive: {inner[:-1]}") from error
                    self.allowlist_hits.append(dict(row, path=where + name))
                    handled = True
            if not handled:
                if magic.startswith((b"PK\x03\x04", b"PK\x05\x06", b"PK\x07\x08")) or magic[257:262] == b"ustar":
                    raise Refusal(f"unsupported or unreadable archive: {inner[:-1]}")
                if fat_volume(path) is not None:
                    self.fat(path, scratch, depth=depth + 1, scan=scan, where=inner)

    def metadata_views(self, path, views, scratch, depth, scan, where, sha):
        # A field is an independent byte view. Never pass repository identity
        # or a parent fixture's member path to synthetic metadata children.
        with path.open("rb") as source:
            for offset, length in views:
                if length:
                    source.seek(offset)
                    self.member(source, "metadata.bin", scratch, depth + 1, scan, where, sha, length=length)

    def zip_streams(self, path, payloads, scratch):
        with path.open("rb") as source, tempfile.TemporaryFile(dir=scratch) as dest:
            for offset, entry in payloads:
                source.seek(offset)
                length = entry.compress_size
                if entry.compress_type == zipfile.ZIP_STORED:
                    require(length == entry.file_size, "ZIP stored archive size mismatch")
                    continue
                try:
                    if entry.compress_type == zipfile.ZIP_DEFLATED:
                        decoder = zlib.decompressobj(-15)
                    elif entry.compress_type == zipfile.ZIP_BZIP2:
                        decoder = bz2.BZ2Decompressor()
                    elif entry.compress_type == zipfile.ZIP_LZMA:
                        # APPNOTE 5.8: version, property length, LZMA1 properties.
                        header = source.read(min(length, 9))
                        require(len(header) == 9 and header[2:4] == b"\x05\0", "invalid ZIP LZMA archive header")
                        prop = header[4]
                        lc, lp, pb = prop % 9, prop // 9 % 5, prop // 45
                        dictionary = int.from_bytes(header[5:9], "little")
                        require(prop < 225 and lc + lp <= 4 and dictionary <= MAX_LZMA_MEMORY - 1024 * 1024,
                                "ZIP LZMA archive properties or memory limit")
                        decoder = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[
                            dict(id=lzma.FILTER_LZMA1, dict_size=dictionary, lc=lc, lp=lp, pb=pb)])
                        length -= 9
                    else:
                        raise Refusal("unsupported ZIP archive compression")
                    produced = decode_one(source, dest, decoder, length)
                    require(produced == entry.file_size, "ZIP archive decoded size mismatch")
                except (OSError, EOFError, zlib.error, lzma.LZMAError) as error:
                    raise Refusal("unreadable ZIP member archive stream") from error
                # The ordinary ZipFile read below still verifies the CRC. Do
                # not accumulate a second copy of all decoded members here.
                dest.seek(0)
                dest.truncate()

    def tar_layout(self, path, archive, scratch, depth, scan, where, sha):
        metadata, cursor = [], 0
        extensions = (tarfile.GNUTYPE_LONGNAME, tarfile.GNUTYPE_LONGLINK,
                      tarfile.XHDTYPE, tarfile.XGLTYPE, tarfile.SOLARIS_XHDTYPE)
        # A tar member-padding row applies only to this exact archive (the SHA-256 of the
        # compressed file it was decoded from, as tracked) at its own repository path: one
        # component of the audit path is that path, or the source tree's ciukios/ member of
        # it (review rv-rcfix1 Low 1: not a suffix of another path).
        row = self.tar_member_padding.get(sha)
        if row is not None and not any(part in (row["repository_path"], "ciukios/" + row["repository_path"])
                                       for part in where.split(":")):
            row = None
        padded = 0
        with path.open("rb") as source:
            def zeros(start, end, padding=False):
                nonlocal padded
                require(end <= path.stat().st_size, "truncated tar archive padding")
                source.seek(start)
                dirty = False
                while start < end:
                    block = source.read(min(65536, end - start))
                    require(block, "nonzero ignored tar archive bytes")
                    if block.strip(b"\0"):
                        require(padding and row is not None, "nonzero ignored tar archive bytes")
                        dirty = True
                    start += len(block)
                padded += dirty

            for offset, entry in archive.physical_headers:
                require(offset == cursor and entry.size >= 0, "tar archive gap or overlap refused")
                source.seek(offset)
                header = source.read(512)
                gnu = header[257:265] == b"ustar  \0"
                posix = header[257:263] == b"ustar\0"
                require(gnu or posix or not header[257:265].strip(b"\0"), "unknown tar archive header format")
                # TarInfo reads owner, group, device numbers and prefix even
                # with a V7 (zero-magic) header; those are not reserved bytes.
                fields = [(0, 100), (157, 100), (265, 32), (297, 32)]
                if not gnu:
                    fields.append((345, 155))
                for start, length in fields:
                    text, _, tail = header[start:start + length].partition(b"\0")
                    require(not tail.strip(b"\0 "), "ignored tar archive string tail")
                    if start in (265, 297) or start == 157 and not (entry.issym() or entry.islnk()):
                        metadata.append((offset + start, len(text)))
                numeric = [(100, 8), (108, 8), (116, 8), (124, 12), (136, 12), (148, 8), (329, 8), (337, 8)]
                if gnu:
                    numeric += [(345, 12), (357, 12), (369, 12)]
                for start, length in numeric:
                    field = header[start:start + length]
                    if field[0] & 0x80:  # Base-256 numeric fields consume every byte.
                        continue
                    number, _, tail = field.partition(b"\0")
                    number = number.strip(b" ")
                    if number.startswith((b"+", b"-")):
                        number = number[1:]
                    require(not tail.strip(b"\0 ") and all(c in b"01234567" for c in number),
                            "ignored tar archive numeric field bytes")
                # Old GNU's sparse/extension area is unused for these accepted
                # non-sparse entries. V7 and POSIX share TarInfo's field layout.
                reserved = 381 if gnu else 500
                require(not header[reserved:].strip(b"\0"), "ignored tar archive header padding")
                data = offset + 512
                if entry.type in extensions:
                    metadata.append((data, entry.size))
                    if entry.type in (tarfile.XHDTYPE, tarfile.XGLTYPE, tarfile.SOLARIS_XHDTYPE):
                        position, end = data, data + entry.size
                        while position < end:
                            source.seek(position)
                            # Decimal record lengths and standard keyword names
                            # have short bounds; values remain streamed views.
                            prefix = source.read(min(32, end - position))
                            digits, separator, _ = prefix.partition(b" ")
                            require(separator and digits.isdigit(), "invalid PAX archive record length")
                            length = int(digits)
                            value = position + len(digits) + 1
                            require(length > len(digits) + 3 and position + length <= end,
                                    "invalid PAX archive record bounds")
                            source.seek(value)
                            key = source.read(min(256, position + length - value))
                            key, equal, _ = key.partition(b"=")
                            require(equal, "invalid PAX archive keyword")
                            metadata.append((value, len(key)))
                            value += len(key) + 1
                            metadata.append((value, position + length - value - 1))
                            source.seek(position + length - 1)
                            require(source.read(1) == b"\n", "invalid PAX archive record terminator")
                            position += length
                    else:
                        source.seek(data)
                        remaining = entry.size
                        terminated = False
                        while remaining:
                            block = source.read(min(65536, remaining))
                            require(block, "truncated GNU tar archive name")
                            remaining -= len(block)
                            if terminated:
                                require(not block.strip(b"\0"), "ignored GNU tar archive name tail")
                            elif b"\0" in block:
                                _, _, tail = block.partition(b"\0")
                                require(not tail.strip(b"\0"), "ignored GNU tar archive name tail")
                                terminated = True
                else:
                    require(entry.isfile() or entry.size == 0, "tar archive non-file data refused")
                    require(not any(k.startswith("GNU.sparse") for k in entry.pax_headers),
                            "sparse tar archive refused")
                cursor = data + (entry.size + 511) // 512 * 512
                zeros(data + entry.size, cursor, padding=True)
            size = path.stat().st_size
            require(size - cursor >= 1024 and (size - cursor) % 512 == 0, "invalid tar archive end blocks")
            zeros(cursor, size)
            if row is not None:
                require(padded == row["padded_members"], "tar member-padding row does not match the archive")
                self.allowlist_hits.append(dict(row, tar_member_padding=True, path=where))
        self.metadata_views(path, metadata, scratch, depth, scan, where, sha)

    def gzip_metadata(self, path, scratch, depth, scan, where, sha):
        metadata = []
        with path.open("rb") as source:
            header = source.read(10)
            if len(header) != 10 or header[3] & 0xe0:
                raise OSError("invalid gzip archive header")
            flags = header[3]
            if flags & 4:
                size = source.read(2)
                if len(size) != 2:
                    raise EOFError("truncated gzip archive extra field")
                end = source.tell() + int.from_bytes(size, "little")
                while source.tell() < end:
                    header = source.read(4)
                    if len(header) != 4:
                        raise EOFError("truncated gzip archive extra field")
                    length = int.from_bytes(header[2:4], "little")
                    if source.tell() + length > end:
                        raise OSError("invalid gzip archive extra field")
                    metadata.append((source.tell(), length))
                    source.seek(length, os.SEEK_CUR)
            for flag in (8, 16):
                if flags & flag:
                    start = source.tell()
                    while True:
                        block = source.read(65536)
                        if not block:
                            raise EOFError("unterminated gzip archive metadata")
                        end = block.find(b"\0")
                        if end >= 0:
                            source.seek(end + 1 - len(block), os.SEEK_CUR)
                            break
                    metadata.append((start, source.tell() - start - 1))
        self.metadata_views(path, metadata, scratch, depth, scan, where, sha)

    def lzma_members(self, path: Path, name: str, scratch: Path, depth: int,
                     scan: bool, where: str, container_sha: str, *, repository_probe: bool = False,
                     pinned: bool = False) -> bool | None:
        """True: decoded and audited; False: opaque data. None: a pinned payload
        whose probe failed (decode, multi-stream or resource limit). Failures of
        the decoded child are never part of the probe and always propagate."""
        with ExitStack() as stack:
            try:
                decoded = stack.enter_context(open_lzma_alone(path, scratch, repository_probe=repository_probe))
                # Inspecting combined output and individual streams misses content
                # split across later boundaries. No release input needs multiple
                # streams; only an exact upstream fixture pin may excuse refusal.
                if decoded is not None and decoded[1].seek(0, os.SEEK_END) > 8:
                    raise lzma.LZMAError("multi-stream LZMA archive refused")
            except (OSError, EOFError, lzma.LZMAError, Refusal):
                if not pinned:
                    raise
                return None
            if decoded is None:
                return False
            self.member(decoded[0], name, scratch, depth, scan, where, container_sha)
            return True

    def cabinet(self, path: Path, scratch: Path, depth: int, scan: bool, label: str,
                sha: str, row: dict | None) -> None:
        """Audit every member of a single cabinet with the container guards.

        The layout and every member name are validated unconditionally. Only
        decoding (Quantum/LZX, a damaged MSZIP block or checksum) may be
        excused, by the cabinet's exact top-level image row: the bytes then
        pass as opaque data. Every folder is decoded before any member is
        read; failures of decoded members always propagate."""
        try:
            metadata, folders, files = cabinet_layout(path)
            names = set()
            for entry in files:
                require(not entry["name"].startswith("/"), "absolute cabinet member name")
                entry["name"] = safe_name(entry["name"], source_member=not scan)
                self.key_path(entry["name"])
                require(entry["name"].casefold() not in names, "duplicate archive member")
                names.add(entry["name"].casefold())
        except (Refusal, OSError, EOFError, struct.error) as error:
            raise Refusal(f"unreadable cabinet archive: {label} ({error})") from error
        with tempfile.TemporaryDirectory(dir=scratch, prefix="cab-") as temporary:
            decoded = []
            try:
                for index, folder in enumerate(folders):
                    decoded.append(Path(temporary) / f"folder-{index}")
                    with decoded[-1].open("wb") as dest:
                        decode_cabinet_folder(path, folder, dest)
            except (Refusal, OSError, EOFError, zlib.error, struct.error) as error:
                if row is None:
                    raise Refusal(f"unreadable cabinet archive: {label} ({error})") from error
                self.allowlist_hits.append(dict(row, path=label))
                return
            self.metadata_views(path, metadata, scratch, depth, scan, label + ":", sha)
            for entry in files:
                with decoded[entry["folder"]].open("rb") as source:
                    source.seek(entry["offset"])
                    self.member(source, entry["name"], scratch, depth + 1, scan, label + ":", sha,
                                length=entry["length"])

    def member(self, source, name: str, scratch: Path, depth: int,
               scan: bool = True, where: str = "", container_sha: str | None = None, *,
               repository_path: str | None = None, repository_tree: bool = False,
               archive_sha: str | None = None, length: int | None = None) -> None:
        with tempfile.TemporaryDirectory(dir=scratch, prefix="member-") as temporary:
            path = Path(temporary) / "payload"
            with path.open("wb") as dest:
                if length is None:
                    shutil.copyfileobj(source, dest, 1024 * 1024)
                else:
                    while length:
                        block = source.read(min(length, 1024 * 1024))
                        require(block, "truncated decoded LZMA stream")
                        dest.write(block)
                        length -= len(block)
            self.file(path, name, scratch, depth, scan, where, container_sha,
                      repository_path=repository_path, repository_tree=repository_tree, archive_sha=archive_sha)

    def fat(self, image: Path, scratch: Path, expected: list[dict] | None = None,
            depth: int = 0, scan: bool = True, where: str = "", *,
            allow_image_fixtures: bool = False, volume: str | None = None) -> dict[str, dict]:
        require(depth <= MAX_AUDIT_DEPTH, "FAT nesting limit exceeded")
        # fx-relaudit round 3: the volume's own path in its medium binds the
        # pinned `volume_path` rows. It is known for a FAT image that is a
        # direct member of a top-level medium (depth 1, the last label of
        # `where`) and for a volume a trusted caller extracted from a known
        # path (named explicitly); never for a volume nested in a container.
        if volume is None and depth == 1:
            volume = where[:-1].rpartition(":")[2]
        device = fat_volume(image)
        require(device is not None, "payload is not a FAT image")
        listing = command("mdir", "-b", "-s", "-i", device, "::/", root=self.root)
        entries = {}
        for line in listing.splitlines():
            require(line.startswith("::/"), "unrecognised mtools listing")
            name = safe_name(line[3:])
            if line.endswith("/"):
                continue
            key = name.casefold()
            require(key not in entries, "duplicate FAT file")
            entries[key] = name
        # Only the trusted Base/Games image callers grant eligibility. A nested
        # volume's own manifest must never re-grant the image exception.
        # Read eligible declarations before members, independent of listing order.
        image_fixtures = {}
        manifest = "CiukiOS/System/Win32/Fixtures/fixtures.json"
        if (allow_image_fixtures and depth == 0 and scan and manifest in entries.values()
                and any("image_path" in r for r in self.compressed_fixtures)):
            with tempfile.TemporaryDirectory(dir=scratch, prefix="fixtures-") as temporary:
                path = Path(temporary) / "fixtures.json"
                command("mcopy", "-i", device, "::/" + manifest, str(path), root=self.root)
                require(path.stat().st_size <= 1024 * 1024, "image fixture manifest size limit exceeded")
                try:
                    declarations = json.loads(path.read_bytes())
                except (ValueError, UnicodeError) as error:
                    raise Refusal("invalid image fixture manifest") from error
                require(isinstance(declarations, dict) and declarations.get("schema") == 1
                        and isinstance(declarations.get("files"), dict), "invalid image fixture manifest")
                image_fixtures = declarations["files"]
        found = {}
        for key, name in entries.items():
            with tempfile.TemporaryDirectory(dir=scratch, prefix="fat-") as temporary:
                path = Path(temporary) / "payload"
                command("mcopy", "-i", device, "::/" + name, str(path), root=self.root)
                found[key] = {"path": "/" + name, "size": path.stat().st_size, "sha256": digest(path)}
                self.file(path, name, scratch, depth, scan, where, volume_member=True, volume=volume,
                          image_fixture_sha=image_fixtures.get(PurePosixPath(name).name))
        if expected is not None:
            wanted = records(expected)
            require(found.keys() == wanted.keys(), "FAT files differ from manifest (missing/unlisted files)")
            for name, row in found.items():
                require(all(row[k] == wanted[name][k] for k in ("size", "sha256")),
                        f"FAT payload differs from manifest: {name}")
        return found


def source_files(root: Path, commit: str, includes: list[str], config=None) -> dict[str, tuple[str, str]]:
    if config and config["source_tree"].get("recipe_inputs"):
        tree = source_closure.git_tree(root, commit)
        selected = source_closure.select(tree, source_closure.reader(root, tree, commit), config, root=root)
        require(selected, "empty corresponding-source Git tree")
        includes = sorted(selected)
    result = subprocess.run(["git", "ls-tree", "-rz", commit, "--", *includes], cwd=root,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    require(result.returncode == 0, "cannot read corresponding-source Git tree")
    files = {}
    for row in result.stdout.split(b"\0"):
        if not row:
            continue
        meta, name = row.split(b"\t", 1)
        mode, kind, oid = meta.decode().split()
        require(kind == "blob" and mode in ("100644", "100755"), "unsupported source Git entry")
        files["ciukios/" + name.decode()] = (mode, oid)
    require(files, "empty corresponding-source Git tree")
    return files


# Checkout conversion follows the built commit's .gitattributes (gitattributes(5):
# eol, ident, working-tree-encoding), with core.autocrlf, core.eol and
# core.attributesFile pinned; the clone's info/attributes applies as it did to
# the build's own checkout.
CHECKOUT_GIT = ("git", "-c", "core.autocrlf=false", "-c", "core.eol=lf", "-c", "core.attributesFile=/dev/null")
MAX_CHECKOUT_BYTES = 64 * 1024 * 1024


def checkout_objects(root: Path, commit: str, files: dict[str, tuple[str, str]]) -> dict[str, tuple[str, str]]:
    """Blob ids of the commit's checkout bytes (fx-relaudit).

    build_cd archives the tracked files "as they are in the working tree that
    built the binaries". Where the commit's attributes convert them (the
    FreeDOS trees: `* text eol=crlf`, CP850 working-tree encodings), those
    bytes differ from the stored blob. Git itself converts each such path,
    one sequential process per path; external filter drivers are refused."""
    names = sorted(n.removeprefix("ciukios/") for n in files)
    attributes = subprocess.run([*CHECKOUT_GIT, f"--attr-source={commit}", "check-attr", "-z", "--stdin",
                                 "eol", "ident", "filter", "working-tree-encoding"], cwd=root,
                                input=b"".join(n.encode() + b"\0" for n in names),
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    require(attributes.returncode == 0, "cannot read source attributes at the built commit")
    fields = attributes.stdout.split(b"\0")
    require(len(fields) % 3 == 1 and not fields[-1], "unexpected git check-attr output")
    converted = set()
    for index in range(0, len(fields) - 1, 3):
        name, attribute, value = (f.decode() for f in fields[index:index + 3])
        if value in ("unspecified", "unset") or (attribute == "eol" and value == "lf"):
            continue
        require(attribute != "filter", f"source filter driver unsupported: {name}")
        converted.add(name)
    result = dict(files)
    for name in sorted(converted):
        output = subprocess.run([*CHECKOUT_GIT, f"--attr-source={commit}", "cat-file", "--filters",
                                 f"{commit}:{name}"], cwd=root, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        require(output.returncode == 0 and len(output.stdout) <= MAX_CHECKOUT_BYTES,
                f"cannot convert source file at the built commit: {name}")
        mode, _ = result["ciukios/" + name]
        oid = hashlib.sha1(f"blob {len(output.stdout)}\0".encode() + output.stdout).hexdigest()
        result["ciukios/" + name] = (mode, oid)
    return result


def verify_source_archive(path: Path, root: Path, commit: str, config: dict) -> dict:
    wanted = checkout_objects(root, commit, source_files(root, commit, config["source_tree"]["include"], config))
    closure = verify_source_closure(root, commit, config, {n.removeprefix("ciukios/") for n in wanted})
    import source_archive
    available = {name: path.parent / name for name, row in config.get("archives", {}).items()
                 if row.get("kind") == "pinned" and (path.parent / name).is_file()}
    references = source_archive.pinned_references(root, config, {n.removeprefix("ciukios/") for n in wanted},
                                                 lambda n: git_bytes(root, commit, n), available,
                                                 objects={n.removeprefix("ciukios/"): row[1] for n, row in wanted.items()})
    for name, row in references.items():
        mode, _ = wanted.pop("ciukios/" + name)
        row["mode"] = "0755" if mode == "100755" else "0644"
    reference_data = source_archive.reference_bytes(references)
    if references:
        require(source_archive.REFERENCE_MEMBER not in wanted, "reserved source reference manifest path")
        blob = hashlib.sha1(f"blob {len(reference_data)}\0".encode() + reference_data).hexdigest()
        wanted[source_archive.REFERENCE_MEMBER] = ("100644", blob)
    with tarfile.open(path, "r:xz") as archive:
        entries = archive.getmembers()
        require({e.name for e in entries} == wanted.keys() and len(entries) == len(wanted),
                "source archive entries differ from built commit")
        for entry in entries:
            mode, oid = wanted[entry.name]
            require(entry.isfile() and entry.mode == (int(mode, 8) & 0o777),
                    "source archive mode/type differs from Git")
            blob = hashlib.sha1(f"blob {entry.size}\0".encode())
            with archive.extractfile(entry) as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    blob.update(block)
            require(blob.hexdigest() == oid, f"source archive differs from built commit: {entry.name}")
        # The release policy specifically requires the whole Wine recipe, pins and patches.
        for prefix in ("ciukios/scripts/win32/", "ciukios/third_party/wine/patches/"):
            require(any(n.startswith(prefix) for n in wanted), f"missing corresponding source: {prefix}")
        for name in ("config/wine-pin.json", "config/wine-upper.json", "third_party/wine/SOURCE-OFFER.txt"):
            require("ciukios/" + name in wanted, f"missing corresponding source: {name}")
    return closure


def verify_source_closure(root: Path, commit: str, config: dict, selected: set[str]) -> dict:
    result = source_closure.repository_check(root, config, commit, selected)
    result["advisory"] = True
    return result


def clean(value: object) -> bool:
    return value is False or (type(value) is int and value == 0)


def cd_size(cd: dict) -> dict:
    iso = cd["iso"]
    limit = iso.get("limit_bytes")
    require(type(limit) is int and 0 < limit <= build_cd.CD_LIMIT_SECTORS * build_cd.CD_BLOCK
            and limit % build_cd.CD_BLOCK == 0,
            "missing or invalid configured CD size limit")
    size = iso["bytes"]
    sectors = (size + build_cd.CD_BLOCK - 1) // build_cd.CD_BLOCK
    headroom = limit - sectors * build_cd.CD_BLOCK
    require(headroom >= 0, f"Setup ISO exceeds configured CD limit by {-headroom} bytes")
    require(iso.get("headroom_bytes") == headroom, "CD manifest headroom differs from ISO size/limit")
    return {"bytes": size, "limit_bytes": limit, "headroom_bytes": headroom,
            "headroom_sectors": headroom // build_cd.CD_BLOCK}


def inputs(root: Path, version: str, approved_sha: str | None,
           approved_games_sha: str | None = None, editions: tuple[str, ...] | None = None) -> dict:
    """Release inputs. approved_sha None selects the candidate mode of the
    dry run (fx-relbeta): no owner approval is read or required, the manifest
    hashes become the candidate hashes and every other binding still holds.
    Publication always needs the approved mode (release() refuses otherwise)."""
    try:
        identity_info = ciuki_version.identity(version)
    except ValueError as error:
        raise Refusal(str(error)) from error
    channel = identity_info["stage"]
    candidate = approved_sha is None
    editions = editions or ("base", "games", "vm")
    require(set(editions) <= {"base", "games", "vm"}, "unknown release edition")
    require(not candidate or approved_games_sha is None,
            "a games-edition approval needs the base approval too")
    policy = json.loads((root / "config/release-policy.json").read_text())["stable"]
    games_sha = None
    if not candidate:
        require(SHA256.fullmatch(approved_sha), "approval must name a full lowercase SHA-256")
        require(policy.get("requires_owner_approval") is True and policy.get("owner_approved") is True
                and isinstance(policy.get("approval_record"), str) and policy["approval_record"].strip(),
                "explicit owner approval record required")
        require(policy.get("approved_image_sha256") == approved_sha, "policy approval SHA-256 mismatch")
        games_sha = policy.get("approved_games_image_sha256")
        require(isinstance(games_sha, str) and SHA256.fullmatch(games_sha),
                "explicit games-edition SHA-256 approval required")
        require(approved_games_sha is None or approved_games_sha == games_sha,
                "games-edition approval SHA-256 mismatch")
    directory = root / "build/f0"
    image, iso = directory / "ciukios.img", directory / "ciukios-setup.iso"
    disk_path, cd_path = directory / "build-manifest.json", directory / "cd-manifest.json"
    disk, cd = json.loads(disk_path.read_text()), json.loads(cd_path.read_text())
    if candidate:
        approved_sha = disk.get("image_sha256")
        require(isinstance(approved_sha, str) and SHA256.fullmatch(approved_sha),
                "build-manifest.json has no valid image_sha256")
    # fx-privpayload: private payloads never leave this workstation; no opt-in here.
    require(not private_payloads.found(disk), "disk image manifest contains private payloads; a release never carries them")
    require(not private_payloads.found(cd), "Setup CD manifest contains private payloads; a release never carries them")
    commit = disk.get("git_revision", "")
    require(isinstance(commit, str) and COMMIT.fullmatch(commit), "invalid source commit")
    require(candidate or policy.get("source_commit") == commit, "policy source commit mismatch")
    build = cd["build"]
    require(build.get("git_revision") == commit and build.get("source_revision") == commit
            and build.get("source_matches_build") is True, "disk/CD source commit mismatch")
    require(clean(disk.get("git_dirty")) and clean(build.get("git_dirty")), "dirty or unknown build source")
    require(disk.get("schema_version") == 1 and cd.get("schema_version") == 1, "unsupported manifest schema")
    require(disk.get("image_sha256") == approved_sha and build.get("disk_image_sha256") == approved_sha,
            "manifest image approval mismatch")
    require(disk.get("version") == build.get("version"), "disk/CD version mismatch")
    full = disk.get("version_full")
    require(isinstance(full, str) and full.startswith(version + "+build.")
            and full == build.get("version_full"), "disk/CD build metadata mismatch")
    ciuki_version.parse(full)
    identity = git_json(root, commit, "config/version.json")
    require(identity["version"] == version and disk["version"] == version,
            "release version differs from built source")
    verify_file(image, {"sha256": approved_sha, "size": image.stat().st_size})
    verify_file(iso, {"sha256": cd["iso"]["sha256"], "size": cd["iso"]["bytes"]})
    games_image = root / "build/games-edition/ciukios.img"
    games_manifest = games_image.parent / "build-manifest.json"
    games_disk = None
    if "games" in editions:
        require(games_image.is_file() and games_manifest.is_file(),
                "Games edition needs build/games-edition/ciukios.img and build-manifest.json; "
                "prepare the twenty public pinned installations with scripts/build_games_edition.py. "
                "A Base/VM candidate preview may select --edition base --edition vm; publication still needs all three editions")
        games_disk = json.loads(games_manifest.read_text())
        validate_games_input(root, games_image, games_disk, image, commit, version, full, approved_sha, games_sha, candidate)
        if candidate:
            games_sha = games_disk["image_sha256"]
    config = git_json(root, commit, "config/cd-components.json")
    changelog = git_bytes(root, commit, "CHANGELOG.md").decode()
    section = changelog_section(changelog, version)
    channel_notes = ""
    if channel in ("alpha", "beta", "rc"):
        channel_notes = git_bytes(root, commit, f"docs/release-notes-1.0-{channel}.md").decode()
        require(channel_notes.strip(), f"empty {channel} release notes")
    return {"root": root, "image": image, "iso": iso, "disk": disk, "cd": cd,
            "disk_manifest": disk_path, "cd_manifest": cd_path, "commit": commit,
            "version": version, "sha256": approved_sha, "config": config,
            "policy": policy, "changelog": section, "channel": channel,
            "channel_notes": channel_notes, "games_image": games_image, "games_disk": games_disk,
            "games_manifest": games_manifest, "games_sha256": games_sha, "approved": not candidate,
            "selected_editions": editions, "signing_key": release_signing.key_id(root),
            "signing_keyring": release_signing.keyring_directory(root),
            "cd_size": cd_size(cd), "findings": []}


def validate_games_input(root, games_image, games_disk, image, commit, version, full, approved_sha, games_sha, candidate):
    if candidate:
        games_sha = games_disk.get("image_sha256")
        require(isinstance(games_sha, str) and SHA256.fullmatch(games_sha),
                "games build-manifest.json has no valid image_sha256")
    require(not private_payloads.found(games_disk), "games image manifest contains private payloads; a release never carries them")
    require(games_disk.get("schema_version") == 1, "unsupported games manifest schema")
    require(games_disk.get("git_revision") == commit, "games/base source commit mismatch")
    require(clean(games_disk.get("git_dirty")), "dirty or unknown games build source")
    require(games_disk.get("version") == version and games_disk.get("version_full") == full,
            "games/base version or build metadata mismatch")
    require(games_disk.get("image_sha256") == games_sha, "games manifest image approval mismatch")
    require(games_disk.get("edition") == "games" and
            games_disk.get("base_image_sha256") == approved_sha, "games/base image binding mismatch")
    require(games_image.stat().st_size >= image.stat().st_size and
            games_image.stat().st_size % 512 == 0, "games disk size/alignment")
    verify_file(games_image, {"sha256": games_sha, "size": games_image.stat().st_size})


def changelog_section(changelog: str, version: str) -> str:
    ciuki_version.identity(version)
    for section in re.split(r"(?m)^(?=## )", changelog):
        heading = section.splitlines()[0] if section else ""
        if re.match(r"## \[?" + re.escape(version) + r"(?=[\]\s(]|$)", heading):
            return section.strip()
    raise Refusal(f"CHANGELOG has no section for {version}")


def shareware_hashes(root: Path, commit: str) -> set[str]:
    """Only the built revision's pins may exempt common shareware file names."""
    hashes = set()
    for package in build_games_disk.PACKAGES:
        record = git_json(root, commit, f"{build_games_disk.GAMES}/{package}/UPSTREAM.json")
        hashes.update(row["sha256"] for row in record["install"]["files"])
        hashes.update(row["sha256"] for row in record["license_files"])
    require(all(isinstance(sha, str) and SHA256.fullmatch(sha) for sha in hashes),
            "invalid shareware member pin")
    return hashes


def audit_inputs(info: dict, scratch: Path) -> tuple[Path, list[Path], list[Path]]:
    root, cd, disk, config = (info[k] for k in ("root", "cd", "disk", "config"))
    free = shareware_hashes(root, info["commit"])
    inventory = load_inventory(info)
    info["private_roots"] = list(info["policy"].get("private_roots", [])) + list(inventory.get("private_roots", []))
    info["allowed_text"] = allowed_text_rows(info, inventory)
    info["private_duplicates"] = private_duplicate_rows(info, inventory)
    # Exceptions belong to the built revision, just like the source catalogue.
    # A local edit of the allowlist must not bless an older built artifact.
    selected = source_files(root, info["commit"], config["source_tree"]["include"], config)
    public_test_keys = (git_json(root, info["commit"], PUBLIC_TEST_KEYS)
                        if "ciukios/" + PUBLIC_TEST_KEYS in selected
                        else {"schema_version": 1, "keys": []})
    audit = PayloadAudit(root, info["private_roots"], free, host_text_labels(info["allowed_text"], disk["payloads"], layout=disk),
                         public_test_keys=public_test_keys,
                         repository_sources={n.removeprefix("ciukios/") for n in selected},
                         private_duplicates=info["private_duplicates"])
    audit.fat(info["image"], scratch, physical_payloads(disk, info["image"], scratch, root), allow_image_fixtures=True)
    tree = scratch / "iso"
    command("xorriso", "-osirrox", "on", "-indev", str(info["iso"]), "-extract", "/", str(tree), root=root)
    expected = records(cd["iso_tree"])
    found = {}
    for path in tree.rglob("*"):
        name = safe_name(path.relative_to(tree).as_posix())
        require(not path.is_symlink(), "ISO symlink refused")
        if path.is_file():
            require(name.casefold() not in found, "duplicate ISO path")
            found[name.casefold()] = path
    require(found.keys() == expected.keys(), "ISO files differ from manifest (missing/unlisted files)")
    # fx-relaudit: the El Torito boot image is the Setup CD's installation
    # medium, bound by the CD manifest like the disk image by its manifest:
    # scan its raw bytes, then audit its FAT as a trusted top-level image in
    # its physical layout, before every other ISO file.
    boot_name = safe_name(cd["boot_image"]["iso_path"]).casefold()
    require(boot_name in found and expected[boot_name]["sha256"] == cd["boot_image"]["sha256"]
            and expected[boot_name]["size"] == cd["boot_image"]["bytes"], "CD boot image differs from its record")
    boot_rows = [dict(r, path=r.get("physical_path", r["path"])) for r in cd["boot_image"]["files"]]
    boot_physical = {r["path"].casefold(): r.get("physical_path", r["path"]) for r in cd["boot_image"]["files"]}
    catalog_name = iso_catalog_name(cd)
    components = component_catalogue(found.get("componen/setup.lst"))
    # Lead decision 5: the allowed text's copies on the boot volume and in
    # \LICENSES (named by INDEX.TXT), and its extent in the raw boot image.
    audit.allowed_text.update(host_text_labels(info["allowed_text"], cd["boot_image"]["files"], boot_name + ":"))
    audit.allowed_text.update(licence_copy_labels(info["allowed_text"], found.get("licenses/index.txt")))
    boot_extents = []
    for row in info["allowed_text"]:
        record = next((r for r in cd["boot_image"]["files"] if r["path"] == row["path"]
                       and r["sha256"] == row["sha256"] and r["size"] == row["size"]), None)
        if record is not None:
            extents = fat_file_extents(found[boot_name], record.get("physical_path", record["path"]).lstrip("/"),
                                       row["size"], root)
            require(extent_digest(found[boot_name], extents) == row["sha256"],
                    f"allowed host-text extent differs from its record: {row['path']}")
            boot_extents += extents
    boot_found, copies = {}, 0
    for name in sorted(found, key=lambda n: n != boot_name):
        path = found[name]
        verify_file(path, expected[name])
        if name == boot_name:
            audit.file(path, name, scratch, interpret=False, host_text_extents=boot_extents or None)
            boot_found = audit.fat(path, scratch, boot_rows, where=name + ":", allow_image_fixtures=True)
            continue
        if name == catalog_name:
            # Fully parsed: its only free bytes are the 24-byte ID string,
            # scanned below with the other identity checks.
            require(expected[name]["sha256"] == cd.get("iso", {}).get("catalog_file_sha256")
                    and el_torito_catalog(path.read_bytes()), "invalid El Torito boot catalog")
            audit.file(path, name, scratch, interpret=False)
            continue
        # A Setup component that is a byte-identical copy of the boot-image
        # payload at its catalogue destination was audited there, under its
        # real name; build_cd already requires such copies to be identical.
        logical = components.get(name)
        if logical is not None and logical.casefold() in boot_physical:
            member = boot_found.get(safe_name(boot_physical[logical.casefold()]).casefold())
            if member is not None and all(member[k] == expected[name][k] for k in ("sha256", "size")):
                copies += 1
                continue
        # Sources retain the unconditional GnuPG path/private-key-block guard;
        # installed-byte logs and host-path checks do not apply to source text.
        audit.file(path, name, scratch, scan=not name.startswith("sources/"),
                   repository_tree=name == ("sources/" + config["source_tree"].get("archive", "CIUKIOS.TXZ")).casefold())
    info["iso_component_copies"] = copies
    # Enforce the component catalogue recorded at the built commit for both media.
    # sec-user-02: the ready image's generated account seed and bootstrap.state
    # (build_image.py, user-security-contract.md 5.2) are disk-only system
    # state; build_cd keeps them off the Setup medium and outside the
    # component catalogue. Their bytes were audited with the image above.
    provisioning = disk.get("provisioning") or {}
    rows = {r["path"]: r for r in disk["payloads"]}
    ready_only = set()
    if provisioning:
        require(provisioning.get("kind") == "ready"
                and all(isinstance(provisioning.get(k), str) and provisioning[k] in rows
                        and rows[provisioning[k]]["sha256"] == provisioning.get(k + "_sha256")
                        for k in ("seed", "state")), "invalid ready-image provisioning record")
        ready_only = {provisioning["seed"], provisioning["state"]}
    try:
        packages = [p["name"] for p in disk.get("games", {}).get("packages", [])]
        _, _, disk_required = build_cd.eligibility(config, [p for p in rows if p not in ready_only], packages)
        # As build_cd: CD-only Setup components (COMPONEN/SETUP.LST, e.g. the
        # optional full SoundFont bank) join the CD's eligibility and sources.
        cd_paths = sorted({r["path"] for r in cd["boot_image"]["files"]} | set(components.values()))
        _, present, cd_required = build_cd.eligibility(config, cd_paths, packages)
    except SystemExit as error:
        raise Refusal(str(error)) from error
    require(set(cd["components"]["present"]) == set(present), "CD component catalogue differs from source")
    sources = []
    for name in sorted(set(disk_required + cd_required)):
        spec = config["archives"][name]
        row = cd["archives"][name]
        path = found[("sources/" + name).casefold()]
        verify_file(path, row)
        if spec["kind"] == "source-tree":
            info["source_closure"] = verify_source_archive(path, root, info["commit"], config)
        elif spec["kind"] == "pinned":
            pin = git_json(root, info["commit"], spec["pin"])
            for key in spec["key"].split("."):
                pin = pin[key]
            require(digest(path) == pin, f"source archive pin mismatch: {name}")
        elif spec["kind"] == "produced":
            require(digest(path) == build_cd.manifest_value(disk, spec["manifest_key"]),
                    f"produced source hash mismatch: {name}")
        else:
            raise Refusal(f"unknown source archive kind: {name}")
        sources.append(path)
    require(any(p.name.upper() == "WINE100.TXZ" for p in sources), "missing pinned Wine corresponding source")
    notices = [p for name, p in found.items() if name.startswith("licenses/")]
    require(notices and "licenses/index.txt" in found and "licenses/sources.txt" in found,
            "missing CD license texts/index")
    # build_cd names repo notices sequentially. Verify their bytes, not a label.
    notice_hashes = {digest(p) for p in notices}
    for component in config["components"]:
        if component["id"] in present:
            for name in component.get("licence_files", []):
                require(hashlib.sha256(git_bytes(root, info["commit"], name)).hexdigest() in notice_hashes,
                        f"missing component notice: {name}")
    # Every installed license must also accompany the separate disk packages.
    for row in disk["payloads"]:
        if row["path"].casefold().startswith("/system/licenses/"):
            require(row["sha256"] in notice_hashes, f"missing installed notice: {row['path']}")
    games_notices = (audit_games(info, scratch, free, notice_hashes,
                                image_fixtures=[r for r in audit.compressed_fixtures
                                                if "image_path" in r or "volume_path" in r])
                     if "games" in edition_artifacts(info) else [])
    info["games_notices"] = games_notices
    # fx-relbeta: findings are collected, not raised one by one, so a single
    # dry run lists every private-data, source, notice and README problem.
    games_audit = info.get("games_audit")
    installed = audit.installed | (games_audit.installed if games_audit is not None else set())
    installed_paths = {r["path"].casefold().lstrip("/") for r in disk["payloads"]}
    source_findings, summary = check_release_sources(info, inventory, sources, installed, installed_paths)
    readme = tester_readme(info)
    info["corresponding_source"] = summary
    # The manifests are distributed artifacts of their own (base/games groups).
    for path in (info["disk_manifest"], info["cd_manifest"], *([info["games_manifest"]] if "games" in edition_artifacts(info) else [])):
        audit.findings += [f"{kind} in distributed manifest: {path.name}" for kind in sorted(digest_scan(path)[1])]
    findings = (audit.findings + (games_audit.findings if games_audit is not None else []) + source_findings
                + (check_tester_readme(readme.decode("utf-8", "replace"), info) if readme is not None
                   else [f"missing tester README {TESTER_README} at the source commit"]))
    info["findings"] = list(dict.fromkeys(findings))   # one line per distinct finding
    info["public_test_key_hits"] = audit.allowlist_hits + (games_audit.allowlist_hits if games_audit is not None else [])
    return tree, sources, notices


def audit_games(info: dict, scratch: Path, free: set[str], base_notices: set[str], *,
                image_fixtures: list[dict] | None = None) -> list[Path]:
    """Audit variant bytes against the catalogue at the approved source commit."""
    root, commit = info["root"], info["commit"]
    catalogue = git_json(root, commit, build_games_edition.CATALOG)
    pins = git_json(root, commit, build_games_edition.PINS)
    titles = build_games_edition.validate_catalogue(catalogue, pins)
    disk = info["games_disk"]
    expected = records(disk["payloads"])
    base = records(info["disk"]["payloads"])
    replaced = {"system/dos/unified.img", "system/dos/unified.sha"}
    require(all(name in expected and all(expected[name][k] == row[k] for k in ("sha256", "size"))
                for name, row in base.items() if name not in replaced), "games edition changes a base payload")
    free = free | {r["sha256"] for t, _ in titles for r in t["installed"]["files"]}
    title_notices = {t["id"]: build_games_edition.notice_pins(t, p,
                     lambda name: git_json(root, commit, name)) for t, p in titles}
    free |= {r["sha256"] for rows in title_notices.values() for r in rows}
    audit = PayloadAudit(root, info.get("private_roots", info["policy"].get("private_roots", [])), free,
                         host_text_labels(info.get("allowed_text", []), disk["payloads"], layout=disk),
                         public_test_keys={"schema_version": 1, "keys": [],
                                           "compressed_fixtures": image_fixtures or []},
                         private_duplicates=info.get("private_duplicates", []))
    info["games_audit"] = audit
    audit.fat(info["games_image"], scratch, physical_payloads(disk, info["games_image"], scratch, root),
              allow_image_fixtures=True)
    metadata = disk.get("games_edition", {})
    require(metadata.get("catalogue_sha256") == hashlib.sha256(git_bytes(root, commit, build_games_edition.CATALOG)).hexdigest(),
            "games catalogue differs from source commit")
    nested = scratch / "games-dos.img"
    command("mcopy", "-i", fat_volume(info["games_image"]), "::" + physical_path(disk, "/system/dos/UNIFIED.IMG"),
            str(nested), root=root)
    # Separately extracted volumes keep their medium path for pinned rows.
    installed = audit.fat(nested, scratch, volume=physical_path(disk, "/system/dos/UNIFIED.IMG").lstrip("/"))
    original = scratch / "base-dos.img"
    command("mcopy", "-i", fat_volume(info["image"]), "::" + physical_path(info["disk"], "/system/dos/UNIFIED.IMG"),
            str(original), root=root)
    original_rows = audit.fat(original, scratch,
                              volume=physical_path(info["disk"], "/system/dos/UNIFIED.IMG").lstrip("/"))
    require(all(name in installed and all(installed[name][k] == row[k] for k in ("size", "sha256"))
                for name, row in original_rows.items()), "games edition changes a base DOS payload")
    sidecar = scratch / "games-dos.sha"
    command("mcopy", "-i", fat_volume(info["games_image"]), "::" + physical_path(disk, "/system/dos/UNIFIED.SHA"),
            str(sidecar), root=root)
    require(sidecar.read_bytes() == (digest(nested) + "\n").encode(), "games DOS sidecar mismatch")
    for title, _ in titles:
        for row in title["installed"]["files"]:
            name = build_games_edition.install_path(title, row["path"]).casefold().lstrip("/")
            require(name in installed and all(installed[name][k] == row[k] for k in ("sha256", "size")),
                    f"games edition installed pin mismatch: {title['id']}/{row['path']}")
        link = f"windows/start menu/programs/games/{title['target']}.lnk".casefold()
        data = build_games_edition.shortcut(title)
        require(link in expected and expected[link]["sha256"] == hashlib.sha256(data).hexdigest() and
                expected[link]["size"] == len(data), f"missing Games menu/registration: {title['id']}")
    documents = disk.get("games_edition", {}).get("notices", [])
    require(documents and {r["title"] for r in documents} == {t["id"] for t, _ in titles},
            "missing games-edition title notices")
    folder = scratch / "games-notices"
    folder.mkdir()
    notices = []
    volume = fat_volume(info["games_image"])
    for title, pin in titles:
        rows = [r for r in documents if r["title"] == title["id"]]
        required = title_notices[title["id"]]
        require({r["sha256"] for r in rows} >= {r["sha256"] for r in required},
                f"missing pinned game terms: {title['id']}")
        for row in rows:
            name = safe_name(row["path"])
            require(name.startswith(f"system/licenses/games/{title['id']}/"), "game notice outside title licenses")
            target = folder / name.removeprefix("system/licenses/")
            require(not target.exists() and not target.is_symlink(), "duplicate game notice path")
            target.parent.mkdir(parents=True, exist_ok=True)
            command("mcopy", "-i", volume, "::" + physical_path(disk, "/" + name), str(target), root=root)
            verify_file(target, row)
            notices.append(target)
    hashes = base_notices | {digest(p) for p in notices}
    for row in disk["payloads"]:
        if row["path"].casefold().startswith("/system/licenses/"):
            require(row["sha256"] in hashes, f"missing games installed notice: {row['path']}")
    return notices


def load_inventory(info: dict) -> dict:
    """config/release-sources.json at the built commit (schema 1)."""
    try:
        inventory = git_json(info["root"], info["commit"], RELEASE_SOURCES)
    except (Refusal, KeyError, ValueError) as error:
        raise Refusal(f"missing or invalid {RELEASE_SOURCES} at the source commit: {error}") from error
    require(isinstance(inventory, dict) and inventory.get("schema_version") == 1
            and all(isinstance(inventory.get(k), dict) for k in ("vendored", "external", "downloads")),
            f"unsupported {RELEASE_SOURCES} schema")
    for relative in inventory.get("private_roots", []):
        require(isinstance(relative, str) and not Path(relative).is_absolute() and ".." not in Path(relative).parts,
                "inventory private roots must be repository-relative")
    rows = inventory.get("allowed_host_text", [])
    require(isinstance(rows, list) and all(
        isinstance(r, dict) and set(r) == {"path", "sha256", "size", "repository_path", "provenance"}
        and isinstance(r["path"], str) and r["path"].startswith("/system/licenses/")
        and safe_name(r["path"][1:]) == r["path"][1:]
        and isinstance(r["sha256"], str) and SHA256.fullmatch(r["sha256"])
        and type(r["size"]) is int and r["size"] > 0
        and isinstance(r["repository_path"], str)
        and safe_name(r["repository_path"], source_member=True) == r["repository_path"]
        and isinstance(r["provenance"], str) and bool(r["provenance"].strip()) for r in rows)
        and len({r["path"].casefold() for r in rows}) == len(rows),
        "allowed_host_text rows need path, sha256, size, repository_path and provenance (one file each)")
    duplicates = inventory.get("private_duplicates", [])
    require(isinstance(duplicates, list), "invalid private-duplicate rows")
    for row in duplicates:
        validate_private_duplicate(row, PRIVATE_ROOTS + build_dos_image.LOCAL_PAYLOAD_DIRS
                                   + tuple(inventory.get("private_roots", [])))
    require(len({r["repository_path"] for r in duplicates}) == len(duplicates), "duplicate private-duplicate row")
    return inventory


def private_duplicate_rows(info: dict, inventory: dict) -> list[dict]:
    """The private-duplicate rows (fx-relaudit round 3), each bound to the
    tracked public file at the built commit and to the private file the audit
    indexes: both must have exactly the row's SHA-256 and size."""
    rows = inventory.get("private_duplicates", [])
    roots = PRIVATE_ROOTS + build_dos_image.LOCAL_PAYLOAD_DIRS + tuple(info["private_roots"])
    for row in rows:
        validate_private_duplicate(row, roots)
        data = git_bytes(info["root"], info["commit"], row["repository_path"])
        require(hashlib.sha256(data).hexdigest() == row["sha256"] and len(data) == row["size"],
                f"private-duplicate row differs from its public source: {row['repository_path']}")
        private = info["root"] / row["private_path"]
        require(private.is_file() and not private.is_symlink() and private.stat().st_size == row["size"]
                and digest(private) == row["sha256"],
                f"private-duplicate row names an absent or different private file: {row['repository_path']}")
    return rows


def allowed_text_rows(info: dict, inventory: dict) -> list[dict]:
    """The allowed host-text rows, each bound to the exact tracked upstream
    text at the built commit (fx-relaudit round 2, lead decision 5)."""
    rows = inventory.get("allowed_host_text", [])
    for row in rows:
        data = git_bytes(info["root"], info["commit"], row["repository_path"])
        require(hashlib.sha256(data).hexdigest() == row["sha256"] and len(data) == row["size"],
                f"allowed host text differs from its source: {row['repository_path']}")
    return rows


def host_text_labels(rows: list[dict], payloads: list[dict], where: str = "", *, layout: dict | None = None) -> dict[str, str]:
    """Audit labels of the allowed files' copies among one medium's rows:
    the row's logical path in its physical spelling, with the same bytes."""
    labels = {}
    for row in rows:
        for record in payloads:
            if record["path"] == row["path"] and record["sha256"] == row["sha256"] and record["size"] == row["size"]:
                physical = record.get("physical_path") or (physical_path(layout, row["path"]) if layout else row["path"])
                labels[(where + physical.lstrip("/")).casefold()] = row["sha256"]
    return labels


def licence_copy_labels(rows: list[dict], index: Path | None) -> dict[str, str]:
    """\\LICENSES copies of the allowed files, named by INDEX.TXT
    (build_cd.licence_tree: `Lnnnn.TXT  sha256  size  payload:<path>`)."""
    labels = {}
    if index is None or not rows:
        return labels
    wanted = {"payload:" + r["path"]: r for r in rows}
    for line in index.read_text(encoding="utf-8").splitlines():
        fields = line.split()
        if len(fields) == 4 and re.fullmatch(r"L[0-9]{4}\.TXT", fields[0]) and fields[3] in wanted:
            row = wanted[fields[3]]
            if fields[1] == row["sha256"] and fields[2] == str(row["size"]):
                labels[("licenses/" + fields[0]).casefold()] = row["sha256"]
    return labels


def tracked_imports(root: Path, commit: str) -> list[str]:
    """Top-level third_party/ directories of the built commit."""
    listing = command("git", "ls-tree", "-d", "--name-only", commit, "third_party/", root=root)
    return sorted(line.removeprefix("third_party/") for line in listing.splitlines() if line.strip())


def produced_source_findings(label: str, row: dict, default_paths: list[str], archive: str, path: Path,
                             root: Path, commit: str) -> list[str]:
    """An import's source inside a produced \\SOURCES archive (fx-relaudit round 2).

    `archive_members` maps archive member names (a trailing / is a prefix) to
    repository paths; the default is `ciukios/<path>` for each default path,
    the layout unified_dos.corresponding_source writes. Every mapping must
    match a member, and every matched member must be the checkout bytes of
    that repository file at the built commit."""
    mapping = row.get("archive_members") or {"ciukios/" + p: p for p in default_paths}

    def safe(value):
        try:
            return safe_name(value.rstrip("/"), source_member=True) == value.rstrip("/")
        except Refusal:
            return False
    if not (isinstance(mapping, dict) and mapping and all(
            isinstance(k, str) and isinstance(v, str) and k.endswith("/") == v.endswith("/")
            and safe(k) and safe(v) for k, v in mapping.items())):
        return [f"{label}: invalid archive_members for {archive}"]
    findings, wanted = [], {}
    try:
        with tarfile.open(path, "r:*") as tar:
            members = {m.name.removeprefix("./"): m for m in tar if m.isfile()}
            for prefix, target in sorted(mapping.items()):
                matched = sorted(n for n in members if (n.startswith(prefix) if prefix.endswith("/") else n == prefix))
                if not matched:
                    findings.append(f"{label}: {archive} has no source member {prefix}")
                for name in matched:
                    repo = target + name[len(prefix):] if prefix.endswith("/") else target
                    if repo in wanted:
                        findings.append(f"{label}: {archive} maps two members to {repo}")
                        continue
                    data = tar.extractfile(members[name]).read(MAX_CHECKOUT_BYTES + 1)
                    require(len(data) <= MAX_CHECKOUT_BYTES, f"source member size limit exceeded: {name}")
                    wanted[repo] = (name, hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest())
    except (tarfile.TarError, OSError, EOFError, lzma.LZMAError) as error:
        return [f"{label}: unreadable {archive}: {error}"]
    if not wanted:
        return findings
    try:
        tracked = checkout_objects(root, commit, source_files(root, commit, sorted(wanted)))
    except Refusal:   # none of the mapped files is tracked at the commit
        tracked = {}
    for repo, (name, oid) in sorted(wanted.items()):
        expected = tracked.get("ciukios/" + repo)
        if expected is None:
            findings.append(f"{label}: {archive} member {name} is not {repo} at the source commit")
        elif expected[1] != oid:
            findings.append(f"{label}: {archive} member {name} differs from {repo} at the source commit")
    return findings


def check_release_sources(info: dict, inventory: dict, sources: list[Path], installed: set[str],
                          installed_paths: set[str]) -> tuple[list[str], list[dict]]:
    """Corresponding source and notices of every import (config/release-sources.json).

    An import compiled into a shipped binary needs its source in a verified
    \\SOURCES archive: CIUKIOS.TXZ through a source_tree include, or the pinned
    archive the inventory names, which must be the exact pin of the CD catalogue.
    Its notices must be installed byte-for-byte (disk, Games disk or CD
    \\LICENSES). Unclassified imports and downloads fail closed.
    """
    root, commit, config = info["root"], info["commit"], info["config"]
    findings: list[str] = []
    summary: list[dict] = []
    present = {p.name.upper() for p in sources}
    archives = {p.name.upper(): p for p in sources}
    tree_archive = config["source_tree"].get("archive", "CIUKIOS.TXZ")
    includes = config["source_tree"]["include"]
    vendored, external = inventory["vendored"], inventory["external"]
    tracked = tracked_imports(root, commit)
    findings += [f"unclassified import third_party/{n}/: add it to {RELEASE_SOURCES}"
                 for n in sorted(set(tracked) - set(vendored))]
    findings += [f"{RELEASE_SOURCES} names an absent import: third_party/{n}/"
                 for n in sorted(set(vendored) - set(tracked))]

    def covered(path: str) -> bool:
        return any(path == entry or (entry.endswith("/") and path.startswith(entry)) for entry in includes)

    def check(label: str, row: dict, default_paths: list[str]) -> str:
        shipped = row.get("shipped")
        if shipped not in SHIPPED:
            findings.append(f"{label}: unknown disposition {shipped!r}")
            return "finding"
        if shipped in ("no", "reference"):
            if not str(row.get("reason", "")).strip():
                findings.append(f"{label}: not shipped without a reason")
                return "finding"
            return "not shipped"
        before = len(findings)
        if not (row.get("notices") or row.get("installed_notices") or str(row.get("notices_via", "")).strip()):
            findings.append(f"{label}: shipped without notices")
        for name in row.get("notices", []):
            try:
                data = git_bytes(root, commit, name)
            except (Refusal, KeyError):
                findings.append(f"{label}: notice {name} is absent at the source commit")
                continue
            if hashlib.sha256(data).hexdigest() not in installed:
                findings.append(f"{label}: notice {name} is not installed on the media (disk, Games disk or CD \\LICENSES)")
        for name in row.get("installed_notices", []):
            if name.casefold().lstrip("/") not in installed_paths:
                findings.append(f"{label}: installed notice {name} is absent from the Base disk")
        if shipped == "binary":
            archive = row.get("source")
            if not isinstance(archive, str):
                findings.append(f"{label}: shipped binary without a corresponding-source archive")
            elif archive.upper() not in present:
                findings.append(f"{label}: corresponding source {archive} is not on the Setup CD (\\SOURCES)")
            elif archive.upper() == tree_archive.upper():
                for path in row.get("paths", default_paths):
                    if not covered(path):
                        findings.append(f"{label}: {path} is not in {tree_archive} (config/cd-components.json source_tree)")
            elif default_paths and config["archives"].get(archive, {}).get("kind") == "produced":
                # fx-relaudit round 2 (lead decision 6): sources the build
                # places in a produced archive (UNIDOS.TXZ: FreeDOS, dosfsck)
                # are checked there, member by member, against the commit.
                findings.extend(produced_source_findings(label, row, default_paths, archive, archives[archive.upper()],
                                                         root, commit))
            elif default_paths:
                findings.append(f"{label}: vendored source must be in {tree_archive}")
            else:
                spec = config["archives"].get(archive, {})
                if spec.get("kind") != "pinned" or (spec.get("pin"), spec.get("key")) != (row.get("pin"), row.get("key")):
                    findings.append(f"{label}: {archive} is not the CD's pinned copy of {row.get('pin')}:{row.get('key')}")
        return "ok" if len(findings) == before else "finding"

    for name in sorted(vendored):
        row = vendored[name]
        status = check(f"third_party/{name}", row, [f"third_party/{name}/"])
        summary.append({"import": f"third_party/{name}/", "licence": row.get("licence"), "shipped": row.get("shipped"),
                        "in": row.get("in", []), "source": row.get("source"), "status": status,
                        "copyleft": "GPL" in str(row.get("licence", "")) or "General Public License" in str(row.get("licence", ""))})
    for name in sorted(external):
        row = external[name]
        status = check(f"external {name}", row, [])
        summary.append({"import": name, "file": row.get("file"), "licence": row.get("licence"), "shipped": row.get("shipped"),
                        "in": row.get("in", []), "source": row.get("source"), "status": status,
                        "copyleft": "GPL" in str(row.get("licence", ""))})
    # Local build inputs: every build/downloads entry of this workstation is classified.
    downloads = root / "build/downloads"
    mapping = inventory["downloads"]
    entries = sorted(p.name for p in downloads.iterdir()) if downloads.is_dir() else []
    for entry in entries:
        rule = mapping.get(entry)
        if not isinstance(rule, dict):
            findings.append(f"unclassified build input build/downloads/{entry}: add it to {RELEASE_SOURCES}")
        elif "external" in rule:
            for row_name in rule["external"]:
                row = external.get(row_name)
                if row is None or not str(row.get("file", "")).startswith(f"build/downloads/{entry}"):
                    findings.append(f"build/downloads/{entry}: maps to an unknown or mismatched external row {row_name}")
        elif rule.get("shipped") not in SHIPPED or not str(rule.get("reason", "")).strip():
            findings.append(f"build/downloads/{entry}: needs a disposition and a reason")
    return findings, summary


def tester_readme(info: dict) -> bytes | None:
    try:
        data = git_bytes(info["root"], info["commit"], TESTER_README)
    except (Refusal, KeyError):
        return None
    info["tester_readme"] = data
    return data


def media_suffixes(info: dict) -> list[str]:
    """'-base-setup.iso' style names of the installable artifacts."""
    stem = "ciukios-" + info["version"]
    return [name[len(stem):] for group in edition_artifacts(info).values() for name in group
            if name.endswith(("disk.zip", "setup.iso", "qemu.zip", "vmware.zip", "virtualbox.zip", "appliance.ova"))]


def check_tester_readme(text: str, info: dict) -> list[str]:
    """The tester README (docs/beta-testers.md): install steps for every
    artifact, minimum hardware, Collect logs and the send step with the
    owner's manual upload destination."""
    findings = []
    headings = {line.lstrip("#").strip().casefold() for line in text.splitlines() if line.startswith("#")}
    findings += [f"tester README lacks the section '{h}'" for h in README_HEADINGS if h.casefold() not in headings]
    flat = " ".join(text.split())   # Markdown wraps lines; terms are matched across them
    findings += [f"tester README does not name {t}" for t in (*media_suffixes(info), *README_TERMS) if t not in flat]
    if REPORT_PLACEHOLDER.search(text):
        findings.append("tester README contains an unresolved report destination placeholder")
    destination = report_destination.report_url()
    for term in ("[report-destination]: " + destination, "Report a problem page", "through its form", "description", "report code"):
        if term not in flat:
            findings.append(f"tester README lacks manual report destination instruction: {term}")
    if EMAIL.search(text):
        findings.append("tester README contains an e-mail address; use the manual report form")
    forbidden = PUBLIC_FORBIDDEN.search(text)
    if forbidden:
        findings.append(f"tester README names a specific PC model: {forbidden[0]}")
    return findings


def text_row(name: str, text: str) -> dict:
    data = text.encode("utf-8")
    return {"name": name, "sha256": hashlib.sha256(data).hexdigest(), "size": len(data)}


def file_row(name: str, path: Path) -> dict:
    return {"name": name, "sha256": digest(path), "size": path.stat().st_size}


def artifact_manifest(info: dict, sources: list[Path], notices: list[Path], converted: Path | None = None) -> dict:
    """The manifest of every tester-facing artifact, from the canonical outputs.

    Copies (ISO, manifests, TESTERS.md) carry their final SHA-256. ZIP and OVA
    containers are written at packaging (SHA256SUMS then binds them); their
    members are listed with the hashes that are fixed now. Converted VM disks
    have hashes only when the conversions ran (--with-conversions).
    """
    stem = "ciukios-" + info["version"]
    image, games = info["image"], info["games_image"]
    readme = info.get("tester_readme")
    conv = {}
    if converted is not None:
        conv = {p.name: file_row(p.name, p) for p in converted.iterdir()
                if p.name in ("ciukios.qcow2", "ciukios.vdi", "ciukios.vmdk", "ciukios-stream.vmdk")}

    def disk_member(name: str) -> dict:
        return conv.get(name, {"name": name, "sha256": None, "size": None,
                               "note": "qemu-img conversion at packaging, compared sector-for-sector with the Base disk"})

    shell, cmd = qemu_launchers()
    vbox_sh, vbox_cmd = vbox_scripts()
    rows = []
    for edition, names in edition_artifacts(info).items():
        for name in names:
            suffix = name[len(stem) + len(edition) + 2:]
            row = {"artifact": name, "edition": edition, "sha256": None, "size": None}
            if suffix == "disk.zip":
                source = games if edition == "games" else image
                row.update(kind="raw-disk-zip", derived_from=str(source.relative_to(info["root"])),
                           members=[file_row("ciukios.img", source), text_row("README.txt", DISK_README)],
                           install="TESTERS.md: Install the raw disk image" + (" / Games edition" if edition == "games" else ""))
            elif suffix == "setup.iso":
                row.update(kind="setup-iso", sha256=info["cd"]["iso"]["sha256"], size=info["cd"]["iso"]["bytes"],
                           derived_from=str(info["iso"].relative_to(info["root"])), install="TESTERS.md: Install from the Setup CD")
            elif suffix == "build-manifest.json":
                path = info["games_manifest"] if edition == "games" else info["disk_manifest"]
                row.update(kind="manifest", sha256=digest(path), size=path.stat().st_size)
            elif suffix == "cd-manifest.json":
                row.update(kind="manifest", sha256=digest(info["cd_manifest"]), size=info["cd_manifest"].stat().st_size)
            elif suffix == "qemu.zip":
                row.update(kind="vm-qemu", members=[disk_member("ciukios.qcow2"), text_row("run-qemu.sh", shell),
                                                    text_row("run-qemu.cmd", cmd), text_row("README.txt", VM_README)],
                           install="TESTERS.md: Run in a virtual machine")
            elif suffix == "vmware.zip":
                row.update(kind="vm-vmware", members=[disk_member("ciukios.vmdk"), text_row("ciukios.vmx", vmx()),
                                                      text_row("README.txt", VM_README)],
                           install="TESTERS.md: Run in a virtual machine")
            elif suffix == "virtualbox.zip":
                row.update(kind="vm-virtualbox", members=[disk_member("ciukios.vdi"), text_row("create-vm.sh", vbox_sh),
                                                          text_row("create-vm.cmd", vbox_cmd), text_row("README.txt", VBOX_README)],
                           install="TESTERS.md: Run in a virtual machine")
            elif suffix == "appliance.ova":
                members = [disk_member("ciukios-stream.vmdk")]
                if converted is not None and (converted / "ciukios-stream.vmdk").is_file():
                    ovf = ovf_descriptor(converted / "ciukios-stream.vmdk", image.stat().st_size, info["version"])
                    members.insert(0, {"name": "ciukios.ovf", "sha256": hashlib.sha256(ovf).hexdigest(), "size": len(ovf)})
                row.update(kind="vm-ova", members=members, install="TESTERS.md: Run in a virtual machine")
            elif suffix == "sources.zip":
                row.update(kind="corresponding-source", members=[file_row("SOURCES/" + p.name, p) for p in sources])
            elif suffix == "notices.zip":
                members = [file_row("LICENSES/" + p.name, p) for p in notices]
                if edition == "games":
                    members += [file_row("LICENSES/" + p.name, p) for p in info.get("games_notices", [])]
                row.update(kind="notices", members=members)
            elif suffix == "NOTES.md":
                if info["approved"]:
                    row.update(text_row(name, edition_notes(info, edition)), kind="notes")
                    row.pop("name")
                else:
                    row.update(kind="notes", note="generated at packaging from the owner's approval record")
            elif suffix == "TESTERS.md":
                row.update(kind="tester-readme", source=TESTER_README,
                           sha256=hashlib.sha256(readme).hexdigest() if readme is not None else None,
                           size=len(readme) if readme is not None else None)
            elif suffix == "SHA256SUMS":
                row.update(kind="checksums", note="written at packaging over this group")
            rows.append(row)
    return {"schema_version": 1, "version": info["version"], "source_commit": info["commit"],
            "mode": "approved" if info["approved"] else "candidate (no owner approval; publication refused)",
            "inputs": {"base_image": {"path": str(image.relative_to(info["root"])), "sha256": info["sha256"],
                                      "size": image.stat().st_size},
                       "games_image": {"path": str(games.relative_to(info["root"])), "sha256": info["games_sha256"],
                                       "size": games.stat().st_size} if "games" in edition_artifacts(info) else None,
                       "setup_iso": {"path": str(info["iso"].relative_to(info["root"])),
                                     "sha256": info["cd"]["iso"]["sha256"], "size": info["cd"]["iso"]["bytes"]}},
            "artifacts": rows, "corresponding_source": info.get("corresponding_source", []),
            "source_closure": info.get("source_closure"), "cd_size": info.get("cd_size"),
            "source_rebuild": info.get("source_rebuild"),
            "release_gates": info.get("release_gates"),
            "signing": {"key_id": info.get("signing_key"), "configured": bool(info.get("signing_key"))},
            "signature_steps": info.get("signature_steps", []),
            "public_test_key_hits": info.get("public_test_key_hits", []),
            "findings": info.get("findings", [])}


def release_tags(root: Path, version: str, remote: bool) -> list[str]:
    tag = "v" + version
    identities = [tag, tag + "-games", tag + "-vm"]
    tags = command("git", "for-each-ref", "--format=%(refname:strip=2)",
                   *("refs/tags/" + name for name in identities), root=root).splitlines()
    if remote:
        refs = json.loads(command("gh", "api", f"repos/{REPO}/git/matching-refs/tags/{tag}", root=root))
        tags += [r["ref"].removeprefix("refs/tags/") for r in refs]
    return tags


def artifacts(info: dict) -> list[str]:
    return [name for group in edition_artifacts(info).values() for name in group] + [
        name + ".asc" for group in edition_artifacts(info).values() for name in group if name.endswith("-SHA256SUMS")
    ] + ["RELEASE-NOTES.md", "SHA256SUMS", "SHA256SUMS.asc"]


def edition_artifacts(info: dict) -> dict[str, list[str]]:
    stem = "ciukios-" + info["version"]
    media = {"base": ["disk.zip", "setup.iso", "build-manifest.json", "cd-manifest.json"],
             "games": ["disk.zip", "build-manifest.json"],
             "vm": ["qemu.zip", "vmware.zip", "virtualbox.zip", "appliance.ova"]}
    return {edition: [stem + "-" + edition + "-" + name for name in names +
                     ["sources.zip", "notices.zip", "NOTES.md", "TESTERS.md", "SHA256SUMS"]]
            for edition, names in media.items() if edition in info.get("selected_editions", media)}


def conversion_commands(image: Path, directory: Path) -> list[list[str]]:
    return [["qemu-img", "convert", "-f", "raw", "-O", fmt, *(["-o", options] if options else []),
             str(image), str(directory / name)]
            for fmt, options, name in (("qcow2", "compat=1.1", "ciukios.qcow2"),
                                       ("vdi", "", "ciukios.vdi"),
                                       ("vmdk", "subformat=streamOptimized,adapter_type=ide", "ciukios-stream.vmdk"),
                                       ("vmdk", "subformat=monolithicSparse,adapter_type=ide", "ciukios.vmdk"))]


def convert_disks(image: Path, directory: Path, root: Path) -> None:
    for args in conversion_commands(image, directory):
        command(*args, root=root)
        target = Path(args[-1])
        fmt = args[args.index("-O") + 1]
        record = json.loads(command("qemu-img", "info", "--output=json", "-f", fmt, str(target), root=root))
        require(record["format"] == fmt and record["virtual-size"] == image.stat().st_size
                and not record.get("backing-filename"), "converted disk format/size/backing mismatch")
        if fmt == "vmdk":
            expected = "streamOptimized" if "stream" in target.name else "monolithicSparse"
            require(record["format-specific"]["data"]["create-type"] == expected, "wrong VMDK subformat")
        command("qemu-img", "compare", "-f", "raw", "-F", fmt, str(image), str(target), root=root)


# fx-vmpack: every VM package declares the devices of the qualified virtual
# machines in docs/validation/iso-vm-configurations.md ("Exact hardware" and
# "Release VM packages"); tests/host/test_release_stable.py compares them cell
# by cell. QEMU 9.2.0: "AC97" is the ICH 82801AA (8086:2415) with a STAC9700
# codec ID (hw/audio/ac97.c, 0x8384/0x7600), "e1000" is the 82540EM
# (8086:100e, hw/net/e1000.c), i440FX IDE is PIIX3 (8086:7010), and an empty
# default CD-ROM sits on IDE index 2, the secondary master (system/vl.c).
QEMU_OPTIONS = ('-machine pc-i440fx-9.2 -cpu pentium3 -m 512 -smp 1 -vga std '
                '-drive file=ciukios.qcow2,format=qcow2,if=ide,index=0 '
                '-device AC97 -nic user,model=e1000 -rtc base=localtime -boot c')


def qemu_launchers() -> tuple[str, str]:
    options = QEMU_OPTIONS
    shell = ('#!/bin/sh\nset -eu\ncd -- "$(dirname -- "$0")"\n'
             'QEMU=${QEMU:-qemu-system-x86_64}\naccel=tcg\n'
             'available=$("$QEMU" -accel help)\n'
             'case "$(uname -s):$(uname -m)" in\n'
             '  Linux:x86_64|Linux:i?86)\n'
             '    if [ -r /dev/kvm ] && [ -w /dev/kvm ] && '
             'echo "$available" | grep -qw kvm; then accel=kvm; fi ;;\n'
             '  Darwin:x86_64)\n'
             '    if echo "$available" | grep -qw hvf; then accel=hvf; fi ;;\n'
             'esac\n'
             f'"$QEMU" -accel "$accel" {options} "$@" && exit 0\n'
             '[ "$accel" = tcg ] && exit 1\n'
             'echo "Acceleration unavailable; retrying with TCG." >&2\n'
             f'exec "$QEMU" -accel tcg {options} "$@"\n')
    cmd = ('@echo off\nsetlocal\ncd /d "%~dp0"\n'
           'if not defined QEMU set "QEMU=qemu-system-x86_64.exe"\n'
           'set "ACCEL=tcg"\n'
           '"%QEMU%" -accel help 2>nul | findstr /x /c:"whpx" >nul\n'
           'if not errorlevel 1 set "ACCEL=whpx"\n'
           f'"%QEMU%" -accel %ACCEL% {options} %*\n'
           'if not errorlevel 1 exit /b 0\n'
           'if "%ACCEL%"=="tcg" exit /b 1\n'
           'echo Acceleration unavailable; retrying with TCG.\n'
           f'"%QEMU%" -accel tcg {options} %*\nexit /b %errorlevel%\n')
    return shell, cmd.replace("\n", "\r\n")


def ovf_descriptor(disk: Path, capacity: int, version: str) -> bytes:
    for prefix, uri in (("ovf", OVF), ("rasd", RASD), ("vssd", VSSD)):
        ET.register_namespace(prefix, uri)
    def child(parent, tag, text=None, **attrs):
        node = ET.SubElement(parent, f"{{{OVF}}}{tag}", {f"{{{OVF}}}{k}": str(v) for k, v in attrs.items()})
        node.text = text
        return node
    envelope = ET.Element(f"{{{OVF}}}Envelope")
    refs = child(envelope, "References")
    child(refs, "File", id="file1", href=disk.name, size=disk.stat().st_size)
    disks = child(envelope, "DiskSection")
    child(disks, "Info", "Virtual disk")
    child(disks, "Disk", diskId="disk1", fileRef="file1", capacity=capacity,
          capacityAllocationUnits="byte", format=DISK_FORMAT)
    networks = child(envelope, "NetworkSection")
    child(networks, "Info", "Logical network (select NAT on import)")
    child(child(networks, "Network", name="NAT"), "Description", "NAT")
    system = child(envelope, "VirtualSystem", id="CiukiOS")
    child(system, "Info", "CiukiOS " + version)
    child(system, "Name", "CiukiOS " + version)
    os_section = child(system, "OperatingSystemSection", id=1)
    child(os_section, "Info", "Other operating system")
    hardware = child(system, "VirtualHardwareSection")
    child(hardware, "Info", "512 MiB, one CPU, PIIX4 IDE disk (primary master) and CD (secondary master), "
          "E1000 on NAT, sound card, SVGA display")
    spec = child(hardware, "System")
    # DSP0243 1.0.0 8.1: vmx-10 is VMware virtual hardware 10, the qualified
    # VMX (VirtualBox reads the type only to recognise its own exports).
    for name, text in (("ElementName", "Virtual Hardware Family"), ("InstanceID", "0"),
                       ("VirtualSystemIdentifier", "CiukiOS"), ("VirtualSystemType", "vmx-10")):
        ET.SubElement(spec, f"{{{VSSD}}}{name}").text = text
    def item(required=True, **values):
        # DSP0243 1.0.0 8.2: ovf:required defaults to TRUE and an importer
        # fails an Item it does not know; "false" lets it ignore the Item.
        node = child(hardware, "Item") if required else child(hardware, "Item", required="false")
        for name, text in sorted(values.items()):
            ET.SubElement(node, f"{{{RASD}}}{name}").text = str(text)
    item(ElementName="1 virtual CPU", InstanceID=1, ResourceType=3, VirtualQuantity=1)
    item(AllocationUnits="byte * 2^20", ElementName="512 MiB RAM", InstanceID=2, ResourceType=4, VirtualQuantity=512)
    # One OVF IDE controller per channel, as VMware writes them; VirtualBox
    # folds Address 0/1 into its single PIIX4 controller (ApplianceImplImport,
    # i_importMachineGeneric and i_convertDiskAttachmentValues).
    item(Address=0, ElementName="IDE primary channel", InstanceID=3, ResourceSubType="PIIX4", ResourceType=5)
    item(Address=1, ElementName="IDE secondary channel", InstanceID=4, ResourceSubType="PIIX4", ResourceType=5)
    item(AddressOnParent=0, ElementName="System disk", HostResource="ovf:/disk/disk1", InstanceID=5, Parent=3, ResourceType=17)
    item(False, AddressOnParent=0, AutomaticAllocation="false", ElementName="CD-ROM drive (empty)", InstanceID=6,
         Parent=4, ResourceType=15)
    # VirtualBox 7.1 maps E1000 to the 82545EM unless VirtualSystemType names
    # "virtualbox" (ApplianceImplImport.cpp, Appliance::interpret).
    item(AutomaticAllocation="true", Connection="NAT", ElementName="E1000 network", InstanceID=7, ResourceSubType="E1000", ResourceType=10)
    # "ensoniq1371" is what OVFTool writes and VMware supports (VirtualBox
    # ApplianceImplExport.cpp); VirtualBox imports any sound card as AC97.
    item(False, AutomaticAllocation="true", ElementName="Sound card", InstanceID=8, ResourceSubType="ensoniq1371", ResourceType=35)
    # VirtualBox's OVF reader has no case for ResourceType 24: a required
    # display Item would fail the whole import (ovfreader.cpp).
    item(False, ElementName="SVGA display", InstanceID=9, ResourceType=24)
    ET.indent(envelope)
    return ET.tostring(envelope, encoding="utf-8", xml_declaration=True)


VMWARE_TEMPLATE = ROOT / "scripts/vm/ciukios-vmware.vmx.in"
# The package is the qualified VMware machine of the ISO gate (this fx-isovm
# template) in its documented installed state: the packaged VMDK is the
# system disk, the IDE secondary master stays an optical drive but starts
# disconnected (no ISO ships in the ZIP; libvirt vmx.c's "auto detect" form),
# BIOS boots the hard disk, and relative file names resolve in the VMX folder.
VMX_PACKAGE = {"displayName": "CiukiOS", "bios.bootOrder": "hdd", "ide0:0.fileName": "ciukios.vmdk",
               "ide1:0.deviceType": "atapi-cdrom", "ide1:0.fileName": "auto detect",
               "ide1:0.autodetect": "TRUE", "ide1:0.startConnected": "FALSE", "serial0.fileName": "serial.log"}
VMX_LINE = re.compile(r'([.\w:]+) = "([^"\r\n]*)"')


def vmx_settings(text: str) -> dict[str, str]:
    """Ordered VMX keys of one rendered or template text; rejects duplicates."""
    keys = {}
    for line in text.splitlines():
        if not line or line.startswith("#"):
            continue
        match = VMX_LINE.fullmatch(line)
        require(match is not None and match[1] not in keys, f"malformed or duplicate VMX line: {line}")
        keys[match[1]] = match[2]
    return keys


def vmx() -> str:
    keys = vmx_settings(VMWARE_TEMPLATE.read_text(encoding="utf-8"))
    require(set(VMX_PACKAGE) - set(keys) == {"ide1:0.autodetect"}, "VMX package overrides lost their template keys")
    text = ""
    for key, value in keys.items():
        text += f'{key} = "{VMX_PACKAGE.get(key, value)}"\n'
        if key == "ide1:0.fileName":
            text += f'ide1:0.autodetect = "{VMX_PACKAGE["ide1:0.autodetect"]}"\n'
    require("@" not in text, "unresolved VMX template placeholder")
    return text


VBOX_MODIFY = ("--chipset piix3 --firmware bios --cpus 1 --memory 512 --acpi on --ioapic off --rtc-use-utc off "
               "--boot1 disk --boot2 none --boot3 none --boot4 none "
               "--graphicscontroller vmsvga --vram 32 --accelerate-3d on --keyboard ps2 --mouse ps2 "
               "--nic1 nat --nic-type1 82540EM --cable-connected1 on "
               "--audio-enabled on --audio-driver default --audio-controller ac97 --audio-codec stac9700 "
               "--audio-out on --audio-in off "
               "--uart1 0x3f8 4 --uart-type1 16550A --uart-mode1 file @SERIAL@")
# The qualified VirtualBox machine (scripts/vm/ciukios-virtualbox.sh) in its
# installed state: VBoxManage 7.1 option names, the VDI as primary master and
# an empty optical drive as secondary master, boot from disk only. VBoxManage
# makes medium paths absolute (openMedium) but not the serial file path, so
# the scripts pass an absolute serial.log in their own folder.
VBOX_CREATE = [
    'VBoxManage createvm --name CiukiOS --ostype Other --register',
    'VBoxManage modifyvm CiukiOS ' + VBOX_MODIFY,
    'VBoxManage storagectl CiukiOS --name IDE --add ide --controller PIIX4 --bootable on',
    'VBoxManage storageattach CiukiOS --storagectl IDE --port 0 --device 0 --type hdd --medium ciukios.vdi',
    'VBoxManage storageattach CiukiOS --storagectl IDE --port 1 --device 0 --type dvddrive --medium emptydrive',
]


def vbox_scripts() -> tuple[str, str]:
    shell = "\n".join(VBOX_CREATE).replace("@SERIAL@", '"$PWD/serial.log"')
    cmd = "".join(line.replace("VBoxManage", "%VBM%", 1).replace("@SERIAL@", '"%~dp0serial.log"')
                  + "\r\nif errorlevel 1 (pause & exit /b 1)\r\n" for line in VBOX_CREATE)
    # Refuse before createvm --register (as scripts/vm/ciukios-virtualbox.sh):
    # an existing CiukiOS VM, or VirtualBox older than 7.1, whose modifyvm
    # lacks --audio-enabled/--audio-driver and would leave an empty VM behind.
    shell_check = ('if VBoxManage showvminfo CiukiOS >/dev/null 2>&1; then\n'
                   '  echo "A VirtualBox VM named CiukiOS already exists: remove or rename it first." >&2; exit 1\nfi\n'
                   'version=$(VBoxManage --version)\n'
                   'case "$version" in\n'
                   '  [0-6].*|7.0.*) echo "VirtualBox 7.1 or later is needed (found $version)." >&2; exit 1;;\n'
                   'esac\n')
    cmd_check = ("%VBM% showvminfo CiukiOS >nul 2>&1\r\n"
                 "if not errorlevel 1 (echo A VirtualBox VM named CiukiOS already exists: remove or rename it first."
                 " & pause & exit /b 1)\r\n"
                 "set VBV=0\r\n"
                 "for /f \"tokens=1,2 delims=.\" %%a in ('%VBM% --version') do set /a VBV=%%a*100+%%b\r\n"
                 "if %VBV% LSS 701 (echo VirtualBox 7.1 or later is needed. & pause & exit /b 1)\r\n")
    return ("#!/bin/sh\n# Creates the CiukiOS VM in VirtualBox 7.1 or later from ciukios.vdi next to this script.\n"
            'set -e\ncd "$(dirname "$0")"\n' + shell_check + shell + "\n",
            "@echo off\r\ncd /d \"%~dp0\"\r\nif defined VBOX_MSI_INSTALL_PATH (set VBM=\"%VBOX_MSI_INSTALL_PATH%VBoxManage.exe\") "
            "else set VBM=VBoxManage\r\n" + cmd_check + cmd)


VBOX_README = """CiukiOS for VirtualBox (VDI disk)

Needs VirtualBox 7.1 or later. Fastest: run create-vm.sh (Linux, macOS) or
create-vm.cmd (Windows) in this folder. It needs VBoxManage, creates and
registers a VM named CiukiOS that uses ciukios.vdi in this folder, and
writes COM1 to serial.log here. Then start the VM.

The script selects this configuration; to create it by hand, choose type
Other/Other and set:
  System: chipset PIIX3, 512 MB, one CPU, I/O APIC off, EFI off,
          hardware clock in local time (not UTC), boot from hard disk only
  Display: VMSVGA graphics controller, 32 MB video memory, 3D acceleration on
  Storage: IDE controller PIIX4, ciukios.vdi as the primary master and an
          empty optical drive as the secondary master
  Audio: enabled, host default driver, Intel ICH AC97 with codec STAC9700,
         output on
  Network: NAT, Intel PRO/1000 MT Desktop (82540EM), cable connected
  Input: PS/2 keyboard and PS/2 mouse
  Serial: COM1 (0x3F8, IRQ 4, 16550A) to the file serial.log
If the desktop does not start, keep serial.log and try Safe mode; a VBoxVGA
run with 3D off is only a VESA fallback, not this configuration.
The ciukios-<ver>-vm-appliance.ova is an alternative import route, but
VirtualBox maps its generic hardware differently: after importing it, apply
the settings above (the release notes list the differences).
"""


def zip_bundle(output: Path, files: list[tuple[Path, str]], texts: dict[str, str] | None = None) -> None:
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=1, allowZip64=True) as archive:
        for path, name in files:
            archive.write(path, name)
        for name, text in (texts or {}).items():
            entry = zipfile.ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = (0o100755 if name.endswith(".sh") else 0o100644) << 16
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, text)
    with zipfile.ZipFile(output) as archive:
        require(archive.testzip() is None, f"ZIP integrity failed: {output.name}")


def make_ova(directory: Path, output: Path, capacity: int, version: str) -> None:
    disk = directory / "ciukios-stream.vmdk"
    descriptor = directory / "ciukios.ovf"
    descriptor.write_bytes(ovf_descriptor(disk, capacity, version))
    manifest = directory / "ciukios.mf"
    manifest.write_text("".join(f"SHA1({p.name})= {digest(p, 'sha1')}\n" for p in (descriptor, disk)), encoding="ascii")
    with tarfile.open(output, "w", format=tarfile.USTAR_FORMAT) as archive:
        for path in (descriptor, manifest, disk):
            archive.add(path, arcname=path.name, recursive=False)


DISK_README = """CiukiOS raw disk image

Extract ciukios.img. Writing it erases the entire selected destination disk.
Use Rufus in DD image mode, or balenaEtcher (select image, whole disk, flash).
On Linux, after unmounting the destination partitions:
  sudo dd if=ciukios.img of=/dev/sdX bs=4M conv=fsync status=progress
Replace /dev/sdX with the intended whole disk, never a partition or host disk.

Targets: BIOS PCs of roughly 1998-2004 with an i686 CPU with CMOV, an E820
memory map, VBE 2.0+ linear framebuffer video and PS/2 input (or USB with BIOS
legacy emulation), on IDE, legacy IDE-mode SATA or a native SATA/AHCI
controller in config/hardware-support.json. Memory: 128 MB minimum; the VM
packages use 512 MB. Pentium, Pentium MMX, AMD K6, VIA C3 before Nehemiah and
UEFI-only systems are not supported.
See docs/design/hardware-baseline.md at the release source commit for scope
and the qualification status of each hardware class. Owner approval applies to the named disk hash;
it does not establish qualification of every machine or emulator.
"""

VM_README = """CiukiOS virtual machines

Each ZIP package holds the installed Base disk and selects the devices of
the virtual machines used for the CD qualification: BIOS, one CPU, 512 MB,
IDE disk on the primary master and an optical drive on the secondary
master, PS/2 input, NAT networking, sound and a local-time clock. No emulator is bundled.

QEMU: install QEMU with the pc-i440fx-9.2 machine and pentium3 CPU model;
extract the ZIP and run ./run-qemu.sh or run-qemu.cmd. QEMU may be set to
the executable path. The launchers prefer KVM (Linux), WHPX (Windows), or
HVF (Intel macOS) and retry with TCG when acceleration cannot start.
Apple Silicon uses x86 TCG. i440FX with PIIX3 IDE, one Pentium III CPU,
512 MB, standard VGA (VESA), ICH AC97, E1000 (82540EM) user NAT and the
local RTC; COM1 uses QEMU's default backend (add -serial file:serial.log).

VirtualBox 7.1 or later: extract the VirtualBox ZIP (VDI disk) and run
create-vm.sh or create-vm.cmd, or follow its README. PIIX3, I/O APIC off,
PIIX4 IDE, VMSVGA with 32 MB and 3D, ICH AC97 with the STAC9700 codec,
Intel PRO/1000 MT Desktop (82540EM) on NAT and COM1 to serial.log.
VMware: extract the VMware ZIP and open ciukios.vmx. Virtual hardware 10
with the 440BX layout, IDE, ES1371 sound, E1000 NAT, VMware SVGA with 32 MB
and 3D, and COM1 to serial.log. The runnable VMDK is monolithicSparse; the
OVA's streamOptimized VMDK is an import transport.
OVA: generic OVF hardware (one CPU, 512 MB, PIIX4 IDE disk and CD, E1000,
sound card, display). VirtualBox imports it with VBoxVGA and 4 MB, the
Intel PRO/1000 MT Server (82545EM), AC97/STAC9700 with audio output off,
and no optical drive or serial port: set VMSVGA with 32 MB and 3D, the
PRO/1000 MT Desktop (82540EM) and audio output on, or use the VirtualBox
ZIP. The OVF cannot pin VMware's display memory, 3D, 440BX layout, serial
file or boot order; ciukios.vmx in the VMware ZIP pins them.

The VM disks are converted from the Base disk and compared with it sector
by sector. Include the hypervisor, its version and the VM settings in a
report.
"""


def notes(info: dict) -> str:
    candidate = not info.get("approved", True)
    return (f"# {info['title']}\n\nSource commit: `{info['commit']}`\n\n"
            f"{'Candidate' if candidate else 'Approved'} disk SHA-256: `{info['sha256']}`\n\n"
            f"{'Candidate' if candidate else 'Approved'} Games disk SHA-256: `{info['games_sha256']}`\n\n"
            f"Owner approval: {'pending; dry-run preview only' if candidate else info['policy']['approval_record']}\n\n"
            + ("This is a pre-release (" + info["channel"] + " channel): expect rough edges; see the known issues below.\n\n"
             if ciuki_version.identity(info["version"])["prerelease_number"] is not None else "")
            + (info["channel_notes"].rstrip() + "\n\n" if info.get("channel_notes") else "")
            + "## Try this release\n\n"
            "Three GitHub releases share this version: Base (five bundled DOS titles and Setup CD), "
            "Games (twenty calibrated DOS titles), and VM (Base only). Each group includes "
            "sources, notices, notes and its own SHA256SUMS. The -games and -vm tag suffixes "
            "label editions of the same SemVer identity.\n\n"
            "Verify SHA256SUMS before use. Extract the disk ZIP for Rufus (DD mode), "
            "balenaEtcher or dd; writing it erases the destination disk. "
            "The Setup ISO is an El Torito hard-disk-emulation CD, not a hybrid USB image; "
            "burn it to a CD or attach it as an IDE CD-ROM. Use the raw disk for USB writing.\n\n"
            + VM_README + "\nCorresponding sources and component notices accompany this release "
            "in the sources and notices ZIPs and on the Setup CD. CIUKIOS.TXZ and UNIDOS.TXZ "
            "are tar.xz archives (XZ preset 9 extreme). Extract with 7-Zip on Windows or "
            "tar -xJf CIUKIOS.TXZ on Linux/macOS; original upstream archives are unchanged.\n\n"
            "## Hardware scope\n\n" + DISK_README + "\n## Changelog\n\n" + info["changelog"] + "\n")


def edition_notes(info: dict, edition: str) -> str:
    text = {"base": "Base edition: the canonical disk and Setup CD, with the five bundled DOS titles.",
            "games": "Games edition: the twenty pinned original DOS installations with their calibrated sound settings.",
            "vm": "VM packages: QEMU, VMware, VirtualBox and OVA of the Base edition only."}[edition]
    return text + "\n\n" + notes(dict(info, **release_identities(info)[edition]))


def signature_step(info: dict, sums: Path) -> None:
    step = release_signing.sign(sums, info.get("signing_key"), info.get("dry_run", False),
                                keyring_directory=info["signing_keyring"])
    info.setdefault("signature_steps", []).append(step)


def package(info: dict, directory: Path, scratch: Path, sources: list[Path], notices: list[Path]) -> None:
    version, root = info["version"], info["root"]
    stem = "ciukios-" + version
    if "vm" in edition_artifacts(info):
        convert_disks(info["image"], scratch, root)
    groups = edition_artifacts(info)
    info["signature_steps"] = []
    for edition in groups:
        prefix = stem + "-" + edition + "-"
        if edition in ("base", "games"):
            image = info["games_image"] if edition == "games" else info["image"]
            zip_bundle(directory / (prefix + "disk.zip"), [(image, "ciukios.img")], {"README.txt": DISK_README})
            manifest = info["games_manifest"] if edition == "games" else info["disk_manifest"]
            shutil.copyfile(manifest, directory / (prefix + "build-manifest.json"))
            require(json.loads(manifest.read_text()) == info["games_disk" if edition == "games" else "disk"],
                    "input manifest changed during packaging")
        if edition == "base":
            shutil.copyfile(info["iso"], directory / (prefix + "setup.iso"))
            shutil.copyfile(info["cd_manifest"], directory / (prefix + "cd-manifest.json"))
            require(json.loads(info["cd_manifest"].read_text()) == info["cd"], "CD manifest changed during packaging")
        if edition == "vm":
            shell, cmd = qemu_launchers()
            zip_bundle(directory / (prefix + "qemu.zip"), [(scratch / "ciukios.qcow2", "ciukios.qcow2")],
                       {"run-qemu.sh": shell, "run-qemu.cmd": cmd, "README.txt": VM_README})
            make_ova(scratch, directory / (prefix + "appliance.ova"), info["image"].stat().st_size, version)
            zip_bundle(directory / (prefix + "vmware.zip"), [(scratch / "ciukios.vmdk", "ciukios.vmdk")],
                       {"ciukios.vmx": vmx(), "README.txt": VM_README})
            shell_vbox, cmd_vbox = vbox_scripts()
            zip_bundle(directory / (prefix + "virtualbox.zip"), [(scratch / "ciukios.vdi", "ciukios.vdi")],
                       {"create-vm.sh": shell_vbox, "create-vm.cmd": cmd_vbox, "README.txt": VBOX_README})
        zip_bundle(directory / (prefix + "sources.zip"), [(p, "SOURCES/" + p.name) for p in sources])
        documents = [(p, "LICENSES/" + p.name) for p in notices]
        if edition == "games":
            documents += [(p, "LICENSES/" + p.relative_to(scratch / "games-notices").as_posix())
                          for p in info["games_notices"]]
        require(len({name for _, name in documents}) == len(documents), "duplicate notice archive path")
        zip_bundle(directory / (prefix + "notices.zip"), documents)
        (directory / (prefix + "NOTES.md")).write_text(edition_notes(info, edition), encoding="utf-8")
        # fx-relbeta: the tester README of the built commit, byte for byte.
        (directory / (prefix + "TESTERS.md")).write_bytes(info["tester_readme"])
        sums = "".join(f"{digest(directory / name)}  {name}\n" for name in groups[edition]
                       if not name.endswith("-SHA256SUMS"))
        (directory / (prefix + "SHA256SUMS")).write_text(sums, encoding="ascii")
        signature_step(info, directory / (prefix + "SHA256SUMS"))
    (directory / "RELEASE-NOTES.md").write_text(notes(info), encoding="utf-8")
    require(digest(info["image"]) == info["sha256"] and digest(info["iso"]) == info["cd"]["iso"]["sha256"]
            and ("games" not in groups or digest(info["games_image"]) == info["games_sha256"]), "release input changed during packaging")
    for text in (DISK_README, VM_README, *(p.read_text(encoding="utf-8") for p in directory.glob("*.md"))):
        found = PUBLIC_FORBIDDEN.search(text)
        require(not found, f"public text names a specific PC model: {found and found[0]}")
        require(not REPORT_PLACEHOLDER.search(text), "public text contains an unresolved report destination placeholder")
    sums = "".join(f"{digest(p)}  {p.name}\n" for p in sorted(directory.iterdir()))
    (directory / "SHA256SUMS").write_text(sums, encoding="ascii")
    signature_step(info, directory / "SHA256SUMS")
    for edition, names in groups.items():
        control = directory / edition; control.mkdir()
        text = edition_notes(info, edition)
        (control / "RELEASE-NOTES.md").write_text(text, encoding="utf-8")
        sums = "".join(f"{digest(directory / name)}  {name}\n" for name in names)
        if not info.get("dry_run"):
            name = stem + "-" + edition + "-SHA256SUMS.asc"
            sums += f"{digest(directory / name)}  {name}\n"
        sums += f"{digest(control / 'RELEASE-NOTES.md')}  RELEASE-NOTES.md\n"
        (control / "SHA256SUMS").write_text(sums, encoding="ascii")
        signature_step(info, control / "SHA256SUMS")


def release_identities(info: dict) -> dict[str, dict[str, str]]:
    title = release_title(info["version"])
    return {edition: {"tag": "v" + info["version"] + suffix, "title": title + label}
            for edition, suffix, label in (("base", "", ""),
                ("games", "-games", " – Games edition"), ("vm", "-vm", " – Virtual machines"))}


def prepared_releases(info: dict, directory: Path) -> None:
    """All three complete, bound packages are required before the first upload."""
    for edition, names in edition_artifacts(info).items():
        control = directory / edition
        for name in (*names, "RELEASE-NOTES.md", "SHA256SUMS"):
            path = directory / name if name in names else control / name
            require(path.is_file() and not path.is_symlink(), f"{edition} release not prepared: {name}")
        prefix_sums = directory / ("ciukios-" + info["version"] + "-" + edition + "-SHA256SUMS")
        prefix_expected = "".join(f"{digest(directory / name)}  {name}\n"
                                  for name in names if not name.endswith("-SHA256SUMS"))
        require(prefix_sums.read_text() == prefix_expected, f"{edition} artifact checksum mismatch")
        expected = "".join(f"{digest(directory / name)}  {name}\n" for name in names)
        if not info.get("dry_run"):
            name = "ciukios-" + info["version"] + "-" + edition + "-SHA256SUMS.asc"
            require((directory / name).is_file() and not (directory / name).is_symlink(), "unsigned release checksums")
            expected += f"{digest(directory / name)}  {name}\n"
            release_signing.verify(directory / name.removesuffix(".asc"), info.get("signing_key"),
                                   keyring_directory=info["signing_keyring"])
            release_signing.verify(control / "SHA256SUMS", info.get("signing_key"),
                                   keyring_directory=info["signing_keyring"])
        expected += f"{digest(control / 'RELEASE-NOTES.md')}  RELEASE-NOTES.md\n"
        require((control / "SHA256SUMS").read_text() == expected, f"{edition} release checksum mismatch")
    if not info.get("dry_run"):
        release_signing.verify(directory / "SHA256SUMS", info.get("signing_key"),
                               keyring_directory=info["signing_keyring"])
    global_names = sorted(n for n in artifacts(info) if n not in ("SHA256SUMS", "SHA256SUMS.asc")
                          and (not info.get("dry_run") or not n.endswith(".asc")))
    global_expected = "".join(f"{digest(directory / name)}  {name}\n" for name in global_names)
    require((directory / "SHA256SUMS").read_text() == global_expected, "global release checksum mismatch")
    stem = "ciukios-" + info["version"]
    require(len({digest(directory / f"{stem}-{e}-sources.zip") for e in edition_artifacts(info)}) == 1,
            "edition corresponding sources differ")


def publication_command(info: dict, directory: Path, edition: str = "base") -> list[str]:
    identity = release_identities(info)[edition]
    return ["gh", "release", "create", identity["tag"],
            *(str(directory / name) for name in edition_artifacts(info)[edition]),
            str(directory / ("ciukios-" + info["version"] + "-" + edition + "-SHA256SUMS.asc")),
            str(directory / edition / "SHA256SUMS.asc"),
            str(directory / edition / "SHA256SUMS"), str(directory / edition / "RELEASE-NOTES.md"),
            "--target", info["commit"], "--title", identity["title"],
            "--notes-file", str(directory / edition / "RELEASE-NOTES.md"), "-R", REPO,
            *(["--prerelease"] if ciuki_version.identity(info["version"])["prerelease_number"] is not None else [])]


def release_title(version: str) -> str:
    return ciuki_version.identity(version)["human_name"]


@contextmanager
def release_lock(root: Path):
    directory = root / "build/codex"
    directory.mkdir(parents=True, exist_ok=True)
    with (directory / "stable-release.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise Refusal("another stable release is running") from error
        yield


def check_release_gates(info: dict, dry_run: bool) -> dict:
    """Use the inventory and suite definitions of the packaged source commit.

    Evidence is local lead input, never a bypass of the existing payload,
    licence, source, owner-approval or publication-policy checks.
    """
    hashes = release_gates.identity(info["sha256"], info["cd"]["iso"]["sha256"], info["commit"])
    try:
        reader = lambda path: git_json(info["root"], info["commit"], path)
        result = release_gates.report(info["root"], reader(release_gates.INVENTORY), hashes, reader)
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        result = {"schema_version": 1, "hashes": hashes, "gates": [],
                  "errors": ["release gate inventory/evidence unavailable: " + str(error)], "ready": False}
    print(release_gates.format_report(result))
    if not dry_run:
        blocked = [r["id"] + ": " + r["result"] + " (" + r["reason"] + ")"
                   for r in result["gates"] if r["required"] and r["result"] != "PASS"]
        require(result["ready"], "release gates blocked: " + "; ".join([*blocked, *result["errors"]]))
    return result


def release(root: Path, version: str, approved_sha: str | None, dry_run: bool,
            approved_games_sha: str | None = None, manifest_out: Path | None = None,
            conversions: bool = False, editions: tuple[str, ...] | None = None) -> Path:
    require(approved_sha is not None or dry_run,
            "publication needs the owner's approval: pass --approved-image-sha256 and --approved-games-image-sha256")
    require(manifest_out is None or dry_run, "--manifest-out belongs to the dry run")
    require(editions is None or dry_run, "--edition is a dry-run preview only; publication requires all three editions")
    with release_lock(root):
        info = inputs(root, version, approved_sha, approved_games_sha, editions)
        info["dry_run"] = dry_run
        require(dry_run or info.get("signing_key"), "unsigned publication refused: configure the owner's OpenPGP signing key")
        info["release_gates"] = check_release_gates(info, dry_run)
        info["source_rebuild"] = release_rebuild_check.evidence(
            root / "build/codex/release-rebuild.json", info["sha256"], info["cd"]["iso"]["sha256"])
        waiver = (info.get("policy") or {}).get("source_rebuild_waiver")
        if (not dry_run and not info["source_rebuild"]["passed"] and info["approved"] and isinstance(waiver, dict)
                and waiver.get("approved_image_sha256") == info["sha256"]
                and waiver.get("iso_sha256") == info["cd"]["iso"]["sha256"]
                and isinstance(waiver.get("approval_record"), str) and waiver["approval_record"].strip()):
            # Owner decision 2026-12-25 (1.0.0-beta.1): publication proceeds while the
            # corresponding-source rebuild is completed after it. Bound to these exact
            # media; the waiver and the failed evidence enter the release manifest.
            info["source_rebuild"] = {**info["source_rebuild"], "waived": True,
                                      "waiver_record": waiver["approval_record"]}
        require(dry_run or info["source_rebuild"]["passed"] or info["source_rebuild"].get("waived"),
                "corresponding-source rebuild blocked: " + info["source_rebuild"].get("reason", "failed"))
        tag = "v" + version
        existing = release_tags(root, version, not dry_run)
        require(all(r["tag"] not in existing for r in release_identities(info).values()),
                "release tag already exists locally or remotely")
        info.update(tag=tag, title=release_title(version))
        for public in (DISK_README, VM_README, *(edition_notes(info, e) for e in edition_artifacts(info) if info["approved"])):
            found = PUBLIC_FORBIDDEN.search(public)
            require(not found, f"public text names a specific PC model: {found and found[0]}")
            require(not REPORT_PLACEHOLDER.search(public), "public text contains an unresolved report destination placeholder")
        releases = root / "build/releases"
        destination = releases / info["tag"]
        require(not destination.exists(), "release destination already exists; inspect it before retrying")
        old = list(releases.iterdir()) if releases.exists() else []
        require(all(p.is_dir() and not p.is_symlink() and RELEASE_TAG.fullmatch(p.name) for p in old),
                "build/releases contains unrelated outputs; relocate them before release")
        scratch_parent = root / "build/codex"
        with tempfile.TemporaryDirectory(dir=scratch_parent, prefix="stable-audit-") as temporary:
            scratch = Path(temporary)
            _, sources, notices = audit_inputs(info, scratch)
            staging = scratch / "release"
            # Findings still produce an audit manifest before refusing. A clean
            # dry run now exercises the real packager, using temporary outputs.
            if not info["findings"]:
                staging.mkdir()
                package(info, staging, scratch, sources, notices)
                prepared_releases(info, staging)
            manifest = artifact_manifest(info, sources, notices, scratch if staging.exists() else None)
            if staging.exists():
                for row in manifest["artifacts"]:
                    path = staging / row["artifact"]
                    if path.is_file():
                        row.update(sha256=digest(path), size=path.stat().st_size)
                manifest["prepared_files"] = [file_row(p.relative_to(staging).as_posix(), p)
                                               for p in sorted(staging.rglob("*")) if p.is_file()]
            manifest["selected_editions"] = list(edition_artifacts(info))
            manifest["required_publication_editions"] = ["base", "games", "vm"]
            print(json.dumps({"tag": info["tag"], "title": info["title"], "source_commit": info["commit"],
                              "mode": manifest["mode"],
                              "approved_image_sha256": info["sha256"] if info["approved"] else None,
                              "approved_games_image_sha256": info["games_sha256"] if info["approved"] else None,
                              "candidate_image_sha256": info["sha256"], "candidate_games_image_sha256": info["games_sha256"],
                              "editions": edition_artifacts(info), "artifacts": artifacts(info),
                              "releases": release_identities(info),
                              "sources": [p.name for p in sources], "notices": [p.name for p in notices],
                              "remove_previous": [p.name for p in old], "findings": info["findings"]}, indent=2))
            if manifest_out is not None:
                target = Path(manifest_out).resolve()
                require(not target.is_relative_to((root / "build/releases").resolve()),
                        "the dry-run manifest never goes to build/releases")
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
                print(f"[stable-release] artifact manifest: {target}")
            else:
                print(json.dumps({"artifact_manifest": manifest}, indent=2))
            for args in conversion_commands(info["image"], scratch):
                print(shlex.join(args))
            if not info["approved"]:
                print("# publication commands: refused until the owner approves both disk hashes")
            for edition in edition_artifacts(info):
                print(shlex.join(publication_command(info, destination, edition)))
            if info["findings"]:
                print("[stable-release] findings:", *info["findings"], sep="\n  ")
                shown = "; ".join(info["findings"][:5]) + ("; ..." if len(info["findings"]) > 5 else "")
                raise Refusal(f"{len(info['findings'])} release finding(s): {shown}")
            if dry_run:
                print("[stable-release] dry run: audits, temporary packages and checksums passed; signatures planned; no network or retained release output"
                      + ("" if info["approved"] else " (candidate: owner approval still required)"))
                return destination
            releases.mkdir(parents=True, exist_ok=True)
            staging.rename(destination)
        # Preparation succeeded; retain just this release, even if upload fails.
        for previous in old:
            shutil.rmtree(previous)
        prepared_releases(info, destination)
        for edition, identity in release_identities(info).items():
            command(*publication_command(info, destination, edition), root=root)
            print(f"[stable-release] published {identity['tag']}: {destination}")
        return destination


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True)
    parser.add_argument("--approved-image-sha256",
                        help="owner-approved Base disk SHA-256; omit for a candidate dry run")
    parser.add_argument("--approved-games-image-sha256",
                        help="owner-approved Games disk SHA-256; omit for a candidate dry run")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--manifest-out", type=Path,
                        help="dry run: write the artifact manifest JSON here (default: printed)")
    parser.add_argument("--with-conversions", action="store_true",
                        help="compatibility option: complete dry runs always convert and verify VM disks")
    parser.add_argument("--edition", action="append", choices=("base", "games", "vm"),
                        help="dry-run preview of selected editions; default and publication require all three")
    args = parser.parse_args()
    if (args.approved_image_sha256 is None) != (args.approved_games_image_sha256 is None):
        parser.error("pass both approved hashes, or neither for a candidate dry run")
    try:
        release(ROOT, args.version, args.approved_image_sha256, args.dry_run, args.approved_games_image_sha256,
                args.manifest_out, args.with_conversions, tuple(args.edition) if args.edition else None)
    except (Refusal, OSError, KeyError, TypeError, ValueError, subprocess.CalledProcessError,
            zipfile.BadZipFile, tarfile.TarError) as error:
        raise SystemExit(f"[stable-release] refused: {error}") from error


if __name__ == "__main__":
    main()
