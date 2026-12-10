"""net7 (NW-9): Mail and News model (MIME, store, POP3/SMTP/NNTP, WAB, LDAP)
and window, ASan/UBSan with leak detection on. Frames are pinned after review.
CIUKI_FONT_REVIEW=<dir> keeps PNG copies (frame_review.py)."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
_spec = importlib.util.spec_from_file_location("games_harness", ROOT / "tests/host/desktop/test_games.py")
GAMES = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(GAMES)
MAIL = ["apps/mail/mime.c", "apps/mail/charset.c", "apps/mail/store.c", "apps/mail/conn.c", "apps/mail/secure.c", "apps/mail/session.c", "apps/mail/imap.c",
        "apps/mail/wab.c", "apps/mail/wab_format.c", "apps/mail/groups.c", "apps/mail/ldap.c", "apps/files/people.c", "sdk/netsurf/port/tls.c",
        "apps/mail/mail_html.c", "apps/desktop/protocol.c"]   # fx-mail round 2: the hosted NetSurf view of HTML messages


def tls_inputs():
    """NW-9 TLS: the browser's BearSSL port needs the pinned BearSSL and the
    CA anchors header. Both are produced here by the browser build's own
    functions (sdk/netsurf/build.py bearssl() and anchors()), once per
    BearSSL/bundle/generator content, in this tree's build/host."""
    spec = importlib.util.spec_from_file_location("mail_netsurf_recipe", ROOT / "sdk/netsurf/build.py")
    ns = importlib.util.module_from_spec(spec); spec.loader.exec_module(ns)
    key = hashlib.sha256()
    for path in sorted((ROOT / "third_party/bearssl").rglob("*")):
        if path.is_file():
            key.update(str(path.relative_to(ROOT)).encode()); key.update(path.read_bytes())
    for path in (ROOT / "third_party/cacert/CACERT.PEM", ROOT / "sdk/netsurf/anchors.c"):
        key.update(path.read_bytes())
    folder = ROOT / "build/host/mail-tls" / key.hexdigest()[:16]
    library, anchors = folder / "prefix/lib/libbearssl.a", folder / "include/anchors.h"
    if not (library.exists() and anchors.exists()):
        env = ns.environment(); (folder / "temp").mkdir(parents=True, exist_ok=True); env["TMPDIR"] = str(folder / "temp")
        ns.bearssl(folder / "bearssl", folder / "prefix", ns.shutil.which("clang"), env, ns.flags(folder))
        (folder / "include").mkdir(exist_ok=True)
        ns.anchors(folder, folder / "prefix", anchors.with_suffix(".tmp"), env)
        anchors.with_suffix(".tmp").rename(anchors)
    pu = GAMES.load("mail_parserutils", ROOT / "apps/mail/parserutils.py")
    pu_flags, pu_libs = pu.prepare(ROOT / "build/host/mail-parserutils", "clang", ["-O1", "-g", "-fsanitize=address,undefined"])   # fx-mail charsets
    return ["-DCIUKI_HOST", "-I", str(ROOT), "-I", str(folder / "include"), "-I", str(ROOT / "third_party/bearssl/inc"), *pu_flags], [str(library), *pu_libs]
