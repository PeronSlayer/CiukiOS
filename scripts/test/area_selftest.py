#!/usr/bin/env python3
"""fx-area-selftest host tool: the area self-test manifest and reports.

  area_selftest.py check-manifest [--manifest M] [--inventory I]
      every inventory row of docs/design/os-feature-inventory.md is listed once
      in the inventory and appears in exactly one `row` line of
      config/area-selftest.lst, every check names
      known rows, every row without a check carries gap=; exit 1 otherwise.
  area_selftest.py summary REPORT [--selftest SELFTEST.LOG] [--json]
      parses AREAREPORT.TXT (or the driver's AREATEST.LOG) fetched by scp,
      optionally resolves KERNEL checks from a T-boot SELFTEST.LOG, prints
      the counts per area and every FAIL; exit 1 when a check or row failed,
      2 when the report is incomplete or unreadable.
  area_selftest.py shots-index DIR [--report R] [--manifest M] [--out FILE] [--no-png]
      (fx-areashots) DIR is the screenshot folder fetched from the machine
      (`scp -r <host>:/Documents/SelfTest/shots DIR`, or the whole SelfTest
      folder). Writes DIR/index.html, a contact sheet with every picture, the
      check and program it belongs to and the check's status; each BMP gets a
      PNG beside it for the page (the browser then loads a window, not 2 MB).
      The report (AREAREPORT.TXT or AREATEST.LOG, next to or above DIR, or
      --report) names the pictures with its `SHOT <check> <file>` lines; exit 1
      when it lists a picture the folder lacks, 2 when nothing can be read.
  area_selftest.py sync [--manifest M] [--inventory I]
      appends a `row <ID> area=<section default> gap=no_runtime_check_yet`
      line for every inventory row the manifest lacks (lanes then add checks).

The report grammar is the one apps/areatest/model.c writes (docs/design/
area-selftest.md, section "Report"). SPDX-License-Identifier: MIT"""
from __future__ import annotations

import argparse
import html
import json
import re
import shlex
import struct
import sys
import zlib
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "config/area-selftest.lst"
INVENTORY = ROOT / "docs/design/os-feature-inventory.md"
KINDS = ("program", "menu", "frames", "scroll", "gl", "win32", "dos", "installer", "standby", "keys", "kernel", "input", "files", "game",
         "logon", "session", "ui", "desk")
GAME_RECIPES = ("q3menu", "q3demo", "hl", "worms", "q3keys", "hlnew", "wormsmatch", "scinstall")   # fx-gamecheck, fx-t23verify: model.h AT_GAME_NAMES
DESK_RECIPES = ("newfile",)   # fx-t23verify: model.h AT_DESK_RECIPES
PREDICATES = 8                # apps/areatest/model.h AT_PREDICATES (fx-wormsmatch round 2; 6 in fx-t23verify)
ROUTE = re.compile(r"^(?:[1-9][0-9]{0,2}(?:\+[1-9][0-9]{0,2}){0,5})(?:_[1-9][0-9]{0,2}(?:\+[1-9][0-9]{0,2}){0,5})*$")   # model.c at_game_route
STATUSES = ("PENDING", "PASS", "FAIL", "SKIP", "UNCHECKED", "KERNEL")
ROW_ID = re.compile(r"^[A-Z][A-Z0-9]*-[0-9]+[a-z]?$")
CHECK_ID = re.compile(r"^[a-z0-9._-]{1,31}$")
SHOT_FILE = re.compile(r"^[a-z0-9_-][a-z0-9._-]{0,74}\.bmp$")   # apps/areatest/shots.h: a sanitised name plus .bmp
SECTION_AREA = {"BT": 0, "SD": 8, "SS": 0, "WM": 1, "KB": 1, "DT": 1, "SM": 1, "TB": 1, "FM": 1, "DD": 1, "CB": 1,
                "CD": 1, "FT": 2, "PR": 2, "IN": 8, "AC": 2, "DS": 2, "MM": 3, "PW": 8, "TM": 2, "ST": 3, "NW": 4,
                "DOS": 6, "W32": 5, "CP": 2, "AX": 3, "SY": 3, "HP": 1, "ER": 3, "XF": 0}


class ManifestError(ValueError):
    pass


@dataclass
class Check:
    id: str
    kind: str
    area: int
    bound: int = 10000
    program: str = ""
    arg: str = ""
    kernel: str = ""
    steps: str = ""   # fx-rtfm: kind ui
    expect: list = field(default_factory=list)
    reject: list = field(default_factory=list)
    rows: list = field(default_factory=list)
    status: str = "PENDING"
    reason: str = ""
    figures: str = ""
    ms: int = 0


@dataclass
class Row:
    id: str
    area: int
    gap: str = ""
    status: str = "UNCHECKED"


@dataclass
class Manifest:
    areas: dict
    checks: dict
    rows: dict


# fx-rtfm: mirror of at_ui_parse (apps/areatest/model.c), the steps= of a ui check.
UI_VERBS = ("mkdir", "mkfile", "mktext", "binpolicy", "open", "settle", "close", "keys", "type", "alt", "letter", "dialog",
            "gone", "title", "shot", "exists", "absent", "size", "text", "readonly", "writable", "count", "dirs", "link", "alias",
            "wait", "run", "contains", "same", "media", "remember", "state", "ended", "clipempty", "cliptext", "pointer", "shellkeys", "observe", "settings", "clipformats", "clipimage", "anchor", "dropto", "scope", "peer", "shellletter", "uistate", "hold", "fixture", "path", "printqueue")
UI_KEYS = {"ctrl", "shift", "alt", "enter", "esc", "tab", "space", "backspace", "del", "delete", "ins", "home", "end", "pgup",
           "pgdn", "up", "down", "left", "right", "apps", "win", "f11", "f12", "dot", *(f"f{n}" for n in range(1, 11)),
           *(f"kp{n}" for n in range(10)), "numlock", "minus", "printscreen", "rshift"}   # fx-t23verify: the keypad digits and NumLock
