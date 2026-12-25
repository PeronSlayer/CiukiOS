/* SPDX-License-Identifier: MIT
 * fx-integfix6 (docs/design/display-driver-model.md DM12): the GL adapter
 * (board.h) of the 3dfx Voodoo Graphics / Voodoo2 add-in board, a family
 * file of opengl32; the shared WGL bridge (mesa.c) names no board.
 *
 * fx-voodoo12 round 2 (docs/design/f7-family-3dfx-voodoo.md, fx-voodoo12
 * sections 3-5): as on Windows 9x with such a board, the desktop stays on
 * the primary adapter (Windows 98 Resource Kit: a secondary display must be
 * a display adapter with a secondary-display driver; the Voodoo boards are
 * 3D-only), and a GL program reaches the board through a GL that drives
 * Glide: Mesa's fxMesa opengl32 (drivers/windows/fx/fxwgl.c) or 3dfx's own
 * ICD, both of which take the board full screen. So by default a
 * full-screen context (the window holds the full-screen lease, USER's
 * captionless top-level popup) uses the board, which shows its frames
 * through the VGA pass-through relay; windowed contexts stay on the primary
 * adapter. The setting (gl_module_voodoo_mode, MESA_GLX_FX) may also send
 * windowed contexts to the board ('w': xm_glide's window copy, each frame
 * read back into the software provider's RAM buffer, which present.c
 * shows) or keep the board out ('d'). The board's request channel is the
 * kernel owner's private wire (voodoo_wire.h) under CIUKI_DRM_VOODOO_TOKEN
 * (abi.h). */
#include "internal.h"
#include "board.h"
#if !defined(W32_HOST_MODEL) || defined(CIUKI_MESA_HOST)
#include "module.h"
#include "../../../src/kernel/drivers/video/voodoo/voodoo_wire.h"
static const char gl_voodoo_reason[]="voodoo";
/* fx-voodoo12 round 3: the largest drawable a capability context asks the
 * board for: 640x480, the mode every Voodoo Graphics (4 MiB) and Voodoo2
 * board opens (voodoo_modes.inc), whatever the desktop's size. */
#define VOODOO_CAPS_WIDTH 640u
#define VOODOO_CAPS_HEIGHT 480u
int gl_board_setting(void) {
    int mode=gl_module_voodoo_mode();
    return mode==GL_MODULE_VOODOO_DISABLE ? GL_BOARD_DISABLE : mode==GL_MODULE_VOODOO_WINDOW ? GL_BOARD_WINDOW : GL_BOARD_FULLSCREEN;
}
int gl_board_ioctl(void *opaque,unsigned request,void *data,size_t bytes) {
    (void)opaque;
    struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,
        .kind=CIUKI_DRM_CONTROL,.token=CIUKI_DRM_VOODOO_TOKEN,.resource=request,.bytes=(uint32_t)bytes};
    return gl_mesa_render3d(&a,data);
}
/* The board as opengl32 reports it to WineD3D (gl_board_query) and binds
 * it: present (QUERY answered with a known device), a module named for it,
 * and the setting not 'd' (the 3dfx control panel's "disable"). QUERY needs
 * no session (fx-voodoo12 round 3: the kernel answers the memory from
 * Glide's own detection path): ENODEV without a board. The memory is FBI
 * and TMU 0, what Glide's grSstQueryHardware reports. */
int gl_board_query(struct gl_board *out) {
    struct cm_voodoo_info info={0};
    *out=(struct gl_board){0};
    if(gl_board_setting()==GL_BOARD_DISABLE || gl_board_ioctl(0,CM_VOODOO_IDENTITY,&info,sizeof(info)) ||
       !gl_module_voodoo_dll(info.device)) return 0;
    if(gl_module_select_voodoo(info.device)!=1) return 0;
    int (*query)(const struct cm_display *,struct cm_voodoo_info *,size_t)=gl_module_voodoo_query_proc();
    struct cm_display display={.driver=GL_MODULE_FAMILY_VOODOO,.chipset=info.device,
        .ioctl=gl_board_ioctl,.registry=gl_module_registry};
    if(!query || query(&display,&info,sizeof(info)) || info.device!=display.chipset || !info.fbi_mb || !info.tmus) {
        gl_module_release_voodoo();
        return 0;
    }
    *out=(struct gl_board){.device=info.device,.revision=info.revision,.frame_bytes=info.fbi_mb<<20,
        .texture_bytes=info.tmu_mb[0]<<20,.family=GL_MODULE_FAMILY_VOODOO,.caps_width=VOODOO_CAPS_WIDTH,
        .caps_height=VOODOO_CAPS_HEIGHT,.reason=gl_voodoo_reason,.opened_record="[gl] voodoo opened",
        .resized_record="[gl] voodoo resized drawable refused"};
    return 1;
}
/* Voodoo Graphics and Voodoo2 have a 16-bit depth buffer that shares the
 * aux buffer with destination alpha, and no stencil (Glide3x
 * grDepthBufferMode/grAlphaCombine; Mesa 6.2.1 drivers/glide/fxapi.c
 * fxMesaCreateContext: stencil only on Voodoo4/5), so a format qualifies
 * with 16 depth bits, no stencil and no alpha; the board renders RGB565
 * whatever the desktop's depth. */
int gl_board_format(unsigned color_bits, unsigned alpha_bits, unsigned depth_bits, unsigned stencil_bits) {
    (void)color_bits;
    return depth_bits==16 && !stencil_bits && !alpha_bits;
}
const char *gl_board_module(uint32_t device) { return gl_module_voodoo_dll(device); }
int gl_board_select(uint32_t device) { return gl_module_select_voodoo(device); }
void gl_board_created(void) { gl_module_voodoo_created(); }
void gl_board_release(void) { gl_module_release_voodoo(); }
#else
typedef int gl_board_model_unit;   /* the provider fixtures' simulated driver has no board */
#endif
