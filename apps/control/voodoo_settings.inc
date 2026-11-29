/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the settings of the 3D add-in board's Display
 * Properties page (voodoo_page.inc), stored where 3dfx's Windows driver for
 * the Voodoo2 kept them, so Glide finds them as it does on Windows 9x
 * (docs/design/f7-family-3dfx-voodoo.md, "Display Properties page and 3dfx
 * registry keys"):
 *
 *   - HKLM\Software\3Dfx Interactive\Voodoo2\Glide and ...\Voodoo2\D3D: the
 *     keys of the Voodoo2 control panel (Creative 3D Blaster Voodoo2 README,
 *     1998, sections 4 "Direct3D" and 5 "Glide": refresh SSTV2_REFRESH_<res>
 *     REG_SZ "60"/"75"/"85"/"120" (640x400 also "70"), gamma SSTV2_RGAMMA/
 *     GGAMMA/BGAMMA REG_SZ, FX_GLIDE_SWAPINTERVAL (Glide) and
 *     SSTV2_SWAPINTERVAL (D3D) REG_DWORD, 0 = "VSync OFF"; "Glide
 *     applications use the same Refresh Rate and Gamma settings as Direct3D
 *     applications"); the Voodoo2 INF's AddReg writes the same Glide values
 *     (gamma "1.30", refresh "60") and registers the page (3dfxv2ps.dll,
 *     "3Dfx Voodoo2 Property Sheet").
 *   - Glide reads every setting through sst1InitGetenv: the environment,
 *     then the Glide key, then the Voodoo2 key (cvg init/parse.c:31-36,
 *     1100-1125; REG_DWORD returned as decimal text, :1028-1052). The
 *     refresh override follows cvg init/video.c:1082-1190 (75, 85, 120 Hz,
 *     anything else the mode's base rate), gamma init/gamma.c:46,90-120
 *     (default 1.3, the user value scales the request).
 *   - MESA_GLX_FX (Mesa docs/README.3DFX: "fullscreen", "window",
 *     "disable"): opengl32's 3D add-in board setting (sdk/win32/opengl32/
 *     module.c gl_module_voodoo_mode, round 2 point 4), read in the same
 *     order; the page writes it in the Glide key.
 *
 * Pure: the registry is reached through the Win32 registry exchange the
 * Control Panel already uses (desk_w32_exchange, w32/server.h W32R_*), so
 * the host tests drive it with an in-memory registry. */
#include <w32/server.h>
#include "voodoo_settings.h"
#include "../../sdk/voodoo/glide/glideenv.h"   /* round 5: the Voodoo Graphics file */

#define CPV_ROOT "Software\\3Dfx Interactive\\Voodoo2"
static const char cpv_glide_key[] = CPV_ROOT "\\Glide", cpv_d3d_key[] = CPV_ROOT "\\D3D", cpv_root_key[] = CPV_ROOT;
static const char *const cpv_mode_names[CP_VOODOO_MODES] = {"512x384", "640x400", "640x480", "800x600", "1024x768"};
static const char *const cpv_gl_values[3] = {"fullscreen", "window", "disable"};
/* The rates Glide's mode table has per resolution (video.c): the first is
 * the base rate (any other value selects it), 640x400's is 70 Hz. */
static unsigned cpv_base_rate(unsigned mode) { return mode == 1u ? 70u : 60u; }

typedef uint32_t (*cpv_exchange_fn)(const void *, uint32_t, void *, uint32_t, uint32_t *);
struct cpv_reply { struct w32r_reply r; uint8_t bytes[512]; };

static int cpv_error(uint32_t e)
{
    switch (e) {
    case 0: return 0;
    case 2: case 3: case 259: return -ENOENT;
    case 5: return -EACCES;
    case 8: return -ENOMEM;
    default: return -EIO;
    }
}
/* One request: path for OPEN/CREATE, a value name, data with its type. */
static int cpv_call(cpv_exchange_fn x, unsigned op, uint32_t key, const char *path, const char *name, uint32_t type,
                    const void *data, unsigned bytes, struct cpv_reply *out)
{
    uint8_t wire[sizeof(struct w32r_request) + 64 + 32 + 32];
    if (!path) path = "";
    if (!name) name = "";
    size_t p = strlen(path) + 1, n = strlen(name) + 1;
    if (p > 64 || n > 32 || bytes > 32) return -EINVAL;
    struct w32r_request r = {.version = 1, .op = op, .key = key, .path_bytes = (uint32_t)p, .name_bytes = (uint32_t)n,
        .access = op == W32R_OPEN ? 0x20019u : op == W32R_CREATE ? 0x2001fu : 0u, .type = type, .data_bytes = bytes};
    memcpy(wire, &r, sizeof(r));
    memcpy(wire + sizeof(r), path, p);
    memcpy(wire + sizeof(r) + p, name, n);
    if (bytes) memcpy(wire + sizeof(r) + p + n, data, bytes);
    uint32_t used = 0, e = x(wire, (uint32_t)(sizeof(r) + p + n + bytes), out, sizeof(*out), &used);
    if (e) return cpv_error(e);
    if (used < sizeof(out->r) || out->r.version != 1 || out->r.data_bytes > sizeof(out->bytes) ||
        used != sizeof(out->r) + out->r.data_bytes) return -EIO;
    return cpv_error(out->r.error);
}
/* A value as Glide's GetRegistryKey gives it: REG_SZ (UTF-16LE on the wire,
 * ASCII here) or REG_DWORD as decimal text. 0, -ENOENT or -errno. */
static int cpv_query(cpv_exchange_fn x, uint32_t key, const char *name, char *text, unsigned cap)
{
    struct cpv_reply r;
    int e = cpv_call(x, W32R_QUERY, key, NULL, name, 0, NULL, 0, &r);
    if (e) return e;
    if (r.r.type == 4u && r.r.data_bytes == 4u) {
        uint32_t v = r.bytes[0] | (uint32_t)r.bytes[1] << 8 | (uint32_t)r.bytes[2] << 16 | (uint32_t)r.bytes[3] << 24;
        snprintf(text, cap, "%u", v);
        return 0;
    }
    if (r.r.type != 1u || r.r.data_bytes % 2u) return -EINVAL;
    unsigned at = 0;
    for (unsigned i = 0; i + 1 < r.r.data_bytes && at + 1 < cap; i += 2) {
        unsigned c = r.bytes[i] | (unsigned)r.bytes[i + 1] << 8;
        if (!c) break;
        if (c > 126u) return -EINVAL;
        text[at++] = (char)c;
    }
    text[at] = 0;
    return 0;
}
static int cpv_set_text(cpv_exchange_fn x, uint32_t key, const char *name, const char *value, struct cpv_reply *r)
{
    uint8_t data[32];
    unsigned n = 0;
    for (; *value && n + 4 <= sizeof(data); value++) { data[n++] = (uint8_t)*value; data[n++] = 0; }
    data[n++] = 0; data[n++] = 0;
    return cpv_call(x, W32R_SET, key, NULL, name, 1u, data, n, r);
}
static int cpv_set_dword(cpv_exchange_fn x, uint32_t key, const char *name, uint32_t v, struct cpv_reply *r)
{
    const uint8_t data[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    return cpv_call(x, W32R_SET, key, NULL, name, 4u, data, 4u, r);
}
static int cpv_unset(cpv_exchange_fn x, uint32_t key, const char *name, struct cpv_reply *r)
{
    int e = cpv_call(x, W32R_DELETE_VALUE, key, NULL, name, 0, NULL, 0, r);
    return e == -ENOENT ? 0 : e;
}
static unsigned cpv_hundredths(const char *s)
{
    unsigned whole = 0, frac = 0, digits = 0;
    for (; *s >= '0' && *s <= '9' && whole < 100u; s++) whole = whole * 10u + (unsigned)(*s - '0');
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) if (digits < 2) { frac = frac * 10u + (unsigned)(*s - '0'); digits++; }
    if (digits == 1) frac *= 10u;
    unsigned v = whole * 100u + frac;
    return v >= 10u && v <= 500u ? v : 0u;
}

/* What Glide would read: the Glide key first, then the Voodoo2 key (no
 * environment: the page shows the machine setting). Absent keys give the
 * defaults. 0 or -errno of a failed exchange. */
static int cpv_load(cpv_exchange_fn x, struct cp_voodoo_settings *s)
{
    *s = (struct cp_voodoo_settings){.gl = CP_VOODOO_GL_FULLSCREEN, .glide_vsync = 1u, .d3d_vsync = 1u};
    if (!x) return -ENOSYS;
    struct cpv_reply r;
    uint32_t keys[2] = {0, 0};
    const char *paths[2] = {cpv_glide_key, cpv_root_key};
    int e = 0;
    for (unsigned k = 0; k < 2 && !e; k++) {
        e = cpv_call(x, W32R_OPEN, W32R_HKLM, paths[k], NULL, 0, NULL, 0, &r);
        if (!e) keys[k] = r.r.key;
        else if (e == -ENOENT) e = 0;
    }
    char text[24];
    unsigned found = 0;                   /* 1: FX_GLIDE_SWAPINTERVAL, 2: MESA_GLX_FX */
    for (unsigned k = 0; k < 2 && !e; k++) {
        if (!keys[k]) continue;
        for (unsigned m = 0; m < CP_VOODOO_MODES; m++) {
            char name[32];
            snprintf(name, sizeof(name), "SSTV2_REFRESH_%s", cpv_mode_names[m]);
            if (!s->refresh[m] && !cpv_query(x, keys[k], name, text, sizeof(text))) {
                unsigned hz = (unsigned)atoi(text);
                s->refresh[m] = hz == 75u || hz == 85u || hz == 120u ? hz : cpv_base_rate(m);
            }
        }
        static const char *const gamma[3] = {"SSTV2_RGAMMA", "SSTV2_GGAMMA", "SSTV2_BGAMMA"};
        for (unsigned c = 0; c < 3; c++)
            if (!s->gamma[c] && !cpv_query(x, keys[k], gamma[c], text, sizeof(text))) s->gamma[c] = cpv_hundredths(text);
        if (!(found & 1u) && !cpv_query(x, keys[k], "FX_GLIDE_SWAPINTERVAL", text, sizeof(text))) {
            s->glide_vsync = atoi(text) != 0;
            found |= 1u;
        }
        /* module.c gl_module_voodoo_mode's reading of the value */
        if (!(found & 2u) && !cpv_query(x, keys[k], "MESA_GLX_FX", text, sizeof(text))) {
            s->gl = text[0] == 'd' ? CP_VOODOO_GL_DISABLE : text[0] == 'w' || text[0] == 'W' ? CP_VOODOO_GL_WINDOW
                                                                                       : CP_VOODOO_GL_FULLSCREEN;
            found |= 2u;
        }
    }
    for (unsigned k = 0; k < 2; k++) if (keys[k]) (void)cpv_call(x, W32R_CLOSE, keys[k], NULL, NULL, 0, NULL, 0, &r);
    if (!e && !cpv_call(x, W32R_OPEN, W32R_HKLM, cpv_d3d_key, NULL, 0, NULL, 0, &r)) {
        uint32_t d3d = r.r.key;
        if (!cpv_query(x, d3d, "SSTV2_SWAPINTERVAL", text, sizeof(text))) s->d3d_vsync = atoi(text) != 0;
        (void)cpv_call(x, W32R_CLOSE, d3d, NULL, NULL, 0, NULL, 0, &r);
    }
    return e;
}

/* The control panel's write: refresh and gamma to both keys (the README's
 * one setting for Glide and Direct3D), the swap interval to each API's key,
 * MESA_GLX_FX to the Glide key; a default removes the value, so Glide's own
 * default applies, and the same names are removed from the Voodoo2 key,
 * which Glide reads after the Glide key. Then FLUSH. 0 or -errno (-EACCES:
 * not an administrator). */
static int cpv_save(cpv_exchange_fn x, const struct cp_voodoo_settings *s)
{
    if (!x) return -ENOSYS;
    struct cpv_reply r;
    const char *paths[2] = {cpv_glide_key, cpv_d3d_key};
    int e = cpv_call(x, W32R_OPEN, W32R_HKLM, cpv_root_key, NULL, 0, NULL, 0, &r);
    if (!e) {
        uint32_t root = r.r.key;
        static const char *const names[] = {"SSTV2_REFRESH_512x384", "SSTV2_REFRESH_640x400", "SSTV2_REFRESH_640x480",
            "SSTV2_REFRESH_800x600", "SSTV2_REFRESH_1024x768", "SSTV2_RGAMMA", "SSTV2_GGAMMA", "SSTV2_BGAMMA",
            "FX_GLIDE_SWAPINTERVAL", "MESA_GLX_FX"};
        for (unsigned i = 0; i < sizeof(names) / sizeof(*names) && !e; i++) e = cpv_unset(x, root, names[i], &r);
        if (!e) e = cpv_call(x, W32R_FLUSH, root, NULL, NULL, 0, NULL, 0, &r);
        (void)cpv_call(x, W32R_CLOSE, root, NULL, NULL, 0, NULL, 0, &r);
    } else if (e == -ENOENT) e = 0;
    for (unsigned k = 0; k < 2 && !e; k++) {
        e = cpv_call(x, W32R_CREATE, W32R_HKLM, paths[k], NULL, 0, NULL, 0, &r);
        if (e) break;
        uint32_t key = r.r.key;
        char name[32], text[16];
        for (unsigned m = 0; m < CP_VOODOO_MODES && !e; m++) {
            snprintf(name, sizeof(name), "SSTV2_REFRESH_%s", cpv_mode_names[m]);
            if (!s->refresh[m]) e = cpv_unset(x, key, name, &r);
            else { snprintf(text, sizeof(text), "%u", s->refresh[m]); e = cpv_set_text(x, key, name, text, &r); }
        }
        static const char *const gamma[3] = {"SSTV2_RGAMMA", "SSTV2_GGAMMA", "SSTV2_BGAMMA"};
        for (unsigned c = 0; c < 3 && !e; c++) {
            if (!s->gamma[c]) e = cpv_unset(x, key, gamma[c], &r);
            else {
                snprintf(text, sizeof(text), "%u.%02u", s->gamma[c] / 100u, s->gamma[c] % 100u);
                e = cpv_set_text(x, key, gamma[c], text, &r);
            }
        }
        const char *interval = k == 0 ? "FX_GLIDE_SWAPINTERVAL" : "SSTV2_SWAPINTERVAL";
        unsigned vsync = k == 0 ? s->glide_vsync : s->d3d_vsync;
        if (!e) e = vsync ? cpv_unset(x, key, interval, &r) : cpv_set_dword(x, key, interval, 0u, &r);
        if (!e && k == 0) e = cpv_set_text(x, key, "MESA_GLX_FX", cpv_gl_values[s->gl < 3u ? s->gl : 0u], &r);
        if (!e) e = cpv_call(x, W32R_FLUSH, key, NULL, NULL, 0, NULL, 0, &r);
        (void)cpv_call(x, W32R_CLOSE, key, NULL, NULL, 0, NULL, 0, &r);
    }
    return e;
}

/* ---- fx-voodoo12 round 5 (point 4): the Voodoo Graphics board ----
 * Glide sst1 reads only the environment, so 3dfx's Voodoo Graphics sheet
 * (3DFXPS.DLL, kit 3.01.00) wrote its Glide settings as SET lines of
 * %WINDIR%\glideenv.bat (glideenv.h). The page writes the same file in the
 * same order and format ("SET SST_RGAMMA=%.1f" x3, "SET SST_SCREENREFRESH=%d",
 * "SET FX_GLIDE_SWAPINTERVAL=%d", the whole file replaced as its fopen "w"
 * did); a value at Glide's own default is left out (the sheet had no such
 * state for refresh and gamma: CiukiOS keeps the page's "Program default"
 * and lets Glide's 1.7 stand), the swap interval is always written as the
 * sheet wrote it. The Voodoo Graphics Glide DLLs and OpenGL module load the
 * file into each program's environment (init_sst1.c), Direct3D on the
 * board runs on that OpenGL module. MESA_GLX_FX stays opengl32's registry
 * value (cpv_save_gl). */
static const unsigned cpv_sst1_rates[CP_VOODOO_SST1_RATES] = {60, 72, 75, 85, 120};   /* init_sst1.c's SST_SCREENREFRESH */
static unsigned cpv_sst1_tenths(unsigned hundredths) { return (hundredths + 5u) / 10u; }
/* What Glide sst1 makes of the file's values (init_sst1.c: SST_SCREENREFRESH
 * 72/75/85/120, anything else 60; SST_GAMMA before SST_?GAMMA per channel as
 * sst1InitGamma reads them, initvg/gamma.c:66-90; FX_GLIDE_SWAPINTERVAL's
 * number, 3DFXPS's atoi). Values absent from the file keep s's. */
static void cpv_sst1_parse(const char *text, unsigned bytes, struct cp_voodoo_settings *s)
{
    char name[CG_GLIDEENV_NAME_MAX], value[CG_GLIDEENV_VALUE_MAX];
    unsigned at = 0, rgb[3] = {0, 0, 0}, all = 0;
    while (text && bytes <= CG_GLIDEENV_MAX_BYTES && cg_glideenv_next(text, bytes, &at, name, value)) {
        static const char *const gamma[3] = {"SST_RGAMMA", "SST_GGAMMA", "SST_BGAMMA"};
        if (!strcmp(name, "SST_SCREENREFRESH")) {
            unsigned hz = (unsigned)atoi(value);
            s->refresh[0] = hz == 72u || hz == 75u || hz == 85u || hz == 120u ? hz : 60u;
        } else if (!strcmp(name, "FX_GLIDE_SWAPINTERVAL")) s->glide_vsync = atoi(value) != 0;
        else if (!strcmp(name, "SST_GAMMA")) all = cpv_hundredths(value);
        for (unsigned c = 0; c < 3; c++) if (!strcmp(name, gamma[c])) rgb[c] = cpv_hundredths(value);
    }
    for (unsigned c = 0; c < 3; c++) if (all || rgb[c]) s->gamma[c] = all ? all : rgb[c];
}
/* The file's text for s (CRLF lines). Bytes, or 0 when cap is too small. */
static unsigned cpv_sst1_text(const struct cp_voodoo_settings *s, char *out, unsigned cap)
{
    static const char *const gamma[3] = {"SST_RGAMMA", "SST_GGAMMA", "SST_BGAMMA"};
    unsigned n = 0;
    int w;
    for (unsigned c = 0; c < 3; c++) {
        if (!s->gamma[c]) continue;
        unsigned t = cpv_sst1_tenths(s->gamma[c]);
        w = snprintf(out + n, cap - n, "SET %s=%u.%u\r\n", gamma[c], t / 10u, t % 10u);   /* l10n-ignore: Glide environment batch line */
        if (w < 0 || (unsigned)w >= cap - n) return 0;
        n += (unsigned)w;
    }
    if (s->refresh[0]) {
        w = snprintf(out + n, cap - n, "SET SST_SCREENREFRESH=%u\r\n", s->refresh[0]);   /* l10n-ignore: Glide environment batch line */
        if (w < 0 || (unsigned)w >= cap - n) return 0;
        n += (unsigned)w;
    }
    w = snprintf(out + n, cap - n, "SET FX_GLIDE_SWAPINTERVAL=%u\r\n", s->glide_vsync ? 1u : 0u);   /* l10n-ignore: Glide environment batch line */
    if (w < 0 || (unsigned)w >= cap - n) return 0;
    return n + (unsigned)w;
}
/* MESA_GLX_FX alone, in the Glide key opengl32 reads (module.c
 * gl_module_voodoo_mode), then FLUSH. 0 or -errno (-EACCES). */
static int cpv_save_gl(cpv_exchange_fn x, unsigned gl)
{
    if (!x) return -ENOSYS;
    struct cpv_reply r;
    int e = cpv_call(x, W32R_CREATE, W32R_HKLM, cpv_glide_key, NULL, 0, NULL, 0, &r);
    if (e) return e;
    uint32_t key = r.r.key;
    e = cpv_set_text(x, key, "MESA_GLX_FX", cpv_gl_values[gl < 3u ? gl : 0u], &r);
    if (!e) e = cpv_call(x, W32R_FLUSH, key, NULL, NULL, 0, NULL, 0, &r);
    (void)cpv_call(x, W32R_CLOSE, key, NULL, NULL, 0, NULL, 0, &r);
    return e;
}
/* The Voodoo Graphics page: MESA_GLX_FX from the registry (cpv_load), the
 * Glide settings from the file; no file gives Glide's defaults with the
 * swap interval shown on (3DFXPS's reading of an unset variable). */
static int cpv_sst1_load(cpv_exchange_fn x, cpv_file_fn file, void *ctx, struct cp_voodoo_settings *s)
{
    int e = cpv_load(x, s);
    unsigned gl = s->gl;
    *s = (struct cp_voodoo_settings){.gl = gl, .glide_vsync = 1u, .d3d_vsync = 1u};
    if (!file) return e ? e : -ENOSYS;
    char *text = malloc(CG_GLIDEENV_MAX_BYTES);
    if (!text) return -ENOMEM;
    unsigned bytes = 0;
    int f = file(ctx, 0, text, CG_GLIDEENV_MAX_BYTES, &bytes);
    if (!f) cpv_sst1_parse(text, bytes, s);
    free(text);
    return e ? e : f == -ENOENT ? 0 : f;
}
/* MESA_GLX_FX, then the file. 0 or -errno (-EACCES: not an administrator). */
static int cpv_sst1_save(cpv_exchange_fn x, cpv_file_fn file, void *ctx, const struct cp_voodoo_settings *s)
{
    if (!file) return -ENOSYS;
    int e = cpv_save_gl(x, s->gl);
    if (e) return e;
    char text[256];
    unsigned bytes = cpv_sst1_text(s, text, sizeof(text));
    return bytes ? file(ctx, 1, text, sizeof(text), &bytes) : -EINVAL;
}
