/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: SETTINGS and the client half of the same-user console
 * bridge (apps/terminal/settings.c) on fake providers: the user's desktop.cfg
 * read and written with the desktop's own cfg_parse/cfg_format, live
 * application through the bridge when the console user is this user
 * (RELOAD, SOUND_RELOAD, DISPLAY, VOLUME, LAUNCH, POWER), the profile write
 * and the "next logon" message when nobody or another user is logged on, the
 * refusals of START and of the console power actions, parsing errors, /?,
 * the power scheme store used by POWERCFG and the audit lines.
 * fx-sshfix: L5 the console locked (or at the logon screen): every console
 * action refused with the reason, settings saved for the next logon, a
 * desktop refusal (EACCES) explained; L6 START of a path, a shortcut, a file
 * in the current folder or a URL goes to the shell open ("shell-open"),
 * parameters with a file are refused, a program name keeps its file. */
#include "../../../apps/terminal/settings.h"
#include "../../../apps/desktop/console_bridge.h"
#include "../../../apps/desktop/power_policy.h"
#include "../../../apps/desktop/sounds.h"
#include "../../../apps/desktop/settings.h"
#include "fake_vfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HAS(text, needle) do { if (!strstr(text, needle)) { fprintf(stderr, "missing [%s] in:\n%s\n", needle, text); assert(0); } } while (0)
#define LACKS(text, needle) do { if (strstr(text, needle)) { fprintf(stderr, "unexpected [%s] in:\n%s\n", needle, text); assert(0); } } while (0)

static char out[1 << 16], audit_log[8192];
static char cfg_text[CFG_TEXT_MAX + 1]; static size_t cfg_length; static int cfg_exists, writes;
static struct term_console_state who;
static struct desk_bridge_request sent[16]; static unsigned sent_count;
static int bridge_result, transport_error;
static struct sound_scheme stored_sounds; static int sounds_saved;
static uint32_t live_volume = 40, live_mute;

static void output(void *ctx, const char *s, size_t n) { (void)ctx; strncat(out, s, n < sizeof(out) - strlen(out) - 1 ? n : sizeof(out) - strlen(out) - 1); }
static void audit(void *ctx, const char *text) { (void)ctx; strncat(audit_log, text, sizeof(audit_log) - strlen(audit_log) - 2); strcat(audit_log, "\n"); }
static int console(void *ctx, struct term_console_state *c) { (void)ctx; *c = who; return 0; }
static int bridge(void *ctx, uint32_t session, const struct desk_bridge_request *q, struct desk_bridge_reply *r)
{
    (void)ctx;
    assert(session == who.console_session_id && session);
    assert(!desk_bridge_validate(q));
    if (sent_count < 16) sent[sent_count] = *q;
    sent_count++;
    if (transport_error) return transport_error;
    memset(r, 0, sizeof(*r));
    r->magic = DESK_BRIDGE_MAGIC; r->version = DESK_BRIDGE_VERSION; r->op = q->op; r->serial = q->serial; r->result = bridge_result;
    if (q->op == DESK_BRIDGE_QUERY) { r->values[3] = live_volume; r->values[4] = live_mute; }
    if (q->op == DESK_BRIDGE_LAUNCH && !bridge_result) r->result = 321;
    if (q->op == DESK_BRIDGE_FONTS && q->values[0] == DESK_BRIDGE_FONTS_LIST) {
        if (!q->values[1]) { strcpy(r->text, "Arial\tarial.ttf\n"); r->values[0] = 1; }
        else { strcpy(r->text, "Courier New Bold\tcourbd.ttf\n"); r->values[0] = 0; }
        r->values[1] = 2;
    }
    return 0;
}
static const char *profile_settings(void *ctx) { (void)ctx; return "/Windows/Profiles/u000003e8/Settings/desktop.cfg"; }
static int read_file(void *ctx, const char *path, char *buffer, size_t cap, size_t *length)
{
    (void)ctx; assert(!strcmp(path, profile_settings(NULL)));
    if (!cfg_exists) return -ENOENT;
    assert(cfg_length <= cap); memcpy(buffer, cfg_text, cfg_length); *length = cfg_length; return 0;
}
static int write_file(void *ctx, const char *path, const char *text, size_t length)
{
    (void)ctx; assert(!strcmp(path, profile_settings(NULL)));
    assert(length <= CFG_TEXT_MAX); memcpy(cfg_text, text, length); cfg_text[length] = 0; cfg_length = length; cfg_exists = 1; writes++; return 0;
}
static int sounds(void *ctx, int operation, const char *name, struct sound_scheme *s)
{
    (void)ctx;
    if (operation == TERM_SOUNDS_LOAD) { *s = stored_sounds; return 0; }
    if (operation == TERM_SOUNDS_SAVE) { stored_sounds = *s; sounds_saved++; return 0; }
    if (!strcmp(name, "Jungle")) { s->enabled = 1; s->volume = 77; return 0; }
    return -ENOENT;
}
static int display(void *ctx, struct ciuki_display_info *d)
{
    (void)ctx;
    d->width = 1024; d->height = 768; d->bpp = 32; d->mode_count = 3;
    d->modes[0] = (struct ciuki_display_mode){.id = 0x111, .width = 640, .height = 480, .bpp = 16};
    d->modes[1] = (struct ciuki_display_mode){.id = 0x114, .width = 800, .height = 600, .bpp = 16};
    d->modes[2] = (struct ciuki_display_mode){.id = 0x115, .width = 800, .height = 600, .bpp = 32};
    return 0;
}
static const struct term_settings_host settings_host = {NULL, console, bridge, profile_settings, read_file, write_file, sounds};
static struct terminal *t;
static int launch(void *ctx, const char *name, const char *path) { (void)ctx; int r = term_console_launch(t, name, path); return r < 0 ? r : 0; }
static int volume(void *ctx, uint32_t l, uint32_t r, uint32_t m) { (void)ctx; return term_console_volume(t, l, r, m); }

