# Integration 12 host reconciliation

## Sources checked before implementation

- Microsoft, [The Update Region](https://learn.microsoft.com/en-us/windows/win32/gdi/the-update-region): retain invalid pixels until they are repainted. Incremental output must equal the complete current scene. The existing desktop window-model oracle remains the acceptance criterion.
- Microsoft, [SetStretchBltMode](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setstretchbltmode): deleting scanlines and averaging source coverage are distinct operations. Preserve the merged DOS Fit filter; invalidate every destination row with any changed contributor. This reference does not establish historical driver support for a particular filter.
- Microsoft, [About Cursors](https://learn.microsoft.com/en-us/windows/win32/menurc/about-cursors): cursors may be static or animated, and CUR/ANI files are legitimate cursor inputs. The two supplied ANI assets belong to the existing system component and its source archive. CD eligibility must continue failing closed for unmapped paths.
- Microsoft, [SOUNDSENTRY](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-soundsentrya), distinguishes Windows 95/98 from NT/2000, including full-screen VM effects. The Windows 98 Resource Kit, Appendix H, `wrkapph_3.htm`, “Features for Replacing Sounds with Visual Cues”, independently describes the visible notification and Control Panel setting. Read from the owner's extracted text; no text or media is redistributed.

## Integration decisions

The merged SoundSentry feature extends the sources covered by notifications. Keep its existing kernel authorization: `AUDIO_NOTIFY_SOUND` reports only the caller's own stream with a kernel-supplied pid; `MIXER_GET_SOUND`, `MIXER_REPORT_SOUND` and `MIXER_SET_SENTRY` require the designated desktop. Each selector has one census mapping to the existing production audio harness. Do not broaden these rights to all administrators or arbitrary session processes.

Call 99 selector 11 is now the published font service, so the unknown-selector probe starts at 12. Its default-denial expectations remain unchanged.

The language indicator is independently selectable from the keyboard switching shortcut. Fixed-icon tray fixtures must set `language_indicator` explicitly, and their indicator-specific rows enable it explicitly.

Start activates the taskbar's shared topmost band. Its damage test includes that bar alongside the menu and focus cues, retaining the pixel-union and maximum-area assertions.

Golden reconciliation and exact host commands/results, including nonzero exits and sandbox limitations, are recorded in `build/codex/integ12-glue3-report.md`. No guest or image evidence is claimed by this worktree.

The DOS Fit row-17 replay exposed a host-presenter defect: `upload` and its RGB565 counterpart ignored the PRESENT source descriptor and always read desktop RAM with the desktop stride. Production `direct_present` intentionally supplies the DOS client's surface and its local source coordinates, leaving desktop RAM stale until settlement. The fixture now resolves the descriptor and stride on both paths. Keep the filter and the production direct-present optimization; the five-presenter full-redraw comparison checks the result.

## Golden reconciliation

91 pins were updated only after exact reproduction of every prior hash and visual comparison of the old/current rasters. The allocation and scanout latency thresholds were retained.

| Frames | Count | Changed area and cause |
| --- | ---: | --- |
| About credits | 4 | Uppercase language-label ink, 14 × 9 pixels. |
| Bars (both themes, both sizes, both depths) | 8 | Same label; hashes are of raw XRGB, not the quantized RGB565 preview. |
| Desktop transfers | 12 | Same label. |
| Media notifications | 36 | Same label, including its shifted position when the media slot is present. |
| Boot/memory-footprint frames | 9 | Same label; no allocation budget changed. |
| Compositor original scenes | 2 | Same label. |
| Control Panel game/startup properties | 4 | Retained focus outlines on the clicked control and the former default button. |
| Recycle Bin UI | 9 | Files Undo/navigation dropdowns/address history; synthetic Modified fields follow the fake VFS's node-index timestamps after the new settings nodes are created. |
| Transients | 7 | Same label; the task tooltip scene also includes the merged About version/build copy. |

The exact frame names, changed row bands and former/current hashes are in the implementer's report and `build/codex/glue3-frame-decisions.json`. Rendering diagnostics and their temporary snapshots are not guest evidence.

## Further host facts found by the complete run

The uppercase `EN` label can occupy a 16-pixel advance and therefore uses the existing regular-face fallback instead of the bold face. In the 320-pixel Platinum fixture it has zero fully opaque white pixels, but visible antialiased strokes. Microsoft [GetGlyphOutline](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getglyphoutlinea) documents grayscale glyph bitmaps and distinguishes character-cell metrics from glyph placement. The tray fixture now accepts the full 16-pixel advance and measures equivalent white coverage over the navy box; its minimum remains eight opaque pixels of equivalent ink. Geometry, centering, background, neighbor spacing and damage assertions remain active. No font or label renderer changed.

The new ANI records also need their own source-hash branch in the desktop payload oracle: they are byte-identical assets under `assets/cursors`, not files produced by the desktop ELF build manifest.

Existing canonical native artifacts were reused without an image or application build. Their `llvm-size` diagnostic strings contain absolute paths; a local relocated manifest changes only those display paths, preserving every input and payload hash. The original manifest hash and relocation count are retained in `build/codex/glue3-artifact-relocation.json`.

The full Win32 run also found media harness link failures after `waveOutOpen` gained the merged `CiukiAudioNotify` call. The media harness already substitutes the process audio singleton and device runtime (`CiukiAudioAcquire`, lock/unlock, focus and transport); its corresponding notification boundary now verifies the `CIUKI_SOUND_WAVEOUT` kind and zero caller HWND and records delivery. The MCI replay requires a delivered sound notification independently of its MCI callback notifications. The production wave/runtime implementations and existing trace goldens are unchanged; the dedicated audio runtime harness continues covering full SoundSentry routing.