def charset_codes():
    """fx-mail round 2: every code of each table charset, as (label, Python codec, [code bytes], prefix, suffix)."""
    pairs = lambda lo, hi: [bytes([a, b]) for a in range(lo, hi + 1) for b in range(lo, hi + 1)]
    sjis = [bytes([b]) for b in range(0xa1, 0xe0)] + [bytes([a, b]) for a in [*range(0x81, 0xa0), *range(0xe0, 0xfd)] for b in [*range(0x40, 0x7f), *range(0x80, 0xfd)]]
    big5 = [bytes([a, b]) for a in range(0xa1, 0xff) for b in [*range(0x40, 0x7f), *range(0xa1, 0xff)]]
    return [("koi8-r", "koi8_r", [bytes([b]) for b in range(0x80, 0x100)], b"", b""),
            ("koi8-u", "koi8_u", [bytes([b]) for b in range(0x80, 0x100)], b"", b""),
            ("euc-jp", "euc_jp", pairs(0xa1, 0xfe) + [b"\x8e" + bytes([b]) for b in range(0xa1, 0xe0)] + [b"\x8f" + c for c in pairs(0xa1, 0xfe)], b"", b""),
            ("shift_jis", "cp932", sjis, b"", b""), ("windows-31j", "cp932", sjis, b"", b""),
            ("iso-2022-jp", "iso2022_jp", pairs(0x21, 0x7e), b"\x1b$B", b"\x1b(B"),
            ("gb2312", "gb2312", pairs(0xa1, 0xfe), b"", b""), ("hz-gb-2312", "hz", pairs(0x21, 0x77), b"~{", b"~}"),
            ("euc-kr", "euc_kr", pairs(0xa1, 0xfe), b"", b""), ("iso-2022-kr", "iso2022_kr", pairs(0x21, 0x7e), b"\x1b$)C\x0e", b"\x0f"),
            ("big5", "big5", big5, b"", b"")]


def charset_differences(folder):
    """Codes where Mail's decoding differs from Python's codecs: {label: {"code hex": (ours, python)}}."""
    found = {}
    for label, codec, codes, prefix, suffix in charset_codes():
        ours = (folder / (label + ".out")).read_bytes().decode("utf-8")
        assert len(ours) == len(codes), (label, len(ours), len(codes))
        for code, mine in zip(codes, ours):
            try:
                theirs = (prefix + code + suffix).decode(codec)
            except UnicodeDecodeError:
                theirs = "\ufffd"
            if len(theirs) != 1: theirs = "\ufffd"
            if mine != theirs: found.setdefault(label, {})[code.hex()] = (f"{ord(mine):04x}", f"{ord(theirs):04x}")
    return found


# Reviewed differences between the RISC OS !Unicode tables (NetSurf's Iconv data) and Python's codecs.
# Each entry: (code, Mail, Python). U+FFFD: unassigned in that implementation.
CHARSET_DIFFERENCES = {
    # JIS X 0212 0x2237: FULLWIDTH TILDE in the !Unicode table, TILDE in Python's EUC-JP.
    "euc-jp": {"8fa2b7": ("ff5e", "007e")},
    # CP932 differs from JIS X 0208 in six symbols (Microsoft's cp932 table vs the JIS mapping used by !Unicode).
    "shift_jis": {"8160": ("301c", "ff5e"), "8161": ("2016", "2225"), "817c": ("2212", "ff0d"), "8191": ("00a2", "ffe0"), "8192": ("00a3", "ffe1"), "81ca": ("00ac", "ffe2")},
    # GB 2312 row 8 (pinyin letters 0x283B-0x2840): assigned in !Unicode, not in Python's gb2312.
    "gb2312": {f"a8{c:02x}": (u, "fffd") for c, u in zip(range(0xbb, 0xc1), ("0251", "1e3f", "0144", "0148", "01f9", "0261"))},
    "hz-gb-2312": {f"28{c:02x}": (u, "fffd") for c, u in zip(range(0x3b, 0x41), ("0251", "1e3f", "0144", "0148", "01f9", "0261"))},
    # KS X 1001 0x2268 (KOREAN STANDARD SYMBOL) and 0x2454 (HANGUL FILLER): assigned in !Unicode only.
    "euc-kr": {"a2e8": ("327e", "fffd"), "a4d4": ("3164", "fffd")},
    "iso-2022-kr": {"2268": ("327e", "fffd")},
    # Big5: seven codes the table leaves unassigned (the compatibility duplicates of Unicode's BIG5.TXT
    # notes), and the seven ETEN kanji F9D6-F9DC it assigns.
    "big5": {"a15a": ("fffd", "2574"), "a1c3": ("fffd", "ffe3"), "a1c5": ("fffd", "02cd"), "a1fe": ("fffd", "ff0f"), "a240": ("fffd", "ff3c"),
             "a2cc": ("fffd", "5341"), "a2ce": ("fffd", "5345"), "f9d6": ("7881", "fffd"), "f9d7": ("92b9", "fffd"), "f9d8": ("88cf", "fffd"),
             "f9d9": ("58bb", "fffd"), "f9da": ("6052", "fffd"), "f9db": ("7ca7", "fffd"), "f9dc": ("5afa", "fffd")},
}
CHARSET_DIFFERENCES["windows-31j"] = CHARSET_DIFFERENCES["shift_jis"]


