/* fx-cardbus round 2: Windows 98's two-tab PC Card (PCMCIA) Properties through
 * the production Control Panel on the call-107 fixture (a 3Com Megahertz
 * 3CXEM556 and a CardBus RTL8139): Socket Status with the two per-user check
 * boxes, Global Settings with the card services shared memory window
 * (Automatic selection on and off, an administrator and a Standard user,
 * SYSTEM SETTING 13's text) and "Disable PC card sound effects"; the options'
 * round trip through desktop.cfg. English and Italian frames.
 * SPDX-License-Identifier: MIT */
#include "control.h"
#include "acc_test.h"
#include "pccard_fixture.h"
#include "../../../apps/desktop/pccard_prefs.h"
int ciuki_intl_set_language(const char *code);
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH * CP_HEIGHT], portrait[256 * 256];
/* The user's desktop.cfg, as the host keeps it. */
static char cfg_text[CFG_TEXT_MAX] = "version=1\nwallpaper=none\npower_meter=1\n";
static unsigned saves, applies, last_apply;
static int settings_load(void *c, char *s, size_t cap, size_t *n)
{ (void)c; *n = strlen(cfg_text); assert(*n < cap); memcpy(s, cfg_text, *n + 1); return 0; }
static int settings_save(void *c, const char *s, size_t n)
{ (void)c; assert(n < sizeof(cfg_text)); memcpy(cfg_text, s, n); cfg_text[n] = 0; saves++; return 0; }
static int apply(void *c, unsigned request, int value, int flag) { (void)c; (void)value; (void)flag; applies++; last_apply = request; return 0; }
static int admin = 1;
static unsigned isa_resource_requests;
static int isa_resources(void *context,struct ciuki_isa_resources *r)
{ (void)context;(void)r;isa_resource_requests++;return 0; }
static int self_admin(void *c) { (void)c; return admin; }
/* SYSTEM SETTING 13: the kernel's own parser decides, as system_settings.c does. */
static char setting_text[64], config_text[64];
static unsigned settings_sent; static int config_present;
static int pccard_setting(void *c, const char *text, size_t n)
{
    (void)c;
    if (!admin) return -EPERM;
    struct system_pccard parsed;
    assert(n < sizeof(setting_text) && system_pccard_parse(text, n, &parsed));
    memcpy(setting_text, text, n); setting_text[n] = 0; settings_sent++;
    memcpy(config_text, setting_text, n + 1); config_present = 1;   /* pccard.cfg, read at the next start */
    return 0;
}
static int pccard_config(void *c, char *text, size_t cap)
{
    (void)c;
    if (!config_present) return -ENOENT;
    size_t n = strlen(config_text); assert(n <= cap); memcpy(text, config_text, n); return (int)n;
}
static struct du_widget *find(enum du_kind kind, const char *label)
{
    for (unsigned i = 0; i < ui.count; i++) if (ui.widgets[i].kind == kind && !ui.widgets[i].hidden && !strcmp(ui.widgets[i].text, label)) return &ui.widgets[i];
    return NULL;
}
static struct du_widget *kind(enum du_kind k)
{ for (unsigned i = 0; i < ui.count; i++) if (ui.widgets[i].kind == k) return &ui.widgets[i]; return NULL; }
static void click(enum du_kind k, const char *label)
{ struct du_widget *w = find(k, label); assert(w && !w->disabled); at_click_widget(&ui, w->id); }
static void tab(unsigned index)
{ struct du_widget *w = kind(DU_TABS); assert(w && w->count == 2); du_post(&ui, DU_EV_SELECT, w->id, (int)index); }
static void render(const char *folder, const char *name)
{ du_render(&ui); du_tick(&ui, ui.now + 1000000000ull); du_render(&ui); at_save(folder, name, &ui); }
static void edit(int id, const char *value)
{ struct du_widget *w = du_get(&ui, id); assert(w && w->kind == DU_EDIT && !w->disabled); du_set_text(w, value); }
static struct desk_pccard_prefs saved_prefs(void)
{
    static struct ciuki_settings parsed;
    cfg_defaults(&parsed); cfg_parse(&parsed, cfg_text, strlen(cfg_text));
    return desk_pccard_prefs(parsed.extra);
}
/* Widget ids of apps/control/pccard.inc (PC_LIST = 9300, appended). */
enum { PC_STATUS = 9303, PC_TRAY = 9305, PC_WARNING, PC_SOUNDS, PC_GROUP, PC_AUTO, PC_START, PC_END, PC_LENGTH,
       PC_START_LABEL, PC_END_LABEL, PC_LENGTH_LABEL, PC_APPLY, PC_NOTE, PC_HINT };
