/* net7 (NW-10): Telnet session (RFC 854/855/1143 negotiation, TTYPE, NAWS,
 * ECHO, IAC data), keys, local echo, logging, preferences, the worker
 * connect and the Windows 98 Telnet window through the real toolkit.
 * SPDX-License-Identifier: MIT */
#include "telnet.h"
#include "acc_test.h"
#include <errno.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int peer;
static size_t drain(unsigned char *out, size_t cap)
{
    size_t n = 0; struct timespec d = {0, 2000000};
    for (int tries = 0; tries < 20; tries++) { ssize_t r = recv(peer, out + n, cap - n, MSG_DONTWAIT); if (r > 0) { n += (size_t)r; tries = 0; } else nanosleep(&d, NULL); if (n == cap) break; }
    return n;
}
static void say(const void *data, size_t n) { assert(send(peer, data, n, 0) == (ssize_t)n); }
static void pump(struct telnet_session *s) { struct timespec d = {0, 2000000}; for (int i = 0; i < 5; i++) { telnet_pump(s); nanosleep(&d, NULL); } }
static int connect_fd = -1;
static int fake_connect(void *ctx, const char *host, unsigned port, int *fd)
{ (void)ctx; if (strcmp(host, "bbs.test") || port != 23) return -EHOSTUNREACH; *fd = connect_fd; connect_fd = -1; return 0; }
static void model_tests(const char *scratch)
{
    static struct telnet_session s; telnet_init(&s);
    int sv[2]; assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv)); peer = sv[1];
    strcpy(s.term_type, "vt100"); s.port = 23; strcpy(s.host, "bbs.test");
    assert(!telnet_start(&s, sv[0]) && s.state == TELNET_ONLINE);
    unsigned char in[512]; pump(&s); size_t n = drain(in, sizeof(in));
    static const unsigned char offer[] = {255, 253, 3, 255, 251, 24, 255, 251, 31};
    assert(n == sizeof(offer) && !memcmp(in, offer, n));
    /* Answers to our offers produce no reply (RFC 1143); NAWS sends the window size; TTYPE SEND gets IS VT100. */
    static const unsigned char answers[] = {255, 251, 3, 255, 253, 24, 255, 253, 31, 255, 250, 24, 1, 255, 240, 255, 251, 1, 255, 251, 1, 255, 253, 99, 255, 251, 98};
    say(answers, sizeof(answers)); pump(&s); n = drain(in, sizeof(in));
    static const unsigned char replies[] = {255, 250, 31, 0, 80, 0, 24, 255, 240, 255, 250, 24, 0, 'V', 'T', '1', '0', '0', 255, 240, 255, 253, 1, 255, 252, 99, 255, 254, 98};
    if (n != sizeof(replies) || memcmp(in, replies, n)) { fprintf(stderr, "replies %zu:", n); for (size_t i = 0; i < n; i++) fprintf(stderr, " %u", in[i]); fputc('\n', stderr); abort(); }
    assert(s.him[1] == TELNET_YES && s.him[3] == TELNET_YES && s.us[24] == TELNET_YES && s.us[31] == TELNET_YES);
    /* Data: IAC IAC is one 0xff byte, CR NUL a carriage return, VT100 colours on the screen; WONT ECHO is acknowledged. */
    static const unsigned char data[] = "login\r\0\x1b[1;32mok\x1b[0m\xff\xff\r\n";
    say(data, sizeof(data) - 1); pump(&s);
    char row[SCREEN_COLS + 1]; screen_row_text(&s.screen, 0, row); assert(!strcmp(row, "ok\xff" "in") && s.screen.cells[0][0].color == 0xf2);   /* CR NUL returned to column 0 */
    static const unsigned char wont_echo[] = {255, 252, 1}; say(wont_echo, 3); pump(&s); n = drain(in, sizeof(in)); assert(n == 3 && in[0] == 255 && in[1] == 254 && in[2] == 1 && s.him[1] == TELNET_NO);
    /* Device status report answered through the connection. */
    say("\x1b[6n", 4); pump(&s); n = drain(in, sizeof(in)); assert(n == 6 && !memcmp(in, "\x1b[2;1R", 6));
    /* Keys: Enter is CR LF, IAC typed is doubled, arrows follow VT100 Arrows and DECCKM, Ctrl+C is ETX. */
    assert(telnet_key(&s, 0, 'a', 0) == 1 && telnet_key(&s, DU_KEY_ENTER, 0, 0)); pump(&s); n = drain(in, sizeof(in)); assert(n == 3 && !memcmp(in, "a\r\n", 3));
    assert(telnet_send_text(&s, "\xff", 1) == 1); pump(&s); n = drain(in, sizeof(in)); assert(n == 2 && in[0] == 255 && in[1] == 255);
    s.prefs.vt100_arrows = 1; telnet_key(&s, DU_KEY_UP, 0, 0); s.prefs.vt100_arrows = 0; telnet_key(&s, DU_KEY_UP, 0, 0);
    say("\x1b[?1h", 5); pump(&s); s.prefs.vt100_arrows = 1; telnet_key(&s, DU_KEY_LEFT, 0, 0);
    telnet_key(&s, 0x2e, 'c', DU_CTRL); telnet_key(&s, DU_KEY_F1, 0, 0);
    pump(&s); n = drain(in, sizeof(in)); assert(n == 13 && !memcmp(in, "\x1b[A\x1bOA\x1bOD\x03\x1bOP", 13));
    /* Local echo shows typed text only while the host does not echo. */
    say("\x1b[H\x1b[2J", 7); pump(&s); s.prefs.local_echo = 1; telnet_send_text(&s, "hi", 2); screen_row_text(&s.screen, 0, row); assert(!strcmp(row, "hi"));
    static const unsigned char will_echo[] = {255, 251, 1}; say(will_echo, 3); pump(&s); drain(in, sizeof(in));
    telnet_send_text(&s, "X", 1); screen_row_text(&s.screen, 0, row); assert(!strcmp(row, "hi")); pump(&s); drain(in, sizeof(in));
    /* Logging keeps the text and drops escape sequences. */
    char log[700]; snprintf(log, sizeof(log), "%s/session.log", scratch);
    assert(!telnet_log_start(&s, log) && telnet_log_start(&s, log) == -EBUSY);
    say("\x1b[31mred\x1b[0m text\r\n", 19); pump(&s); telnet_log_stop(&s);
    FILE *f = fopen(log, "r"); char logged[64] = ""; assert(f && fread(logged, 1, sizeof(logged) - 1, f) > 0); fclose(f); assert(!strcmp(logged, "red text\r\n"));
    /* Remote close. */
    close(peer); pump(&s); assert(s.state == TELNET_IDLE && strstr(s.message, "lost"));
    /* Worker connect: online after the pump, remembered in the recent list. */
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv)); peer = sv[1]; connect_fd = sv[0];
    s.connect = fake_connect; telnet_prefs_default(&s.prefs);
    assert(telnet_connect(&s, "bad host", 23, "vt100") == -EINVAL && telnet_connect(&s, "bbs.test", 23, "wyse") == -EINVAL);
    assert(!telnet_connect(&s, "bbs.test", 23, "ANSI") && s.state == TELNET_CONNECTING && telnet_connect(&s, "bbs.test", 23, "vt100") == -EBUSY);
    for (int i = 0; i < 200 && s.state != TELNET_ONLINE; i++) pump(&s);
    assert(s.state == TELNET_ONLINE && !strcmp(s.term_type, "ansi") && !strcmp(s.prefs.recent[0], "bbs.test 23 ansi"));
    telnet_disconnect(&s); close(peer);
    assert(!telnet_connect(&s, "elsewhere.test", 23, "vt52")); for (int i = 0; i < 200 && s.state == TELNET_CONNECTING; i++) pump(&s);
    assert(s.state == TELNET_IDLE && strstr(s.message, "elsewhere.test"));
    /* Preferences round trip; the recent list keeps four, newest first. */
    for (int i = 0; i < 6; i++) { char h[32]; snprintf(h, sizeof(h), "host%d.test", i); telnet_remember(&s.prefs, h, 23 + (unsigned)i, "vt100"); }
    telnet_remember(&s.prefs, "host3.test", 26, "vt100");
    assert(!strcmp(s.prefs.recent[0], "host3.test 26 vt100") && !strcmp(s.prefs.recent[1], "host5.test 28 vt100") && !strcmp(s.prefs.recent[3], "host2.test 25 vt100"));
    s.prefs.local_echo = 1; s.prefs.buffer = 200; s.prefs.emulation = SCREEN_VT52;
    /* fx-gap61 (NW-10): the face, size, style, text and background colours are saved too. */
    assert(s.prefs.font_points == 9 && s.prefs.background == 0xffffffu && !s.prefs.text_color && !s.prefs.font[0]);
    strcpy(s.prefs.font, "Liberation Mono"); s.prefs.font_points = 11; s.prefs.font_style = DU_FONT_BOLD; s.prefs.text_color = 0x00ff00u; s.prefs.background = 0x000040u;
    char path[700]; snprintf(path, sizeof(path), "%s/telnet.cfg", scratch);
    assert(!telnet_prefs_save(&s.prefs, path)); struct telnet_prefs back; assert(!telnet_prefs_load(&back, path) && !memcmp(&back, &s.prefs, sizeof(back)));
    f = fopen(path, "w"); fputs("garbage\n", f); fclose(f); assert(telnet_prefs_load(&back, path) == -EINVAL && back.buffer == 25);
    assert(telnet_port_number("daytime") == 13 && telnet_port_number("chargen") == 19 && telnet_port_number("2323") == 2323 && !telnet_port_number("70000") && !telnet_port_number("x"));
    /* A version-1 file without the font keys keeps the defaults for them. */
    f = fopen(path, "w"); fputs("CiukiOS Telnet 1\nlocal_echo=1\nbuffer=30\n", f); fclose(f);
    assert(!telnet_prefs_load(&back, path) && back.local_echo && back.buffer == 30 && back.font_points == 9 && back.background == 0xffffffu);
    puts("PASS telnet model");
}
/* fx-gap61 (NW-10): fixed-pitch faces only; the cell follows the face and size. */
static void font_tests(const char *fonts)
{
    struct telnet_font f; telnet_font_init(&f);
    assert(f.cell_w == 7 && f.cell_h == 16 && !f.active);
    assert(telnet_font_scan(&f, fonts) >= 1);
    for (unsigned i = 0; i < f.count; i++) assert(!strncmp(f.faces[i].family, "Liberation Mono", 15));   /* Sans and Serif are proportional */
    const char *names[8]; unsigned n = telnet_font_families(&f, names, 8);
    assert(n == 2 && !strcmp(names[0], "Inconsolata") && !strcmp(names[1], "Liberation Mono"));
    assert(telnet_font_supported(&f, "Liberation Mono", DU_FONT_BOLD) && !telnet_font_supported(&f, "Liberation Sans", 0) && !telnet_font_supported(&f, "Inconsolata", DU_FONT_BOLD));
    assert(!telnet_font_apply(&f, "Liberation Mono", 12, 0) && f.active && f.cell_w == 10 && f.cell_h >= 15);
    int small_w = 0; assert(!telnet_font_apply(&f, "Liberation Mono", 8, 0)); small_w = f.cell_w; assert(small_w < 10 && small_w >= 6);
    assert(telnet_font_apply(&f, "Liberation Sans", 10, 0) == -ENOENT && f.cell_w == small_w);       /* failure keeps the face */
    assert(telnet_font_apply(&f, "Liberation Mono", 40, 0) == -EINVAL && telnet_font_apply(&f, "Inconsolata", 12, 0) == -EINVAL);
    assert(!telnet_font_apply(&f, "", 9, 0) && !f.active && f.cell_w == 7 && f.cell_h == 16);
    telnet_font_close(&f);
    puts("PASS telnet fonts");
}
static uint32_t pixels[TELNET_W * TELNET_H];
static struct du_ui ui; static struct telnet_app app;
static void window_tests(const char *renders, const char *fonts)
{
    du_init(&ui, pixels, TELNET_W, TELNET_H); telnet_init(&app.s);
    telnet_font_init(&app.font); assert(telnet_font_scan(&app.font, fonts));
    telnet_attach(&app, &ui); du_render(&ui); at_save(renders, "telnet-idle", &ui);
    assert(strstr(du_get(&ui, TV_STATUS)->text, "Not connected") && (app.connect_items[1].flags & DU_ITEM_DISABLED));
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_CONNECT}, &app);
    assert(ui.dialog.kind && !strcmp(ui.dialog.items[7].text, "telnet") && ui.dialog.items[9].value == 0);
    du_set_text(&ui.dialog.items[5], "bbs.test"); du_render(&ui); at_save(renders, "telnet-connect", &ui);
    ui.dialog.kind = 0;
    int sv[2]; assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv)); peer = sv[1];
    strcpy(app.s.host, "bbs.test"); app.s.port = 23; assert(!telnet_start(&app.s, sv[0]));
    unsigned char in[256]; telnet_tick(&app); drain(in, sizeof(in));
    static const char banner[] = "\x1b[2J\x1b[H\x1b[1;44;37m CiukiBBS \x1b[0m\r\n\r\nWelcome to the \x1b[4mretro\x1b[0m board.\r\n\x1b[31mRed\x1b[32m Green\x1b[0m\r\n\x1b(0lqqk\x1b(B\r\nlogin: ";
    say(banner, sizeof(banner) - 1);
    for (int i = 0; i < 5; i++) { telnet_tick(&app); struct timespec d = {0, 2000000}; nanosleep(&d, NULL); }
    char row[SCREEN_COLS + 1]; screen_row_text(&app.s.screen, 0, row); assert(!strcmp(row, " CiukiBBS") && app.s.screen.cells[0][9].color == 0x47);
    assert(strstr(du_get(&ui, TV_STATUS)->text, "Connected to bbs.test") && !(app.connect_items[1].flags & DU_ITEM_DISABLED));
    app.s.prefs.blink = 0; ui.now = 0; du_render(&ui); at_save(renders, "telnet-connected", &ui);
    /* Typed keys go to the host. */
    at_tap(&ui, 0x13); at_tap(&ui, 0x18); at_tap(&ui, DU_KEY_ENTER); telnet_tick(&app); size_t n = drain(in, sizeof(in));
    assert(n == 4 && !memcmp(in, "ro\r\n", 4));
    /* Preferences: an invalid buffer size keeps the dialog open; a valid one is applied. */
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_PREFERENCES}, &app);
    assert(ui.dialog.kind && !strcmp(ui.dialog.items[9].text, "25") && ui.dialog.items[12].value);
    du_render(&ui); at_save(renders, "telnet-preferences", &ui);
    du_set_text(&ui.dialog.items[9], "1000");
    struct du_rect ok = du_dialog_button(&ui, 0); at_click(&ui, ok.x + ok.w / 2, ok.y + ok.h / 2); assert(ui.dialog.kind && ui.dialog.items[13].text[0]);
    du_set_text(&ui.dialog.items[9], "300"); ui.dialog.items[6].value = 1;
    at_click(&ui, ok.x + ok.w / 2, ok.y + ok.h / 2); assert(!ui.dialog.kind && app.s.prefs.buffer == 300 && app.s.prefs.block_cursor && app.s.screen.history_limit == 300);
    /* fx-gap61 (NW-10): Copy copies the mouse selection, as Windows 98 Telnet; without one it is disabled. */
    du_clipboard_set("before");
    assert(app.edit_items[0].flags & DU_ITEM_DISABLED);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_COPY}, &app);
    assert(!strcmp(du_clipboard_get(), "before"));
    struct du_rect g = telnet_grid_box(&app);
    /* Drag from row 0 column 1 to row 2 column 15: " CiukiBBS" (from C), the empty line and "Welcome to the ". */
    telnet_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = TV_CANVAS, .index = DU_POINTER_DOWN, .key = 1, .x = g.x + 1 * 7 + 1, .y = g.y + 2}, &app);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = TV_CANVAS, .index = DU_POINTER_MOVE, .key = 1, .x = g.x + 8 * 7 + 1, .y = g.y + 2 * 16 + 4}, &app);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = TV_CANVAS, .index = DU_POINTER_UP, .key = 1, .x = g.x + 15 * 7 + 1, .y = g.y + 2 * 16 + 4}, &app);
    assert(app.has_selection && !(app.edit_items[0].flags & DU_ITEM_DISABLED));
    du_render(&ui); at_save(renders, "telnet-selection", &ui);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_COPY}, &app);
    const char *clip = du_clipboard_get();
    if (strcmp(clip, "CiukiBBS\r\n\r\nWelcome to the ")) { fprintf(stderr, "selection [%s]\n", clip); abort(); }
    /* A selection made backwards copies the same text; a click clears it. */
    telnet_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = TV_CANVAS, .index = DU_POINTER_DOWN, .key = 1, .x = g.x + 15 * 7 + 1, .y = g.y + 2 * 16 + 4}, &app);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = TV_CANVAS, .index = DU_POINTER_UP, .key = 1, .x = g.x + 1 * 7 + 1, .y = g.y + 2}, &app);
    char *again = telnet_selection_text(&app); assert(again && !strcmp(again, clip)); free(again);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = TV_CANVAS, .index = DU_POINTER_DOWN, .key = 1, .x = g.x + 3, .y = g.y + 3}, &app);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = TV_CANVAS, .index = DU_POINTER_UP, .key = 1, .x = g.x + 3, .y = g.y + 3}, &app);
    assert(!app.has_selection && (app.edit_items[0].flags & DU_ITEM_DISABLED));
    /* Preferences > Fonts... (nested Font dialog: fixed faces only) and Background Color... */
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_PREFERENCES}, &app);
    assert(ui.dialog.kind && ui.dialog.items[14].id == TV_P_FONTS && ui.dialog.items[15].id == TV_P_BACKGROUND && ui.dialog.changed);
    { struct du_rect b = ui.dialog.items[14].box; at_click(&ui, b.x + b.w / 2, b.y + b.h / 2); }
    assert(ui.dialog.kind == DU_DLG_FONT && du_dialog_depth(&ui) == 1);
    du_render(&ui); at_save(renders, "telnet-fonts", &ui);
    struct du_font_choice choice = {.family = "Liberation Mono", .points = 8, .color = 0x00c000u}; char text[160]; du_font_format(text, sizeof(text), &choice);
    du_dialog_finish(&ui, 0, text);
    assert(ui.dialog.kind && ui.dialog.id == TV_D_PREFS && !du_dialog_depth(&ui));
    { struct du_rect b = ui.dialog.items[15].box; at_click(&ui, b.x + b.w / 2, b.y + b.h / 2); }
    assert(ui.dialog.kind == DU_DLG_COLOR); du_dialog_finish(&ui, 0, "#000040");
    assert(ui.dialog.id == TV_D_PREFS && app.s.prefs.background == 0xffffffu);    /* nothing applies before OK */
    ok = du_dialog_button(&ui, 0); at_click(&ui, ok.x + ok.w / 2, ok.y + ok.h / 2);
    assert(!ui.dialog.kind && !strcmp(app.s.prefs.font, "Liberation Mono") && app.s.prefs.font_points == 8 && app.s.prefs.text_color == 0x00c000u && app.s.prefs.background == 0x000040u);
    assert(app.font.active && app.font.cell_w <= 7 && du_get(&ui, TV_CANVAS)->box.w == SCREEN_COLS * app.font.cell_w);
    du_render(&ui); at_save(renders, "telnet-font-applied", &ui);
    /* Cancel discards a pending choice; a too-large face asks for a larger window. */
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_PREFERENCES}, &app);
    { struct du_rect b = ui.dialog.items[15].box; at_click(&ui, b.x + b.w / 2, b.y + b.h / 2); } du_dialog_finish(&ui, 0, "#ff0000");
    struct du_rect cancel = du_dialog_button(&ui, 1); at_click(&ui, cancel.x + cancel.w / 2, cancel.y + cancel.h / 2);
    assert(!ui.dialog.kind && app.s.prefs.background == 0x000040u);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_PREFERENCES}, &app);
    { struct du_rect b = ui.dialog.items[14].box; at_click(&ui, b.x + b.w / 2, b.y + b.h / 2); }
    choice.points = 14; du_font_format(text, sizeof(text), &choice); du_dialog_finish(&ui, 0, text);
    ok = du_dialog_button(&ui, 0); at_click(&ui, ok.x + ok.w / 2, ok.y + ok.h / 2);
    assert(app.s.prefs.font_points == 14 && strstr(app.s.message, "Enlarge"));
    telnet_font_close(&app.font);
    telnet_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = TV_DISCONNECT}, &app); assert(app.s.state == TELNET_IDLE);
    close(peer);
    puts("PASS telnet window");
}
int main(int argc, char **argv)
{
    assert(argc == 4);
    model_tests(argv[1]); font_tests(argv[3]); window_tests(argv[2], argv[3]);
    return 0;
}