UI_WINDOW = {"settle", "close", "keys", "type", "alt", "letter", "dialog", "gone", "title", "shot", "remember", "state", "ended", "pointer", "shellkeys", "observe", "anchor", "dropto", "hold", "path", "uistate", "shellletter"}
UI_STATES = {"focused", "unfocused", "minimized", "normal", "maximized", "restored", "moved", "resized"}
UI_STATES |= {"topmost", "notopmost", "blocked", "unblocked"}
UI_STATES |= {"sized-" + edge for edge in ("n", "ne", "e", "se", "s", "sw", "w", "nw")}
UI_VERBS += ("watch", "adopt", "use", "selected", "marquee", "modifiers", "allended", "dragto", "dragend", "filesview")
UI_WINDOW |= {"watch", "adopt", "use", "selected", "marquee", "modifiers", "dragto", "dragend", "filesview"}
UI_TYPEABLE = re.compile(r"^[A-Za-z0-9. ]+$")
UI_REL = re.compile(r"^[A-Za-z0-9 ._/-]+$")
UI_DOMAIN = re.compile(r"^[a-z0-9_-]{1,31}$")


def _ui_translated(text: str) -> bool:
    parts = text.split("|")
    return len(parts) == 3 and bool(UI_DOMAIN.match(parts[0])) and bool(parts[2])


def _ui_mnemonic(label: str) -> str:
    i = 0
    while i < len(label) - 1:
        if label[i] == "&":
            if label[i + 1] == "&":
                i += 2
                continue
            return label[i + 1].lower()
        i += 1
    return ""


