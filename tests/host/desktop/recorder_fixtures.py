"""Independent stdlib WAV corpus and export oracle for the production Recorder."""
# SPDX-License-Identifier: MIT
import io
import struct
import wave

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
