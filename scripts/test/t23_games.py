#!/usr/bin/env python3
"""fx-gamecheck: play the owner's games on the trial machine over SSH and print a verdict per game.

  t23_games.py --host 192.168.1.23 [--games q3,hl,worms|verify|...] [--user CiukiUser] [--key legacy/local/ssh/lead_ed25519]
               [--out DIR] [--no-shots] [--timeout 1800] [--netlog DIR] [--sc-key legacy/local/starcraft/cdkey]
      runs `ciuki-areatest run only=games...` on the machine (the area self-test's game checks: the games are
      launched from their Start menu shortcuts, driven with keys and quit; docs/design/area-selftest.md section 9),
      copies AREAREPORT.TXT (and the screenshots) into DIR and prints one verdict line per game with its figures.
      When the SSH session ends without a report (the machine hung or dropped the network), the last
      "[areatest] heartbeat" line the netlog receiver kept names the game and phase that was running.
  t23_games.py --report AREAREPORT.TXT [--netlog DIR]
      prints the verdicts of a report already copied (no SSH).

fx-t23verify selections (docs/design/area-selftest.md section 11): q3timedemo, q3keys, hlnew, wormsmatch, newfile,
backspace, installer, and verify = all seven checks of the directive. The installer check types the owner's StarCraft
CD key: with `installer`/`verify` selected and the key file present (--sc-key, mode 600, never tracked), it is copied to
the machine's /Documents/SelfTest/sckey.txt before the run; the driver reads and deletes it at once, and this script
removes it again after the run whatever happened.

Exit: 0 every selected game passed, 1 a game failed, 2 no complete report, 3 no game was installed (all SKIP).
Nothing leaves the lead's PC except the SSH/scp session to the trial machine; the games are the owner's and are
never copied. SPDX-License-Identifier: MIT"""
from __future__ import annotations

import argparse
import datetime as dt
import importlib.util
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEPLOY_DIR = ROOT / "legacy/local/deploy"
NETLOG = ROOT / "legacy/local/physical/unknown/net"
REMOTE_DIR = "/Documents/SelfTest"
GAMES = {"q3": "games.q3", "hl": "games.hl", "worms": "games.worms",
         # fx-t23verify: one check each, and `verify` for all seven of the directive
         "q3timedemo": "games.q3.timedemo", "q3keys": "games.q3.keys", "hlnew": "games.hl.newgame",
         "wormsmatch": "games.worms.match", "newfile": "desk.newfile", "backspace": "input.backspace",
         "installer": "inst.starcraft"}
VERIFY = ("games.q3.timedemo", "games.q3.keys", "games.hl.newgame", "games.worms.match", "desk.newfile",
          "input.backspace", "inst.starcraft")
SC_KEY = ROOT / "legacy/local/starcraft/cdkey"
FPS_FLOOR = 12   # apps/areatest/model.h AT_GAME_FPS_FLOOR

