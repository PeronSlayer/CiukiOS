"""fx-isopkg: keyless previews and fail-closed detached signature handling."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock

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

    def test_keyless_preview_never_calls_gpg_or_creates_signature(self):
        run = Mock(side_effect=AssertionError("preview used GnuPG"))
        step = signing.sign(self.sums, None, True, run)
        self.assertEqual(step["status"], "planned")
        self.assertIn("--detach-sign", step["command"])
        self.assertIn("--armor", step["command"])
        run.assert_not_called()
        self.assertFalse(self.asc.exists())

    def test_publication_requires_key_even_with_stale_signature(self):
        self.asc.write_text("stale")
        with self.assertRaisesRegex(ValueError, "publication requires"):
            signing.sign(self.sums, None, run=Mock())
        with self.assertRaisesRegex(ValueError, "unsigned"):
            signing.verify(self.sums, None, Mock())

    def test_signing_uses_configured_key_and_explicit_data_for_verification(self):
        calls = []
        def run(args, **kw):
            calls.append(args)
            if "--detach-sign" in args:
                self.asc.write_text("fixture signature")
            return subprocess.CompletedProcess(args, 0, stdout=f"[GNUPG:] VALIDSIG {KEY} 2026-01-01 1 0 4 0 1 10 00 {KEY}\n")
        signing.sign(self.sums, KEY, run=run)
        self.assertEqual(calls[0], signing.signing_command(self.sums, KEY))
        self.assertEqual(calls[1][-3:], ["--verify", str(self.asc), str(self.sums)])

    def test_failure_removes_stale_or_partial_signature(self):
        self.asc.write_text("stale")
        def run(args, **kw):
            self.asc.write_text("partial")
            raise subprocess.CalledProcessError(2, args)
        with self.assertRaises(subprocess.CalledProcessError):
            signing.sign(self.sums, KEY, run=run)
        self.assertFalse(self.asc.exists())

    def test_wrong_signer_and_bad_signature_refused(self):
        self.asc.write_text("fixture")
        run = Mock(return_value=subprocess.CompletedProcess([], 0, stdout="[GNUPG:] VALIDSIG " + "CD" * 20))
        with self.assertRaisesRegex(ValueError, "configured key"):
            signing.verify(self.sums, KEY, run)
        run.side_effect = subprocess.CalledProcessError(1, ["gpg"])
        with self.assertRaises(subprocess.CalledProcessError):
            signing.verify(self.sums, KEY, run)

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


if __name__ == "__main__":
    unittest.main()
