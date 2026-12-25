"""fx-updatedist: the release tooling of scripts/make_update.py (docs/design/ciukios-update.md 14.2, 14.3): the strict
feed parser, `release` (per-release packages for two earlier releases x two editions, the signed feed, notes pages and
site.json), `feed-init` (round 2: the header-only first feed of a channel, read as "up to date" by the client) and
`feed-resign`, with a throwaway ECDSA P-256 key and tiny FAT images. Round 2 guards: the sequence always exceeds the
earlier feeds (--force does not bypass it), every computer the previous feed updated finds a package, and a missing
signing key is refused before any work. No QEMU, no image build.
SPDX-License-Identifier: GPL-2.0-only"""
from pathlib import Path
import contextlib
import hashlib
import io
import json
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host"
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "tests/host"))
import make_update as make

TOOLS = bool(shutil.which("openssl") and shutil.which("mkfs.fat") and shutil.which("mcopy"))


def run(*cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, **kw)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def cli(*argv) -> int:
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
        return make.main([str(a) for a in argv])


def feed_with(header=None, records=None) -> bytes:
    h = {"format": "1", "channel": "beta", "sequence": "3", "issued": "2026-12-25T10:00:00Z",
         "expires": "2027-03-25T10:00:00Z", **(header or {})}
    base = {"from_identity": "a" * 64, "edition": "base", "to_identity": "b" * 64, "version": "1.0 Beta 2",
            "url": "packages/x.cup", "size": "1000", "sha256": "c" * 64, "restart": "live",
            "notes_it": "notes/x-it.html", "notes_en": "notes/x-en.html", "free_space": "5000"}
    return make.feed_text(h, [{**base, **r} for r in (records if records is not None else [{}])])