def parse_steps(text: str) -> list:
    """Mirror of at_ui_parse: [(verb, operand)], ManifestError on what the C model refuses."""
    if not text:
        raise ManifestError("no steps")
    steps, session, dialog, opened = [], False, False, False
    remembered, clipboard = False, False
    settings,scope,anchor,printing=False,False,False,False
    watching,peers="",0
    dragging,view_saved=False,False
    raw = text.split(";")
    if raw and raw[-1].strip() == "" and len(raw) > 1 and text.rstrip().endswith(";"):
        raw = raw[:-1]
    for number, item in enumerate(raw, 1):
        item = item.strip(" ")
        if not item:
            raise ManifestError(f"step {number}: empty")
        verb, _, operand = item.partition(":")
        if verb not in UI_VERBS:
            raise ManifestError(f"step {number}: unknown verb {verb}")
        if (watching or dragging) and verb in ("open", "peer", "use", "close", "ended"):
            raise ManifestError(f"step {number}: unfinished watch or drag")
        if len(operand) >= 112:
            raise ManifestError(f"step {number}: operand too long")
        path, eq, value = operand.partition("=")
        if verb == "media" and (steps or operand not in ("floppy", "ntfs")):
            raise ManifestError(f"step {number}: media must be first, floppy or ntfs")
        if verb in ("binpolicy", "settle", "close", "gone", "shot", "remember", "ended", "clipempty") and operand:
            raise ManifestError(f"step {number}: {verb} takes no operand")
        if verb == "clipempty":
            if opened or clipboard:
                raise ManifestError(f"step {number}: clipempty must precede the session")
            clipboard = True
        if verb == "cliptext" and (not clipboard or not operand):
            raise ManifestError(f"step {number}: cliptext needs clipempty and text")
        if verb == "remember":
            remembered = True
        if verb == "state":
            if operand not in UI_STATES:
                raise ManifestError(f"step {number}: unknown window state")
            if (operand in ("restored", "moved", "resized") or operand.startswith("sized-")) and not remembered:
                raise ManifestError(f"step {number}: state needs remember")
        if verb == "same":   # fx-rtfm round 3: two files byte for byte
            if not eq:
                raise ManifestError(f"step {number}: same needs <path>=<path>")
            for rel in (path, value):
                if (not UI_REL.match(rel) or rel.startswith("/") or rel.endswith("/") or ".." in rel or "//" in rel
                        or rel == "."):
                    raise ManifestError(f"step {number}: bad path {rel}")
        elif verb in ("mkfile", "mktext", "size", "text", "count", "dirs", "mkdir", "exists", "absent", "readonly", "writable",
                      "link", "alias", "contains"):
            if verb == "link" and eq:
                if not value or not UI_REL.fullmatch(value) or value == "." or '..' in value or value.startswith('/') or value.endswith('/') or '//' in value:
                    raise ManifestError(f"step {number}: bad link target")
            if verb in ("mkfile", "mktext", "size", "text", "count", "dirs", "contains"):
                if not eq and verb != "mkfile":
                    raise ManifestError(f"step {number}: {verb} needs <path>=<value>")
                if eq and verb in ("mkfile", "size", "count", "dirs") and not value.isdigit():
                    raise ManifestError(f"step {number}: bad number")
                if eq and verb in ("mkfile", "size") and int(value) > 64 * 1024 * 1024:
                    raise ManifestError(f"step {number}: bad size")
                if eq and verb in ("count", "dirs") and int(value) > 100000:
                    raise ManifestError(f"step {number}: bad count")
                if verb in ("mktext", "text", "contains") and (not value or '"' in value):
                    raise ManifestError(f"step {number}: bad text")
            elif verb != "link":
                path = operand
            if (not UI_REL.match(path) or path.startswith("/") or path.endswith("/") or ".." in path or "//" in path):
                raise ManifestError(f"step {number}: bad path {path}")
            if path == "." and verb not in ("count", "dirs", "link"):
                raise ManifestError(f"step {number}: {verb} needs a name")
        elif verb in ("open", "run"):   # run (round 3): a program without a window, which must end
            if session:
                raise ManifestError(f"step {number}: {verb} while a session is open")
            if not UI_DOMAIN.match(operand.split(" ", 1)[0]):
                raise ManifestError(f"step {number}: {verb} needs a program name")
            session = session or verb == "open"
            opened = True
            remembered = False
            view_saved = False
            anchor=False
        elif verb == "printqueue":
            if operand=="prepare":
                if printing or session:
                    raise ManifestError(f"step {number}: print queue already open")
                printing=True
            elif not printing:
                raise ManifestError(f"step {number}: print queue not prepared")
            if operand not in ("prepare","drivers","drain"):
                raise ManifestError(f"step {number}: bad printqueue")
        elif verb == "fixture":
            if operand not in ("wallpaper","pif","list","cdrom","zip"):
                raise ManifestError(f"step {number}: unknown fixture")
            if operand == "cdrom" and number != 1:
                raise ManifestError(f"step {number}: cdrom must be first")
        elif verb == "path":
            if not clipboard or not operand or not UI_REL.fullmatch(operand) or operand=="." or '..' in operand or operand.startswith('/') or operand.endswith('/') or '//' in operand:
                raise ManifestError(f"step {number}: path needs clipempty and scratch name")
        elif verb == "hold":
            keys,sep,ms=operand.partition('=')
            if not sep or not ms.isdigit() or not 1<=int(ms)<=10000 or ' ' in keys:
                raise ManifestError(f"step {number}: bad hold")
            parts=keys.split('+')
            if not 1<=len(parts)<=6 or not all(p in UI_KEYS or (len(p)==1 and UI_TYPEABLE.fullmatch(p) and p!=' ') for p in parts):
                raise ManifestError(f"step {number}: bad hold chord")
        elif verb == "scope":
            if operand=="begin":
                if scope or session:
                    raise ManifestError(f"step {number}: scope already open")
                scope=True
            elif operand=="end":
                if not scope:
                    raise ManifestError(f"step {number}: scope not open")
                scope=False
            if operand not in ("begin","end"):
                raise ManifestError(f"step {number}: scope needs begin or end")
        elif verb == "peer":
            if not session or not UI_DOMAIN.fullmatch(operand.split(" ",1)[0]):
                raise ManifestError(f"step {number}: peer needs an open session and program")
            if peers == 4:
                raise ManifestError(f"step {number}: too many peers")
            peers += 1
        elif verb == "watch":
            if watching or operand not in ("help", "files", "control") or (operand == "files" and not scope):
                raise ManifestError(f"step {number}: bad watch")
            watching = operand
        elif verb == "adopt":
            if not watching or watching != operand or peers == 4 or dialog:
                raise ManifestError(f"step {number}: adopt needs matching watch")
            watching, remembered, view_saved = "", False, False
            peers += 1
        elif verb == "use":
            if not operand.isascii() or not operand.isdecimal() or int(operand) >= peers or dialog:
                raise ManifestError(f"step {number}: unknown peer")
            session = True
            remembered = False
            view_saved = False
        elif verb == "selected":
            if not operand.isascii() or not operand.isdecimal() or int(operand) > 10000:
                raise ManifestError(f"step {number}: selected needs count")
        elif verb == "marquee":
            if operand != "all":
                raise ManifestError(f"step {number}: marquee needs all")
        elif verb == "modifiers":
            if operand not in ("none", "ctrl", "shift", "ctrl+shift"):
                raise ManifestError(f"step {number}: bad modifiers")
        elif verb == "allended":
            if operand or not peers:
                raise ManifestError(f"step {number}: allended needs peers and no operand")
        elif verb == "dragto":
            if not anchor or dragging or not operand or not UI_REL.fullmatch(operand) or operand == '.' or '..' in operand or '/' in operand:
                raise ManifestError(f"step {number}: dragto needs anchor and file name")
            anchor,dragging=False,True
        elif verb == "dragend":
            if operand or not dragging:
                raise ManifestError(f"step {number}: dragend needs held drag")
            dragging=False
        elif verb == "filesview":
            if operand == "remember":
                view_saved=True
            elif operand == "scrolled":
                if not view_saved:
                    raise ManifestError(f"step {number}: filesview needs remember")
            elif operand != "highlight":
                raise ManifestError(f"step {number}: bad filesview")
        elif verb in ("anchor","dropto"):
            name=operand
            if verb=="dropto":
                if not anchor:
                    raise ManifestError(f"step {number}: dropto needs anchor")
                anchor=False
                button,_,name=operand.partition(',')
                if button not in ("left","right"):
                    raise ManifestError(f"step {number}: bad drop button")
            if not name or not UI_REL.fullmatch(name) or name=="." or '..' in name or '/' in name:
                raise ManifestError(f"step {number}: bad pointer file name")
            if verb=="anchor":
                anchor=True
        elif verb == "settings":
            if operand=="save":
                if settings or session:
                    raise ManifestError(f"step {number}: settings already open")
                settings=True
            elif operand in ("access","restore"):
                if not settings or session:
                    raise ManifestError(f"step {number}: settings not saved or session open")
                if operand=="restore":
                    settings=False
            if operand not in ("save","restore","access"):
                raise ManifestError(f"step {number}: settings needs save or restore")
        elif verb == "clipformats":
            if not clipboard or operand!="fixture":
                raise ManifestError(f"step {number}: clipformats needs clipempty and fixture")
        elif verb == "clipimage":
            if not clipboard or operand not in ("screen","window"):
                raise ManifestError(f"step {number}: bad clipimage")
        elif verb == "pointer":
            values=operand.split(',')
            actions={"move","click","double","right","drag","rdrag","hover"}
            targets={"caption","n","ne","e","se","s","sw","w","nw","task","network","tray","start","client","clock","power","media","selection","bar","widget","close","listbottom"}
            if len(values)<2 or values[0] not in actions or values[1] not in targets:
                raise ManifestError(f"step {number}: bad pointer recipe")
            numbers=values[2:]
            if any(not re.fullmatch(r"-?[0-9]{1,5}",v) or not -8192<=int(v)<=10000 for v in numbers):
                raise ManifestError(f"step {number}: bad pointer recipe")
            numbers=list(map(int,numbers))
            if values[1]=="client":
                if len(numbers)<2 or any(not 0<=v<=8192 for v in numbers[:2]):
                    raise ManifestError(f"step {number}: bad pointer recipe")
                numbers=numbers[2:]
            if values[1]=="widget":
                if not numbers or numbers[0]==0:
                    raise ManifestError(f"step {number}: bad pointer recipe")
                numbers=numbers[1:]
            if values[0] in ("drag","rdrag"):
                valid=len(numbers)==2 and any(numbers) and all(-2048<=v<=2048 for v in numbers)
            elif values[0]=="hover":
                valid=len(numbers)==1 and 100<=numbers[0]<=10000
            else:
                valid=not numbers
            if not valid:
                raise ManifestError(f"step {number}: bad pointer recipe")
        elif verb == "uistate":
            if operand not in ("tip=1","tip=0","help=1","help=0"):
                raise ManifestError(f"step {number}: bad UI state")
        elif verb == "observe":
            if not re.fullmatch(r"[a-z0-9_=-]+",operand) or '=' not in operand:
                raise ManifestError(f"step {number}: bad observation")
        elif verb in ("keys", "shellkeys"):
            chords = operand.split()
            if not chords:
                raise ManifestError(f"step {number}: bad chords")
            for chord in chords:
                parts = chord.split("+")
                if len(parts) > 6 or not all(p in UI_KEYS or (len(p) == 1 and UI_TYPEABLE.match(p) and p != " ") for p in parts):
                    raise ManifestError(f"step {number}: bad chord {chord}")
        elif verb == "type":
            if not UI_TYPEABLE.match(operand):
                raise ManifestError(f"step {number}: cannot type {operand}")
        elif verb in ("alt", "letter", "shellletter"):
            if not _ui_translated(operand) or not _ui_mnemonic(operand.split("|")[2]):
                raise ManifestError(f"step {number}: {verb} needs <domain>|<context>|<label with &>")
        elif verb == "dialog":
            if dialog:
                raise ManifestError(f"step {number}: dialog while another dialog is open")
            if operand and not ((operand[0] == "~" and len(operand) > 1) or (operand[0] == "@" and _ui_translated(operand[1:]))):
                raise ManifestError(f"step {number}: bad dialog title")
            dialog = True
        elif verb == "title":
            if not operand or (not _ui_translated(operand[1:]) if operand.startswith("@") else "/" in operand):
                raise ManifestError(f"step {number}: bad title")
        elif verb == "wait":
            if not operand.isdigit() or not 1 <= int(operand) <= 60000:
                raise ManifestError(f"step {number}: wait needs 1..60000 ms")
        if verb in UI_WINDOW and not session:
            raise ManifestError(f"step {number}: {verb} needs an open session")
        if verb == "gone":
            if not dialog:
                raise ManifestError(f"step {number}: gone without a dialog")
            dialog = False
        if verb in ("close", "ended"):
            if dialog:
                raise ManifestError(f"step {number}: close while a dialog is open")
            session = False
            remembered = False
            anchor=False
        steps.append((verb, operand))
    if len(steps) > 48:
        raise ManifestError("more than 48 steps")
    if not opened:
        raise ManifestError("no open or run step")
    if watching or dragging:
        raise ManifestError("unfinished watch or drag")
    return steps


