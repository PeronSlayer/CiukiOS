"""Shared Control Panel host compiler include paths.

Keep panel dependencies here so every direct and inherited harness follows
SDK header moves. Callers retain their own compiler and sanitizer settings.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INCLUDES = ["-I", str(ROOT / "sdk/win32/include")]
