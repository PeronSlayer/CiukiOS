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
 * fx-pointprint c29: the job's page goes to the driver as a Windows 3.1 DEVMODE (write_devmode), and a PostScript-only render
 * (CP_RENDER_POSTSCRIPT) serves the application-side rendering of PostScript printers (printspool --render-postscript).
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
/* fx-pointprint c29: the job's Windows 3.1 DEVMODE (Windows 3.1 DDK, LPDEVMODE: dmDeviceName[32], dmSpecVersion 0x30A,
 * dmDriverVersion, dmSize 68, dmDriverExtra 0, dmFields, dmOrientation, dmPaperSize, dmPaperLength, dmPaperWidth, ...;
 * DM_ORIENTATION 1, DM_PAPERSIZE 2, DM_PAPERLENGTH 4, DM_PAPERWIDTH 8; DMORIENT_PORTRAIT 1, DMORIENT_LANDSCAPE 2,
 * DMPAPER_LETTER 1, DMPAPER_LEGAL 5, DMPAPER_A4 9, DMPAPER_USER 256 with the size in tenths of a millimetre: Wine 10.0
 * include/wingdi.h). The driver's ExtDeviceMode merges these public fields into its own DEVMODE before Enable (the host's
 * /DEVMODE option). Copies stay out: the spooler sends the rendered job once per copy. */
static int write_devmode(const char *path, const struct cp_binding *b, const struct cp_page *page)
{
    unsigned char dm[68]; memset(dm, 0, sizeof(dm));
    for (unsigned k = 0; k < 31 && b->model[k]; k++) dm[k] = (unsigned char)b->model[k];
    dm[32] = 0x0a; dm[33] = 3; dm[36] = 68;
    unsigned paper = page->width == 612 && page->height == 792 ? 1 : page->width == 612 && page->height == 1008 ? 5 :
                     page->width == 595 && page->height == 842 ? 9 : 256;
    uint32_t fields = 1u | 2u | (paper == 256 ? 12u : 0u);
    dm[40] = (unsigned char)fields; dm[44] = page->landscape ? 2 : 1; dm[46] = (unsigned char)paper; dm[47] = (unsigned char)(paper >> 8);
    if (paper == 256) {
        unsigned length = page->height * 254u / 72u, width = page->width * 254u / 72u;
        dm[48] = (unsigned char)length; dm[49] = (unsigned char)(length >> 8); dm[50] = (unsigned char)width; dm[51] = (unsigned char)(width >> 8);
    }
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    int e = fwrite(dm, 1, sizeof(dm), f) != sizeof(dm);
    if (fclose(f)) e = 1;
    if (e) { unlink(path); return -1; }
    return 0;
}
int cp_bound_render(const char *root, unsigned printer, const struct cp_binding *b, const char *input, const char *output,
                    const char *title, const char *port)
{ return cp_bound_render_ex(root, printer, b, input, output, title, port, NULL, 0); }
int cp_bound_render_ex(const char *root, unsigned printer, const struct cp_binding *b, const char *input, const char *output,
                       const char *title, const char *port, const struct cp_page *page, unsigned flags)
{
    (void)root; (void)printer;
    if (!b || !input || !output || !field_ok(input, CP_PATH) || !field_ok(output, CP_PATH - 4) || !field_ok(b->model, 127) ||
        (flags & ~CP_RENDER_POSTSCRIPT)) {
        errno = EINVAL; return -1;
    }
    char driver[PP_NAME];
    if (driver_file(b, driver)) return -1;
    char hex[65]; for (unsigned i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", b->digest[i]);
    char directory[CP_PATH + 96], path[CP_PATH + 160], safe_title[CP_TITLE], safe_port[CP_PATH], devmode[CP_PATH + 8];
    snprintf(directory, sizeof(directory), "%s/p-%s/files", cp_driver_store, hex);
    if (snprintf(path, sizeof(path), "%s/%s", directory, driver) >= (int)sizeof(path)) { errno = ENAMETOOLONG; return -1; }
    /* The title and port only inform the driver (STARTDOC's document name, Enable's output); a quote is replaced. */
    size_t n = 0; for (; title && title[n] && n + 1 < sizeof(safe_title); n++) safe_title[n] = title[n] == '"' || (unsigned char)title[n] < 32 ? '\'' : title[n];
    safe_title[n] = 0;
    if (!safe_title[0]) snprintf(safe_title, sizeof(safe_title), "Document");   /* an empty argument would end the tail */
    n = 0; for (; port && port[n] && n + 1 < sizeof(safe_port); n++) safe_port[n] = port[n] == '"' || (unsigned char)port[n] < 32 ? '_' : port[n];
    safe_port[n] = 0;
    if (!safe_port[0]) snprintf(safe_port, sizeof(safe_port), "LPT1:");
    snprintf(devmode, sizeof(devmode), "%s.dm", output);
    static char command[5 * CP_PATH + 512];
    int length = snprintf(command, sizeof(command), "\"%s\" /PRINTDRIVER \"%s\" \"%s\" \"%s\" \"%s\" \"%s\"", path, input, output, b->model,   /* l10n-ignore: Win16 host command line (sdk/win16/host/main.c) */
                          safe_port, safe_title);
    if (length > 0 && page && length < (int)sizeof(command))
        length += snprintf(command + length, sizeof(command) - (size_t)length, " /DEVMODE \"%s\"", devmode);   /* l10n-ignore: Win16 host command line */
    if (length > 0 && (flags & CP_RENDER_POSTSCRIPT) && length < (int)sizeof(command))
        length += snprintf(command + length, sizeof(command) - (size_t)length, " /POSTSCRIPT");   /* l10n-ignore: Win16 host command line */
    if (length < 0 || length >= (int)sizeof(command)) { errno = E2BIG; return -1; }
    unlink(output);
    if (page && write_devmode(devmode, b, page)) return -1;
    char *argv[] = {path, command, NULL};
    int pid = cp_render_spawn(path, argv, directory);
    if (pid < 0) { int saved = errno; if (page) unlink(devmode); errno = saved; return -1; }
    uint64_t end = now_ms(NULL) + CP_RENDER_MS;
    int status = 0, done;
    while (!(done = waitpid(pid, &status, WNOHANG))) {
        if (now_ms(NULL) >= end) {
            kill(pid, SIGKILL); (void)waitpid(pid, &status, 0); unlink(output); if (page) unlink(devmode);
            errno = ETIMEDOUT; return -1;
        }
        struct timespec pause; memset(&pause, 0, sizeof(pause)); pause.tv_nsec = 50 * 1000000L; nanosleep(&pause, NULL);
    }
    if (page) unlink(devmode);
    struct stat st;
    /* Exit 3 of a /POSTSCRIPT render: the driver is not a PostScript driver; nothing was rendered. */
    if (done > 0 && (flags & CP_RENDER_POSTSCRIPT) && WIFEXITED(status) && WEXITSTATUS(status) == 3) { unlink(output); return 1; }
    if (done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) || stat(output, &st) || !S_ISREG(st.st_mode)) {
        unlink(output); errno = EIO; return -1;
    }
    return 0;
}
/* fx-pointprint c29: the application-side render of PostScript printers (Windows 98 Resource Kit ch. 11: "output to
 * PostScript printers spools as PostScript-language raw printer data"). A producer submitting EMF for a printer bound to an
 * installed driver runs the spooler program as its own child (apps/libprint/print.c postscript_prerender):
 *   printspool --render-postscript <root|-> <printer> <EMF> <output> <title> <width> <height> <landscape>
 * The binding is read from the producer's configuration and the driver plays the EMF in the Win16 host only when it is a
 * PostScript driver (cp_bound_render_ex, CP_RENDER_POSTSCRIPT). Exit 0: the RAW PostScript is at <output>; 3: not a
 * PostScript driver (or the printer is not bound), nothing written; 1: failure. */
