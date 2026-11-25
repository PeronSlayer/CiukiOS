# Linux v6.12 forcedeth

The complete original `drivers/net/ethernet/nvidia/forcedeth.c` is preserved
as `forcedeth.c`, with the Linux license identifier/text in `GPL-2.0`.
The file retains all upstream copyright and authorship notices, including
Manfred Spraul, Andrew de Quincey, Carl-Daniel Hailfinger and NVIDIA Corporation.
The driver is GPL-2.0-or-later. It is the upstream cleanroom implementation,
not NVIDIA's proprietary driver.

Source: https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/nvidia/forcedeth.c

`linux-v6.12-forcedeth-source.tar.gz` is a deterministic source-only snapshot
of the two original files, not the full Linux release archive. `UPSTREAM.json`
and `SHA256SUMS` pin every original file and the snapshot. No build fetches
network content. `forcedeth.c` remains intact and is not compiled against a
fictional Linux kernel ABI. The early-device paths are adapted to CiukiOS's
existing netif services in `src/kernel/drivers/net_forcedeth*`; see
`PATCHES.md` and `docs/design/forcedeth-contract.md` for the full mapping.

Only PCI `10de:01c3` (nForce/MCP) and `10de:0066` (nForce2) are admitted.
Other upstream IDs/capabilities remain available for research in this source,
but are not advertised as supported by this adapter. Physical qualification
is required for each real board/PHY; host model evidence is not board evidence.