BASE = ["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
        "-include", str(ROOT / "tests/host/desktop/replay_base.h")]
RENDERS = {
    "mail-imap-rename.xrgb": "97e4f1fa7941be80c8d60b2290d220827bb08f1ecadf2b13ad17a92805aa26ab",   # round 4: reviewed (Rename Folder on an IMAP mailbox)
    "mail-empty.xrgb": "17c977eaafdd274f4828be48da1c2d7d22a0f1463dddcce2cbd0f3995fff55a3",
    "mail-password.xrgb": "05ae64098b631366f0fd849b0dc67ac4614c05e7c630df9942e468d9162d9b12",
    "mail-inbox.xrgb": "475260e3b19d88dd354710de74e05d4bf2cc815d5f104ac951c38033ce4ddc5c",
    "mail-compose.xrgb": "0c4515a310de850f31359681935750a86488c4254b695d137dc6a6f73a667edc",   # fx-mail: status "Opening the attachment...", reviewed
    "mail-open-blocked.xrgb": "939781e28da0dbb5d18b04db56698df48161c78ca7187de51a676204aedd142f",   # fx-mail: reviewed (blocked program type)
    "mail-compose-new.xrgb": "45c027b39b35a2c711bfff1780ab24a4acd43596da0ee5d8cd7ed759e953f50e",
    "mail-compose-send.xrgb": "2888400e2fe747c830755c73f56fa7cbd1e05d9593ccfb71bad188038af72e7d",   # fx-gap61 G3 round 2: File > Send of Paint/WordPad, reviewed
    "mail-addressbook.xrgb": "9a251756ecb1cfb6919ffaa9aacfd3a051c3a19f9e0fce95fcef65dff0afd6af",
    "mail-group.xrgb": "43f325bb972c2a82a5b676dca07147c67db10f7a236ed47b7bb8bcf41696ee87",
    "mail-contact.xrgb": "ba7070855903ea3c5df7e2c39776cac63024fbb99734cfb9d274df5f698e75d7",
    "mail-account.xrgb": "abe2cf4b6f162bc7dae35eae5a89e5ac7680e5621f8f357182b757ceb8af962b",
    "mail-account-imap.xrgb": "75f7bc5f1472867d6e80604f86078a7bddb4cbfe04e82264266eeb7443bbd1d1",   # fx-mail round 3: reviewed (Log on using Secure Password Authentication)
    "mail-html-blocked.xrgb": "5e7c0e02d1a73385d958c0562d746ee4e1011df84674cb019de5dabd6d1f4544",   # fx-mail round 2: HTML view with the blocked-content bar, reviewed; round 3: the second IMAP account in the tree; fx-resize round 2 (review F3), reviewed: the part of the pane the scripted view's 200 px surface does not cover is the view's background (DU_WINDOW), not the window face (46500 px in the box 170,288-640,438)
    "mail-options.xrgb": "da230ad21d90e6891574693690a020dfb784e4a9aeec2d7c0ca78a6cc986dd7d",   # fx-mail round 2: Tools > Options, reviewed
    "mail-newsgroups.xrgb": "c6896e61e4f2e2ad03290f1242d59089ebd8601e1b244e33ec0dcf97f690b550",
    "mail-print.xrgb": "cd4ad6ab0f9d5d908aee4d9cd2deecbafaea6ae95388dadebfb0ee0fef698662",   # fx-mail round 4 (D13), reviewed: libprint's Print dialog over Mail for a plain-text message
}


