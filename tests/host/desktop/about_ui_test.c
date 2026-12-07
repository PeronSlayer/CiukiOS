/* fx-aboutui: the About CiukiOS window through the production shell and the real input paths: keyboard
 * navigation, mouse hits, the System Information, Copy and Licence files actions, the clipboard report,
 * the placement inside the work area and the protocol request that Help's About entries send. No QEMU.
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/desktop/about_facts.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
static struct desktop d;
static char launch_name[64], launch_arg[128];
static unsigned launch_count;
static int test_launch(struct desktop *desktop, const struct desk_program *program)
{
    assert(desktop == &d);
    snprintf(launch_name, sizeof(launch_name), "%s", program->name);
    snprintf(launch_arg, sizeof(launch_arg), "%s", desktop->launch_arg ? desktop->launch_arg : "");
    launch_count++;
    return 4321;
}
static void request(struct ciuki_message *m, unsigned op, unsigned n) { desk_message(m, op, n); m->sender_pid = 42; }
static void setup(unsigned w, unsigned h)
{
    fake_reset(); assert(!desk_ignore_sigpipe()); memset(&d, 0, sizeof(d)); desk_init(&d, &fake_ops, w, h);
    static const char *const names[] = {"files", "help", "sysinfo"};
    for (unsigned k = 0; k < 3; k++) {
        strcpy(d.programs[k].name, names[k]); snprintf(d.programs[k].path, sizeof(d.programs[k].path), "/Programs/%s", names[k]);
    }
    d.program_count = 3; d.launch = test_launch;
    d.now_ns = 5000000000ull; d.realtime_second = 43210;
    d.pixels = calloc((size_t)w * h, 4); assert(d.pixels);
    desk_shell_enable(&d);
}
static void cleanup(void)
{ for (int i = 0; i < DESK_CLIENTS; i++) desk_drop_client(&d, i); desk_render_release(&d); assert(!fake_live()); free(d.pixels); d.pixels = NULL; free(d.sh.wall); d.sh.wall = NULL; }
static void key(unsigned code)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = code, .value = 1};
    desk_input(&d, &e); e.value = 0; desk_input(&d, &e);
}
static void chord(unsigned modifier, unsigned code)
{
    struct ciuki_input_event m = {.type = CIUKI_INPUT_KEY, .code = modifier, .value = 1};
    desk_input(&d, &m); key(code); m.value = 0; desk_input(&d, &m);
}
static void click(struct desk_box b)
{
    assert(b.w > 0 && b.h > 0);
    int x = b.x + b.w / 2, y = b.y + b.h / 2;
    /* This helper names a screen point; raw relative deltas now pass through
     * session pointer ballistics and do not name pixel distances. */
    struct ciuki_input_event move = {.type = CIUKI_INPUT_ABSOLUTE,
        .value = (int32_t)(((int64_t)x * 65535 + d.width - 2) / (d.width - 1)),
        .value2 = (int32_t)(((int64_t)y * 65535 + d.height - 2) / (d.height - 1))};
    desk_input(&d, &move);
    assert(d.mouse_x == x && d.mouse_y == y);
    struct ciuki_input_event e = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = 1};
    desk_input(&d, &e); e.value = 0; desk_input(&d, &e);
}
/* Facts a ThinkPad-class machine reports; the page logic only needs them to exist. */
static void facts(void)
{
    struct about_facts *f = &d.sh.about;
    memset(f, 0, sizeof(*f));
    strcpy(f->cpu, "Mobile Intel Pentium III Processor-M"); strcpy(f->adapter, "S3 Graphics SuperSavage/IXC 1014");
    strcpy(f->sound, "Realtek AC97 Audio"); strcpy(f->network, "Intel PRO/100 Network Connection");
    f->cpu_family = 6; f->cpu_model = 11; f->cpu_stepping = 1; f->bpp = 32; f->devices_read = 1;
    f->cpu_signature = 0x6B1; f->cpu_brand_index = 6; f->build_number = 5768;
    f->cache_known = 1; f->cache_l1d_kb = 16; f->cache_l1i_kb = 16; f->cache_l2_kb = 512;
    f->memory_valid = 1; f->memory_total_k = 511u * 1024; f->memory_free_k = 402u * 1024;
    f->disk_state = ABOUT_DISK_KNOWN; f->disk_total = 6442450944ull; f->disk_free = 4617089843ull;
    f->uptime_s = 754; f->uptime_ns = d.now_ns;
}
static int open_about(void)
{
    desk_about(&d); facts();
    strcpy(d.version, "1.0.0-beta.1"); strcpy(d.build_identity, "0123456789ab");
    assert(d.about >= 0 && d.clients[d.about].internal == DESK_INTERNAL_ABOUT && d.focus == d.about);
    desk_composite(&d, (struct desk_box){0, 0, (int32_t)d.width, (int32_t)d.height});
    return d.about;
}
static void test_keyboard(void)
{
    setup(800, 600);
    int a = open_about();
    assert(d.sh.about_tab == 0 && d.sh.about_focus == 0);
    /* Tab walks the controls; the Licence files button exists on the Licences page only. */
    static const int forward[] = {1, 2, 4, 0, 1};
    for (unsigned k = 0; k < sizeof(forward) / sizeof(forward[0]); k++) { key(DU_KEY_TAB); assert(d.sh.about_focus == forward[k]); }
    chord(0x2a, DU_KEY_TAB); assert(d.sh.about_focus == 0);          /* Shift+Tab */
    chord(0x2a, DU_KEY_TAB); assert(d.sh.about_focus == 4);
    key(DU_KEY_TAB); assert(d.sh.about_focus == 0);
    /* Left and Right move between pages while the tab strip has the focus, and wrap. */
    key(DU_KEY_RIGHT); assert(d.sh.about_tab == 1);
    key(DU_KEY_RIGHT); assert(d.sh.about_tab == 2);
    key(DU_KEY_RIGHT); assert(d.sh.about_tab == 0);
    key(DU_KEY_LEFT); assert(d.sh.about_tab == 2);
    key(DU_KEY_TAB); assert(d.sh.about_focus == 1);
    d.sh.about_focus = 0;
    /* Ctrl+Tab, Ctrl+Shift+Tab and Ctrl+PageDown/PageUp change the page from any control. */
    d.sh.about_tab = 0;
    chord(0x1d, DU_KEY_TAB); assert(d.sh.about_tab == 1);
    chord(0x1d, DU_KEY_PGDN); assert(d.sh.about_tab == 2);
    chord(0x1d, DU_KEY_PGUP); assert(d.sh.about_tab == 1);
    { struct ciuki_input_event c = {.type = CIUKI_INPUT_KEY, .code = 0x1d, .value = 1}, s = {.type = CIUKI_INPUT_KEY, .code = 0x2a, .value = 1};
      desk_input(&d, &c); desk_input(&d, &s); key(DU_KEY_TAB); c.value = s.value = 0; desk_input(&d, &s); desk_input(&d, &c); }
    assert(d.sh.about_tab == 0);
    /* Licence files is a control of the Licences page: it enters and leaves the Tab order with it. */
    d.sh.about_tab = 2; d.sh.about_focus = 2; key(DU_KEY_TAB); assert(d.sh.about_focus == 3);
    key(DU_KEY_TAB); assert(d.sh.about_focus == 4);
    d.sh.about_focus = 3; key(DU_KEY_RIGHT); assert(d.sh.about_focus == 3);   /* arrows do nothing on a button */
    chord(0x1d, DU_KEY_TAB); assert(d.sh.about_tab == 0 && d.sh.about_focus == 0);   /* the focus leaves the page's own button */
    assert(d.about == a);
    /* Esc closes. */
    key(DU_KEY_ESC); assert(d.about < 0);
    cleanup(); puts("PASS About keyboard: Tab, Shift+Tab, arrows, Ctrl+Tab, Ctrl+PageUp/PageDown, Esc");
}
static void test_scrolling(void)
{
    setup(800, 600);
    open_about(); d.sh.about_tab = 1;
    struct desk_box view = desk_about_control(&d, ABOUT_CTL_LIST);
    assert(view.w > 0 && view.h > 0);
    int rows = (view.h - 4) / (desk_font_line(desk_theme->font_ui) + 1);
    key(DU_KEY_DOWN); assert(d.sh.about_scroll == 1);
    key(DU_KEY_UP); assert(d.sh.about_scroll == 0);
    key(DU_KEY_PGDN); assert(d.sh.about_scroll == rows - 1);
    key(DU_KEY_PGUP); assert(d.sh.about_scroll == 0);
    key(DU_KEY_END); int last = d.sh.about_scroll; assert(last > rows);
    key(DU_KEY_DOWN); assert(d.sh.about_scroll == last);              /* clamped */
    key(DU_KEY_HOME); assert(d.sh.about_scroll == 0);
    struct ciuki_input_event w = {.type = CIUKI_INPUT_WHEEL, .code = 0, .value = -1};
    desk_input(&d, &w); assert(d.sh.about_scroll > 0);
    /* A click in the scroll bar track moves the list; changing page resets the scroll. */
    int before = d.sh.about_scroll;
    click((struct desk_box){view.x + view.w - 8, view.y + view.h - 6, 6, 4});
    assert(d.sh.about_scroll > before);
    key(DU_KEY_RIGHT); assert(d.sh.about_tab == 2 && d.sh.about_scroll == 0);
    key(DU_KEY_END); assert(d.sh.about_scroll == last);               /* both lists have the same rows */
    /* The General page does not scroll and ignores these keys. */
    d.sh.about_tab = 0; d.sh.about_scroll = 0; key(DU_KEY_END); assert(d.sh.about_scroll == 0);
    cleanup(); puts("PASS About lists: arrows, Page Up/Down, Home/End, wheel, scroll bar, reset on page change");
}
static void test_actions(void)
{
    setup(800, 600);
    int a = open_about();
    /* System Information (the detailed report): S, Enter on the focused button, and a click. */
    launch_count = 0; key(0x1f);
    assert(launch_count == 1 && !strcmp(launch_name, "sysinfo") && d.about == a);
    d.sh.about_focus = 0; key(DU_KEY_TAB); assert(d.sh.about_focus == 1); key(DU_KEY_ENTER);
    assert(launch_count == 2 && !strcmp(launch_name, "sysinfo") && d.about == a);
    click(desk_about_control(&d, ABOUT_CTL_SYSINFO)); assert(launch_count == 3 && d.about == a);
    /* Copy: the English support report, the build identifier included, and the "copied" notice. */
    char clip[128]; snprintf(clip, sizeof(clip), "%s/about-%d.clip", getenv("TMPDIR") ? getenv("TMPDIR") : ".", (int)getpid());
    assert(!du_clipboard_path(clip));
    assert(!d.sh.about_copied); key(0x2e); assert(d.sh.about_copied);
    const char *text = du_clipboard_get(); assert(text);
    assert(!strncmp(text, "CiukiOS 1.0.0 Beta 1\nBuild number: 5768\nBuild: 0123456789ab\n", 60));   /* the hash is only in the report */
    assert(strstr(text, "Processor: Mobile Intel Pentium III Processor-M (family 6, model 11, stepping 1, signature 000006B1, brand 6)\n"));
    assert(strstr(text, "Cache: L1 16 KB data + 16 KB instruction, L2 512 KB\n"));
    assert(strstr(text, "Memory: 512 MB, 402 MB free\n") && strstr(text, "Display adapter: S3 Graphics SuperSavage/IXC 1014\n"));
    assert(strstr(text, "Screen mode: 800 x 600, 32-bit color\n") && strstr(text, "Sound: Realtek AC97 Audio\n"));
    assert(strstr(text, "Network: Intel PRO/100 Network Connection\n") && strstr(text, "Disk C: 4.3 GB free of 6.0 GB\n"));
    assert(strstr(text, "Up time: 0:00:12:34\n") == NULL && strstr(text, "Up time: 0:12:34\n"));
    d.sh.about_copied = 0; click(desk_about_control(&d, ABOUT_CTL_COPY)); assert(d.sh.about_copied);
    /* The notice goes with the page and with the window. */
    d.sh.about_focus = 0; key(DU_KEY_RIGHT); assert(!d.sh.about_copied);
    /* Licence files: the button, its mnemonic and Enter open the notices in Files. */
    d.sh.about_tab = 2; d.sh.about_focus = 0; launch_count = 0;
    key(0x26); assert(launch_count == 1 && !strcmp(launch_name, "files") && !strcmp(launch_arg, "/system/licenses"));
    click(desk_about_control(&d, ABOUT_CTL_LICENCES)); assert(launch_count == 2 && d.sh.about_focus == 3);
    key(DU_KEY_ENTER); assert(launch_count == 3 && d.about == a);
    d.sh.about_tab = 0; key(0x26); assert(launch_count == 3);          /* L does nothing on the General page */
    /* Tabs by mouse, and OK by Enter (the tab strip has the focus) and by click. */
    click(desk_about_control(&d, ABOUT_CTL_TAB + 1)); assert(d.sh.about_tab == 1 && d.sh.about_focus == 0);
    click(desk_about_control(&d, ABOUT_CTL_TAB)); assert(d.sh.about_tab == 0);
    key(DU_KEY_ENTER); assert(d.about < 0);
    open_about(); click(desk_about_control(&d, ABOUT_CTL_OK)); assert(d.about < 0);
    /* Reopening reads fresh facts: the summary state starts empty. */
    desk_about(&d); assert(!d.sh.about.devices_read && !d.sh.about_copied && d.sh.about_tab == 0 && d.sh.about_focus == 0);
    du_clipboard_path(NULL); unlink(clip);
    cleanup(); puts("PASS About actions: System Information, Copy (clipboard report), Licence files, tabs, OK");
}
/* fx-animoff: a click no longer repaints the whole window it activates, so
 * a control whose look changes invalidates itself. Moving the focus to a
 * command button moves the default-button frame (Windows' default push
 * button follows the focused button): the buttons must be damaged. */
