/* SPDX-License-Identifier: MIT
 * G25: the access_* keys of desktop.cfg and the high-contrast schemes. */
#include "settings.h"
#include "theme.h"
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* WCAG 2.x relative luminance and contrast ratio (host test: floating point is fine here). */
static double linear(unsigned c)
{ double v = c / 255.0; return v <= 0.03928 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4); }
static double luminance(uint32_t c)
{ return 0.2126 * linear(c >> 16 & 255) + 0.7152 * linear(c >> 8 & 255) + 0.0722 * linear(c & 255); }
/* The contrast ratio times 100. */
static unsigned contrast(uint32_t a, uint32_t b)
{
    double la = luminance(a) + 0.05, lb = luminance(b) + 0.05;
    return (unsigned)((la > lb ? la / lb : lb / la) * 100.0);
}

static void defaults_and_round_trip(void)
{
    struct ciuki_settings s; cfg_defaults(&s);
    assert(s.access.sticky == 0x1fe && s.access.filter == 0x7e && s.access.mouse_max == 80 && s.access.mag_level == 2 && !s.access.pointer);
    /* fx-bc-acc1 AC-6: SerialKeys available, off, COM1 at the GIDEI 300 baud. */
    assert(s.access.serial == ACC_AVAILABLE && s.access.serial_port == 1 && s.access.serial_baud == 300);
    char text[CFG_TEXT_MAX]; size_t n = cfg_format(&s, text, sizeof(text)); assert(n);
    /* The theme and the high-contrast line stay together at the top of the file (clients read its first 4 KiB). */
    const char *theme = strstr(text, "\ntheme="), *contrast_line = strstr(text, "\naccess_contrast="), *wall = strstr(text, "\nwallpaper=");
    assert(theme && contrast_line && wall && theme < contrast_line && contrast_line < wall && (size_t)(contrast_line - text) < 200);
    struct ciuki_settings t; cfg_defaults(&t);
    assert(!cfg_parse(&t, text, n));
    assert(!memcmp(&s.access, &t.access, sizeof(s.access)));
    /* Every field survives. */
    s.access.sticky = 0x1ff & ~ACC_SKF_TRISTATE; s.access.filter = 0x7f | ACC_FKF_NOREPEAT; s.access.filter_wait = 2000; s.access.filter_delay = 300;
    s.access.filter_repeat = 1400; s.access.filter_bounce = 700; s.access.toggle = 0x3f; s.access.mouse = 0xff; s.access.mouse_max = 360;
    s.access.mouse_time = 5000; s.access.mouse_ctrl = 20; s.access.sentry = 3; s.access.sentry_effect = ACC_SS_TITLE; s.access.sentry_dos = 3;
    s.access.contrast = 0x7f; strcpy(s.access.scheme, "High Contrast #2"); s.access.timeout = 3; s.access.timeout_ms = 1800000;
    s.access.show_sounds = 1; s.access.status = 0; s.access.pointer = ACC_POINTER_LARGE_INVERTED;
    s.access.mag_on = 1; s.access.mag_level = 9; s.access.mag_follow = 7; s.access.mag_invert = 1; s.access.mag_dock = ACC_DOCK_BOTTOM; s.access.mag_percent = 50;
    s.access.status_floating=1;s.access.status_size=3;
    s.access.serial = 7; s.access.serial_port = 3; s.access.serial_baud = 9600;
    n = cfg_format(&s, text, sizeof(text)); assert(n);
    cfg_defaults(&t); assert(!cfg_parse(&t, text, n));
    assert(!memcmp(&s.access, &t.access, sizeof(s.access)));
    assert(strstr(text, "access_filter=107f,2000,300,1400,700\n") && strstr(text, "access_mouse=ff,360,5000,20\n"));
    assert(strstr(text, "access_serial=7,3,9600\n"));
    assert(strstr(text, "access_magnifier=1,9,7,1,1,50\n") && strstr(text, "access_timeout=3,1800\n") && strstr(text, "access_general=1,0,3\n"));
    assert(!strcmp(cfg_effective_theme(&t), "High Contrast #2"));
    t.access.contrast &= ~ACC_ON;
    assert(!strcmp(cfg_effective_theme(&t), t.theme));
}

