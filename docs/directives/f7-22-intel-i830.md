# f7-22: hardware 3D backend for Intel 830M/845G/852GM/855GM/865G (i830-class integrated graphics)

- **Written:** 2026-10-26 16:57 by the lead. Implementer: Codex gpt-6.1-sol, effort xhigh. Base: main be7852468 (f7-02 universal model, f7-03/f7-09/f7-10/f7-11 Savage backend merged).
- **Owner decisions:**
  - 2026-10-25: the 3D contract covers all integrated GPU families with drivers.
  - 2026-10-26 16:57: close F7 entirely and have everything ready for the next image.
- **Constraint:** this family cannot be tested on real hardware here, and QEMU emulates none of these 3D engines. Everything is host-tested against a fake engine, probe-gated and inert until the boot qualification passes on the real chip.
- The 2D driver is in src/kernel/drivers/video/intel2d/. Its render3d family descriptor is currently R3D_NOT_IMPLEMENTED (see src/kernel/drivers/video/render3d.h, struct render3d_family).
- The reference implementation to mirror is the Savage backend: src/kernel/drivers/video/s3savage/savage3d*.c, the render3d service, docs/design/f7-3d-acceleration-contract.md and docs/design/savage-fullsize-admission.md. The f7-02, f7-03, f7-09, f7-10 and f7-11 directives are in docs/directives.

## Sources (never invent register programming)
- Mesa 7.11.2 src/mesa/drivers/dri/i915, the i830_* files (local: /home/peronslayer/Desktop/CiukiOS/build/downloads/f7-sources/mesa-7.11.2/Mesa-7.11.2). Linux 6.1 drivers/gpu/drm/i915 legacy gen2 paths (intel_ringbuffer/gen2), X.Org xf86-video-intel i830 3D (i830_render.c), Intel 830/845/855/865 PRMs if public.
- Download what you need only from primary locations: kernel.org git or the GitHub torvalds mirror at a pinned tag, the freedesktop/X.Org release tarballs, the Mesa archive.
- Put downloads under build/downloads/f7-sources/<name>/, and record the URL and SHA-256 of each one in your design document.
- Also read the vendor documentation in the read-only driver pack under third_party/ if it has any. Never copy or redistribute it.