def parse_manifest(text: str) -> Manifest:
    """Mirror of at_manifest_parse (apps/areatest/model.c)."""
    areas, checks, rows = {}, {}, {}
    seen_format = False
    for number, raw in enumerate(text.splitlines(), 1):
        if len(raw.rstrip("\r ").encode()) >= 1024:   # apps/areatest/model.h AT_MANIFEST_LINE_MAX, as the C parser refuses it
            raise ManifestError(f"line {number}: line too long")
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        try:
            words = shlex.split(line, comments=False, posix=True)
        except ValueError as error:
            raise ManifestError(f"line {number}: {error}")
        # as the C parser: a word that starts with '#' ends the line
        words = words[:next((i for i, w in enumerate(words) if w.startswith("#")), len(words))]
        if not words:
            continue
        head = words[0]
        if head == "format":
            if words[1:] != ["1"]:
                raise ManifestError(f"line {number}: unsupported format")
            seen_format = True
            continue
        if not seen_format:
            raise ManifestError(f"line {number}: format line must come first")
        if head == "area":
            if len(words) != 4 or not words[1].isdigit() or int(words[1]) > 8 or int(words[1]) in areas:
                raise ManifestError(f"line {number}: bad area line")
            areas[int(words[1])] = (words[2], words[3])
        elif head == "check":
            if len(words) < 2 or not CHECK_ID.match(words[1]) or words[1] in checks:
                raise ManifestError(f"line {number}: bad or duplicate check id")
            c = Check(words[1], "", -1)
            for word in words[2:]:
                if "=" not in word:
                    raise ManifestError(f"line {number}: expected key=value: {word}")
                key, value = word.split("=", 1)
                if key == "kind":
                    if value not in KINDS:
                        raise ManifestError(f"line {number}: unknown kind {value}")
                    c.kind = value
                elif key == "area":
                    c.area = int(value)
                elif key == "bound":
                    c.bound = int(value)
                    if not 100 <= c.bound <= 900000:
                        raise ManifestError(f"line {number}: bad bound")
                elif key in ("program", "arg", "kernel", "steps"):
                    if not value and key == "steps":
                        raise ManifestError(f"line {number}: bad steps")
                    setattr(c, key, value)
                elif key in ("expect", "reject"):
                    getattr(c, key).append(value)
                    if len(getattr(c, key)) > PREDICATES:
                        raise ManifestError(f"line {number}: more than {PREDICATES} {key} predicates")
                elif key == "rows":
                    c.rows = [r for r in value.split(",") if r]
                    if len(c.rows) > 12 or len(set(c.rows)) != len(c.rows) or not all(ROW_ID.match(r) for r in c.rows):
                        raise ManifestError(f"line {number}: bad rows")
                else:
                    raise ManifestError(f"line {number}: unknown key {key}")
            if not c.kind or not 0 <= c.area <= 8:
                raise ManifestError(f"line {number}: check without kind or area")
            if c.kind in ("program", "gl", "dos") and not c.program:
                raise ManifestError(f"line {number}: {c.id} needs program=")
            if c.kind == "win32" and not c.program.startswith("/"):
                raise ManifestError(f"line {number}: {c.id} needs an absolute program=")
            if c.kind == "kernel" and not c.kernel:
                raise ManifestError(f"line {number}: {c.id} needs kernel=")
            if c.kind == "input" and (not c.arg or not c.program):
                raise ManifestError(f"line {number}: {c.id} needs arg=<chords> and program=")
            if c.kind == "files":
                parent, _, child = c.arg.rpartition("/")
                if not c.arg.startswith("/") or not parent or not re.fullmatch(r"[A-Za-z0-9]+", child) or c.program != "files":
                    raise ManifestError(f"line {number}: {c.id} needs program=files and arg=/<parent>/<child>")
            if c.kind == "game":
                if not c.program.startswith("/"):
                    raise ManifestError(f"line {number}: {c.id} needs an absolute program=")
                if c.arg.split(" ", 1)[0] not in GAME_RECIPES:
                    raise ManifestError(f"line {number}: {c.id} needs arg=<recipe>")
                if c.arg.split(" ", 1)[0] == "wormsmatch":   # the front end's key route is part of the recipe
                    keys = [w[5:] for w in c.arg.split(" ")[1:] if w.startswith("keys=")]
                    if not keys or not ROUTE.match(keys[0]) or any(int(v) > 767 for v in re.split(r"[+_]", keys[0])):
                        raise ManifestError(f"line {number}: {c.id} wormsmatch needs keys=<chords>")
            if c.kind == "desk" and c.arg not in DESK_RECIPES:
                raise ManifestError(f"line {number}: {c.id} needs arg=<recipe>")
            if (c.kind == "ui") != bool(c.steps):
                raise ManifestError(f"line {number}: steps= belongs to a ui check, which needs it")
            if c.kind == "ui":
                if len(c.steps) >= 640:
                    raise ManifestError(f"line {number}: {c.id} steps too long")
                try:
                    parse_steps(c.steps)
                except ManifestError as error:
                    raise ManifestError(f"line {number}: {error} {c.id}")
            if len(c.arg) >= 160 or len(c.program) >= 96:
                raise ManifestError(f"line {number}: {c.id} program or arg too long")
            if len(checks)>=256:
                raise ManifestError(f"line {number}: too many checks")
            checks[c.id] = c
        elif head == "row":
            if len(words) < 3 or not ROW_ID.match(words[1]) or words[1] in rows:
                raise ManifestError(f"line {number}: bad or duplicate row")
            r = Row(words[1], -1)
            for word in words[2:]:
                if word.startswith("area="):
                    r.area = int(word[5:])
                elif word.startswith("gap=") and len(word) > 4:
                    r.gap = word[4:]
                else:
                    raise ManifestError(f"line {number}: unknown row key {word}")
            if not 0 <= r.area <= 8:
                raise ManifestError(f"line {number}: row without area")
            rows[r.id] = r
        else:
            raise ManifestError(f"line {number}: unknown directive {head}")
    if not seen_format:
        raise ManifestError("empty manifest")
    for c in checks.values():
        if c.area not in areas:
            raise ManifestError(f"check {c.id} names an undeclared area")
        for r in c.rows:
            if r not in rows:
                raise ManifestError(f"check {c.id} names an unknown row {r}")
    for r in rows.values():
        if r.area not in areas:
            raise ManifestError(f"row {r.id} names an undeclared area")
    return Manifest(areas, checks, rows)


