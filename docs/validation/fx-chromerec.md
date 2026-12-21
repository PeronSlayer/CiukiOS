# VIA recovery and retained-client handback

Clock read before writing: `2026-12-21T09:02:55+01:00`.
Directive: `docs/directives/fx-chromerec.md`, including the inherited
fx-chromefin amendments. Baseline: `0de80b746`.

## Research and implementation contract

The immutable [Linux v6.1.100 VIA module](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L3464-L3468)
was fetched online through the GitHub connector. `via_cmdbuf_reset` sends
STOP and calls `via_wait_idle`. It supplies neither a reset of a permanently
wedged decoder nor restoration of retained application/display state. Do
not use clearing `lost`, a later idle answer or initialization alone as a
certificate for releasing quarantine. The full recovery obligation stays
open until that complete device transaction is implemented and qualified.

The complete [OpenChrome 0.6.0 VT callbacks](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L303-L400)
were fetched online and compared with the retained original. LeaveVT locks
DRI, invalidates ctxOwner, drains acceleration, stops the ring, saves
offscreen/video state and restores outputs/CRTCs. EnterVT restores modes,
video, ring and offscreen storage before unlocking. Preserve those whole
callbacks and their device sequences. The [X.Org lifecycle](https://xorg.freedesktop.org/archive/X11R7.6/doc/xorg-server/DESIGN.txt)
distinguishes VT transitions from screen destruction; the pinned 1.7.7
server controls signatures.

Implement native admission and retained-state transactions at the shared
DRI1 server boundary. Preparation excludes new client calls and checks all
active waiters before the original callbacks run. A committed away state
must have no live ring, DMA pins/staging, IRQ callback or deferred hardware
activity. Keep actual files, BOs, handles and SAREA allocation alive.
Capture SAREA in private storage and restore it before the original return
callback. Reopen client admission only after that callback and all shared
postconditions succeed. Failure retains state; teardown and generic fault
clearing cannot substitute for return or recovery.

This transaction is a prerequisite for firmware-exclusive VGA handback.
Ordinary retained VT success must not be reported as a live-context DOS
transaction: the latter also requires the actual display/fbdev/BIOS broker,
VGA lease return/reacquisition and authority across framebuffer generations.

[DirectDraw Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore)
describes loss and reallocation of surface storage, without promising its
old pixel contents. [WGL context lifetime](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglmakecurrent)
retains a rendering context's association with a compatible device/pixel
format; suspending device access must not silently delete it. These runtime
contracts are distinct from a device stop proof. The read-only Resource Kit
`wrkc24_3.htm:202–212` and `wrkc26_5.htm:12–30` were checked; their common
drawing/fallback guidance supplies no missing VIA reset sequence. No private
text or media is copied into tracked files.

## Evidence

Clock read before this final record: `2026-12-21T10:32:39+01:00`.
Source/test/generated-metadata diff SHA-256: `562bdac82c4c3c77b3fb0c7c82d8f31750058dd1d3e4b016d331f96e00afd602`.

T0 host evidence only; no QEMU, scope, image or physical result.
All commands run sequentially under `nice -n 19 timeout 900`, with
the requested `ASAN_OPTIONS=detect_leaks=0`, `CIUKI_SKIP_H1=1`,
`CIUKI_SKIP_I386=1` and `CIUKI_DISPLAY_ASAN=1`. Full exact commands,
durations, logs and outside-sandbox reruns are in
`build/codex/chromerec-report.md`.

| Check | Result |
| --- | --- |
| `via-drm` | PASS; exit 0; 22.732 s |
| `xddx` | PASS; exit 0; 181.516 s |
| `openchrome` | PASS; exit 0; 397.581 s |
| `mesa` | PASS; exit 0; 11.589 s |
| `wgl` | PASS; exit 0; 29.416 s |
| `unichrome` | PASS; exit 0; 16.805 s |
| `unichrome3d` | PASS; exit 0; 18.207 s |
| `linuxdrm-kernel` | PASS; exit 0; 2.582 s |
| `linuxdrm` | PASS; exit 0; 80.311 s |
| `drm-render` | PASS; exit 0; 1.176 s |
| `i2c` | PASS; exit 0; 8.096 s |
| `ddc` | PASS; exit 0; 13.367 s |
| `xddx-render` | PASS; exit 0; 10.353 s |
| `window` | PASS; exit 0; 3.327 s |
| `render3d` | PASS; exit 0; 21.963 s |
| `kmod` | BLOCKED: read-only Nouveau cache; 16/17 groups pass; exit 1; 202.061 s |
| `abi` | PASS; exit 0; 2.967 s |
| `api-generate` | PASS; exit 0; 0.041 s |
| `api-check` | PASS; exit 0; 0.038 s |
| `views` | PASS; exit 0; 0.134 s |
| `schema-generate` | PASS; exit 0; 8.264 s |
| `schema-check` | PASS; exit 0; 12.778 s |
| `ledger` | PASS; exit 0; 0.087 s |
| `ledger-current` | PASS; exit 0; 0.059 s |
| `hwledger` | PASS; exit 0; 3.318 s |
| `hwreport` | PASS; exit 0; 2.419 s |
| `presenter-manifest` | PASS; exit 0; 0.081 s |
| `presenter-core` | PASS; exit 0; 409.476 s |
| `presenter-fslife-1` | PASS; exit 0; 357.876 s |
| `presenter-fslife-2` | PASS; exit 0; 431.486 s |
| `presenter-fslife-3` | PASS; exit 0; 340.382 s |
| `presenter-fslife-4` | PASS; exit 0; 329.560 s |
| `diff` | PASS; exit 0; 0.125 s |

Native i386/H1 execution and LeakSanitizer remain outside-sandbox
gates. ABI target/native fixed-width checks pass (6074); its native
i386 runtime probe is unavailable (status -31). The outside-sandbox
kmod cache rerun was rejected by the approval system with
`approval request failed`; no alternate cache was used.
Lead cross-review/integration and both full code obligations remain
open. No hardware descriptor/admission tier is promoted.

## Implemented transaction and limits

The shared native server now has optional DRI1 prepare/abort/commit events
around the complete original VT callbacks. In-flight XvMC resource visits,
CPU commits and protocol/resource retirement refuse a transition; idle live
children remain valid. A separate VT-ready hook runs original decoder/HQV
waits only for VT transfers. It does not move hardware reads ahead of the
ordinary resource API's identity/type/bounds checks.

The actual VIA master reserves a private full-SAREA snapshot before closing
admission. The module excludes complete copied calls (including yielding
PIO payload copies), OPEN allocation before context publication, close and
active vblank waiters. OPEN allocation reentry and OOM fixtures verify that
no transition can overlook an unpublished file and that refusal balances
the entry guard. Ring cleanup and
the offscreen snapshot still run through whole original OpenChrome and Linux
functions. Only completed DMA/pin cleanup and a positively detached IRQ may
commit parking. The kernel platform returns the detached IRQ registry claim
so original installation can acquire it again on return. A refused detach
retains all state for retry. Parked IRQ/poll/deferred work touches no device.

The retained copy replaces any changes through a user SAREA mapping before
IRQ restart and original EnterVT. Ring and pinned-DMA postconditions precede
client admission. Shared retained state prevents screen/layout destruction;
partial hardware failure remains latched across generic fault clearing.
Ordinary WGL/media controls, transfers, presentation and close refuse before
engine/presenter entry while suspended, preserving a retryable client. A
suspended native request must not retry the DRI lock until it times out.
Admission is rechecked after a potentially sleeping presenter acquisition.
The native owner recognizes a parked VT before sync/quiesce can charge an
idle failure; common fbdev preserves that `EAGAIN` while unwinding its pin.
The real fbdev composition and an injected suspend during WGL owner entry
exercise this boundary. No successful draw/present or CPU-safety proof is
inferred from a refused entry.

No ABI or public SDK header changes, new panic path, raw client mapping,
second master, GPU identity change or hardware admission is introduced.
The existing no-live-client retirement check stays authoritative for actual
DOS entry. This work does not yet release/reacquire the display's VGA maps
or carry the VIA port, owner platform, DMA backing, DIX/application authority
and WGL backend across a new framebuffer generation through the real DOS
broker. Those remain code obligations, alongside full no-mode-change hung
device recovery and safe quarantine release. No successful VT test closes
either full obligation.
In particular, the production `uc_ddx_stop` still retires a screen and
refuses live clients; it does not yet select this retained VT transaction
for the DOS broker. The existing backend has no retained VIA lease epoch.

The remaining production lifetime crosses `driver.c:stop_adapter`,
`unichrome3d_owner.c:uc3d_owner_stop` and `ddx.c:uc_ddx_stop`, the independent
DDX/platform/master generation checks, actual VGA broker leases and the
shared `drm_carry` contract. The retained VT flag supplies none of those
authority transfers. Closed-client DOS tests and same-generation live VT
tests must remain separately identified until that integration exists.

The generated hardware-report log schema includes the two new retained-VT
restore/commit fault literals (17,675 lexicon entries, previously 17,673).
Its tag, template, key and enum counts do not change; the large wrapped-row
diff is the sorted generated lexicon after those insertions.
