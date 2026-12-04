# fx-q3fps30 — the per-frame cost of a full-screen OpenGL game that is not the game's or the GPU's

Directive `docs/directives/fx-q3fps30.md` (2026-12-04). Worktree `wt/q3fps30` from `d3639f544`.
Evidence: the trial machine's network log of package upd13f, build `d3639f544fe6`, boot 122 (private, read
only, never copied here; the figures below are aggregates of its per-second records). Quake III 1.32 is pid
27: 308 seconds of play at 800x600x16 (log lines 4244-18060) and 83 seconds at 1024x768x16 (lines
18739-22089), seconds with fewer than 10 frames (loads, menus opening) left out. Every figure under
"expected" is an expectation for the next package, not a measurement.

## 1. Sources

- Quake III Arena, GPL source release:
  [win_main.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_main.c) `Sys_GetEvent`
  (when its queue is empty every call pumps the window messages with `PeekMessage(PM_NOREMOVE)` +
  `GetMessage`, then calls `Sys_GetPacket`),
  [win_net.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_net.c) `Sys_GetPacket`
  (one `recvfrom` on the IP socket and one on the IPX socket, both made nonblocking with `FIONBIO`;
  `WSAEWOULDBLOCK` is "nothing to read"),
  [win_glimp.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c)
  `GLimp_EndFrame` (one `SwapBuffers` a frame, no front-buffer drawing in the file),
  [ui_video.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/q3_ui/ui_video.c) the "Normal"
  preset (`r_picmip 1`, `r_lodBias 1`, `r_subdivisions 12`, lightmaps, `GL_LINEAR_MIPMAP_NEAREST`, default
  colour depth). No setting of the game is changed by this work.