def _inventory_ids(text: str) -> list:
    """Every feature-row ID of sections 1-29 and the external-format gaps, in order, repeats included."""
    ids, section = [], None
    for line in text.splitlines():
        if line.startswith("## "):
            section = line
            continue
        if not section or not re.match(r"## ([0-9]+\.|External-format)", section):
            continue
        m = re.match(r"^\| ([A-Z][A-Z0-9]*-[0-9]+[a-z]?) \|", line)
        if m:
            ids.append(m.group(1))
    return ids


def inventory_rows(text: str) -> list:
    """Feature rows of sections 1-29 and the external-format gaps, in order, first occurrence."""
    rows = []
    for rid in _inventory_ids(text):
        if rid not in rows:
            rows.append(rid)
    return rows


def inventory_duplicates(text: str) -> list:
    """fx-betacases: an ID listed by more than one inventory row (merges once left contradicting copies)."""
    ids = _inventory_ids(text)
    return [f"inventory row {rid} appears {ids.count(rid)} times" for rid in inventory_rows(text) if ids.count(rid) > 1]


def check_manifest(manifest: Manifest, inventory: list) -> list:
    problems = []
    listed = set(manifest.rows)
    for rid in inventory:
        if rid not in listed:
            problems.append(f"inventory row {rid} missing from the manifest")
    for rid in manifest.rows:
        if rid not in inventory:
            problems.append(f"manifest row {rid} is not in the inventory")
    covered = {r for c in manifest.checks.values() for r in c.rows}
    for row in manifest.rows.values():
        if row.id not in covered and not row.gap:
            problems.append(f"row {row.id} has no check and no gap=")
        if row.id in covered and row.gap:
            problems.append(f"row {row.id} has a check and a stale gap={row.gap}")
    for c in manifest.checks.values():
        for p in c.expect + c.reject:
            if len(p) >= 96:
                problems.append(f"check {c.id}: predicate longer than 95 bytes")
    return problems


