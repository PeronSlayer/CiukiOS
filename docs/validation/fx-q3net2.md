# fx-q3net2: Quake III per-frame wsock32 calls and the deferred BCI queue copy

Research and implementation record, 2026-12-07 (directive `docs/directives/fx-q3net2.md`,
the two proposals of fx-q3fps4). Host evidence only; the trial machine confirms.

## 1. wsock32: one native call per nonblocking per-frame call

### Sources (Wine 10.0, `build/external/wine-10.0`)

- `dlls/ws2_32/socket.c`: `recvfrom` (2749) → `WS2_recv_base` (932) → one
  `NtDeviceIoControlFile(IOCTL_AFD_WINE_RECVMSG)` (975); `sendto` (3133) →
  `WS2_sendto` (988), one ioctl; `ioctlsocket` (2703) → `WSAIoctl` (FIONREAD,
  FIONBIO); `select` (2783) → one `IOCTL_AFD_POLL` (2872); `closesocket` (1194)
  removes the socket from the list and closes the handle.
- `dlls/ntdll/unix/server.c`: `server_get_unix_fd` (1103) takes the handle's
  unix fd from a per-process cache (`get_cached_fd`, 1057), so a socket call
  does not duplicate or close a descriptor. `NtClose` (1857) removes the
  cache entry (`remove_fd_from_cache`, 1082), closes the server handle and
  then the unix fd (1871-1880), without waiting for other threads.
- `dlls/ntdll/unix/socket.c`: `sock_recv` (840, `try_recv` 712) and `sock_send`
  (1107) run the transfer on the cached fd; `IOCTL_AFD_WINE_FIONREAD` (1770)
  is an `ioctl(FIONREAD)` on the cached fd.

Windows 98 sessions run Winsock in the same way: wsock32/ws2_32 call the
transport driver once per operation (Resource Kit chapter 29,
`build/rskt/wrkc29_7.htm`, Winsock 2 over TCP/IP, Winsock 1.1 over IPX/SPX).

### Repository before the change

`wsock.c` `acquire` duplicated the socket's descriptor (`CIUKI_SYS_FCNTL`
F_DUPFD_CLOEXEC) and `release` closed it around every call: three native
calls for an empty nonblocking `recvfrom`, `sendto` or FIONREAD. Boot 141
(pid 28, 6,296 frames) logged 64,766 FCNTL and 79,078 CLOSE calls, about 10
of each a frame.

### Decision and implementation

A call that makes exactly one native call and cannot wait pins the
socket's own descriptor instead of duplicating it (`sdk/win32/offline/wssync.inc`
`struct ws_pin`, 64 pins; `wsock.c` `hold`/`hold_cancelled`/`unhold`, 147-198):
nonblocking transfers, a blocking-mode socket's `MSG_DONTWAIT` transfer,
`ioctlsocket`, a zero-timeout `select`, `listen`, `shutdown`, name and option
calls, and the `WSAGetOverlappedResult` validity check. Calls that can wait
keep the duplicated lease, because their wait is the cancellation boundary
for `WSACancelBlockingCall`. A full pin table also falls back to the lease.

Close and cancellation:

- `closesocket` (`close_finish`, wsock.c 317) and final `WSACleanup` (266)
  mark the pins on the descriptor as cancelled, then wait for them
  (`close_pins_wait`, 203) before closing it. So the descriptor number
  cannot be closed or reused for another socket while a pinned call still
  uses it. A pinned call overtaken by a close or cleanup returns WSAEINTR,
  as a lease did. This is stricter than Wine's `NtClose`, which closes the
  fd at once.
- A thread terminated inside a pinned call: `thread_cleanup` (wssync.inc 139)
  drops its pins, so the waiting close completes.
- `WSACancelBlockingCall` finds no blocking call during a pinned call
  (WSAEINVAL), as on Windows for a nonblocking socket.
- Process exit: as before (the descriptors are the process's own; cleanup
  closes them after the pins).
- Known deviation: a pinner that another thread has suspended (not
  terminated) delays `closesocket` until it is resumed. Windows references
  the object inside the call and does not wait.

## 2. Deferred BCI queue: lent buffers instead of a second copy

### Sources (Linux v6.1.100, `third_party/linux-savage-drm`)

- `savage_drv.h` 81/85: `SAVAGE_DMA_PAGE_SIZE` 1024 dwords,
  `SAVAGE_FAKE_DMA_SIZE` 16384 bytes (4 pages); `BEGIN_DMA` (538) and
  `DMA_COMMIT` (562) take `cmd_dma->handle` afresh on every use.
- `savage_bci.c`: `savage_dma_alloc` (381-436) hands out space in the pages;
  real DMA (`savage_dma_flush`, 438) lets the engine fetch the pages where
  they were written and ages them; `savage_dma_wait` (353) does not reuse a
  page before the engine passed its age. With faked DMA,
  `savage_fake_dma_flush` (523-558) writes the words once to the BCI.
- `savage_state.c` `savage_bci_cmdbuf` (1048) flushes the pages on every
  exit (1151-1243), and `BEGIN_DMA` is used only inside it, so the faked
  buffer is empty between controls.

Upstream writes each command word once, into a page that the engine reads
directly. CiukiOS's deferred queue (fx-q3submit) copied the words the FIFO
had no room for into its own ring, a second write with no upstream
counterpart: about 108 KB a frame on boot 141.

### Decision and implementation

The queue lends buffers to the verifier, like upstream's aged DMA pages:

- `submitq.h` (header comment 27-42): `drm_submitq_chunks` (99) gives the
  queue up to 32 chunks; the verifier writes into the emitter chunk
  (`drm_submitq_buffer`). `drm_submitq_lend` (165) takes a batch that lies
  in the emitter chunk as it is (a record with `loan`/`chunk`, no copy) and
  makes a free chunk the emitter. `drm_submitq_accept` (180) lends when
  possible and copies otherwise. `span`/`consume` (188/198) feed from the
  loan. `pop` (209) frees the chunk only after every word was handed over;
  `discard` (222) returns every lent chunk.
- `owner.c`: `savage2d_drm_defer_attach` (1772) carves the chunks from the
  end of the storage (at most half of it); `savage2d_drm_defer_buffer`
  (1789) returns the emitter chunk; `defer_accept` (1796) and both remainder
  hand-overs (1938, 2037) use `drm_submitq_accept`; the DEFER_ROOM wait asks
  `drm_submitq_room_for` (1716, 1813).
- `mesa_drm.c` `dma_target` (231): `fake_dma.handle` becomes the host's
  buffer (`mesa_drm_set_dma_buffer`, 991, kept out of `mesa_drm_host` so its
  positional initializers stay valid) at every control start (888) and after
  every flush (261/268).
- `savage3d_owner.c`: the 3D client attaches 32 chunks of
  `MESA_DRM_DMA_WORDS` (2466) and registers `mesa_dma_buffer` (2509, 2990).
  The desktop's client has no queue of its own and keeps the verifier's buffer.

Why the words cannot change between verification and feeding:

- Only the emitter chunk is written, by the verifier on the client's control thread.
- A lend moves the emitter elsewhere inside the same submission, under the owner's claim.
- A lent chunk is not in `free_chunks` until `pop` (all its words were fed)
  or `discard` (none will be), and only a free chunk can become the emitter.
- Upstream re-reads `cmd_dma->handle` on every `BEGIN_DMA`/`savage_dma_alloc`
  and keeps no pointer across a flush. The host test poisons every free
  chunk (and the previous buffer) after every flush and compares the BCI
  stream word for word.

The rest is unchanged: the fx-q3submit order (one record per batch, lent and
ring batches in one sequence), the fences/tickets, the shadow status, the
fx-bciwc WC/sfence store path (`hw_write_bci_wc` reads the same span), and
the qualification sequence.

Capacity: the ring is 131,072 words (half of the storage) plus 31 lent
chunks (126,976 words). On boot 141 the per-second high water was 26,432
words at the median, 194,991 at p99 and 221,962 at the maximum, all within
258,048.

## 3. Host measurements

| Item | Before | After | Source |
| --- | --- | --- | --- |
| Native calls: empty nonblocking `recvfrom` (UDP, IPX), `sendto`, FIONREAD | 3 | 1 | `CALLS fx-q3net2` lines |
| Native calls: zero-timeout `select` (one socket) | 4 (dup, POLL, close, clock read) | 1 | same; before from the old code path |
| Native calls: FIONBIO | 2 (dup, close) | 0 | same |
| Native calls: blocking `recvfrom` | 3 | 3 (unchanged) | same |
| Host ns per empty `recvfrom` (ASan model, no gate) | 25,300 | 11,300 | `NS fx-q3net2` |
| Deferred words copied, overlap model (8 frames) | 234,824 (117 KB/frame) | 0 | `SAVAGE_LENT case=overlap` |
| Deferred words copied, GPU-bound model | 453,091 (226 KB/frame) | 22,176 (11 KB/frame) | `SAVAGE_LENT case=gpu_bound` |
| Host memcpy of one overlap frame's deferred words | about 1.9 µs (this host) | 0 | `SAVAGE_LENT_COPY_COST` |
| Modelled frame / submit time | 26,281 / 6,275 µs | 26,281 / 6,275 µs | overlap model (no bus cost charged to a copy) |

## 4. Expected effect on the T23 (boot 141 counts)

- wsock32:
  - Removed per frame: about 10.3 FCNTL and 10.3 CLOSE.
  - `[3d] ops` wall time: 435 ms / 64,766 FCNTL = 6.7 µs, 689 ms / 79,078 CLOSE = 8.7 µs. That is about 0.16 ms a frame.
  - The user-side `acquire`/`release` samples (about 540 over 6,296 frames) add about 0.09 ms.
  - Expected: about **0.25 ms a frame** (0.2-0.3).
- Queue copy:
  - 169.85 M deferred words over 6,296 frames = 107.9 KB a frame.
  - The kernel `memcpy` samples (at least 6,477, at least 1.03 ms a frame for about 408 KB a frame) give at least 0.27 ms for that share.
  - The model lends 95-100 % of it. Expected: about **0.26-0.27 ms a frame** (lower bound).
- Together, about 0.5 ms a frame:
  - 800x600 median: 31 fps (32.3 ms) → about 31.5 fps.
  - Mean: 26.2 fps → about 26.6 fps.

## 5. Trial records to check

- `[3d] ops pid=<quake3>`: 65535.45 (FCNTL) and 65535.35 (CLOSE) fall from
  about 250-390 a second to near 0 during play. 65535.84 (RECVFROM) is
  unchanged, and so is 65535.69 (DEVCTL, which is not from wsock32).
- `[3d] mesa defer state=open ... buffers=32`; `state=close ... copied= lent=`.
- `[3d] defer pid=... copied=<small> lent=<most of words>`; `capacity=131072`
  (the ring alone now); `backpressure` not above boot 141.
- `[3d] prof64`: the wsock32 `acquire`/`release` lines disappear; kernel
  `memcpy` samples fall by about a quarter.
- `[3d] second`: frames per second against boot 141.