int cp_render_postscript_command(int argc, char **argv)
{
    if (argc != 10 || strcmp(argv[1], "--render-postscript")) return 1;
    const char *root = strcmp(argv[2], "-") ? argv[2] : NULL;
    char *end; unsigned long printer = strtoul(argv[3], &end, 10);
    if (*end || printer >= CP_PRINTERS) return 1;
    struct cp_page page; cp_page_default(&page);
    page.width = (uint32_t)strtoul(argv[7], NULL, 10); page.height = (uint32_t)strtoul(argv[8], NULL, 10);
    page.landscape = (uint32_t)strtoul(argv[9], NULL, 10);
    if (!cp_page_valid(&page)) return 1;
    struct cp_config *c = malloc(sizeof(*c)); if (!c) return 1;
    int r = 1; struct cp_binding b;
    if (cp_config_load(root, c) || !c->printers[printer].present) { free(c); return 1; }
    if (cp_binding_get(root, (unsigned)printer, c->printers[printer].name, &b)) r = errno == ENOENT ? 3 : 1;
    else {
        int e = cp_bound_render_ex(root, (unsigned)printer, &b, argv[4], argv[5], argv[6], c->printers[printer].port, &page, CP_RENDER_POSTSCRIPT);
        r = e == 0 ? 0 : e == 1 ? 3 : 1;
    }
    free(c); return r;
}
