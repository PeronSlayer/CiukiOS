# Mesa 21.3.9 Gallium r300 + radeon winsys in CiukiOS: changes to upstream

**No upstream file is modified** (fx-r300 round 1, 2026-11-25). The 125 files
are byte-exact members of `mesa-21.3.9.tar.xz` (SHA-256
`91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c`,
<https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz>), listed in
`SHA256SUMS`. Nothing here is compiled in round 1: the Gallium core this driver
needs (state tracker, auxiliary, util, tgsi, draw, cso, target helpers) is
fx-gpuplat's import; the driver and winsys are built on it from round 3 of
fx-r300 (docs/design/f7-family-radeon-r300.md section 8).
