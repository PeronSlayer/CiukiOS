"""Independent stdlib WAV corpus and export oracle for the production Recorder."""
# SPDX-License-Identifier: MIT
import io
import struct
import wave
import shutil
import subprocess
import sys
from pathlib import Path

# The repository root is not on sys.path when a test script runs directly
# (python3 tests/host/desktop/test_accessories.py); the ADPCM oracle lives
# in the tests.host.win32.codecs package.
_ROOT = str(Path(__file__).resolve().parents[3])
if _ROOT not in sys.path:
    sys.path.insert(0, _ROOT)

RATES = (8000, 11025, 22050, 44100, 48000)


def sample(frame, channel, bits):
    if bits == 8:
        return ((frame * 17 + channel * 71) % 256 - 128) * 256
    return (frame * 997 + channel * 12345) % 65536 - 32768


def samples(rate, channels, bits, frames):
    del rate
    return b"".join(struct.pack("<h", sample(i, ch, bits)) if bits == 16 else
                    bytes([sample(i, ch, bits) // 256 + 128])
                    for i in range(frames) for ch in range(channels))


def chunk(tag, data):
    return tag + struct.pack("<I", len(data)) + data + (b"\x7f" if len(data) % 2 else b"")


def riff(*chunks):
    body = b"WAVE" + b"".join(chunks)
    return b"RIFF" + struct.pack("<I", len(body)) + body


def fmt(rate, channels, bits):
    align = channels * bits // 8
    return struct.pack("<HHIIHH", 1, channels, rate, rate * align, align, bits)


def generate(folder):
    folder.mkdir()
    for rate in RATES:
        for channels in (1, 2):
            for bits in (8, 16):
                # Python's wave writer is independent of the Recorder helper.
                buf = io.BytesIO()
                data = samples(rate, channels, bits, rate + 3)
                with wave.open(buf, "wb") as w:
                    w.setparams((channels, bits // 8, rate, 0, "NONE", "not compressed"))
                    w.writeframes(data)
                encoded = bytearray(buf.getvalue())
                # wave does not write the required terminal odd-data padding.
                if len(data) % 2:
                    encoded += b"\0"
                    struct.pack_into("<I", encoded, 4, len(encoded) - 8)
                (folder / f"pcm-{rate}-{channels}-{bits}.wav").write_bytes(encoded)

    f = fmt(11025, 1, 8)
    data = samples(11025, 1, 8, 11029)
    (folder / "chunks.wav").write_bytes(riff(chunk(b"JUNK", b"abc"), chunk(b"data", data),
        chunk(b"LIST", b"INFOxyz"), chunk(b"fmt ", f + b"\0\0"), chunk(b"tail", b"x")))
    (folder / "custom.wav").write_bytes(riff(chunk(b"fmt ", fmt(12345, 1, 16)),
        chunk(b"data", samples(12345, 1, 16, 12348))))
    (folder / "empty.wav").write_bytes(riff(chunk(b"fmt ", f), chunk(b"data", b"")))
    for name, frames in (("limit.wav", 60 * 8000), ("oversize.wav", 60 * 8000 + 1)):
        (folder / name).write_bytes(riff(chunk(b"fmt ", fmt(8000, 1, 8)), chunk(b"data", b"\x80" * frames)))

    base = riff(chunk(b"fmt ", f), chunk(b"data", b"\x00\x80\xff"))
    bad = {}
    for name, offset, code, value in (("align", 32, "H", 2), ("average", 28, "I", 123),
            ("tag", 20, "H", 3), ("channels", 22, "H", 3), ("bits", 34, "H", 24),
            ("rate-zero", 24, "I", 0), ("rate-low", 24, "I", 7999),
            ("rate-high", 24, "I", 48001), ("rate-overflow", 24, "I", 0xffffffff),
            ("riff-small", 4, "I", 3), ("riff-large", 4, "I", len(base) + 1),
            ("chunk-large", 40, "I", 0xffffffff)):
        b = bytearray(base)
        struct.pack_into("<" + code, b, offset, value)
        bad[name] = b
    bad.update({
        "truncated": base[:-2],
        "missing-pad": riff(chunk(b"fmt ", f), b"data\x03\0\0\0abc"),
        "riff-tail": riff(chunk(b"fmt ", f), chunk(b"data", b"abc"), b"junk"),
        "partial-frame": riff(chunk(b"fmt ", fmt(48000, 2, 16)), chunk(b"data", b"abcde")),
        "fmt-short": riff(chunk(b"fmt ", f[:-1]), chunk(b"data", b"abc")),
        "no-fmt": riff(chunk(b"data", b"abc")),
        "no-data": riff(chunk(b"fmt ", f)),
        "duplicate-fmt": riff(chunk(b"fmt ", f), chunk(b"data", b"abc"), chunk(b"fmt ", f)),
        "duplicate-data": riff(chunk(b"fmt ", f), chunk(b"data", b"abc"), chunk(b"data", b"abc")),
    })
    for name, encoded in bad.items():
        (folder / f"bad-{name}.wav").write_bytes(encoded)
    # Authored scalar ADPCM oracle, independent of the C decoder/converter.
    from tests.host.win32.codecs import fixtures as adpcm
    for tag in (2, 17):
        for channels in (1, 2):
            for rate in (8000, 44100, 48000):
                for tail in (0, 3):
                    f, block, decoded = adpcm.audio(tag, channels, rate, 256 * channels)
                    last = block[:-tail] if tail else block
                    raw = decoded + adpcm.reference(tag, channels, last)
                    count = len(raw) // (channels * 2) - 3
                    raw = struct.unpack('<' + 'h' * (len(raw) // 2), raw)
                    expected = []
                    for i in range((count * 48000 + rate - 1) // rate):
                        index = i * rate // 48000
                        expected.extend(raw[index * channels + (ch if channels == 2 else 0)] for ch in (0, 1))
                    name = f'adpcm-{tag}-{channels}-{rate}-{tail}'
                    (folder / (name + '.wav')).write_bytes(riff(chunk(b'data', block + last),
                        chunk(b'fact', struct.pack('<I', count)), chunk(b'fmt ', f)))
                    (folder / (name + '.oracle')).write_bytes(struct.pack('<II', count, len(expected) // 2) +
                        struct.pack('<' + 'h' * len(expected), *expected))
    f, block, decoded = adpcm.audio(17, 1, 8000, 256)
    count = len(decoded) // 2
    def compressed(header=f, payload=block, fact=count):
        return riff(chunk(b'fmt ', header), chunk(b'data', payload), chunk(b'fact', struct.pack('<I', fact)))
    bad_compressed = {
        'no-fact': riff(chunk(b'fmt ', f), chunk(b'data', block)),
        'fact-short': riff(chunk(b'fmt ', f), chunk(b'data', block), chunk(b'fact', b'xx')),
        'fact-long': compressed(fact=count+1),
        'fact-drops-block': compressed(payload=block*2, fact=count),
        'duplicate-fact': compressed() + chunk(b'fact', struct.pack('<I', count)),
        'extension-short': compressed(header=f[:-1]),
        'extension-size': compressed(header=f[:16]+b'\xff\xff'+f[18:]),
        'samples': compressed(header=f[:18]+b'\0\0'),
        'index': compressed(payload=block[:2]+b'\x59'+block[3:]),
        'reserved': compressed(payload=block[:3]+b'\x01'+block[4:]),
        'header': compressed(payload=block[:3],fact=1),
    }
    # Keep the duplicate fact inside the parent RIFF.
    value = bytearray(bad_compressed['duplicate-fact'])
    struct.pack_into('<I', value, 4, len(value)-8)
    bad_compressed['duplicate-fact'] = value
    for name, encoded in bad_compressed.items():
        (folder / f'bad-adpcm-{name}.wav').write_bytes(encoded)
    blocks = 60 * 8000 // count + 1
    (folder / 'oversize-adpcm.wav').write_bytes(compressed(payload=block*blocks, fact=count*blocks))

    # fx-bc-ax9: CCITT G.711 imports. Other writers often omit fact; a
    # partial stereo frame is as invalid as for PCM.
    from tests.host.win32.codecs import fixtures as codec
    codes = bytes((i * 37 + 11) & 255 for i in range(2 * 3001))
    for tag in (6, 7):
        header = struct.pack("<HHIIHHH", tag, 2, 11025, 22050, 2, 8, 0)
        (folder / f"g711-{tag}.wav").write_bytes(riff(chunk(b"fmt ", header), chunk(b"data", codes)))
        decoded = struct.pack(f"<{len(codes)}h", *(codec.g711_decode(tag, c) for c in codes))
        (folder / f"g711-{tag}.oracle").write_bytes(decoded)
    (folder / "g711-odd.wav").write_bytes(riff(chunk(b"fmt ", struct.pack("<HHIIHHH", 6, 2, 11025, 22050, 2, 8, 0)),
                                               chunk(b"data", codes[:-1])))


def _decode(path):
    # Independent RIFF-size/padding check, followed by the stdlib decoder.
    encoded = path.read_bytes()
    assert struct.unpack_from("<I", encoded, 4)[0] == len(encoded) - 8
    count = struct.unpack_from("<I", encoded, 40)[0]
    assert len(encoded) == 44 + count + count % 2
    with wave.open(str(path), "rb") as w:
        params = w.getparams()
        data = w.readframes(params.nframes)
    if params.sampwidth == 1:
        decoded = [(x - 128) * 256 for x in data]
    else:
        decoded = list(struct.unpack("<" + "h" * (len(data) // 2), data))
    return params, decoded


def verify_exports(folder):
    for rate in RATES:
        for channels in (1, 2):
            for bits in (8, 16):
                name = f"{rate}-{channels}-{bits}.wav"
                p, decoded = _decode(folder / ("out-" + name))
                assert (p.framerate, p.nchannels, p.sampwidth, p.nframes) == (rate, channels, bits // 8, rate + 3)
                # Existing repeat/drop service applied in both directions.
                expected = [sample((i * 48000 // rate) * rate // 48000, ch, bits)
                            for i in range(p.nframes) for ch in range(channels)]
                assert decoded == expected, name

                p, decoded = _decode(folder / ("convert-" + name))
                frames = (48000 + 3) * rate // 48000
                assert (p.framerate, p.nchannels, p.sampwidth, p.nframes) == (rate, channels, bits // 8, frames)
                expected = []
                for i in range(frames):
                    index = i * 48000 // rate
                    pair = [sample(index, ch, 16) for ch in (0, 1)]
                    if channels == 1:
                        v = sum(pair)
                        pair = [v // 2 if v >= 0 else -((-v) // 2)]
                    for v in pair:
                        expected.append((v // 256) * 256 if bits == 8 else v)
                assert decoded == expected, "convert-" + name
    p, decoded = _decode(folder / "out-chunks.wav")
    assert (p.framerate, p.nchannels, p.sampwidth, p.nframes) == (11025, 1, 1, 11029)
    assert decoded == [sample((i * 48000 // 11025) * 11025 // 48000, 0, 8) for i in range(11029)]
    from tests.host.win32.codecs import fixtures as adpcm
    for channels in (1,2):
        for rate in (8000,44100,48000):
            name = f'compress-{rate}-{channels}'
            encoded = (folder / (name + '.wav')).read_bytes()
            count = 48003 * rate // 48000
            alignment = 256 * channels
            assert encoded[:4] == b'RIFF' and struct.unpack_from('<I', encoded, 4)[0] == len(encoded)-8
            assert encoded[40:48] == b'fact\4\0\0\0' and struct.unpack_from('<I', encoded, 48)[0] == count
            assert encoded[52:56] == b'data' and struct.unpack_from('<I', encoded, 56)[0] == len(encoded)-60
            source = []
            for i in range(count):
                pair = [sample(i*48000//rate, ch, 16) for ch in (0,1)]
                if channels == 1:
                    v = sum(pair)
                    pair = [v//2 if v >= 0 else -((-v)//2)]
                source.extend(pair)
            assert encoded[60:] == adpcm.encode_ima(channels, alignment, source)
            decoded = b''.join(adpcm.reference(17,channels,encoded[i:i+alignment]) for i in range(60,len(encoded),alignment))
            if shutil.which('ffmpeg'):
                # An independent demuxer/decoder validates the actual WAVE
                # header, channel grouping and compressed samples as well.
                external = subprocess.run(['ffmpeg','-v','error','-i',str(folder / (name+'.wav')),
                    '-f','s16le','-acodec','pcm_s16le','-'],capture_output=True,check=True).stdout
                assert external[:count*channels*2] == decoded[:count*channels*2]
                assert len(external) >= count*channels*2
            decoded = struct.unpack('<'+'h'*(len(decoded)//2),decoded)
            frames = (count*48000+rate-1)//rate
            expected = [decoded[(i*rate//48000)*channels+(ch if channels==2 else 0)] for i in range(frames) for ch in (0,1)]
            actual = (folder / (name + '.decoded')).read_bytes()
            assert actual == struct.pack('<'+'h'*len(expected),*expected)
    assert len((folder / 'compress-empty.wav').read_bytes()) == 60

    # fx-bc-ax9: G.711 Save As, byte-exact against the independent encoder
    # applied to the existing repeat/drop and stereo-to-mono conversion.
    from tests.host.win32.codecs import fixtures as codec
    for tag, rate, channels in ((6, 8000, 1), (7, 22050, 2)):
        raw = (folder / f"round2-{tag}-{rate}.wav").read_bytes()
        count = 48003 * rate // 48000
        assert raw[20:38] == struct.pack("<HHIIHHH", tag, channels, rate, rate * channels, channels, 8, 0)
        assert raw[38:50] == b"fact\4\0\0\0" + struct.pack("<I", count)
        assert raw[50:54] == b"data" and struct.unpack_from("<I", raw, 54)[0] == count * channels
        source = []
        for i in range(count):
            pair = [sample(i * 48000 // rate, ch, 16) for ch in (0, 1)]
            if channels == 1:
                v = sum(pair)
                pair = [v // 2 if v >= 0 else -((-v) // 2)]
            source.extend(pair)
        assert raw[58:58 + count * channels] == bytes(codec.g711_encode(tag, v) for v in source), tag

    # Round 2 compressed formats go through the actual RIFF demuxer in FFmpeg.
    for file in folder.glob('round2-*.wav'):
        raw=file.read_bytes();assert struct.unpack_from('<I',raw,4)[0]==len(raw)-8
        if shutil.which('ffmpeg'):
            external=subprocess.run(['ffmpeg','-v','error','-i',str(file),'-f','s16le','-acodec','pcm_s16le','-'],capture_output=True,check=True).stdout
            assert external, file.name