static int damaged(struct desk_box b)
{
    for (int y = b.y; y < b.y + b.h; y++) for (int x = b.x; x < b.x + b.w; x++) {
        int in = 0;
        for (unsigned k = 0; k < d.damage.count && !in; k++) in = desk_contains(d.damage.boxes[k], x, y);
        if (!in) return 0;
    }
    return 1;
}
static void test_focus_damage(void)
{
    setup(800, 600);
    open_about();
    const int buttons[] = {ABOUT_CTL_SYSINFO, ABOUT_CTL_COPY, ABOUT_CTL_OK};
    d.sh.about_focus = 0; d.damage.count = 0;
    click(desk_about_control(&d, ABOUT_CTL_SYSINFO)); assert(d.sh.about_focus == 1);
    for (unsigned k = 0; k < 3; k++) assert(damaged(desk_about_control(&d, buttons[k])));
    assert(damaged(desk_about_control(&d, ABOUT_CTL_TAB)));          /* the tab strip loses its focus ring */
    d.sh.about_focus = 0; d.damage.count = 0;
    key(0x2e); assert(d.sh.about_focus == 2);                        /* C: Copy by its access key */
    for (unsigned k = 0; k < 3; k++) assert(damaged(desk_about_control(&d, buttons[k])));
    cleanup(); puts("PASS About focus damage: a click or access key that moves the default button repaints the buttons");
}
static void test_placement(void)
{
    static const unsigned sizes[][2] = {{640, 480}, {800, 600}, {1024, 768}};
    for (unsigned k = 0; k < 3; k++) {
        setup(sizes[k][0], sizes[k][1]);
        int a = open_about(); struct desk_box f = d.clients[a].frame, work = desk_work_area(&d);
        assert(f.x >= 0 && f.y >= work.y && f.x + f.w <= (int)d.width && f.y + f.h <= work.y + work.h);
        assert(f.w == 540 + 2 * DESK_BORDER && f.h - DESK_TITLE - DESK_BORDER == 393);   /* 540 x 393 at 96 dpi: the whole page fits 640x480, never clamped */
        /* Every control lies inside the window and nothing overlaps (the paint reuses these boxes). */
        struct desk_box c = desk_content(&d.clients[a]);
        const int controls[] = {ABOUT_CTL_TAB, ABOUT_CTL_TAB + 1, ABOUT_CTL_TAB + 2, ABOUT_CTL_SYSINFO, ABOUT_CTL_COPY, ABOUT_CTL_OK};
        for (unsigned i = 0; i < 6; i++) {
            struct desk_box b = desk_about_control(&d, controls[i]);
            assert(b.w > 0 && b.x >= c.x && b.y >= c.y && b.x + b.w <= c.x + c.w && b.y + b.h <= c.y + c.h);
            for (unsigned j = i + 1; j < 6; j++) {
                struct desk_box o = desk_about_control(&d, controls[j]);
                assert(b.x + b.w <= o.x || o.x + o.w <= b.x || b.y + b.h <= o.y || o.y + o.h <= b.y);
            }
        }
        cleanup();
    }
    puts("PASS About placement: inside the work area at 640x480, 800x600 and 1024x768, no overlapping controls");
}
/* Help > About CiukiOS sends DESK_LAUNCH "about" with no argument: any ordinary client may, once the shell runs. */
static int launch_result(int client_index, unsigned serial)
{
    unsigned start = fake_sent; desk_flush(&d, client_index);
    for (unsigned k = start; k < fake_sent; k++)
        if (fake_messages[k].data[1] == DESK_TASK_RESULT && desk_get32(fake_messages[k].data + 4) == serial)
            return (int32_t)desk_get32(fake_messages[k].data + 12);
    fprintf(stderr,"no result for serial %u\n",serial); assert(0); return -999;
}
static void about_request(int client_index, const char *argument, unsigned serial)
{
    struct ciuki_message m; unsigned n = 5, p = (unsigned)strlen(argument);
    request(&m, DESK_LAUNCH, (p ? 16 : 12) + n + p); m.data[0] = DESK_SHELL_VERSION;
    desk_put32(m.data + 4, serial); desk_put32(m.data + 8, n); memcpy(m.data + 12, "about", n);
    if (p) { desk_put32(m.data + 12 + n, p); memcpy(m.data + 16 + n, argument, p); }
    desk_receive(&d, client_index, &m);
}
static void test_protocol(void)
{
    setup(800, 600);
    fake_channel(10); int i = desk_add_client(&d, 10); assert(i >= 0);
    struct ciuki_message m; request(&m, DESK_HELLO, 4); desk_receive(&d, i, &m);
    fake_surface(11, 100, 80, 0x123456u);
    request(&m, DESK_CREATE_WINDOW, 20); m.fd_count = 1; m.fds[0] = 11;
    desk_put32(m.data + 4, 100); desk_put32(m.data + 8, 80); desk_put32(m.data + 12, 4); memcpy(m.data + 16, "Test", 4);
    desk_receive(&d, i, &m); assert(d.clients[i].window);
    d.clients[i].version = DESK_SHELL_VERSION; desk_flush(&d, i);
    assert(d.about < 0);
    about_request(i, "", 71); assert(launch_result(i, 71) == 0 && d.about >= 0 && d.clients[d.about].internal == DESK_INTERNAL_ABOUT);
    int first = d.about;
    about_request(i, "", 72); assert(launch_result(i, 72) == 0 && d.about == first);            /* one About, not several */
    int windows = 0; for (int k = 0; k < DESK_CLIENTS; k++) windows += d.clients[k].window && d.clients[k].internal == DESK_INTERNAL_ABOUT;
    assert(windows == 1);
    desk_request_close(&d, first); assert(d.about < 0);
    /* A malformed argument is refused: control bytes, an empty name, a name over 63 bytes with no line break (an argument over 160 bytes never parses: DESK_ARG_MAX), invalid UTF-8. */
    about_request(i, "bad\x01name", 73); assert(launch_result(i, 73) == -EPERM && d.about < 0);
    about_request(i, "bad\xffname", 78); assert(launch_result(i, 78) == -EPERM && d.about < 0);
    about_request(i, "\nno name", 75); assert(launch_result(i, 75) == -EPERM && d.about < 0);
    char big[ABOUT_APP_ARGUMENT + 1]; memset(big, 'x', ABOUT_APP_ARGUMENT); big[ABOUT_APP_ARGUMENT] = 0;   /* 160 bytes without a line break: the name is over 63 */
    about_request(i, big, 76); assert(launch_result(i, 76) == -EPERM && d.about < 0);
    d.power.state = 1; about_request(i, "", 74); assert(launch_result(i, 74) == -EBUSY && d.about < 0); d.power.state = 0;
    d.power.state = 1; about_request(i, "Sample", 77); assert(launch_result(i, 77) == -EBUSY && d.about < 0); d.power.state = 0;
    cleanup(); puts("PASS About protocol: DESK_LAUNCH \"about\" opens the one window, refuses malformed arguments and shutdown");
}
/* A program's About (Windows 98 ShellAbout): "name\ntext" from an ordinary client opens or retargets the one window; the
 * window is titled "About <name>", the program's icon comes from the requesting window, Copy names the program, and
 * the next plain About is CiukiOS's own again. */
