# Early network workspace allocation

Research and implementation decision for `fx-bootmap`:

- Upstream [lwIP 2.2.1 `mem.c`, heap geometry and `mem_init()`](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/core/mem.c#L330-L344)
  explicitly supports `LWIP_RAM_HEAP_POINTER`. The backing must include the
  aligned `MEM_SIZE`, two aligned allocator records and alignment slack, and
  must exist before `tcpip_init()` calls `lwip_init()`/`mem_init()`.
- Upstream [lwIP 2.2.1 `tcpip_init()`](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/api/tcpip.c)
  initializes the heap synchronously before starting the core thread. Allocate
  and publish the workspace first; allocation failure must not enter lwIP.
- Windows 98 Resource Kit, chapter 28, “The Virtualization Driver”, local
  read-only `build/rskt/wrkc28_3.htm`, describes loading driver resources when
  needed and distinguishes loaded resources from page-locked memory. This
  change uses permanent resident backing after admission; it introduces no
  paging or claim of undocumented Windows behavior.

Repository checks: `kheap.c` accepts at most 2040 bytes, so these workspaces
cannot use `kmalloc()`. `pmm_alloc_normal_run()` is the existing permanent
workspace allocator and never falls back to the scarce ISA DMA zone.
`net_stack_init()` already reserves the total 1024-page network commitment;
allocated workspace pages must be charged to `MM_NET` within that promise.

Decision: allocate one page-aligned workspace containing the unchanged 1 MiB
lwIP heap (257 pages including its existing 1028 KiB bucket) and eight
unchanged 32 KiB syscall buffers (64 pages). Allocate once before lwIP starts,
zero before publication and keep it for the network lifetime. Admission or
allocation failure returns `-ENOMEM`; pre-start failure restores the static
page ownership and network commitment. No buffer limits, boot-map guard,
2 MiB reserve, console history or timing stall capacity change. Keep runtime
pages in the host 4 MiB proof rather than treating removed BSS as savings in
total network RAM. Standalone host users of upstream `mem_init()` must prepare
the same backing explicitly.

Host evidence: the affected production i686 objects have 1,313,320 bytes of
BSS before and 2,576 after, with no data in either set: 1,310,744 bytes freed.
Code/read-only data grows by 225 bytes. The network proof includes all 321
runtime pages and totals 3,551,232 bytes, below 4,194,304. Both 95-TU target
compile checks and the five boot-map guard tests pass. The real-stack and
workspace assertions pass, but sanitizer processes cannot finish leak checks
under the sandbox's ptrace restriction; those runs are not green evidence.

The directive-provided baseline is `__kernel_end=0xc0cfd000`, with 2,072,576
bytes of headroom. The final after ELF symbol/headroom must be measured by
the lead's canonical build; no image is built in this worktree. Exact commands,
remaining failures and source links are in `build/codex/fx-bootmap-report.md`.