class MailNewsTests(unittest.TestCase):
    def build(self, folder, sources, extra=()):
        include = folder / "include"
        if not include.exists():
            include.mkdir()
            (include / "ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
        binary = folder / Path(sources[0]).stem
        icons = GAMES.load("mail_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
        tls_flags, tls_libs = tls_inputs()
        subprocess.run([*BASE, *icons.defines(), *tls_flags, "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/accessories"),
                        "-I", str(ROOT / "src/kernel/include"), "-I", str(include), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        *extra, *(str(ROOT / s) for s in sources), *tls_libs, "-pthread", "-lm", "-o", str(binary)], check=True)
        return binary

    def run_binary(self, binary, *args, env=None):
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", LC_ALL="C", **(env or {}))
        result = subprocess.run(["nice", "-n", "19", str(binary), *map(str, args)], capture_output=True, text=True, env=env, timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_model(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="mail-model-", dir=parent) as temp:
            folder = Path(temp)
            binary = self.build(folder, ["tests/host/net/mail_news_test.c", *MAIL])
            run = folder / "run"; run.mkdir()
            fixtures = ROOT / "tests/suites/fixtures/f6-browser"
            der = []
            for name, kind in (("ca.pem", "x509"), ("fixture.pem", "x509"), ("fixture.key", "pkey"), ("untrusted.pem", "x509"), ("untrusted.key", "pkey")):
                target = folder / (name + ".der"); der.append(target)
                subprocess.run(["openssl", kind, "-in", str(fixtures / name), "-outform", "DER", "-out", str(target)], check=True, capture_output=True)
            oracle = folder / "charsets"; oracle.mkdir()
            for label, codec, codes, prefix, suffix in charset_codes():
                (oracle / (label + ".in")).write_bytes(prefix + b"".join(codes) + suffix)
            out = self.run_binary(binary, run, *der, env={"MAIL_CHARSET_ORACLE": str(oracle)})
            found = charset_differences(oracle)
            self.assertEqual(found, CHARSET_DIFFERENCES)
            print("charset oracle:", sum(len(c[2]) for c in charset_codes()), "codes,", sum(map(len, found.values())), "reviewed differences")
            for name in ("mime", "charsets", "store", "pop3", "smtp", "nntp", "tls", "imap", "wab", "groups", "ldap", "mail-news"):
                self.assertIn(f"PASS {name}", out)

    def test_window(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="mail-window-", dir=parent) as temp:
            folder = Path(temp)
            binary = self.build(folder, ["tests/host/desktop/mail_test.c", "apps/mail/mail_view.c", *MAIL, *GAMES.TOOLKIT,
                                         # fx-mail round 4 (D13): plain-text printing through libprint
                                         "apps/mail/mail_print.c", "apps/libprint/print.c", "tests/host/desktop/print_spawn_stub.c", "apps/libprint/render.c", "apps/libprint/dialog.c"])
            scratch = folder / "scratch"; scratch.mkdir(); renders = folder / "renders"; renders.mkdir()
            out = self.run_binary(binary, scratch, renders)
            self.assertIn("PASS mail window", out)
            for p in sorted(renders.glob("*.xrgb")):
                width, height = map(int, p.with_suffix(".size").read_text().split())
                GAMES.capture(p.stem, p.read_bytes(), width, height)
                digest = hashlib.sha256(p.read_bytes()).hexdigest()
                self.assertIn(p.name, RENDERS)
                if RENDERS[p.name] != "PIN-FROM-FIRST-RUN":
                    self.assertEqual(digest, RENDERS[p.name], p.name)
                print(p.name, digest)
            self.assertEqual({p.name for p in renders.glob("*.xrgb")}, set(RENDERS))


if __name__ == "__main__":
    unittest.main()