static void test_program_about(void)
{
    setup(800, 600);
    fake_channel(10); int i = desk_add_client(&d, 10); assert(i >= 0);
    struct ciuki_message m; request(&m, DESK_HELLO, 4); desk_receive(&d, i, &m);
    fake_surface(11, 100, 80, 0x123456u);
    request(&m, DESK_CREATE_WINDOW, 20); m.fd_count = 1; m.fds[0] = 11;
    desk_put32(m.data + 4, 100); desk_put32(m.data + 8, 80); desk_put32(m.data + 12, 4); memcpy(m.data + 16, "Test", 4);
    desk_receive(&d, i, &m); assert(d.clients[i].window);
    d.clients[i].version = DESK_SHELL_VERSION; desk_flush(&d, i);
    strcpy(d.version, "1.0.0-beta.1"); strcpy(d.build_identity, "0123456789ab");
    about_request(i, "CiukPaint\nOriginal bitmap editor.\nBMP and PNG import.", 81);
    assert(launch_result(i, 81) == 0 && d.about >= 0 && d.clients[d.about].internal == DESK_INTERNAL_ABOUT);
    int first = d.about; facts();
    assert(d.sh.about_app.active && !strcmp(d.sh.about_app.name, "CiukPaint") && !strcmp(d.sh.about_app.text, "Original bitmap editor.\nBMP and PNG import."));
    assert(!strcmp(d.clients[first].title, "About CiukPaint") && d.sh.about_app.icon[0] && !d.sh.about_app.has_pixels);
    desk_composite(&d, (struct desk_box){0, 0, (int32_t)d.width, (int32_t)d.height});
    /* The same window is retargeted: another program, its own 32 x 32 icon, the General page again. */
    d.sh.about_tab = 1; d.sh.about_scroll = 3;
    d.clients[i].v3_icon16 = calloc(256 + 1024, 4); assert(d.clients[i].v3_icon16);
    d.clients[i].v3_icon32 = d.clients[i].v3_icon16 + 256; d.clients[i].v3_icon_mask = 2;
    for (unsigned k = 0; k < 1024; k++) d.clients[i].v3_icon32[k] = 0xff000000u | k;
    about_request(i, "Sample Win32 Program", 82);
    assert(launch_result(i, 82) == 0 && d.about == first && d.sh.about_tab == 0 && d.sh.about_scroll == 0);
    assert(!strcmp(d.clients[first].title, "About Sample Win32 Program") && d.sh.about_app.has_pixels && d.sh.about_app.pixels[5] == 0xff000005u);
    int windows = 0; for (int k = 0; k < DESK_CLIENTS; k++) windows += d.clients[k].window && d.clients[k].internal == DESK_INTERNAL_ABOUT;
    assert(windows == 1);
    /* Copy names the program and the system it runs on. */
    char clip[128]; snprintf(clip, sizeof(clip), "%s/about-program-%d.clip", getenv("TMPDIR") ? getenv("TMPDIR") : ".", (int)getpid());
    assert(!du_clipboard_path(clip)); key(0x2e);
    const char *text = du_clipboard_get(); assert(text && !strncmp(text, "Sample Win32 Program\non CiukiOS 1.0.0 Beta 1\n", 45));
    /* A plain request (Help's About, the Ciuki menu) goes back to CiukiOS's own About in the same window. */
    about_request(i, "", 83);
    assert(launch_result(i, 83) == 0 && d.about == first && !d.sh.about_app.active && !strcmp(d.clients[first].title, "About CiukiOS"));
    about_request(i, "CiukPaint", 84); assert(launch_result(i, 84) == 0 && d.sh.about_app.active);
    desk_request_close(&d, first); assert(d.about < 0 && !d.sh.about_app.active);   /* closing forgets the program */
    desk_about(&d); assert(d.about >= 0 && !d.sh.about_app.active && !strcmp(d.clients[d.about].title, "About CiukiOS"));
    du_clipboard_path(NULL); unlink(clip);
    free(d.clients[i].v3_icon16); d.clients[i].v3_icon16 = NULL;
    cleanup(); puts("PASS About program: name and icon of the requesting program, one window retargeted, Copy report, CiukiOS again");
}
/* fx-aboutui: ShellAbout's hIcon travels as DESK_V3_WINDOW_ICON with the size field 32 | DESK_V3_ICON_ABOUT and one
 * 32 x 32 surface; the parser accepts exactly that, and no other flagged size. */
