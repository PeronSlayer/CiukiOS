#!/usr/bin/env python3
"""Keep tester documentation links in sync with the private C URL constant.

Edit apps/hwreport/report_destination.h, then run this script with --update.
The default is a read-only check, also used by the release host tests.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import argparse
import re

ROOT = Path(__file__).resolve().parents[1]
HEADER = "apps/hwreport/report_destination.h"
DOCUMENTS = ("docs/beta-testers.md", "docs/release-notes-1.0-beta.md")


def report_url(root=ROOT):
    text = (root / HEADER).read_text(encoding="utf-8")
    matches = re.findall(r'^#define CIUKI_REPORT_URL "(https://ciukios\.com/[^"\s]*)"$', text, re.M)
    if len(matches) != 1:
        raise ValueError(f"{HEADER}: expected one HTTPS URL on ciukios.com")
    return matches[0]


def check_links(root=ROOT, update=False):
    expected = "[report-destination]: " + report_url(root)
    findings = []
    for name in DOCUMENTS:
        path = root / name
        text = path.read_text(encoding="utf-8")
        lines = re.findall(r'^\[report-destination\]: .*$', text, re.M)
        if len(lines) != 1:
            findings.append(f"{name}: expected one report-destination reference")
        elif lines[0] != expected:
            if update:
                path.write_text(text.replace(lines[0], expected), encoding="utf-8")
            else:
                findings.append(f"{name}: run python3 scripts/report_destination.py --update")
    return findings


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--update", action="store_true")
    args = parser.parse_args()
    errors = check_links(update=args.update)
    for error in errors:
        print(error)
    if not errors:
        print("PASS report destination documentation links")
    raise SystemExit(bool(errors))
