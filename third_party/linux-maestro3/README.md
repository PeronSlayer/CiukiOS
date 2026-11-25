# Maestro3/Allegro upstream inputs

Exact inputs for the ESS Maestro3 / Allegro / Canyon3D-2 audio engine
(lane fx-audioqual, 2026-11-25):

- `upstream/sound/pci/maestro3.c`: Linux v6.12, unmodified, compiled through
  `src/kernel/drivers/maestro3/upstream.c` (a single `#include`).
- `upstream/LICENSES/preferred/GPL-2.0`: the Linux GPL text.
- `firmware/ess/*.fw`: the two ASSP images from linux-firmware tag 20241110;
  `firmware/WHENCE.maestro3` is their WHENCE entry, byte exact.
- Two deterministic snapshot archives of `upstream/` and `firmware/`.

`UPSTREAM.json` records per-file SHA-256, Git blob IDs and primary-source
links; `SHA256SUMS` covers every input and both archives (`sha256sum -c`).
Read `NOTICE.txt` for authors and the firmware's separate WHENCE status, and
`PATCHES.md` for the platform substitutions. The design contract is
`docs/design/fx-audioqual-maestro3.md`.
