/* fx-pointprint c28: the spooler's rendering of a GDI (EMF) job for a printer bound to an installed Windows 98 driver.
 *
 * Windows 98 spools the output of non-PostScript printers as enhanced metafiles which "the 32-bit printing subsystem
 * spooler interprets ... in a background thread and sends the information to the printer driver" (Windows 98 Resource
 * Kit, ch. 11, "Enhanced Metafile Spooling"). Here the worker (apps/printers/spool.c) hands the job's EMF to the
 * printer's installed driver generation:
 *  1. the generation the binding names is read back from the sealed driver store with pp_store_get, which revalidates its
 *     record, the exact file set, every byte against the manifest digests and the binary structure (the integrity of the
 *     copied files); the driver file must be a Win16 NE (Windows 9x printer drivers are 16-bit: the PE DDI host does not
 *     exist yet, ENOTSUP);
 *  2. the Win16 host is started on that driver file in the store (the kernel starts /System/Win16/win16host.exe for a
 *     Windows NE image, the image path staying the driver's) with the /PRINTDRIVER command tail of
 *     sdk/win16/host/main.c, the generation's files directory as the current directory so the driver's own libraries
 *     resolve first (the Windows 3.1 LoadLibrary search order), in the user's account like every other user process;
 *  3. its exit code says whether the driver closed the job; the device data it wrote is the job's rendered output, which
 *     the worker delivers to the port or the network queue as it delivers every rendered job. A failure, a crash or a
 *     render that does not finish in CP_RENDER_MS leaves no output (the job goes to Error, no partial data is sent).
 * SPDX-License-Identifier: MIT */
#include "internal.h"
#include "pointprint.h"
#include "pointprint_store.h"
#include "pointprint_package.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__CIUKIOS__)
#include <ciuki/spawn.h>
#endif
#define CP_RENDER_MS (10u * 60u * 1000u)
const char *cp_driver_store = "/System/PrintDrivers/store";
extern char **environ;
static int spawn_default(const char *path, char *const argv[], const char *cwd)
{
#if defined(__CIUKIOS__)
    int pid = (int)ciuki_spawn_cwd(path, argv, environ, NULL, 0, 0, cwd);
    return pid < 0 ? -1 : pid;
#else
    (void)path; (void)argv; (void)cwd; errno = ENOSYS; return -1;
#endif
}
int (*cp_render_spawn)(const char *path, char *const argv[], const char *cwd) = spawn_default;
static uint64_t now_ms(void *v)
{
    (void)v; struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static int no_poll(void *v) { (void)v; return 0; }
/* A command-line field: printable, no quote (it would end the quoted argument), bounded. */
static int field_ok(const char *s, size_t max)
{
    size_t n = 0;
    for (; s[n]; n++) if (n >= max || (unsigned char)s[n] < 32 || s[n] == '"') return 0;
    return n > 0;
}
/* The installed generation's Win16 driver: its file name, checked against the revalidated package. */
static int driver_file(const struct cp_binding *b, char name[PP_NAME])
{
    struct pp_store_ops ops = {NULL, now_ms, no_poll};
    struct pp_package *package = NULL;
    int e = pp_store_get(cp_driver_store, b->digest, &ops, &package);
    if (e) { errno = e < 0 ? -e : EIO; return -1; }
    struct pp_metadata *m = malloc(sizeof(*m)); struct pp_manifest *f = malloc(sizeof(*f));
    int r = -1;
    if (!m || !f) errno = ENOMEM;
    else if ((e = pp_package_records(package, m, f))) errno = e < 0 ? -e : EIO;
    else {
        unsigned i = 0;
        while (i < m->count && strcasecmp(m->files[i].name, m->driver)) i++;
        struct pp_binary_info info;
        if (i == m->count || !m->driver[0]) errno = ENOENT;
        else if ((e = pp_package_binary(package, i, &info))) errno = e < 0 ? -e : EIO;
        else if (info.kind != PP_BINARY_NE) errno = ENOTSUP;     /* a PE printer driver: no PE DDI host yet */
        else { snprintf(name, PP_NAME, "%s", m->files[i].name); r = 0; }
    }
    int saved = errno; free(m); free(f); pp_package_close(package); errno = saved; return r;
}
int cp_bound_render(const char *root, unsigned printer, const struct cp_binding *b, const char *input, const char *output,
                    const char *title, const char *port)
{
    (void)root; (void)printer;
    if (!b || !input || !output || !field_ok(input, CP_PATH) || !field_ok(output, CP_PATH) || !field_ok(b->model, 127)) {
        errno = EINVAL; return -1;
    }
    char driver[PP_NAME];
    if (driver_file(b, driver)) return -1;
    char hex[65]; for (unsigned i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", b->digest[i]);
    char directory[CP_PATH + 96], path[CP_PATH + 160], safe_title[CP_TITLE], safe_port[CP_PATH];
    snprintf(directory, sizeof(directory), "%s/p-%s/files", cp_driver_store, hex);
    if (snprintf(path, sizeof(path), "%s/%s", directory, driver) >= (int)sizeof(path)) { errno = ENAMETOOLONG; return -1; }
    /* The title and port only inform the driver (STARTDOC's document name, Enable's output); a quote is replaced. */
    size_t n = 0; for (; title && title[n] && n + 1 < sizeof(safe_title); n++) safe_title[n] = title[n] == '"' || (unsigned char)title[n] < 32 ? '\'' : title[n];
    safe_title[n] = 0;
    n = 0; for (; port && port[n] && n + 1 < sizeof(safe_port); n++) safe_port[n] = port[n] == '"' || (unsigned char)port[n] < 32 ? '_' : port[n];
    safe_port[n] = 0;
    if (!safe_port[0]) snprintf(safe_port, sizeof(safe_port), "LPT1:");
    static char command[4 * CP_PATH + 512];
    if (snprintf(command, sizeof(command), "\"%s\" /PRINTDRIVER \"%s\" \"%s\" \"%s\" \"%s\" \"%s\"", path, input, output, b->model,   /* l10n-ignore: Win16 host command line (sdk/win16/host/main.c) */
                 safe_port, safe_title) >= (int)sizeof(command)) { errno = E2BIG; return -1; }
    unlink(output);
    char *argv[] = {path, command, NULL};
    int pid = cp_render_spawn(path, argv, directory);
    if (pid < 0) return -1;
    uint64_t end = now_ms(NULL) + CP_RENDER_MS;
    int status = 0, done;
    while (!(done = waitpid(pid, &status, WNOHANG))) {
        if (now_ms(NULL) >= end) { kill(pid, SIGKILL); (void)waitpid(pid, &status, 0); unlink(output); errno = ETIMEDOUT; return -1; }
        struct timespec pause; memset(&pause, 0, sizeof(pause)); pause.tv_nsec = 50 * 1000000L; nanosleep(&pause, NULL);
    }
    struct stat st;
    if (done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) || stat(output, &st) || !S_ISREG(st.st_mode)) {
        unlink(output); errno = EIO; return -1;
    }
    return 0;
}