static int run(const char *line) { out[0] = 0; return term_command(t, line); }
static void reset(void) { sent_count = 0; bridge_result = 0; transport_error = 0; writes = 0; audit_log[0] = 0; }
static void same_user(void) { who = (struct term_console_state){.self_uid = 1000, .console_session_id = 7, .console_uid = 1000}; strcpy(who.user, "Mario"); }
static void nobody(void) { who = (struct term_console_state){.self_uid = 1000, .console_session_id = 0, .console_uid = 0xffffffffu}; strcpy(who.user, "Mario"); }
static void other_user(void) { who = (struct term_console_state){.self_uid = 1000, .console_session_id = 7, .console_uid = 1001}; strcpy(who.user, "Mario"); }
static void locked_console(void) { same_user(); who.console_state = CIUKI_SECURITY_CONSOLE_TRUSTED; }

static void test_list_and_help(void)
{
    assert(run("SETTINGS") == 0); HAS(out, "display"); HAS(out, "regional"); HAS(out, "accessibility"); HAS(out, "power");
    assert(run("SETTINGS /?") == 0); HAS(out, "SETTINGS applet SET key=value");
    assert(run("SETTINGS nosuch") == -ENOENT); HAS(out, "no settings applet named nosuch");
    assert(run("SETTINGS mouse SET speed") == -EINVAL); HAS(out, "the form is key=value");
    assert(run("SETTINGS mouse SET bogus=1") == -ENOENT); HAS(out, "mouse has no setting named bogus");
    assert(run("SETTINGS mouse FROB") == -EINVAL);
    assert(run("SETTINGS datetime") == 0); HAS(out, "TZUTIL");
}
static void test_same_user_live(void)
{
    same_user(); reset();
    assert(run("SETTINGS mouse SET double_click_ms=650") == 0);
    HAS(out, "The setting is applied.");
    assert(writes == 1 && sent_count == 1 && sent[0].op == DESK_BRIDGE_RELOAD);
    HAS(cfg_text, "double_click_ms=650\n");
    assert(run("SETTINGS mouse GET double_click_ms") == 0); HAS(out, "double_click_ms=650");
    HAS(audit_log, "settings mouse double_click_ms=650"); HAS(audit_log, "settings reload live result=0");
    /* cfg_parse's own validation refuses an out-of-range value; nothing is written. */
    reset(); assert(run("SETTINGS mouse SET double_click_ms=99999") == -EINVAL); assert(!writes && !sent_count);
    /* Regional: the locale preset brings its formats (reg_defaults), a field changes alone. */
    reset(); assert(run("SETTINGS regional SET locale=it_IT") == 0);
    HAS(cfg_text, "regional_locale=it_IT\n"); HAS(cfg_text, "regional_date=dd/MM/yyyy\n");
    assert(run("SETTINGS regional SET date=yyyy-MM-dd") == 0); HAS(cfg_text, "regional_date=yyyy-MM-dd\n");
    assert(run("SETTINGS regional GET decimal") == 0); HAS(out, "decimal=,");
    /* Display: DPI through the appearance record, a scheme by name, the mode through DISPLAY. */
    reset(); assert(run("SETTINGS display SET dpi=120") == 0); assert(run("SETTINGS display GET dpi") == 0); HAS(out, "dpi=120");
    reset(); assert(run("SETTINGS display SET mode=800x600") == 0);
    HAS(out, "The display changes to 800x600x32.");
    assert(sent_count == 1 && sent[0].op == DESK_BRIDGE_DISPLAY && sent[0].values[0] == 0x115);
    reset(); assert(run("SETTINGS display SET mode=1600x1200") == -ENOENT); HAS(out, "does not offer the mode 1600x1200");
    reset(); assert(run("SETTINGS display SET wallpaper_mode=tile") == 0); HAS(cfg_text, "wallpaper_mode=tile\n");
    /* Accessibility: any access_* line desktop.cfg writes. */
    reset(); assert(run("SETTINGS accessibility") == 0); HAS(out, "access_");
    /* The desktop could not apply it: saved, and said so. */
    reset(); transport_error = -ETIMEDOUT; assert(run("SETTINGS keyboard SET repeat_delay=2") == 0);
    HAS(out, "could not apply it now"); HAS(cfg_text, "repeat_delay=2\n");
}
static void test_other_and_nobody(void)
{
    nobody(); reset();
    assert(run("SETTINGS mouse SET mouse_swap=1") == 0);
    HAS(out, "The setting is saved and applies the next time Mario logs on.");
    assert(!sent_count && writes == 1); HAS(cfg_text, "mouse_swap=1\n");
    other_user(); reset();
    assert(run("SETTINGS display SET mode=640x480x16") == 0);
    HAS(out, "applies the next time Mario logs on"); assert(!sent_count); HAS(cfg_text, "display_mode=273\n");
    /* START, the volume and the console power actions need the same user. */
    reset(); assert(run("START notepad") == -EACCES); HAS(out, "Another user is logged on at the console"); assert(!sent_count);
    HAS(audit_log, "refused console launch notepad: another user");
    nobody(); reset(); assert(run("START notepad") == -ENOENT); HAS(out, "Nobody is logged on at the console");
    reset(); out[0] = 0; assert(term_console_power(t, TERM_CONSOLE_STANDBY) == -ENOENT); assert(!out[0]);   /* SHUTDOWN uses the kernel path */
    reset(); out[0] = 0; assert(term_console_power(t, TERM_CONSOLE_LOGOFF) == -ENOENT); HAS(out, "Nobody is logged on");
    other_user(); reset(); out[0] = 0; assert(term_console_power(t, TERM_CONSOLE_HIBERNATE) == -EACCES); HAS(out, "Another user");
    reset(); assert(run("SETTINGS sounds SET master_volume=10") == -EACCES);
}
static void test_console_actions(void)
{
    same_user(); reset();
    assert(run("START ciukgame /Documents/save.dat") == 0); HAS(out, "Launch requested.");
    assert(sent_count == 1 && sent[0].op == DESK_BRIDGE_LAUNCH && !strcmp(sent[0].program, "ciukgame") && !strcmp(sent[0].argument, "/Documents/save.dat"));
    HAS(audit_log, "console launch ciukgame /Documents/save.dat result=321");
    reset(); bridge_result = -ENOENT; assert(run("START nosuch") == -ENOENT);
    reset(); out[0] = 0; assert(term_console_power(t, TERM_CONSOLE_STANDBY) == 0);
    assert(sent[0].op == DESK_BRIDGE_POWER && sent[0].values[0] == DESK_BRIDGE_POWER_STANDBY); HAS(out, "stand by");
    assert(!sent[0].values[1]);
    reset(); assert(term_console_power(t, TERM_CONSOLE_LOGOFF) == 0 && sent[0].values[0] == DESK_BRIDGE_POWER_LOGOFF);
    /* fx-sshfix round 3: SHUTDOWN /F through the bridge: DESK_BRIDGE_POWER_FORCE; never with LOGOFF. */
    reset(); assert(term_console_power(t, TERM_CONSOLE_HIBERNATE | TERM_CONSOLE_FORCE) == 0);
    assert(sent[0].values[0] == DESK_BRIDGE_POWER_HIBERNATE && sent[0].values[1] == DESK_BRIDGE_POWER_FORCE); HAS(audit_log, "console power 2 forced result=0");
    reset(); assert(term_console_power(t, TERM_CONSOLE_LOGOFF | TERM_CONSOLE_FORCE) == -EINVAL && !sent_count);
    reset(); assert(run("SETTINGS sounds SET master_volume=25") == 0);
    assert(sent_count == 2 && sent[0].op == DESK_BRIDGE_QUERY && sent[1].op == DESK_BRIDGE_VOLUME && sent[1].values[0] == 25 && sent[1].values[1] == 25 && sent[1].values[2] == live_mute);
    reset(); assert(run("SETTINGS sounds SET mute=1") == 0 && sent[1].values[2] == 1 && sent[1].values[0] == live_volume);
    reset(); assert(run("SETTINGS fonts") == 0); HAS(out, "Arial"); HAS(out, "Courier New Bold"); HAS(out, "2 fonts.");
    reset(); assert(run("SETTINGS fonts REMOVE Arial") == 0); assert(sent[0].values[0] == DESK_BRIDGE_FONTS_REMOVE && !strcmp(sent[0].argument, "Arial"));
    nobody(); reset(); assert(run("SETTINGS fonts") == -ENOENT); HAS(out, "Fonts folder service");
}
/* fx-sshfix L5: this user's console is locked or at the logon screen. */
static void test_locked_console(void)
{
    locked_console(); reset();
    assert(run("START ciukgame") == -EACCES); HAS(out, "The console is locked or shows the logon screen"); assert(!sent_count);
    HAS(audit_log, "refused console launch ciukgame: console locked");
    reset(); assert(run("START C:\\GAMES\\DOOM\\DOOM.EXE") == -EACCES); assert(!sent_count);
    HAS(audit_log, "refused console launch shell-open /GAMES/DOOM/DOOM.EXE: console locked");
    reset(); out[0] = 0; assert(term_console_power(t, TERM_CONSOLE_STANDBY) == -EACCES); HAS(out, "locked"); assert(!sent_count);
    reset(); out[0] = 0; assert(term_console_power(t, TERM_CONSOLE_LOGOFF) == -EACCES); assert(!sent_count);
    reset(); assert(run("SETTINGS sounds SET master_volume=10") == -EACCES); assert(!sent_count);
    reset(); assert(run("SETTINGS fonts") == -EACCES); assert(!sent_count);
    reset(); assert(run("SETTINGS joystick") == -EACCES); assert(!sent_count);
    /* A per-user setting is saved; it applies at the next logon. */
    reset(); assert(run("SETTINGS mouse SET wheel_lines=4") == 0); assert(!sent_count && writes == 1);
    HAS(out, "The setting is saved; the console is locked, so it applies the next time Mario logs on.");
    HAS(audit_log, "settings reload saved: console locked");
    /* Locked after this session looked: the desktop (or the kernel) refuses. */
    same_user(); reset(); bridge_result = -EACCES;
    assert(run("START ciukgame") == -EACCES); HAS(out, "The console desktop refused the request: the console is locked");
    reset(); transport_error = -EACCES; assert(run("SETTINGS keyboard SET repeat_delay=1") == 0);
    HAS(out, "the console is locked or shows the logon screen"); HAS(out, "could not apply it now");
}
/* fx-sshfix L6: START opens what a double-click opens. */
static void test_start_shell_open(void)
{
    same_user(); reset();
    assert(run("START C:\\GAMES\\DOOM\\DOOM.EXE") == 0); HAS(out, "Launch requested.");
    assert(sent_count == 1 && !strcmp(sent[0].program, "shell-open") && !strcmp(sent[0].argument, "/GAMES/DOOM/DOOM.EXE"));
    HAS(audit_log, "console launch shell-open /GAMES/DOOM/DOOM.EXE result=321");
    reset(); assert(run("START \"/Documents/Desktop/Doom II.lnk\"") == 0 && !strcmp(sent[0].argument, "/Documents/Desktop/Doom II.lnk"));
    reset(); assert(run("START letter.txt") == 0 && !strcmp(sent[0].program, "shell-open") && !strcmp(sent[0].argument, "/Documents/letter.txt"));
    reset(); assert(run("START ..\\Documents\\GAME.PIF") == 0 && !strcmp(sent[0].argument, "/Documents/GAME.PIF"));
    reset(); assert(run("START https://example.org/") == 0 && !strcmp(sent[0].program, "shell-open") && !strcmp(sent[0].argument, "https://example.org/"));
    /* A file named like a program in the current folder opens; otherwise the name is the program's. */
    reset(); assert(run("START readme") == 0 && !strcmp(sent[0].program, "shell-open") && !strcmp(sent[0].argument, "/Documents/readme"));
    reset(); assert(run("START ciukgame") == 0 && !strcmp(sent[0].program, "ciukgame") && !sent[0].argument[0]);
    reset(); assert(run("START /Programs/paint /Documents/letter.txt") == 0 && !strcmp(sent[0].program, "paint") && !strcmp(sent[0].argument, "/Documents/letter.txt"));
    /* Parameters with a file: refused, nothing sent. */
    reset(); assert(run("START C:\\GAMES\\DOOM.EXE -warp") == -EINVAL); HAS(out, "takes no parameters"); assert(!sent_count);
    /* The desktop's outcome (a shortcut whose target is gone) is the command's. */
    reset(); bridge_result = -ENOENT; assert(run("START /Documents/Desktop/Gone.lnk") == -ENOENT);
}
static void test_sounds_and_power(void)
{
    same_user(); reset();
    sound_defaults(&stored_sounds);
    assert(run("SETTINGS sounds SET ui_volume=55") == 0);
    assert(sounds_saved == 1 && stored_sounds.volume == 55 && sent[0].op == DESK_BRIDGE_SOUND_RELOAD);
    reset(); assert(run("SETTINGS sounds SET ui_volume=555") == -EINVAL);
    reset(); assert(run("SETTINGS sounds SET scheme=Jungle") == 0 && stored_sounds.volume == 77);
    reset(); assert(run("SETTINGS sounds GET ui_volume") == 0); HAS(out, "ui_volume=77");
    /* Power Management through pp_load/pp_store (the same store POWERCFG uses). */
    reset(); assert(run("SETTINGS power SET scheme=1") == 0); HAS(out, "The setting is applied.");
    HAS(cfg_text, "power_scheme=1\n");
    assert(run("SETTINGS power SET standby_ac=20min") == 0);
    struct pp_config *c = malloc(sizeof(*c)); assert(c);
    assert(!term_settings_power_load(t, c)); assert(c->active == 1 && c->schemes[1].timer[PP_AC][PP_STANDBY] == 1200);
    c->hibernate = 1;
    nobody(); reset(); out[0] = 0;
    assert(term_settings_power_store(t, c) == 1 && !out[0] && !sent_count); HAS(cfg_text, "power_hibernate=1\n");
    same_user(); reset(); assert(term_settings_power_store(t, c) == 0 && sent[0].op == DESK_BRIDGE_RELOAD);
    free(c);
    reset(); assert(run("SETTINGS power SET standby_ac=99h") == -ERANGE);
    char value[64];
    assert(!term_settings_get(t, "power", "standby_ac", value, sizeof(value)) && !strcmp(value, "1200"));
    assert(!term_settings_set(t, "mouse", "wheel_lines", "5")); assert(!term_settings_get(t, "mouse", "wheel_lines", value, sizeof(value)) && !strcmp(value, "5"));
}
int main(void)
{
    t = calloc(1, sizeof(*t)); assert(t);
    t->console = 1;
    t->host.fs = fake_vfs; t->host.output = output; t->host.audit = audit; t->host.display = display;
    t->host.launch = launch; t->host.volume = volume; t->host.settings = &settings_host;
    fake_reset(); assert(fake_create("/Documents", FM_DIR) >= 0);
    /* fx-sshfix L6: files START opens from the current folder. */
    assert(fake_create("/Documents/letter.txt", FM_FILE) >= 0 && fake_create("/Documents/readme", FM_FILE) >= 0);
    snprintf(t->cwd, sizeof(t->cwd), "%s", "/Documents");
    sound_defaults(&stored_sounds);
    test_list_and_help();
    test_same_user_live();
    test_other_and_nobody();
    test_console_actions();
    test_locked_console();
    test_start_shell_open();
    test_sounds_and_power();
    free(t);
    puts("terminal-settings: PASS");
    return 0;
}
