#!/usr/bin/env python3
"""fx-ota: one-command trial cycle from the development PC (docs/design/
ciukios-update.md section 8, directive fx-ota "Autonomous operation").

  ciuki_deploy.py --host 192.168.1.23 [--user CiukiUser] [--key legacy/local/ssh/lead_ed25519]
                  [--base legacy/local/deploy/installed-manifest.json | build/f0/build-manifest.json | ciukios.img]
                  [--image build/f0/ciukios.img] [--package X.cup] [--remote-dir /Documents/Updates]
                  [--reboot-command ciuki-reboot] [--logs-command ciuki-logs] [--timeout 600] [--no-confirm]

Steps, each logged to the deployment journal legacy/local/deploy/journal.jsonl:
  1. build the package from the canonical build (scripts/make_update.py build)
     against the installed base (default: the manifest this script saved at
     the previous successful deployment; the first time pass --base);
  2. scp it to <remote-dir> and run `ciuki-update stage <package>` over ssh;
  3. reboot (the SSH lane's reboot command), wait for SSH to return;
  4. read `ciuki-update status`: identity= must be the package's target
     identity and state= must not be fallback; `ciuki-update confirm` unless
     --no-confirm (update_confirm=manual holds the Last Known Good decision
     for this script);
  5. collect the boot logs (`ciuki-logs` and the netlog files of
     legacy/local/physical/<identity>/net/) into
     legacy/local/physical/<identity>/deploy-<timestamp>/;
  6. one line: "deploy OK identity=<hex> ..." or "deploy FAILED ...".
Plain `ssh`/`scp` commands only (OpenSSH client on the PC); the server is the
SSH lane's Dropbear with the lead key installed by the trial configuration.
"""
# SPDX-License-Identifier: GPL-2.0-only
from __future__ import annotations

import argparse
import datetime as dt
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEPLOY_DIR = ROOT / "legacy/local/deploy"
JOURNAL = DEPLOY_DIR / "journal.jsonl"
INSTALLED = DEPLOY_DIR / "installed-manifest.json"
PHYSICAL = ROOT / "legacy/local/physical"
sys.path.insert(0, str(ROOT / "scripts"))
import make_update  # noqa: E402


