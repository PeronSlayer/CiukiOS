# fx-upd13d Round 2: GPU merge resolutions

The written directive is `docs/directives/fx-upd13d.md`, Round 2. This record
covers source integration; host results and remaining lead checks are in
`build/codex/upd13d-report.md`. It does not qualify an image or hardware.

## Sources and resulting resolutions

- [Linux 6.1 KMS framebuffer lifetime](https://docs.kernel.org/6.1/gpu/drm-kms.html#frame-buffer-abstraction)
  permits backing storage to outlive removal from userspace while hardware may
  still reference it. Compared with `render3d_transport.c` and `drm.c`: retain
  the trial line's explicit hardware-retirement prerequisite and its handle /
  fence identity seeds. Also retain the GPU lane's lease-epoch carry/park
  protocol. The worker carries before reaping with kept-window liveness, reaps
  before replacing a retired service, and preserves presenter authority when
  handling AGES. Retirement takes precedence over carrying a service.
- [Linux 6.1 aperture ownership](https://docs.kernel.org/6.1/driver-api/aperture.html)
  describes exclusive active-driver ownership and ordered handover.
  [X.Org DDX lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
  separates VT entry/exit from final screen cleanup. Compared with the merged
  display code and fixtures: the accelerator-loss worker continues to return
  its actual bound provider, while shared DRM, EXA, ramdac and aperture
  services remain the real server definitions. Refusal tests wrap the DDX's
  references to those definitions instead of introducing duplicate providers.
- Wine 9.0's
  [device setters](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/device.c)
  take references on bound rasterizer and depth/stencil objects;
  [state_unbind_resources](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/stateblock.c)
  drops the blend-state reference but omits those two. The two lanes independently
  added the same release. Keep one declaration/release pair for each object,
  both provenance records, and the GPU lane's separate D3D8/9 Reset fixes.
- The owner's read-only Windows 98 Resource Kit, chapter 24,
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc24_4.htm`,
  “Correcting Problems with the Display”, describes user-selected reductions
  of graphics acceleration. It does not require automatic rewriting of the
  user's acceleration settings. The accepted trial line's recovery policy
  remains authoritative: keep the previous-attempt marker and suppress the
  affected optimization for the session, then permit retry after a clean
  session. The GPU merge's obsolete settings-rewrite block is not restored.
  Its Intel `agp_rate` option is retained in the shared settings loader, CLI,
  and parser/formatter tests together with the trial line's capture request.

No new panic path, public ABI record, or constant is introduced by this
resolution. No third-party implementation is newly vendored;
the Wine integration patch retains the existing fixes once each. Generated
log schema and API reference are regenerated from the combined sources.
