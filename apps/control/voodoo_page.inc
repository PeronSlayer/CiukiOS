/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the 3D add-in board's page of Display Properties,
 * the counterpart of 3dfx's "3Dfx Voodoo2" tab (3dfxv2ps.dll, registered by
 * the Voodoo2 INF as the "3Dfx Voodoo2 Property Sheet"; 3dfx's Voodoo2
 * Support Guide and FAQ, 1998: "right click on desktop to bring up display
 * properties and click on the 3Dfx Voodoo2 Tab", the refresh rate under the
 * resolution, vertical sync for Glide and Direct3D under Advanced). It is
 * shown only when the board is present, as the tab appeared once the
 * driver was installed, and writes the values Glide and opengl32 read
 * (voodoo_settings.inc). Changes apply to programs started afterwards.
 * fx-voodoo12 round 5 (point 4): on a Voodoo Graphics board it is the
 * counterpart of 3dfx's Voodoo Graphics sheet (3DFXPS.DLL, kit 3.01.00:
 * "Glide Settings" with one "Refresh Rate" and "Sync Glide to refresh",
 * "Gamma Correction" in tenths): one refresh rate for every resolution
 * (Glide sst1's SST_SCREENREFRESH), gamma in steps of 0.1 and one vertical
 * sync setting, which Glide, the OpenGL module and Direct3D on the board
 * all follow (FX_GLIDE_SWAPINTERVAL), saved in %WINDIR%\GLIDEENV.BAT
 * (voodoo_settings.inc cpv_sst1_save). */
#include "voodoo_settings.inc"

static unsigned voodoo_device(struct cp_app *a)
{
    return a->host.voodoo_board && a->host.voodoo_registry ? a->host.voodoo_board(a->host.ctx) : 0u;
}
/* The tab's title: 3dfx's for the Voodoo2; the Voodoo Graphics in the same
 * form. Product names, not translated. */
static const char *voodoo_tab_title(unsigned device)
{
    return device == 0x0001u ? "3Dfx Voodoo Graphics" : "3Dfx Voodoo2"; /* l10n-ignore: product names */
}
static int voodoo_sst1(const struct cp_app *a) { return a->voodoo_device == 0x0001u; }
static unsigned voodoo_rate_hz(unsigned mode, unsigned index)
{
    static const unsigned rates[4] = {0, 75, 85, 120};
    return index == 1u ? cpv_base_rate(mode) : index < 5u && index != 0u ? rates[index - 1u] : 0u;
}
static unsigned voodoo_rate_index(unsigned mode, unsigned hz)
{
    for (unsigned i = 1; i < 5; i++) if (voodoo_rate_hz(mode, i) == hz) return i;
    return 0;
}
/* Glide's own gamma when the page sets none: cvg's kDefaultVoodoo2Gamma
 * 1.3 (init/gamma.c:46); sst1's 1.7 (Glide2x sst1 gsst.c:912
 * grGammaCorrectionValue(1.7f), Glide3x sst1 gsst.c:953). */
static unsigned voodoo_gamma_default(const struct cp_app *a) { return voodoo_sst1(a) ? 170u : 130u; }
static void voodoo_gamma_label(char *out, size_t cap, unsigned hundredths, unsigned fallback)
{
    unsigned g = hundredths ? hundredths : fallback;
    snprintf(out, cap, "%u.%02u", g / 100u, g % 100u);
}
static unsigned voodoo_sst1_rate_index(unsigned hz)
{
    for (unsigned i = 0; i < CP_VOODOO_SST1_RATES; i++) if (cpv_sst1_rates[i] == hz) return i + 1u;
    return 0;
}
static void voodoo_build(struct cp_app *a)
{
    /* Loaded for the present board (voodoo_loaded holds its device). */
    if (a->voodoo_loaded != (int)a->voodoo_device) {
        int e = voodoo_sst1(a) ? cpv_sst1_load(a->host.voodoo_registry, a->host.voodoo_glideenv, a->host.ctx, &a->voodoo)
                               : cpv_load(a->host.voodoo_registry, &a->voodoo);
        a->voodoo_loaded = (int)a->voodoo_device; a->voodoo_dirty = 0;
        if (e) text(a, C_STATUS, _("The 3D board settings could not be read; the defaults are shown."));
    }
    int sst1 = voodoo_sst1(a);
    int gap = 24, wide = CP_WIDTH - 2 * gap, line = desk_font_line(desk_theme->font_ui), row = line + 6;
    if (row < 20) row = 20;
    struct du_widget *w;
    add(a, DU_GROUP, CP_VOODOO_LABEL0, gap, 44, wide, 64, _("OpenGL"));
    add(a, DU_LABEL, CP_VOODOO_LABEL0 + 1, gap + 16, 62, 230, row, _("Use the 3D board for:"));
    const char *const gl[3] = {_("Full-screen programs"), _("Full-screen and windowed programs"), _("No programs")};
    for (unsigned k = 0; k < 3; k++) a->voodoo_gl_items[k] = (struct du_item){.text = {gl[k]}};
    w = add(a, DU_COMBO, CP_VOODOO_GL, gap + 250, 60, wide - 266, 24, "");
    w->items = a->voodoo_gl_items; w->count = 3; w->value = (int)(a->voodoo.gl < 3u ? a->voodoo.gl : 0u);
    add(a, DU_GROUP, CP_VOODOO_LABEL0 + 2, gap, 116, wide, 70, _("Refresh rate"));
    static char rate_text[CP_VOODOO_SST1_RATES][16];
    if (sst1) {
        /* Glide sst1: one SST_SCREENREFRESH for every resolution */
        add(a, DU_LABEL, CP_VOODOO_LABEL0 + 4, gap + 16, 134, 200, row, _("All resolutions:"));
        a->voodoo_rate_items[0] = (struct du_item){.text = {_("Program default")}};
        for (unsigned i = 0; i < CP_VOODOO_SST1_RATES; i++) {
            snprintf(rate_text[i], sizeof(rate_text[0]), _("%u Hz"), cpv_sst1_rates[i]);
            a->voodoo_rate_items[i + 1] = (struct du_item){.text = {rate_text[i]}};
        }
        w = add(a, DU_COMBO, CP_VOODOO_RATE, gap + 16, 152, 200, 24, "");
        w->items = a->voodoo_rate_items; w->count = CP_VOODOO_SST1_RATES + 1u;
        w->value = (int)voodoo_sst1_rate_index(a->voodoo.refresh[0]);
    } else {
        add(a, DU_LABEL, CP_VOODOO_LABEL0 + 3, gap + 16, 134, 150, row, _("Resolution:"));
        for (unsigned m = 0; m < CP_VOODOO_MODES; m++) a->voodoo_mode_items[m] = (struct du_item){.text = {cpv_mode_names[m]}};
        w = add(a, DU_COMBO, CP_VOODOO_MODE, gap + 16, 152, 150, 24, "");
        w->items = a->voodoo_mode_items; w->count = CP_VOODOO_MODES; w->value = (int)a->voodoo_mode;
        add(a, DU_LABEL, CP_VOODOO_LABEL0 + 4, gap + 186, 134, 200, row, _("Refresh rate:"));
        a->voodoo_rate_items[0] = (struct du_item){.text = {_("Program default")}};
        for (unsigned i = 1; i < 5; i++) {
            snprintf(rate_text[i - 1], sizeof(rate_text[0]), _("%u Hz"), voodoo_rate_hz(a->voodoo_mode, i));
            a->voodoo_rate_items[i] = (struct du_item){.text = {rate_text[i - 1]}};
    }
    w = add(a, DU_COMBO, CP_VOODOO_RATE, gap + 186, 152, 200, 24, "");
    w->items = a->voodoo_rate_items; w->count = 5;
    w->value = (int)voodoo_rate_index(a->voodoo_mode, a->voodoo.refresh[a->voodoo_mode < CP_VOODOO_MODES ? a->voodoo_mode : 0]);
    }
    add(a, DU_GROUP, CP_VOODOO_LABEL0 + 5, gap, 194, wide, 64, _("Gamma correction"));
    w = add(a, DU_TRACKBAR, CP_VOODOO_GAMMA, gap + 16, 214, 300, 28, "");
    unsigned fallback = voodoo_gamma_default(a);
    /* 3DFXPS.DLL's gamma is written with one decimal ("%.1f"): steps of 0.1 */
    du_trackbar_set(w, 50, 300, a->voodoo.gamma[0] ? (int)a->voodoo.gamma[0] : (int)fallback, sst1 ? 10 : 5, sst1 ? 50 : 25,
                    sst1 ? 50 : 25);
    char gamma[16];
    voodoo_gamma_label(gamma, sizeof(gamma), a->voodoo.gamma[0], fallback);
    add(a, DU_LABEL, CP_VOODOO_GAMMA_TEXT, gap + 330, 218, 80, row, gamma);
    if (sst1) {
        /* FX_GLIDE_SWAPINTERVAL: Glide's, fxMesa's (fxapi.c:573-577), and so
         * Direct3D's on the board (WineD3D over the OpenGL module) */
        w = add(a, DU_CHECKBOX, CP_VOODOO_GLIDE_VSYNC, gap, 268, wide, 22,
                _("Wait for vertical sync in Glide, OpenGL and Direct3D programs"));
        w->value = a->voodoo.glide_vsync != 0;
    } else {
        w = add(a, DU_CHECKBOX, CP_VOODOO_GLIDE_VSYNC, gap, 268, wide, 22, _("Wait for vertical sync in Glide programs"));
        w->value = a->voodoo.glide_vsync != 0;
        w = add(a, DU_CHECKBOX, CP_VOODOO_D3D_VSYNC, gap, 292, wide, 22, _("Wait for vertical sync in Direct3D programs"));
        w->value = a->voodoo.d3d_vsync != 0;
    }
    add(a, DU_LABEL, CP_VOODOO_NOTE, gap, 320, wide, 2 * (line + 1),
        _("The 3D board shows full-screen 3D through its pass-through cable. Changes apply to programs started afterwards."));
}
static void voodoo_changed(struct cp_app *a) { a->voodoo_dirty = 1; text(a, C_STATUS, ""); cp_display_sync(a); }
/* The page's controls, and Apply/OK while its settings are unsaved: they
 * are written first, then Display Properties' own Apply continues (0); a
 * refused write keeps the sheet open on its message (1). */
static int voodoo_event(struct cp_app *a, const struct du_event *e)
{
    if (!cp_display_page(a->page) || a->page != CP_DISPLAY) return 0;
    if ((e->id == CP_APPLY || e->id == CP_OK) && e->type == DU_EV_ACTIVATE && a->voodoo_dirty && a->voodoo_loaded) {
        int r = voodoo_sst1(a) ? cpv_sst1_save(a->host.voodoo_registry, a->host.voodoo_glideenv, a->host.ctx, &a->voodoo)
                               : cpv_save(a->host.voodoo_registry, &a->voodoo);
        if (r) {
            text(a, C_STATUS, r == -EACCES ? _("Only administrators can change the 3D board settings.")
                                          : _("The 3D board settings could not be saved."));
            return 1;
        }
        a->voodoo_dirty = 0;
        text(a, C_STATUS, _("3D board settings saved."));
        cp_display_sync(a);
        return 0;
    }
    if (a->display_tab != CP_VOODOO) return 0;
    switch (e->id) {
    case CP_VOODOO_GL:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < 3) { a->voodoo.gl = (unsigned)e->index; voodoo_changed(a); }
        return 1;
    case CP_VOODOO_MODE:
        if (e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < CP_VOODOO_MODES) {
            a->voodoo_mode = (unsigned)e->index; build(a);
        }
        return 1;
    case CP_VOODOO_RATE:
        if (voodoo_sst1(a)) {
            if (e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index <= CP_VOODOO_SST1_RATES) {
                a->voodoo.refresh[0] = e->index ? cpv_sst1_rates[e->index - 1] : 0u;
                voodoo_changed(a);
            }
            return 1;
        }
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < 5) {
            a->voodoo.refresh[a->voodoo_mode] = voodoo_rate_hz(a->voodoo_mode, (unsigned)e->index);
            voodoo_changed(a);
        }
        return 1;
    case CP_VOODOO_GAMMA:
        if (e->type == DU_EV_CHANGE && e->index >= 50 && e->index <= 300) {
            unsigned g = voodoo_sst1(a) ? ((unsigned)e->index + 5u) / 10u * 10u : (unsigned)e->index;
            for (unsigned c = 0; c < 3; c++) a->voodoo.gamma[c] = g;
            char gamma[16];
            voodoo_gamma_label(gamma, sizeof(gamma), g, voodoo_gamma_default(a));
            text(a, CP_VOODOO_GAMMA_TEXT, gamma);
            voodoo_changed(a);
        }
        return 1;
    case CP_VOODOO_GLIDE_VSYNC:
    case CP_VOODOO_D3D_VSYNC:
        if (e->type == DU_EV_CHANGE) {
            *(e->id == CP_VOODOO_GLIDE_VSYNC ? &a->voodoo.glide_vsync : &a->voodoo.d3d_vsync) = e->index != 0;
            voodoo_changed(a);
        }
        return 1;
    default: return 0;
    }
}