@unittest.skipUnless(TOOLS, "needs openssl, dosfstools, mtools")
class ReleaseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.dir = Path(tempfile.mkdtemp(prefix="update-release-", dir=OUT))
        cls.key, cls.pub = cls.dir / "k.pem", cls.dir / "p.pem"
        run("openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", cls.key)
        run("openssl", "ec", "-in", cls.key, "-pubout", "-out", cls.pub)
        cls.release = cls.build_fixture()

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir, ignore_errors=True)

    @staticmethod
    def file_set(kernel: bytes, unified: bytes) -> dict:
        files = {"/System/VMM.ELF": kernel, "/Programs/desktop": b"D" * 1200, "/System/DOS/UNIFIED.IMG": unified}
        records = {p: (sha256(d), len(d)) for p, d in files.items() if p.casefold().startswith(make.UPDATE_INCLUDE)}
        files["/System/SFC.LST"] = make.sfc_list_text(records).encode("ascii")
        files["/System/BUILD.TXT"] = f"schema=1\nkernel={sha256(kernel)}\n".encode("ascii")
        return files

    @staticmethod
    def manifest_for(files: dict, image_sha: str, version: str) -> dict:
        return {"schema_version": 1, "version": version, "version_full": version + " full", "image": "ciukios.img",
                "image_sha256": image_sha, "payloads": [{"path": p, "sha256": sha256(d), "size": len(d), "attributes": 32}
                                                        for p, d in sorted(files.items())]}

    @classmethod
    def fat_image(cls, path: Path, files: dict):
        with path.open("wb") as stream:
            stream.truncate(16 << 20)
        run("mkfs.fat", "-F", "16", "-s", "4", "-n", "CIUKITEST", path)
        made = set()
        for name, data in files.items():
            parts = name.rsplit("/", 1)[0].strip("/").split("/")
            for i in range(1, len(parts) + 1):
                sub = "/" + "/".join(parts[:i])
                if sub not in made:
                    run("mmd", "-i", path, "::" + sub)
                    made.add(sub)
            source = path.parent / ("payload-" + sha256(data)[:12])
            source.write_bytes(data)
            run("mcopy", "-o", "-i", path, source, "::" + name)

    @classmethod
    def build_fixture(cls) -> Path:
        d = cls.dir / "fixture"
        d.mkdir()
        spec = {"channel": "beta", "version": "1.0 Beta 3", "date": "2026-12-25", "new": {}, "earlier": []}
        for ed, tag in (("base", b"B"), ("games", b"G")):
            files = cls.file_set(b"K3" * 3000, tag * 3069 + b"new")
            image_dir = d / "new" / ed
            image_dir.mkdir(parents=True)
            cls.fat_image(image_dir / "ciukios.img", files)
            (image_dir / "build-manifest.json").write_text(json.dumps(cls.manifest_for(files, "cd" * 32, "new")))
            spec["new"][ed] = {"image": f"new/{ed}/ciukios.img"}
        for n, label in ((1, "1.0 Beta 1"), (2, "1.0 Beta 2")):
            entry = {"version": label}
            for ed, tag in (("base", b"B"), ("games", b"G")):
                files = cls.file_set(f"K{n}".encode() * 2000, tag * 3071 + bytes([n]))
                state = d / f"e{n}-{ed}.json"
                state.write_text(json.dumps(cls.manifest_for(files, f"{n:02x}" * 32, f"old{n}")))
                image = d / f"e{n}-{ed}.img"
                cls.fat_image(image, files)
                entry[ed] = {"state": state.name, "image": image.name}
            spec["earlier"].append(entry)
        (d / "release.json").write_text(json.dumps(spec))
        (d / "notes.txt").write_text("[en]\nFirst <b>paragraph</b> & more.\n\nSecond one.\n\n[it]\nPrimo paragrafo <i>&</i>.\n")
        return d

    def init_feed(self, name, sequence=1, channel="beta") -> Path:
        """The channel's first feed (feed-init), the --previous-feed of its first release."""
        self.assertEqual(cli("feed-init", "--channel", channel, "--out", self.dir / name, "--sequence", sequence,
                             "--first-release", "--key", self.key, "--pub", self.pub), 0)
        return self.dir / name / "updates" / channel / "feed.txt"

    def publish(self, name="out", *extra, sequence=5):
        out = self.dir / name
        argv = ["release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt", "--out", out,
                "--sequence", sequence, "--key", self.key, "--pub", self.pub, "--delta", "never",
                "--previous-feed", self.init_feed("init-" + name), *extra]
        self.assertEqual(cli(*argv), 0)
        return out / "updates/beta"

    def test_release_feed_packages_signature_site_notes(self):
        site = self.publish("out1")
        feed = (site / "feed.txt").read_bytes()
        header, records = make.parse_feed(feed)
        self.assertEqual((header["channel"], header["sequence"], header["format"]), ("beta", "5", "1"))
        self.assertEqual(len(records), 4)
        self.assertEqual([(r["from_version"], r["edition"]) for r in records],
                         [("1.0 Beta 1", "base"), ("1.0 Beta 1", "games"), ("1.0 Beta 2", "base"), ("1.0 Beta 2", "games")])
        ids = {}
        for r in records:
            package = site / r["url"]
            data = package.read_bytes()
            self.assertEqual((int(r["size"]), r["sha256"]), (len(data), sha256(data)))
            manifest, sig, payload = make.parse_package(data)
            text = manifest.decode()
            self.assertIn("title=CiukiOS 1.0 Beta 3\n", text)
            self.assertIn("release=1.0 Beta 3\n", text)
            self.assertIn(f"base_version={r['from_version']}\n", text)
            self.assertIn(f"edition={r['edition']}\n", text)
            self.assertIn(f"base_identity={r['from_identity']}\n", text)
            self.assertIn(f"target_identity={r['to_identity']}\n", text)
            self.assertEqual(cli("inspect", package, "--pub", self.pub), 0)
            self.assertGreater(int(r["free_space"]), len(data) + (4 << 20) - 1)
            self.assertEqual(r["restart"], "restart")
            tag = b"B" if r["edition"] == "base" else b"G"
            n = 1 if r["from_version"].endswith("1") else 2
            self.assertEqual(r["dos_sha256"], sha256(tag * 3071 + bytes([n])))
            ids.setdefault(r["from_version"], set()).add(r["from_identity"])
            self.assertEqual(r["url"], f"packages/ciukios-1.0-beta-3-from-{make.slug(r['from_version'])}-{r['edition']}.cup")
        # only packages are published; the installed states (the next release's inputs) stay outside updates/
        self.assertEqual(sorted(f.suffix for f in (site / "packages").iterdir()), [".cup"] * 4)
        states = sorted((site.parents[1] / "states").iterdir())
        self.assertEqual([f.name for f in states],
                         sorted(Path(r["url"]).stem + ".state.json" for r in records) + ["releases.json"])
        record = json.loads((site.parents[1] / "states/releases.json").read_text())   # round 3: the release record
        self.assertEqual(record, {"schema_version": 1, "releases": [{"channel": "beta", "version": "1.0 Beta 3",
                                                                     "sequence": 5, "issued": header["issued"]}]})
        self.assertFalse(list(site.rglob("*.state.json")))
        # both editions of one release share the identity; the DOS hash tells them apart
        self.assertTrue(all(len(v) == 1 for v in ids.values()))
        # the target identity lists the retained DOS base (/System/DOS/BASES/), so it follows the from-release's UNIFIED.IMG
        self.assertEqual(len({r["to_identity"] for r in records}), 4)
        sig = (site / "feed.sig").read_bytes()
        self.assertTrue(make.verify_feed(feed, sig, self.pub))
        self.assertFalse(make.verify(feed, sig, self.pub))              # not over the bare feed
        manifest, package_sig, _ = make.parse_package((site / records[0]["url"]).read_bytes())
        self.assertFalse(make.verify_feed(manifest, package_sig, self.pub))   # a package signature is no feed signature
        self.assertFalse(make.verify_feed(feed, package_sig, self.pub))
        info = json.loads((site / "site.json").read_text())
        self.assertEqual((info["schema_version"], info["channel"], info["sequence"]), (1, "beta", 5))
        self.assertEqual(info["latest"], {"version": "1.0 Beta 3", "date": "2026-12-25",
                                          "notes_it": "notes/1.0-beta-3-it.html", "notes_en": "notes/1.0-beta-3-en.html"})
        self.assertEqual(len(info["packages"]), 4)
        for entry, r in zip(info["packages"], records):
            file = site / "packages" / entry["file"]
            self.assertEqual((entry["size"], entry["sha256"], entry["url"]), (file.stat().st_size, sha256(file.read_bytes()), r["url"]))
            self.assertEqual((entry["from_identity"], entry["to_identity"], entry["restart"], entry["from_version"]),
                             (r["from_identity"], r["to_identity"], r["restart"], r["from_version"]))
        self.assertEqual(info["packages"][1]["for_en"], "For computers with CiukiOS 1.0 Beta 1 (Games edition)")
        self.assertEqual(info["packages"][0]["for_it"], "Per i computer con CiukiOS 1.0 Beta 1")
        self.assertEqual(info["packages"][1]["for_it"], "Per i computer con CiukiOS 1.0 Beta 1 (edizione Giochi)")   # fx-itnames
        self.assertRegex(info["packages"][0]["size_text"], r"^\d+(\.\d)? (KB|MB)$")
        en = (site / "notes/1.0-beta-3-en.html").read_text()
        self.assertIn('<html lang="en">', en)
        self.assertIn("First &lt;b&gt;paragraph&lt;/b&gt; &amp; more.", en)
        self.assertNotIn("<script", en)
        self.assertIn("Primo paragrafo &lt;i&gt;&amp;&lt;/i&gt;.", (site / "notes/1.0-beta-3-it.html").read_text())

    def test_previous_feed_overwrite_and_resign(self):
        site = self.publish("out2")
        old = site / "feed.txt"
        before = old.read_bytes()
        with self.assertRaisesRegex(SystemExit, "exists; pass --force"):
            cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                "--out", self.dir / "out2", "--sequence", 9, "--key", self.key, "--pub", self.pub)     # feed exists
        for n in (5, 4):
            with self.assertRaisesRegex(SystemExit, "exceed"):
                cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                    "--out", self.dir / "out3", "--sequence", n, "--previous-feed", old, "--key", self.key, "--pub", self.pub)
            with self.assertRaisesRegex(SystemExit, "exceed.*--force does not change this"):  # the feed in --out, --force
                cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                    "--out", self.dir / "out2", "--sequence", n, "--force", "--key", self.key, "--pub", self.pub)
        self.assertEqual(old.read_bytes(), before)
        self.assertFalse((self.dir / "out3").exists())
        with self.assertRaisesRegex(SystemExit, "no earlier feed of channel beta.*feed-init"):
            cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                "--out", self.dir / "out3", "--sequence", 9, "--key", self.key, "--pub", self.pub)
        with self.assertRaisesRegex(SystemExit, "is the feed of channel stable, not beta"):
            other = self.dir / "stable-feed.txt"
            other.write_bytes(feed_with({"channel": "stable"}, []))
            cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                "--out", self.dir / "out3", "--sequence", 9, "--previous-feed", other, "--key", self.key, "--pub", self.pub)
        # a previous feed updated computers to a version this release neither starts from nor ends at: refused,
        # naming it, and nothing it built stays in --out
        stranded = self.dir / "stranded-feed.txt"
        stranded.write_bytes(feed_with({"sequence": "6"}, [{"to_identity": "d" * 64, "version": "1.0 Beta 2.5"},
                                                           {"to_identity": "e" * 64, "version": "1.0 Beta 2.5",
                                                            "edition": "games"}]))
        with self.assertRaisesRegex(SystemExit, r"no package for computers the previous feed served: "
                                                r"1\.0 Beta 2\.5 base \(d{12}\), 1\.0 Beta 2\.5 games \(e{12}\), "
                                                r"the version before 1\.0 Beta 2\.5 base \(a{12}\); "
                                                r"add their installed states"):
            cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                "--out", self.dir / "out3", "--sequence", 9, "--previous-feed", stranded, "--key", self.key,
                "--pub", self.pub, "--delta", "never")
        self.assertEqual([p for p in (self.dir / "out3").rglob("*") if p.is_file()], [])
        # a re-release of the same build above the published feed: its computers are current, not stranded
        self.assertEqual(cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                             "--out", self.dir / "out3", "--sequence", 9, "--previous-feed", old, "--key", self.key,
                             "--pub", self.pub, "--delta", "never"), 0)
        again = make.parse_feed((self.dir / "out3/updates/beta/feed.txt").read_bytes())[1]
        self.assertEqual({r["to_identity"] for r in again}, {r["to_identity"] for r in make.parse_feed(old.read_bytes())[1]})
        records = make.parse_feed(old.read_bytes())[1]
        with self.assertRaises(SystemExit):
            cli("feed-resign", "--feed", old, "--sequence", 5, "--key", self.key, "--pub", self.pub)
        self.assertEqual(cli("feed-resign", "--feed", old, "--sequence", 6, "--valid-days", 30, "--key", self.key, "--pub", self.pub), 0)
        header, again = make.parse_feed(old.read_bytes())
        self.assertEqual((header["sequence"], again), ("6", records))
        self.assertTrue(make.verify_feed(old.read_bytes(), (site / "feed.sig").read_bytes(), self.pub))
        info = json.loads((site / "site.json").read_text())
        self.assertEqual((info["sequence"], info["expires"], info["issued"]), (6, header["expires"], header["issued"]))

    def test_same_release_installed_two_ways(self):
        spec = json.loads((self.release / "release.json").read_text())
        spec["earlier"][1]["version"] = "1.0 Beta 1"          # e.g. fresh install vs reached by an update
        variant = self.release / "variant.json"
        variant.write_text(json.dumps(spec))
        out = self.dir / "out4"
        self.assertEqual(cli("release", "--release", variant, "--notes", self.release / "notes.txt", "--out", out,
                             "--sequence", 7, "--key", self.key, "--pub", self.pub, "--delta", "never",
                             "--previous-feed", self.init_feed("init-out4")), 0)
        records = make.parse_feed((out / "updates/beta/feed.txt").read_bytes())[1]
        names = [r["url"] for r in records]
        self.assertEqual(len(set(names)), 4)
        for r in records:
            self.assertEqual(r["url"], f"packages/ciukios-1.0-beta-3-from-1.0-beta-1-{r['edition']}-{r['from_identity'][:8]}.cup")
        spec["earlier"].append(spec["earlier"][0])            # the same installed identity twice: refused
        variant.write_text(json.dumps(spec))
        with self.assertRaisesRegex(SystemExit, "same installed identity"):
            cli("release", "--release", variant, "--notes", self.release / "notes.txt", "--out", self.dir / "out5",
                "--sequence", 7, "--key", self.key, "--pub", self.pub, "--delta", "never",
                "--previous-feed", self.init_feed("init-out5"))

    def test_previous_feed_covered(self):
        """A previous feed whose packages brought computers to the 1.0 Beta 2 states: the new release starts from
        them, so every computer it updated finds a package."""
        identities = [make.identity_of(make.base_files(self.release / f"e2-{ed}.json")[0]) for ed in ("base", "games")]
        firsts = [make.identity_of(make.base_files(self.release / f"e1-{ed}.json")[0]) for ed in ("base", "games")]
        previous = self.dir / "covered-feed.txt"
        previous.write_bytes(feed_with({"sequence": "3"}, [{"to_identity": identities[0], "from_identity": firsts[0]},
                                                           {"to_identity": identities[1], "from_identity": firsts[1],
                                                            "edition": "games"}]))
        out = self.dir / "out7"
        self.assertEqual(cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                             "--out", out, "--sequence", 4, "--previous-feed", previous, "--key", self.key,
                             "--pub", self.pub, "--delta", "never"), 0)
        records = make.parse_feed((out / "updates/beta/feed.txt").read_bytes())[1]
        self.assertTrue(set(identities) <= {r["from_identity"] for r in records})

    def test_previous_feed_from_identity_covered(self):
        """Round 3 (finding 4): a computer the previous feed still offered a package to (its from_identity) and
        that did not install it must find a package in the new release too."""
        identities = [make.identity_of(make.base_files(self.release / f"e2-{ed}.json")[0]) for ed in ("base", "games")]
        previous = self.dir / "from-feed.txt"
        previous.write_bytes(feed_with({"sequence": "3"}, [{"to_identity": identities[0], "from_identity": "f" * 64,
                                                            "from_version": "1.0 Alpha 9"}]))
        with self.assertRaisesRegex(SystemExit, r"no package for computers the previous feed served: "
                                                r"1\.0 Alpha 9 base \(f{12}\); add their installed states"):
            cli("release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                "--out", self.dir / "out8", "--sequence", 4, "--previous-feed", previous, "--key", self.key,
                "--pub", self.pub, "--delta", "never")
        self.assertEqual([p for p in (self.dir / "out8").rglob("*") if p.is_file()], [])
        # the same identity as a to_identity of the previous feed is covered when the release starts from it
        self.assertEqual(make.uncovered([(previous, {}, [{"from_identity": identities[1], "to_identity": identities[0],
                                                          "version": "x", "edition": "base"}])],
                                        [{"from_identity": identities[0], "to_identity": "9" * 64},
                                         {"from_identity": identities[1], "to_identity": "9" * 64}]), [])

    def test_feed_init_first_release_and_record(self):
        """Round 3 (finding 4): without an earlier feed feed-init needs --first-release, and refuses when the release
        record of --out lists a release of the channel."""
        out = self.dir / "init-rec"
        def init(*extra):
            return cli("feed-init", "--channel", "beta", "--out", out, "--sequence", 1, "--key", self.key,
                       "--pub", self.pub, *extra)
        with self.assertRaisesRegex(SystemExit, "no earlier feed of channel beta: pass --previous-feed .*--first-release"):
            init()
        self.assertFalse(out.exists())
        # a release made from this --out, whose updates/ tree was then removed (published and cleaned up)
        site = self.publish("rec-out")
        record = json.loads((self.dir / "rec-out/states/releases.json").read_text())
        self.assertEqual([(r["channel"], r["version"], r["sequence"]) for r in record["releases"]], [("beta", "1.0 Beta 3", 5)])
        shutil.rmtree(site)
        for extra in ((), ("--first-release",)):
            with self.assertRaisesRegex(SystemExit, r"releases\.json lists 1 earlier release\(s\) of channel beta "
                                                    r"\(the last 1\.0 Beta 3, sequence 5\) but no earlier feed"):
                cli("feed-init", "--channel", "beta", "--out", self.dir / "rec-out", "--sequence", 6, "--key", self.key,
                    "--pub", self.pub, *extra)
        self.assertFalse((self.dir / "rec-out/updates/beta").exists())
        # another channel of the same --out has no release: --first-release signs it
        self.assertEqual(cli("feed-init", "--channel", "qemu", "--out", self.dir / "rec-out", "--sequence", 1,
                             "--first-release", "--key", self.key, "--pub", self.pub), 0)
        # with an earlier feed --first-release is a contradiction
        with self.assertRaisesRegex(SystemExit, "--first-release, but channel qemu already has a feed"):
            cli("feed-init", "--channel", "qemu", "--out", self.dir / "rec-out", "--sequence", 2, "--force",
                "--first-release", "--key", self.key, "--pub", self.pub)
        # a damaged record is not read as "no release"
        (self.dir / "rec-out/states/releases.json").write_text("{")
        with self.assertRaisesRegex(SystemExit, "not a valid release record"):
            cli("feed-init", "--channel", "stable", "--out", self.dir / "rec-out", "--sequence", 1, "--first-release",
                "--key", self.key, "--pub", self.pub)

    def test_feed_init(self):
        feed = self.init_feed("init1", sequence=2)
        site = feed.parent
        header, records = make.parse_feed(feed.read_bytes())
        self.assertEqual((header["channel"], header["sequence"], records), ("beta", "2", []))
        self.assertTrue(make.verify_feed(feed.read_bytes(), (site / "feed.sig").read_bytes(), self.pub))
        info = json.loads((site / "site.json").read_text())
        self.assertEqual((info["sequence"], info["latest"], info["packages"], info["expires"]), (2, None, [], header["expires"]))
        self.assertFalse((self.dir / "init1/states").exists())
        def init(*extra):
            return cli("feed-init", "--channel", "beta", "--out", self.dir / "init1", "--key", self.key, "--pub", self.pub, *extra)
        with self.assertRaisesRegex(SystemExit, "exceed.*--force does not change this"):
            init("--sequence", 2, "--force")
        with self.assertRaisesRegex(SystemExit, "exists; pass --force"):
            init("--sequence", 3)
        self.assertEqual(init("--sequence", 3, "--force"), 0)
        self.assertEqual(make.parse_feed(feed.read_bytes())[0]["sequence"], "3")
        for bad in ("Beta", "-x", "a" * 32, "be ta"):
            with self.assertRaisesRegex(SystemExit, "bad channel"):
                cli("feed-init", f"--channel={bad}", "--out", self.dir / "init2", "--sequence", 1, "--key", self.key, "--pub", self.pub)
        with self.assertRaisesRegex(SystemExit, "out of range"):
            cli("feed-init", "--channel", "beta", "--out", self.dir / "init2", "--sequence", 0, "--key", self.key, "--pub", self.pub)
        # a channel that already has a release: a header-only feed would hide its packages
        released = self.dir / "released-feed.txt"
        released.write_bytes(feed_with({"sequence": "3"}))
        with self.assertRaisesRegex(SystemExit, "already offers 1 packages"):
            cli("feed-init", "--channel", "beta", "--out", self.dir / "init2", "--sequence", 4, "--previous-feed", released,
                "--key", self.key, "--pub", self.pub)
        self.assertFalse((self.dir / "init2").exists())
        self.assertEqual(cli("feed-init", "--channel", "qemu", "--out", self.dir / "init2", "--sequence", 1,
                             "--first-release", "--key", self.key, "--pub", self.pub), 0)
        self.assertEqual(make.parse_feed((self.dir / "init2/updates/qemu/feed.txt").read_bytes())[0]["channel"], "qemu")

    @unittest.skipUnless(shutil.which("clang"), "needs clang")
    def test_client_reads_the_first_feed(self):
        """A computer installed from the channel's first ISO, against the real feed-init output: up to date."""
        import test_update_client as client
        site = self.init_feed("init3", sequence=1).parent
        der = run("openssl", "ec", "-pubin", "-in", self.pub, "-outform", "DER").stdout
        binary = client.build(self.dir)
        result = subprocess.run([binary, "--release", site, der[-65:].hex()], capture_output=True, text=True, timeout=900, cwd=ROOT)
        report = (result.stdout + result.stderr)[-6000:]
        self.assertEqual(result.returncode, 0, report)
        self.assertIn("release: records=0 downloaded=0 sequence=1", result.stdout, report)
        self.assertIn(" 0 failures", result.stdout, report)

    def test_missing_signing_key(self):
        """The key file is checked first: no packages, no feed and no openssl error after the work."""
        missing = self.dir / "no-such-key.pem"
        previous = self.init_feed("init4")
        cases = {
            "feed-init": ["feed-init", "--channel", "beta", "--out", self.dir / "nokey1", "--sequence", 1],
            "release": ["release", "--release", self.release / "release.json", "--notes", self.release / "notes.txt",
                        "--out", self.dir / "nokey2", "--sequence", 5, "--previous-feed", previous],
            "feed-resign": ["feed-resign", "--feed", previous, "--sequence", 9],
            "build": ["build", "--base", self.release / "e1-base.json", "--image", self.release / "new/base/ciukios.img",
                      "--out", self.dir / "nokey3/x.cup"],
        }
        before = previous.read_bytes()
        for name, argv in cases.items():
            for key in (missing, self.dir):               # absent, and a directory
                with self.subTest(command=name, key=key.name):
                    with self.assertRaisesRegex(SystemExit, "signing key .* does not exist or is not a file"):
                        cli(*argv, "--key", key, "--pub", self.pub)
        for n in (1, 2, 3):
            self.assertFalse((self.dir / f"nokey{n}").exists())
        self.assertEqual(previous.read_bytes(), before)
        with self.assertRaisesRegex(SystemExit, "signing key"):
            make.sign(b"x", missing)

    @unittest.skipUnless(shutil.which("clang"), "needs clang")
    def test_client_reads_the_release(self):
        """The client (apps/update/ota.c) against this tool's real output: the feed signature (BearSSL, domain
        prefix), every record's computer finds and downloads its package, whose signature verifies."""
        import test_update_client as client
        site = self.publish("out6", sequence=11)
        der = run("openssl", "ec", "-pubin", "-in", self.pub, "-outform", "DER").stdout
        point = der[-65:].hex()
        self.assertEqual(point[:2], "04")
        binary = client.build(self.dir)
        result = subprocess.run([binary, "--release", site, point], capture_output=True, text=True, timeout=900, cwd=ROOT)
        report = (result.stdout + result.stderr)[-6000:]
        self.assertEqual(result.returncode, 0, report)
        self.assertIn("release: records=4 downloaded=4 sequence=11", result.stdout, report)
        self.assertIn(" 0 failures", result.stdout, report)

    def test_parse_feed_accepts_and_rejects(self):
        header, records = make.parse_feed(feed_with())
        self.assertEqual(len(records), 1)
        extra = feed_with().replace(b"free_space=5000\n", b"free_space=5000\nmystery=x\n")
        self.assertEqual(make.parse_feed(extra)[1][0]["mystery"], "x")   # unknown key tolerated
        good = feed_with()
        bad = {
            "CR": good.replace(b"\n", b"\r\n", 1),
            "NUL": good.replace(b"beta", b"be\0ta", 1),
            "not key=value": good + b"garbage\n",
            "no final LF": good[:-1],
            "duplicate header key": good.replace(b"format=1\n", b"format=1\nformat=1\n", 1),
            "duplicate record key": good + b"size=1\n",
            "header key after package": good + b"sequence=9\n",
            "record gap": feed_with(records=[{}, {}]).replace(b"package=2", b"package=3"),
            "bad hex": feed_with(records=[{"sha256": "G" * 64}]),
            "short hex": feed_with(records=[{"from_identity": "a" * 63}]),
            "missing key": feed_with().replace(b"restart=live\n", b""),
            "value too long": feed_with(records=[{"version": "v" * 256}]),
            "version too long": feed_with(records=[{"version": "v" * 48}]),
            "url ..": feed_with(records=[{"url": "packages/../x.cup"}]),
            "url leading /": feed_with(records=[{"url": "/packages/x.cup"}]),
            "expires <= issued": feed_with({"expires": "2026-12-25T10:00:00Z"}),
            "bad date": feed_with({"issued": "2026-12-25 10:00:00"}),
            "sequence leading zero": feed_with({"sequence": "03"}),
            "sequence zero": feed_with({"sequence": "0"}),
            "format 2": feed_with({"format": "2"}),
            "size zero": feed_with(records=[{"size": "0"}]),
            "restart": feed_with(records=[{"restart": "maybe"}]),
            "oversize": good + b"x=" + b"y" * 70000 + b"\n",
            "too many records": feed_with(records=[{}] * 65),
        }
        for name, text in bad.items():
            with self.subTest(name), self.assertRaises(ValueError):
                make.parse_feed(text)


if __name__ == "__main__":
    unittest.main()
