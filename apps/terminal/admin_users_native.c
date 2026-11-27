/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: the CiukiOS providers of admin_users.c (not linked by
 * host tests). Each one is the graphical tool's own code; only the thin
 * process glue the tool keeps static is repeated here, call for call:
 *   accounts      cpa_execute over the LOGON CSC1 link to ACCOUNTS
 *                 (apps/desktop/account_picture_query.c's transport)
 *   share_*       ns_load/ns_save/ns_config_valid/ns_lm_hash/ns_defaults of
 *                 NS_CONFIG (apps/netshare/ui.c, the Sharing window)
 *   provider      cp_provider_run on NS_CONFIG (apps/control/main.c
 *                 provider worker, the Network applet)
 *   programs_*    cp_program_inventory_load/cp_program_page and
 *                 cp_program_remove_begin/finish with the Control Panel's
 *                 store callbacks (apps/control/main.c: the Win32 uninstall
 *                 registry through win32_registry.c, the bundled games and
 *                 the DOS Box titles through call CIUKI_DOSVM_*); icon
 *                 positions of removed shortcuts are left to the desktop
 *   components    cp_components_list/cp_components_change with
 *                 setup_io.inc's store (SYSTEM component job, CD search)
 *   startup_disk  setup_io.inc's startup_disk_work (MEDIA_FLOPPY_*)
 *   schedule_*    Scheduled Tasks' file (schedtask_main.c load/save on
 *                 ss_session_path) and apps/systools/sched.c
 * A Win32 program's own uninstaller is a windowed Windows program: it needs
 * the console desktop (the console bridge, settings.c), so a session without
 * one (an SSH REMOTE session, SYSTEM) answers ENOTSUP for it (registry_run
 * below). fx-sshchk: the weak ciuki_win32_shell_launch_wait never decided
 * this: both programs link win32_launch.c (STARTUP), whose definition
 * started the uninstaller's helper with no window station to show it. */
#include "terminal.h"
#include "admin_users.h"
#include "../control/programs.h"
#include "../control/startup_disk.h"
#include "../desktop/win32_adapter.h"
#include "../desktop/profile.h"
#include "../systools/schedule_path.h"
#include "../logon/logon_proto.h"
#include "../logon/sys_ciuki.h"
#include "../../sdk/libreg/transport.h"
#include "../../sdk/sysroot-overlay/include/ciuki/dosvm.h"
#include "../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include <ciuki/media.h>
#include <ciuki/proc.h>
#include <ciuki/runtime.h>
#include <ciuki/recovery.h>
#include <ciuki/security.h>
#include <ciuki/storage.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

/* ---- ACCOUNTS ---- */
static struct lgn_client accounts_link;
static int accounts_call(void *ctx, uint32_t op, uint64_t generation, const void *body, size_t n, void *reply, size_t cap, size_t *used, int *status)
{
    (void)ctx;
    if (!accounts_link.sys) lgn_client_init(&accounts_link, &lgn_client_ciuki, CIUKI_SECURITY_SERVICE_ACCOUNTS, CIUKI_SECURITY_ROLE_ACCOUNT);
    return lgn_client_call(&accounts_link, op, generation, body, n, reply, cap, used, status, 15000);
}
static int accounts_self(void *ctx, uint32_t *uid, uint32_t groups[8], unsigned *count)
{
    (void)ctx;
    struct ciuki_security_args a = {.version = 1, .size = 64, .operation = CIUKI_SECURITY_QUERY_SELF};
    struct ciuki_credential c; memset(&c, 0, sizeof(c));
    int e = lgn_client_ciuki.security(lgn_client_ciuki.ctx, &a, NULL, 0, &c, sizeof(c));
    if (e) return e < 0 ? e : -EIO;
    *uid = c.uid; *count = c.group_count > 8 ? 8 : c.group_count;
    for (unsigned i = 0; i < *count; i++) groups[i] = c.groups[i];
    return 0;
}
static void accounts_pause(void *ctx, unsigned ms)
{ (void)ctx; (void)lgn_client_ciuki.wait(lgn_client_ciuki.ctx, -1, ms); }
static const struct cpa_transport accounts_transport = {NULL, accounts_call, accounts_self, accounts_pause};
static int accounts(void *ctx, struct cpa_request *q, struct cpa_view *v)
{ (void)ctx; return cpa_execute(&accounts_transport, q, v); }

