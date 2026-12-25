# upd13d Round 5: fullscreen scanline padding

## Sources and decision

The [X.Org Savage 2.3.9 release](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2)
is the imported driver's authoritative source. Its unmodified
`src/savage_xaa.c:563–588`, `SavageSubsequentSolidFillRect`, submits the
requested rectangle's `x`, `y`, `w` and `h` through `BCI_X_Y` and `BCI_W_H`;
the bitmap descriptor supplies the stride separately. It does not expand
the rectangle to the pitch. The same routine was checked online in the
[upstream repository mirror](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_xaa.c),
and the release is listed in the [X.Org archive](https://xorg.freedesktop.org/releases/individual/driver/).
The local release file's SHA-256 matches `SHA256SUMS`:
`5e686a609fe8967afdd9c9eff466c378798cd09921e6a97621bad3961caf149a`.

CiukiOS agrees with this contract: `fbdev_present_black` supplies a
`width` by `height` rectangle; `fbdev_change_clear` zeroes only
`width * ceil(bpp / 8)` bytes per row. Keep those paths and the Savage
fixture's `0xa5` scanline guards.

## Cause and correction

The common lifecycle harness seeded its previous picture with
`memset(model->pixels, 0x5a, device.size)`. On Savage's 96 by 64,
32-bpp model, each 512-byte row has 384 visible bytes and 128 padding
bytes. That test write overwrote the fixture's padding before the
production handoff or driver fill ran. The reproduction logged 24,576
guard failures across three closes; the fixture's nonfatal `CHECK` macro
allowed the lifecycle executable to exit zero despite those messages.

The harness now seeds only visible bytes. It snapshots each selected
model's original padding and asserts that it remains unchanged after
seeding, every retained driver frame, and the black grant/revoke handoffs
on both callback and same-layout fallback paths. This makes padding
corruption fail the lifecycle executable directly. The original model
guards remain intact. The lead's `RTLD_NODELETE` change is preserved.

## Evidence boundary

`build/codex/upd13d-report.md`, Round 5, records exact commands, results,
all-family coverage and outside-sandbox sanitizer reruns. This is host
model evidence; no image, guest or hardware validation was performed.