def aggregate(manifest: Manifest) -> None:
    """Mirror of at_rows_aggregate."""
    for row in manifest.rows.values():
        states = [c.status for c in manifest.checks.values() if row.id in c.rows]
        if not states:
            row.status = "UNCHECKED"
        elif "FAIL" in states:
            row.status = "FAIL"
        elif "PENDING" in states or "UNCHECKED" in states:
            row.status = "UNCHECKED"
        elif "KERNEL" in states:
            row.status = "KERNEL"
        elif "PASS" in states:
            row.status = "PASS"
        else:
            row.status = "SKIP"


@dataclass
class Report:
    header: dict
    complete: bool
    checks: dict
    rows: dict
    summary: dict
    shots: list = field(default_factory=list)   # (check id, file) in report order, from the SHOT lines


def tokens(text: str) -> dict:
    out = {}
    for word in text.split():
        if "=" in word:
            k, v = word.split("=", 1)
            out.setdefault(k, v)
    return out


def parse_report(text: str) -> Report:
    header, checks, rows, summary, shots = None, {}, {}, {}, []
    for line in text.splitlines():
        if line.startswith("CiukiOS area self-test "):
            header = tokens(line)
            if header.get("format") != "1":
                raise ValueError("unsupported report format")
        elif header is None:
            continue
        elif line.startswith("CHECK "):
            parts = line.split(" ", 3)
            if len(parts) < 3 or parts[1] not in STATUSES:
                continue
            checks[parts[2]] = {"status": parts[1], **tokens(parts[3] if len(parts) > 3 else "")}
        elif line.startswith("ROW "):
            parts = line.split(" ", 3)
            if len(parts) >= 3 and parts[1] in STATUSES:
                rows[parts[2]] = {"status": parts[1], **tokens(parts[3] if len(parts) > 3 else "")}
        elif line.startswith("SUMMARY "):
            summary = tokens(line)
        elif line.startswith("SHOT "):
            parts = line.split()
            if len(parts) == 3 and CHECK_ID.match(parts[1]) and SHOT_FILE.match(parts[2]) and (parts[1], parts[2]) not in shots:
                shots.append((parts[1], parts[2]))
    if header is None:
        raise ValueError("not an area self-test report")
    return Report(header, bool(summary), checks, rows, summary, shots)


def kernel_results(text: str) -> dict:
    """SELFTEST.LOG result lines (docs/design/self-test.md section 4)."""
    out = {}
    for line in text.splitlines():
        if line.startswith("Details:"):
            break
        m = re.match(r"^(PASS|FAIL|SKIP) ([a-z0-9._]+)( .*)?$", line)
        if m:
            out[m.group(2)] = {"status": m.group(1), **tokens(m.group(3) or "")}
    return out


def merge(manifest: Manifest, report: Report, kernel: dict | None) -> None:
    for cid, data in report.checks.items():
        if cid in manifest.checks:
            c = manifest.checks[cid]
            c.status, c.reason = data["status"], data.get("reason", "")
            c.ms = int(data.get("ms", "0") or 0)
    if kernel is not None:
        for c in manifest.checks.values():
            if c.kind == "kernel":
                result = kernel.get(c.kernel)
                if result:
                    c.status = result["status"]
                    c.reason = result.get("reason", "") if c.status != "PASS" else ""
    aggregate(manifest)


def summary_lines(manifest: Manifest, report: Report) -> tuple[list, int]:
    lines = [f"area self-test run={report.header.get('run', '-')} build={report.header.get('build', '-')}"
             f" complete={'yes' if report.complete else 'no'}"]
    worst = 0 if report.complete else 2
    for area, (key, name) in sorted(manifest.areas.items()):
        cs = [c for c in manifest.checks.values() if c.area == area]
        rs = [r for r in manifest.rows.values() if r.area == area]
        count = lambda items, s: sum(1 for i in items if i.status == s)
        lines.append(f"area {area} {key}: checks pass={count(cs, 'PASS')} fail={count(cs, 'FAIL')} skip={count(cs, 'SKIP')}"
                     f" kernel={count(cs, 'KERNEL')} pending={count(cs, 'PENDING') + count(cs, 'UNCHECKED')}"
                     f" | rows pass={count(rs, 'PASS')} fail={count(rs, 'FAIL')} skip={count(rs, 'SKIP')}"
                     f" kernel={count(rs, 'KERNEL')} unchecked={count(rs, 'UNCHECKED')}")
    for c in manifest.checks.values():
        if c.status == "FAIL":
            lines.append(f"FAIL check {c.id} area={c.area} reason={c.reason or '-'} rows={','.join(c.rows) or '-'}")
            worst = max(worst, 1)
    for r in manifest.rows.values():
        if r.status == "FAIL":
            worst = max(worst, 1)
    # fx-areafix item 4: the driver stopped after a check (a failed cleanup, a cancel): the rest never ran.
    if report.summary.get("aborted") == "1":
        pending = sum(1 for c in manifest.checks.values() if c.status in ("PENDING", "UNCHECKED"))
        lines.append(f"ABORTED after={report.summary.get('aborted_by', '-')} reason={report.summary.get('abort_reason', '-')}"
                     f" pending={pending}")
        worst = max(worst, 2)
    lines += shot_lines(report)
    return lines, worst