# What each reason means, for the lead reading the verdict at a glance.
REASONS = {
    "not_installed": "the game's executable is not on this machine",
    "hl_disc_absent": "NOT_RUN: no mounted data disc and no available configured Half-Life image (--hl-disc)",
    "hl_disc_prepare_failed": "the configured Half-Life disc could not be prepared (see error); the game was not launched",
    "hl_disc_not_ready": "Half-Life could no longer read the disc prepared for this check; a CD-check dialog cannot pass as a menu",
    "shortcut_unusable": "the Start menu shortcut could not be read or copied",
    "launch_refused": "the shell refused to open the shortcut",
    "no_window": "the game opened no window within 90 s",
    "no_console_log": "Quake III wrote no qconsole.log (logfile 2) in its folder",
    "no_menu": "the main menu was not reached within the bound",
    "no_timedemo": "no timedemo result within the bound",
    "q3_error": "Quake III printed an ERROR line (figure q3_error)",
    "fps_low": f"frame rate under the {FPS_FLOOR} fps floor (best earlier T23 session: median 19.7, 10th percentile 12.0)",
    "error_dialog": "the game showed an error message box (figure dialog)",
    "cd_absent": "SKIP: Worms asked for its CD, which is not in the drive (figure dialog)",
    "quit_timeout": "the game did not end within 30 s of Alt+F4 (End Task at 15 s and the 'not responding' dialog's End Task included)",
    "previous_instance_running": "an earlier instance of the game was still running (figure running_pid): not started again",
    "desktop_not_restored": "the desktop composed no frame after the game ended",
    "probe_blocked": "the hardware 3D probe was blocked at boot (figure probe)",
    "no_3d_frames": "no [3d] second record: no hardware 3D frames",
    "no_presents": "fewer than two presented frames: a black lease",
    "log_expect_missing": "a required record is missing from the check's BOOT.LOG slice",
    "log_reject_seen": "a forbidden record (crash, client_drop, software GL, holder fault, 'not responding' dialog: quit_via ends with dialog_end_task) is in the slice",
    "log_marks_missing": "the driver's begin/end marks are not in BOOT.LOG",
    "deadline_exceeded": "the check took longer than its bound",
    # fx-t23verify
    "desktop_garbage": "the desktop's picture after the game differs from the one before it (desk_rows/desk_bands, shots.h)",
    "q3config_not_restored": "the user's q3config.cfg could not be put back (it is in /Documents/SelfTest/q3config.bak)",
    "q3_folder_absent": "no demoq3/baseq3 folder below the shortcut's working directory",
    "q3_folder_unwritable": "the probe's exec file could not be written into the game folder",
    "q3_config_unreadable": "the user's q3config.cfg could not be saved before the launch",
    "no_match": "the match did not load (no cgame VM in qconsole.log) within 120 s",
    "probe_unproven": "Quake III did not print 'Three keys down for a button!' for the control chord: its key state cannot be read",
    "q3_key_stuck": "Quake III still held the key named by figure stuck after its release (the probe printed)",
    "keys_refused": "a key could not be given to the game's focused window",
    "keys_unbalanced": "the kernel's lease key record: presses != releases, or a key held at the lease's end",
    "keys_released": "the desktop had to release a key the game still held at the end (desktop lease keys released>0)",
    "no_skill_dialog": "New Game opened no skill dialog within 15 s",
    "skill_not_chosen": "the skill dialog stayed open after E and F",
    "exited_newgame": "Half-Life ended after New Game",
    "play_frames_low": "fewer than 30 seconds rendered at 2 fps or more after the skill choice (figure play_s)",
    "play_presents_low": "fewer than 30 presented frames after the route (figure play_s): no match was reached",
    "bad_route": "the manifest's keys= route is not valid",
    "cd_key_absent": "SKIP: the owner's CD key file was not on the machine (--sc-key)",
    "cd_key_untypeable": "the CD key file holds characters the input entry cannot type",
    "no_installer_page": "the next installer page did not open within two minutes",
    "exp1_error": "the installer's 'exp1:' box (fx-scinst: SHGetDesktopFolder failed) opened at the directory dialog",
    "editor_already_open": "a desktop name editor was already open",
    "desktop_without_request": "SKIP: the desktop predates fx-t23verify (no AREATEST DESKTOP)",
    "desktop_menu_refused": "the desktop's background menu could not be opened",
    "menu_keys_refused": "the New / Text file access keys could not be pressed",
    "no_editor": "no inline name editor opened within 10 s of New > Text file",
    "editor_not_on_new_file": "the editor opened on an item that is not the new file (figure edit_on)",
    "typed_text_wrong": "the editor's text after the typing is not the corrected name (figure typed)",
    "rename_not_applied": "after Enter the file did not carry the corrected name within 10 s",
    "editor_still_open": "the editor stayed open after the rename",
    "delete_failed": "the renamed file could not be deleted",
}


