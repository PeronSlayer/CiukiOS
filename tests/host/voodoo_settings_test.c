/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the 3D add-in board page's settings
 * (apps/control/voodoo_settings.inc) against an in-memory registry that
 * answers the Control Panel's W32R exchange (w32/server.h): defaults on an
 * empty machine, the names, types and values 3dfx's Voodoo2 control panel
 * wrote (Glide and D3D keys), Glide's read order (Glide key, then the
 * Voodoo2 key; REG_DWORD as text), defaults removing values (also from the
 * Voodoo2 key), and a refused write. fx-voodoo12 round 5 (point 4): the
 * Voodoo Graphics model (cpv_sst1_*): GLIDEENV.BAT as 3DFXPS.DLL writes it
 * (exact text), read back as Glide sst1 reads it, applied to an
 * environment through glideenv.h, MESA_GLX_FX alone in the registry, and
 * a refused file write. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../apps/control/voodoo_settings.inc"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#include "voodoo_registry_fixture.h"

/* What Glide's sst1InitGetenv returns for a name (parse.c:1100-1125, no
 * environment): the Glide key, then the Voodoo2 key, as text. */
static const char *glide_reads(const char *name)
{
    static char text[32];
    static const char *const order[2] = {"Software\\3Dfx Interactive\\Voodoo2\\Glide", "Software\\3Dfx Interactive\\Voodoo2"};
    for (unsigned k = 0; k < 2; k++) {
        uint32_t key = open_key(order[k], 0);
        if (key && !cpv_query(exchange, key, name, text, sizeof(text))) return text;
    }
    return NULL;
}
static const char *d3d_reads(const char *name)
{
    static char text[32];
    uint32_t key = open_key("Software\\3Dfx Interactive\\Voodoo2\\D3D", 0);
    return key && !cpv_query(exchange, key, name, text, sizeof(text)) ? text : NULL;
}
#define reset vr_reset

