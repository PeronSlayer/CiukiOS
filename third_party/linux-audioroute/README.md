# Linux AC97 controller drivers and routing sources

Linux v6.12 matches the existing Crystal/Maestro3 audio pin. `upstream/`
contains complete, unchanged intel8x0.c, via82xx.c, x86 PCI irq.c, pci_ids.h,
the AC97 register/codec headers and GPL-2.0 licence text retrieved through the
GitHub contents API at that tag. The deterministic .tar.xz is an exact
selected-source snapshot, not the full Linux release archive. UPSTREAM.json
and SHA256SUMS pin every byte.

`src/kernel/drivers/audioroute/build.py` checks the controller hashes, generates
two complete working units with exactly six bounded substitutions, and
returns the four-unit recipe used by the kernel build and host runner.
The original irq.c remains the routing oracle; its amd756 decoder is integrated
in the native shared audio PCI router. See PATCHES.md for every adaptation and
`docs/design/fx-audioroute.md` for the native-selection boundary.