static void rejected_values(void)
{
    static const char *const bad[] = {
        "access_sticky=zz\n", "access_sticky=\n", "access_sticky=1ff,2\n", "access_sticky=123456789\n",
        "access_filter=7e,1000,1000,500\n", "access_filter=7e,1000,1000,500,20001\n", "access_filter=7e,-1,1000,500,0\n",
        "access_mouse=7e,9,3000,8\n", "access_mouse=7e,361,3000,8\n", "access_mouse=7e,80,999,8\n", "access_mouse=7e,80,3000,0\n",
        "access_sentry_dos=1\n", "access_sentry_dos=4\n", "access_sentry_dos=\n", "access_sentry=2,4\n", "access_sentry=2\n", "access_contrast=7e,Nope\n", "access_contrast=7e\n",
        "access_timeout=3,59\n", "access_timeout=3,3601\n", "access_general=2,1,0\n", "access_general=0,0,4\n",
        "access_magnifier=1,0,7,0,0,25\n", "access_magnifier=1,10,7,0,0,25\n", "access_magnifier=1,2,8,0,0,25\n",
        "access_magnifier=1,2,7,0,2,25\n", "access_serial=1,5,300\n", "access_serial=1,0,300\n", "access_serial=1,1,301\n",
        "access_serial=1,1,38400\n", "access_serial=1,1\n", "access_serial=,1,300\n", "access_magnifier=1,2,7,0,0,9\n", "access_magnifier=1,2,7,0,0,51\n",
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        struct ciuki_settings s, ref; cfg_defaults(&s); cfg_defaults(&ref);
        assert(cfg_parse(&s, bad[i], strlen(bad[i])) == 1);
        assert(!memcmp(&s.access, &ref.access, sizeof(ref.access)));   /* the default stays */
    }
    /* Unknown access_ keys are kept like any other unknown key. */
    struct ciuki_settings s; cfg_defaults(&s);
    const char *text = "access_future=1\n";
    assert(!cfg_parse(&s, text, strlen(text)) && strstr(s.extra, "access_future=1"));
    char out[CFG_TEXT_MAX]; assert(cfg_format(&s, out, sizeof(out)) && strstr(out, "access_future=1\n"));
    /* Upper-case hex, CRLF lines and the last line wins. */
    cfg_defaults(&s);
    text = "access_sticky=1FF\r\naccess_sticky=105\r\n";
    assert(!cfg_parse(&s, text, strlen(text)) && s.access.sticky == 0x105);
    /* Win32 state bits (latched, locked) are not stored. */
    text = "access_sticky=ffffffff\n";
    cfg_defaults(&s);
    assert(!cfg_parse(&s, text, strlen(text)) && s.access.sticky == 0x1ff);   /* a DWORD: the state bits are masked off */
    text = "access_sticky=1000001ff\n";
    cfg_defaults(&s); assert(cfg_parse(&s, text, strlen(text)) == 1);   /* more than eight digits is refused */
    text = "access_sticky=ffff01ff\n";
    cfg_defaults(&s); assert(!cfg_parse(&s, text, strlen(text)) && s.access.sticky == 0x1ff);
}

static void timeout_dword_round_trip(void)
{
    static const uint32_t durations[]={0,1,500,59999,60000,3600001,7200500,UINT32_MAX};
    for (unsigned i=0;i<sizeof(durations)/sizeof(*durations);i++) for (unsigned flags=0;flags<=3;flags++) {
        struct ciuki_settings s,t; cfg_defaults(&s); cfg_defaults(&t);
        s.access.timeout=flags; s.access.timeout_ms=durations[i];
        char text[CFG_TEXT_MAX]; size_t n=cfg_format(&s,text,sizeof(text));
        assert(n && !cfg_parse(&t,text,n));
        assert(t.access.timeout==flags && t.access.timeout_ms==durations[i]);
        struct acw_settings w={.access=s.access,.dpi=96},back={.access=t.access,.dpi=96};
        back.access.timeout=flags^3u; back.access.timeout_ms=123;
        n=acw_format(&w,text,sizeof(text)); assert(n && !acw_parse(&back,text,n));
        assert(back.access.timeout==flags && back.access.timeout_ms==durations[i]);
    }
    struct ciuki_settings s; cfg_defaults(&s);
    const char *bad="access_timeout_ms=4294967296\n";
    assert(cfg_parse(&s,bad,strlen(bad))==1);
    puts("PASS fx-rfix-gaps timeout flags and exact DWORD milliseconds in desktop.cfg and .acw");
}