/* GLIDEENV.BAT in memory (cpv_file_fn). */
static char file_text[4096];
static unsigned file_bytes, file_writes;
static int file_present, file_deny;
static int file_io(void *ctx, int write, char *text, unsigned cap, unsigned *bytes)
{
    (void)ctx;
    if (write) {
        if (file_deny) return -EACCES;
        if (*bytes > sizeof(file_text)) return -ENOSPC;
        memcpy(file_text, text, *bytes); file_bytes = *bytes; file_present = 1; file_writes++;
        return 0;
    }
    if (!file_present) return -ENOENT;
    *bytes = file_bytes < cap ? file_bytes : cap;
    memcpy(text, file_text, *bytes);
    return 0;
}
/* A process environment for glideenv.h's apply. */
static char env_names[8][64], env_values[8][128];
static unsigned env_count;
static const char *env_get(void *ctx, const char *name)
{
    (void)ctx;
    for (unsigned i = 0; i < env_count; i++) if (!strcmp(env_names[i], name)) return env_values[i];
    return NULL;
}
static int env_put(void *ctx, const char *name, const char *value)
{
    (void)ctx;
    unsigned i = 0;
    while (i < env_count && strcmp(env_names[i], name)) i++;
    if (i == 8) return -1;
    if (i == env_count) { env_count++; snprintf(env_names[i], sizeof(env_names[i]), "%s", name); }
    snprintf(env_values[i], sizeof(env_values[i]), "%s", value);
    return 0;
}
static void test_voodoo_graphics(void)
{
    struct cp_voodoo_settings s, t;
    reset(); file_present = 0; file_writes = 0; file_deny = 0;
    /* no file: Glide's defaults (program rate, gamma 1.7), vsync shown on */
    CHECK(cpv_sst1_load(exchange, file_io, NULL, &s) == 0);
    CHECK(s.gl == CP_VOODOO_GL_FULLSCREEN && !s.refresh[0] && !s.gamma[0] && s.glide_vsync == 1 && key_count == 0);
    CHECK(cpv_sst1_load(exchange, NULL, NULL, &s) == -ENOSYS);
    /* the page's write: 3DFXPS.DLL's lines and order, CRLF, whole file */
    s = (struct cp_voodoo_settings){.gl = CP_VOODOO_GL_WINDOW, .gamma = {200, 200, 200}, .glide_vsync = 0};
    s.refresh[0] = 72;
    CHECK(cpv_sst1_save(exchange, file_io, NULL, &s) == 0 && file_writes == 1 && flushes == 1);
    static const char want[] = "SET SST_RGAMMA=2.0\r\nSET SST_GGAMMA=2.0\r\nSET SST_BGAMMA=2.0\r\n"
                               "SET SST_SCREENREFRESH=72\r\nSET FX_GLIDE_SWAPINTERVAL=0\r\n";
    CHECK(file_bytes == sizeof(want) - 1 && !memcmp(file_text, want, file_bytes));
    CHECK(!strcmp(glide_reads("MESA_GLX_FX"), "window") && !glide_reads("SSTV2_RGAMMA") && !glide_reads("FX_GLIDE_SWAPINTERVAL"));
    CHECK(!d3d_reads("SSTV2_SWAPINTERVAL"));
    CHECK(cpv_sst1_load(exchange, file_io, NULL, &t) == 0);
    CHECK(t.gl == s.gl && t.refresh[0] == 72 && t.gamma[0] == 200 && t.gamma[2] == 200 && t.glide_vsync == 0);
    /* the text in a program's environment (glideenv.h): every name, values
     * as written; a name the program has keeps its value */
    env_count = 0; env_put(NULL, "SST_SCREENREFRESH", "60");
    CHECK(cg_glideenv_apply(file_text, file_bytes, env_get, env_put, NULL) == 4);
    CHECK(!strcmp(env_get(NULL, "SST_GGAMMA"), "2.0") && !strcmp(env_get(NULL, "FX_GLIDE_SWAPINTERVAL"), "0"));
    CHECK(!strcmp(env_get(NULL, "SST_SCREENREFRESH"), "60"));
    /* defaults: no gamma or refresh line (Glide's own apply), the swap
     * interval always written as the sheet wrote it */
    t = (struct cp_voodoo_settings){.gl = CP_VOODOO_GL_FULLSCREEN, .glide_vsync = 1};
    CHECK(cpv_sst1_save(exchange, file_io, NULL, &t) == 0);
    CHECK(file_bytes == 29 && !memcmp(file_text, "SET FX_GLIDE_SWAPINTERVAL=1\r\n", 29));
    CHECK(cpv_sst1_load(exchange, file_io, NULL, &s) == 0 && !s.refresh[0] && !s.gamma[1] && s.glide_vsync == 1);
    /* hundredths are written in tenths (%.1f) */
    t.gamma[0] = 165; t.gamma[1] = 174; t.gamma[2] = 50; t.refresh[0] = 120;
    CHECK(cpv_sst1_save(exchange, file_io, NULL, &t) == 0);
    CHECK(strstr(file_text, "SET SST_RGAMMA=1.7\r\n") && strstr(file_text, "SET SST_GGAMMA=1.7\r\n"));
    CHECK(strstr(file_text, "SET SST_BGAMMA=0.5\r\n") && strstr(file_text, "SET SST_SCREENREFRESH=120\r\n"));
    /* a file edited by hand, read as Glide sst1 reads it: an unknown rate
     * is 60 Hz (init_sst1.c), SST_GAMMA sets every channel, lower case set */
    static const char hand[] = "@echo off\r\nset sst_screenrefresh=100\r\nSET SST_GAMMA=1.3\r\nSET SST_RGAMMA=2.4\r\n"
                               "SET FX_GLIDE_SWAPINTERVAL=2\r\n";
    memcpy(file_text, hand, sizeof(hand) - 1); file_bytes = sizeof(hand) - 1;
    CHECK(cpv_sst1_load(exchange, file_io, NULL, &s) == 0);
    CHECK(s.refresh[0] == 60 && s.gamma[0] == 130 && s.gamma[1] == 130 && s.gamma[2] == 130 && s.glide_vsync == 1);
    /* not an administrator: the file write is refused */
    file_deny = 1;
    unsigned writes = file_writes;
    CHECK(cpv_sst1_save(exchange, file_io, NULL, &t) == -EACCES && file_writes == writes);
    CHECK(cpv_sst1_save(exchange, NULL, NULL, &t) == -ENOSYS);
    file_deny = 0;
    /* the registry refused first: no file written */
    reset(); deny_create = 1;
    CHECK(cpv_sst1_save(exchange, file_io, NULL, &t) == -EACCES && file_writes == writes);
    deny_create = 0;
}

