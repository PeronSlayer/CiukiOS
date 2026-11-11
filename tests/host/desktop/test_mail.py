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
MAIL = ["apps/mail/mime.c", "apps/mail/store.c", "apps/mail/session.c", "apps/mail/wab.c", "apps/mail/ldap.c", "apps/files/people.c"]
BASE = ["nice", "-n", "19", "clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_POSIX_C_SOURCE=200809L",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
        "-include", str(ROOT / "tests/host/desktop/replay_base.h")]
RENDERS = {
    "mail-empty.xrgb": "17c977eaafdd274f4828be48da1c2d7d22a0f1463dddcce2cbd0f3995fff55a3",
    "mail-password.xrgb": "3a595adec9c4e59f2e78ddad4a9a7eb4d8768871707c635c72bf004f0500ffed",
    "mail-inbox.xrgb": "475260e3b19d88dd354710de74e05d4bf2cc815d5f104ac951c38033ce4ddc5c",
    "mail-compose.xrgb": "55ddfd97c015963b354a5aafed6c6cca6d0553d93dfe41ebbad6a07d683dcdec",
    "mail-compose-new.xrgb": "45c027b39b35a2c711bfff1780ab24a4acd43596da0ee5d8cd7ed759e953f50e",
    "mail-addressbook.xrgb": "baebf0d301120480685087687f680261aed2728a9afa47697750fa090db9ebb6",
    "mail-contact.xrgb": "c027d08483c9feb482868bf6dd4ba58e5bb83b2b68001fb7a4d68202230c4d88",
    "mail-account.xrgb": "f7656fd7e2edafa1fd32120b3dc589958853f9b2913886638f47fd23cee168df",
    "mail-newsgroups.xrgb": "e65c30395226709b07a5eca642424f2c4e514d46442352960f6234da95e9fea2",
}


class MailNewsTests(unittest.TestCase):
    def build(self, folder, sources, extra=()):
        include = folder / "include"
        if not include.exists():
            include.mkdir()
            (include / "ciuki").symlink_to(ROOT / "sdk/sysroot-overlay/include/ciuki", target_is_directory=True)
        binary = folder / Path(sources[0]).stem
        icons = GAMES.load("mail_icon_assets", ROOT / "tests/host/desktop/icon_assets.py")
        subprocess.run([*BASE, *icons.defines(), "-I", str(ROOT / "apps/libdeskui"), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "apps/accessories"),
                        "-I", str(ROOT / "src/kernel/include"), "-I", str(include), "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        *extra, *(str(ROOT / s) for s in sources), "-pthread", "-lm", "-o", str(binary)], check=True)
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
            out = self.run_binary(binary, run)
            for name in ("mime", "store", "pop3", "smtp", "nntp", "wab", "ldap", "mail-news"):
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