static void shared_palette_tables(void)
{
    /* Full tables are independently checked against retained upstream INF and
     * metric records by test_classic_schemes. Here exercise the native path. */
    assert(HC_COUNT==12);
    for(unsigned k=0;k<HC_COUNT;k++) {
        const struct desk_theme *t=desk_theme_named(acc_high_contrast_names[k]);
        const uint32_t *e=classic_schemes[hc_palettes[k].classic].colour;
        assert(t->window==e[5] && t->ink==e[8] && t->gray==e[17]);
        assert(t->select==e[13] && t->select_ink==e[14] && t->accent==e[26]);
        for(int c=0;c<29;c++) assert(hc_colour(k,c)==e[c]);
        struct appearance appearance; ap_default(&appearance,0); appearance.dpi=120;
        struct appearance original=appearance;
        assert(!desk_theme_use(t->name)); desk_appearance_apply(&appearance);
        assert(!memcmp(&original,&appearance,sizeof(original)));
        assert(desk_appearance.dpi==120);
        assert(desk_metric(AP_SCROLLBAR,0)==ap_scale(&appearance,classic_schemes[hc_palettes[k].classic].size[1]));
        for(int c=0;c<29;c++) assert(ap_colour(&desk_appearance,c)==e[c]);
        assert(desk_appearance.item[AP_MENU].colour==e[4] && desk_appearance.item[AP_MENU].text==e[7]);
        struct desk_theme storage; const struct desk_theme *old=desk_theme_role(&storage,AP_MESSAGE);
        assert(desk_theme->ink==e[18] && desk_theme->window==e[15]); desk_theme=old;
        desk_appearance_apply(&appearance); assert(desk_theme->select==e[13]);
        struct ciuki_settings saved,restored; cfg_defaults(&saved); cfg_defaults(&restored);
        saved.access.contrast|=ACC_ON; strcpy(saved.access.scheme,t->name);
        char text[CFG_TEXT_MAX],name[ACC_SCHEME_MAX]; size_t n=cfg_format(&saved,text,sizeof(text));
        assert(n && !cfg_parse(&restored,text,n));
        assert(!strcmp(restored.access.scheme,t->name));
        assert(!desk_settings_theme(text,n,name,sizeof(name)) && !strcmp(name,t->name));
        assert(!cfg_scheme_use(&saved,t->name));
        for(int c=0;c<29;c++) assert(ap_colour(&saved.appearance,c)==e[c]);
    }
    assert(!desk_theme_use(DESK_THEME_DEFAULT));
    uint32_t flags=0; unsigned scheme=0;
    const char *file=" access_contrast \t= 7F,High Contrast White \r\naccess_contrast=7f,Bogus\naccess_contrast=1z,High Contrast Black\n";
    assert(hc_settings(file,(unsigned)strlen(file),&flags,&scheme) && flags==0x7f && scheme==1);
    char name[64];
    assert(!desk_settings_theme(file,strlen(file),name,sizeof(name)) && !strcmp(name,"High Contrast White"));
}

static void themes(void)
{
    assert(desk_theme_count() == 2 && CFG_THEMES == 2);   /* the schemes are not selectable themes */
    for (unsigned i = 0; acc_high_contrast_names[i]; i++) {
        const struct desk_theme *t = desk_theme_named(acc_high_contrast_names[i]);
        assert(t && !strcmp(t->name, acc_high_contrast_names[i]));
        /* "a high degree of contrast": body text 7:1, selection and captions 4.5:1, disabled text 3:1 (WCAG AAA/AA). */
        assert(contrast(t->ink, t->window) >= 700);
        assert(contrast(t->select_ink, t->select) >= 450);
        assert(contrast(t->title_text, t->title[0]) >= 450);
        /* Original disabled green on white is only 1.37:1: preserve source. */
        assert(contrast(t->gray, t->window) == (hc_colour(i,5)==0xffffff ? 137u : 1530u));
        assert(contrast(t->topbar_text, t->topbar) >= 700 && contrast(t->taskbar_text, t->taskbar) >= 700);
        assert(t->frame==hc_colour(i,10));
        assert(t->radius == 0 && t->shadow_size == 0 && t->title_style == DESK_TITLE_FLAT);
    }
    /* A scheme is selected by name, and only the high-contrast line can name it. */
    assert(!desk_theme_use("High Contrast White") && !strcmp(desk_theme->name, "High Contrast White"));
    assert(!desk_theme_use("ciuki blue"));
    struct ciuki_settings s; cfg_defaults(&s);
    const char *line = "theme=High Contrast Black\n";
    assert(cfg_parse(&s, line, strlen(line)) == 1 && !strcmp(s.theme, DESK_THEME_DEFAULT));
    char name[32];
    const char *file = "theme=Platinum\naccess_contrast=7f,High Contrast White\n";
    assert(!desk_settings_theme(file, strlen(file), name, sizeof(name)) && !strcmp(name, "High Contrast White"));
    file = "theme=Platinum\naccess_contrast=7e,High Contrast White\n";   /* off */
    assert(!desk_settings_theme(file, strlen(file), name, sizeof(name)) && !strcmp(name, "Platinum"));
    file = "access_contrast=7f,High Contrast #1\naccess_contrast=7e,High Contrast #1\ntheme=Platinum\n";   /* the last valid line wins */
    assert(!desk_settings_theme(file, strlen(file), name, sizeof(name)) && !strcmp(name, "Platinum"));
    file = "access_contrast=7F,High Contrast Black\r\n";
    assert(!desk_settings_theme(file, strlen(file), name, sizeof(name)) && !strcmp(name, "High Contrast Black"));
    file = "access_contrast=7f,Bogus\n";   /* an unknown scheme is ignored */
    assert(desk_settings_theme(file, strlen(file), name, sizeof(name)) == -1);
    file = "access_contrast=1,\n";
    assert(desk_settings_theme(file, strlen(file), name, sizeof(name)) == -1);
    file = "access_contrast=zz1,High Contrast Black\n";
    assert(desk_settings_theme(file, strlen(file), name, sizeof(name)) == -1);
    /* What cfg_format writes is what the theme engine reads. */
    cfg_defaults(&s); s.access.contrast |= ACC_ON; strcpy(s.access.scheme, "High Contrast #2");
    char text[CFG_TEXT_MAX]; size_t n = cfg_format(&s, text, sizeof(text));
    assert(n && !desk_settings_theme(text, n, name, sizeof(name)) && !strcmp(name, "High Contrast #2"));
}

