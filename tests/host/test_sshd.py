"""fx-ota ssh: host checks of the SSH lane (no QEMU, no image).

- the port layer unit tests (tests/host/sshd/port_test.c): line discipline,
  argument splitting, LAN peer rule, scp fnmatch, the kernel's trial.cfg
  parser (these fail on the old tree: the header has no system_ssh_parse);
- the pinned Dropbear archive and the port patch apply cleanly to it;
- the kernel role table, the supervisor hook, the power route and the
  display capture devctl exist (static checks of the sources);
- scripts/ciuki_ssh_setup.py writes authorized_keys and trial.cfg into a
  staging tree from public keys only and refuses a private key.
SPDX-License-Identifier: GPL-2.0-only"""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/host"
PIN = json.loads((ROOT / "config/dropbear.json").read_text())


class PortLayer(unittest.TestCase):
    def test_port_unit_tests(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "sshd_port_test"
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-I", str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/sshd/port_test.c"), str(ROOT / "apps/sshd/shell/line.c"),
                        str(ROOT / "apps/sshd/port/ciuki_peer.c"), str(ROOT / "apps/sshd/port/ciuki_scp_compat.c"),
                        "-o", str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("PASS", result.stdout)


class DropbearPin(unittest.TestCase):
    def test_pin_record(self):
        self.assertEqual(PIN["version"], "2026.94")
        self.assertRegex(PIN["sha256"], r"^[0-9a-f]{64}$")
        self.assertTrue(PIN["url"].startswith("https://matt.ucc.asn.au/dropbear/releases/"))

    def test_patch_applies_to_pristine_sources(self):
        archive = ROOT / PIN["archive"]
        if not archive.is_file():
            self.skipTest("pinned Dropbear archive not downloaded")
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), PIN["sha256"])
        patches = sorted((ROOT / "apps/sshd/patches").glob("*.patch"))
        self.assertTrue(patches)
        with tempfile.TemporaryDirectory(prefix="dropbear-patch-", dir=OUT if OUT.is_dir() else None) as tmp:
            with tarfile.open(archive) as stream:
                members = [m for m in stream.getmembers() if m.name.split("/")[1:2] == ["src"] and m.isfile()]
                stream.extractall(tmp, members=members, filter="data")
            folder = Path(tmp) / f"dropbear-{PIN['version']}"
            for patch in patches:
                subprocess.run(["patch", "--batch", "--fuzz=0", "--dry-run", "-p1", "-i", str(patch)], cwd=folder,
                               check=True, stdout=subprocess.DEVNULL)
            # Every hunk is guarded: the upstream behaviour stays for other hosts.
            text = patches[0].read_text()
            self.assertGreaterEqual(text.count("__CIUKIOS__"), 12)
            for name in ("svr-main.c", "svr-chansession.c", "svr-auth.c", "svr-authpubkey.c", "svr-runopts.c",
                         "svr-session.c", "common-session.c"):
                self.assertIn(f"+++ b/src/{name}", text)

    def test_local_options(self):
        text = (ROOT / "apps/sshd/port/localoptions.h").read_text()
        self.assertIn("#define DROPBEAR_SVR_PASSWORD_AUTH 0", text)
        self.assertIn("#define DROPBEAR_SVR_PUBKEY_AUTH 1", text)
        self.assertIn("#define DROPBEAR_ED25519 1", text)
        self.assertIn("#define DROPBEAR_SVR_LOCALTCPFWD 0", text)
        self.assertIn("#define DROPBEAR_X11FWD 0", text)
        self.assertIn("#define LOG_COMMANDS 1", text)
        self.assertIn('"/System/Security/SSH/dropbear_ed25519_host_key"', text)