static void test_icon_wire(void)
{
    struct ciuki_surface_info s32 = {sizeof(struct ciuki_surface_info), 32, 32, 128, CIUKI_SURFACE_XRGB8888, 4096};
    struct ciuki_surface_info s16 = {sizeof(struct ciuki_surface_info), 16, 16, 64, CIUKI_SURFACE_XRGB8888, 4096};
    struct ciuki_message m; struct desk_packet p;
    memset(&m, 0, sizeof(m)); m.length = 20; m.data[0] = DESK_V3_VERSION; m.data[1] = DESK_V3_WINDOW_ICON;
    desk_put32(m.data + 4, 1); desk_put32(m.data + 8, 1); desk_put32(m.data + 12, 1);
    m.fd_count = 1; m.fds[0] = 9;
    desk_put32(m.data + 16, 32u | DESK_V3_ICON_ABOUT);
    assert(desk_parse(&m, 1, &s32, &p) && p.opcode == DESK_V3_WINDOW_ICON && p.index == (32u | DESK_V3_ICON_ABOUT));
    assert(!desk_parse(&m, 1, &s16, &p));                                         /* a 16 x 16 surface is not a 32 x 32 icon */
    assert(!desk_parse(&m, 0, &s32, &p));                                         /* the desktop never sends it */
    desk_put32(m.data + 16, 16u | DESK_V3_ICON_ABOUT); assert(!desk_parse(&m, 1, &s16, &p));   /* only 32 carries the flag */
    desk_put32(m.data + 16, 0u | DESK_V3_ICON_ABOUT); m.fd_count = 0; m.fds[0] = 0; assert(!desk_parse(&m, 1, NULL, &p));
    m.fd_count = 1; m.fds[0] = 9;
    desk_put32(m.data + 16, 32u); assert(desk_parse(&m, 1, &s32, &p) && p.index == 32);   /* the window's own icon is unchanged */
    puts("PASS About icon wire: DESK_V3_WINDOW_ICON size 32|DESK_V3_ICON_ABOUT carries ShellAbout's hIcon");
}
/* fx-aboutui: ShellAbout is modal to the window that asks (Windows 98: DialogBox owned by hWnd): the About window is owned
 * by it, the owner is disabled (desk_modal_target), the one-shot hIcon is used by the same window's request only, the About
 * window goes with its owner and a plain About is not owned. */