/* ---- Sharing ---- */
static int share_load(void *ctx, struct ns_config *c) { (void)ctx; return ns_load(NS_CONFIG, c) ? -errno : 0; }
static int share_save(void *ctx, struct ns_config *c) { (void)ctx; return ns_save(NS_CONFIG, c) ? -errno : 0; }
static int lm_hash(const char *password, uint8_t hash[16]) { return ns_lm_hash(password, hash) ? -errno : 0; }
static int provider(void *ctx, struct cp_provider_request *q, struct cp_provider_view *v)
{ (void)ctx; return cp_provider_run(NS_CONFIG, q, v); }

/* ---- Win32 registry for the uninstall list (win32_registry.c) ---- */
static struct reg_remote registry_broker = {.fd = -1};
static pthread_mutex_t rpc_lock = PTHREAD_MUTEX_INITIALIZER;
/* The registry operations go to the SYSTEM registry broker, as the
 * desktop's own exchange sends them (win32_native.c); a session without the
 * window server has nothing else to ask. These three are weak: when the
 * terminal also links the desktop's Win32 adapters (win32_native.c,
 * win32_launch.c: admin_system.c's STARTUP), their definitions are used. */
__attribute__((weak)) uint32_t desk_w32_exchange(const void *input, uint32_t n, void *output, uint32_t cap, uint32_t *used)
{
    if (!input || !output || !used || n > W32R_MAX || n < sizeof(struct w32r_request) + 2) return 87;
    *used = 0;
    const struct w32r_request *request = input;
    if (request->op > W32R_FLUSH && request->op != W32R_COMPAT) return 1062;   /* ERROR_SERVICE_NOT_ACTIVE */
    pthread_mutex_lock(&rpc_lock);
    size_t count = 0; int e = reg_remote_win32(&registry_broker, input, n, output, cap, &count);
    uint32_t result = e ? (errno == EACCES || errno == EPERM ? 5 : errno == ENOMEM ? 8 : errno == EINVAL ? 87 : 1062) : 0;
    if (!e) *used = (uint32_t)count;
    pthread_mutex_unlock(&rpc_lock);
    return result;
}
/* win32_launch.c's mapping (C: is the root, other drives /mnt/<letter>). */
__attribute__((weak)) int desk_w32_native_path(const char *path, char *out, size_t cap)
{
    if (!path || !out || !cap) return -EINVAL;
    unsigned skip = 0;
    if (path[0] && path[0] != '/' && path[1] == ':' && (path[2] == '/' || path[2] == '\\')) {
        if (!((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))) return -EINVAL;
        if (path[0] != 'C' && path[0] != 'c') {
            int n = snprintf(out, cap, "/mnt/%c%s", path[0] | 32, path + 2);
            if (n < 0 || (size_t)n >= cap) return -ENAMETOOLONG;
            for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
            return 0;
        }
        skip = 2;
    } else if (path[0] != '/') return -EINVAL;
    size_t n = strlen(path + skip);
    if (n >= cap) return -ENAMETOOLONG;
    for (size_t i = 0; i <= n; i++) out[i] = path[i + skip] == '\\' ? '/' : path[i + skip];
    return 0;
}
__attribute__((weak)) int ciuki_win32_shell_launch_wait(const struct desk_launch_record *record) { (void)record; return -ENOTSUP; }

/* ---- Add/Remove Programs store (apps/control/main.c callbacks) ---- */
static int registry_page(void *ctx, struct desk_uninstall_entry *out, unsigned cap, const struct desk_uninstall_entry *after)
{ (void)ctx; return ciuki_win32_uninstall_page(out, cap, after); }
static int registry_manageable(void *ctx, const char *key) { (void)ctx; return ciuki_win32_uninstall_manageable(key); }
static int registry_forget(void *ctx, const char *key) { (void)ctx; return ciuki_win32_uninstall_forget(key); }
/* fx-sshchk decision 5: the same ARPCache size cache as the Control Panel. */
static int size_cache_get(void *ctx, const char *key, int64_t stamp, uint64_t *bytes) { (void)ctx; return ciuki_win32_arp_cache_get(key, stamp, bytes); }
static void size_cache_put(void *ctx, const char *key, int64_t stamp, uint64_t bytes) { (void)ctx; (void)ciuki_win32_arp_cache_put(key, stamp, bytes); }
static int registry_list(void *ctx, struct desk_uninstall_entry *out, unsigned cap) { (void)ctx; return ciuki_win32_uninstall_list(out, cap); }
static int registry_check(void *ctx, const char *key) { (void)ctx; return ciuki_win32_uninstall_registered(key); }
/* A member of an interactive (console) logon session: its Windows programs
 * have a desktop to show their windows on (CIUKI_CRED_INTERACTIVE; a REMOTE
 * session's credential never carries it, ssh-admin.md 5.2). */
