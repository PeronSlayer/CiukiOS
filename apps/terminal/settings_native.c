/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the CiukiOS providers of settings.c (not linked by host
 * tests).
 *   console           system call 101 QUERY_SELF and REMOTE_SESSION_QUERY (21):
 *                     this user and the user of the ACTIVE console session
 *   bridge            one CSC1 exchange (lgn_client_call) on service 7,
 *                     CIUKI_SECURITY_SERVICE_DESKTOP: the kernel connects this
 *                     REMOTE session to the console session of the same user
 *   profile_settings  CIUKI_PROFILE_SETTINGS, the user's own desktop.cfg as the
 *                     kernel generates it for the session (personal_dir.h)
 *   read/write        cfg_read_at / cfg_write_at (settings_io.c, the durable
 *                     writer the Control Panel and Setup use)
 *   sounds            sound_load_at / sound_save_at / sound_scheme_in, the
 *                     Control Panel's Sounds storage (sound_storage.c) */
#include "settings.h"
#include "../desktop/console_bridge.h"
#include "../desktop/settings_io.h"
#include "../desktop/sound_storage.h"
#include "../desktop/sounds.h"
#include "../logon/sys_ciuki.h"
#include <ciuki/registry.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static int console(void *ctx, struct term_console_state *c)
{
    (void)ctx;
    const struct lgn_client_sys *sys = &lgn_client_ciuki;
    struct ciuki_security_args a; struct ciuki_credential self;
    memset(&a, 0, sizeof(a)); memset(&self, 0, sizeof(self));
    a.version = 1; a.size = 64; a.operation = CIUKI_SECURITY_QUERY_SELF;
    int e = sys->security(sys->ctx, &a, NULL, 0, &self, sizeof(self));
    if (e) return e;
    c->self_uid = self.uid;
    struct ciuki_security_remote r; memset(&r, 0, sizeof(r));
    memset(&a, 0, sizeof(a)); a.version = 1; a.size = 64; a.operation = CIUKI_SECURITY_REMOTE_SESSION_QUERY;
    r.version = 1; r.size = sizeof(r);
    e = sys->security(sys->ctx, &a, NULL, 0, &r, sizeof(r));
    if (!e) { c->console_session_id = r.console_session_id; c->console_uid = r.console_uid; c->console_state = r.console_state; return 0; }
    /* A kernel without the query: a process of the console session itself
     * (the interactive credential) knows its own session. */
    if ((self.flags & CIUKI_CRED_INTERACTIVE) && self.session_id) { c->console_session_id = self.session_id; c->console_uid = self.uid; return 0; }
    return e;
}
static int bridge(void *ctx, uint32_t session, const struct desk_bridge_request *q, struct desk_bridge_reply *r)
{
    (void)ctx; (void)session;   /* the kernel picks the console session of this user (CONNECT has no session) */
    struct lgn_client link;
    lgn_client_init(&link, &lgn_client_ciuki, CIUKI_SECURITY_SERVICE_DESKTOP, CIUKI_SECURITY_ROLE_DESKTOP);
    size_t used = 0; int status = 0;
    int e = lgn_client_call(&link, q->op, 0, q, sizeof(*q), r, sizeof(*r), &used, &status, DESK_BRIDGE_TIMEOUT_MS);
    lgn_client_close(&link);
    if (e) return e;
    if (status) return status;
    return used == sizeof(*r) ? 0 : -EIO;
}
static const char *profile_settings(void *ctx)
{
    (void)ctx;
    static const char *const names[] = {"CIUKI_PROFILE_SETTINGS", "CIUKI_SETTINGS"};
    for (unsigned i = 0; i < 2; i++) {
        const char *s = getenv(names[i]);
        if (s && s[0] == '/' && strlen(s) < 128 && !strstr(s, "/..")) return s;
    }
    return NULL;
}
static int read_file(void *ctx, const char *path, char *out, size_t cap, size_t *length)
{
    (void)ctx;
    int e = cfg_read_at(path, out, cap, length);
    return e ? -e : 0;
}
static int write_file(void *ctx, const char *path, const char *text, size_t length)
{
    (void)ctx;
    size_t n = strlen(path);
    char *temporary = malloc(n + 8);
    if (!temporary) return -ENOMEM;
    memcpy(temporary, path, n); memcpy(temporary + n, ".new", 5);
    int e = cfg_write_at(path, temporary, text, length);
    free(temporary);
    return e ? -e : 0;
}
static int sounds(void *ctx, int operation, const char *name, struct sound_scheme *s)
{
    (void)ctx;
    errno = 0;
    if (operation == TERM_SOUNDS_LOAD) return sound_load_at(s, SOUND_CFG, SOUND_LEGACY_CFG, REG_DIRECTORY) ? -(errno ? errno : EIO) : 0;
    if (operation == TERM_SOUNDS_SAVE) return sound_save_at(s, REG_DIRECTORY) ? -(errno ? errno : EIO) : 0;
    char user[300];
    int r = sound_scheme_in(sound_scheme_user_directory(user, sizeof(user)), SOUND_SCHEMES_DIR, SOUND_SCHEME_LOAD, name, s);
    return r;
}
static const struct term_settings_host provider = {NULL, console, bridge, profile_settings, read_file, write_file, sounds};
void term_settings_providers(struct term_host *h)
{
    h->settings = &provider;
}