## Work
1. **Design first.** Write docs/design/f7-family-intel-i830.md:
   - the chips and PCI IDs covered (from the 2D driver's table);
   - the 3D engine features: triangle setup, vertex formats, texture units and formats, depth/stencil, blending, alpha test, fog, multitexture, maximum texture size;
   - command submission (MMIO FIFO or ring), fences and idle detection, the VRAM layout beside the 2D lease, and the state that needs saving and restoring;
   - the boot qualification phases and the precision envelope;
   - what Quake III's state set needs, and what stays in software;
   - the risks.

   Cite file:line in the sources for every register or packet you will use.
2. **Implement the backend** behind the existing family descriptor, with the same contract as the Savage:
   - per-state validation before emission;
   - bounded waits and a watchdog;
   - fences and claimed-heap resources with texture upload and eviction;
   - a boot qualification (minimum, full-size, precision) that runs through the same orchestration the Savage uses: the background, budgeted path of f7-13 if it is merged in main by the time you integrate, otherwise the current hook, which the lead will adapt;
   - the admission predicate and whole-context fallback;
   - capability snapshots for opengl32 and native GL.

   Generic code stays free of family names (tests/host/test_display_driver_names.py).
3. **Fake engine and tests.**
   - A host model of the engine decoding exactly the packets or registers you emit.
   - Differential tests against the scalar reference (render3d_scalar.c) over the same case families as the Savage (flat, Gouraud and textured; depth functions; blend and alpha; two stages; mipmaps; perspective).
   - Packet and validator fuzzing.
   - Probe containment: writes only inside claimed VRAM, restore on every path.
   - Software fallback on an unqualified chip.
   - The H1 Quake III replay through this backend's fake engine, with GPU/CPU counts.
   - Existing render3d, display, Savage, GL and kernel latency suites stay green.
4. **Rules.**
   - Run heavy suites with /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/heavy.sh <command> (host-wide slots, capped). Light single tests may run directly with nice -n 19.
   - No QEMU, no image builds, no git add/commit/merge, no dev_diary edits, no new panic() paths.
   - Respect the target frame limit (-Wframe-larger-than=4096).
   - If abi.h or a public SDK header changes, add abi_layout_test rows and regenerate the API reference.

Report to build/codex/f7-22-report.md: sources, design, files, exact test commands and results, open questions, and the hardware qualification procedure for an owner with this card. Leave changes uncommitted.

## Lead amendment 1 (2026-10-26 21:20): decisions, local sources, finish the backend

Your partial work is committed. The lead's answers to the open questions of every family report, and the locations of the sources your sandbox could not download, follow; they are binding. Continue from your committed work and finish the backend as the directive requires: design, implementation, fake engine, differential tests, probe containment and the H1 replay. If something still cannot be proven from the sources, keep that part software-only and say exactly why. Add 'Review round 1' to your report.

## Lead decisions on the family backends' open questions (2026-10-26 21:20)
- **D-F1, 16-bit targets** (Intel 810, 3dfx Voodoo3/Banshee, any engine that renders only RGB565):
  - Adopt the RGB565 attachment of f7-12 (wt/f7-12 commit e4d880f96; read its contract and admission sections).
  - The differential and boot oracle compares against the scalar reference quantized to the attachment format (5/6/5), within ±1 LSB of that format.
  - With no destination alpha, states that read destination alpha (DST_ALPHA/ONE_MINUS_DST_ALPHA) are refused and go to software.
  - Texture formats follow the chip's documented formats and conversions.
  - Never widen a tolerance to hide a format difference.
- **D-F2, write-only 3D state** (VIA HC, Intel gen2, and any engine whose 3D state cannot be read back):
  - When the OS driver is the only writer of the 3D state (the 2D driver never touches it), "restore" means re-emitting the driver's shadowed baseline state on every path (success, refusal, timeout, fault).
  - After any probe, a 2D engine self-check (like the Savage bci_test) must prove the 2D path still works, otherwise quarantine.
  - Record this per family in its design document as an application of contract B.4.
- **D-F3, integrated chips without dedicated VRAM** (Intel 810/815/830-865):
  - The family's 2D driver is the positive reservation producer for the 3D heap, following the Savage owner pattern.
  - Use only stolen memory and GTT mappings that the BIOS and the 2D driver already set up, unless the local X.Org intel 2.21.15 or Linux i810/i915 gen2 sources give the exact allocation/GTT recipe; then implement exactly that, with citations.
  - No guessed GTT writes.
- **D-F4, Rage 128 transport.**
  - No bus-master DMA (contract).
  - Use the CCE in PIO mode through the MMIO FIFO, as Linux 2.6.12 r128_cce.c supports (local copy in linux-2.6.12-r128/).
  - Load the r128_cce.bin microcode from linux-firmware (local copy). Install it in the image under /System/firmware/ with its WHENCE licence text.
  - If the PIO path cannot be proven from the sources, keep the family software-only and say why.
  - All licences are allowed.
- **D-F5, radeon/matrox microcode.** R100_cp.bin, R200_cp.bin and the Matrox WARP microcode are local in linux-firmware/. Same delivery as D-F4.
- **D-F6, tests in Codex sandboxes.** systemd-run is not available there: run host tests directly with nice -n 19, one at a time. LeakSanitizer reruns are the lead's job.
- **D-F7, local primary sources** (the sandboxes have no DNS). /home/peronslayer/Desktop/CiukiOS/build/downloads/f7-sources/ contains:
  - linux-6.1-drm: sparse v6.1 checkout with drivers/gpu/drm/{i810,r128,via,mga,tdfx,sis,savage,radeon,nouveau,i915/gt,vmwgfx}, include/uapi/drm and drivers/video/fbdev/via;
  - linux-2.6.12-r128/;
  - linux-firmware/;
  - xorg/: xf86-video-intel-2.21.15, r128-6.12.1, mga-2.0.1, ati-6.14.6, openchrome-0.6.0, sis 0.11.0/0.12.0, tdfx-1.5.0, vmware-13.4.0, trident-1.4.0, s3virge 1.11.0/1.11.1;
  - mesa-7.11.2/, mesa-6.5.3/;
  - glide/ (sezero, pinned 2f226f0);
  - s3virge-docs/ (vgamuseum ViRGE manuals).

  Record the SHA-256 of every file you cite.