def shot_lines(report: Report) -> list:
    """The pictures of the run: how many, the checks that asked for one and got none, then one line each."""
    missing = sorted(cid for cid, data in report.checks.items() if data.get("shot") == "none")
    failed = sorted(cid for cid, data in report.checks.items() if int(data.get("shot_failed", "0") or 0) > 0)
    asleep = sorted(cid for cid, data in report.checks.items() if data.get("shot_error") == "monitor_asleep")
    lines = [f"shots: {len(report.shots)} pictures, {len(missing)} checks without an answer, {len(failed)} with a failed capture"]
    if asleep:   # fx-areafix item 1
        lines.append("shots failed, monitor asleep: " + ",".join(asleep))
    if missing:
        lines.append("shots unanswered: " + ",".join(missing))
    if failed:
        lines.append("shots failed: " + ",".join(failed))
    lines += [f"SHOT {cid} {name}" for cid, name in report.shots]
    return lines


# ---- fx-areashots: the contact sheet ---------------------------------------
BMP_LIMIT = 8192            # the widest/tallest picture read (the waiter writes at most 2048 pixels)
BMP_FILE_LIMIT = 64 << 20


def read_bmp(data: bytes):
    """A bottom-up (or top-down) 24-bit BI_RGB BMP as written by apps/areatest/shots.c: (width, height, rows of
    RGB bytes, top row first). ValueError for anything else."""
    if len(data) < 54 or data[:2] != b"BM":
        raise ValueError("not a BMP")
    offset, header = struct.unpack_from("<II", data, 10)
    width, height, planes, bits, compression = struct.unpack_from("<iiHHI", data, 18)
    if header < 40 or planes != 1 or bits != 24 or compression != 0:
        raise ValueError("only 24-bit uncompressed BMPs")
    top_down = height < 0
    height = abs(height)
    if not 1 <= width <= BMP_LIMIT or not 1 <= height <= BMP_LIMIT:
        raise ValueError("bad BMP size")
    stride = (width * 3 + 3) & ~3
    if offset < 54 or offset + stride * height > len(data):
        raise ValueError("truncated BMP")
    rows = []
    for y in range(height):
        src = offset + stride * (y if top_down else height - 1 - y)
        line = bytearray(data[src:src + width * 3])
        line[0::3], line[2::3] = bytes(line[2::3]), bytes(line[0::3])   # BGR -> RGB
        rows.append(bytes(line))
    return width, height, rows


def png_encode(width: int, height: int, rows) -> bytes:
    """An 8-bit RGB PNG (filter 0 on every row; W3C PNG, 2nd edition, sections 5 and 11.2.2)."""
    def chunk(kind: bytes, payload: bytes) -> bytes:
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + row for row in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def find_report(directory: Path, explicit: Path | None):
    candidates = [explicit] if explicit else [directory / "AREAREPORT.TXT", directory / "AREATEST.LOG",
                                              directory.parent / "AREAREPORT.TXT", directory.parent / "AREATEST.LOG"]
    for path in candidates:
        if path and path.is_file():
            return path
    return None


def check_of_file(name: str, manifest: Manifest):
    """The check a picture belongs to when the report has no SHOT line for it: the longest check id that
    prefixes the name followed by '-'."""
    stem = name[:-4]
    best = None
    for cid in manifest.checks:
        if (stem == cid or stem.startswith(cid + "-")) and (best is None or len(cid) > len(best)):
            best = cid
    return best


