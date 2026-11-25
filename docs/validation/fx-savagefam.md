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
| `savage3d_owner_test.c` variant 88 | A Savage4 admitted as upstream DRI by the boot worker: no native probe, no probe marker, heap and BAR1+32 MiB aperture proved and given back; native contexts not admitted (`qualified` false, `drm_qualified` true); OPEN with chipset 3, zpp = cpp only, no desktop animation client; the session attempt begun at OPEN, ended at the clean close; an earlier boot's unfinished session turns the boot to software and is cleared | a real Savage4 board session |
| `savage3d_owner_test.c` variant 89 | A Savage3D (8a20) admitted the same way: framebuffer and MMIO in BAR0, the tiled aperture at BAR0 + 32 MiB proved and given back, `savage3d_family_heap`'s 16 MiB bound of the Savage3D series (32 MiB refused; the Savage4 family accepts 32 MiB; the SuperSavage is refused there, it keeps its own rule); OPEN with chipset 1 at RGB565/D16, D24 with a 16 bpp colour refused (zpp = cpp), the session attempt begun and ended; no shadow-status marker I/O (variants 88 and 89) | a real Savage3D/MX/IX board session |
| Variants 1-87 of the same harness, `test_render3d.py`, the Savage DDX/owner/shadow/reset/qualification/cost suites | the SuperSavage path is unchanged | |

## Evidence still needed (per class)

| Class | QEMU | Real board / tester log |
| --- | --- | --- |
| Savage3D (8a20/8a21), Savage/MX/IX (8c10-8c13) | none (no Savage model in QEMU) | a boot with `3d=probe` and one GL title: `[3d] admission source=upstream_dri family=s3d`, `[3d] mesa open`, `[3d] mesa close`, frames; MM48C04 event progress |
| Savage4 (8a22) | none | same lines with `family=s4`; AGP heap where the bridge comes up |
| ProSavage/KM133 (8a25/8a26), Twister (8d01/8d02), ProSavage DDR (8d03/8d04) | none | same; integrated parts with shared memory (heap from `SavageCheckAvailableRamFor3D`) |
| SuperSavage (8c2e, T23) | unchanged | acc-t23 and the T23 trial as before |
