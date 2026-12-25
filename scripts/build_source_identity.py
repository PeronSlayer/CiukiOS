"""Deterministic source time and explicit identity for archive-only rebuilds."""
# SPDX-License-Identifier: GPL-2.0-only
import os
import re
import subprocess


def rebuild_identity():
    revision = os.environ.get("CIUKI_REBUILD_REVISION")
    number = os.environ.get("CIUKI_REBUILD_NUMBER")
    if revision is None and number is None:
        return None
    if (revision is None or re.fullmatch(r"[0-9a-f]{40}", revision) is None
            or number is None or re.fullmatch(r"[0-9]+", number) is None):
        raise ValueError("invalid recipient rebuild source identity")
    return revision, int(number)


def source_epoch(root):
    value = os.environ.get("SOURCE_DATE_EPOCH")
    if value is None:
        value = subprocess.check_output(["git", "-C", str(root), "show", "-s", "--format=%ct", "HEAD"],
                                        text=True).strip()
    if re.fullmatch(r"[0-9]+", value) is None or int(value) > 0x7fffffffffffffff:
        raise ValueError("invalid SOURCE_DATE_EPOCH")
    return int(value)
