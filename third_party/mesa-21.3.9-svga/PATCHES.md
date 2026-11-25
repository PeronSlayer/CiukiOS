# Mesa 21.3.9 svga + winsys in CiukiOS: changes to upstream

**No upstream file is modified and none is compiled yet.** The tree is the
`src/gallium/drivers/svga/`, `src/gallium/winsys/svga/`,
`docs/drivers/svga3d.rst` and `docs/license.rst` members of
`mesa-21.3.9.tar.xz` (SHA-256
`91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c`), byte for
byte; `SHA256SUMS` lists all 133 files and `tests/host/test_vmwgfx_port.py`
verifies them.

The vmwgfx port's host model cites the protocol documentation of
`src/gallium/drivers/svga/include/svga_reg.h`, `svga3d_cmd.h` and
`svga3d_devcaps.h` (line references checked by the same test); nothing is
copied from those headers into CiukiOS code.

Compilation starts in fx-svga round 4 on the fx-gpuplat MG21 core
(`docs/design/f7-family-vmware-svga3d.md`, section fx-svga S8). Every change
needed then is recorded here.
