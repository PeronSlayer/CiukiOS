# fx-hlmenu6 Round 13: exposure and page diagnostic ownership

Research checked 2026-12-12. This round addresses the five findings on
`068cda013` and the lead's generator/base-fixture failures. Exact commands,
results and outside-sandbox reruns are in `build/codex/hlmenu6-r13-report.md`.

## Primary sources and decisions

- [Wine 10.0 server/window.c, 1183–1198](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1183-L1198)
  clips sibling regions only when the child has `WS_CLIPSIBLINGS`.
  [Microsoft's clipping rules](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#clipping)
  permit unclipped siblings to draw over each other. Preserve that distinction
  in the old visible region: a child without this style must expose the
  overlap it could have overwritten when it hides, moves or is destroyed.
  Higher transparent siblings do not suppress exposure.
- [Wine 10.0 win32u/dce.c, 1156–1184](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L1156-L1184)
  derives DC sibling clipping from the window style. The exposure helper
  must agree with the DC that painted those pixels.
  [Wine expose_window, 1733–1747](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1733-L1747)
  and [ReactOS winpos.c, 2084–2100](https://github.com/reactos/reactos/blob/master/win32ss/user/ntuser/winpos.c#L2084-L2100)
  compute exposure from old/new visible regions. Keep that approach; the
  Round 12 fixture now explicitly sets the style whose clipping it expects.
- [Microsoft's DLL functions](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-functions)
  define loads as module mapping and final FreeLibrary as unmapping.
  A sampler mapping must therefore follow actual loader-list insertion and
  removal, including dependencies and rollback, rather than a deduplicated
  library-demand record or a relocation record emitted before insertion.

## Diagnostic boundaries

BEGIN now carries `ciuki_w32_paint.owner_tid`, the root's GUI owner. The
kernel resolves it within the calling process and snapshots that task's
blocked ticks. A worker invalidation or a presenter scan does not transfer
ownership of the GUI's word waits, IPC waits or VRAM-read accounting.
The ABI oracle includes the appended field and the 64-byte payload size.

Each page retains its own queued lease damage. Composition marks only roots
whose snapshot it actually copied; a successful FRAME/SHOW subtracts only
that submission's rectangle. Completion requires no remaining page damage,
no fresh window damage and readiness. Reentrant invalidation/flush clears
the staged marker. A refused later rectangle keeps its summary open until
the retry succeeds. RAM, native and buffered-primary staging use the same
accounting; the publication gates and 200 ms progress bound are unchanged.

An accepted final DESK_DAMAGE acknowledges the completed shared surface.
It completes a page when the desktop composes the lease, including when
the composition probe follows the flush. Subsequent pages get separate
transactions; pages with unsent damage remain open.

The loader emits a private `module-map` diagnostic after each executable
module list insertion/removal, before initialization or address reuse.
Its fixed notifier token is `ntdll.dll`; actual DLL names come from the
list, so filename length, spaces and Unicode never suppress a refresh.
The kernel refreshes the populated cache on every event without demand
deduplication. IRQ sampling still reads only fixed kernel tables.

## Regression coverage

`tests.host.test_hlmenu6_r13` compares the production Round 13 code against
`068cda013` for sibling style/transparent/hide/move/destroy schedules, worker
invalidation, two roots with a refused second submit, split damage on one
root, leased desktop completion, exact kernel wait attribution, populated
module-map refresh/unload/address reuse, and real loader insertion/removal
events. Comparisons keep the current private layout consistent and restore
the base's implementation behavior. The Round 5 historical resident fixture
adapts the new overwrite entry point to its original readable operation,
preserving the negative comparison rather than importing the optimization.

No QEMU, image build, hardware run, or H1 execution is part of this evidence.
