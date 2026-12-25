#!/usr/bin/env python3
"""fx-drmrender host tier (docs/directives/fx-drmrender.md): render-node DRM
clients.

1. tests/host/drm_render_allow.h is what tests/host/drm_render_allow.py
   generates from the Linux v6.1.100 ioctl tables (core drm_ioctls[],
   radeon_ioctls_kms[], nouveau_ioctls[], vmw_ioctls[], the i915 port's
   i915_ioctls[]); the gallium and classic family tests' render fakes use it.
2. drm_render_client_test.c with the production V/drm/drm.c, render3d.c and
   render3d_scalar.c (ASan + UBSan): the generated permission on mode set,
   page flip, present and scanout requests; the client table (render
   clients beside the exclusive full-screen lease, process exit, lease
   revoke, desktop yield, concurrency with the lease holder's transactions,
   the table's bound, quarantine, teardown, carry).
--ubsan: UBSan only."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/drm-render'


def main():
    subprocess.run([sys.executable, '-I', str(ROOT / 'tests/host/drm_render_allow.py'), '--check'], check=True)
    sanitizer = 'undefined' if '--ubsan' in sys.argv else 'address,undefined'
    OUT.mkdir(parents=True, exist_ok=True)
    binary = OUT / 'drm_render_client_test'
    subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                    '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'),
                    str(ROOT / 'tests/host/drm_render_client_test.c'),
                    str(ROOT / 'src/kernel/drivers/video/drm/drm.c'),
                    str(ROOT / 'src/kernel/drivers/video/render3d.c'),
                    str(ROOT / 'src/kernel/drivers/video/render3d_scalar.c'),
                    '-lm', '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=600)
    print('fx-drmrender host tier PASS')


if __name__ == '__main__':
    main()
