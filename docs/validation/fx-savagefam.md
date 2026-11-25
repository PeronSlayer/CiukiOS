# fx-savagefam validation: Savage3D, Savage/MX/IX, Savage4, ProSavage, Twister, ProSavage DDR

- **Directive:** `docs/directives/fx-savagefam.md`. **Contract:** `docs/design/savage-family-3d.md`.
- **Date:** 2026-11-25. Worktree `wt/savagefam` (base `bb834a6d3`). Host evidence only; no image,
  QEMU or hardware run (implementer rules). Report: `build/codex/savagefam-report.md`.

## Sources checked

- Pinned originals, hashes verified on 2026-11-25: Linux v6.1.100 Savage DRM
  (`build/downloads/linux-savage-drm/SHA256SUMS`: 5/5 OK), xf86-video-savage 2.3.9
  (`third_party/xf86-video-savage-2.3.9/SHA256SUMS`: 47/47 OK), Mesa 7.11.2 Savage driver
  (`third_party/mesa-7.11.2/UPSTREAM.json`: 15 files byte-identical, 5 carry the earlier CiukiOS
  patches recorded in `fx-mesasavage.md` 52-55; none of the lines cited here is patched).
- Online copies (kernel.org stable tree, gitlab.freedesktop.org xf86-video-savage) were not
  reachable from this session (HTTP 403, an Anubis challenge, HTTP 429/404); the local hash-pinned
  originals are the byte authority, as in `fx-mesasavage.md`.

## What the host evidence shows

