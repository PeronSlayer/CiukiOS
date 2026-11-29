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
static void put16(unsigned char *at, unsigned v) { at[0] = (unsigned char)v; at[1] = (unsigned char)(v >> 8); }
/* fx-pointprint c30: the printer's default DEVMODE (cp_devmode_get: the Setup dialog's result, as the spooler gives a printer's
 * "Default DevMode" to every document) is the base when it is this driver model's; the job's public fields go over it.
 * 0 written, 1 nothing to write (no page and no default: Enable gets the driver's defaults), -1 failed. */
static int write_devmode(const char *path, const struct cp_binding *b, const struct cp_page *page, const char *root, unsigned printer,
                         const char *default_path, int *with_default)
{
    static unsigned char dm[CP_DEVMODE_MAX];
    size_t n = 0;
    *with_default = 0;
    struct cp_config *c = malloc(sizeof(*c));
    if (c && !cp_config_load(root, c) && printer < CP_PRINTERS && c->printers[printer].present &&
        !cp_devmode_get(root, printer, c->printers[printer].name, dm, sizeof(dm), &n)) {
        unsigned k = 0;
        while (k < 32 && dm[k] && b->model[k] && dm[k] == (unsigned char)b->model[k]) k++;
        if (k == 32 || dm[k] || b->model[k]) n = 0;                       /* another model's settings: not this driver's */
    }
    free(c);
    /* fx-pointprint c31: the printer's "Default DevMode" as it is, for the driver's DrvGetPrinterData (GDI.282) */
    if (n && default_path) {
        FILE *d = fopen(default_path, "wb");
        int bad = !d || fwrite(dm, 1, n, d) != n; if (d && fclose(d)) bad = 1;
        if (bad) { unlink(default_path); return -1; }
        *with_default = 1;
    }
    if (!n && !page) return 1;                                            /* nothing to give: the driver's defaults (c28) */
    if (!n) {
        n = 68; memset(dm, 0, n);
        for (unsigned k = 0; k < 31 && b->model[k]; k++) dm[k] = (unsigned char)b->model[k];
        dm[32] = 0x0a; dm[33] = 3; dm[36] = 68;
    }
    if (page) {
        unsigned paper = page->width == 612 && page->height == 792 ? 1 : page->width == 612 && page->height == 1008 ? 5 :
                         page->width == 595 && page->height == 842 ? 9 : 256;
        uint32_t fields = (uint32_t)dm[40] | (uint32_t)dm[41] << 8 | (uint32_t)dm[42] << 16 | (uint32_t)dm[43] << 24;
        fields = (fields & ~12u) | 1u | 2u | (paper == 256 ? 12u : 0u);
        dm[40] = (unsigned char)fields; dm[41] = (unsigned char)(fields >> 8); dm[42] = (unsigned char)(fields >> 16); dm[43] = (unsigned char)(fields >> 24);
        put16(dm + 44, page->landscape ? 2 : 1); put16(dm + 46, paper);
        if (paper == 256) { put16(dm + 48, page->height * 254u / 72u); put16(dm + 50, page->width * 254u / 72u); }
        else { put16(dm + 48, 0); put16(dm + 50, 0); }
    }
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    int e = fwrite(dm, 1, n, f) != n;
    if (fclose(f)) e = 1;
    if (e) { unlink(path); return -1; }
    return 0;
}
/* fx-pointprint c32 (decision 2): the drivers' PrinterDriverData of the printer (cp_prndata_get) for the host's /PRINTERDATA,
 * and what the driver changed, kept with the per-printer rules of the default DEVMODE (cp_prndata_set: the printer's side,
 * or a Standard user's own record). <data>.new is the host's store after the run; <data>.ddm the default DEVMODE a driver
 * set when the printer had none for its model (Windows 98 drivers set it at their first Enable). Both are checked here (the
 * W16PD1 header and bound; a DEVMODE for this model of the right length) and the host checks the values again on reading. */
