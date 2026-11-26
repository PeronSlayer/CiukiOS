/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the 3D add-in board page's settings
 * (apps/control/voodoo_settings.inc) against an in-memory registry that
 * answers the Control Panel's W32R exchange (w32/server.h): defaults on an
 * empty machine, the names, types and values 3dfx's Voodoo2 control panel
 * wrote (Glide and D3D keys), Glide's read order (Glide key, then the
 * Voodoo2 key; REG_DWORD as text), defaults removing values (also from the
 * Voodoo2 key), and a refused write. */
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
    fprintf(stderr, "voodoo settings: %s (%u exchanges)\n", failures ? "FAIL" : "PASS", exchanges);
    return failures ? 1 : 0;
}
