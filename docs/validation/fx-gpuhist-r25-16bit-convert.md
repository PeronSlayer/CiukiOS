# fx-gpuhist round 25: 16-bit layout conversion of DRM presents

Decision (lead, round 25 item 5): a family's 16-bit client whose layout is not the desktop's (r5g6b5 vs x1r5g5b5) is
converted as the X server does, not copied raw and not refused. Round 24's refusal at window OPEN is lifted.

## Sources

- X server: a copy between two formats is XRender Composite, which ends in pixman:
  xorg-server `fb/fbpict.c` `fbComposite` (vendored copy:
  `third_party/xf86-video-intel-2.21.15/upstream/src/sna/fb/fbpict.c`, `pixman_image_composite`). X core
  CopyArea/Present between drawables of different depth (15 vs 16) is a BadMatch, so no raw copy exists there.
- pixman 0.42.2 (https://www.cairographics.org/releases/pixman-0.42.2.tar.gz): `pixman/pixman-access.c`
  `convert_pixel`/`convert_channel` (lines about 240-330) and `pixman/pixman-private.h` `unorm_to_unorm` (line 1004):
  a channel with more bits keeps its top bits (`val >> (from - to)`); one with fewer expands by replicating its high bits
  into the low ones. x1r5g5b5 reads ignore bit 15 and writes put 0 there.
- Result: r5g6b5 -> x1r5g5b5 `((p >> 1) & 0x7fe0) | (p & 0x1f)`; x1r5g5b5 -> r5g6b5
  `((p & 0x7fe0) << 1) | ((p >> 4) & 0x20) | (p & 0x1f)`.
- Reference check: `build/codex/r25/A/pix/pixverify.c` runs `pixman_image_composite32(PIXMAN_OP_SRC)` for all 65536
  values in both directions against the formulas: 0 mismatches (system pixman 0.46.4; log
  `build/codex/gpuhist-r25-A-pixverify.log`).

## Implementation (kernel, one place)

`src/kernel/drivers/video/drm/drm.c`: `drm_present_conversion` (which way, from `fb->green_size` 5/6 and
`render3d_backend.drm_window_x1r5g5b5`), `drm_present_convert` (in place on the scanout mapping, two pixels per access).
Called from the shared dispatch after the family's own copy succeeded: `CIUKI_DRM_PRESENT` and `PRESENT_PLANE` (whole mode),
`drm_present_window` (visible boxes, repaints included). Not for the desktop's own client (renders the screen's layout),
nor for a queued (`R3D_WINDOW_ASYNC`) copy, nor when the copy failed. Unusable scanout (no mapping, RAM shadow, short
pitch) -> `-EOPNOTSUPP`; bad boxes -> `-EINVAL`, before any pixel is touched. `display_drawable.c` no longer refuses the OPEN.

## Design choice and limits

The families copy with their own engines, so the conversion cannot be a source-to-destination composite in one pass; it
is the same per-pixel function applied to the destination after the copy (the result equals the composite, the pixels
differ transiently for the duration of the conversion). Needs the engine idle at return (the copies complete in their
request except the desktop's queued one) and the scanout CPU mapping valid for the present's duration (as the lease and
the drawable lock hold today); not proven on silicon.

## Tests

`tests/host/drm_present_convert_test.c` (run by `test_gpuhist_window_present.py convert`): all 65536 values both ways vs a
transcription of pixman's code; scanout model (full screen, boxes at every parity and width, both directions, untouched
pixels and row padding, refusals); through `drm_dispatch`/`drm_present_window` with a fake family. Updated:
`display_drawable_test.c` (the OPEN is not refused), `mach64_window_present_test.c` (the rule `drm_present_conversion`).
