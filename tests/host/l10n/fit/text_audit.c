/* fx-l10nfit: host recorder behind the CIUKI_TEXT_AUDIT hooks of
 * apps/desktop/theme.c and apps/libdeskui (draw.c, widgets.c).
 *
 * Production code calls ciuki_text_audit() only when it is compiled with
 * -DCIUKI_TEXT_AUDIT (host review harnesses); the guest never has the hook.
 * With CIUKI_TEXT_AUDIT=<file> in the environment every text run, every
 * ellipsis truncation and every control whose label is wider than its box is
 * appended to <file> as one tab-separated line:
 *   kind frame x y width height clip.x clip.y clip.w clip.h text
 * A "run" line (language environment and command line) starts each process
 * and a "frame <name>" line ends each frame: it is written when the harness
 * opens <name>.xrgb for writing (the link wraps fopen), so the existing
 * capture harnesses need no change.
 * kind: draw (a text run; y is the baseline, height the font line),
 *       ellipsis (width = pixels needed, clip.w = pixels available),
 *       box:<control> (width = pixels needed, clip.w = the control's width).
 * A kind ending in @<scope> is text shortened by design (DESK_TEXT_AUDIT_SCOPE).
 * tests/host/l10n/test_fit.py compares English and Italian.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void ciuki_text_audit(const char *kind, const char *text, size_t chars, int x, int y, int width, int height,
                      int cx, int cy, int cw, int ch);
void ciuki_text_audit_frame(const char *frame);
void ciuki_text_audit_canvas(const uint32_t *pixels, int width, int height);

const char *ciuki_text_audit_scope;
static FILE *audit_file;
static int audit_state;
static char audit_name[96] = "-";

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode);

static const char *audit_env(const char *name) { const char *v = getenv(name); return v && *v ? v : "-"; }

static FILE *audit_open(void)
{
    if (!audit_state) {
        const char *path = getenv("CIUKI_TEXT_AUDIT");
        audit_state = 1;
        char own[1024];
        if (path && *path && path[strlen(path) - 1] == '/') {      /* a directory: one log per process */
            snprintf(own, sizeof(own), "%s%ld.log", path, (long)getpid());
            path = own;
        }
        audit_file = path && *path ? __real_fopen(path, "a") : NULL;
        if (audit_file) {
            fprintf(audit_file, "run\t%s\t%s\t%s\t%s\t", audit_env("LC_ALL"), audit_env("LC_MESSAGES"), audit_env("CIUKI_LOCALE_DIR"),
                    audit_env("CIUKI_PROFILE_SETTINGS"));
            FILE *cmd = __real_fopen("/proc/self/cmdline", "rb");
            if (cmd) {
                for (int c; (c = fgetc(cmd)) != EOF;) fputc(c ? (c == '\t' || c == '\n' ? ' ' : c) : '\x1f', audit_file);
                fclose(cmd);
            }
            fputc('\n', audit_file);
        }
    }
    return audit_file;
}

/* CIUKI_TEXT_AUDIT_KEEP=<dir>: when the process ends, every frame it wrote is
 * copied there as <harness>__<frame>__<language>.xrgb for the review PNGs. */
static char kept[256][512];
static unsigned kept_count;
static void keep_frames(void)
{
    const char *dir = getenv("CIUKI_TEXT_AUDIT_KEEP"), *messages = audit_env("LC_MESSAGES");
    const char *language = !strncmp(messages, "it_IT.UTF-8", 11) ? "it" : !strcmp(audit_env("LC_ALL"), "C") ? "en" : NULL;
    char self[512] = "harness";
    FILE *cmd = __real_fopen("/proc/self/cmdline", "rb");
    if (cmd) { size_t n = fread(self, 1, sizeof(self) - 1, cmd); self[n] = 0; fclose(cmd); }
    const char *harness = strrchr(self, '/') ? strrchr(self, '/') + 1 : self;
    for (unsigned i = 0; dir && language && i < kept_count; i++) {
        const char *base = strrchr(kept[i], '/') ? strrchr(kept[i], '/') + 1 : kept[i];
        char out[1024]; snprintf(out, sizeof(out), "%s/%s__%.*s__%s.xrgb", dir, harness, (int)strlen(base) - 5, base, language);
        FILE *in = __real_fopen(kept[i], "rb"), *to = in ? __real_fopen(out, "wb") : NULL;
        static char block[65536];
        for (size_t n; to && (n = fread(block, 1, sizeof(block), in)) > 0;) fwrite(block, 1, n, to);
        if (to) fclose(to);
        if (in) fclose(in);
    }
}

/* Review snapshots: with CIUKI_TEXT_AUDIT_KEEP=<dir> every distinct window or
 * screen a harness renders (du_render, desk_redraw) is saved as
 * <harness>__s<nn>__<width>x<height>__<language>.xrgb, at most 24 per process. */