static int interactive_session(void)
{
    struct ciuki_credential c; memset(&c, 0, sizeof(c));
    return !ciuki_security_self(&c) && c.session_id && (c.flags & CIUKI_CRED_INTERACTIVE);
}
static int registry_run(void *ctx, const char *key) { (void)ctx; return interactive_session() ? ciuki_win32_uninstall_run(key) : -ENOTSUP; }
static void settle_pause(void *ctx) { (void)ctx; struct timespec t = {.tv_sec = 0, .tv_nsec = 250000000}; while (nanosleep(&t, &t) && errno == EINTR) {} }
static int game_program(void *ctx, unsigned game, int remove, uint32_t *size)
{
    for (unsigned attempt = 0;; attempt++) {
        struct ciuki_dosvm_command c = {.version = CIUKI_DOSVM_VERSION, .size = sizeof(c)};
        c.launch.game = game;
        if (!ciuki_dosvm(remove ? CIUKI_DOSVM_GAME_REMOVE : CIUKI_DOSVM_GAME_QUERY, &c)) { *size = c.changed; return (int)c.state; }
        int error = errno;
        if (remove || error != EBUSY || attempt == 19) return -error;
        settle_pause(ctx);
    }
}
static void program_log(void *ctx, const char *line)
{
    (void)ctx;
    size_t n = strlen(line); if (n && line[n - 1] == '\n') n--;
    (void)ciuki_syscall(CIUKI_SYS_DEBUG_WRITE, (uint32_t)(uintptr_t)line, (uint32_t)(n > CIUKI_DEBUG_WRITE_MAX ? CIUKI_DEBUG_WRITE_MAX : n), 0, 0, 0, 0);
}
static int unregister_game(void *ctx, unsigned game)
{
    (void)ctx;
    const char *package = cp_program_package(game); if (!package) return -EINVAL;
    struct reg_root *root = reg_open_root("Programs");
    if (!root) return errno == ENOENT ? 0 : -errno;
    char key[96]; snprintf(key, sizeof(key), "Programs\\BundledGames\\%s", package);
    int e = 0;
    for (unsigned attempt = 0; attempt < 3; attempt++) { e = reg_delete(root, key, NULL) ? -errno : 0; if (e != -EAGAIN) break; }
    reg_close_root(root);
    return e == -ENOENT ? 0 : e;
}
static uint64_t process_epoch(void *ctx)
{
    (void)ctx;
    uint8_t buffer[CIUKI_PROC_LIST_MIN]; struct ciuki_proc_system sys;
    if (ciuki_proc_list(buffer, sizeof(buffer)) < 0) return 0;
    memcpy(&sys, buffer, sizeof(sys)); return sys.version == CIUKI_PROC_VERSION ? sys.total_ticks : 0;
}
static int process_newer(void *ctx, uint64_t epoch)
{
    (void)ctx;
    if (!epoch) return 0;
    size_t bytes = sizeof(struct ciuki_proc_system) + CIUKI_PROCESS_MAX * sizeof(struct ciuki_proc_record);
    uint8_t *buffer = malloc(bytes); if (!buffer) return -ENOMEM;
    int n = ciuki_proc_list(buffer, (uint32_t)bytes), live = n < 0 ? -errno : 0;
    for (int i = 0; i < n; i++) {
        struct ciuki_proc_record r; memcpy(&r, buffer + sizeof(struct ciuki_proc_system) + (size_t)i * sizeof(r), sizeof(r));
        if (r.version == CIUKI_PROC_VERSION && r.start_tick >= epoch && r.state != CIUKI_PROC_ZOMBIE && r.pid != (uint32_t)getpid()) live++;
    }
    free(buffer); return live;
}
static int dos_titles(void *ctx, char *text, unsigned cap)
{
    (void)ctx; if (!text || cap < 16) return -EINVAL;
    struct ciuki_dosvm_command c = {.version = CIUKI_DOSVM_VERSION, .size = sizeof(c)};
    c.text.buffer = (uint32_t)(uintptr_t)text; c.text.capacity = cap - 1u;
    if (ciuki_dosvm(CIUKI_DOSVM_TITLE_LIST, &c)) return -errno;
    text[c.changed < cap ? c.changed : cap - 1u] = 0;
    return (int)c.reason;
}
static int dos_page(void *ctx, char *text, unsigned cap, const char *after, unsigned *more)
{
    (void)ctx; if (!text || cap < 16 || !more || (after && strlen(after) >= 32)) return -EINVAL;
    struct ciuki_dosvm_command c = {.version = CIUKI_DOSVM_TITLE_PAGE_VERSION, .size = sizeof(c)};
    c.text.buffer = (uint32_t)(uintptr_t)text; c.text.capacity = cap - 1u;
    if (after) strcpy(c.name, after);
    if (ciuki_dosvm(CIUKI_DOSVM_TITLE_LIST, &c)) return -errno;
    if (c.changed >= cap) return -EIO; text[c.changed] = 0; *more = c.focused;
    return (int)c.reason;
}
static int dos_remove(void *ctx, const char *name, uint32_t *kib)
{
    (void)ctx; if (!name || strlen(name) >= sizeof(((struct ciuki_dosvm_command *)0)->name)) return -EINVAL;
    struct ciuki_dosvm_command c = {.version = CIUKI_DOSVM_VERSION, .size = sizeof(c)};
    memcpy(c.name, name, strlen(name) + 1);
    if (ciuki_dosvm(CIUKI_DOSVM_TITLE_REMOVE, &c)) return -errno;
    if (kib) *kib = c.changed;
    return 0;
}
static void program_store(struct cp_program_store *s)
{
    memset(s, 0, sizeof(*s));
    s->root = ""; s->registry_list = registry_list; s->registry_page = registry_page; s->registry_run = registry_run;
    s->registry_check = registry_check; s->registry_forget = registry_forget; s->registry_manageable = registry_manageable;
    s->game = game_program; s->unregister_game = unregister_game; s->epoch = process_epoch; s->newer = process_newer;
    s->pause = settle_pause; s->trace = program_log; s->log = program_log;
    s->dos_titles = dos_titles; s->dos_page = dos_page; s->dos_remove = dos_remove;
    s->size_cache_get = size_cache_get; s->size_cache_put = size_cache_put;
    s->profile = profile_root_path();
}
static int programs_registry_state;
static int programs_state(void *ctx) { (void)ctx; return programs_registry_state; }
static int programs_list(void *ctx, struct desk_uninstall_entry *out, unsigned cap, int *more)
{
    (void)ctx;
    struct cp_program_store s; program_store(&s);
    *more = 0;
    int loaded = cp_program_inventory_load(&s);
    int count = loaded < 0 && loaded != -ENOMEM ? loaded : cp_program_page(&s, out, cap, NULL);
    programs_registry_state = s.registry_state;
    if (count > 0 && out[count - 1].inventory_more) *more = 1;
    cp_program_inventory_release(&s);
    return count;
}
static int program_remove(void *ctx, const struct desk_uninstall_entry *e)
{
    (void)ctx;
    struct cp_program_store s; program_store(&s);
    int r = cp_program_remove_begin(&s, e);
    r = cp_program_remove_finish(&s, e, r);
    cp_program_record(&s, e, r);
    return r;
}

