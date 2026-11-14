#!/usr/bin/env python3
"""Production workspace allocation with a fake PMM; no guest or image."""
from pathlib import Path
import runpy
import subprocess

root = Path(__file__).resolve().parents[3]
recipe = runpy.run_path(str(root / 'src/kernel/net/lwip/build.py'))
source = recipe['source']()
out = root / 'build/host/lwip'
out.mkdir(parents=True, exist_ok=True)
binary = out / 'workspace-test'
subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                *recipe['includes'](source), '-I', str(root / 'src/kernel/include'),
                str(root / 'tests/host/lwip/workspace_test.c'), '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