/* fx-bc-acc1 AC-7: the Accessibility Wizard settings file round trips, and anything else is refused whole. */
static void wizard_files(void)
{
    struct ciuki_settings s; cfg_defaults(&s);
    struct acw_settings w = { .access = s.access, .dpi = 120, .mouse_swap = 1 };
    w.access.sticky |= ACC_ON; w.access.mouse |= ACC_ON; w.access.contrast |= ACC_ON; w.access.show_sounds = 1;
    snprintf(w.access.scheme, sizeof(w.access.scheme), "%s", "High Contrast White (large)");
    w.access.serial = ACC_AVAILABLE | ACC_ON; w.access.serial_port = 2; w.access.serial_baud = 9600;
    char text[ACW_FILE_MAX]; size_t n = acw_format(&w, text, sizeof(text));
    assert(n && !strncmp(text, ACW_HEADER "\nversion=1\n", strlen(ACW_HEADER) + 11) && strstr(text, "\ntext_dpi=120\nmouse_swap=1\n"));
    struct acw_settings back = { .access = s.access, .dpi = 96 };
    assert(!acw_parse(&back, text, n));
    assert(!memcmp(&back.access, &w.access, sizeof(w.access)) && back.dpi == 120 && back.mouse_swap == 1);
    /* CRLF line ends (a file edited on another system) read the same. */
    char crlf[ACW_FILE_MAX * 2]; size_t m = 0;
    for (size_t i = 0; i < n; i++) { if (text[i] == '\n') crlf[m++] = '\r'; crlf[m++] = text[i]; }
    struct acw_settings again = { .access = s.access, .dpi = 96 };
    assert(!acw_parse(&again, crlf, m) && !memcmp(&again, &back, sizeof(again)));
    /* All or nothing: the output is untouched when any line is wrong. */
    static const char *const bad[] = {
        "version=1\naccess_sticky=1\n",                                   /* no header */
        ACW_HEADER "\naccess_sticky=1\n",                                 /* no version */
        ACW_HEADER "\nversion=2\n",                                       /* unknown version */
        ACW_HEADER "\nversion=1\ntext_dpi=100\n",                         /* not a wizard text size */
        ACW_HEADER "\nversion=1\naccess_mouse=1,5,1000,1\n",              /* speed below the Win32 range */
        ACW_HEADER "\nversion=1\nwallpaper=/x.bmp\n",                     /* not an accessibility setting */
        ACW_HEADER "\nversion=1\naccess_contrast=1,No Such Scheme\n",     /* unknown scheme */
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        struct acw_settings keep = back;
        assert(acw_parse(&keep, bad[i], strlen(bad[i])) == -EINVAL && !memcmp(&keep, &back, sizeof(keep)));
    }
    char big[ACW_FILE_MAX + 2]; memset(big, '#', sizeof(big));
    assert(acw_parse(&back, big, sizeof(big)) == -EFBIG);
    assert(acw_format(&w, text, 64) == 0);   /* a short buffer writes nothing usable */
}
int main(void)
{
    timeout_dword_round_trip();
    defaults_and_round_trip();
    wizard_files();
    rejected_values();
    shared_palette_tables();
    themes();
    puts("PASS g25 settings: access_* keys round trip, rejections, Win32 state bits, high-contrast schemes and their contrast");
    return 0;
}