/* ---- Windows Setup and Startup Disk (setup_io.inc) ---- */
static int self_admin(void *ctx)
{
    (void)ctx;
    struct ciuki_credential c; memset(&c, 0, sizeof(c));
    struct ciuki_security_args a = {.version = 1, .size = 64, .operation = CIUKI_SECURITY_QUERY_SELF};
    if (lgn_client_ciuki.security(lgn_client_ciuki.ctx, &a, NULL, 0, &c, sizeof(c))) return 0;
    for (unsigned i = 0; i < c.group_count && i < 8; i++) if (c.groups[i] == CIUKI_GID_ADMINISTRATORS) return c.uid != CIUKI_UID_SYSTEM;
    return 0;
}
static int component_service(void *ctx, const char *id, const char *path, const char *source, int install)
{
    (void)ctx;
    struct ciuki_component_job r = {.version = CIUKI_COMPONENT_VERSION, .size = sizeof(r), .action = (unsigned)install};
    if (strlen(id) >= sizeof(r.component) || strlen(path) >= sizeof(r.path) || strlen(source) >= sizeof(r.source)) return -ENAMETOOLONG;
    strcpy(r.component, id); strcpy(r.path, path); strcpy(r.source, source);
    return ciuki_component_change(&r) ? -errno : 0;
}
static int component_cleanup(void *ctx, const char *path)
{
    (void)ctx;
    if (strncmp(path, "/Programs/", 10) && strcasecmp(path, "/WINDOWS/CDPLAYER.EXE") && strcasecmp(path, "/WINDOWS/DIALER.EXE")) return 0;
    struct cp_program_store s; program_store(&s);
    return cp_program_shortcuts(&s, path);
}
static int component_restored(void *ctx, const char *path)
{
    (void)ctx;
    struct cp_program_store s; program_store(&s);
    return cp_program_restore_shortcut(&s, path);
}
static int components(void *ctx, int action, const char *id, struct cp_component *rows, unsigned cap, int *change)
{
    char retry_path[512], cd[16] = "";
    int length = snprintf(retry_path, sizeof(retry_path), "%s.components", profile_settings());
    if (length < 0 || length >= (int)sizeof(retry_path)) return -ENAMETOOLONG;
    struct cp_component_store store = {.root = "", .ctx = ctx, .admin = self_admin, .retry_path = retry_path,
        .cleanup = component_cleanup, .restored = component_restored, .service = component_service};
    int media = open("/dev/media", O_RDONLY | O_CLOEXEC);
    if (media >= 0) {
        struct ciuki_media_state state = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(state)};
        if (!ciuki_devctl(media, MEDIA_GET_STATE, &state, sizeof(state)))
            for (unsigned d = 3; d < 26 && !cd[0]; d++) if (state.type[d] == CIUKI_MEDIA_OPTICAL) {
                char candidate[80]; snprintf(candidate, sizeof(candidate), "/mnt/%c/COMPONEN/SETUP.LST", 'a' + d);
                FILE *f = fopen(candidate, "rb");
                if (f) { fclose(f); snprintf(cd, sizeof(cd), "/mnt/%c", 'a' + d); store.cd = cd; }
            }
        close(media);
    }
    *change = action >= 0 ? cp_components_change(&store, id, action) : 0;
    return cp_components_list(&store, rows, cap);
}
static int startup_disk(void *ctx, unsigned drive)
{
    if (!self_admin(ctx)) return -EPERM;
    int fd = open("/dev/media", O_RDWR | O_CLOEXEC); if (fd < 0) return -errno;
    struct ciuki_media_remove load = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(load), .drive = drive};
    int error = ciuki_devctl(fd, MEDIA_FLOPPY_LOAD, &load, sizeof(load)) ? -errno : 0;
    struct ciuki_media_format format = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(format), .drive = drive};
    if (!error && ciuki_devctl(fd, MEDIA_GET_FORMAT, &format, sizeof(format))) error = -errno;
    uint8_t *image = NULL;
    if (!error) error = cp_startup_disk("/system/rescue", format.sectors, &image);
    if (!error) {
        struct ciuki_floppy_image request = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(request), .drive = drive,
            .generation = format.generation, .sectors = format.sectors, .buffer = (uint32_t)(uintptr_t)image};
        error = ciuki_devctl(fd, MEDIA_FLOPPY_WRITE, &request, sizeof(request)) ? -errno : 0;
    }
    free(image); close(fd);
    return error;
}