def build_index(directory: Path, report_path: Path | None, manifest: Manifest, make_png: bool, out: Path | None = None):
    """Writes the contact sheet; returns (path, listed, missing, unlisted)."""
    images = directory
    if not any(directory.glob("*.bmp")) and (directory / "shots").is_dir():
        images = directory / "shots"
    report = parse_report(report_path.read_text(errors="replace")) if report_path else None
    present = sorted(p.name for p in images.glob("*.bmp") if p.is_file())
    entries, listed_files = [], set()
    for cid, name in (report.shots if report else []):
        entries.append((cid, name))
        listed_files.add(name)
    unlisted = [name for name in present if name not in listed_files]
    entries += [(check_of_file(name, manifest), name) for name in unlisted]
    missing = [name for _cid, name in entries[:len(report.shots) if report else 0] if name not in present]
    index = out or directory / "index.html"
    cards, area_of = [], {}
    for cid, name in entries:
        check = manifest.checks.get(cid) if cid else None
        data = report.checks.get(cid, {}) if report and cid else {}
        status = data.get("status", "-")
        source = images / name
        info, thumb = "missing", None
        if name in present:
            try:
                raw = source.read_bytes() if source.stat().st_size <= BMP_FILE_LIMIT else b""
                width, height, rows = read_bmp(raw)
                info = f"{width}x{height}"
                thumb = name
                if make_png:
                    png = source.with_suffix(".png")
                    png.write_bytes(png_encode(width, height, rows))
                    thumb = png.name
            except (OSError, ValueError, struct.error) as error:
                info = f"unreadable ({error})"
        key = check.area if check else -1
        area_of.setdefault(key, []).append((cid, name, check, status, info, thumb, data))
        cards.append(name)
    relative = images.relative_to(index.parent).as_posix() if images != index.parent else "."
    title = "CiukiOS area self-test screenshots"
    esc = html.escape
    head = report.header if report else {}
    body = [f"<h1>{esc(title)}</h1>",
            f"<p>run {esc(head.get('run', '-'))} · build {esc(head.get('build', '-'))} · request {esc(head.get('request', '-'))} · "
            f"{len(entries)} pictures, {len(missing)} missing, {len(unlisted)} not named by the report</p>"]
    for key in sorted(area_of, key=lambda k: (k < 0, k)):
        label = f"Area {key}: {manifest.areas[key][1]}" if key in manifest.areas else "Unassigned"
        body.append(f"<h2>{esc(label)}</h2><div class=grid>")
        for cid, name, check, status, info, thumb, data in area_of[key]:
            href = f"{relative}/{name}"
            figure = f'<a href="{esc(href)}"><img loading=lazy src="{esc(f"{relative}/{thumb}")}" alt="{esc(name)}"></a>' if thumb else '<div class=none>no picture</div>'
            program = f"{check.kind} {check.program}".strip() if check else "-"
            reason = data.get("reason", "")
            body.append(f'<figure class="{esc(status.lower()) if status.isalpha() else "unknown"}">{figure}<figcaption><b>{esc(cid or "?")}</b> '
                        f'<span class=st>{esc(status)}</span><br>{esc(program)}'
                        f'{" · " + esc(reason) if reason else ""}<br><small>{esc(name)} · {esc(info)}</small></figcaption></figure>')
        body.append("</div>")
    page = ("<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
            f"<title>{esc(title)}</title><style>"
            ":root{color-scheme:light dark;--bg:#fff;--fg:#1b1b1b;--card:#f2f2f2;--line:#c8c8c8;--pass:#1a7f37;--fail:#c62828;--skip:#8a6d00}"
            "@media (prefers-color-scheme:dark){:root{--bg:#161616;--fg:#e8e8e8;--card:#222;--line:#444;--pass:#5fd07f;--fail:#ff7b72;--skip:#e3b341}}"
            "body{background:var(--bg);color:var(--fg);font:14px/1.4 system-ui,sans-serif;margin:16px}"
            ".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(300px,1fr));gap:12px}"
            "figure{margin:0;background:var(--card);border:1px solid var(--line);border-radius:6px;padding:8px;overflow:hidden}"
            "figure.fail{border-color:var(--fail)}img{width:100%;height:auto;display:block;background:#888}"
            ".st{font-weight:600}.pass .st{color:var(--pass)}.fail .st{color:var(--fail)}.skip .st{color:var(--skip)}"
            ".none{padding:40px 0;text-align:center;border:1px dashed var(--line)}figcaption{margin-top:6px;word-break:break-all}"
            "</style>" + "".join(body) + "</html>\n")
    index.write_text(page, encoding="utf-8")
    return index, len(entries) - len(unlisted), missing, unlisted


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    sub = parser.add_subparsers(dest="command", required=True)
    for name in ("check-manifest", "validate", "sync"):   # fx-t23verify: validate = check-manifest (directive wording)
        p = sub.add_parser(name)
        p.add_argument("--manifest", type=Path, default=MANIFEST)
        p.add_argument("--inventory", type=Path, default=INVENTORY)
    p = sub.add_parser("shots-index")
    p.add_argument("directory", type=Path)
    p.add_argument("--report", type=Path)
    p.add_argument("--manifest", type=Path, default=MANIFEST)
    p.add_argument("--out", type=Path)
    p.add_argument("--no-png", action="store_true")
    p = sub.add_parser("summary")
    p.add_argument("report", type=Path)
    p.add_argument("--manifest", type=Path, default=MANIFEST)
    p.add_argument("--selftest", type=Path)
    p.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    try:
        manifest = parse_manifest(args.manifest.read_text())
    except (OSError, ManifestError) as error:
        print(f"area_selftest: manifest: {error}", file=sys.stderr)
        return 2
    if args.command == "shots-index":
        if not args.directory.is_dir():
            print(f"area_selftest: {args.directory}: not a folder", file=sys.stderr)
            return 2
        report_path = find_report(args.directory, args.report)
        if args.report and not report_path:
            print(f"area_selftest: {args.report}: not found", file=sys.stderr)
            return 2
        try:
            index, listed, missing, unlisted = build_index(args.directory, report_path, manifest, not args.no_png, args.out)
        except (OSError, ValueError) as error:
            print(f"area_selftest: {error}", file=sys.stderr)
            return 2
        for name in missing:
            print(f"missing picture {name}")
        print(f"shots-index: {listed} listed, {len(unlisted)} not in the report, {len(missing)} missing -> {index}")
        return 1 if missing else (0 if listed + len(unlisted) else 2)
    if args.command in ("check-manifest", "validate"):
        text = args.inventory.read_text()
        problems = inventory_duplicates(text) + check_manifest(manifest, inventory_rows(text))
        for p in problems:
            print(p)
        covered = {r for c in manifest.checks.values() for r in c.rows}
        print(f"manifest: {len(manifest.rows)} rows, {len(manifest.checks)} checks, {len(covered)} rows with a check,"
              f" {len(problems)} problems")
        return 1 if problems else 0
    if args.command == "sync":
        missing = [r for r in inventory_rows(args.inventory.read_text()) if r not in manifest.rows]
        if missing:
            with args.manifest.open("a") as out:
                for rid in missing:
                    out.write(f"row {rid} area={SECTION_AREA.get(rid.split('-')[0], 0)} gap=no_runtime_check_yet\n")
        print(f"added {len(missing)} rows")
        return 0
    try:
        report = parse_report(args.report.read_text(errors="replace"))
    except (OSError, ValueError) as error:
        print(f"area_selftest: {error}", file=sys.stderr)
        return 2
    kernel = kernel_results(args.selftest.read_text(errors="replace")) if args.selftest else None
    merge(manifest, report, kernel)
    lines, worst = summary_lines(manifest, report)
    if args.json:
        aborted = {"after": report.summary.get("aborted_by", "-"), "reason": report.summary.get("abort_reason", "-")} \
            if report.summary.get("aborted") == "1" else None   # fx-areafix item 4
        print(json.dumps({"run": report.header.get("run"), "complete": report.complete, "aborted": aborted,
                          "checks": {c.id: {"status": c.status, "reason": c.reason, "area": c.area} for c in manifest.checks.values()},
                          "rows": {r.id: {"status": r.status, "area": r.area} for r in manifest.rows.values()},
                          "shots": [{"check": cid, "file": name} for cid, name in report.shots]}, indent=1))
    else:
        print("\n".join(lines))
    return worst


if __name__ == "__main__":
    sys.exit(main())