static int printer_name(const char *root, unsigned printer, char name[64])
{
    struct cp_config *c = malloc(sizeof(*c));
    int r = -1;
    if (c && !cp_config_load(root, c) && printer < CP_PRINTERS && c->printers[printer].present) { snprintf(name, 64, "%s", c->printers[printer].name); r = 0; }
    free(c); return r;
}
static int write_prndata(const char *path, const char *root, unsigned printer)
{
    static unsigned char data[CP_PRNDATA_MAX];
    char name[64]; size_t n = 0;
    unlink(path);
    if (printer_name(root, printer, name)) return 0;                     /* no configuration record: nothing stored */
    if (cp_prndata_get(root, printer, name, data, sizeof(data), &n)) return errno == ENOENT || errno == EILSEQ ? 0 : -1;
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    int bad = fwrite(data, 1, n, f) != n;
    if (fclose(f)) bad = 1;
    if (bad) { unlink(path); return -1; }
    return 0;
}
static size_t read_bounded(const char *path, unsigned char *out, size_t cap)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    size_t n = fread(out, 1, cap, f); int bad = ferror(f) || n == cap;
    fclose(f); return bad ? 0 : n;
}
static void commit_prndata(const char *root, unsigned printer, const char *path, const char *model, int default_devmode)
{
    static unsigned char data[CP_PRNDATA_MAX + 1];
    char name[64], other[CP_PATH + 128];
    if (!printer_name(root, printer, name)) {
        snprintf(other, sizeof(other), "%s.new", path);
        size_t n = read_bounded(other, data, sizeof(data));
        if (n) (void)cp_prndata_set(root, printer, name, data, n, NULL);   /* EINVAL for a store that is not W16PD1: dropped */
        snprintf(other, sizeof(other), "%s.ddm", path);
        n = default_devmode ? read_bounded(other, data, CP_DEVMODE_MAX + 1) : 0;
        unsigned k = 0;
        while (n && k < 32 && data[k] && model[k] && data[k] == (unsigned char)model[k]) k++;
        if (n && k < 32 && !data[k] && !model[k]) {                      /* a DEVMODE for this model, kept when none is */
            static unsigned char stored[CP_DEVMODE_MAX]; size_t m = 0; unsigned j = 0;
            int none = cp_devmode_get(root, printer, name, stored, sizeof(stored), &m) && errno == ENOENT;
            if (!none) { while (j < 32 && stored[j] && model[j] && stored[j] == (unsigned char)model[j]) j++; none = j == 32 || stored[j] || model[j]; }
            if (none) (void)cp_devmode_set(root, printer, name, data, n, NULL);
        }
    }
    unlink(path);
    snprintf(other, sizeof(other), "%s.new", path); unlink(other);
    snprintf(other, sizeof(other), "%s.ddm", path); unlink(other);
}
int cp_bound_render(const char *root, unsigned printer, const struct cp_binding *b, const char *input, const char *output,
                    const char *title, const char *port)
{ return cp_bound_render_ex(root, printer, b, input, output, title, port, NULL, 0); }
int cp_bound_render_ex(const char *root, unsigned printer, const struct cp_binding *b, const char *input, const char *output,
                       const char *title, const char *port, const struct cp_page *page, unsigned flags)
{
    if (!b || !input || !output || !field_ok(input, CP_PATH) || !field_ok(output, CP_PATH - 4) || !field_ok(b->model, 127) ||
        (flags & ~CP_RENDER_POSTSCRIPT)) {
        errno = EINVAL; return -1;
    }
    char driver[PP_NAME];
    if (driver_file(b, driver)) return -1;
    char hex[65]; for (unsigned i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", b->digest[i]);
    char directory[CP_PATH + 96], path[CP_PATH + 160], safe_title[CP_TITLE], safe_port[CP_PATH], devmode[CP_PATH + 8], defaults[CP_PATH + 8],
         prndata[CP_PATH + 8];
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
    snprintf(defaults, sizeof(defaults), "%s.ddm", output);
    snprintf(prndata, sizeof(prndata), "%s.dpd", output);
    unlink(output);
    int with_default = 0, with_devmode = write_devmode(devmode, b, page, root, printer, defaults, &with_default);
    if (with_devmode < 0) { unlink(defaults); return -1; }
    if (write_prndata(prndata, root, printer)) { int saved = errno; unlink(devmode); unlink(defaults); errno = saved; return -1; }
    static char command[5 * CP_PATH + 512];
    int length = snprintf(command, sizeof(command), "\"%s\" /PRINTDRIVER \"%s\" \"%s\" \"%s\" \"%s\" \"%s\"", path, input, output, b->model,   /* l10n-ignore: Win16 host command line (sdk/win16/host/main.c) */
                          safe_port, safe_title);
    if (length > 0 && !with_devmode && length < (int)sizeof(command))
        length += snprintf(command + length, sizeof(command) - (size_t)length, " /DEVMODE \"%s\"", devmode);   /* l10n-ignore: Win16 host command line */
    if (length > 0 && with_default && length < (int)sizeof(command))
        length += snprintf(command + length, sizeof(command) - (size_t)length, " /DEFAULTDEVMODE \"%s\"", defaults);   /* l10n-ignore: Win16 host command line */
    if (length > 0 && length < (int)sizeof(command))
        length += snprintf(command + length, sizeof(command) - (size_t)length, " /PRINTERDATA \"%s\"", prndata);   /* l10n-ignore: Win16 host command line */
    if (length > 0 && (flags & CP_RENDER_POSTSCRIPT) && length < (int)sizeof(command))
        length += snprintf(command + length, sizeof(command) - (size_t)length, " /POSTSCRIPT");   /* l10n-ignore: Win16 host command line */
    if (length < 0 || length >= (int)sizeof(command)) { unlink(devmode); unlink(defaults); unlink(prndata); errno = E2BIG; return -1; }
    char *argv[] = {path, command, NULL};
    int pid = cp_render_spawn(path, argv, directory);
    if (pid < 0) { int saved = errno; unlink(devmode); unlink(defaults); unlink(prndata); errno = saved; return -1; }
    uint64_t end = now_ms(NULL) + CP_RENDER_MS;
    int status = 0, done;
    while (!(done = waitpid(pid, &status, WNOHANG))) {
        if (now_ms(NULL) >= end) {
            kill(pid, SIGKILL); (void)waitpid(pid, &status, 0); unlink(output); unlink(devmode); unlink(defaults);
            { char other[CP_PATH + 128]; unlink(prndata); snprintf(other, sizeof(other), "%s.new", prndata); unlink(other); snprintf(other, sizeof(other), "%s.ddm", prndata); unlink(other); }   /* a killed host's files are dropped */
            errno = ETIMEDOUT; return -1;
        }
        struct timespec pause; memset(&pause, 0, sizeof(pause)); pause.tv_nsec = 50 * 1000000L; nanosleep(&pause, NULL);
    }
    unlink(devmode); unlink(defaults);
    /* c32: the driver's settings are kept whatever became of the job (Windows writes them when the driver sets them) */
    if (done > 0 && WIFEXITED(status)) commit_prndata(root, printer, prndata, b->model, !with_default);
    else { char other[CP_PATH + 128]; unlink(prndata); snprintf(other, sizeof(other), "%s.new", prndata); unlink(other); snprintf(other, sizeof(other), "%s.ddm", prndata); unlink(other); }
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
 * PostScript driver (or the printer is not bound), nothing written; 1: failure.
 * fx-pointprint c30: the answer (0 PostScript, 3 not) is cached per generation and model in the user's side (drvtech.h), so the
 * producers skip the host start for a driver known not to be PostScript; the cache follows the driver (its digest). */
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
        /* c30 decision 2: the driver's answer is kept for this generation and model (drvtech.h); a failed render teaches nothing. */
        if (e == 0 || e == 1) (void)cp_tech_put(root, &b, e == 0);
    }
    free(c); return r;
}
/* ---- fx-pointprint c30: the printer's Setup (print.h cp_setup_start) -----------------------------------------------------
 * Windows 98's Printers folder offers a printer with a Windows 3.x driver the driver's own setup dialog (ExtDeviceMode with
 * DM_PROMPT), and the spooler keeps the result as the printer's default DEVMODE. The driver file of the bound generation is
 * revalidated (driver_file, as for printing) and started in the Win16 host with
 *   /PRINTERSETUP "<stored DEVMODE or ->" "<new DEVMODE>" "<model>" "<port>"
 * (sdk/win16/host/main.c printer_setup); the caller polls so its window keeps running while the driver's dialog is open.
 * The dialog belongs to the user: the run is bounded generously (an hour) and only so that a lost host cannot wait forever. */