static void test_program_modal(void)
{
    setup(800, 600);
    fake_channel(10); int i = desk_add_client(&d, 10); assert(i >= 0);
    struct ciuki_message m; request(&m, DESK_HELLO, 4); desk_receive(&d, i, &m);
    fake_surface(11, 100, 80, 0x123456u);
    request(&m, DESK_CREATE_WINDOW, 20); m.fd_count = 1; m.fds[0] = 11;
    desk_put32(m.data + 4, 100); desk_put32(m.data + 8, 80); desk_put32(m.data + 12, 4); memcpy(m.data + 16, "Test", 4);
    desk_receive(&d, i, &m); assert(d.clients[i].window);
    d.clients[i].version = DESK_SHELL_VERSION; desk_flush(&d, i);
    strcpy(d.version, "1.0.0-beta.1"); strcpy(d.build_identity, "0123456789ab");
    assert(desk_modal_target(&d, i) == i);
    about_request(i, "Modal App\nText", 91);
    assert(launch_result(i, 91) == 0 && d.about >= 0);
    int about = d.about;
    assert(d.clients[about].owner_id && d.clients[about].owner_id == d.clients[i].window_id);
    assert(desk_modal_target(&d, i) == about && desk_modal_target(&d, about) == about);   /* the owner is disabled */
    assert(d.focus == about);
    struct desk_box f = d.clients[i].frame, a = d.clients[about].frame, work = desk_work_area(&d);
    assert(a.x >= work.x && a.y >= work.y && a.x + a.w <= work.x + work.w && a.y + a.h <= work.y + work.h);   /* inside the work area */
    (void)f;
    /* A plain About from the same window is CiukiOS's own and has no owner. */
    about_request(i, "", 92);
    assert(launch_result(i, 92) == 0 && d.about == about && d.clients[about].owner_id == 0 && desk_modal_target(&d, i) == i);
    /* The one-shot hIcon: used by the request of the window that sent it, then dropped. */
    for (unsigned k = 0; k < 1024; k++) d.sh.about_pending.pixels[k] = 0xff112233u + k;
    d.sh.about_pending.window_id = d.clients[i].window_id; d.sh.about_pending.valid = 1;
    about_request(i, "Icon App", 93);
    assert(launch_result(i, 93) == 0 && d.sh.about_app.has_pixels && d.sh.about_app.pixels[7] == 0xff112233u + 7 && !d.sh.about_pending.valid);
    assert(d.clients[about].owner_id == d.clients[i].window_id);
    about_request(i, "Icon App", 94);
    assert(launch_result(i, 94) == 0 && !d.sh.about_app.has_pixels);                      /* the hIcon was not kept */
    d.sh.about_pending.window_id = d.clients[i].window_id + 1; d.sh.about_pending.valid = 1;   /* sent by another window */
    about_request(i, "Icon App", 95);
    assert(launch_result(i, 95) == 0 && !d.sh.about_app.has_pixels && !d.sh.about_pending.valid);
    /* The About window closes with its owner. */
    desk_drop_client(&d, i);
    assert(d.about < 0);
    cleanup(); puts("PASS About modal: owned by the asking window, owner disabled, one-shot hIcon, closes with its owner, plain About unowned");
}
/* A Win32 program's ShellAbout reaches the desktop as a v3 DESK_LAUNCH whose argument is "ciukiabout:<name>[\n<text>]";
 * the parser gives it the title "about" (not "netsurf": "about:" alone is NetSurf's URL scheme). */
