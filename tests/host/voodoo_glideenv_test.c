/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 5 (point 4): the Voodoo Graphics settings file in the
 * Glide sst1 client glue (sdk/voodoo/glide/init_sst1.c
 * cm_voodoo_glide_glideenv over glideenv.h), linked with the whole Glide
 * sst1 build (Glide3x or Glide2x) as the game DLLs and the OpenGL module
 * link it. argv[1]: an empty scratch folder.
 *   - a file as 3DFXPS.DLL writes it, plus what a user may have added
 *     (REM, @echo, a label, lower-case "set", a name Glide does not read, an
 *     empty value, a later SET of the same name): the SST_/FX_ names are set
 *     with the last value, the rest is ignored, a name the process already
 *     has keeps its value, and Glide's getenv sees the values;
 *   - the default path "%windir%\GLIDEENV.BAT" is read once per process;
 *   - no file, or a file over CG_GLIDEENV_MAX_BYTES, sets nothing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "glue.h"
#include "glideenv.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void put_file(const char *path, const char *text, size_t bytes)
{
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(text, 1, bytes, f) == bytes);
    if (f) fclose(f);
}
static int is(const char *name, const char *value)
{
    const char *v = getenv(name);
    return value ? v && !strcmp(v, value) : !v;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    char path[512], dir[512];
    snprintf(path, sizeof(path), "%s/glideenv.bat", argv[1]);
    /* what the process inherited */
    setenv("SST_BGAMMA", "2.2", 1);
    unsetenv("SST_RGAMMA"); unsetenv("SST_GGAMMA"); unsetenv("SST_SCREENREFRESH"); unsetenv("FX_GLIDE_SWAPINTERVAL");
    setenv("PATH_BEFORE", "kept", 1);
    static const char text[] =
        "@echo off\r\n"
        "REM Added by the 3Dfx display properties control panel.\r\n"
        "SET SST_RGAMMA=1.5\r\n"
        "SET SST_GGAMMA=1.6\r\n"
        "SET SST_BGAMMA=1.0\r\n"
        "set sst_screenrefresh=85\r\n"
        "SET FX_GLIDE_SWAPINTERVAL=0\r\n"
        "  \tSET PATH_BEFORE=C:\\GAMES\r\n"
        "SET MESA_GLX_FX=window\r\n"
        "SET SST_GAMMA=\r\n"
        ":later\r\n"
        "SET FX_GLIDE_SWAPINTERVAL=1\r\n"
        "SETX SST_VSYNC=1\r\n"
        "SET SST_VIDEO_24BPP=1";                       /* last line without CR LF */
    put_file(path, text, sizeof(text) - 1);
    CHECK(cm_voodoo_glide_glideenv(path) == 5);
    CHECK(is("SST_RGAMMA", "1.5") && is("SST_GGAMMA", "1.6") && is("SST_SCREENREFRESH", "85"));
    CHECK(is("FX_GLIDE_SWAPINTERVAL", "1"));                       /* the later SET wins */
    CHECK(is("SST_VIDEO_24BPP", "1"));
    CHECK(is("SST_BGAMMA", "2.2") && is("PATH_BEFORE", "kept"));    /* inherited: kept */
    CHECK(is("MESA_GLX_FX", NULL) && is("SST_GAMMA", NULL) && is("SST_VSYNC", NULL));
    /* the file as the Control Panel's Voodoo Graphics page writes it */
    unsetenv("SST_RGAMMA"); unsetenv("SST_GGAMMA"); unsetenv("SST_BGAMMA"); unsetenv("SST_SCREENREFRESH");
    unsetenv("FX_GLIDE_SWAPINTERVAL");
    static const char page[] = "SET SST_RGAMMA=2.0\r\nSET SST_GGAMMA=2.0\r\nSET SST_BGAMMA=2.0\r\n"
                               "SET SST_SCREENREFRESH=72\r\nSET FX_GLIDE_SWAPINTERVAL=0\r\n";
    put_file(path, page, sizeof(page) - 1);
    CHECK(cm_voodoo_glide_glideenv(path) == 5);
    CHECK(is("SST_RGAMMA", "2.0") && is("SST_BGAMMA", "2.0") && is("SST_SCREENREFRESH", "72") && is("FX_GLIDE_SWAPINTERVAL", "0"));
    /* larger than CG_GLIDEENV_MAX_BYTES: not read */
    unsetenv("SST_SCREENREFRESH");
    char *big = malloc(CG_GLIDEENV_MAX_BYTES + 64u);
    CHECK(big != NULL);
    if (big) {
        memset(big, ' ', CG_GLIDEENV_MAX_BYTES + 64u);
        memcpy(big, "SET SST_SCREENREFRESH=75\r\n", 26);
        put_file(path, big, CG_GLIDEENV_MAX_BYTES + 64u);
        free(big);
    }
    CHECK(cm_voodoo_glide_glideenv(path) == 0 && is("SST_SCREENREFRESH", NULL));
    /* no file */
    snprintf(path, sizeof(path), "%s/missing.bat", argv[1]);
    CHECK(cm_voodoo_glide_glideenv(path) == 0);
    /* the default path: windir + "\GLIDEENV.BAT" (on the host the backslash
     * is part of a file name), once per process */
    snprintf(dir, sizeof(dir), "%s/WINDOWS", argv[1]);
    snprintf(path, sizeof(path), "%s/WINDOWS\\GLIDEENV.BAT", argv[1]);
    static const char defaults[] = "SET SST_SCREENREFRESH=120\r\n";
    put_file(path, defaults, sizeof(defaults) - 1);
    setenv("windir", dir, 1);
    CHECK(cm_voodoo_glide_glideenv(NULL) == 1 && is("SST_SCREENREFRESH", "120"));
    unsetenv("SST_SCREENREFRESH");
    CHECK(cm_voodoo_glide_glideenv(NULL) == 0 && is("SST_SCREENREFRESH", NULL));    /* once */
    fprintf(stderr, "voodoo glideenv: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
