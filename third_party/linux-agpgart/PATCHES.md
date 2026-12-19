# Linux agpgart 6.1.100 adaptation inventory

Original per-file digests are retained in `SHA256SUMS` and
`UPSTREAM.json.original_files`; they are not replaced with patched hashes.
`UPSTREAM.json.ciuki_changes` lists the complete pre-existing modifications.

| Source | Adaptation |
| --- | --- |
| `drivers/char/agp/nvidia-agp.c` | Existing bounded nForce writeback timeout under `CIUKI_AGP_PORT`; see `docs/validation/fx-agpport.md`. |
| `drivers/char/agp/intel-gtt.c` | Existing i81x firmware-table preservation in `i810_setup`/`i810_cleanup`, owner-range scratch clearing in `intel_fake_agp_insert_entries`, and scratch-page teardown pointer clearing; see `docs/design/mesa-drm-port.md` L.12.5. |
| `drivers/char/agp/intel-gtt.c`, `alloc_agpphysmem_i8xx` | fx-intelops: on `agp_create_memory` failure, release the already allocated physical cursor run. Four pages use `i8xx_destroy_pages`; one page uses the bridge's original destroy UNMAP/FREE callbacks, exactly as `intel_i810_free_by_type`. This is one guarded error-unwind hunk; allocation, GTT binding and cursor programming are unchanged. |

The new hunk is covered by `tests/host/agp_test.c` scenario `i810-typed`:
physical allocation refusal and each DRM/AGP metadata allocation failure,
one and four pages, unchanged output arguments, no lost pages/heap records,
retry, contiguous physical PTEs and balanced pin/unbind/free. `i810-dcache`
also exercises the unchanged upstream local-memory allocator and LOCAL PTEs.
The platform pin/copy interfaces skip its freed temporary RAM-page array:
local memory has no platform pages, and CPU access uses the owner's aperture.
These are platform changes in `drivers/agp/linux_port.c`, not upstream hunks.

The shared native adapter is `drivers/video/xddx/agp_kernel.c`, a separate
kernel unit outside all DDX/server recipes. Its seven callbacks use the
same `drm_legacy_agp_*` provider. Its information conversion follows
Linux `frontend.c:agpioc_info_wrap` (6.1 retained archive) and 6.1.100
`generic.c:agp_copy_info`; X server 1.7.7 `lnx_agp.c` defines the
total/system/used-page fields. The existing native XDDX aperture size is
in bytes. No frontend or second AGP allocator is imported.

## fx-intelops Round 3 continuation

No additional upstream hunk. `drivers/agp/linux_port.c` and private
`i81x_owner.h` lend the whole aperture only after the display owner's
stop/access proofs, save the full firmware PTE table, and restore/verify it
before provider shutdown. Upstream `intel-gtt.c` continues to clear/bind/
unbind the borrowed table. Unchecked shutdown cannot discard the saved
table. `agp_test.c:i81x-handover` covers all four chip IDs and both aperture
sizes with cleanup and refusal/retry; `intel_ddx_gtt_test.c` runs the real
2.21.15 non-DRI DDX against that provider and physical-page aliases.
