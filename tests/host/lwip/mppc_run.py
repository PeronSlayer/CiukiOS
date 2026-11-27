#!/usr/bin/env python3
"""MPPC (RFC 2118) codec port check under ASan/UBSan; run with nice -n 19."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import subprocess
ROOT = Path(__file__).resolve().parents[3]
out = ROOT / 'build/host/mppc'
out.mkdir(parents=True, exist_ok=True)
subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                '-I' + str(ROOT / 'src/kernel/net/lwip'), '-I' + str(ROOT / 'tests/host/lwip'),
                str(ROOT / 'tests/host/lwip/mppc_test.c'), str(ROOT / 'src/kernel/net/lwip/mppc.c'),
                '-o', str(out / 'mppc_test')], check=True)
subprocess.run([out / 'mppc_test'], check=True, timeout=120)
