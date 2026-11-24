/* SPDX-License-Identifier: MIT
 * fx-d3dsav round 6 (--windowed on a family whose kernel DRM driver presents
 * no windows: Matrox, i810, SiS, Unichrome, Rage 128). USER grants a
 * captioned window's GPU region as on Savage (mesa_boundary.c; fx-glwindow),
 * and the kernel applies display_drawable_drm_control's round 5 rule with
 * the real drm.c helper on this family's driver table: the window drawable's
 * OPEN is refused with EOPNOTSUPP. WineD3D reports no windowed rendering on
 * such a family (opengl32 gl_caps_window), so a windowed Direct3D device is
 * refused before any window region is asked for: these counters stay 0. */
extern int d3d_windowed;
static unsigned family_window_requests,family_window_releases,family_window_refusals;
int32_t w32_user_gl_window(DWORD dc,DWORD action,DWORD *out) {
    (void)dc; assert(d3d_windowed && action<=2);
    if(action==1) { family_window_requests++; out[0]=21; out[1]=model.generation; out[2]=320; out[3]=240; }
    if(!action) family_window_releases++;
    return 0;
}
/* The window drawable's authority (token 21) instead of a lease. */
static int family_window_exchange(struct ciuki_w32_render3d_args *a,int *lease) {
    if(!d3d_windowed) return 1;
    *lease=a->token==21 && a->generation==model.generation;
    if(a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE || a->kind==CIUKI_DRM_PRESENT_WINDOW) return -13;
    if(a->kind==CIUKI_DRM_OPEN && *lease && drm_window_open_refused(model.service)) { family_window_refusals++; return -95; }
    return 1;
}
#define D3D_WINDOW_REQUESTS (family_window_requests+family_window_releases+family_window_refusals)
