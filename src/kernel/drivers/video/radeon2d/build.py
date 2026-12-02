"""fx-r300 continuation 18 (docs/design/f7-family-radeon-r300.md 21.28,
21.29): RADEON.CKM's DDX port recipe, the module-recipe interface that
scripts/build_kernel.py module_port_object reads (sources(),
flags(frame_limit), includes(), EXPORTS).

It is xf86-video-ati 6.14.6's KMS composition, exactly ddx_build.py
sources(kms=True) with its flags and includes: the whole UMS/DRI1/EXA source
set plus the KMS units (radeon_kms.c, drmmode_display.c, radeon_dri2.c,
radeon_vbo.c), libdrm 2.4.110's radeon units, the CiukiOS transport
(ciuki/radeon_drm_transport.c: the shared libdrm core's file operations, fx-gpumerge
round 6) and the activation worker
(ciuki/radeon_kms_activation.c). A native port: it imports the kernel's one
X server (fx-kmod K2) and compiles none of the server's sources.

Lead decision 1 of 2026-11-28 16:55: the ATI KMS driver is the 2D owner on
R300/R4xx whenever this module's KMS path is selected; radeon2d stays for
the boards KMS does not drive. Decision 2: no fixed size budget (the module
loads only on Radeon boards); its size is recorded in the module inventory
(docs/validation/fx-r300.md, Continuation 18).

MODULE_IMPORTS: the DDX's libdrm transport calls the KMS module's primary
file service (radeon_kms/ddx_transport.h, the staged radeon_kms object that
RADEON.CKM also links: "prebuilt" radeon_kms). They are resolved inside the
module, never imported from the kernel, so module_port_object allows them
undefined in the port object and the module link resolves them."""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
DDX = runpy.run_path(str(HERE / "ddx_build.py"))
XDDX = DDX["XDDX"]
EXPORTS = "ciuki_radeon_kms_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]
# radeon_kms/ddx_transport.h, in its order.
# fx-gpumerge round 6: the shared libdrm core's file operations
# (radeon_drm_transport.c) use the leased view for every map and the
# master query is drmIsMaster's AUTH_MAGIC 0, so radeon_kms_ddx_map/unmap/
# master are no longer imported.
MODULE_IMPORTS = frozenset("""radeon_kms_ddx_open radeon_kms_ddx_close radeon_kms_ddx_ioctl
radeon_kms_ddx_read radeon_kms_ddx_ready
radeon_kms_ddx_map_bo radeon_kms_ddx_unmap_bo radeon_kms_ddx_end""".split())


def sources():
    return DDX["sources"](kms=True)


def includes(freestanding=True):
    return DDX["includes"](freestanding, kms=True)


def flags(frame_limit):
    return DDX["flags"](frame_limit, kms=True)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
