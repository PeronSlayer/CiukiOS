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
        "apps/mail/wab.c", "apps/mail/wab_format.c", "apps/mail/groups.c", "apps/mail/ldap.c", "apps/files/people.c", "sdk/netsurf/port/tls.c"]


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
BASE = ["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
        "-include", str(ROOT / "tests/host/desktop/replay_base.h")]
RENDERS = {
    "mail-imap-rename.xrgb": "77b5df89f82d8f3885f119a888d4a4230d3df8752ebb238f73c7b3f541e5a6ee",   # round 4: reviewed (Rename Folder on an IMAP mailbox)
    "mail-empty.xrgb": "17c977eaafdd274f4828be48da1c2d7d22a0f1463dddcce2cbd0f3995fff55a3",
    "mail-password.xrgb": "3a595adec9c4e59f2e78ddad4a9a7eb4d8768871707c635c72bf004f0500ffed",
    "mail-inbox.xrgb": "475260e3b19d88dd354710de74e05d4bf2cc815d5f104ac951c38033ce4ddc5c",
    "mail-compose.xrgb": "0c4515a310de850f31359681935750a86488c4254b695d137dc6a6f73a667edc",   # fx-mail: status "Opening the attachment...", reviewed
    "mail-open-blocked.xrgb": "25ac83aac36ddade580a2eecb73e9efa9b442cad09822fbe7953c93603681802",   # fx-mail: reviewed (blocked program type)
    "mail-compose-new.xrgb": "45c027b39b35a2c711bfff1780ab24a4acd43596da0ee5d8cd7ed759e953f50e",
    "mail-compose-send.xrgb": "2888400e2fe747c830755c73f56fa7cbd1e05d9593ccfb71bad188038af72e7d",   # fx-gap61 G3 round 2: File > Send of Paint/WordPad, reviewed
    "mail-addressbook.xrgb": "9a251756ecb1cfb6919ffaa9aacfd3a051c3a19f9e0fce95fcef65dff0afd6af",
    "mail-group.xrgb": "6bf9a848c0aa843bcdf5bc69ab83fbfceed250e04e46614c1d5dfc0c9e80f9ea",
    "mail-contact.xrgb": "571273c8af6e40cd313462acefaeab9035a0edd72fc1c22d73f3a01b1e1a2597",
    "mail-account.xrgb": "50d03aeeee9d25594b91ed4f2600b2de926e2de814be5d5c38711ceb5e9ae311",
    "mail-account-imap.xrgb": "6b2eca05a34e93565a684b4577a01752be438cd65ad0d0fa04d67bd2f8699be4",
    "mail-newsgroups.xrgb": "c6896e61e4f2e2ad03290f1242d59089ebd8601e1b244e33ec0dcf97f690b550",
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

    def run_binary(self, binary, *args):
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", LC_ALL="C")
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
            out = self.run_binary(binary, run, *der)
            for name in ("mime", "charsets", "store", "pop3", "smtp", "nntp", "tls", "imap", "wab", "groups", "ldap", "mail-news"):
                self.assertIn(f"PASS {name}", out)

    def test_window(self):
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="mail-window-", dir=parent) as temp:
            folder = Path(temp)
            binary = self.build(folder, ["tests/host/desktop/mail_test.c", "apps/mail/mail_view.c", *MAIL, *GAMES.TOOLKIT])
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
