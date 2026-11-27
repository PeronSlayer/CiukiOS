/* fx-l10n (lane desktop): the LOGON_UI screens (apps/logon/ui.c) rendered
 * in the session language for review: Welcome, the password and typed-name
 * views, the locked screen, the Ctrl+Alt+Del menu, Turn off computer, the
 * power and "safe to turn off" screens, logon unavailable, Safe Mode.
 * Usage: logon_render <out-dir>. A scripted LOGON answers UI_STATE and the
 * account list only. Host review fixture. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "ui.h"
#include "../../../apps/desktop/theme.h"
#include "../../../sdk/libciuki/intl_runtime.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct lgn_state script;
static uint64_t now;
static uint64_t host_now(void *ctx) { (void)ctx; return now; }
static void put32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static int host_call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap, size_t *used, int *status)
{
    (void)ctx; (void)body; (void)n; *used = 0; *status = 0;
    if (service == LGN_SERVICE_AUTH) {
        static const char *const names[] = {"CiukiUser", "Alberto", "Guest"};
        uint8_t *r = reply; size_t need = 16 + 144 * 3; assert(cap >= need);
        memset(r, 0, need); put32(r, 1); put32(r + 4, 3); put32(r + 8, 7);
        for (unsigned i = 0; i < 3; i++) { put32(r + 16 + 144 * i, 1000 + i); put32(r + 16 + 144 * i + 8, 1); strcpy((char *)r + 16 + 144 * i + 16, names[i]); }
        *used = need; return 0;
    }
    if (op == LGN_OP_UI_STATE) {
        script.generation++;
        assert(!lgn_state_encode(&script, reply, cap)); *used = LGN_UI_STATE_BYTES; return 0;
    }
    return -EIO;
}
static void host_log(void *ctx, const char *line) { (void)ctx; (void)line; }
static const struct lui_host host = {NULL, host_now, host_call, host_log, NULL, NULL, NULL};
static uint32_t pixels[LUI_W * LUI_H];
static struct lui ui;
static const char *out;
static uint32_t readonly_message;
static uint32_t notice_message; /* fx-sessionr3: a one-shot Welcome notice */

/* fx-sessionr3 H: the language the runner expects (CIUKI_L10N_EXPECT=en|it). */
static int expect_italian(void)
{
    const char *e=getenv("CIUKI_L10N_EXPECT");
    assert(e && (!strcmp(e,"en") || !strcmp(e,"it")));
    return !strcmp(e,"it");
}
static void show(const char *name, uint32_t mode, uint32_t flags, int view)
{
    memset(&script, 0, sizeof(script));
    script.mode = mode; script.flags = flags; script.session = mode == LGN_MODE_WELCOME ? 0 : 3; script.console = 1;
    script.message = readonly_message ? readonly_message : notice_message;
    script.owner_uid = 1001; strcpy(script.owner_name, "Alberto");
    lui_init(&ui, &host, NULL, 0);
    now += 5000; lui_tick(&ui);
    if (readonly_message) {
        /* LC_MESSAGES=it with a missing catalogue intentionally falls back
         * to English: the runner names the expected language. */
        int translated=expect_italian();
        const char *phrase=translated ? "C: è in sola lettura" : "C: is read-only";
        if (!strstr(ui.status,phrase) || !strstr(ui.status,"ScanDisk"))
            fprintf(stderr,"read-only message=%u language=%s status=%s\n",readonly_message,ciuki_intl_language_code(),ui.status);
        assert(strstr(ui.status,phrase) && strstr(ui.status,"ScanDisk"));
    }
    if (notice_message == LGN_MSG_RESTART_REQUIRED) {
        int translated=expect_italian();
        if (!strstr(ui.status,translated ? "Riavviare il computer" : "Restart the computer"))
            fprintf(stderr,"restart-required language=%s status=%s\n",ciuki_intl_language_code(),ui.status);
        assert(strstr(ui.status,translated ? "Riavviare il computer prima di accedere di nuovo" :
                                             "Restart the computer before logging on again"));
    }
    if (view >= 0) { ui.view = (enum lui_view)view; if (view == LUI_VIEW_PASSWORD) ui.selected = 1; }
    struct du_canvas c = {pixels, LUI_W, LUI_H, {0, 0, LUI_W, LUI_H}};
    lui_paint(&ui, &c);
    char path[1024]; snprintf(path, sizeof(path), "%s/%s.xrgb", out, name);
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fwrite(pixels, 4, (size_t)LUI_W * LUI_H, f) == (size_t)LUI_W * LUI_H); fclose(f);
}

int main(int argc, char **argv)
{
    assert(argc == 2); out = argv[1];
    show("welcome", LGN_MODE_WELCOME, 0, -1);
    show("welcome-password", LGN_MODE_WELCOME, 0, LUI_VIEW_PASSWORD);
    show("welcome-typed", LGN_MODE_WELCOME, 0, LUI_VIEW_TYPED);
    show("welcome-power", LGN_MODE_WELCOME, 0, LUI_VIEW_CONFIRM_POWER);
    show("locked", LGN_MODE_LOCKED, LGN_STATE_SESSION, -1);
    show("locked-override", LGN_MODE_LOCKED, LGN_STATE_SESSION, LUI_VIEW_OVERRIDE);
    show("security", LGN_MODE_SECURITY, LGN_STATE_SESSION, -1);
    show("security-logoff", LGN_MODE_SECURITY, LGN_STATE_SESSION, LUI_VIEW_CONFIRM_LOGOFF);
    show("security-power", LGN_MODE_SECURITY, LGN_STATE_SESSION, LUI_VIEW_CONFIRM_POWER);
    show("loading", LGN_MODE_LOADING, 0, -1);
    show("ending", LGN_MODE_ENDING, 0, -1);
    show("power", LGN_MODE_POWER, 0, -1);
    show("power-stopped", LGN_MODE_POWER, LGN_STATE_POWER_STOPPED, -1);
    show("unavailable", LGN_MODE_UNAVAILABLE, 0, -1);
    show("safe-mode", LGN_MODE_WELCOME, LGN_STATE_SAFE, -1);
    for (uint32_t message=LGN_MSG_RO_DISK;message<=LGN_MSG_RO_IO;message++) {
        char name[40]; snprintf(name,sizeof(name),"welcome-readonly-%u",message);
        readonly_message=message; show(name,LGN_MODE_WELCOME,0,-1);
    }
    readonly_message=0; notice_message=LGN_MSG_RESTART_REQUIRED;   /* fx-sessionr3 */
    show("welcome-restart-required",LGN_MODE_WELCOME,0,-1);
    notice_message=0;
    printf("PASS logon screens rendered (%s)\n", ciuki_intl_language_code());
    return 0;
}
