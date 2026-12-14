"""fx-isopkg: keyless previews and fail-closed detached signature handling."""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import release_signing as signing

KEY = "AB" * 20


class SigningTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.sums = self.root / "SHA256SUMS"
        self.sums.write_text("0" * 64 + "  file.iso\n")
        self.asc = self.root / "SHA256SUMS.asc"
        self.keyring = self.root / "isolated-keyring"

    def test_keyless_preview_never_calls_gpg_or_creates_signature(self):
        run = Mock(side_effect=AssertionError("preview used GnuPG"))
        step = signing.sign(self.sums, None, True, run, keyring_directory=self.keyring)
        self.assertEqual(step["status"], "planned")
        self.assertIn("--detach-sign", step["command"])
        self.assertIn("--armor", step["command"])
        self.assertEqual(step["command"][1:3], ["--homedir", str(self.keyring)])
        run.assert_not_called()
        self.assertFalse(self.asc.exists())
        self.assertFalse(self.keyring.exists())

    def test_publication_requires_key_even_with_stale_signature(self):
        self.asc.write_text("stale")
        with self.assertRaisesRegex(ValueError, "publication requires"):
            signing.sign(self.sums, None, run=Mock(), keyring_directory=self.keyring)
        with self.assertRaisesRegex(ValueError, "unsigned"):
            signing.verify(self.sums, None, Mock(), keyring_directory=self.keyring)

    def test_signing_uses_configured_key_and_explicit_data_for_verification(self):
        calls = []
        def run(args, **kw):
            calls.append(args)
            if "--detach-sign" in args:
                self.asc.write_text("fixture signature")
            return subprocess.CompletedProcess(args, 0, stdout=f"[GNUPG:] VALIDSIG {KEY} 2026-01-01 1 0 4 0 1 10 00 {KEY}\n")
        signing.sign(self.sums, KEY, run=run, keyring_directory=self.keyring)
        self.assertEqual(calls[0], signing.signing_command(self.sums, KEY, keyring_directory=self.keyring))
        self.assertTrue(all(args[1:3] == ["--homedir", str(self.keyring)] for args in calls))
        self.assertEqual(calls[1][-3:], ["--verify", str(self.asc), str(self.sums)])

    def test_failure_removes_stale_or_partial_signature(self):
        self.asc.write_text("stale")
        def run(args, **kw):
            self.asc.write_text("partial")
            raise subprocess.CalledProcessError(2, args)
        with self.assertRaises(subprocess.CalledProcessError):
            signing.sign(self.sums, KEY, run=run, keyring_directory=self.keyring)
        self.assertFalse(self.asc.exists())

    def test_wrong_signer_and_bad_signature_refused(self):
        self.asc.write_text("fixture")
        run = Mock(return_value=subprocess.CompletedProcess([], 0, stdout="[GNUPG:] VALIDSIG " + "CD" * 20))
        with self.assertRaisesRegex(ValueError, "configured key"):
            signing.verify(self.sums, KEY, run, keyring_directory=self.keyring)
        run.side_effect = subprocess.CalledProcessError(1, ["gpg"])
        with self.assertRaises(subprocess.CalledProcessError):
            signing.verify(self.sums, KEY, run, keyring_directory=self.keyring)

    def test_configuration_rejects_short_ids_and_reads_full_fingerprint(self):
        (self.root / "config").mkdir()
        config = self.root / "config/release-signing.json"
        for key in (None, KEY.lower(), "ABCD1234", "--default-key", ""):
            config.write_text(json.dumps({"schema_version": 1, "key_id": key}))
            if key is None or key == KEY.lower():
                self.assertEqual(signing.key_id(self.root), KEY if key else None)
            else:
                with self.assertRaises(ValueError):
                    signing.key_id(self.root)

    def test_owner_signing_configuration_is_complete(self):
        root = Path(__file__).resolve().parents[2]
        self.assertEqual(signing.key_id(root), "3ED811E6B0F7A9A8629F05F95228562F1CA9E303")
        config = json.loads((root / "config/release-signing.json").read_text())
        self.assertEqual(config["keyring_directory"], "legacy/local/release-signing/gnupg")
        self.assertEqual(signing.keyring_directory(root), root / config["keyring_directory"])

    def test_keyring_configuration_default_relative_absolute_and_invalid(self):
        (self.root / "config").mkdir()
        config = self.root / "config/release-signing.json"
        config.write_text(json.dumps({"schema_version": 1, "key_id": KEY}))
        self.assertEqual(signing.keyring_directory(self.root), self.root / "legacy/local/release-signing/gnupg")
        for directory in ("keys/test-ring", str(self.keyring), None, "", "  ", 3, "bad\0path"):
            config.write_text(json.dumps({"schema_version": 1, "key_id": KEY, "keyring_directory": directory}))
            with self.subTest(directory=directory):
                if isinstance(directory, str) and directory.strip() and "\0" not in directory:
                    with patch("pathlib.Path.resolve", side_effect=AssertionError("accessed private keyring")):
                        self.assertEqual(signing.keyring_directory(self.root), self.root / directory)
                else:
                    with self.assertRaisesRegex(ValueError, "keyring_directory"):
                        signing.keyring_directory(self.root)

    @unittest.skipUnless(shutil.which("gpg") and shutil.which("gpgconf"), "GnuPG tools unavailable")
    def test_real_detached_signature_in_configured_throwaway_keyring(self):
        # A short path keeps GnuPG's Unix socket below sockaddr_un's limit.
        # No owner keyring, ambient keyring, network or published artifact.
        with tempfile.TemporaryDirectory(prefix="ciuki-gpg-") as temporary:
            keyring = Path(temporary)
            keyring.chmod(0o700)
            # GnuPG needs an agent socket even for an unprotected test key.
            # Sandboxed runs may deny bind(); do not turn other GPG failures
            # into skips. The same test runs fully on the lead's host.
            with socket.socket(socket.AF_UNIX) as probe:
                try:
                    probe.bind(str(keyring / "socket-probe"))
                except PermissionError as error:
                    self.skipTest(f"GnuPG agent Unix socket denied by sandbox: {error}")
            try:
                args = ["gpg", "--homedir", str(keyring), "--batch", "--pinentry-mode", "loopback", "--passphrase", ""]
                subprocess.run([*args, "--quick-generate-key", "CiukiOS disposable host test", "rsa2048", "sign", "1d"],
                               check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, stdin=subprocess.DEVNULL)
                result = subprocess.run([*args, "--with-colons", "--list-secret-keys"], check=True,
                                        capture_output=True, text=True, stdin=subprocess.DEVNULL)
                key = next(line.split(":")[9] for line in result.stdout.splitlines() if line.startswith("fpr:"))
                (self.root / "config").mkdir()
                (self.root / "config/release-signing.json").write_text(json.dumps(
                    {"schema_version": 1, "key_id": key, "keyring_directory": str(keyring)}))
                directory = signing.keyring_directory(self.root)
                # --homedir must override GNUPGHOME, for sign and verify alike.
                ambient = self.root / "must-not-be-created"
                with patch.dict(os.environ, {"GNUPGHOME": str(ambient)}):
                    signing.sign(self.sums, signing.key_id(self.root), keyring_directory=directory)
                    self.assertTrue(self.asc.read_text().startswith("-----BEGIN PGP SIGNATURE-----"))
                    signing.verify(self.sums, key, keyring_directory=directory)
                    with self.assertRaisesRegex(ValueError, "configured key"):
                        signing.verify(self.sums, KEY, keyring_directory=directory)
                    self.sums.write_text("tampered checksums\n")
                    with self.assertRaises(subprocess.CalledProcessError):
                        signing.verify(self.sums, key, keyring_directory=directory)
                self.assertFalse(ambient.exists())
            finally:
                subprocess.run(["gpgconf", "--homedir", str(keyring), "--kill", "gpg-agent"],
                               check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)


if __name__ == "__main__":
    unittest.main()
