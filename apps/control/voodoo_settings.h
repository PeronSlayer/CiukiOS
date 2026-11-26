/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the settings of the 3D add-in board's Display
 * Properties page (voodoo_settings.inc stores them, voodoo_page.inc shows
 * them). */
#ifndef CP_VOODOO_SETTINGS_H
#define CP_VOODOO_SETTINGS_H
#define CP_VOODOO_MODES 5u
enum { CP_VOODOO_GL_FULLSCREEN, CP_VOODOO_GL_WINDOW, CP_VOODOO_GL_DISABLE };
struct cp_voodoo_settings {
    unsigned gl;                          /* MESA_GLX_FX */
    unsigned refresh[CP_VOODOO_MODES];    /* Hz; 0: the program's own rate (no value) */
    unsigned gamma[3];                    /* hundredths, R G B; 0: Glide's default 1.30 (no value) */
    unsigned glide_vsync, d3d_vsync;      /* 1 wait for the vertical retrace (no value), 0 not */
};
/* The page's controls (voodoo_page.inc) and its place in the tab bar. */
enum { CP_VOODOO_GL = 6300, CP_VOODOO_MODE, CP_VOODOO_RATE, CP_VOODOO_GAMMA, CP_VOODOO_GAMMA_TEXT, CP_VOODOO_GLIDE_VSYNC,
       CP_VOODOO_D3D_VSYNC, CP_VOODOO_NOTE, CP_VOODOO_LABEL0 };
#define CP_VOODOO_TAB_INDEX 4
#endif
