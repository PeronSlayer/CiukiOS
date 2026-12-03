# fx-gpuhist round 26, helper R: the i386 harness mode and the Riva 128 as a GL-module family of the WineD3D harness

Date: 2026-11-29. Scope: tests/host/win32/d3d9 (host test tooling; no image, no build-time variant).

## Result
The WineD3D harness now builds and runs as an i386 program for a family whose table entry says `'m32': True`
(module_family.py). Riva 128 (`--driver riva128`): the module `ciukigl-riva128.dll` (the Utah-GLX closure, i386
relocatable object, only `cm_*` global, renamed `riva128_host_cm_*`) is loaded by the production opengl32; the
capability context runs on "Mesa NVIDIA RIVA 1.2 / Mesa 3.2.1" through the boundary (26 names plus the optional
`cm_flipped`). The D3D7/8/9 acceptance does not pass: **blocker, the module has no GL buffer objects** (below).

## Decisions
1. i386 mode = every unit of the program with `-m32`: Wine 9 objects and vkd3d (without `-D_WIN64`, own directory
   `build/host/win32/d3d9/native-i386`), the harness units, the production opengl32/gdi32/ddraw units, the classic Mesa
   7.11.2 core (`mesa-savage/i386`), TinyGL (`tinygl-i386`, as tests/host/test_riva_module.py builds it), drm.c and the
   family's kernel units, linked `-no-pie`. Selected from `module_family.FAMILIES[name]['m32']`; 64-bit families are
   byte-identical (the 316 Wine compile commands of both sanitizer tiers compare equal before/after).
2. Wine's i386 SEH frames (`wine/exception.h`: `__wine_push_frame`) are `%fs:0` inline assembly; Linux has no TEB
   there (SIGSEGV in `ddraw7_CreateSurface`, D3D7). A shim header (the pinned file with only the i386 branches
   switched off, so the frames go through `NtCurrentTeb`, as on x86_64) is generated under the object directory.
3. Harness units fixed for i386: `platform.c` (`ExitProcess(DWORD)`; `GetWindowLongW`/`SetWindowLongW` exist as macros of
   the Ptr forms), `legacy_texenv.inc` (`uint32_t tss[]`, DWORD is `unsigned long` on i386).
4. Boundary `mesa_riva128_boundary.c`: lease OPEN through `drm_dispatch_lease`; the session is the production
   `nv3_3d_owner` (open, copied+verified stream, executor, idle proof, revoke, 2D hand-back, close) over the shared
   chip model (`riva_chip_model.h`, now WIDTH/HEIGHT overridable: the harness mode is 320x240; `nv3_3d_plan` admits it);
   texture heap = real model VRAM; plane transfers through attachments.inc like every family. It mirrors
   nv3_3d_drm.c drm_open/drm_control/drm_transfer/drm_close (not the real file: that needs the 2D owner and the NV3
   register model of riva128_adapter_test.c; helper C changes nv3_3d_drm.c this round). Windowed sessions are not modelled.
5. module_loader.inc resolves the optional `cm_flipped` (weak reference, counted apart from the 26); `module_exports()`
   reads only the required array (module.c now has the optional name after it).

## Sources
- Wine 9 `dlls/wined3d/texture.c` `wined3d_texture_gl_allocate_mutable_storage`: `GL_EXTCALL(glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0))`
  unconditional; `context_gl.c` context_gl_create_bo: `glGenBuffers` unconditional (the pinned tree in build/win32/d3d9).
- Utah-GLX cvs-20010702 `servGL/hwglx/nv/riva_ctx.c` lines 815, 853, 1047, 1109: only `ctx->Texture.Unit[0]` is programmed.
- tests/host/test_riva_module.py (i386 flags, `-no-pie`), sdk/utah-historical/build.py `build_host_module`.

## Blocker (exact)
D3D7, D3D8 and D3D9 all die with SIGSEGV (-11) at `0x00000000` called from `wined3d_texture_gl_allocate_mutable_storage`
(texture.c:1020, `glBindBuffer`): Mesa 3.2.1 exports no GL_ARB_vertex_buffer_object / GL 1.5 buffer objects
(same root cause as the ViRGE round 25 item 2, which Mesa 6.5.3 could enable; 3.2 cannot). Options (decision for the
lead): (A) buffer objects in the Utah closure's module layer (client-memory buffers: gen/bind/data/subdata/map/unmap/
delete; offsets resolved in gl*Pointer, glDrawElements, glTexImage/SubImage, glReadPixels; roughly 400 lines in
sdk/utah-historical, plus vertex-array stride handling as helper D did for the ViRGE); (B) leave Riva on the software
path for WineD3D. A second finding: the module advertises `GL_ARB_multitexture` with 2 units (Mesa 3.2 default) while
the nv driver programs only unit 0 (NV03 has one texture engine): WineD3D would see 2 stages and silently lose the
second; the boundary records units=2 as measured; a module change to 1 unit is the family's decision.

## Verification
See build/codex/r26/R-result.md (commands, logs).