/* No widget of the page leaves the tab body or covers another one. */
static void layout(const char *what)
{
    struct du_widget *t = kind(DU_TABS); assert(t);
    for (unsigned i = 0; i < ui.count; i++) {
        struct du_widget *w = &ui.widgets[i];
        if (w->id < 9300 || w->id > 9399 || w->hidden) continue;
        if (!(w->box.x >= t->box.x + 4 && w->box.x + w->box.w <= t->box.x + t->box.w - 4 && w->box.y >= t->box.y + DU_TAB_H &&
              w->box.y + w->box.h <= t->box.y + t->box.h - 2)) { fprintf(stderr, "%s: widget %d outside the tab\n", what, w->id); assert(0); }
        if (w->kind == DU_CHECKBOX || w->kind == DU_BUTTON)
            if (du_label_width(w->text) + (w->kind == DU_CHECKBOX ? 20 : 8) > w->box.w) { fprintf(stderr, "%s: label of %d does not fit\n", what, w->id); assert(0); }
        if (w->kind == DU_LABEL && w->text[0]) {
            int lines = du_text_wrap(NULL, w->box, w->text, 0);
            if (lines * (DU_GLYPH_H + 2) > w->box.h + 2) { fprintf(stderr, "%s: text of %d needs %d lines (\"%s\")\n", what, w->id, lines, w->text); assert(0); }
        }
        for (unsigned k = i + 1; k < ui.count; k++) {
            struct du_widget *o = &ui.widgets[k];
            if (o->id < 9300 || o->id > 9399 || o->hidden || w->kind == DU_GROUP || o->kind == DU_GROUP) continue;
            int apart = w->box.x + w->box.w <= o->box.x || o->box.x + o->box.w <= w->box.x || w->box.y + w->box.h <= o->box.y || o->box.y + o->box.h <= w->box.y;
            if (!apart) { fprintf(stderr, "%s: widgets %d and %d overlap\n", what, w->id, o->id); assert(0); }
        }
    }
}
static void open_page(void) { cp_open(&app, CP_HOME); cp_open(&app, CP_PCCARD); }
static void socket_status(const char *renders, const char *suffix)
{
    char name[64];
    open_page();
    struct du_widget *tabs = kind(DU_TABS); assert(tabs && tabs->count == 2 && tabs->active == 0);
    struct du_widget *list = kind(DU_LISTVIEW); assert(list && list->count == 2);
    assert(!strcmp(list->items[0].text[1], "3Com Megahertz 3CXEM556") && !strcmp(list->items[1].text[1], "CardBus 10ec:8139"));
    layout("socket status");
    snprintf(name, sizeof(name), "control-pccard-status%s", suffix); render(renders, name);
}
static void global_settings(const char *renders, const char *suffix, const char *state)
{
    char name[64];
    tab(1); assert(kind(DU_TABS)->active == 1 && !kind(DU_LISTVIEW));
    layout(state);
    snprintf(name, sizeof(name), "control-pccard-global%s%s", state, suffix); render(renders, name);
}
int main(int argc, char **argv)
{
    assert(argc == 4); FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256); fclose(f);
    const char *renders = argv[2];
    app.host = (struct cp_host){.pccard = pccard_fixture, .load = settings_load, .save = settings_save, .apply = apply, .self_admin = self_admin,
        .pccard_setting = pccard_setting, .pccard_config = pccard_config, .portrait = portrait, .screen_w = 1024, .screen_h = 768,
        .mem_total_k = 512 * 1024, .mem_free_k = 480 * 1024, .version = "0.9.0 pre-alpha", .build = "host-preview", .machine = "i686",
        .processes = 6, .fonts_path = argv[3]};
    du_init(&ui, pixels, CP_WIDTH, CP_HEIGHT); ui.focused_window = 1;
    assert(!cp_attach(&app, &ui, CP_HOME));
    pccard_card0_configured = 1;   /* 3c589_cs and serial_cs loaded: "Working" */

    /* ---- the tabs and Windows 98's defaults ---- */
    socket_status(renders, "");
    assert(!strcmp(kind(DU_TABS)->items[0].text[0], "Socket Status") && !strcmp(kind(DU_TABS)->items[1].text[0], "Global Settings"));
    assert(!strcmp(kind(DU_LISTVIEW)->items[0].text[2], "Working"));
    assert(find(DU_CHECKBOX, "Show &control on taskbar")->value == 1);
    assert(find(DU_CHECKBOX, "&Display warning if card is removed before it is stopped")->value == 1);

    /* ---- the per-user options: desktop.cfg and back ---- */
    click(DU_CHECKBOX, "Show &control on taskbar");
    assert(saves == 1 && applies == 1 && last_apply == DESK_SETTINGS_RELOAD);
    assert(strstr(cfg_text, "pccard_tray=0\n") && strstr(cfg_text, "power_meter=1\n"));   /* the other lines stay */
    assert(!saved_prefs().tray && saved_prefs().warning && saved_prefs().sounds);
    click(DU_CHECKBOX, "&Display warning if card is removed before it is stopped");
    assert(saves == 2 && applies == 2 && strstr(cfg_text, "pccard_warning=0\n") && strstr(cfg_text, "pccard_tray=0\n"));
    open_page();   /* a new visit reads the file */
    assert(!find(DU_CHECKBOX, "Show &control on taskbar")->value && !find(DU_CHECKBOX, "&Display warning if card is removed before it is stopped")->value);
    tab(1);
    assert(find(DU_CHECKBOX, "&Disable PC card sound effects")->value == 0);
    click(DU_CHECKBOX, "&Disable PC card sound effects");
    assert(saves == 3 && applies == 3 && strstr(cfg_text, "pccard_sounds=0\n") && !saved_prefs().sounds);
    assert(find(DU_CHECKBOX, "&Disable PC card sound effects")->value == 1);
    click(DU_CHECKBOX, "&Disable PC card sound effects");
    assert(saves == 4 && strstr(cfg_text, "pccard_sounds=1\n") && saved_prefs().sounds);
    tab(0);
    click(DU_CHECKBOX, "Show &control on taskbar"); click(DU_CHECKBOX, "&Display warning if card is removed before it is stopped");
    assert(saves == 6 && saved_prefs().tray && saved_prefs().warning && saved_prefs().sounds);
    assert(!strstr(cfg_text, "pccard_tray=0") && strstr(cfg_text, "wallpaper=none\n"));

    /* ---- Global Settings, an administrator, Automatic selection ---- */
    global_settings(renders, "", "");
    assert(du_get(&ui, PC_AUTO)->value == 1 && !du_get(&ui, PC_AUTO)->disabled);
    /* the window Card Services took for the CIS, shown but not editable */
    assert(!strcmp(du_get(&ui, PC_START)->text, "000D0000") && !strcmp(du_get(&ui, PC_END)->text, "000D0FFF") && !strcmp(du_get(&ui, PC_LENGTH)->text, "00001000"));
    assert(du_get(&ui, PC_START)->disabled && du_get(&ui, PC_END)->disabled && du_get(&ui, PC_LENGTH)->disabled);
    assert(!du_get(&ui, PC_APPLY)->disabled && !du_get(&ui, PC_NOTE)->text[0]);
    /* Automatic selection off: the fields open */
    at_click_widget(&ui, PC_AUTO);
    assert(du_get(&ui, PC_AUTO)->value == 0 && !du_get(&ui, PC_START)->disabled && !du_get(&ui, PC_END)->disabled && !du_get(&ui, PC_LENGTH)->disabled);
    assert(!settings_sent);   /* nothing is saved before Apply */
    /* a Start off the 4 KB boundary, an End below Start, a window under 000C0000: refused, nothing sent */
    edit(PC_START, "000D4100"); edit(PC_END, "000D7FFF"); at_click_widget(&ui, PC_APPLY);
    assert(!settings_sent && strstr(du_get(&ui, PC_NOTE)->text, "4 KB boundaries"));
    assert(!strcmp(du_get(&ui, PC_START)->text, "000D4100"));   /* the typed text stays for correction */
    edit(PC_START, "000D8000"); at_click_widget(&ui, PC_APPLY); assert(!settings_sent);
    edit(PC_START, "000A0000"); edit(PC_END, "000A0FFF"); at_click_widget(&ui, PC_APPLY); assert(!settings_sent);
    edit(PC_START, "zz"); at_click_widget(&ui, PC_APPLY); assert(!settings_sent);
    layout("refused");
    /* RK wrkc24_4: "Change the Start address ... Restart Windows 98." */
    edit(PC_START, "000D4000"); edit(PC_END, "000d7fff"); at_click_widget(&ui, PC_APPLY);
    assert(settings_sent == 1 && !strcmp(setting_text, "memory=0x000d4000-0x000d7fff\n"));
    assert(!strcmp(du_get(&ui, PC_NOTE)->text, "Settings saved. Restart the computer for the changes to take effect."));
    assert(!strcmp(du_get(&ui, PC_START)->text, "000D4000") && !strcmp(du_get(&ui, PC_END)->text, "000D7FFF") && !strcmp(du_get(&ui, PC_LENGTH)->text, "00004000"));
    layout("manual");
    { char name[64]; snprintf(name, sizeof(name), "control-pccard-global-manual"); render(renders, name); }
    /* an edited Length moves End; "0x" is accepted */
    edit(PC_LENGTH, "0x2000"); at_click_widget(&ui, PC_APPLY);
    assert(settings_sent == 2 && !strcmp(setting_text, "memory=0x000d4000-0x000d5fff\n") && !strcmp(du_get(&ui, PC_END)->text, "000D5FFF"));
    /* Start above 1 MB, as the Resource Kit suggests ("a Start value higher than 100000") */
    edit(PC_START, "A0000000"); edit(PC_END, "A0FFFFFF"); at_click_widget(&ui, PC_APPLY);
    assert(settings_sent == 3 && !strcmp(setting_text, "memory=0xa0000000-0xa0ffffff\n") && !strcmp(du_get(&ui, PC_LENGTH)->text, "01000000"));
    /* a later visit before the restart shows the saved choice, not the window in effect */
    open_page(); tab(1);
    assert(du_get(&ui, PC_AUTO)->value == 0 && !strcmp(du_get(&ui, PC_START)->text, "A0000000") && !strcmp(du_get(&ui, PC_END)->text, "A0FFFFFF"));
    assert(!strcmp(du_get(&ui, PC_NOTE)->text, "The saved setting takes effect when the computer restarts."));
    /* a card inserted while the tab is open does not rebuild the page over the user's edits */
    edit(PC_START, "000D0000"); pccard_events++;
    cp_tick(&app);
    assert(!strcmp(du_get(&ui, PC_START)->text, "000D0000") && kind(DU_TABS)->active == 1);
    /* back to Automatic selection */
    at_click_widget(&ui, PC_AUTO); assert(du_get(&ui, PC_START)->disabled);
    at_click_widget(&ui, PC_APPLY);
    assert(settings_sent == 4 && !strcmp(setting_text, "memory=auto\n"));
    /* after the restart the kernel reports the manual window it applied */
    strcpy(config_text, "memory=0x000d4000-0x000d7fff\n"); pccard_info_flags = CIUKI_PCCARD_INFO_MEMORY_MANUAL;
    pccard_memory_start = 0x000d4000u; pccard_memory_end = 0x000d7fffu;
    open_page(); tab(1);
    assert(du_get(&ui, PC_AUTO)->value == 0 && !strcmp(du_get(&ui, PC_START)->text, "000D4000") && !du_get(&ui, PC_NOTE)->text[0]);

    /* ---- a Standard user: everything shown, nothing changeable, his own option still his ---- */
    admin = 0; unsigned sent = settings_sent;
    open_page(); global_settings(renders, "", "-locked");
    assert(du_get(&ui, PC_AUTO)->disabled && du_get(&ui, PC_START)->disabled && du_get(&ui, PC_END)->disabled && du_get(&ui, PC_LENGTH)->disabled && du_get(&ui, PC_APPLY)->disabled);
    assert(!strcmp(du_get(&ui, PC_START)->text, "000D4000") && !strcmp(du_get(&ui, PC_HINT)->text, "You must be an administrator to change these settings."));
    du_post(&ui, DU_EV_ACTIVATE, PC_APPLY, 0); du_post(&ui, DU_EV_CHANGE, PC_AUTO, 1);   /* even a forged event */
    assert(settings_sent == sent && du_get(&ui, PC_AUTO)->value == 0);
    unsigned before = saves;
    click(DU_CHECKBOX, "&Disable PC card sound effects"); assert(saves == before + 1 && !saved_prefs().sounds);
    click(DU_CHECKBOX, "&Disable PC card sound effects"); assert(saved_prefs().sounds);
    admin = 1;

    /* ---- no saved file, a kernel that chose nothing yet: empty fields ---- */
    config_present = 0; pccard_info_flags = 0; pccard_memory_start = pccard_memory_end = 0;
    open_page(); tab(1);
    assert(du_get(&ui, PC_AUTO)->value == 1 && !du_get(&ui, PC_START)->text[0] && !du_get(&ui, PC_LENGTH)->text[0]);
    pccard_memory_start = 0x000d0000u; pccard_memory_end = 0x000d0fffu;

    /* ---- Italian: the same pages, every label inside its box ---- */
    if (getenv("CIUKI_LOCALE_DIR")) {
        assert(!ciuki_intl_set_language("it"));
        socket_status(renders, "-it");
        assert(find(DU_BUTTON, "Disattiva"));
        assert(!strcmp(kind(DU_TABS)->items[0].text[0], "Stato socket") && !strcmp(kind(DU_TABS)->items[1].text[0], "Impostazioni globali"));
        global_settings(renders, "-it", "");
        at_click_widget(&ui, PC_AUTO); edit(PC_START, "000D4100"); at_click_widget(&ui, PC_APPLY); layout("refused-it");
        edit(PC_START, "000D4000"); edit(PC_END, "000D7FFF"); at_click_widget(&ui, PC_APPLY); layout("manual-it");
        assert(!strcmp(setting_text, "memory=0x000d4000-0x000d7fff\n"));
        render(renders, "control-pccard-global-manual-it");
        admin = 0; open_page(); global_settings(renders, "-it", "-locked"); admin = 1;
        assert(!ciuki_intl_set_language("en"));
        puts("PASS pccard control italian");
    }
    cp_open(&app,CP_DEVICES);app.devices_ok=1;app.devices.count=1;app.properties_device=0;app.host.isa_resources=isa_resources;
    app.devices.devices[0]=(struct ciuki_device_record){.id=CIUKI_ISA_DEVICE_BASE+16,.class_id=CIUKI_DEVICE_NETWORK,
        .state=CIUKI_DEVICE_READY,.bus_type=CIUKI_BUS_PCMCIA,.bus=NDP_DEVICE_NONPCI,.slot=CIUKI_ISA_ORIGIN_PCCARD,
        .function=0x201,.generation=51,.resource_count=1,.resources={{.type=CIUKI_RESOURCE_IO,.start=0x300,.end=0x320}}};
    strcpy(app.devices.devices[0].name,"Model PC Card NIC");strcpy(app.devices.devices[0].driver,"modelpc");
    du_post(&ui,DU_EV_DIALOG,200,0);
    assert(strstr(ui.dialog.text,"Channel/unit: 2/1") && !isa_resource_requests);
    du_post(&ui,DU_EV_DIALOG,200,1);
    assert(strstr(ui.dialog.text,"Resources") && !isa_resource_requests);
    puts("PASS installed NDIS PC Card properties: physical socket/function, read-only resources, no ISA edit request");
    puts("PASS pccard control: two tabs, per-user options through desktop.cfg, memory window (automatic, manual, length, refused values, pending restart), Standard user read-only");
    return 0;
}