void ciuki_text_audit_canvas(const uint32_t *pixels, int width, int height)
{
    static uint64_t seen[24]; static unsigned count;
    const char *dir = getenv("CIUKI_TEXT_AUDIT_KEEP");
    if (!dir || !*dir || !pixels || width <= 0 || height <= 0 || count == 24) return;
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0, n = (size_t)width * (size_t)height; i < n; i++) { h ^= pixels[i] & 0xffffffu; h *= 1099511628211ull; }
    for (unsigned i = 0; i < count; i++) if (seen[i] == h) return;
    seen[count] = h;
    const char *messages = audit_env("LC_MESSAGES");
    const char *language = !strncmp(messages, "it_IT.UTF-8", 11) ? "it" : "en";
    char self[512] = "harness", out[1024];
    FILE *cmd = __real_fopen("/proc/self/cmdline", "rb");
    if (cmd) { size_t n = fread(self, 1, sizeof(self) - 1, cmd); self[n] = 0; fclose(cmd); }
    snprintf(out, sizeof(out), "%s/%s__s%02u__%dx%d__%s.xrgb", dir, strrchr(self, '/') ? strrchr(self, '/') + 1 : self, count++, width, height, language);
    FILE *to = __real_fopen(out, "wb");
    if (to) { fwrite(pixels, 4, (size_t)width * (size_t)height, to); fclose(to); }
}

#ifdef CIUKI_FIT_SOFT
/* Sweep builds only: while <CIUKI_FIT_FORCE_FILE> exists the process runs in
 * Italian whatever environment its test passed (line 1: the compiled locale
 * directory, line 2: the audit log or log directory, line 3: the snapshot
 * directory); <file>.en does the same for the English pass. */
__attribute__((constructor)) static void audit_force_language(void)
{
    FILE *f = __real_fopen(CIUKI_FIT_FORCE_FILE ".en", "r");
    int english = f != NULL;
    if (!f) f = __real_fopen(CIUKI_FIT_FORCE_FILE, "r");
    if (!f) return;
    char line[3][512] = {{0}};
    for (int i = 0; i < 3 && fgets(line[i], sizeof(line[i]), f); i++) line[i][strcspn(line[i], "\n")] = 0;
    fclose(f);
    unsetenv("LANG"); unsetenv("CIUKI_SETTINGS"); unsetenv("CIUKI_PROFILE_SETTINGS");
    if (english) { setenv("LC_ALL", "C", 1); unsetenv("LC_MESSAGES"); }
    else { unsetenv("LC_ALL"); setenv("LC_MESSAGES", "it_IT.UTF-8", 1); setenv("CIUKI_LOCALE_DIR", line[0], 1); }
    if (line[1][0]) setenv("CIUKI_TEXT_AUDIT", line[1], 1);
    if (line[2][0]) setenv("CIUKI_TEXT_AUDIT_KEEP", line[2], 1);
}
#endif

FILE *__wrap_fopen(const char *path, const char *mode)
{
    size_t n = path ? strlen(path) : 0;
    if (n > 5 && mode && mode[0] == 'w' && !strcmp(path + n - 5, ".xrgb")) {
        const char *base = strrchr(path, '/');
        char name[96];
        snprintf(name, sizeof(name), "%.*s", (int)(strlen(base ? base + 1 : path) - 5), base ? base + 1 : path);
        ciuki_text_audit_frame(name);
        if (getenv("CIUKI_TEXT_AUDIT_KEEP") && kept_count < 256 && n < sizeof(kept[0])) {
            unsigned k = 0;
            while (k < kept_count && strcmp(kept[k], path)) k++;
            if (k == kept_count) { if (!kept_count) atexit(keep_frames); snprintf(kept[kept_count++], sizeof(kept[0]), "%s", path); }
        }
    }
    return __real_fopen(path, mode);
}

void ciuki_text_audit_frame(const char *frame)
{
    snprintf(audit_name, sizeof(audit_name), "%s", frame && *frame ? frame : "-");
    FILE *f = audit_open();
    if (f) { fprintf(f, "frame\t%s\n", audit_name); fflush(f); }
}

void ciuki_text_audit(const char *kind, const char *text, size_t chars, int x, int y, int width, int height,
                      int cx, int cy, int cw, int ch)
{
    FILE *f = audit_open();
    if (!f || !text || !*text) return;
    fprintf(f, "%s%s%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t", kind, ciuki_text_audit_scope ? "@" : "", ciuki_text_audit_scope ? ciuki_text_audit_scope : "", audit_name, x, y, width, height, cx, cy, cw, ch);
    size_t n = 0;
    for (const unsigned char *s = (const unsigned char *)text; *s; s++) {
        if ((*s & 0xc0) != 0x80 && n++ >= chars) break;
        fputc(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s, f);
    }
    fputc('\n', f);
    fflush(f);
}
