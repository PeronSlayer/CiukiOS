"""Pinned Tango icon store and Ciuki portrait for the native desktop harnesses.

libdeskui's icons.c reads /system/icons/tango.cis and the portrait conversion
at run time; host builds point it at copies under build/host/icons through
-DDU_ICON_STORE_PATH / -DDU_ICON_PORTRAIT_PATH, so harness frames contain the
same icons as the guest. Both files are rebuilt only when their pinned
SHA-256 (apps/desktop/tango-store.json, convert_portrait.ARRAY_SHA256) differs.
"""
# SPDX-License-Identifier: MIT
import functools
import hashlib
import importlib.util
import os
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
FOLDER = ROOT / "build/host/icons"
SOURCES = ["apps/libdeskui/icons.c", "apps/libdeskui/icon_map.c", "apps/libdeskui/iconx.c", "apps/libdeskui/fileicon.c"]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _fresh(path, expected, produce):
    try:
        if hashlib.sha256(path.read_bytes()).hexdigest() == expected:
            return path
    except OSError:
        pass
    data = produce()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"{path.name}: produced bytes differ from the pinned SHA-256")
    path.parent.mkdir(parents=True, exist_ok=True)
    # A unique temporary name: several processes may refresh the same file at once.
    handle, name = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(handle, "wb") as stream:
            stream.write(data)
        os.chmod(name, 0o644)
        Path(name).replace(path)
    except BaseException:
        Path(name).unlink(missing_ok=True)
        raise
    return path


def store():
    icons = load("host_icon_store", ROOT / "apps/desktop/system_icons.py")
    return _fresh(FOLDER / "tango.cis", icons.store_record()["store_sha256"], lambda: icons.build_store()[0])


def portrait():
    c = load("host_icon_portrait", ROOT / "apps/desktop/convert_portrait.py")
    return _fresh(FOLDER / "ciuki-portrait.xrgb", c.ARRAY_SHA256, lambda: c.convert(ROOT / "assets/brand/ciuki-logo.png"))


def defines():
    """Compiler flags that make icons.c use the pinned host copies (a new list each call)."""
    return list(_defines())


@functools.cache
def _defines():
    # Once per process: harnesses call defines() for every translation unit, and startup()
    # rebuilds the startup atlas in Python each time (2026-12-24: 3.75 s a call, about 490 of
    # the 600 s class setup of security.test_control_panel_accounts). The paths and the
    # pinned files they name do not change within a process.
    return (f'-DDU_ICON_STORE_PATH="{store()}"', f'-DDU_ICON_PORTRAIT_PATH="{portrait()}"',
            f'-DDU_ICON_STARTUP_PATH="{startup()}"', f'-DDU_ACCOUNT_PICTURE_PATH="{account_pictures()}"')


def account_pictures():
    """fx-acctpics: the committed account picture catalogue (libdeskui
    account_picture.inc reads it at /System/Assets/AccountPictures)."""
    return ROOT / "assets/account-pictures/catalogue"


def startup():
    icons = load("host_startup_icons", ROOT / "apps/desktop/system_icons.py")
    data = icons.startup_atlas()
    return _fresh(FOLDER / "startup.cia", hashlib.sha256(data).hexdigest(), lambda: data)
