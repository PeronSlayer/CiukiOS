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
| 5: mapped letters | The allocator snapshots every session's mappings outside namespace, then revalidates after publishing a provisional optical slot while retaining the drive guard. The router's existing router-to-namespace order is preserved. A mapped D inserted after the first snapshot wins; E is selected and D still serves file reads. A later E mapping is refused as occupied. |
| 6: canonical/lifecycle gate | The normal host gate includes the ISO suite. The fixture links production optical.c and mount.c, runs real poller startup failure/retry/idempotence, production service/logoff and physical binding/coexistence, and storage_shutdown refusal/remount/retry. Host scheduler, user memory and block transport remain fixture boundaries. |

Research and rationale are recorded in [the design contract](../design/iso-image-mounting.md).
The report under `build/codex/u13isomount-report.md` records exact commands,
results and the lead's required reruns. No image, QEMU or hardware result is
claimed by these host tests. LeakSanitizer and the i386 H1 adapter require the
lead's unrestricted host. No public SDK/ABI records changed; no new panic
paths or vendored sources were introduced. The lead owns the package diary,
integration build, image SHA-256 and runtime qualification.