/* ---- Scheduled Tasks (schedtask_main.c load/save) ---- */
static int read_path(const char *path, char *text, size_t cap, size_t *length)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    size_t done = 0; int e = 0;
    while (done < cap) {
        ssize_t n = read(fd, text + done, cap - done);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { e = -errno; break; }
        if (!n) break;
        done += (size_t)n;
    }
    close(fd);
    if (e) return e;
    *length = done; return 0;
}
static int write_path(const char *path, const char *text, size_t length)
{
    char temp[336];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -errno;
    int e = 0; size_t done = 0;
    while (done < length) {
        ssize_t n = write(fd, text + done, length - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { e = n < 0 ? -errno : -EIO; break; }
        done += (size_t)n;
    }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e && rename(temp, path)) {
        e = -errno;
        if (e == -EEXIST && !unlink(path) && !rename(temp, path)) e = 0;
    }
    if (e) unlink(temp);
    return e;
}
static int schedule_load(void *ctx, char *text, size_t cap, size_t *length)
{
    (void)ctx;
    char path[320];
    return read_path(ss_session_path(path, sizeof(path)), text, cap, length);
}
static int schedule_save(void *ctx, const char *text, size_t length)
{
    (void)ctx;
    char path[320];
    return write_path(ss_session_path(path, sizeof(path)), text, length);
}
/* fx-schtasks round 2, SCHTASKS /RU: another user's Scheduled Tasks file, <profile root>/Settings/schedule.cfg (the directory
 * of the profile's desktop.cfg, desktop/personal_dir.h). The profile root comes from the ACCOUNTS service's PROFILE operation
 * (op 8, generation 0, a version 1 body naming the uid), which the service answers for an administrator caller only; the file
 * itself is then opened as this caller, so the kernel's access check decides again. */
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int user_settings_dir(void *ctx, uint32_t uid, char *out, size_t cap)
{
    uint8_t body[312], reply[272]; size_t used = 0; int status = 0;
    memset(body, 0, sizeof(body)); memset(reply, 0, sizeof(reply));
    body[0] = 1; for (unsigned i = 0; i < 4; i++) body[36 + i] = (uint8_t)(uid >> (8 * i));
    int e = accounts_call(ctx, 8, 0, body, sizeof(body), reply, sizeof(reply), &used, &status);
    if (e) return e < 0 ? e : -EIO;
    if (status) return status < 0 ? status : -status;
    if (used != sizeof(reply) || rd32(reply) != 1 || rd32(reply + 4) != sizeof(reply) || rd32(reply + 8) != uid || reply[32] != '/') return -EIO;
    const char *root = (const char *)reply + 32;
    size_t n = strnlen(root, 64);
    if (n == 64 || !n) return -EIO;
    const char *tail = profile_path_tail(root);
    if (!tail || *tail) return -EIO;                    /* exactly a profile root of either layout */
    int w = snprintf(out, cap, "%s/Settings", root);
    return w < 0 || (size_t)w >= cap ? -ENAMETOOLONG : 0;
}
static int schedule_load_user(void *ctx, uint32_t uid, char *text, size_t cap, size_t *length)
{
    char dir[96], path[128];
    int e = user_settings_dir(ctx, uid, dir, sizeof(dir));
    if (e) return e;
    snprintf(path, sizeof(path), "%s/schedule.cfg", dir);
    return read_path(path, text, cap, length);
}
static int schedule_save_user(void *ctx, uint32_t uid, const char *text, size_t length)
{
    char dir[96], path[128];
    int e = user_settings_dir(ctx, uid, dir, sizeof(dir));
    if (e) return e;
    if (mkdir(dir, 0700) && errno != EEXIST) return -errno;       /* a user who never logged on has no Settings folder yet */
    snprintf(path, sizeof(path), "%s/schedule.cfg", dir);
    return write_path(path, text, length);
}
static int64_t now_minutes(void *ctx)
{
    (void)ctx;
    time_t t = time(NULL); struct tm l;
    if (!localtime_r(&t, &l)) return (int64_t)t / 60;
    int64_t y = (int64_t)l.tm_year + 1900 - (l.tm_mon < 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (l.tm_mon < 2 ? l.tm_mon + 10 : l.tm_mon - 2) + 2) / 5 + l.tm_mday - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 1440 + l.tm_hour * 60 + l.tm_min;
}

static const struct term_users_host native = {
    .accounts = accounts, .name_trim = cpa_name_trim, .name_check = cpa_name_check,
    .share_load = share_load, .share_save = share_save, .share_valid = ns_config_valid, .share_defaults = ns_defaults,
    .lm_hash = lm_hash, .provider = provider,
    .programs_list = programs_list, .program_remove = program_remove, .programs_state = programs_state,
    .components = components, .startup_disk = startup_disk,
    .schedule_load = schedule_load, .schedule_save = schedule_save, .now_minutes = now_minutes,
    .schedule_load_user = schedule_load_user, .schedule_save_user = schedule_save_user, .boot_identity = st_boot_identity,
    .st_load = st_load, .st_save = st_save, .st_add = st_add, .st_remove = st_remove, .st_next = st_next, .st_minutes = st_minutes,
};
void term_users_providers(struct term_host *h)
{
    h->users = &native;
}