int main(void)
{
    struct cp_voodoo_settings s, t;
    /* an empty machine: Glide's defaults, nothing written by a load */
    reset();
    CHECK(cpv_load(exchange, &s) == 0);
    CHECK(s.gl == CP_VOODOO_GL_FULLSCREEN && s.glide_vsync == 1 && s.d3d_vsync == 1 && !s.gamma[0] && !s.refresh[2]);
    CHECK(key_count == 0);
    CHECK(cpv_load(NULL, &s) == -ENOSYS);
    /* the page's write, read back as Glide and the D3D driver read it */
    s.gl = CP_VOODOO_GL_WINDOW; s.refresh[2] = 85; s.refresh[1] = 70; s.gamma[0] = s.gamma[1] = s.gamma[2] = 170;
    s.glide_vsync = 0;
    CHECK(cpv_save(exchange, &s) == 0 && flushes == 2);
    CHECK(glide_reads("SSTV2_REFRESH_640x480") && !strcmp(glide_reads("SSTV2_REFRESH_640x480"), "85"));
    CHECK(!strcmp(glide_reads("SSTV2_REFRESH_640x400"), "70") && !glide_reads("SSTV2_REFRESH_800x600"));
    CHECK(!strcmp(glide_reads("SSTV2_GGAMMA"), "1.70") && !strcmp(glide_reads("FX_GLIDE_SWAPINTERVAL"), "0"));
    CHECK(!strcmp(glide_reads("MESA_GLX_FX"), "window"));
    CHECK(!strcmp(d3d_reads("SSTV2_REFRESH_640x480"), "85") && !strcmp(d3d_reads("SSTV2_BGAMMA"), "1.70"));
    CHECK(!d3d_reads("SSTV2_SWAPINTERVAL") && !d3d_reads("MESA_GLX_FX") && !d3d_reads("FX_GLIDE_SWAPINTERVAL"));
    {   /* types: refresh and gamma REG_SZ, swap interval REG_DWORD (the README) */
        uint32_t g = open_key("Software\\3Dfx Interactive\\Voodoo2\\Glide", 0);
        CHECK(find(g, "SSTV2_REFRESH_640x480")->type == 1 && find(g, "SSTV2_RGAMMA")->type == 1);
        CHECK(find(g, "FX_GLIDE_SWAPINTERVAL")->type == 4 && find(g, "FX_GLIDE_SWAPINTERVAL")->bytes == 4);
    }
    CHECK(cpv_load(exchange, &t) == 0 && !memcmp(&s, &t, sizeof(s)));
    /* back to the defaults: the values go, Glide's own defaults apply */
    t = (struct cp_voodoo_settings){.gl = CP_VOODOO_GL_FULLSCREEN, .glide_vsync = 1, .d3d_vsync = 0};
    CHECK(cpv_save(exchange, &t) == 0);
    CHECK(!glide_reads("SSTV2_REFRESH_640x480") && !glide_reads("SSTV2_RGAMMA") && !glide_reads("FX_GLIDE_SWAPINTERVAL"));
    CHECK(!strcmp(glide_reads("MESA_GLX_FX"), "fullscreen") && !strcmp(d3d_reads("SSTV2_SWAPINTERVAL"), "0"));
    CHECK(cpv_load(exchange, &s) == 0 && !memcmp(&s, &t, sizeof(s)));
    /* Glide's order: the Glide key before the Voodoo2 key; a REG_DWORD as
     * text; an unknown rate is the mode's base rate (video.c) */
    reset();
    put_text("Software\\3Dfx Interactive\\Voodoo2", "SSTV2_REFRESH_800x600", "120");
    put_text("Software\\3Dfx Interactive\\Voodoo2", "SSTV2_REFRESH_640x480", "75");
    put_text("Software\\3Dfx Interactive\\Voodoo2\\Glide", "SSTV2_REFRESH_640x480", "85");
    put_text("Software\\3Dfx Interactive\\Voodoo2\\Glide", "SSTV2_REFRESH_512x384", "100");
    put_text("Software\\3Dfx Interactive\\Voodoo2", "MESA_GLX_FX", "disable");
    put_dword("Software\\3Dfx Interactive\\Voodoo2", "FX_GLIDE_SWAPINTERVAL", 0);
    put_text("Software\\3Dfx Interactive\\Voodoo2\\Glide", "SSTV2_RGAMMA", "1.3");
    CHECK(cpv_load(exchange, &s) == 0);
    CHECK(s.refresh[2] == 85 && s.refresh[3] == 120 && s.refresh[0] == 60 && !s.refresh[4]);
    CHECK(s.gl == CP_VOODOO_GL_DISABLE && s.glide_vsync == 0 && s.gamma[0] == 130 && !s.gamma[1]);
    /* a save removes the Voodoo2 key's copies, which Glide reads second */
    s.refresh[3] = 0; s.gl = CP_VOODOO_GL_FULLSCREEN; s.glide_vsync = 1;
    CHECK(cpv_save(exchange, &s) == 0);
    CHECK(!glide_reads("SSTV2_REFRESH_800x600") && !glide_reads("FX_GLIDE_SWAPINTERVAL"));
    CHECK(!strcmp(glide_reads("MESA_GLX_FX"), "fullscreen") && !strcmp(glide_reads("SSTV2_REFRESH_512x384"), "60"));
    /* not an administrator: the write is refused, nothing changes */
    reset();
    deny_create = 1;
    s = (struct cp_voodoo_settings){.gl = CP_VOODOO_GL_WINDOW, .glide_vsync = 1, .d3d_vsync = 1};
    CHECK(cpv_save(exchange, &s) == -EACCES && !glide_reads("MESA_GLX_FX"));
    deny_create = 0;
    test_voodoo_graphics();
    fprintf(stderr, "voodoo settings: %s (%u exchanges)\n", failures ? "FAIL" : "PASS", exchanges);
    return failures ? 1 : 0;
}
