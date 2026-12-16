# Slow lease paints

Boot 179 line 1322 binds window 75832 as `gdi-resident-window`.
USER's `window_gdi_call` keeps an authoritative RAM surface and uploads
admitted damage to offscreen rows. A buffered primary can instead acquire
a stale front from DirectDraw. Replay both. The 605 ms interval at lines
1635–1638 includes 496 fault attempts but only 15 ms in fault service.
The log contains no fault addresses, memory classes or API boundaries.

## Source decisions

- Windows 98 Resource Kit, chapter 28, Graphics Subsystem
  (`wrkc28_8.htm` lines 73–85) places generic drawing in the depth-specific
  DIB engine. Wine 10.0 [window DC operations](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c#L891-L1089)
  and [clipped copies](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/bitblt.c#L473-L555)
  work on the window surface. Keep existing coherent RAM shadows and
  avoid obtaining pixels for format, palette and extent queries.
  [GetDIBits](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdibits)
  reads its bitmap, even with a window DC as the colour context.
- Wine [DIB allocation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dib.c#L1534-L1562)
  separates a mapped section from private committed memory.
  [VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc)
  distinguishes commit from first physical access. The pinned Wine
  [heap](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/heap.c#L1002-L1030)
  commits a fresh large region without the small-block zeroing loop.
  Ensure private DDB storage has actually been written before returning.
  Private DIB sections already receive a full clear in `gdi_alloc_pages`.
  Preserve [file mapping contents](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createdibsection).
- Use the existing resident-only diagnostic trap for scalar GDI endpoints.
  Attribute by GUI owner and freeze with the page at PUBLISH. Emit only
  during the existing post-unlock DRAIN. Keep CPU readback distinct from
  device copies. Never infer a CPU read from an access to coherent RAM.

## Reading the next trial

Find the lease window by its display phase and process. Join
`[user32] paint-time`, `paint-gdi` and `paint-call` on pid, tid, hwnd
and start_ms. The associated `paint-page` follows in the same drain.
Keep `paint-wait`, `[gdi32] conversion`, `[prof]` and activity records
for the same interval. A page at or above 50 ms emits a summary plus up
to eight calls in decreasing wall time. Every per-kind triple is the
completed count, total wall microseconds and fault attempts. The
details include source and destination types only as numeric
categories. The collector tests compare the real emitted lines before
and after scrubbing.

| Field | Interpretation |
| --- | --- |
| kind | 0 other, 1 bitmap creation, 2 deletion, 3 fill, 4 BitBlt, 5 StretchBlt, 6 DIB output, 7 SetDIBits, 8 GetDIBits, 9 masked or parallelogram copy, 10 transparent copy, 11 alpha, 12 text, 13 pixel, 14 surface move or copy |
| src_kind, dst_kind | 0 absent, 1 DIB input or output, 2 DIB section, 3 system DDB, 4 external memory DC, 5 ordinary window, 6 resident primary, 7 offscreen resident window, 8 display DC |
| src_fmt, dst_fmt | 0 absent, 1 indexed, 2 RGB555, 3 RGB565, 4 BGR24, 5 BGRX32, 6 other bitfields. Use the bpp fields for indexed depth |
| brush, clips | Zero means no brush, otherwise LOGBRUSH style plus one. Clips count device-space intersections with the requested rectangle |
| wall_us, user_us | Outer locked interval including deferred resident writes. Calibrated cycle time with tick fallback. User CPU is sampled in millisecond ticks and converted to microseconds |
| vram_read, vram_write, device_copy | Owner CPU readback bytes, bytes written and device-copy subset. A flip adds zero. Buffered writes deferred to USER appear only at transfer time |
| peer_read, peer_write | Concurrent transfers by other threads of the process, including any publisher. These can cover unrelated work |
| pf_image, pf_map, pf_shared, pf_private, pf_stack | Validated fault attempts by extent class. Rejected attempts can leave a remainder against paint-time. pf_cow is the subset with the shared write-protection fault signature |
| dropped, suppressed | Call details displaced or lost, and whole page reports lost to the existing publication budget, respectively |

Memory is fixed at 16 live slots and four frozen reports per process.
BEGIN uses state already reserved at image load. Module loads and map
changes refresh the sampling map. The paint path does no loader walk.
The scalar trap reads resident RAM once and never pins it or copies
a result back. A missing marker loses detail. The publisher freezes
the endpoints at PUBLISH. DRAIN emits auxiliary records after unlocking
with the nonwaiting UART path. Existing presenter discard rules and
the four-page admission limit per second still apply.

Run `tests.host.win32.test_hlpaint` and
`tests.host.test_presenter_display.PresenterTests.test_resident_primary`.
The first compares complete backing bytes with a63f8c7f2, including both
resident configurations, and probes the public raster calls with a stale
front. The second runs the production lease presenter and fbdev against
independent video storage, including gamma and refused mappings.