static void test_v3_wire(void)
{
    static const char *const good[] = {"ciukiabout:Sample", "ciukiabout:Sample\nA program that calls ShellAbout.", "ciukiabout:Pi\xc3\xb9\nTesto"};
    for (unsigned k = 0; k < 3; k++) {
        struct ciuki_message m; struct desk_packet p; unsigned n = (unsigned)strlen(good[k]);
        memset(&m, 0, sizeof(m)); m.length = 20 + n; m.data[0] = DESK_V3_VERSION; m.data[1] = DESK_LAUNCH;
        desk_put32(m.data + 16, n); memcpy(m.data + 20, good[k], n);
        int parsed = desk_parse(&m, 1, NULL, &p);
        if (!parsed || strcmp(p.title, "about") || strcmp(p.argument, good[k])) fprintf(stderr, "v3 wire %u: parsed=%d title=\"%s\" argument=\"%s\"\n", k, parsed, p.title, p.argument);
        assert(parsed && p.opcode == DESK_LAUNCH && !strcmp(p.title, "about") && !strcmp(p.argument, good[k]));
        assert(!desk_parse(&m, 0, NULL, &p));                                      /* the desktop never sends it */
        m.length = 19 + n; assert(!desk_parse(&m, 1, NULL, &p));                  /* the byte count must match */
    }
    struct ciuki_message m; struct desk_packet p; const char *url = "about:blank"; unsigned n = (unsigned)strlen(url);
    memset(&m, 0, sizeof(m)); m.length = 20 + n; m.data[0] = DESK_V3_VERSION; m.data[1] = DESK_LAUNCH;
    desk_put32(m.data + 16, n); memcpy(m.data + 20, url, n);
    assert(desk_parse(&m, 1, NULL, &p) && !strcmp(p.title, "netsurf"));            /* NetSurf's about: URL still goes to NetSurf */
    const char *empty = "ciukiabout:"; n = (unsigned)strlen(empty);
    memset(&m, 0, sizeof(m)); m.length = 20 + n; m.data[0] = DESK_V3_VERSION; m.data[1] = DESK_LAUNCH;
    desk_put32(m.data + 16, n); memcpy(m.data + 20, empty, n);
    assert(desk_parse(&m, 1, NULL, &p) && !strcmp(p.title, "help"));               /* no name: an ordinary (refused) Help argument */
    puts("PASS About v3 wire: ciukiabout: reaches the About window, about: stays NetSurf's");
}
/* fx-w32first: closing one of a program's windows does not rescan the
 * shortcuts; its last window does (an installer may have added some). */
static void test_last_window_rescan(void)
{
    struct desktop *t = calloc(1, sizeof(*t));
    assert(t);
    t->clients[0].window = 1; t->clients[0].pid = 40;
    t->clients[1].window = 1; t->clients[1].pid = 40;
    t->clients[2].window = 1; t->clients[2].pid = 41;
    t->clients[3].window = 1; t->clients[3].pid = 40; t->clients[3].internal = 1;
    assert(!desk_program_last_window(t, 0) && !desk_program_last_window(t, 1));
    assert(desk_program_last_window(t, 2));
    t->clients[1].window = 0;
    assert(desk_program_last_window(t, 0));   /* an internal (desktop-owned) window does not count */
    t->clients[0].pid = 0;
    assert(desk_program_last_window(t, 0));
    free(t);
    puts("PASS fx-w32first shortcut rescan on a program's last window only");
}
int main(void)
{
    test_last_window_rescan();
    test_v3_wire(); test_keyboard(); test_scrolling(); test_actions(); test_focus_damage(); test_placement(); test_protocol(); test_program_about(); test_icon_wire(); test_program_modal();
    return 0;
}