#define CP_SETUP_MS (60u * 60u * 1000u)
int cp_setup_start(const char *root, unsigned printer, struct cp_setup_run *run)
{
    if (!run || printer >= CP_PRINTERS) { errno = EINVAL; return -1; }
    memset(run, 0, sizeof(*run)); run->pid = -1;
    struct cp_config *c = malloc(sizeof(*c));
    if (!c) return -1;
    struct cp_binding b; char port[CP_PATH];
    int e = cp_config_load(root, c);
    if (!e && !c->printers[printer].present) { errno = EINVAL; e = -1; }
    if (!e) {
        snprintf(run->name, sizeof(run->name), "%s", c->printers[printer].name);
        size_t n = 0; for (; c->printers[printer].port[n] && n + 1 < sizeof(port); n++) port[n] = c->printers[printer].port[n] == '"' || (unsigned char)c->printers[printer].port[n] < 32 ? '_' : c->printers[printer].port[n];
        port[n] = 0;
        if (!port[0]) snprintf(port, sizeof(port), "LPT1:");
        if (cp_binding_get(root, printer, run->name, &b)) e = -1;
    }
    free(c);
    if (e) return -1;
    if (!field_ok(b.model, 127)) { errno = EINVAL; return -1; }
    char driver[PP_NAME];
    if (driver_file(&b, driver)) return -1;
    snprintf(run->model, sizeof(run->model), "%s", b.model);
    /* The input: the printer's default DEVMODE, when there is one for this model. */
    static unsigned char dm[CP_DEVMODE_MAX]; size_t n = 0; int stored = 0;
    if (!cp_devmode_get(root, printer, run->name, dm, sizeof(dm), &n)) {
        unsigned k = 0;
        while (k < 32 && dm[k] && b.model[k] && dm[k] == (unsigned char)b.model[k]) k++;
        stored = k < 32 && !dm[k] && !b.model[k];
    } else if (errno != ENOENT) return -1;
    FILE *f = cp_tempfile(root, run->in, sizeof(run->in));
    if (!f) return -1;
    int w = stored ? fwrite(dm, 1, n, f) != n : 0;
    if (fclose(f)) w = 1;
    snprintf(run->out, sizeof(run->out), "%s.out", run->in);
    if (w) { cp_temp_remove(run->in); errno = EIO; return -1; }
    char prndata[CP_PATH + 112]; snprintf(prndata, sizeof(prndata), "%s.dpd", run->in);   /* c32: the drivers' settings */
    if (write_prndata(prndata, root, printer)) { int saved = errno; cp_temp_remove(run->in); errno = saved; return -1; }
    char hex[65]; for (unsigned i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", b.digest[i]);
    char directory[CP_PATH + 96], path[CP_PATH + 160];
    snprintf(directory, sizeof(directory), "%s/p-%s/files", cp_driver_store, hex);
    static char command[4 * CP_PATH + 512];
    int length = snprintf(path, sizeof(path), "%s/%s", directory, driver) >= (int)sizeof(path) ? -1 :
                 snprintf(command, sizeof(command), "\"%s\" /PRINTERSETUP \"%s\" \"%s\" \"%s\" \"%s\" /PRINTERDATA \"%s\"", path, stored ? run->in : "-",   /* l10n-ignore: Win16 host command line (sdk/win16/host/main.c) */
                          run->out, b.model, port, prndata);
    if (length < 0 || length >= (int)sizeof(command)) { unlink(prndata); cp_temp_remove(run->in); errno = E2BIG; return -1; }
    unlink(run->out);
    char *argv[] = {path, command, NULL};
    int pid = cp_render_spawn(path, argv, directory);
    if (pid < 0) { int saved = errno; unlink(prndata); cp_temp_remove(run->in); errno = saved; return -1; }
    run->pid = pid; run->printer = printer; run->deadline = now_ms(NULL) + CP_SETUP_MS;
    return 0;
}
static void setup_clean(struct cp_setup_run *run)
{
    if (run->in[0]) {                                                       /* c32: the settings files */
        char other[CP_PATH + 128]; const char *suffix[] = {".dpd", ".dpd.new", ".dpd.ddm"};
        for (unsigned k = 0; k < 3; k++) { snprintf(other, sizeof(other), "%s%s", run->in, suffix[k]); unlink(other); }
    }
    if (run->out[0]) unlink(run->out);
    if (run->in[0]) cp_temp_remove(run->in);
    run->in[0] = run->out[0] = 0; run->pid = -1;
}
void cp_setup_abort(struct cp_setup_run *run)
{
    if (!run) return;
    if (run->pid > 0) { kill(run->pid, SIGKILL); (void)waitpid(run->pid, NULL, 0); }
    setup_clean(run);
}
int cp_setup_poll(const char *root, struct cp_setup_run *run)
{
    if (!run || run->pid <= 0) { errno = EINVAL; return -1; }
    int status = 0, done = waitpid(run->pid, &status, WNOHANG);
    if (!done) {
        if (now_ms(NULL) < run->deadline) return 0;
        cp_setup_abort(run); errno = ETIMEDOUT; return -1;
    }
    run->pid = -1;
    int r = -1;
    if (done > 0 && WIFEXITED(status) && run->in[0]) {                      /* c32: the driver's settings, OK or Cancel */
        char prndata[CP_PATH + 112]; snprintf(prndata, sizeof(prndata), "%s.dpd", run->in);
        commit_prndata(root, run->printer, prndata, run->model, 0);
    }
    if (done < 0 || !WIFEXITED(status)) errno = EIO;
    else if (WEXITSTATUS(status) == 2) r = 2;                               /* the user cancelled the driver's dialog */
    else if (WEXITSTATUS(status)) errno = EIO;
    else {
        static unsigned char dm[CP_DEVMODE_MAX + 1];
        FILE *f = fopen(run->out, "rb");
        size_t n = f ? fread(dm, 1, sizeof(dm), f) : 0;
        int bad = !f || ferror(f) || n > CP_DEVMODE_MAX;
        if (f) fclose(f);
        if (bad) errno = EIO;
        else if (!n) r = 1;                                                 /* a Windows 3.0 driver kept its own settings */
        else {
            unsigned k = 0;
            while (k < 32 && dm[k] && run->model[k] && dm[k] == (unsigned char)run->model[k]) k++;
            if (k == 32 || dm[k] || run->model[k]) errno = EILSEQ;          /* not a DEVMODE for this model */
            else if (!cp_devmode_set(root, run->printer, run->name, dm, n, &run->per_user)) r = 1;
        }
    }
    int saved = errno; setup_clean(run); errno = saved; return r;
}
