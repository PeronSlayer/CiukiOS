"""fx-l10nfit: reads the text-audit log (tests/host/l10n/fit/text_audit.c) and
lists, frame by frame, the texts that do not fit: cut by the clip rectangle,
shortened with an ellipsis, or wider than their control (button, check box,
group title, tab strip, toolbar button).

    python3 tests/host/l10n/fit/analyse.py <log>      prints the Italian-only findings
"""
# SPDX-License-Identifier: MIT
from collections import defaultdict
from pathlib import Path
import re
import sys


def language(lc_all, lc_messages, locale_dir, profile):
    """'it', 'en' or None (the fallback and explicit-English runs repeat 'en')."""
    if lc_messages.startswith("it_IT.UTF-8") and locale_dir != "-":
        return "it"
    if lc_all == "C" and profile == "-":
        return "en"
    return None


def run_key(cmdline):
    """The harness and its arguments without paths: the same in every language."""
    parts = [p for p in cmdline.split("\x1f") if p]
    return " ".join([Path(parts[0]).name, *(p for p in parts[1:] if "/" not in p)]) if parts else "?"


def parse(path):
    """{language: {(run, frame): [event, ...]}}; event = (kind, x, y, w, h, cx, cy, cw, ch, text)."""
    out = {"en": defaultdict(list), "it": defaultdict(list)}
    pending = {}      # per process: the log interleaves nothing (one process at a time appends whole lines)
    lang = key = None
    for raw in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        f = raw.split("\t")
        if f[0] == "run" and len(f) >= 6:
            if lang and pending.get("events"):
                out[lang][(key, "-")] += pending["events"]
            lang, key, pending = language(*f[1:5]), run_key(f[5]), {"events": []}
        elif f[0] == "frame" and len(f) >= 2:
            if lang:
                out[lang][(key, re.sub(r"-(en|it)$", "", f[1]))] += pending.get("events", [])
            pending = {"events": []}
        elif len(f) >= 11 and lang:
            try:
                pending["events"].append((f[0], *map(int, f[2:10]), f[10]))
            except ValueError:
                pass
    if lang and pending.get("events"):
        out[lang][(key, "-")] += pending["events"]
    return out


def findings(events, whole=None):
    """Distinct problems of one frame: {(kind, text): (need, have)}.

    A run cut by the clip rectangle counts only when no paint of the same run
    at the same place showed it whole: a partial repaint clips to the damaged
    rectangle, the full paint does not. `whole` carries the runs already seen
    whole in earlier frames of the same process."""
    found, runs = {}, {}
    whole = whole if whole is not None else set()
    for kind, x, y, w, h, cx, cy, cw, ch, text in events:
        if "@" in kind:      # shortened by design (DESK_TEXT_AUDIT_SCOPE)
            continue
        if kind == "draw":
            visible = x < cx + cw and x + w > cx and y - h < cy + ch and y + h // 2 > cy
            if visible and x >= cx:
                shown = min(w, cx + cw - x)
                runs[(text, x, y)] = max(runs.get((text, x, y), (0, w))[0], shown), w
        elif kind == "ellipsis":
            found.setdefault(("ellipsis", text), (w, cw))
        elif kind.startswith("box:"):
            found.setdefault((kind, text), (w, cw))
    for place, (shown, w) in runs.items():
        if shown >= w - 1:
            whole.add(place)
        elif place not in whole:
            found.setdefault(("clip", place[0]), (w, shown))
    return found


def compare(log):
    """[(run, frame, kind, text, need, have)]: Italian findings beyond what English has in the same frame."""
    data = parse(log)
    report = []
    whole = {"it": {}, "en": {}}
    for key in data["it"]:        # in the order drawn
        it = findings(data["it"][key], whole["it"].setdefault(key[0], set()))
        en = findings(data["en"].get(key, []), whole["en"].setdefault(key[0], set()))
        en_kinds = defaultdict(int)
        for kind, _ in en:
            en_kinds[kind] += 1
        it_kinds = defaultdict(list)
        for (kind, text), size in it.items():
            if (kind, text) not in en:        # the same text in both languages is content, not translation
                it_kinds[kind].append((text, size))
        for kind, items in it_kinds.items():
            # English texts that do not fit either (file names, long values) pair off with Italian ones.
            english_only = sum(1 for (k, t) in en if k == kind and (k, t) not in it)
            for text, (need, have) in sorted(items, key=lambda i: i[1][1] - i[1][0])[: max(0, len(items) - english_only)]:
                report.append((key[0], key[1], kind, text, need, have))
    return sorted(report)


if __name__ == "__main__":
    for row in compare(sys.argv[1]):
        print("\t".join(map(str, row)))
