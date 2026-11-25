# Linux Trident and AudioPCI

Pinned to Linux v6.12, the same release as Crystal and Maestro3. `upstream/`
is byte-exact, verified against the GitHub contents API's Git blob IDs in
`UPSTREAM.json`. `linux-v6.12-audiotrident-snapshot.tar.xz` contains exactly
those files, with deterministic archive metadata; it is a source snapshot,
not a complete Linux release archive. `SHA256SUMS` covers each pristine input,
the port copies and the archive. No firmware or private media are included.

`port/` is compiled through `src/kernel/drivers/audiotrident/`. Trident's
Makefile units, the ES1370 and CHIP1371 configurations, AK4531 and util_mem
are all retained. See PATCHES.md, docs/design/fx-audiotrident.md and
 docs/validation/fx-audiotrident.md for substitutions, scope and evidence.
