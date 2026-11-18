# fx-q3perf4: Quake III CPU cost

Status: host-tested on 2026-11-18. The T23 records to check are at the end.

## Evidence

The evidence is two private trial logs from 2026-11-18. Only the `[3d]` records of the second log were read, plus the `[3d]`, `[agp]` and `[kernel]` records of the first one. No log content is copied here.

Across 98 gameplay seconds of the second log, per second:

| Consumer | CPU |
| --- | --- |
| Quake III threads | 429 ms + 35 ms |
| `display-watchdog` (the game's 3D/DRM jobs) | 215 ms |
| desktop thread #47 | 150 ms |
| desktop thread #52 | 32 ms |

Of the display worker's DRM control time, `verify_us` (the remainder after PIO submission and event waits) is a median 40 ms/s.

Per second, Quake III's own system calls are:

- 748 `W32_MESSAGE` `260.8`;
- 571 `W32_SERVICE`/`W32_SVC_SESSION` `512.9`;
- 377 render3d controls;
- about 250 write/read pairs (`4.0`/`3.0`), which are channel messages.

## 1. The 61 ms memset stretch

In the first log, `[kernel] stretch_max_ms=61 task=display-watchdo eip=c047994e` resolves to `memset` (`lib/string.c:99`, image `5f238c27`). It falls in the window of `[agp] alloc handle=1 bytes=16777216 pages=4096`, Quake III's 16 MiB AGP texture heap.

The Linux AGP core allocates each backing page with `alloc_page(GFP_KERNEL | GFP_DMA32 | __GFP_ZERO)`: [drivers/char/agp/generic.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/generic.c?h=v6.1.100) `agp_generic_alloc_page`. A `GFP_KERNEL` allocation may sleep (`might_sleep`, a voluntary reschedule point). The CiukiOS platform (`src/kernel/drivers/agpgart.c` `platform_alloc_pages`) cleared every page with one `memset`, with no safe point, on a non-preemptible kernel: 4096 pages in one uninterrupted stretch.

**Fix:** new `src/kernel/include/ciuki/kzero.h` `kzero_preemptible`. It clears in 64 KiB pieces and calls `kpreempt_point()` after each, which does nothing with IF=0 or under a hold. The platform uses it; an allocation without zeroing gets one safe point.

**Test:** `tests/host/kzero_test.c`, run by `test_agpgart.py` `test_heap_clear_safe_points`. A 16 MiB clear gives 256 safe points, at most 64 KiB apart. A source check also refuses a bare `memset` in `platform_alloc_pages`; the old code fails it.

## 2. Command verification (verify_us)

`src/kernel/drivers/video/s3savage/mesa_drm.c` compiles the pinned Linux `savage_bci.c`/`savage_state.c` unchanged. That is the upstream verifier, with upstream algorithm and cost. In front of it, CiukiOS's `preflight` adds the guarantees recorded in `fx-mesasavage.md`:

- full texture footprints inside the client's heap;
- private target descriptors;
- finite vertices and coordinates inside the 4096 range;
- index bounds and clip boxes.

Upstream (Linux v6.1 `savage_state.c`) does less:

- texture addresses are checked when a STATE command sets them (`savage_verify_state_s4` -> `savage_verify_texaddr`);
- each draw checks only its index range (`savage_dispatch_vb_idx`);
- there is no per-vertex scan.

The preflight repeated two checks:

- `targets_valid`, with two `texture_valid` footprint walks over every mip level, ran once per draw. Its result depends only on the mirrored registers.
- `vertex_valid` ran once per index. Quake III's indexed triangle lists name each vertex several times.

**Decision:** every guarantee stays. The checks run as often as their inputs change:

- targets and textures once after each STATE command (as upstream verifies texture state when it is set);
- a vertex once per command buffer and layout (skip mask), through a stamp array (generation << 8 | skip).

A new command buffer, another layout or a STATE command always validates again. Nothing upstream does is skipped, and no CiukiOS check is removed. `mesa_drm_stats` gains `vertex_checks` and `target_checks`; `[3d] mesa close` reports them.

**Test:** `tests/host/mesa_savage_test.c` `preflight_memo`, run by `test_mesa_savage.py`.

- 50 indexed draws (3000 indices over 40 vertices) cost 1 target check and 40 vertex checks; the old code needed 50 and 3000.
- A NaN vertex first named by the last draw still rejects the whole buffer.
- A vertex proven under one layout is checked again under another (an Inf in the `s0` slot of skip 0x02).
- A STATE command that names an invalid destination after valid draws rejects the buffer.
- The old code does not compile against the new counters.

## 3. The desktop during a leased full-screen game

The `[3d]` records show the desktop's CPU but not what it serves.

`512.9` (`W32_SVC_SESSION`) and `260.x` (`W32_MESSAGE`) are kernel calls of the game's own thread: `user32/session.c` `u32_session_pump` and the kernel message queue. They do not reach the desktop process (4 and 11 ms/s in total).

The desktop work comes from three sources:

- the game's channel messages, about 250/s (`4.0`/`3.0`);
- the input events it forwards;
- its own loop turns.

Quake III 1.32 per frame (id GPL source [code/win32/win_input.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_input.c)):

- `IN_Frame` -> `IN_JoyMove` (`joyGetPosEx`) and `IN_MouseMove`;
- `IN_MouseMove` uses DirectInput, or `GetCursorPos`/`SetCursorPos` when DirectInput is missing;
- `ShowCursor`/`ClipCursor` run only on activation;
- messages are pumped with PeekMessage/GetMessage/DispatchMessage.

`DefWindowProc` answers `WM_SETCURSOR` on each mouse move with `SetCursor`. CiukiOS user32 sent `DESK_SET_CURSOR` to the desktop on every call, even unchanged ones.

Microsoft: "The cursor is set only if the new cursor is different from the previous cursor; otherwise, the function returns immediately" ([SetCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcursor)).

**Fix:** `sdk/win32/user32/icons.c` `publish` remembers the last `DESK_SET_CURSOR` per connection slot (window, generation, shape, image id, display count) and does not send an identical one again. **Test:** `tests/host/win32/user32/user32_test.c`: 100 identical `SetCursor` calls send nothing; a new shape or a visibility change sends one message.

**Trace:** a new desktop record names what the desktop actually serves under a lease:

```
[desktop] lease window_ms holder_msgs others inputs top=op:count x3
```

It is emitted every 2 s sample while a lease is held (`apps/desktop/client.c` `desk_lease_record_line`, `input.c`, `desktop.c` `performance_sample`). Test: `tests/host/desktop/v3_test.c` `lease_cost_trace`.

Most likely remaining cost: about 250 channel pairs per second is one per PS/2 event. Quake III uses DirectInput by default, and `sdk/win32/input/directinput.c` `receive()` gets each event through the desktop.

Windows 98 feeds DirectInput from the mouse VxD without the shell. The class fix is therefore kernel-direct input to the lease holder while the lease is held. That is an interface change for a separate directive, once the `inputs=` figure of the new record confirms it.

## T23 records

Play Quake III at 800x600x32 and 1024x768x16, with AGP on.

| Record | Expected |
| --- | --- |
| `[3d] second ... frames=` | fps per mode, compared with about 10.7 before |
| `[3d] control ... verify_us=` | down from a median of about 40 ms/s |
| `[3d] mesa close ... vertex_checks= target_checks=` | `vertex_checks` well below the index count; `target_checks` of the order of the STATE commands, not the draws |
| `[3d] cpu ... desktop_us=` | the desktop share, compared with about 186 ms/s |
| `[desktop] lease ... top=` (desktop log) | the opcodes the desktop still serves; `SET_CURSOR` should be gone from the top |
| `[kernel] stretch_max_ms` at the game's start, `[agp] alloc` | no `memset` stretch above about 1 ms |
