/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: opengl32's GL module selection (lead decision D1,
 * docs/design/gpu-platform-complete.md 7.2 and 13.3). One module serves a
 * process: the classic Mesa 7.11.2 core linked into opengl32.dll (the
 * families 1-10 of the kernel's DRM registry, and every software context),
 * or one Gallium PE DLL loaded by name for a Gallium family (CG_FAMILY_*,
 * sdk/gallium/ciuki_gallium.h), the way the Windows OpenGL runtime loads the
 * ICD its display driver names. Both implement the same private cm_*
 * boundary (sdk/mesa/ciuki_mesa.h, device.h); mesa.c reaches whichever is
 * selected through the renames below, included after device.h. */
#ifndef CIUKI_WGL_MODULE_H
#define CIUKI_WGL_MODULE_H
#include <stdint.h>
#include "../../mesa/device.h"

/* Gallium family numbers (sdk/gallium/ciuki_gallium.h; kernel-reported
 * ciuki_drm_info.driver values 11-14, softpipe never reported). */
#define GL_MODULE_FAMILY_R300 11u
#define GL_MODULE_FAMILY_NV30 12u
#define GL_MODULE_FAMILY_SVGA 13u
#define GL_MODULE_FAMILY_I915 14u
#define GL_MODULE_FAMILY_SOFTPIPE 0x8001u
/* fx-gpuhist round 17: the Riva 128 (NV03), the kernel's private DRM driver 16 (nv3_3d_drm.h
 * RIVA128_DRM_DRIVER_ID, the next number after the 3dfx board's 15), served by the Utah-GLX NV03
 * module ciukigl-riva128.dll (Mesa 3.2 core, sdk/utah-historical/riva_module.c). Unlike the Gallium
 * families it is a family of the display's own DRM device (the kernel reports it as the OPEN reply's
 * driver), so it is selected the same way: the classic adapter refuses family 16, gl_module_dll
 * names the DLL and the OPEN is repeated through it (mesa.c reselect). */
#define GL_MODULE_FAMILY_RIVA128 16u
/* fx-gpuhist round 20: the S3 ViRGE/Trio3D (5631), the kernel's private DRM driver 20 (s3v_3d_drm.h
 * S3V_DRM_DRIVER_ID; 16 Riva 128, 17 Trident, 18 SiS 315, 19 i740, 20 ViRGE: round 19 decision 3; the Trident
 * became 21, below), served by the original Mesa 6.5.3 s3v client in ciukigl-s3v.dll (sdk/mesa-historical/
 * s3v_module.c). Selected exactly like the Riva 128: the classic adapter refuses family 20, gl_module_dll names the DLL
 * and the OPEN is repeated through it. */
#define GL_MODULE_FAMILY_S3V 20u
/* fx-tridentxp round 3: every Trident 3D chip (Blade engine 9880/8400/8420/8500/8520/8600/8620, XP engine
 * 9910/8820), the kernel's private DRM driver 21 (trident_3d_drm.h TRIDENT_DRM_DRIVER_ID; the round-19 number 17
 * went to the SiS 315 lane and 19 to the i740 lane, 21 is the first number free above every lane), served by the
 * Mesa 6.5.3 trident client with the CiukiOS renderer in ciukigl-trident.dll (sdk/mesa-historical/
 * trident_module.c). Selected exactly like the Riva 128 and the ViRGE. RGB565 or XRGB8888 (not a 555 family). */
#define GL_MODULE_FAMILY_TRIDENT 21u

/* fx-gpuhist round 17: nonzero for a family whose colour buffer is X1R5G5B5 on a 15-bit mode, so that
 * opengl32 may use it on a lease whose format is XRGB1555 (present.c gl_mesa_lease refuses that
 * format for every family with RGB565 16-bit buffers, q3gl16). Only the Riva 128: the XFree86 nv
 * driver runs the NV03 at depth 15 and the kernel's 3D session admits no other 16-bit mode. Round 20: the
 * ViRGE too (its kernel session is the XRGB1555 screen: s3v_gl.c's 5:5:5 span routines, ledger item). */
int gl_module_family_555(uint32_t family);

/* fx-gpuhist round 22 (lead decision 3): the Savage, the kernel's classic DRM driver 1 (sdk/mesa/drivers/savage/savage.c
 * cm_savage_driver, id 1). */
#define GL_MODULE_FAMILY_SAVAGE 1u
/* fx-gpuhist round 22 (lead decision 3, docs/design/gpu-historical-ports.md "Round 22"): nonzero for a family whose
 * hardware renders a window's frame at the 16-bit desktop's own depth AND format, and whose kernel presents windows
 * (cm_driver.window_present): the window branch of present.c gl_mesa_lease then takes a 16-bit context on a 16-bit
 * desktop for it, as Windows 98's ICDs of these chips drew windows at the desktop depth. The display's own driver sets
 * the desktop's 16-bit format, so the family the kernel names (a QUERY at the desktop's size) is the evidence:
 *   Riva 128, ViRGE  X1R5G5B5 (their kernel sessions admit no other 16-bit mode: gl_module_family_555);
 *   Savage           R5G6B5: s3savage/platform.c programs every 16 bpp mode as 5:6:5 (red 5@11, green 6@5, blue 5@0),
 *                    Mesa 7.11's savage_xmesa.c has no 5:5:5 visual, and the kernel's scanout (savage3d.c scanout_valid)
 *                    refuses a 2-byte source on any other framebuffer layout.
 * Round 24 (lead decision 4): every family whose kernel now presents windows and whose 16-bit colour buffer is the
 * desktop's R5G6B5 (per-family evidence: docs/design/gpu-historical-ports.md "Round 24"): the classic DRI1 families
 * MGA (2), i810 (4), Rage 128 (6), Radeon (7), Mach64 (8), 3dfx (9), nouveau (10), each through its owner's
 * present_window (SiS 300 (3) and Unichrome (5) present windows too, but their 3D owners qualify on 32 bpp desktops
 * only, so they are not listed here), and the Gallium families R300, NV30, SVGA, i915 (11-14) through the shared
 * linuxdrm adapter's present_window. Not listed: the Voodoo board (22, full screen through its pass-through by
 * design), softpipe, and unused family 18. The i740 and SiS 315 are included below.
 * Round 25 (lead decision 3): SiS 300 (3) and Unichrome (5) too, now that their 3D owners qualify on 16 bpp R5G6B5
 * desktops as upstream Mesa 7.11.2 builds 16-bit visuals for them (sis_screen.c sisFillInModes bpp 16 ->
 * GL_UNSIGNED_SHORT_5_6_5; unichrome/via_screen.c viaFillInModes pixel_bits 16 -> GL_UNSIGNED_SHORT_5_6_5); and,
 * with the id clash of round 24 resolved (lead decision 4), the classic Mesa 7.11.2 i915 driver of gen2 (15,
 * GL_MODULE_FAMILY_I915_CLASSIC: i915/intel_screen.c intelCreateBuffer takes MESA_FORMAT_RGB565 for redBits 5; its
 * windows go through the shared linuxdrm adapter's present_window, i915_platform.c present_window_bo at cpp 2).
 * fx-tridentxp round 8: the Trident (21) too, through its owner's present_window (trident_3d_drm.c
 * tri_present_window); its 16-bit buffers are R5G6B5. Round 9: a 5:5:5 desktop is no longer refused at its open; the
 * kernel converts the presented boxes (drm.c drm_present_convert, fx-gpuhist round 25).
 * fx-i740win: the Intel740 (19) too, through its owner's present_window (i740_3d_drm.c window_present; the window's
 * private R5G6B5 planes on its R5G6B5 desktop, the only one its 3D session takes).
 * fx-sis315win: the SiS 315/330 (17, GL_MODULE_FAMILY_SIS315 below) too, through its session's present_window
 * (sis315_3d_gl.c); its 16-bit planes are R5G6B5, the SiS provider's only 16 bpp mode. */
#define GL_MODULE_FAMILY_MGA 2u
#define GL_MODULE_FAMILY_SIS 3u
#define GL_MODULE_FAMILY_I810 4u
#define GL_MODULE_FAMILY_UNICHROME 5u
#define GL_MODULE_FAMILY_R128 6u
#define GL_MODULE_FAMILY_RADEON 7u
/* Complete Mesa 7.11.2 R100/R200 GEM/DRI2 adapter in the classic library. */
#define GL_MODULE_FAMILY_RADEON_KMS 23u
#define GL_MODULE_FAMILY_MACH64 8u
#define GL_MODULE_FAMILY_TDFX 9u
#define GL_MODULE_FAMILY_NOUVEAU 10u
/* fx-gpuhist round 25: the classic Mesa 7.11.2 i915 driver serving gen2 (sdk/mesa/drivers/i915/wire.h
 * CM_I915_DRIVER_ID 15, src/kernel/drivers/video/intel2d/i915/device.c CIUKI_I915_FAMILY_GEN2). */
#define GL_MODULE_FAMILY_I915_CLASSIC 15u
int gl_module_window16(uint32_t family);
/* fx-d3d89 round 3: nonzero for a family whose GL module presents a selected plane itself, without the kernel's
 * CIUKI_DRM_PRESENT_PLANE (abi.h CIUKI_DRM_INFO_PRESENT_PLANE names the kernel driver's own capability). Only the
 * Riva 128: riva_module.c cm_device_present_plane answers FRONT as the plane already shown and BACK with the
 * original Utah-GLX swap (the 2D engine's blit), and nv3_3d_drm.c has no present_plane. Every other family presents
 * a selected plane through the kernel, so the OPEN reply's bit decides (mesa.c gl_mesa_present_planes). */
int gl_module_presents_planes(uint32_t family);

/* The DLL that serves a Gallium family ("ciukigl-r300.dll", ...), NULL for
 * the classic families and unknown numbers. */
const char *gl_module_dll(uint32_t family);
/* Selects the module for `family` for the rest of the process: 1 when it is
 * now (or already was) the selected one; 0 when its DLL cannot be loaded or
 * lacks a boundary function (nothing changes; the caller keeps the software
 * provider, and the refusal is recorded once); -1 when the process already
 * uses another module (one module per process: mesa_dispatch.inc caches
 * entry points). Families 0-10 select the classic module. */
int gl_module_select(uint32_t family);
/* Nonzero once a module serves the primary adapter in this process. */
int gl_module_selected(void);
/* The primary adapter's module's name ("classic" before any selection). */
const char *gl_module_name(void);
/* Lead decision D4: softpipe joins the software GL provider, selectable.
 * The faster fixed-function provider stays the default; the environment
 * variable CIUKI_GL_SOFTWARE=softpipe selects softpipe for contexts that
 * have no hardware lease. Read once per process. */
int gl_module_software_softpipe(void);

/* fx-voodoo12 round 2: the 3dfx Voodoo Graphics (121a:0001) / Voodoo2
 * (121a:0002) 3D add-in board, beside the primary adapter's family. Family
 * 22 (fx-gpuhist round 25, lead decision 4: the next free id after 21; it
 * was 15, which the older classic i915 driver already used as its DRM
 * driver id; the kernel never reports the board as the display's DRM
 * family, so gl_module_dll(22) stays NULL and reselect() never picks it). The board's PCI device names the module:
 * ciukigl-voodoo1.dll (Glide3x sst1), ciukigl-voodoo2.dll (Glide3x cvg). */
#define GL_MODULE_FAMILY_VOODOO 22u
/* fx-i740 round 3: the Intel740 (8086:7800), DRM family 19 (the kernel's
 * i740_3d_drm.c I740_DRM_DRIVER_ID; 16-18 belong to the other historical
 * ports). Its module is ciukigl-i740.dll: the Mesa 6.5.3 core with the
 * CiukiOS i740 renderer and the shared copied device
 * (sdk/mesa-historical/i740; staged by scripts/win32/glmodules.py since
 * fx-gpumerge round 4), selected like a Gallium family. fx-i740 round 6:
 * mesa.c's preselect() asks the family with one read-only QUERY before the
 * process's first OPEN and selects the DLL first (the classic module no
 * longer opens and closes the family; reselect() remains for a refused
 * QUERY). */
#define GL_MODULE_FAMILY_I740 19u
/* fx-sis315 round 3: the SiS 315PRO/325, 650-family, 330 (Xabre) and 660/760 3D engine, DRM family
 * 17 (the kernel's sis315_3d_gl.h SIS315_DRM_DRIVER_ID; 16 Riva 128, 19 Intel740 belong to the
 * other historical ports). Its module is ciukigl-sis315.dll: the Mesa 6.5.3 core with the CiukiOS
 * SiS 315/330 renderer and the shared copied device (sdk/mesa-historical/sis315_*.c,
 * staged by scripts/win32/glmodules.py since fx-gpumerge round 5), selected like a Gallium family
 * (fx-i740 round 6: preselect() asks the family with one QUERY before the first OPEN; reselect()
 * remains for a refused QUERY). */
#define GL_MODULE_FAMILY_SIS315 17u
/* fx-chromeh6 part 4: the VIA Chrome9 HD of the VX900 (1106:7122), DRM family 24 (CG_FAMILY_CHROME9,
 * sdk/gallium/ciuki_gallium.h; the next free number after RADEON_KMS's 23). Its kernel owner
 * (src/kernel/drivers/video/unichrome/chrome9_owner.c layout) reports it as the QUERY/OPEN reply's
 * driver. Its module is ciukigl-chrome9.dll: the 21.3.9 Gallium core with the Mesa 26.2.2 chrome9
 * driver back-ported onto it (sdk/gallium/chrome9, third_party/via-chrome9-f27a5925/PATCHES.md),
 * staged by scripts/win32/glmodules.py and selected like the other Gallium families. 32-bit
 * colour only (the owner refuses other depths), so it is not a window16 family. */
#define GL_MODULE_FAMILY_CHROME9 24u
const char *gl_module_voodoo_dll(uint32_t device);
/* fx-voodoo12 round 3 (docs/design/f7-family-3dfx-voodoo.md, "Direct3D:
 * the board as a secondary adapter"): one module per adapter. The board's
 * module has its own slot beside the primary adapter's (gl_module_select),
 * as the Windows OpenGL runtime keeps one ICD dispatch table per context
 * (DrvSetContext returns the ICD's table for the context it makes current).
 * gl_module_select_voodoo loads it into that slot: 1 loaded (or already),
 * 0 refused (load/export, recorded once; or an unknown device). */
int gl_module_select_voodoo(uint32_t device);
/* A context of the board's module exists: the DLL stays loaded for the
 * process (mesa_dispatch.inc caches its entry points per slot). */
void gl_module_voodoo_created(void);
/* Undoes gl_module_select_voodoo when no context of the board's module was
 * ever created (none of its entry points was cached): platform_shutdown,
 * FreeLibrary. No-op otherwise. */
void gl_module_release_voodoo(void);
/* The board's slot: loaded, its DLL name (NULL when not loaded). */
int gl_module_voodoo_loaded(void);
const char *gl_module_voodoo_name(void);
/* The slot the boundary calls below go to: nonzero the board's (when
 * loaded), zero the primary adapter's. mesa.c sets it for the context it
 * serves; the generated dispatch keeps one entry cache per slot. */
void gl_module_use_board(int on);
int gl_module_board_active(void);
/* The CiukiOS counterpart of the setting the 3dfx control panel and fxMesa
 * offered: MESA_GLX_FX (Mesa 6.2.1 docs/README.3DFX:196-206, drivers/x11/
 * xm_api.c, drivers/glide/fxwgl.c; round 3: 6.2.1 replaces 7.7.1), read
 * from the environment, then from the registry keys the Voodoo2 control
 * panel writes for Glide
 * (HKLM\Software\3Dfx Interactive\Voodoo2\Glide, then ...\Voodoo2:
 * Glide3x cvg/init/parse.c sst1InitGetenv). First character: 'd' disables
 * the board; 'w'/'W' also takes windowed contexts (xm_glide's window copy);
 * anything else, and the default (fxwgl.c: fxMesaCreateBestContext for
 * every window that is not explicitly windowed), full screen only. Read
 * once per process. */
#define GL_MODULE_VOODOO_FULLSCREEN 'f'
#define GL_MODULE_VOODOO_WINDOW 'w'
#define GL_MODULE_VOODOO_DISABLE 'd'
int gl_module_voodoo_mode(void);
/* fx-voodoo12 round 4: the registry reader opengl32 hands to the board's
 * module (cm_display.registry, sdk/mesa/ciuki_mesa.h): a value under
 * HKEY_LOCAL_MACHINE\<path> as text (REG_SZ as it is, REG_DWORD in
 * decimal), its length, 0 when absent or too long for value. The module's
 * Glide reads the 3dfx control panel's keys through it (Glide3x cvg
 * init/parse.c sst1InitGetenv), as Glide does on Windows 9x. */
unsigned gl_module_registry(const char *path, const char *name, char *value, unsigned bytes);

/* ---- the selected module's boundary (renames used by mesa.c) ---------- */
void gl_module_platform_initialize(void);
void gl_module_platform_shutdown(void);
struct cm_context *gl_module_create(const struct cm_display *, struct cm_context *);
void gl_module_destroy(struct cm_context *);
int gl_module_make_current(struct cm_context *);
int gl_module_swap(struct cm_context *);
int gl_module_finish(struct cm_context *);
int gl_module_swap_control(struct cm_context *);
int gl_module_set_swap_interval(struct cm_context *, int);
int gl_module_wait_swap(struct cm_context *);
void *gl_module_get_proc(const char *);
/* Private board loader entry, without switching the current GL dispatch. */
void *gl_module_voodoo_query_proc(void);
int gl_module_share(struct cm_context *, struct cm_context *);
void gl_module_error(unsigned);
void gl_module_get_cost(struct cm_context *, struct cm_cost *);
int gl_module_get_texture_stats(struct cm_context *, struct cm_texture_stats *);
struct cm_device *gl_module_device_open(cm_exchange, void *, const struct ciuki_w32_render3d_args *);
struct cm_device *gl_module_device_probe(cm_exchange, void *, const struct ciuki_w32_render3d_args *);
void gl_module_device_close(struct cm_device *);
struct cm_context *gl_module_device_context(struct cm_device *, struct cm_context *, int, unsigned, unsigned);
int gl_module_device_present(struct cm_device *);
int gl_module_device_present_plane(struct cm_device *, unsigned);
int gl_module_device_present_window(struct cm_device *, unsigned, unsigned[4]);
int gl_module_device_lease_gamma(const struct cm_device *);
int gl_module_device_window_present(const struct cm_device *);
int gl_module_device_follow(struct cm_device *, const struct ciuki_w32_render3d_args *);
void gl_module_device_state(const struct cm_device *, struct cm_device_status *);
int gl_module_device_can_follow(const struct cm_device *);
/* fx-gpuhist round 17: cm_flipped (ciuki_mesa.h: the swap already showed its frame, no PRESENT
 * follows) is an optional export of a module: 1 from a module that says so, 0 from the others. It
 * belongs to the selected module's own context type; the classic cm_flipped read through a foreign
 * module's context was a hazard of the previous boundary. */
int gl_module_flipped(struct cm_context *);
int gl_module_resize(struct cm_context *,unsigned,unsigned);

#ifndef GL_MODULE_IMPLEMENTATION
#define cm_platform_initialize gl_module_platform_initialize
#define cm_platform_shutdown gl_module_platform_shutdown
#define cm_create gl_module_create
#define cm_destroy gl_module_destroy
#define cm_swap gl_module_swap
#define cm_finish gl_module_finish
#define cm_swap_control gl_module_swap_control
#define cm_set_swap_interval gl_module_set_swap_interval
#define cm_wait_swap gl_module_wait_swap
#define cm_share gl_module_share
#define cm_error gl_module_error
#define cm_get_cost gl_module_get_cost
#define cm_device_open gl_module_device_open
#define cm_device_probe gl_module_device_probe
#define cm_device_close gl_module_device_close
#define cm_device_context gl_module_device_context
#define cm_device_present gl_module_device_present
#define cm_device_present_plane gl_module_device_present_plane
#define cm_device_present_window gl_module_device_present_window
#define cm_device_lease_gamma gl_module_device_lease_gamma
#define cm_device_window_present gl_module_device_window_present
#define cm_device_follow gl_module_device_follow
#define cm_device_state gl_module_device_state
#define cm_device_can_follow gl_module_device_can_follow
#define cm_flipped gl_module_flipped
#define cm_resize gl_module_resize
#endif
#endif