class Deploy:
    def __init__(self, args):
        self.args = args
        self.start = dt.datetime.now(dt.timezone.utc)
        self.record = {"started": self.start.isoformat(timespec="seconds"), "host": args.host, "steps": []}
        DEPLOY_DIR.mkdir(parents=True, exist_ok=True)

    def step(self, name, **fields):
        fields["time"] = dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds")
        self.record["steps"].append({"step": name, **fields})
        print(f"[deploy] {name}: " + " ".join(f"{k}={v}" for k, v in fields.items() if k != "time"), flush=True)

    def ssh_base(self):
        a = self.args
        opts = ["-o", "BatchMode=yes", "-o", "ConnectTimeout=10", "-o", "StrictHostKeyChecking=accept-new",
                "-o", f"UserKnownHostsFile={DEPLOY_DIR / 'known_hosts'}"]
        if a.key:
            opts += ["-i", a.key]
        if a.port:
            opts += ["-p", str(a.port)]
        return opts

    def ssh(self, command, timeout=120, check=True):
        a = self.args
        cmd = ["ssh", *self.ssh_base(), f"{a.user}@{a.host}", command]
        return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, check=check)

    def scp(self, local: Path, remote: str):
        a = self.args
        opts = [o if o != "-p" else "-P" for o in self.ssh_base()]
        subprocess.run(["scp", "-O", *opts, str(local), f"{a.user}@{a.host}:{remote}"], check=True, timeout=self.args.timeout)

    def wait_ssh(self, want_down_first: bool, timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        seen_down = not want_down_first
        while time.monotonic() < deadline:
            try:
                r = self.ssh("ciuki-status", timeout=15, check=False)  # the remote shell has no echo
                up = r.returncode == 0 and "identity=" in r.stdout
            except subprocess.TimeoutExpired:
                up = False
            if not up:
                seen_down = True
            elif seen_down:
                return True
            time.sleep(3)
        return False

    @staticmethod
    def parse_status(text: str) -> dict:
        status = {}
        for line in text.splitlines():
            for m in re.finditer(r"(\w+)=(\S+)", line):
                status.setdefault(m.group(1), m.group(2))
        return status

    def finish(self, ok: bool, summary: str):
        self.record["result"] = "OK" if ok else "FAILED"
        self.record["summary"] = summary
        self.record["finished"] = dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds")
        with JOURNAL.open("a") as stream:
            stream.write(json.dumps(self.record, sort_keys=True) + "\n")
        print(f"deploy {'OK' if ok else 'FAILED'} {summary}", flush=True)
        return 0 if ok else 1

    def run(self):
        a = self.args
        try:
            # 1. the package
            if a.package:
                package = Path(a.package)
            else:
                base = Path(a.base) if a.base else INSTALLED
                if not base.exists():
                    return self.finish(False, f"no base manifest ({base}); pass --base for the first deployment")
                package = make_update.build_package(Path(a.image), base, None, Path(a.key_update), a.base_image_sha256)
            data = package.read_bytes()
            manifest, _, _ = make_update.parse_package(data)
            header = {k: v for k, v in (l.split("=", 1) for l in manifest.decode("ascii").splitlines() if "=" in l and not l.startswith("file "))}
            target = header["target_identity"]
            self.step("package", path=str(package), target=target, version=header.get("version", "?"), bytes=len(data))
            # 2. push and stage
            remote = f"{a.remote_dir.rstrip('/')}/{package.name}"
            self.ssh(f"mkdir -p {a.remote_dir}", check=False)
            self.scp(package, remote)
            self.step("scp", remote=remote)
            before = self.parse_status(self.ssh("ciuki-update status").stdout)
            self.step("status-before", **{k: before.get(k, "?") for k in ("identity", "state", "rollback_set")})
            staged = self.ssh(f"ciuki-update stage {remote}", check=False)
            st = self.parse_status(staged.stdout)
            self.step("stage", result=st.get("result", staged.returncode), reason=st.get("reason", staged.stderr.strip()[:120]))
            if staged.returncode != 0:
                return self.finish(False, f"staging refused: {st.get('reason', staged.stderr.strip())}")
            # The staged copy holds every byte: overwrite the uploaded package with
            # an empty file (the remote shell has no delete) so its space is free
            # for the apply and the next package of a split update.
            empty = DEPLOY_DIR / "empty.cup"
            empty.write_bytes(b"")
            try:
                self.scp(empty, remote)
                self.step("package-freed", remote=remote)
            except subprocess.CalledProcessError:
                self.step("package-freed", remote=remote, result="failed")
            # 3. reboot and wait
            # The machine restarts under the session, so the command never
            # returns: a dropped connection or a timeout here is the expected
            # outcome (QEMU end-to-end, img34), not a failure.
            try:
                self.ssh(a.reboot_command, timeout=30, check=False)
            except subprocess.TimeoutExpired:
                pass
            self.step("reboot", command=a.reboot_command)
            if not self.wait_ssh(True, a.timeout):
                return self.finish(False, f"no SSH within {a.timeout}s after the reboot (the loader falls back after {before.get('limit', '?')} failed starts)")
            # the apply boot restarts once more; wait for the final identity
            deadline = time.monotonic() + a.timeout
            status = {}
            while time.monotonic() < deadline:
                try:
                    status = self.parse_status(self.ssh("ciuki-update status", timeout=30, check=False).stdout)
                except subprocess.TimeoutExpired:
                    status = {}
                if status.get("identity") == target or status.get("state") == "fallback":
                    break
                time.sleep(5)
            self.step("status-after", **{k: status.get(k, "?") for k in ("identity", "state", "fails", "rollback_set", "held")})
            if status.get("identity") != target:
                self.collect(status.get("identity", "unknown"))
                return self.finish(False, f"identity={status.get('identity', '?')} expected {target} state={status.get('state', '?')}")
            # 4. confirm
            if not a.no_confirm:
                confirmed = self.ssh("ciuki-update confirm", check=False)
                self.step("confirm", result=self.parse_status(confirmed.stdout).get("result", confirmed.returncode))
            # the installed manifest for the next deployment
            shutil.copyfile(Path(a.image).parent / "build-manifest.json", INSTALLED)
            # 5. logs
            folder = self.collect(target)
            return self.finish(True, f"identity={target} version={header.get('version', '?')} logs={folder}")
        except subprocess.CalledProcessError as e:
            return self.finish(False, f"{e.cmd[0]} failed: {(e.stderr or '').strip()[:200]}")
        except subprocess.TimeoutExpired as e:
            return self.finish(False, f"timeout: {e.cmd[0] if isinstance(e.cmd, list) else e.cmd}")

    def collect(self, identity: str) -> Path:
        stamp = self.start.strftime("%Y%m%d-%H%M%S")
        folder = PHYSICAL / identity / f"deploy-{stamp}"
        folder.mkdir(parents=True, exist_ok=True)
        try:
            logs = self.ssh(self.args.logs_command, timeout=180, check=False)
            (folder / "ciuki-logs.txt").write_text(logs.stdout + ("\n[stderr]\n" + logs.stderr if logs.stderr else ""))
        except subprocess.TimeoutExpired:
            (folder / "ciuki-logs.txt").write_text("timeout\n")
        net = PHYSICAL / identity / "net"
        if net.is_dir():
            for f in sorted(net.glob("*")):
                if f.is_file() and f.stat().st_mtime >= self.start.timestamp() - 60:
                    shutil.copy2(f, folder / f.name)
        (folder / "deploy.json").write_text(json.dumps(self.record, indent=2, sort_keys=True) + "\n")
        self.step("collect", folder=str(folder))
        return folder


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", required=True)
    parser.add_argument("--user", default="CiukiUser")  # the trial account: CiukiAdministrator is disabled on a fresh image
    parser.add_argument("--port", type=int)
    parser.add_argument("--key", default=str(ROOT / "legacy/local/ssh/lead_ed25519"), help="the lead's SSH private key")
    parser.add_argument("--key-update", default=str(make_update.DEFAULT_KEY), help="the update signing key")
    parser.add_argument("--base", help="installed base: build-manifest.json or ciukios.img (default: the last deployed manifest)")
    parser.add_argument("--base-image-sha256")
    parser.add_argument("--image", default=str(ROOT / "build/f0/ciukios.img"))
    parser.add_argument("--package", help="an already built .cup (skips the build)")
    parser.add_argument("--remote-dir", default="/Documents/Updates")
    parser.add_argument("--reboot-command", default="ciuki-reboot")
    parser.add_argument("--logs-command", default="ciuki-logs")
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--no-confirm", action="store_true")
    args = parser.parse_args(argv)
    return Deploy(args).run()


if __name__ == "__main__":
    sys.exit(main())