- Windows: [GetKeyState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeystate)
  ("The key status returned from this function changes as a thread reads key messages from its message
  queue"), [AttachThreadInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-attachthreadinput)
  (threads share their input state only while attached; "key state ... is reset after a call to
  AttachThreadInput"). The input state belongs to the calling thread's queue; reading it is no request to
  another process. Wine moved the same reads off its server for the same reason (win32u `NtUserGetKeyState`
  on the thread input's shared memory; wine-gitlab merge requests 6036 and 8802, "Avoid calling server in
  NtUserGetKeyState() when input keystate is in sync",
  <https://list.winehq.org/archives/list/wine-gitlab@list.winehq.org/>).
  This is the Windows 9x and NT USER model alike; nothing here depends on NTVDM or on V86 sessions.
- lwIP 2.2.1 `src/api/api_lib.c` `netconn_recv_data` 597-611 (the pinned copy the kernel builds): with
  `NETCONN_DONTBLOCK` an empty receive mailbox is `ERR_WOULDBLOCK` in the caller's thread, unless an error is
  pending or the mailbox is closed. Linux `net/ipv4/udp.c` `udp_recvmsg` ->
  `__skb_recv_udp` returns `-EAGAIN` from the caller's context when the queue is empty and `MSG_DONTWAIT` is
  set (<https://elixir.bootlin.com/linux/v6.1/source/net/ipv4/udp.c>).
- Mesa 7.11.2 `savageioctl.c` `savageSwapBuffers` 440-474 and Linux `savage_state.c` `savage_dispatch_swap`
  (the pinned copies, read for section 5; not changed).

## 2. The frame budget (trial machine, upd13f)

Seconds the driver classified `bound=cpu` (247 of 308 at 800x600, 79 of 83 at 1024x768). CPU by the 1 kHz
sampler of `[3d] tasks`/`[3d] calls`; driver parts by `[3d] driver`/`[3d] control`.

| per frame, ms | 800x600 (27.7 frames/s, 36.0 ms) | 1024x768 (20.7 frames/s, 48.4 ms) | whose |
| --- | --- | --- | --- |
| game thread, user mode (game, opengl32, Mesa) | 14.9 | 17.0 | the game's and upstream Mesa's |
| game thread, kernel | 10.3 | 15.8 | |
| - of it FIFO credit wait | 0.4 | 4.1 | the GPU's (backpressure, Linux waits the same way) |
| - of it verifier and re-emission (`verify_us`) | 1.9 | 2.4 | upstream (Linux `savage_state.c`) |
| - of it PIO emission and the rest of the submission | 6.5 | 8.9 | the bus (fake DMA, upstream) |
| desktop process | 4.8 | 8.4 | **ours** |
| display worker | 0.3 | 0.3 | ours, small |
| not sampled (other tasks and idle) | 5.0 | 5.8 | partly **ours**: the socket worker serving `recvfrom` |
| `recvfrom` wall time inside the above | 2.4 (312 calls/s, 66 ms/s) | 2.3 (227 calls/s, 48 ms/s) | **ours** |

The desktop under the lease (248 two-second `[desktop] lease` records, 500 s): 74 turns a second, 58 of them
woken by one message of the game, 98 % of those messages opcode 135 (`DESK_V3_THREAD_INPUT`), 2.1 ms of
desktop time a turn. The desktop's CPU follows that traffic (correlation 0.84 over 281 seconds):

| thread-input messages a second | seconds | desktop ms/s | frames/s |
| --- | --- | --- | --- |
| under 20 | 53 | 32 | 39.0 |
| 20-50 | 38 | 109 | 22.1 |
| 50-80 | 96 | 152 | 23.9 |
| 80-110 | 64 | 206 | 20.6 |
| 110 and more | 30 | 263 | 17.9 |

The sender: USER asked the desktop for the thread's input record (`CIUKI_USER_INPUT_GET`) in `GetKeyState`,
`GetKeyboardState`, `GetFocus`, `GetActiveWindow`, `GetCapture` and for every key message `PeekMessage`/
`GetMessage` removed, and then sent the changed key state back (`SET`, mask `KEYS`): two to three round
trips for each key message, so a held movement key (30 repeats a second) alone cost 60 or more desktop
turns a second.

## 3. What was removed

1. **Thread input state without a round trip** (`sdk/win32/user32/runtime.c` `u32_shared_input`,
   `u32_shared_input_set`, `u32_input_attached`; `apps/desktop/thread_input.h` `desk_ti_private`,
   `desk_ti_request`; `apps/desktop/client.c` `thread_input_publish`; `abi.h` `CIUKI_USER_INPUT_PRIVATE`).
   The desktop keeps the record because attached threads of several processes share one. It now says in every
   answer and notification whether the thread is alone in its input group. While it is, only the thread's own
   requests can change the record, so USER answers the reads from its copy and keeps key-state updates in the
   process. Focus, activation and capture changes still go to the desktop (it routes input by them). An
   attached group, a refused request and an older desktop (no flag) keep the round trips. The flag is accepted
   from the desktop only (`protocol.c` `v3_parse`); a request carrying it is refused as before.
   Decision on the one visible difference: a key update made between another process's `AttachThreadInput`
   and this thread reading that notification is not published to the new group; the attach clears the
   group's key state anyway (the documented reset), and the next key message sets it again.
2. **Empty nonblocking datagram receive in the caller** (`src/kernel/net/lwip/sockets.c` `receive_empty`,
   `socket_io`). Every receive was handed to the socket worker and waited for it. A nonblocking receive on a
   UDP or IPX datagram socket with nothing queued now returns `-EAGAIN` from the calling thread: for UDP the
   conditions are `readiness()`'s own POLLIN test plus lwIP's two exceptions (pending error, closed mailbox);
   for IPX a zero-byte peek of the endpoint, which returns exactly what the receive would. Queued data, a
   peek, a blocking receive, a pending error, shutdown, close and a network that is down take the worker's
   path unchanged. Not changed: the three pins of the call's user buffers and the Winsock facade's
   descriptor lease (`F_DUPFD_CLOEXEC`, `close`), 2 ms/s each in the record.
3. **Diagnostics only**: `[desktop] lease-wakes` names the source of the lease turns woken by neither input,
   a client nor a timer (12 a second in the log, unexplained by it); `[user32] thread-input` beside the
   `empty-peek` record counts local reads, local key updates and round trips.

## 4. Expected effect

| | 800x600 | 1024x768 |
| --- | --- | --- |
| desktop, ms per frame | 4.8 -> about 1.2 | 8.4 -> about 1.6 |
| `recvfrom`, ms per frame | 2.4 -> about 0.3 | 2.3 -> about 0.3 |
| frame, ms (frames/s), CPU-bound seconds | 36.0 (27.7) -> about 30.3 (33) | 48.4 (20.7) -> about 39.6 (25) |

The desktop floor (32 ms/s) is what the log shows in the seconds with little thread-input traffic. The
1024x768 figure assumes the GPU keeps up with the faster CPU; section 5 says why that is not certain.

## 5. What stays, and what a stable 30 frames/s at 1024x768 still needs

- **The GPU's own time.** At 1024x768 the CPU already waits 4.1 ms a frame for FIFO credit (0.4 ms at
  800x600), and `pending_us` covers nearly the whole frame in the heavy scenes. The seconds classified
  `bound=gpu` at 800x600 run at 26-36 frames/s with 25-36 ms of engine time a frame; the same scenes at 1.64
  times the pixels are GPU-limited below 30 whatever the CPU does.
- **Two full-screen engine copies a frame, one of them ours.** A lease's swap is Mesa's `SAVAGE_CMD_SWAP`
  (back plane to the client's private front plane) followed by the kernel's copy of the private front to the
  scanout (`savage3d_owner.c` `mesa_present_source`, `savage3d.c` `mesa_present_from`). Upstream copies once,
  back to the visible front. The interface for one copy exists (`CIUKI_DRM_PRESENT_PLANE` of the back plane,
  used by the Direct3D flip chains; Savage, i810, UniChrome and Matrox implement it). Using it for WGL swaps
  skips an upstream call and leaves the private front plane stale for front-buffer reads and drawing, and
  the presenter's lease bookkeeping (`display_present.c`) is tied to `CIUKI_DRM_PRESENT`. Not done here: it
  is a deviation from the upstream swap sequence and needs the lead's decision and a hardware measurement of
  the copy's engine time first.
- **The remaining lease turns** (13-16 a second, about 2.4 ms each) and the 12 % of each second the sampler
  does not attribute (other processes, kernel workers, idle; a background messaging client was running).
- The kernel profile addresses of `[3d] prof64` could not be named: no kernel image of build `d3639f544fe6`
  is kept on the workstation.

## 6. Host tests

- `tests/host/win32/user32/q3fps30_test.inc` (in `test_user32.py` `test_production_user32`): 64 frames of
  two key messages and seven input-state reads send 0 desktop requests (832 with the local path disabled);
  capture changes are still published once; an attached group asks on every read and publishes key
  updates; detach makes both threads private again; a refused request makes the next read ask.
- `tests/host/desktop/thread_input_test.c`, `w32gaps_thread_input_test.inc` (`test_thread_input.py`): the
  flag on answers, on the notifications of attach, detach and a peer's exit through the whole desktop path,
  refused in a request, accepted by the parser from the desktop only.
- `tests/host/lwip/q3net_suite.inc` `q3net_frame_poll` (`run.py --case fx-q3net`): 384 empty UDP and IPX
  polls, 384 answered by the caller and 0 handed to the worker (before: 384); arrival, sender, `MSG_PEEK`
  and `WSAEMSGSIZE` unchanged and through the worker.
- `tests/host/desktop/v3_test.c`: the `lease-wakes` line, absent without such wakes, dropped whole when the
  buffer has no room.
