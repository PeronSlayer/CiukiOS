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
/* fx-voodoo12 round 5 (point 4): on a Voodoo Graphics board (121a:0001)
 * the page keeps its Glide settings in %WINDIR%\GLIDEENV.BAT, as 3dfx's
 * 3DFXPS.DLL did (sdk/voodoo/glide/glideenv.h): refresh[0] is the one
 * SST_SCREENREFRESH (0: the program's own rate), gamma the SST_?GAMMA
 * values in hundredths written with one decimal (0: Glide's own 1.7),
 * glide_vsync FX_GLIDE_SWAPINTERVAL (1/0); d3d_vsync and refresh[1..] are
 * unused there. The file is read and written through the host:
 * write 0: read at most cap bytes into text (*bytes), -ENOENT without a
 * file; write 1: replace the file with text[0..*bytes). 0 or -errno. */
typedef int (*cpv_file_fn)(void *ctx, int write, char *text, unsigned cap, unsigned *bytes);
#define CP_VOODOO_SST1_RATES 5u
/* The page's controls (voodoo_page.inc) and its place in the tab bar. */
enum { CP_VOODOO_GL = 6300, CP_VOODOO_MODE, CP_VOODOO_RATE, CP_VOODOO_GAMMA, CP_VOODOO_GAMMA_TEXT, CP_VOODOO_GLIDE_VSYNC,
       CP_VOODOO_D3D_VSYNC, CP_VOODOO_NOTE, CP_VOODOO_LABEL0 };
#define CP_VOODOO_TAB_INDEX 4
#endif
