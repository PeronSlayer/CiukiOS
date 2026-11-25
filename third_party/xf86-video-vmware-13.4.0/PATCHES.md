# xf86-video-vmware 13.4.0 in CiukiOS: changes to upstream

**No upstream file is modified and none is compiled yet.** `upstream/` is the
release archive (`xf86-video-vmware-13.4.0.tar.xz`, SHA-256
`aed31ee5ed5ecc6e2226705383e7ad06f7602c1376a295305f376b17af3eb81a`, fetched
from <https://www.x.org/releases/individual/driver/>) byte for byte;
`SHA256SUMS` lists all 89 files and `tests/host/test_vmwgfx_port.py` verifies
them.

The whole DDX is ported in fx-svga round 5 on `src/kernel/drivers/video/xddx`
(`docs/design/f7-family-vmware-svga3d.md`, section fx-svga S9): the legacy
FIFO path (`src/`) and the vmwgfx path (`vmwgfx/`, kernel module KMS, libdrm,
Mesa `xa`), selected as `src/vmware_bootstrap.c:232-258` does. Every change
needed then is recorded here.
