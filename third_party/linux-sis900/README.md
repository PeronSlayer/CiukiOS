# Linux v6.12 SiS900 inputs

Exact upstream files, obtained through the GitHub connector from the
`torvalds/linux` tag `v6.12`:

- [sis900.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/sis/sis900.c)
- [sis900.h](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/sis/sis900.h)
- [GPL-2.0](https://github.com/torvalds/linux/blob/v6.12/LICENSES/preferred/GPL-2.0)

`SHA256SUMS` pins the exact input bytes and a deterministic source archive
`linux-v6.12-sis900.tar.xz`, containing these three files at their upstream
paths. This small archive is a local packaging of exact upstream inputs,
not a claim that it is the complete Linux release archive. No downloads
occur during builds. `PATCHES.md` describes every runtime adaptation.
The original source copies are unmodified and are not compiled directly.
The port lives in `src/kernel/drivers/net_sis900.c` and its PHY include.

Copyright 1999 Silicon Integrated System Corporation. Original authors
include Jim Huang and Ollie Lho; subsequent contributors and revisions are
retained in the full `sis900.c` notice. The source's license is GPL-2.0;
retain those notices and the accompanying GNU GPL version 2 text.