class KernelHooks(unittest.TestCase):
    def test_role_and_capture_abi(self):
        abi = (ROOT / "src/kernel/include/ciuki/abi.h").read_text()
        self.assertIn("#define CIUKI_SECURITY_ROLE_SSHD 9u", abi)
        self.assertIn("#define DISPLAY_GET_CAPTURE 0x53540007u", abi)
        self.assertIn("struct ciuki_display_capture {", abi)
        rows = (ROOT / "tests/host/abi_layout_test.c").read_text()
        self.assertIn('"constant.CIUKI_SECURITY_ROLE_SSHD"', rows)
        self.assertIn('"sizeof.ciuki_display_capture"', rows)

    def test_role_image_supervisor_power_capture(self):
        security = (ROOT / "src/kernel/proc/security.c").read_text()
        self.assertIn('"/System/Services/sshd"', security)
        self.assertIn("bool security_sshd_lineage(const struct process *p)", security)
        self.assertIn("role_generations[CIUKI_SECURITY_ROLE_SSHD+1]", security)
        supervisor = (ROOT / "src/kernel/proc/supervisor.c").read_text()
        self.assertIn("trusted_roles[CIUKI_SECURITY_ROLE_SSHD+1]", supervisor)
        self.assertIn("supervisor_spawn_security_role(CIUKI_SECURITY_ROLE_SSHD", supervisor)
        self.assertIn("system_ssh_enabled()", supervisor)
        power = (ROOT / "src/kernel/core/power.c").read_text()
        self.assertIn("security_sshd_lineage(caller)", power)
        files = (ROOT / "src/kernel/proc/syscalls_file.c").read_text()
        self.assertIn("DISPLAY_GET_CAPTURE", files)
        self.assertIn("security_sshd_lineage(p)", files)
        present = (ROOT / "src/kernel/core/display_present.c").read_text()
        self.assertIn("int display_capture_system(struct process *p, uint32_t record)", present)
        settings = (ROOT / "src/kernel/core/system_settings.c").read_text()
        self.assertIn('trial.cfg', settings)
        self.assertIn('"ssh=1"', settings)

    def test_builders_registered(self):
        self.assertIn("apps/sshd/build_sshd.py", (ROOT / "apps/build_apps.py").read_text())
        self.assertIn("apps/sshd/build_sshd.py", (ROOT / "scripts/build_image.py").read_text())


class SetupScript(unittest.TestCase):
    def run_setup(self, *args, keys):
        with tempfile.TemporaryDirectory(prefix="ciuki-ssh-setup-") as tmp:
            stage = Path(tmp) / "stage"
            key_args = []
            for name, text in keys.items():
                p = Path(tmp) / name
                p.write_text(text)
                key_args += ["--key", str(p)]
            result = subprocess.run([sys.executable, str(ROOT / "scripts/ciuki_ssh_setup.py"), "--stage", str(stage),
                                     *key_args, *args], capture_output=True, text=True)
            files = {str(p.relative_to(stage)): p.read_text() for p in stage.rglob("*") if p.is_file()}
            return result, files

    def test_writes_keys_and_trial_cfg(self):
        key = ("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIGxpZ2h0d2VpZ2h0IGtleSBmb3IgdGVzdGluZyBvbmx5ICAgICA= owner@test")
        result, files = self.run_setup("--trial-cfg", "update_confirm=manual", keys={"owner.pub": key})
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(files["System/Settings/SSH/CiukiAdministrator/authorized_keys"], key + "\n")
        cfg = files["System/Settings/trial.cfg"].splitlines()
        self.assertIn("ssh=1", cfg)
        self.assertIn("trial=1", cfg)
        self.assertIn("update_confirm=manual", cfg)
        self.assertIn("SHA256:", result.stdout)

    def test_refuses_private_key(self):
        result, files = self.run_setup(keys={"owner": "-----BEGIN OPENSSH PRIVATE KEY-----\nabc\n-----END OPENSSH PRIVATE KEY-----\n"})
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(files)

    def test_merges_existing_trial_cfg(self):
        sys.path.insert(0, str(ROOT / "scripts"))
        import ciuki_ssh_setup
        merged = ciuki_ssh_setup.merge_trial("# comment\nssh=0\nfatal_restart_seconds=30\n", {"ssh": "1", "trial": "1"})
        self.assertEqual(merged, "# comment\nssh=1\nfatal_restart_seconds=30\ntrial=1\n")


if __name__ == "__main__":
    unittest.main()
