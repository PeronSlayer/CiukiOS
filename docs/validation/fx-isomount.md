# ISO image mounting review validation

2026-12-02. Scope: fx-u13isomount on integrated upd13c (9784bf830).
The workstation `date` command was run before recording this date.

The lead's global-visibility decision is binding. Source opens retain the
mounting user's subject; every local session sees the CD. Eject checks the
mounting uid or administrator membership under the target reservation.
Session logoff still retires that session's attachments.

| Finding | Implementation and regression |
| --- | --- |
| 1: request authorization TOCTOU | Removed the preliminary user-header copy. Every handler consumes one complete request snapshot. Safe Remove checks target type and physical-device authority under reservation, and checks physical authority before fallback. A deterministic user-copy seam changes the supplied drive after the first copy; the image request still executes on its original target. A metadata query also verifies one complete copy. |
| 2: borrowed RO source panic | Borrowed readiness, read and expiry operations use nested namespace-only I/O windows. Real NTFS and exFAT backing fixtures reserve source E and virtual D together, read the CD and expire the source; outer guards remain owned through the operation and clear only at its completion. |
| 3: media observation | Global visibility reaches native paths, Win32 drive masks, image listing and media records. The exact production desktop D–Z sweep is compiled into the fixture and runs for two active sessions, with a physical CD, virtual CD and absent letters. Its actual output feeds production AutoPlay, which prompts each CD once for each session. |
| 4: native paths | `/mnt/e/disc.iso` resolves to E before the subject-bound open. Both native and drive-qualified paths enforce the source policy and share duplicate-image identity. Files passes its non-C native source path; IMGMOUNT tests native and drive-qualified aliases. |
| 5: mapped letters | The allocator snapshots every session's mappings outside namespace, retains the candidate drive guard, and performs final mapping validation plus slot publication in one router-locked callback taking namespace. A conflicting candidate is never published. A mapped D inserted after the first snapshot wins; reads during both final revalidations succeed, E is selected, and a later E mapping is refused as occupied. |
| 6: canonical/lifecycle gate | The normal host gate includes the ISO suite. The fixture links production optical.c and mount.c, runs real poller startup failure/retry/idempotence, production service/logoff and physical binding/coexistence, and storage_shutdown refusal/remount/retry. Host scheduler, user memory and block transport remain fixture boundaries. |

Research and rationale are recorded in [the design contract](../design/iso-image-mounting.md).
The report under `build/codex/u13isomount-report.md` records exact commands,
results and the lead's required reruns. No image, QEMU or hardware result is
claimed by these host tests. LeakSanitizer and the i386 H1 adapter require the
lead's unrestricted host. No public SDK/ABI records changed; no new panic
paths or vendored sources were introduced. The lead owns the package diary,
integration build, image SHA-256 and runtime qualification.

Second review of d38f9aca3:

| Finding | Correction and regression |
| --- | --- |
| 1: shared blockers input | A complete per-call allocated snapshot supplies the local header; the shared output is used only under namespace. A nested request with a different drive/generation runs immediately after the outer user copy. Both results must retain their own target. |
| 2: provisional slot breaks mappings | Router-locked mask callback validates mappings and publishes the local slot under namespace in router→namespace order. The drive guard remains held across the call. The race fixture performs mapped stat/open/read/close during each revalidation and inspects occupancy while the router lock is still held. |
| 3: nested guard preservation | Actual NTFS/exFAT provider check/read/unmount boundaries assert both outer owners, modes, distinct sequence sentinels, hold tokens, complete hold records and mutation/reservation state before and after the nested provider call. Every phase asserts its provider boundary was reached, then checks preservation after returning and after the outer I/O window. |
| 4: compacted AutoPlay rows | The exact offered-row helper and mouse-selection implementation from wt/u13deskprops are retained alongside keyboard navigation and the production two-session snapshot test. The missing-program disabled click uses that row helper and asserts the click was handled. |

No public ABI or SDK headers change in this continuation. The additional router
callback is internal. Both Files worker paths and existing canonical host-gate
additions remain intact. Verification commands/results for this continuation
are recorded separately from inherited evidence in the lane report.

Continuation verification: the complete `--isomount` gate passed (four ISO
tests, production AutoPlay and Terminal IMGMOUNT); `--stfiles` passed 81 tests
with one explicit sandbox i386 skip. Shared Properties/transport/launcher,
network provider/SMB/DFS, VFS cache/contention, Win32 drive service, storage
shutdown and ABI gates passed. The API reference was regenerated without a
diff. ASan/UBSan remained enabled with the user-authorized leak-detection
exception. No H1/image/runtime result is claimed; exact commands and required
unrestricted lead reruns are in the report.
