# fx-glcost: per-frame system calls in opengl32 and Wine debug text cost

Host evidence for directive fx-glcost (base d6619b162). The T23 numbers that
started this lane (GTA III about 25 frames a second, CPU-bound; about 22
VM_ALLOC/VM_FREE/COUNTER/WAIT entries a frame in `[3d] ops`) come from the
directive; this record holds only what was measured on the host.

## Sources followed

- Wine 10.0 `include/wine/debug.h` (`__WINE_DPRINTF`, `wine_dbg_vlog`): text is
  formatted only when `__wine_dbg_get_channel_flags(channel) & (1 << class)`;
  `wine_dbg_vlog` formats only when `__wine_dbg_header` does not return -1.
  Wine 9.0 is the same in these parts.
- Wine 10.0 `dlls/ntdll/thread.c` and `dlls/ntdll/unix/debug.c`
  (`__wine_dbg_get_channel_flags`): channels start with the INIT bit (bit 7);
  the first query resolves the flags once and stores them in the channel. The
  default is `ERR|FIXME` (`unix/debug.c:61`, `default_flags`).
- Wine 10.0 `dlls/ntdll/heap.c`: `HEAP_MIN_LARGE_BLOCK_SIZE =
  HEAP_MAX_USED_BLOCK_SIZE - 0x1000` (0x7eff8, about 508 KB on i386); smaller
  blocks come from the heap's committed subheaps without a kernel call, larger
  ones are mapped one by one.
- Wine 10.0 `dlls/opengl32/wgl.c` and `unix_wgl.c`: opengl32 allocates with the
  C runtime (`malloc`/`calloc`), which `dlls/msvcrt/heap.c` (`msvcrt_init_heap`)
  takes from a private `HeapCreate(0, 0, 0)` heap.
- Mesa 7.11.2 `src/mesa/main/bufferobj.c` (`_mesa_buffer_data` reallocates the
  buffer store), `src/mesa/main/imports.c` (`_mesa_align_malloc`).
- Wine 9.0 `dlls/wined3d/buffer.c` (`buffer_conversion_upload`: one
  `heap_alloc(resource.size)` and `heap_free` per conversion upload),
  `wined3d_main.c:118` (CSMT on upstream) and CiukiOS's
  `third_party/wine9-d3d/ciuki-platform.patch` (CSMT off).

## Decisions

1. opengl32's `gl_alloc` takes its blocks from a private heap made once per
   process with `HeapCreate(0, 0, 0)` (the msvcrt model above) instead of one
   services allocation (W32_VM_ALLOC) and one W32_VM_FREE per block. The heap is
   destroyed at DLL detach when no block is live. A host model without
   HeapCreate keeps the services path (same pattern as gdi32 `gdi_heap`).
2. The CPU provider's present copy (one frame, 600 KB at 640x480x16) is kept
   between frames and grown only when a larger frame needs it, as
   `sdk/mesa/device.c` keeps its staging buffer. Before, it cost one VM_ALLOC and
   one VM_FREE a frame and was above the heap's large-block threshold, so moving
   it to the heap alone would not have removed the kernel calls.
3. ntdll's `__wine_dbg_get_channel_flags` resolves a channel's flags once and
   stores them, as upstream does. Default classes are `ERR|FIXME` on every
   channel, plus WARN on `d3d` and `winediag` (the two channels whose WARN lines
   feed the fx-gtad3d wine-text record), the same as running upstream with
   `WINEDEBUG=warn+d3d,warn+winediag`. `__wine_dbg_header` returns -1 for a
   message no CiukiOS record keeps, so `wine_dbg_vlog` skips `vsnprintf`.
   Sites that were looked up and are not in the wine-text table are cached by
   function-name pointer (64 slots), so a repeated WARN costs one compare.

   The buffer is process-wide; every present runs under opengl32's process
   GL lock (`GL_GUARD` in `w32_gl_swap`), and `gl_release_present` and DLL
   detach free it. `tests/host/win32/gl/perfgl.c` used to expect every
   converting swap to allocate; it now checks that a further converting swap
   allocates nothing and that a failed first allocation still fails the swap.

## Measurements (host)

Bench: `tests/host/glcost_bench.py` with `mesa_glcost.inc` over the
production opengl32, the real Mesa 7.11.2 Savage driver and the kernel DRM
verifier; 5 warm-up frames, 30 counted frames; `--before` builds the base tree.
Per frame:

| Loop | VM calls before | VM calls after | render3d | Mesa C runtime allocs |
| --- | --- | --- | --- | --- |
| Half-Life immediate mode (268 fans) | 0 | 0 | 5.0 | 0 |
| Quake III compiled arrays (500 surfaces) | 0 | 0 | 6.7 | 500 small |
| WineD3D-style fixed function (200 draws, glGetError after each call) | 0 | 0 | 6.0 | 2 small |
| 256x256 glTexSubImage2D per frame | 0 | 0 | 9.0 | 0 |
| CPU provider, 16 bpp present | 2.00 (614416 bytes) | 0 | 0 | 0 |

No loop makes a wait/wake system call; no Mesa allocation reaches the large
block size. On Savage, opengl32 and Mesa make no per-frame VM system call: the
VM calls the T23 shows for GTA III come from outside opengl32 (see remaining
sources below).

Debug text: `tests/host/win32/wine_debug_bench.py` replays the `debug.h`
sequence with the production ntdll code (i686, -O2, host Ryzen 7 7800X3D),
nanoseconds a message:

| Message | Before | After |
| --- | --- | --- |
| WARN d3d_perf, no arguments | 33.1 | 2.0 |
| WARN d3d8, four arguments | 141.5 | 1.8 |
| WARN d3d, debugstr argument | 296.9 | 175.8 |
| FIXME quartz, float argument (repeat) | 142.7 | 6.3 |

The d3d row keeps its argument evaluation because WARN stays on for `d3d`.

## Remaining per-frame kernel entries in the GL path

- WineD3D 9 conversion uploads: `buffer_conversion_upload` allocates the whole
  buffer size for each upload of a converted (XYZRHW, or D3DCOLOR without
  `GL_EXT_vertex_array_bgra`) vertex buffer; above 0x7eff8 bytes that is a
  VM_ALLOC/VM_FREE pair a call. Upstream Wine 10 removed buffer conversion; no
  user-mode fix to port without that rework.
- `QueryPerformanceCounter` (W32_COUNTER): a kernel call on Windows 98 and XP
  as well; kept.
- W32_WAIT: not produced by opengl32 or Mesa on the host, and WineD3D's command
  stream thread is off in CiukiOS. The waits come from other threads (audio,
  game threads, critical sections).

## How the T23 shows it

`[3d] vm runtime=` and `[3d] ops` entries 3.x/4.x drop by two a frame on the CPU
provider; `[prof]` and `[3d] prof64` lose the msvcrt `vsnprintf` and ntdll
debug entries; `[3d] calls user_ms` falls by the formatting time.