| Evidence | What it proves | What it does not prove |
| --- | --- | --- |
| `mesa_savage_test.c family_frames` | The complete Mesa 7.11.2 Savage driver at Linux chipset 1-7, XRGB8888/D24S8 and RGB565/D16, through the pinned verifier: no rejection, no software fallback, the S3D register set (texture unit 0x1a-0x1c, scissor 0x35/0x36 with 11-bit Y) on Savage3D/MX/IX, the S4 set elsewhere, one texture unit on S3D, BD tile 3/2 through the Savage4 and 1 after, clear and swap | the silicon's rendering, timing or errata |
| `mesa_savage_test.c s3d_rejections` | Upstream refusals on the S3D set (skip 0x40, selector 0x39, out-of-heap texture address) and the CiukiOS footprint checks (all mip levels without a maximum, 2048-byte incomplete 32 bpp tiles, paletted formats); Savage2000/unknown chipset refused | |
| `savage_family_transport_test.c` | `savage_family.h` against hand-worked goldens for the 23 IDs; the production PIO owner on a Savage3D bus (status MM48C00, event MM48C04, no MM48C60/64 read, 8-dword framing, S3D skip refusal, give-back), on a Savage4 (S4 framing, MM48C64) and the Savage2000 refusal | the real MM48C04 behaviour of a Savage3D (no data book; Linux's register) |
| `savage3d_owner_test.c` variant 88 | A Savage4 admitted as upstream DRI by the boot worker: no native probe, no probe marker, heap and BAR1+32 MiB aperture proved and given back; native contexts not admitted (`qualified` false, `drm_qualified` true); OPEN with chipset 3, zpp = cpp, desktop animation admitted under the session marker; the session attempt begun at OPEN, ended at the clean close; an earlier boot's unfinished session turns the boot to software and is cleared | a real Savage4 board session |
| `savage3d_owner_test.c` variant 89 | A Savage3D (8a20) admitted the same way: framebuffer and MMIO in BAR0, the tiled aperture at BAR0 + 32 MiB proved and given back, `savage3d_family_heap`'s 16 MiB bound of the Savage3D series (32 MiB refused; the Savage4 family accepts 32 MiB; the SuperSavage is refused there, it keeps its own rule); OPEN with chipset 1 at RGB565/D16, D24 with a 16 bpp colour refused (zpp = cpp), the session attempt begun and ended; desktop admission and shadow-page attempt begin/end (variants 88 and 89, updated in Round 3) | a real Savage3D/MX/IX board session |
| Variants 1-87 of the same harness, `test_render3d.py`, the Savage DDX/owner/shadow/reset/qualification/cost suites | the SuperSavage path is unchanged | |

## Evidence still needed (per class)

| Class | QEMU | Real board / tester log |
| --- | --- | --- |
| Savage3D (8a20/8a21), Savage/MX/IX (8c10-8c13) | none (no Savage model in QEMU) | a boot with `3d=probe` and one GL title: `[3d] admission source=upstream_dri family=s3d`, `[3d] mesa open`, `[3d] mesa close`, frames; MM48C04 event progress |
| Savage4 (8a22) | none | same lines with `family=s4`; AGP heap where the bridge comes up |
| ProSavage/KM133 (8a25/8a26), Twister (8d01/8d02), ProSavage DDR (8d03/8d04) | none | same; integrated parts with shared memory (heap from `SavageCheckAvailableRamFor3D`) |
| SuperSavage (8c2e, T23) | unchanged | acc-t23 and the T23 trial as before |

## Round 2 — durable session hang policy (2026-11-25)

Contract: `savage-family-3d.md` section 9; D3 accepted by the lead. The session
uses the shared ASD parser, phases and limit in `attempt.c`, under the existing
2 s VFS request scope. The companion is
`accel-3d-savagefam-<vendor>-<device>-asd.cfg`, with the same fixed-width fields
as the 2D ASD record. Its history is independent of 2D activation. The new
private header is not an SDK/ABI header. No upstream driver file changed.

| Evidence | Result / scope |
| --- | --- |
| Savage owner variants 88, 90, 91 | First hang counts and gives a software-only boot; a subsequent boot retries; second hang keeps the marker and refuses every OPEN; later held boot writes nothing. Variant 89 retains the Savage3D clean session coverage; variants 0-87 retain SuperSavage coverage. |
| `display_attempt_asd_test.c family_sessions` | Production persistence over simulated reboots: software boot, retry, second hang held, separate successful 2D activation, other-device retry isolation, matching user retry clears session marker/history, clean session success resets the history on the next boot, read-only/missing boot history fail closed. |
| `display_attempt_asd_test.c family_cuts` | 40 injected count/rearm cuts count one leftover once; 36 retry cuts clear marker/history before consuming the request. Existing 2D ASD storage-cut groups still pass. |
| Device Manager/Display fixture | With 2D still ready and `attempt_retained`, Display properties keeps the 2D line enabled, displays the existing previous-startup-test explanation for software 3D, and enables the existing Retry control. |
| Terminal system fixture | With 2D ready and the session hold, CIUKI-ACCEL shows the existing incomplete-start/retry explanation and reads the same ASD fields. |
| Regression check against integration HEAD's owner/UI sources | New held-session owner assertion and new UI retry-availability assertion fail against the old implementations. |

Exact commands/results and outside-sandbox reruns are in
`build/codex/savagefam-report.md` (Round 2). Host evidence only. The UI frame
pin `control-effects` already differs on integration HEAD; the same actual
hash occurs with this change and with HEAD's Display source and fixture.
The broad display suite also finds two existing Radeon KMS integration
problems (missing `radeon_drv.c` preprocessing include, two unregistered
translation units); those files are outside this lane.

Physical evidence remains required per the earlier table: reproduce the two
hang/reboot cycle on a board/tester device, verify one software boot then a
retry and persistent second-failure hold, then explicit Display properties or
CIUKI-ACCEL RETRY and restart. SuperSavage's hardware path stays unchanged.

## Round 3 — upstream shadow default and desktop animation

Owner correction supersedes the former D2/D6 tester-log gates; contract section
10 records the source comparison before implementation. Every admitted DRI
class may use desktop hardware animation under Round 2's two-failure session
policy. The compositor negotiates 32/24 where upstream zpp = cpp requires it;
SuperSavage still prefers 32/16. The DRI status page is attempted by default on
every class, subject to the same explicit switch, platform and functional checks.
No board/tester confirmation gates these paths.

The page proof now emits a fresh WAIT/event on every class with a requested
page. Without that change, removing the chip refusal could accept the initial
zero tag without any DMA delivery. The class model checks a real page event
write and refuses a broken page, preserving register waits and an active,
CPU-safe engine. Per-class MM48C10 encodings come from the real pinned DDX.
The optional framebuffer status area remains separately qualified.

The focused owner, Mesa, shadow, 2D owner, family/DDX, reset, qualification
and cost commands passed. Exact commands are in the report's Round 3 table.
The optional ASan owner harness retains its prior link failure; an extra broad
render3d run was interrupted in the background-probe model and is incomplete.
Coverage:
owner variants 88/89 exercise desktop OPEN, clean session END and default shadow
attempts; 90/91 retain the two-failure hold, including the desktop token.
`mesa_anim3d_test.c` exercises QUERY/OPEN, textured alpha drawing and presentation
through complete Mesa and the verifier at chipset 1-7, with no software spans,
fallback or rejection. `savage_shadow_test.c` exercises page enable/proof/off and
broken-page fallback for all seven DRI classes, alongside the existing T23 tests.
Host models do not establish silicon timing or rendering correctness. LeakSanitizer
and H1 evidence require the exact outside-sandbox commands in the report; no
image, QEMU or hardware evidence is claimed in this round.
