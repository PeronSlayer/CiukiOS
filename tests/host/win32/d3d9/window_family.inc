/* SPDX-License-Identifier: MIT
 * fx-d3dsav round 6 (--windowed on Matrox, i810, SiS, Unichrome, Rage 128 and
 * the GL-module families). USER grants a captioned window's GPU region as on
 * Savage (mesa_boundary.c; fx-glwindow): the DRM token is the drawable handle
 * 21 instead of a lease, and the kernel applies display_drawable_drm_control's
 * rule with the real drm.c helpers on this family's driver table.
 *
 * fx-d3d89: since fx-gpuhist round 24 (commit 34097bc51, 2026-11-29) every
 * family's kernel owner presents windows (rage128/matrox/sis/unichrome
 * mesa_owner.c present_window, i810/mesa_drm.c present_window, i740_3d_drm.c
 * window_present; sdk/mesa cm_driver.window_present=1), and opengl32
 * gl_caps_window reports windowed rendering for each of these families at 16
 * and 32 bpp (module.c gl_module_window16, round 25). WineD3D therefore
 * reports D3DCAPS2/DDCAPS2_CANRENDERWINDOWED and accepts a windowed device, as
 * on Savage. The window drawable's swaps reach the screen through the
 * kernel's PRESENT_WINDOW (drm.c drm_present_window -> the driver's
 * present_window): modelled here as mesa_boundary.c models Savage's, a counted
 * copy of the presented plane into the window's one box at (100,50). */
extern int d3d_windowed;
extern unsigned d3d_mode_w,d3d_mode_h; /* platform.c */
static unsigned family_window_requests,family_window_releases,family_window_swapping;
static unsigned family_window_presents,family_window_plane;
int32_t w32_user_gl_window(DWORD dc,DWORD action,DWORD *out) {
    (void)dc; assert(d3d_windowed && action<=2);
    if(action==1) { family_window_requests++; out[0]=21; out[1]=model.generation; out[2]=d3d_mode_w; out[3]=d3d_mode_h; }
    if(action==2) family_window_swapping++;
    if(!action) family_window_releases++;
    return 0;
}
static int family_present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    (void)p; assert(fb->generation==model.generation && w && w->count==1 && w->x==100 && w->y==50);
    assert(plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK);
    family_window_plane=plane; family_window_presents++; return 0;
}
/* The window drawable's authority (token 21) instead of a lease. A window
 * drawable stays one after the program goes to full screen, until its
 * context closes (mesa_boundary.c, fx-d3dsav round 11). */
static int family_window_exchange(struct ciuki_w32_render3d_args *a,int *lease) {
    if(!d3d_windowed && a->token!=21) return 1;
    *lease=a->token==21 && a->generation==model.generation;
    if(a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE) return -13;
    if(a->kind==CIUKI_DRM_OPEN && *lease && drm_window_open_refused(model.service)) return -95;
    if(a->kind==CIUKI_DRM_PRESENT_WINDOW) {
        struct fb_device screen={.width=1024,.height=768,.bpp=d3d_native_color_bits(),.generation=model.generation};
        struct render3d_window w={.x=100,.y=50,.count=1,.box={{100,50,100+(int)d3d_mode_w,50+(int)d3d_mode_h}}};
        return *lease ? drm_present_window(model.service,10,a,&screen,&w) : -13;
    }
    return 1;
}
#define D3D_PRESENT_WINDOW family_present_window
#define D3D_WINDOW_RENDERING 1
#define D3D_WINDOW_REQUESTS family_window_requests
#define D3D_WINDOW_PRESENTS family_window_presents
#define D3D_WINDOW_PLANE family_window_plane