def load_tool():
    spec = importlib.util.spec_from_file_location("area_selftest_tool", ROOT / "scripts/test/area_selftest.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules["area_selftest_tool"] = module   # dataclasses resolve their module by name
    spec.loader.exec_module(module)
    return module


def ssh_options(args) -> list:
    opts = ["-o", "BatchMode=yes", "-o", "ConnectTimeout=10", "-o", "ServerAliveInterval=15", "-o", "ServerAliveCountMax=4",
            "-o", "StrictHostKeyChecking=accept-new", "-o", f"UserKnownHostsFile={DEPLOY_DIR / 'known_hosts'}"]
    if args.key:
        opts += ["-i", args.key]
    return opts


def prefixes(games: str) -> str:
    out = []
    for name in [g.strip() for g in games.split(",") if g.strip()]:
        if name in ("all", "games"):
            return "games"
        if name == "verify":
            out.extend(VERIFY)
            continue
        if name not in GAMES:
            raise SystemExit(f"t23_games: unknown game {name!r} (choose from {', '.join([*GAMES, 'verify'])})")
        out.append(GAMES[name])
    return ",".join(dict.fromkeys(out)) or "games"


def last_heartbeat(netlog: Path | None) -> str | None:
    """The last '[areatest] heartbeat' (or phase) line of the newest netlog boot log."""
    if not netlog or not netlog.is_dir():
        return None
    logs = sorted(netlog.glob("boot-*.log"), key=lambda p: p.stat().st_mtime)
    for log in reversed(logs[-3:]):
        last = None
        with log.open(encoding="latin-1") as stream:
            for line in stream:
                if "[areatest] heartbeat " in line or "[areatest] phase " in line:
                    last = line.rstrip("\n")
        if last:
            return f"{log.name}: {last}"
    return None


def verdicts(tool, text: str, selected: str) -> tuple[list, int]:
    report = tool.parse_report(text)
    lines, worst, played = [], 0, 0
    wanted = selected.split(",")
    games = {cid: data for cid, data in report.checks.items() if any(cid.startswith(p) for p in wanted)}
    if not report.complete:
        lines.append("report incomplete: the run did not finish (see the last heartbeat below)")
        worst = 2
    if not games:
        lines.append("no game check in the report (the manifest on the machine predates fx-gamecheck?)")
        return lines, 2
    for cid, data in games.items():
        status, reason = data["status"], data.get("reason", "")
        figures = " ".join(f"{k}={v}" for k, v in data.items() if k not in ("status", "kind", "area", "rows", "reason"))
        shown = "NOT_RUN" if status == "SKIP" and reason == "hl_disc_absent" else status
        line = f"{cid:<20} {shown}"
        if reason:
            line += f" reason={reason}"
        lines.append(line)
        lines.append(f"    {figures}")
        if reason in REASONS:
            lines.append(f"    ({REASONS[reason]})")
        if status == "FAIL":
            worst = max(worst, 1)
        if status in ("PASS", "FAIL"):
            played += 1
        elif status not in ("SKIP",):
            worst = max(worst, 2)
    shots = [f for c, f in report.shots if c in games]
    if shots:
        lines.append("screenshots: " + " ".join(shots))
    if not played and worst == 0:
        worst = 3
        lines.append("no game was played: every selected game was skipped")
    return lines, worst


def run_remote(args, selected: str, out: Path) -> int:
    target = f"{args.user}@{args.host}"
    command = f"ciuki-areatest run only={selected}"
    # Configure the path of an image already on the machine. Only this small
    # text setting crosses SSH; the commercial disc image is never copied.
    if args.hl_disc and any(p == "games" or p.startswith("games.hl") for p in selected.split(",")):
        with tempfile.TemporaryDirectory(prefix="hl-disc-", dir=out) as folder:
            setting = Path(folder) / "hl-disc.txt"
            setting.write_text(args.hl_disc + "\n", encoding="utf-8")
            sent = subprocess.run(["scp", "-O", *ssh_options(args), str(setting), f"{target}:{REMOTE_DIR}/hl-disc.txt"],
                                  capture_output=True, text=True, timeout=120)
            if sent.returncode:
                raise RuntimeError(f"disc configuration failed: {sent.stderr.strip()}")
    key = Path(args.sc_key) if args.sc_key else None
    send_key = "inst.starcraft" in selected.split(",") and key is not None and key.is_file()
    if send_key:   # fx-t23verify: the owner's CD key for the installer check; the driver deletes it when it reads it
        sent = subprocess.run(["scp", "-O", *ssh_options(args), str(key), f"{target}:{REMOTE_DIR}/sckey.txt"],
                              capture_output=True, text=True, timeout=120)
        print(f"[games] CD key {'copied' if not sent.returncode else 'NOT copied: ' + sent.stderr.strip()}", flush=True)
    print(f"[games] {target}: {command}", flush=True)
    log = out / "ssh.log"
    code = 255
    with log.open("w") as stream:
        try:
            proc = subprocess.Popen(["ssh", *ssh_options(args), target, command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            for line in proc.stdout:
                stream.write(line)
                print(f"  {line.rstrip()}", flush=True)
            code = proc.wait(timeout=args.timeout)
        except subprocess.TimeoutExpired:
            proc.kill()
            print("[games] the SSH session exceeded --timeout", flush=True)
    print(f"[games] ssh exit={code}", flush=True)
    opts = ssh_options(args)
    if send_key:   # never left on the machine, even when the run stopped before the installer check
        subprocess.run(["ssh", *opts, target, f"rm -f {REMOTE_DIR}/sckey.txt"], capture_output=True, text=True, timeout=60)
    fetched = subprocess.run(["scp", "-O", *opts, f"{target}:{REMOTE_DIR}/AREAREPORT.TXT", str(out / "AREAREPORT.TXT")],
                             capture_output=True, text=True, timeout=120)
    if fetched.returncode:
        print(f"[games] scp AREAREPORT.TXT failed: {fetched.stderr.strip()}", flush=True)
        # the driver's own report is there even when `report` never ran
        subprocess.run(["scp", "-O", *opts, f"{target}:{REMOTE_DIR}/AREATEST.LOG", str(out / "AREATEST.LOG")],
                       capture_output=True, text=True, timeout=120)
    if not args.no_shots:
        subprocess.run(["scp", "-O", "-r", *opts, f"{target}:{REMOTE_DIR}/shots", str(out / "shots")],
                       capture_output=True, text=True, timeout=600)
    return code


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--host", help="the trial machine's address")
    parser.add_argument("--user", default="CiukiUser")
    parser.add_argument("--key", default=str(ROOT / "legacy/local/ssh/lead_ed25519"), help="the lead's SSH private key")
    parser.add_argument("--games", default="all", help="comma-separated: q3, hl, worms (default all)")
    parser.add_argument("--out", type=Path, help="local folder for the report, the SSH log and the screenshots")
    parser.add_argument("--no-shots", action="store_true", help="do not copy the screenshots")
    parser.add_argument("--timeout", type=int, default=1800, help="seconds for the whole remote run")
    parser.add_argument("--netlog", type=Path, default=NETLOG, help="the netlog receiver's folder (heartbeat after a hang)")
    parser.add_argument("--report", type=Path, help="evaluate a copied AREAREPORT.TXT or AREATEST.LOG instead of running")
    parser.add_argument("--sc-key", default=str(SC_KEY), help="the owner's StarCraft CD key file (name, Tab, key; never tracked)")
    parser.add_argument("--hl-disc", help="absolute path on the trial machine of its Half-Life ISO; persist in SelfTest/hl-disc.txt")
    args = parser.parse_args(argv)
    if args.hl_disc:
        import re
        if (len(args.hl_disc.encode("utf-8")) >= 1024 or any(c in args.hl_disc for c in "\r\n\0") or
                not (args.hl_disc.startswith("/") or re.match(r"^[A-Za-z]:[/\\]", args.hl_disc))):
            parser.error("--hl-disc must be one absolute machine-local path of at most 1023 bytes")
    selected = prefixes(args.games)
    tool = load_tool()
    if args.report:
        path = args.report
    else:
        if not args.host:
            parser.error("--host is required (or --report)")
        out = args.out or ROOT / "build/lead-scratch/gamecheck" / dt.datetime.now().strftime("%Y%m%d-%H%M%S")
        out.mkdir(parents=True, exist_ok=True)
        try:
            run_remote(args, selected, out)
        except RuntimeError as error:
            print(f"[games] {error}", flush=True)
            return 2  # no stale local report can turn a configuration failure into PASS
        path = out / "AREAREPORT.TXT" if (out / "AREAREPORT.TXT").exists() else out / "AREATEST.LOG"
        print(f"[games] files in {out}", flush=True)
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
        lines, worst = verdicts(tool, text, selected)
    except (OSError, ValueError) as error:
        lines, worst = [f"no report: {error}"], 2
    for line in lines:
        print(line)
    if worst == 2:
        beat = last_heartbeat(args.netlog)
        print(f"last heartbeat: {beat}" if beat else "last heartbeat: none found in the netlog folder")
    return worst


if __name__ == "__main__":
    sys.exit(main())
