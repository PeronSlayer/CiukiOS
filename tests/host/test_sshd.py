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
    def test_log_text_read_boundaries(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "sshd_log_text_test"
        include = OUT / "sshd-log-include"
        (include / "ciuki").mkdir(parents=True, exist_ok=True)
        for name in ("devices.h", "net.h", "recovery.h"):
            shutil.copyfile(ROOT / "sdk/sysroot-overlay/include/ciuki" / name, include / "ciuki" / name)
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-D_POSIX_C_SOURCE=200809L", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", str(include), "-I", str(ROOT / "src/kernel/include"),
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        str(ROOT / "tests/host/sshd/log_text_test.c"), str(ROOT / "apps/sshd/shell/logs.c"),
                        "-o", str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS SSH log UTF-8", result.stdout)

    def test_status_base(self):
        """fx-updatedist round 8: ciuki-status says base=busy when the kernel's READ answers EBUSY, base=unknown only
        when BASE.TXT is absent, base=unreadable for other errors."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "sshd_status_test"
        include = OUT / "sshd-log-include"
        (include / "ciuki").mkdir(parents=True, exist_ok=True)
        for name in ("devices.h", "net.h", "recovery.h"):
            shutil.copyfile(ROOT / "sdk/sysroot-overlay/include/ciuki" / name, include / "ciuki" / name)
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-D_POSIX_C_SOURCE=200809L", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", str(include), "-I", str(ROOT / "src/kernel/include"),
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        str(ROOT / "tests/host/sshd/status_test.c"), str(ROOT / "apps/sshd/shell/logs.c"),
                        str(ROOT / "src/kernel/lib/sha256.c"), "-o", str(binary)], check=True, env={**os.environ, "TMPDIR": str(OUT)})
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS fx-updatedist round 8 ciuki-status", result.stdout)

    def test_boot_log_segments(self):
        """fx-t23logs D2: ciuki-logs boot reads BOOT.LOG and its segments in order."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "sshd_boot_segments_test"
        include = OUT / "sshd-log-include"
        (include / "ciuki").mkdir(parents=True, exist_ok=True)
        for name in ("devices.h", "net.h", "recovery.h"):
            shutil.copyfile(ROOT / "sdk/sysroot-overlay/include/ciuki" / name, include / "ciuki" / name)
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-D_POSIX_C_SOURCE=200809L", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", str(include), "-I", str(ROOT / "src/kernel/include"),
                        "-include", str(ROOT / "tests/host/desktop/replay_base.h"),
                        "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        str(ROOT / "tests/host/sshd/boot_segments_test.c"), str(ROOT / "apps/sshd/shell/logs.c"),
                        "-o", str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS fx-t23logs D2 ciuki-logs", result.stdout)

    def test_spawn_session_refusals(self):
        """fx-sshfix L2/L3: ciuki_spawn.c against a scripted kernel: sessionless
        only on an old kernel, refusals reported, ESRCH retried in a fresh
        session, no process for a refusal, no descriptor leak."""
        OUT.mkdir(parents=True, exist_ok=True)
        include = OUT / "sshd-spawn-include"
        (include / "ciuki").mkdir(parents=True, exist_ok=True)
        for name in ("security.h", "spawn.h"):
            shutil.copyfile(ROOT / "sdk/sysroot-overlay/include/ciuki" / name, include / "ciuki" / name)
        (include / "ciuki/runtime.h").write_text("#ifndef CIUKI_RUNTIME_H\n#define CIUKI_RUNTIME_H\n"
                                                 "#include <ciuki/abi.h>\n#include <stdint.h>\n#endif\n")
        binary = OUT / "sshd_spawn_test"
        # The port passes 32-bit record addresses: a non-PIE binary whose
        # test thread runs on a MAP_32BIT stack (spawn_test.c). CiukiOS's
        # O_* values in abi.h differ from the host's: the port uses none.
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
                        "-D_GNU_SOURCE", "-fno-pie", "-no-pie", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                        "-I", str(include), "-I", str(ROOT / "src/kernel/include"),
                        "-idirafter", str(ROOT / "sdk/sysroot-overlay/include"),
                        str(ROOT / "tests/host/sshd/spawn_test.c"), "-o", str(binary), "-lpthread"], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS sshd spawn:", result.stdout)

    def test_port_unit_tests(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "sshd_port_test"
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-I", str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/sshd/port_test.c"), str(ROOT / "apps/sshd/shell/line.c"),
                        str(ROOT / "apps/sshd/shell/paths.c"), str(ROOT / "apps/sshd/port/ciuki_text.c"),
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
                         "svr-session.c", "common-session.c", "sysoptions.h", "runopts.h"):
                self.assertIn(f"+++ b/src/{name}", text)
            # review items 3-5: connection guard, session cap, crash-safe host key at start
            self.assertIn("ciuki_ssh_connection_allowed(childsock", text)
            self.assertIn("CIUKI_SSH_SESSIONS_MAX", text)
            self.assertIn("ciuki_hostkey_prepare();", text)
            self.assertIn('"%s.new", filename', text)
            self.assertIn("fsync(fd)", text)
            self.assertIn("#ifndef MAX_CHANNELS", text)
            self.assertIn("ciuki_ssh_authorized_keys_path(ses.authstate.pw_uid", text)
            # fx-q3stab: a shell that cannot be started is reported to the client
            # (reason on stderr, exit status 127), not a bare channel failure.
            self.assertIn("return ciuki_command_failed(channel, chansess, error, pty);", text)
            self.assertIn("chansess->exit.exitstatus = 127;", text)
            self.assertIn("channel->errfd = fds[0];", text)

    def test_child_path_is_generated_by_kernel(self):
        patch = (ROOT / "apps/sshd/patches/0001-ciukios-port.patch").read_text()
        child = patch.split('+static void ciuki_child_environment(')[1].split('\n+}\n')[0]
        self.assertNotIn('addnewvar("PATH", DEFAULT_PATH)', child)
        self.assertIn('PATH is generated by the kernel', child)

    def test_local_options(self):
        text = (ROOT / "apps/sshd/port/localoptions.h").read_text()
        self.assertIn("#define DROPBEAR_SVR_PASSWORD_AUTH 0", text)
        self.assertIn("#define DROPBEAR_SVR_PUBKEY_AUTH 1", text)
        self.assertIn("#define DROPBEAR_ED25519 1", text)
        self.assertIn("#define DROPBEAR_SVR_LOCALTCPFWD 0", text)
        self.assertIn("#define DROPBEAR_X11FWD 0", text)
        self.assertIn("#define LOG_COMMANDS 1", text)
        self.assertIn('"/System/Security/SSH/dropbear_ed25519_host_key"', text)
        # review: one host key type, bounded channels and pre-auth connections
        self.assertIn("#define DROPBEAR_RSA 0", text)
        self.assertIn("#define DROPBEAR_ECDSA 0", text)
        self.assertIn("#define MAX_CHANNELS 2", text)
        self.assertIn("#define MAX_UNAUTH_CLIENTS 2", text)
        self.assertNotIn("RSA public keys of clients are still accepted", text)

    def test_blank_password_key_only(self):
        """fx-accounts2: the real ciuki_auth.c lookup against the account
        service's own LOOKUP decoder and public encoder (protocol.c)."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "sshd_auth_test"
        accounts = [str(ROOT / "apps/accounts" / f"{n}.c") for n in ("protocol", "codec", "crypto", "auth")]
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-macro-redefined",
                        "-D_POSIX_C_SOURCE=200809L", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                        "-I", str(ROOT / "apps/accounts"), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                        str(ROOT / "tests/host/sshd/auth_test.c"), str(ROOT / "apps/sshd/port/ciuki_auth.c"), *accounts,
                        str(ROOT / "src/kernel/lib/sha256.c"), "-o", str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS SSH account lookup fx-accounts2", result.stdout)
        # Key-only server (DROPBEAR_SVR_PASSWORD_AUTH 0): a blank account password grants nothing remotely.
        self.assertIn("#define DROPBEAR_SVR_PASSWORD_AUTH 0", (ROOT / "apps/sshd/port/localoptions.h").read_text())

    def test_administrators_only(self):
        auth = (ROOT / "apps/sshd/port/ciuki_auth.c").read_text()
        self.assertIn("flags = rd32(reply + 24)", auth)
        self.assertIn("out->admin = groups == 3u;", auth)
        self.assertIn("if (!(flags & 1u) || groups != 3u) return ENOENT;", auth)
        self.assertIn('"/System/Settings/SSH/u%08x/authorized_keys"', auth)
        main = (ROOT / "apps/sshd/shell/main.c").read_text()
        self.assertIn("administrator account required", main)
        self.assertNotIn("--standard-account", (ROOT / "scripts/ciuki_ssh_setup.py").read_text())
        # re-review B: the shell refuses to run as SYSTEM (the kernel's policy must apply)
        self.assertIn("ciuki_security_self(&self)", main)
        self.assertIn("self.uid != CIUKI_UID_SYSTEM", main)

    def test_tools_live_in_windows_command(self):
        """Lead decision 2026-11-09 (Windows 98 model): scp and ciuki-shell are
        command-line tools in C:\\WINDOWS\\COMMAND (the image's spelling), not
        Start menu rows; the shell looks there first, then in /Programs."""
        build = (ROOT / "apps/sshd/build_sshd.py").read_text()
        self.assertIn('SCP_PATH = "/WINDOWS/COMMAND/scp"', build)
        self.assertIn('SHELL_PATH = "/WINDOWS/COMMAND/ciuki-shell"', build)
        self.assertNotIn('"/Programs', build)
        self.assertNotIn('"/Windows/Command', build)
        self.assertIn('"/WINDOWS/COMMAND/ciuki-shell"', (ROOT / "apps/sshd/port/ciuki_auth.c").read_text())
        self.assertIn('#define SHELL_COMMAND_DIR "/WINDOWS/COMMAND"', (ROOT / "apps/sshd/shell/shell.h").read_text())
        self.assertIn('static const char *const folders[] = {SHELL_COMMAND_DIR, "/Programs"};',
                      (ROOT / "apps/sshd/shell/run.c").read_text())
        self.assertIn("No network access in a remote session", (ROOT / "apps/sshd/shell/builtins.c").read_text())

    def test_session_runs_the_command_prompt(self):
        """fx-sshcmd: ciuki-shell keeps the commands the trial scripts parse and
        hands every other line to the command interpreter (/WINDOWS/COMMAND/cmd,
        the Terminal's engine), one shared list in both directions."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / "sshd_remote_commands_test"
        subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        str(ROOT / "tests/host/sshd/remote_commands_test.c"), "-o", str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("remote commands: PASS", result.stdout)
        main = (ROOT / "apps/sshd/shell/main.c").read_text()
        self.assertIn("if (words && !ssh_remote_command(word, words)) {", main)
        self.assertIn("run_interpreter(&s, NULL)", main)
        self.assertIn("ciuki_spawn(SSH_CMD_PATH, argv, environ, fds, 3, 0)", main)
        # the security gate still runs first, for the prompt as for the built-ins
        self.assertLess(main.index("ciuki_security_self(&self)"), main.index("run_interpreter(&s, line)"))
        self.assertIn('IS("ciuki-help")', (ROOT / "apps/sshd/shell/builtins.c").read_text())
        console = (ROOT / "apps/terminal/console_main.c").read_text()
        self.assertIn("ssh_remote_command(word, words)", console)
        self.assertIn('"[sshd] shell user=%s peer=%s admin=%d %s"', console)
        deploy = (ROOT / "scripts/ciuki_deploy.py").read_text()
        for command in ("ciuki-update status", "ciuki-update confirm", 'default="ciuki-reboot"', 'default="ciuki-logs"', "ciuki-status"):
            self.assertIn(command, deploy)

    def test_failed_spawn_keeps_only_owned_ends(self):
        """Second re-review item 4: after a failed SPAWN_REMOTE only the child
        ends still in our table are closed; after a success none are."""
        spawn = (ROOT / "apps/sshd/port/ciuki_spawn.c").read_text()
        self.assertIn("static int still_ours(int fd) { return fcntl(fd, F_GETFD) >= 0; }", spawn)
        self.assertIn("if (child_ends[i] >= 0 && still_ours(child_ends[i])) close(child_ends[i]);", spawn)
        self.assertNotIn("close(in[0]); close(outp[1]);", spawn)
        kernel = (ROOT / "src/kernel/proc/spawn.c").read_text()
        body = kernel.split("int proc_spawn_remote(")[1].split("\nint ")[0]
        self.assertLess(body.index("prepare_image(op->child"), body.index("remote_descriptors(parent"))

    def test_session_runs_as_the_administrator(self):
        """Re-review B (fails on 853cc0aec): the session child is started with
        CIUKI_SECURITY_SPAWN_REMOTE under the authenticated uid, never with a
        plain ciuki_spawn in the SYSTEM lineage; logs come from call 99."""
        spawn = (ROOT / "apps/sshd/port/ciuki_spawn.c").read_text()
        self.assertIn("a.operation = CIUKI_SECURITY_SPAWN_REMOTE;", spawn)
        self.assertIn("cred->groups[0] = CIUKI_GID_ADMINISTRATORS; cred->groups[1] = CIUKI_GID_USERS;", spawn)
        # fx-sshcmd: each connection's REMOTE logon session (ssh-admin.md 5.7), sessionless fallback on an older kernel
        self.assertIn("a.operation = CIUKI_SECURITY_REMOTE_SESSION_CREATE;", spawn)
        self.assertIn("a.session_id = (uint32_t)session;", spawn)
        # fx-sshfix L3: the sessionless fallback only when the kernel lacks the operations (QUERY probe)
        self.assertIn("if ((error == EINVAL || error == ENOSYS || error == EOPNOTSUPP) && !remote_sessions_known()) {", spawn)
        self.assertIn("n = ciuki_ssh_refusal_text(error, pty, text, sizeof(text));", (ROOT / "apps/sshd/patches/0001-ciukios-port.patch").read_text())
        shell = (ROOT / "apps/sshd/shell/main.c").read_text()
        self.assertIn("(!self.session_id || remote_session_member(&self))", shell)
        self.assertNotIn("ciuki_spawn(shell,", spawn)
        patch = (ROOT / "apps/sshd/patches/0001-ciukios-port.patch").read_text()
        self.assertIn("ses.authstate.pw_uid, &child)", patch)
        scp = (ROOT / "apps/sshd/patches/0002-ciukios-scp-names.patch").read_text()
        self.assertIn("+++ b/src/scp.c", scp)
        self.assertIn("if (!ciuki_scp_name_allowed(cp)) {", scp)
        logs = (ROOT / "apps/sshd/shell/logs.c").read_text()
        self.assertIn("ciuki_system_log_read(CIUKI_SYSTEM_LOG_MACHINE", logs)
        self.assertIn("ciuki_system_log_list(CIUKI_SYSTEM_LOG_MACHINE", logs)
        self.assertNotIn('opendir("/System/Logs")', logs)
        self.assertNotIn("open(path, O_RDONLY)", logs.split("static int print_log")[1])
        builtins = (ROOT / "apps/sshd/shell/builtins.c").read_text()
        # fx-sshchk item 8: scp is dispatched before the generic argument check (its path may be C:\x);
        # shell_scp_command converts it and applies the scp rules
        self.assertIn('if (IS("scp")) return shell_scp_command(s, argc, argv);', builtins)
        self.assertIn('if (IS("ciuki-run") && argc > 1 && shell_name_equal(argv[1], "scp")) return shell_scp_command(s, argc - 1, argv + 1);', builtins)
        self.assertIn("if (!s->admin) { shell_printf(s, _(\"%s: administrator account required\\n\"), argv[0]); return 126; }", builtins)
        self.assertIn("return shell_scp_command(s, n, argv);", (ROOT / "apps/sshd/shell/main.c").read_text())
        run = (ROOT / "apps/sshd/shell/run.c").read_text()
        self.assertIn("ciuki_security_process((uint32_t)pid, &cred) != 0 || cred.uid == CIUKI_UID_SYSTEM", run)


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
        self.assertIn("role_generations[CIUKI_SECURITY_ROLE_PRINT+1]", security)   # fx-pointprint c17: PRINT follows SSHD
        supervisor = (ROOT / "src/kernel/proc/supervisor.c").read_text()
        self.assertIn("trusted_roles[CIUKI_SECURITY_ROLE_PRINT+1]", supervisor)
        self.assertIn("supervisor_spawn_security_role(CIUKI_SECURITY_ROLE_SSHD", supervisor)
        self.assertIn("system_ssh_enabled()", supervisor)
        power = (ROOT / "src/kernel/core/power.c").read_text()
        self.assertIn("security_sshd_lineage(caller)", power)
        # re-review B: the kernel entry point, SSH lineage only, audited
        self.assertIn("#define CIUKI_SECURITY_SPAWN_REMOTE 16u", (ROOT / "src/kernel/include/ciuki/abi.h").read_text())
        self.assertIn('"constant.CIUKI_SECURITY_SPAWN_REMOTE"', (ROOT / "tests/host/abi_layout_test.c").read_text())
        self.assertIn('if (remote && !security_sshd_lineage(p)) { audit->why = "caller is not the SSH service"; return -EPERM; }', security)
        # second re-review: the kernel's own account check and one audit line per refusal
        self.assertIn("err = owner_system_account ? owner_system_account(c->uid, &groups, &flags) : -ENOENT;", security)
        self.assertIn('klog("[security] remote session refused: uid=%u by pid=%u error=%d: %s"', security)
        self.assertIn("int owner_system_account(uint32_t uid,uint32_t *groups,uint32_t *flags)",
                      (ROOT / "src/kernel/fs/owner_system.c").read_text())
        self.assertIn("!security_session_bootstrap(c->session_id)) return -EACCES;", (ROOT / "src/kernel/fs/sysvc.c").read_text())
        self.assertIn("static int remote_credential_template(const struct ciuki_credential *c)", security)
        spawn = (ROOT / "src/kernel/proc/spawn.c").read_text()
        self.assertIn("if (!security_sshd_lineage(parent) || !security_system(parent)) {", spawn)
        self.assertIn('"[security] remote session: uid=%u program=%s pid=%u by pid=%u"', spawn)
        self.assertIn("if ((err = security_remote_account(cred, why))) return err;", spawn)
        files = (ROOT / "src/kernel/proc/syscalls_file.c").read_text()
        self.assertIn("DISPLAY_GET_CAPTURE", files)
        self.assertIn("security_sshd_lineage(p)", files)
        present = (ROOT / "src/kernel/core/display_present.c").read_text()
        self.assertIn("int display_capture_system(struct process *p, uint32_t record)", present)
        # review item 6: banded capture, no frame-sized contiguous allocation
        self.assertIn("fbdev_capture_rows(f.generation,y,rows", present)
        # fx-gamesquit round 2: plus one page for an 8-bit scanout's DAC table
        self.assertIn("pmm_alloc_contig(band_pages+lut_page)", present)
        # re-review A: the band holds the 4-byte output, not the native bytes
        self.assertIn("unsigned band_rows=65536u/(f.width*4);", present)
        self.assertIn("unsigned band_bytes=band_rows*f.width*4;", present)
        self.assertIn("int fbdev_capture_rows(uint32_t generation, unsigned first, unsigned rows",
                      (ROOT / "src/kernel/drivers/fbdev.c").read_text())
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
        self.assertEqual(files["System/Settings/SSH/u000003e8/authorized_keys"], key + "\n")
        cfg = files["System/Settings/trial.cfg"].splitlines()
        self.assertIn("ssh=1", cfg)
        self.assertIn("trial=1", cfg)
        self.assertIn("update_confirm=manual", cfg)
        self.assertIn("SHA256:", result.stdout)

    def test_native_layout_settings(self):
        """img53L: on a native-layout image the keys and trial.cfg go to the
        physical CiukiOS/System/Settings, which the logical /System/Settings
        maps to; the kernel's early trial.cfg read takes it there too."""
        key = ("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIGxpZ2h0d2VpZ2h0IGtleSBmb3IgdGVzdGluZyBvbmx5ICAgICA= lead@test")
        result, files = self.run_setup("--layout", "1", keys={"lead.pub": key})
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(files["CiukiOS/System/Settings/SSH/u000003e8/authorized_keys"], key + "\n")
        self.assertIn("ssh=1", files["CiukiOS/System/Settings/trial.cfg"].splitlines())
        self.assertFalse([f for f in files if f.startswith("System/")])
        script = (ROOT / "scripts/ciuki_ssh_setup.py").read_text()
        self.assertIn('NATIVE_MARKER = "System/Update/NATIVE.LAY"', script)
        self.assertIn("layout = image_layout(image)", script)
        settings = (ROOT / "src/kernel/core/system_settings.c").read_text()
        # fx-folderids: both spellings come from the folder-ID table (the marker's folder is UPDATE, the
        # pinned anchor, always its physical spelling; the settings folder by the marker's verdict).
        self.assertIn('nl_name_machine_path(FOLDER_ID_UPDATE, false)', settings)
        self.assertIn('"NATIVE.LAY"', settings)
        self.assertIn('nl_name_machine_path(FOLDER_ID_SETTINGS, native)', settings)
        self.assertIn('read_machine_setting("trial.cfg")', settings)
        self.assertNotIn('read_setting("C:\\\\SYSTEM\\\\SETTINGS\\\\trial.cfg")', settings)

    def test_refuses_rsa_and_non_admin_uid(self):
        rsa = "ssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAAAgQC7dGVzdA== x@y"
        result, files = self.run_setup(keys={"rsa.pub": rsa})
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("ssh-ed25519", result.stderr)
        self.assertFalse(files)
        key = ("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIGxpZ2h0d2VpZ2h0IGtleSBmb3IgdGVzdGluZyBvbmx5ICAgICA= owner@test")
        result, files = self.run_setup("--account-uid", "501", keys={"owner.pub": key})
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(files)

    def test_refuses_private_key(self):
        result, files = self.run_setup(keys={"owner": "-----BEGIN OPENSSH PRIVATE KEY-----\nabc\n-----END OPENSSH PRIVATE KEY-----\n"})
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(files)

    def test_merges_existing_trial_cfg(self):
        sys.path.insert(0, str(ROOT / "scripts"))
        import ciuki_ssh_setup
        merged = ciuki_ssh_setup.merge_trial("# comment\nssh=0\nfatal_restart_seconds=30\n", {"ssh": "1", "trial": "1"})
        self.assertEqual(merged, "# comment\nssh=1\nfatal_restart_seconds=30\ntrial=1\n")

    def test_lead_trial_file_matches_the_c_regressions(self):
        """fx-ota-rt: the exact trial.cfg of the lead's img34 run (the script's
        output) is the literal parsed by update_test.c and port_test.c, so the
        update lane's parser and the SSH lane's parser see the same bytes."""
        key = ("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIGxpZ2h0d2VpZ2h0IGtleSBmb3IgdGVzdGluZyBvbmx5ICAgICA= lead@test")
        result, files = self.run_setup("--trial-cfg", "fatal_restart_seconds=60", "--trial-cfg", "boot_watchdog_seconds=300",
                                       "--trial-cfg", "update_confirm=desktop", keys={"lead.pub": key})
        self.assertEqual(result.returncode, 0, result.stderr)
        text = files["System/Settings/trial.cfg"]
        self.assertEqual(text, "ssh=1\ntrial=1\nfatal_restart_seconds=60\nboot_watchdog_seconds=300\nupdate_confirm=desktop\n")
        literal = text.replace("\n", "\\n")
        self.assertIn(f'"{literal}"', (ROOT / "tests/host/update/update_test.c").read_text())
        self.assertIn(f'"{literal}"', (ROOT / "tests/host/sshd/port_test.c").read_text())

    def test_refuses_keys_the_kernel_discards(self):
        key = ("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIGxpZ2h0d2VpZ2h0IGtleSBmb3IgdGVzdGluZyBvbmx5ICAgICA= owner@test")
        result, files = self.run_setup("--trial-cfg", "netlog_collector=192.168.1.10:514", keys={"owner.pub": key})
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("trial.cfg accepts only", result.stderr)
        self.assertFalse(files)


class SignalRuntime(unittest.TestCase):
    """fx-ota-rt (img34 QEMU: every session child logged "[sshd] Early exit:
    signal() error", the listener too when a child exited). The real SDK libc
    (signals.c, socket.c, time.c) against the real kernel sigaction
    (syscalls_signal.c) with Dropbear's commonsetup()/sigchld_handler() code:
    the listener, a re-exec'd child with fresh actions, the re-arm from inside
    the handler, select/nanosleep/SO_RCVTIMEO/bind with the non-POSIX words of
    the records left as the caller's bytes. Fails on the old libc (EINVAL)."""

    def test_signal_runtime(self):
        sysroot = ROOT / "build/tools/ciuki-sdk/sysroot/include"
        if not (sysroot / "sys/reent.h").is_file():
            self.skipTest("Ciuki SDK not installed (build/tools/ciuki-sdk)")
        out = OUT / "sshd-signal-runtime"
        out.mkdir(parents=True, exist_ok=True)
        resource = subprocess.run(["clang", "-print-resource-dir"], capture_output=True, text=True, check=True).stdout.strip()
        common = ["-m32", "-std=c17", "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-fno-pic", "-fno-pie", "-O1",
                  "-g", "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra", "-Werror"]
        sdk = [*common, "-Wno-unused-parameter", "-D_DEFAULT_SOURCE", "-D__DYNAMIC_REENT__", "-D__CIUKIOS__=1", "-nostdinc",
               "-isystem", str(ROOT / "sdk/sysroot-overlay/include"), "-isystem", str(sysroot),
               "-isystem", str(Path(resource) / "include")]
        kernel = [*common, "-I", str(ROOT / "src/kernel/include")]
        units = [(sdk, ROOT / "tests/host/sshd/signal_runtime_test.c"), (sdk, ROOT / "sdk/libciuki/signals.c"),
                 (sdk, ROOT / "sdk/libciuki/socket.c"), (sdk, ROOT / "sdk/libciuki/time.c"),
                 (kernel, ROOT / "src/kernel/proc/syscalls_signal.c"), (kernel, ROOT / "tests/host/sshd/signal_kernel_shim.c")]
        objects = []
        for flags, source in units:
            obj = out / (source.stem + ".o")
            subprocess.run(["clang", *flags, "-c", str(source), "-o", str(obj)], check=True)
            objects.append(str(obj))
        binary = out / "signal_runtime_test"
        subprocess.run(["clang", "-m32", "-nostdlib", "-static", "-fuse-ld=lld", "-Wl,--gc-sections", "-Wl,-e,_start",
                        "-o", str(binary), *objects], check=True)
        if os.environ.get("CIUKI_SKIP_H1") == "1" or os.environ.get("CIUKI_SKIP_I386") == "1":
            self.skipTest("i386 signal runtime: lead reruns outside sandbox")
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("signal_runtime_test: 0 failures PASS", result.stdout)

    def test_port_names_the_failing_call(self):
        """Every dropbear_exit after a failed system call on the port's path
        names the call and the errno (patch hunks, upstream text kept)."""
        patch = (ROOT / "apps/sshd/patches/0001-ciukios-port.patch").read_text()
        for text in ('"sigaction(SIGCHLD) error (errno %d: %s)"', '"sigaction(SIGCHLD) in handler error (errno %d: %s)"',
                     '"signal(SIGINT) error (errno %d: %s)"', '"signal(SIGTERM) error (errno %d: %s)"',
                     '"signal(SIGPIPE) error (errno %d: %s)"', '"signal(SIGSEGV) error (errno %d: %s)"',
                     '"sigaction(SIGCHLD) session error (errno %d: %s)"', '"Error in select (errno %d: %s)"',
                     '"Signal pipe failed (errno %d: %s)"', '"Listening socket error: select (errno %d: %s)"',
                     "Couldn't set nonblocking: F_GETFL fd %d (errno %d: %s)", "Couldn't set nonblocking: F_SETFL fd %d (errno %d: %s)",
                     '"Failure reading random device %s (errno %d: %s)"', "Couldn't read or generate hostkey %s (errno %d: %s)",
                     '"environ error: putenv %s (errno %d: %s)"'):
            self.assertIn(text, patch)
        for name in ("svr-main.c", "common-session.c", "dbutil.c", "dbrandom.c", "svr-kex.c", "svr-chansession.c"):
            self.assertIn(f"+++ b/src/{name}", patch)
        # SA_NOCLDSTOP is the SDK's now; the port's fallback stays for an old SDK.
        self.assertIn("#define SA_NOCLDSTOP 1", (ROOT / "sdk/sysroot-overlay/include/sys/signal.h").read_text())
        signals = (ROOT / "sdk/libciuki/signals.c").read_text()
        self.assertIn("wire.reserved=0;", signals)
        self.assertNotIn("copy=*a;copy.sa_restorer", signals)
        self.assertNotIn("timeout->reserved", (ROOT / "sdk/libciuki/socket.c").read_text())
        self.assertNotIn("deadline->reserved", (ROOT / "sdk/libpthread/pthread.c").read_text())


class ScpReadError(unittest.TestCase):
    """fx-cdread: Dropbear's scp sender after a failed read.

    T23 boot 63 (2026-11-23): the StarCraft CD left the drive 343 MB into
    `scp -O ...:/mnt/d/INSTALL.EXE`; the copy kept its 625,753,278 bytes with
    one 2048-byte sector repeated from byte 359,497,728 to the end. The real
    scp.c (pinned archive + apps/sshd/patches) is built for the host with the
    port's config.h (no st_blksize: a 2048-byte buffer, as on CiukiOS) and run
    as `scp -f` with read() failing from a chosen offset (sshd/scp_read_fault.c).
    The SCP protocol has announced the length, so the sender still sends it,
    then the error status line (OpenSSH scp.c 1.278 source()): the bytes it
    could not read must be zeros, never the previous block."""

    SECTOR = 2048
    SECTORS = 40
    FAIL = 21

    @classmethod
    def setUpClass(cls):
        archive = ROOT / PIN["archive"]
        if not archive.is_file():
            raise unittest.SkipTest("pinned Dropbear archive not downloaded")
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            raise unittest.SkipTest("no host C compiler")
        OUT.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="scp-read-", dir=OUT)
        work = Path(cls.temp.name)
        cls.shim = work / "scp_read_fault.so"
        subprocess.run([cc, "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror",
                        str(ROOT / "tests/host/sshd/scp_read_fault.c"), "-o", str(cls.shim), "-ldl"],
                       check=True, capture_output=True)
        patches = sorted((ROOT / "apps/sshd/patches").glob("*.patch"))
        cls.fixed = cls.build(cc, archive, work / "fixed", patches)
        cls.before = cls.build(cc, archive, work / "before",
                               [p for p in patches if p.name != "0004-ciukios-scp-read-error.patch"])
        data = bytearray()
        for i in range(cls.SECTORS):
            data += bytes([i]) * 16 + hashlib.sha256(b"cdread%d" % i).digest() * 63 + bytes(16)
        data += b"tail-not-a-whole-sector"
        cls.data = bytes(data)
        cls.sample = work / "INSTALL.EXE"
        cls.sample.write_bytes(cls.data)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    @classmethod
    def build(cls, cc, archive, folder, patches):
        folder.mkdir()
        with tarfile.open(archive) as stream:
            wanted = ("src/", "libtomcrypt/src/headers/", "libtommath/")
            members = [m for m in stream.getmembers() if (m.isfile() or m.isdir()) and
                       "/".join(m.name.split("/")[1:]).startswith(wanted)]
            stream.extractall(folder, members=members, filter="data")
        tree = folder / f"dropbear-{PIN['version']}"
        for patch in patches:
            subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i", str(patch)], cwd=tree, check=True,
                           stdout=subprocess.DEVNULL)
        src = tree / "src"
        lines = []
        for line in (src / "default_options.h").read_text().splitlines():  # build_sshd.py source()
            stripped = line.lstrip()
            if stripped.startswith("#define ") and len(stripped.split()) >= 3:
                lines += [f"#ifndef {stripped.split()[1]}", line, "#endif"]
            else:
                lines.append(line)
        (src / "default_options_guard.h").write_text("\n".join(lines) + "\n")
        # The port's config.h, plus what glibc already has; still no
        # HAVE_STRUCT_STAT_ST_BLKSIZE, so allocbuf() keeps 2048 bytes.
        config = (ROOT / "apps/sshd/port/config.h").read_text().rstrip()
        assert config.endswith("#endif") and "HAVE_STRUCT_STAT_ST_BLKSIZE" not in config
        host = folder / "host"
        host.mkdir()
        (host / "config.h").write_text(config[:-len("#endif")] + "".join(
            f"#define {name} 1\n" for name in ("HAVE_STRUCT_SOCKADDR_STORAGE", "HAVE_STRUCT_IN6_ADDR",
                                               "HAVE_STRUCT_SOCKADDR_IN6", "HAVE_DECL_HTOLE64", "HAVE_GETUSERSHELL",
                                               "HAVE_DAEMON", "HAVE_BASENAME")) + "#endif\n")
        objects = []
        for name in ("scp", "progressmeter", "atomicio", "scpmisc", "compat", "dbctype"):  # build_sshd.py SCP
            obj = folder / f"{name}.o"
            subprocess.run([cc, "-O1", "-w", "-I", str(host), "-I", str(ROOT / "apps/sshd/port"), "-I", str(src),
                            "-I", str(tree / "libtomcrypt/src/headers"), "-I", str(tree / "libtommath"),
                            "-DLOCALOPTIONS_H_EXISTS", "-c", str(src / f"{name}.c"), "-o", str(obj)],
                           check=True, capture_output=True)
            objects.append(str(obj))
        binary = folder / "scp"
        subprocess.run([cc, *objects, "-o", str(binary)], check=True, capture_output=True)
        return binary

    def send(self, binary, fail_at=None, mode=None):
        env = dict(os.environ)
        env.pop("CDREAD_FAIL_AT", None); env.pop("CDREAD_FAIL_MODE", None)
        if fail_at is not None:
            env.update(LD_PRELOAD=str(self.shim), CDREAD_FAIL_AT=str(fail_at))
            if mode:
                env["CDREAD_FAIL_MODE"] = mode
        # The client's three acknowledgements: start, after "C...", after the data.
        result = subprocess.run([str(binary), "-f", str(self.sample)], input=b"\0\0\0", capture_output=True,
                                env=env, cwd=self.sample.parent, timeout=60)
        header, rest = result.stdout.split(b"\n", 1)
        fields = header.split(b" ")
        self.assertEqual(fields[0], b"C0644")
        self.assertEqual(int(fields[1]), len(self.data))
        self.assertEqual(fields[2], b"INSTALL.EXE")
        return result.returncode, rest[:len(self.data)], rest[len(self.data):]

    def test_complete_read_is_byte_exact(self):
        code, body, status = self.send(self.fixed)
        self.assertEqual((code, status), (0, b"\0"))
        self.assertEqual(body, self.data)

    def test_old_sender_repeats_the_last_block(self):
        """The T23 shape: the block before the failure, again and again."""
        code, body, status = self.send(self.before, self.FAIL * self.SECTOR)
        self.assertEqual(code, 1)
        self.assertTrue(status.startswith(b"\x01scp: ") and b"Input/output error" in status, status)
        cut = self.FAIL * self.SECTOR
        self.assertEqual(body[:cut], self.data[:cut])
        last = self.data[cut - self.SECTOR:cut]
        for k in range(self.FAIL, self.SECTORS):
            self.assertEqual(body[k * self.SECTOR:(k + 1) * self.SECTOR], last)

    def test_read_error_sends_zeros_then_the_error(self):
        # A fault at a block start, inside a block, at the first block and
        # at the short last block.
        for at in (self.FAIL * self.SECTOR, self.FAIL * self.SECTOR + 1000, 0, self.SECTORS * self.SECTOR):
            for mode, text in ((None, b"Input/output error"), ("noerrno", b"Input/output error"),
                               ("eof", b"Broken pipe")):
                with self.subTest(at=at, mode=mode):
                    code, body, status = self.send(self.fixed, at, mode)
                    self.assertEqual(code, 1)
                    self.assertTrue(status.startswith(b"\x01scp: ") and text in status, status)
                    # One read() per 2048-byte block: a block that starts before
                    # the fault point is read whole; every later byte is zero.
                    kept = -(-at // self.SECTOR) * self.SECTOR
                    self.assertEqual(body[:kept], self.data[:kept])
                    self.assertEqual(body[kept:], bytes(len(self.data) - kept))

    def test_patch_records_the_failure_on_ciukios(self):
        patch = (ROOT / "apps/sshd/patches/0004-ciukios-scp-read-error.patch").read_text()
        self.assertIn("+\t\t\t\t\tmemset(bp->buf + result, 0, amt - result);", patch)
        self.assertIn("+\t\t\t\tmemset(bp->buf, 0, amt);", patch)
        self.assertIn("+\t\t\t\t\thaderr = errno ? errno : EIO;", patch)
        self.assertIn("+#ifdef __CIUKIOS__", patch)
        self.assertIn("scp read failed file=%s offset=%lld size=%lld zero_filled=%lld error=%d", patch)
        self.assertIn("ciuki_ssh_log_line(3, line);", patch)
        # scp links the port log (build_sshd.py SCP link list).
        self.assertIn('by_name["port_ciuki_log.o"]', (ROOT / "apps/sshd/build_sshd.py").read_text())


if __name__ == "__main__":
    unittest.main()
