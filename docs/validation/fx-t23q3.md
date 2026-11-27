# Quake III on the T23: frame lifetime and exclusive presentation

Scope: directive `docs/directives/fx-t23q3.md`. Host evidence cannot establish
the Savage's frame rate or the original game's connection state on hardware.

## Research and implementation decisions

- [id Software's network channel](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/qcommon/net_chan.c)
  intercepts `localhost` as `NA_LOOPBACK` and exchanges packets through the
  game's own queues. It does not send that traffic through Winsock. Test the
  requested 127.0.0.1 UDP/select path independently; do not attribute a local
  match failure to Winsock without evidence. The supplied `q3n.png` already
  contains a world, a weapon, health and armour beneath stale loading text.
  The released [Win32 network source](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/win32/win_net.c)
  has an empty `NET_Sleep`; the regression tests the requested select pattern
  without claiming it is this released Windows engine's local-match route.
- [id Software's renderer](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/renderer/tr_backend.c)
  sets a full-window scissor for 2D. Normal world rendering clears depth;
  colour is normally overwritten by the scene. Preserve these GL semantics:
  do not insert an unconditional colour clear into SwapBuffers.
- The retained Mesa 7.11.2 `savageioctl.c:savageDDClear`,
  `savageSwapBuffers`, `savageFlushCmdBufLocked` and Linux v6.1.100
  `savage_state.c:savage_dispatch_clear/savage_dispatch_swap` are the
  production paths. Compare their colour/depth masks, inclusive/exclusive
  rectangle coordinates, target descriptors and ordering in host packet
  tests. Keep the upstream algorithms, and list adapter changes explicitly.
  Online references: [Mesa Savage state](https://chromium.googlesource.com/chromium/deps/mesa/+/6da96107e2467063c72e1ec5804f0618a6ce83d3/src/mesa/drivers/dri/savage/savagestate.c),
  [Linux Savage clear/swap](https://cos.googlesource.com/third_party/kernel/+/8a78335442cea429afb2b964318b6e257448ea00/drivers/gpu/drm/savage/savage_state.c).
  Direct online retrieval of the clear/swap files failed; indexed Linux
  excerpts and the repository's pinned sources were inspected.
- The new rectangle oracle reproduced a missing depth clear: only the
  back-colour fill reached the DRM stream. Mesa `main/clear.c:_mesa_Clear`
  tests `DrawBuffer->Visual.haveDepthBuffer`, not `depthBits`.
  `main/context.c:_mesa_initialize_visual` derives both presence booleans
  from the bit counts. The Savage adapter's hand-initialized visual omitted
  `haveDepthBuffer` and `haveStencilBuffer`. Set both from the requested
  attachments; retain the complete upstream clear/swap algorithms.
  This explains persistent depth rejecting subsequent world pixels even
  while the depth-disabled HUD renders. Hardware confirmation remains due.
  Loader-class audit: i810, r128 and unichrome already set both flags;
  mga and sis use the same incomplete initializer and need lead follow-up
  outside this Savage directive.
- The same oracle then found a second clear defect in the retained upstream
  `savageDDClear`: ARGB8888's write mask packs A,B,G,R while its clear
  colour is A,R,G,B. A blue-only clear emits mask `00ff0000` with value
  `000000ff`. Correct only those argument positions. Audit the adjacent
  stencil path too: it omitted the stencil clear value and always enabled
  all stencil bits. Pack the requested clear byte and write mask into the
  high byte of the existing depth/stencil clear packet. These are the only
  edits to upstream Mesa in this directive; the complete clear algorithm, clipping and
  DRM rectangle emitter remain in use. [Khronos glClear](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Refpages/main/gl2.1/glClear.xml)
  requires component write masks, stencil clear values and the scissor to
  be respected, independently of depth-testing enable state.
- Mesa's `savageFlushCmdBufLocked` passes the vertex allocation's capacity,
  rather than its used prefix, to the kernel. The synchronous PIO adapter
  can trim this copied range using the actual upstream vertex cursor while
  leaving upstream primitive generation and verifier checks intact.
- The PIO owner completes both engines before each accepted submission
  returns. Preserve Linux's event count/wrap allocation, but satisfy
  event-only fences from that completed timeline rather than entering,
  powering and restoring the GPU again. Reject invalid/future events as
  before. The 65,540-event wrap regression checks zero extra GPU jobs.
- Both unanswered pings and v3 delivery overflow can mark desktop windows
  unresponsive. The trial records `cause=busy`, so exclusive presentation
  must exempt all windows of the active lease process from both ordinary
  liveness mechanisms. Keep delivery, focus loss, lease revocation and
  explicit close/session control active. Resume ordinary liveness after
  release, with a fresh ping deadline.
- [Microsoft select](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-select)
  uses Windows descriptor sets, ignores `nfds`, reports queued datagrams as
  readable and supports a zero timeout. Test those properties through the
  production DLL facade and CiukiOS lwIP stack.
- [Microsoft Sleep](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleep)
  specifies yielding for zero; [timeGetTime](https://learn.microsoft.com/en-us/windows/win32/api/timeapi/nf-timeapi-timegettime)
  returns elapsed milliseconds with DWORD wrap. The current DLL forwards
  Sleep(0) to `W32_S_YIELD`, and timeGetTime to GetTickCount. Audit these
  paths without changing timer limits on the strength of a stale image.

Exact commands, measured results, final source changes and hardware follow-up
belong in `build/codex/fx-t23q3-report.md`.
