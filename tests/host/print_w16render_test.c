/* fx-pointprint c28: the spooler's rendering of an EMF job for a printer bound to an installed Win16 driver
 * (apps/libprint/w16render.c, the worker hook in apps/libprint/print.c) over the production libprint and a real sealed
 * driver store generation (pp_store_put/pp_store_get). The Win16 host itself cannot run on Linux; the spawn seam forks a
 * child that checks the command the host would get (sdk/win16/host/main.c /PRINTDRIVER) and plays the host's part: it
 * writes the device data or fails. The driver host's own behaviour is tested by tests/host/win16/test_prndrv.py.
 * SPDX-License-Identifier: MIT */
#include "../../apps/libprint/print.h"
#include "../../apps/libprint/pointprint.h"
#include "../../apps/libprint/pointprint_store.h"
#include "../../apps/libprint/pointprint_package.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern const char *cp_driver_store;
extern int (*cp_render_spawn)(const char *path, char *const argv[], const char *cwd);
static char root[256], store[256], port_file[300];
static int spawns, child_fails, ps_driver, setup_mode, setup_expect_stored, setup_expect_density;
/* fx-pointprint c32: the driver's PrinterDriverData: the stand-in host checks the stored "Installed Memory" (expect_memory, -1:
 * none stored, -3: not checked) and writes it back plus one (<data>.new, the W16PD1 record of sdk/win16/host/prndata.c); with sets_default it
 * also sets a first default DEVMODE (<data>.ddm, density 0x33) when no /DEFAULTDEVMODE was given. */
static int expect_memory = -1, sets_default;
static void w16pd(const char *path, uint32_t memory)
{
    unsigned char b[64] = {'W', '1', '6', 'P', 'D', '1', 0, 0, 1, 0, 0, 0}; unsigned at = 12;
    b[at++] = 16; b[at++] = 0; memcpy(b + at, "Installed Memory", 16); at += 16;
    b[at] = 4; b[at + 4] = 4; at += 8; memcpy(b + at, &memory, 4); at += 4;
    FILE *f = fopen(path, "wb"); if (!f || fwrite(b, 1, at, f) != at || fclose(f)) _exit(31);
}
static int stored_memory(const char *path)
{
    unsigned char b[64]; FILE *f = fopen(path, "rb"); if (!f) return -1;
    size_t n = fread(b, 1, sizeof(b), f); fclose(f);
    if (n != 42 || memcmp(b, "W16PD1", 6) || memcmp(b + 14, "Installed Memory", 16)) return -2;
    uint32_t v; memcpy(&v, b + 38, 4); return (int)v;
}
static void driver_data(const char *data, int with_default)
{
    if (!data[0]) _exit(32);
    int now = stored_memory(data); if (expect_memory != -3 && now != expect_memory) { fprintf(stderr, "memory %d expected %d\n", now, expect_memory); _exit(33); }
    char next[600]; snprintf(next, sizeof(next), "%s.new", data); w16pd(next, (uint32_t)(now < 0 ? 1 : now + 1));
    if (sets_default && !with_default) {
        unsigned char dm[72] = {0}; strcpy((char *)dm, "Authored Laser Printer");
        dm[32] = 0x0a; dm[33] = 3; dm[36] = 68; dm[38] = 4; dm[40] = 3; dm[44] = 1; dm[46] = 1; dm[70] = 0x33;
        snprintf(next, sizeof(next), "%s.ddm", data); FILE *f = fopen(next, "wb"); if (!f || fwrite(dm, 1, 72, f) != 72 || fclose(f)) _exit(34);
    }
}
static char last_command[2048], last_cwd[512], last_path[512];
static void drain(void) { for (unsigned i = 0; i < 2000; i++) { int r = cp_service_step(root); assert(r >= 0); if (!r) return; } assert(!"queue stuck"); }
static char *argument(char *at, char *out, size_t capacity)
{
    while (*at == ' ') at++;
    if (*at != '"') return NULL;
    at++; size_t n = 0;
    while (*at && *at != '"') { if (n + 1 >= capacity) return NULL; out[n++] = *at++; }
    if (*at != '"') return NULL;
    out[n] = 0; return at + 1;
}
/* The host's part: checks the /PRINTDRIVER tail and writes device data from the EMF size and the title. */
static int fake_spawn(const char *path, char *const argv[], const char *cwd)
{
    spawns++;
    snprintf(last_path, sizeof(last_path), "%s", path); snprintf(last_command, sizeof(last_command), "%s", argv[1]);
    snprintf(last_cwd, sizeof(last_cwd), "%s", cwd);
    assert(!strcmp(argv[0], path) && !argv[2]);
    pid_t pid = fork(); assert(pid >= 0);
    if (pid) return pid;
    char image[512], input[512], output[512], device[128], port[256], title[128];
    char *at = argument(argv[1], image, sizeof(image));
    /* fx-pointprint c30: the printer's Setup, /PRINTERSETUP "<stored or ->" "<new>" "<device>" "<port>" (main.c printer_setup). */
    if (at && !strncmp(at, " /PRINTERSETUP ", 15)) {
        char in[512], out[512], dev[128], prt[256];
        at += 14;
        char data[512] = {0};
        if (!(at = argument(at, in, sizeof in)) || !(at = argument(at, out, sizeof out)) || !(at = argument(at, dev, sizeof dev)) ||
            !(at = argument(at, prt, sizeof prt)) || strncmp(at, " /PRINTERDATA ", 14) || !(at = argument(at + 13, data, sizeof data)) || *at ||
            strcmp(image, path) || strcmp(dev, "Authored Laser Printer")) _exit(20);
        driver_data(data, 1);                                             /* c32: a setup dialog changes the settings too */
        unsigned char got[128]; size_t n = 0;
        if (strcmp(in, "-")) { FILE *i = fopen(in, "rb"); if (!i) _exit(21); n = fread(got, 1, sizeof(got), i); fclose(i); }
        if (setup_expect_stored != (int)n || (n && got[70] != setup_expect_density)) _exit(22);
        if (setup_mode == 1) _exit(2);                                    /* the user cancelled */
        if (setup_mode == 2) _exit(1);                                    /* the driver failed */
        unsigned char dm[72] = {0}; strcpy((char *)dm, setup_mode == 3 ? "Another Printer" : dev);
        dm[32] = 0x0a; dm[33] = 3; dm[34] = 0; dm[35] = 1; dm[36] = 68; dm[38] = 4; dm[40] = 3; dm[41] = 1;
        dm[44] = 2; dm[46] = 9; dm[54] = 1; dm[68] = 0x42; dm[69] = 0x4e; dm[70] = (unsigned char)(n ? got[70] + 1 : 2);
        FILE *o = fopen(out, "wb"); if (!o) _exit(23);
        size_t w = setup_mode == 4 ? 0 : fwrite(dm, 1, sizeof(dm), o);   /* 4: a Windows 3.0 driver keeps its own settings */
        _exit(fclose(o) || (setup_mode != 4 && w != sizeof(dm)) ? 24 : 0);
    }
    if (!at || strncmp(at, " /PRINTDRIVER ", 14)) _exit(3);
    at += 13;
    if (!(at = argument(at, input, sizeof input)) || !(at = argument(at, output, sizeof output)) ||
        !(at = argument(at, device, sizeof device)) || !(at = argument(at, port, sizeof port)) ||
        !(at = argument(at, title, sizeof title))) _exit(4);
    /* fx-pointprint c29: the options /DEVMODE "<file>" (a Windows 3.1 DEVMODE of 68 bytes) and /POSTSCRIPT. */
    char devmode[512] = {0}; int postscript = 0;
    if (!strncmp(at, " /DEVMODE ", 10) && !(at = argument(at + 9, devmode, sizeof devmode))) _exit(9);
    /* fx-pointprint c31: /DEFAULTDEVMODE "<file>", the printer's stored default as it is (GDI.282's "Default DevMode") */
    char defaults[512] = {0};
    if (!strncmp(at, " /DEFAULTDEVMODE ", 17) && !(at = argument(at + 16, defaults, sizeof defaults))) _exit(9);
    /* fx-pointprint c32: /PRINTERDATA "<file>", the printer's stored PrinterDriverData (always given) */
    char data[512] = {0};
    if (strncmp(at, " /PRINTERDATA ", 14) || !(at = argument(at + 13, data, sizeof data))) _exit(9);
    if (!strcmp(at, " /POSTSCRIPT")) { postscript = 1; at += 12; }
    if (*at) { fprintf(stderr, "host tail left: [%s]\n", at); _exit(4); }
    if (strcmp(image, path) || strcmp(device, "Authored Laser Printer")) _exit(5);
    struct stat st; if (stat(input, &st)) _exit(6);
    /* c30: a DEVMODE of dmSize + dmDriverExtra bytes (68: the job's fields only; more: the printer's stored default under them). */
    unsigned char dm[256] = {0}; int dm_ok = 0; size_t dm_bytes = 0;
    if (devmode[0]) {
        FILE *d = fopen(devmode, "rb"); if (!d) _exit(10);
        dm_bytes = fread(dm, 1, sizeof(dm), d); fclose(d);
        dm_ok = dm_bytes >= 68 && dm_bytes < sizeof(dm) && (size_t)(dm[36] | dm[37] << 8) + (size_t)(dm[38] | dm[39] << 8) == dm_bytes;
        if (!dm_ok || strcmp((char *)dm, "Authored Laser Printer") || dm[32] != 0x0a || dm[33] != 3 || dm[36] != 68) _exit(11);
    }
    driver_data(data, defaults[0] != 0);           /* c32: the driver reads and sets its settings at Enable, before the job */
    if (postscript && !ps_driver) _exit(3);         /* GETTECHNOLOGY: not a PostScript driver */
    if (child_fails) _exit(1);                     /* the driver failed: the host deleted its output */
    FILE *f = fopen(output, "wb"); if (!f) _exit(7);
    if (postscript) fprintf(f, "%%!PS-Adobe-3.0 %s orientation %u paper %u\n", title, dm[44], dm[46]);
    else fprintf(f, "DEVICE %s %ld bytes of EMF on %s", title, (long)st.st_size, port);
    if (!postscript && dm_ok) fprintf(f, " dm %u %u %u", dm[40], dm[44], dm[46]);
    if (!postscript && dm_bytes > 68) fprintf(f, " extra %u density %u", (unsigned)(dm_bytes - 68), dm[70]);
    if (!postscript && defaults[0]) {
        unsigned char dd[256] = {0}; FILE *d = fopen(defaults, "rb"); if (!d) _exit(12);
        size_t n = fread(dd, 1, sizeof(dd), d); fclose(d);
        if (strcmp((char *)dd, "Authored Laser Printer")) _exit(13);
        fprintf(f, " default %zu %u %u", n, dd[44], dd[46]);
    }
    if (!postscript) fputc('\n', f);
    _exit(fclose(f) ? 8 : 0);
}
/* A generation of the model with an NE driver, published into a real store (the pattern of printers_test.c). */
struct gen_mem { struct pp_metadata md; uint8_t *bytes[2]; uint32_t size[2]; };
static uint64_t gen_now(void *v) { (void)v; return 1000; }
static int gen_poll(void *v) { (void)v; return 0; }
static int gen_open(void *v, const char *n, uint64_t e, uint32_t *h, uint32_t *sz, uint64_t *g)
{ struct gen_mem *m = v; (void)e; for (unsigned i = 0; i < 2; i++) if (!strcmp(m->md.files[i].name, n)) { *h = i + 1; *sz = m->size[i]; *g = 1; return 0; } return -ENOENT; }
static int gen_read(void *v, uint32_t h, uint32_t o, void *p, unsigned n, uint64_t e)
{ struct gen_mem *m = v; (void)e; unsigned i = h - 1; if (o > m->size[i]) return -EINVAL; if (n > m->size[i] - o) n = m->size[i] - o; memcpy(p, m->bytes[i] + o, n); return (int)n; }
static int gen_inspect(void *v, uint32_t h, uint64_t e, uint32_t *sz, uint64_t *g) { struct gen_mem *m = v; (void)e; *sz = m->size[h - 1]; *g = 1; return 0; }
static int gen_close(void *v, uint32_t h) { (void)v; (void)h; return 0; }
static void publish(const char *driver_path, uint8_t digest[32])
{
    struct gen_mem *m = calloc(1, sizeof(*m)); assert(m); struct pp_metadata *md = &m->md;
    md->peer = PP_NT; md->revision = 1; md->count = 2; strcpy(md->model, "Authored Laser Printer"); strcpy(md->environment, PP_ENVIRONMENT);
    strcpy(md->source, "\\\\server\\print$\\win40\\0"); strcpy(md->datatype, "RAW"); strcpy(md->driver, "testprn.drv");
    strcpy(md->config, "testprn.drv"); strcpy(md->data, "model.dat");
    strcpy(md->files[0].name, "testprn.drv"); strcpy(md->files[1].name, "model.dat");
    FILE *f = fopen(driver_path, "rb"); assert(f); fseek(f, 0, SEEK_END); m->size[0] = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
    m->bytes[0] = malloc(m->size[0]); assert(fread(m->bytes[0], 1, m->size[0], f) == m->size[0]); fclose(f);
    m->bytes[1] = (uint8_t *)strdup("model data"); m->size[1] = 10;
    struct pp_manifest mf; memset(&mf, 0, sizeof(mf)); mf.count = 2;
    for (unsigned i = 0; i < 2; i++) {
        struct sha256_ctx h; sha256_init(&h); sha256_update(&h, m->bytes[i], m->size[i]);
        mf.files[i].bytes = m->size[i]; sha256_final(&h, mf.files[i].digest); mf.bytes += m->size[i];
    }
    assert(!pp_metadata_digest(md, mf.metadata)); assert(!pp_manifest_digest(&mf, mf.digest));
    struct pp_package_ops ops = {m, gen_now, gen_poll, gen_open, gen_read, gen_inspect, gen_close}; struct pp_package *pkg = NULL;
    assert(!pp_package_open(md, NULL, &mf, &ops, &pkg));
    uint8_t nonce[16] = {7}; struct pp_store_ops so = {NULL, gen_now, gen_poll}; struct pp_store_result r;
    assert(!pp_store_put(store, nonce, pkg, NULL, &so, &r)); pp_package_close(pkg);
    memcpy(digest, mf.digest, 32);
    free(m->bytes[0]); free(m->bytes[1]); free(m);
}
/* fx-pointprint c29: the producer's child, "printspool --render-postscript ...": the production command in a forked child. */
extern int (*cp_prerender_spawn)(const char *path, char *const argv[]);
extern const char *cp_spool_program;
static int prerenders;
static char prerender_args[1024];
static int fake_prerender(const char *path, char *const argv[])
{
    prerenders++;
    assert(!strcmp(path, cp_spool_program) && !strcmp(argv[0], path));
    int argc = 0; prerender_args[0] = 0;
    while (argv[argc]) { strncat(prerender_args, argv[argc], sizeof(prerender_args) - strlen(prerender_args) - 2); strcat(prerender_args, "|"); argc++; }
    pid_t pid = fork(); assert(pid >= 0);
    if (pid) return pid;
    int code = cp_render_postscript_command(argc, (char **)argv);
    if (code && code != 3) fprintf(stderr, "render-postscript exit %d errno %d\n", code, errno);
    _exit(code);
}
static int ready(const char *r, unsigned printer, const struct cp_binding *b) { (void)r; (void)printer; (void)b; return 0; }
static int refuse(const char *r, unsigned printer, const struct cp_binding *b) { (void)r; (void)printer; (void)b; errno = ENOTSUP; return -1; }
static const uint8_t page[] = {1};
static long file_size(const char *p) { struct stat st; return stat(p, &st) ? -1 : (long)st.st_size; }
static unsigned job_state(int id) { struct cp_job j; assert(!cp_job_read(root, (unsigned)id, &j)); return j.state; }
int main(int argc, char **argv)
{
    assert(argc == 2);
    char scratch[] = "/tmp/cpw16-XXXXXX"; assert(mkdtemp(scratch));
    snprintf(root, sizeof(root), "%s/spool", scratch); snprintf(store, sizeof(store), "%s/store", scratch);
    snprintf(port_file, sizeof(port_file), "%s/port.out", scratch);
    assert(!mkdir(store, 0700)); assert(!cp_init(root));
    uint8_t digest[32]; publish(argv[1], digest);
    cp_driver_store = store; cp_render_spawn = fake_spawn;
    unsigned slot; assert(!cp_add_printer(root, "Bound Laser", port_file, CP_PCL, &slot));
    assert(!cp_binding_set(root, slot, "Bound Laser", digest, "Authored Laser Printer"));
    /* An EMF document (the private spool framing: one minimal EMF header record is enough for the renderer here). */
    static uint8_t emf[200]; memset(emf, 0, sizeof(emf)); emf[0] = 1; emf[4] = 88;
    cp_bound_driver_host = ready;   /* a producer-side readiness hook, when set, is consulted */
    int id = cp_submit_emf(root, slot, "Quarterly", emf, sizeof(emf), NULL, NULL); assert(id > 0);
    drain();
    assert(spawns == 1);
    /* c32: the first run had no stored settings; the driver's are kept for the printer's side (the machine record) */
    {
        static unsigned char pd[CP_PRNDATA_MAX]; size_t pn = 0;
        assert(!cp_prndata_get(root, slot, "Bound Laser", pd, sizeof(pd), &pn) && pn == 42 && pd[38] == 1);
        expect_memory = -3;                                               /* counted again at the end (c32 block) */
    }
    char expected_dir[600]; char hex[65]; for (unsigned i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    snprintf(expected_dir, sizeof(expected_dir), "%s/p-%s/files", store, hex);
    assert(!strcmp(last_cwd, expected_dir));
    char expected_path[700]; snprintf(expected_path, sizeof(expected_path), "%s/testprn.drv", expected_dir);
    assert(!strcmp(last_path, expected_path));
    assert(strstr(last_command, "/PRINTDRIVER \"") && strstr(last_command, "\"Authored Laser Printer\"") && strstr(last_command, "\"Quarterly\""));
    FILE *f = fopen(port_file, "rb"); assert(f); char text[256] = {0}; assert(fread(text, 1, sizeof(text) - 1, f) > 0); fclose(f);
    /* The job's page reaches the driver as a DEVMODE: DM_ORIENTATION | DM_PAPERSIZE, portrait, DMPAPER_LETTER. */
    char want[400]; snprintf(want, sizeof(want), "DEVICE Quarterly %zu bytes of EMF on %s dm 3 1 1\n", sizeof(emf), port_file);
    assert(!strcmp(text, want));
    printf("PASS a bound printer's EMF job is rendered by the installed Win16 driver generation and its device data delivered to the port\n");

    /* fx-pointprint c29: PostScript printers: the producer runs the render first (printspool --render-postscript); a
     * PostScript driver's output is queued as RAW, a driver that is not PostScript leaves the EMF for the spooler, a failure
     * fails the submission (no job). */
    cp_prerender_spawn = fake_prerender;
    struct cp_page landscape; cp_page_default(&landscape); landscape.landscape = 1;
    ps_driver = 1; assert(!unlink(port_file));
    id = cp_submit_emf(root, slot, "PS job", emf, sizeof(emf), &landscape, NULL);
    if (id <= 0) fprintf(stderr, "PS job: errno %d prerenders %d args %s\n", errno, prerenders, prerender_args);
    assert(id > 0);
    assert(prerenders == 1 && strstr(prerender_args, "|--render-postscript|") && strstr(prerender_args, "|PS job|612|792|1|"));
    drain();
    f = fopen(port_file, "rb"); assert(f); memset(text, 0, sizeof(text)); assert(fread(text, 1, sizeof(text) - 1, f) > 0); fclose(f);
    assert(!strcmp(text, "%!PS-Adobe-3.0 PS job orientation 2 paper 1\n"));
    ps_driver = 0; assert(!unlink(port_file));
    id = cp_submit_emf(root, slot, "Not PS", emf, sizeof(emf), NULL, NULL); assert(id > 0 && prerenders == 2);
    drain();
    f = fopen(port_file, "rb"); assert(f); memset(text, 0, sizeof(text)); assert(fread(text, 1, sizeof(text) - 1, f) > 0); fclose(f);
    assert(!strncmp(text, "DEVICE Not PS ", 14));
    /* fx-pointprint c30 decision 2: the answer is cached for this generation and model (<user side>/pointprint.tech, written
     * by the render mode); a driver known not to be PostScript starts no application-side render. */
    char tech[400]; snprintf(tech, sizeof(tech), "%s/pointprint.tech", root);
    f = fopen(tech, "rb"); assert(f); memset(text, 0, sizeof(text)); assert(fread(text, 1, sizeof(text) - 1, f) > 0); fclose(f);
    {
        char line[300]; char hx[65]; for (unsigned i = 0; i < 32; i++) snprintf(hx + 2 * i, 3, "%02x", digest[i]);
        snprintf(line, sizeof(line), "%s O Authored Laser Printer\n", hx);
        assert(!strcmp(text, line));                                       /* the earlier PostScript answer was replaced */
    }
    assert(!unlink(port_file));
    id = cp_submit_emf(root, slot, "Cached", emf, sizeof(emf), NULL, NULL); assert(id > 0 && prerenders == 2);
    drain();
    f = fopen(port_file, "rb"); assert(f); memset(text, 0, sizeof(text)); assert(fread(text, 1, sizeof(text) - 1, f) > 0); fclose(f);
    assert(!strncmp(text, "DEVICE Cached ", 14));
    /* A forged "PostScript" answer only costs a render that asks the driver again; another generation has no answer. */
    assert(!unlink(tech));
    ps_driver = 1; child_fails = 1;
    assert(cp_submit_emf(root, slot, "PS fails", emf, sizeof(emf), NULL, NULL) == -1 && errno == EIO && prerenders == 3);
    child_fails = 0; ps_driver = 0; cp_prerender_spawn = NULL;
    spawns = 1;   /* the cases below count the spooler's renders from the first one (the "Not PS" render was the second) */
    printf("PASS PostScript drivers render in the application's session and the spooler receives RAW PostScript; other drivers keep EMF\n");
    printf("PASS the PostScript answer is cached per driver generation and model: no render for a known non-PostScript driver\n");

    /* fx-pointprint c30: the printer's default DEVMODE (cp_devmode_set) is the base of every job's DEVMODE; the job's page goes
     * over its public fields, its private part reaches the driver unchanged. */
    {
        unsigned char base[72] = {0}; strcpy((char *)base, "Authored Laser Printer");
        base[32] = 0x0a; base[33] = 3; base[36] = 68; base[38] = 4; base[40] = 3; base[44] = 2; base[46] = 9; base[68] = 0x42; base[69] = 0x4e; base[70] = 7;
        int per_user = -1;
        assert(!cp_devmode_set(root, slot, "Bound Laser", base, sizeof(base), &per_user) && per_user == 0);
        assert(!unlink(port_file));
        int before = spawns;
        id = cp_submit_emf(root, slot, "Defaults", emf, sizeof(emf), NULL, NULL); assert(id > 0);
        drain(); assert(spawns == before + 1);
        f = fopen(port_file, "rb"); assert(f); memset(text, 0, sizeof(text)); assert(fread(text, 1, sizeof(text) - 1, f) > 0); fclose(f);
        snprintf(want, sizeof(want), "DEVICE Defaults %zu bytes of EMF on %s dm 3 1 1 extra 4 density 7 default 72 2 9\n", sizeof(emf), port_file);   /* c31: the stored default as it is */
        if (strcmp(text, want)) fprintf(stderr, "got [%s]\n", text);
        assert(!strcmp(text, want));                                       /* the job's portrait Letter over the stored landscape A4 */
        /* Another model's stored DEVMODE (a rebinding to another driver) is not given to this driver. */
        strcpy((char *)base, "Another Printer"); assert(!cp_devmode_set(root, slot, "Bound Laser", base, sizeof(base), NULL));
        assert(!unlink(port_file));
        id = cp_submit_emf(root, slot, "Other model", emf, sizeof(emf), NULL, NULL); assert(id > 0); drain();
        f = fopen(port_file, "rb"); assert(f); memset(text, 0, sizeof(text)); assert(fread(text, 1, sizeof(text) - 1, f) > 0); fclose(f);
        assert(strstr(text, " dm 3 1 1\n") && !strstr(text, "extra") && !strstr(text, "default"));
        printf("PASS the printer's default DEVMODE reaches the driver under each job's page (another model's is not used)\n");

        /* The printer's Setup: the driver's dialog over the stored DEVMODE (/PRINTERSETUP), polled; OK stores the result. */
        struct cp_setup_run run; int r;
        strcpy((char *)base, "Authored Laser Printer"); base[70] = 7; assert(!cp_devmode_set(root, slot, "Bound Laser", base, sizeof(base), NULL));
        setup_mode = 0; setup_expect_stored = 72; setup_expect_density = 7;
        assert(!cp_setup_start(root, slot, &run) && run.pid > 0 && strstr(last_command, "/PRINTERSETUP \""));
        char in_copy[sizeof(run.in)], out_copy[sizeof(run.out)]; memcpy(in_copy, run.in, sizeof(in_copy)); memcpy(out_copy, run.out, sizeof(out_copy));
        for (unsigned k = 0; !(r = cp_setup_poll(root, &run)) && k < 2000; k++) usleep(5000);
        assert(r == 1 && run.per_user == 0);
        unsigned char now[256]; size_t n = 0;
        assert(!cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && n == 72 && now[70] == 8 && now[44] == 2 && now[46] == 9);
        struct cp_page pg; cp_page_default(&pg);
        assert(cp_devmode_page(now, n, &pg) == 1 && pg.landscape == 1 && pg.width == 595 && pg.height == 842 && !cp_devmode_page(now, n, &pg));
        assert(file_size(in_copy) < 0 && file_size(out_copy) < 0);        /* the temporary files are gone */
        setup_mode = 1; setup_expect_density = 8;
        assert(!cp_setup_start(root, slot, &run));
        for (unsigned k = 0; !(r = cp_setup_poll(root, &run)) && k < 2000; k++) usleep(5000);
        assert(r == 2 && !cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && now[70] == 8);   /* Cancel: unchanged */
        setup_mode = 2;
        assert(!cp_setup_start(root, slot, &run));
        for (unsigned k = 0; !(r = cp_setup_poll(root, &run)) && k < 2000; k++) usleep(5000);
        assert(r == -1 && errno == EIO && !cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && now[70] == 8);
        setup_mode = 3;
        assert(!cp_setup_start(root, slot, &run));
        for (unsigned k = 0; !(r = cp_setup_poll(root, &run)) && k < 2000; k++) usleep(5000);
        assert(r == -1 && errno == EILSEQ && !cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && now[70] == 8);
        setup_mode = 4;
        assert(!cp_setup_start(root, slot, &run));
        for (unsigned k = 0; !(r = cp_setup_poll(root, &run)) && k < 2000; k++) usleep(5000);
        assert(r == 1 && !cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && now[70] == 8);   /* nothing stored */
        /* Abort (the Printers window closes while the dialog is open). */
        setup_mode = 0;
        assert(!cp_setup_start(root, slot, &run)); memcpy(in_copy, run.in, sizeof(in_copy));
        cp_setup_abort(&run); assert(run.pid < 0 && file_size(in_copy) < 0);
        /* An unbound printer has no driver Setup. */
        unsigned plain_slot; assert(!cp_add_printer(root, "Plain", port_file, CP_PCL, &plain_slot));
        assert(cp_setup_start(root, plain_slot, &run) == -1 && errno == ENOENT);
        assert(!cp_remove_printer(root, plain_slot));
        printf("PASS the printer's Setup runs the driver's dialog over the stored DEVMODE and stores the result (OK, Cancel, failure, another model, a Windows 3.0 driver, abort)\n");
        spawns = 1;   /* the cases below count the spooler's renders as before */
    }

    /* fx-pointprint c32: the drivers' PrinterDriverData persist per printer: each run gets the stored record and its change is
     * kept, a failed job's too; Setup's driver changes them as well; a first default DEVMODE the driver sets is kept only when
     * the printer has none for its model; a damaged record reaches no driver; the printer's removal removes it. */
    {
        static unsigned char pd[CP_PRNDATA_MAX]; size_t pn = 0;
        assert(!cp_prndata_get(root, slot, "Bound Laser", pd, sizeof(pd), &pn) && pn == 42);
        uint32_t v; memcpy(&v, pd + 38, 4);
        expect_memory = (int)v; assert(!unlink(port_file));
        id = cp_submit_emf(root, slot, "Settings", emf, sizeof(emf), NULL, NULL); assert(id > 0); drain();
        assert(!cp_prndata_get(root, slot, "Bound Laser", pd, sizeof(pd), &pn) && pd[38] == (unsigned char)(v + 1));
        expect_memory = (int)v + 1; child_fails = 1;
        id = cp_submit_emf(root, slot, "Settings fail", emf, sizeof(emf), NULL, NULL); assert(id > 0); drain();
        assert(job_state(id) == CP_ERROR && !cp_job_control(root, (unsigned)id, CP_CANCEL)); drain(); child_fails = 0;
        assert(!cp_prndata_get(root, slot, "Bound Laser", pd, sizeof(pd), &pn) && pd[38] == (unsigned char)(v + 2));
        struct cp_setup_run run; int r; expect_memory = (int)v + 2; setup_mode = 1; setup_expect_stored = 72; setup_expect_density = 8;
        assert(!cp_setup_start(root, slot, &run) && strstr(last_command, " /PRINTERDATA \""));
        for (unsigned k = 0; !(r = cp_setup_poll(root, &run)) && k < 2000; k++) usleep(5000);
        assert(r == 2 && !cp_prndata_get(root, slot, "Bound Laser", pd, sizeof(pd), &pn) && pd[38] == (unsigned char)(v + 3));   /* Cancel keeps it */
        /* a first default DEVMODE: kept when the printer has none for this model, not over an existing one */
        unsigned char now[256]; size_t n = 0; sets_default = 1; expect_memory = -3;
        assert(!cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && now[70] == 8);
        id = cp_submit_emf(root, slot, "Keeps default", emf, sizeof(emf), NULL, NULL); assert(id > 0); drain();
        assert(!cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && now[70] == 8);
        unsigned char base[72] = {0}; strcpy((char *)base, "Another Printer"); base[32] = 0x0a; base[33] = 3; base[36] = 68; base[38] = 4;
        assert(!cp_devmode_set(root, slot, "Bound Laser", base, sizeof(base), NULL));
        id = cp_submit_emf(root, slot, "First default", emf, sizeof(emf), NULL, NULL); assert(id > 0); drain();
        assert(!cp_devmode_get(root, slot, "Bound Laser", now, sizeof(now), &n) && !strcmp((char *)now, "Authored Laser Printer") && now[70] == 0x33);
        sets_default = 0;
        /* a damaged record is not given to the driver (it starts without settings) and is replaced by what it sets */
        char record[600]; snprintf(record, sizeof(record), "%s/prndata%u", root, slot);
        FILE *d = fopen(record, "r+b"); assert(d); assert(!fseek(d, 72, SEEK_SET)); assert(fputc('X', d) != EOF); assert(!fclose(d));
        assert(cp_prndata_get(root, slot, "Bound Laser", pd, sizeof(pd), &pn) == -1 && errno == EILSEQ);
        expect_memory = -1;
        id = cp_submit_emf(root, slot, "Damaged settings", emf, sizeof(emf), NULL, NULL); assert(id > 0); drain();
        assert(!cp_prndata_get(root, slot, "Bound Laser", pd, sizeof(pd), &pn) && pd[38] == 1);
        expect_memory = -3;
        /* a record that is not a W16PD1 store is refused */
        assert(cp_prndata_set(root, slot, "Bound Laser", "not a store", 12, NULL) == -1 && errno == EINVAL);
        printf("PASS c32 the drivers' PrinterDriverData persist per printer: every run reads the stored record and keeps its change (a failed job's and Setup's too), a first default DEVMODE only where none is, a damaged record is not used\n");
        spawns = 1;   /* the cases below count the spooler's renders as before */
    }

    /* The driver fails: the job goes to Error and nothing reaches the port. */
    assert(!unlink(port_file)); child_fails = 1;
    id = cp_submit_emf(root, slot, "Fails", emf, sizeof(emf), NULL, NULL); assert(id > 0);
    drain();
    assert(spawns == 2 && job_state(id) == CP_ERROR && file_size(port_file) <= 0);
    assert(!cp_job_control(root, (unsigned)id, CP_CANCEL)); drain(); child_fails = 0;
    printf("PASS a failed render leaves the job in Error and sends no device data\n");

    /* A damaged generation (a byte of the driver changed): revalidation refuses it before any host starts. */
    char driver_file[700]; snprintf(driver_file, sizeof(driver_file), "%s/testprn.drv", expected_dir);
    assert(!chmod(driver_file, 0600));
    f = fopen(driver_file, "r+b"); assert(f); assert(!fseek(f, 70, SEEK_SET)); int c = fgetc(f); assert(c != EOF);
    assert(!fseek(f, 70, SEEK_SET)); assert(fputc(c ^ 0x5a, f) != EOF); assert(!fclose(f));
    id = cp_submit_emf(root, slot, "Damaged", emf, sizeof(emf), NULL, NULL); assert(id > 0);
    drain();
    assert(spawns == 2 && job_state(id) == CP_ERROR && file_size(port_file) <= 0);
    assert(!cp_job_control(root, (unsigned)id, CP_CANCEL)); drain();
    printf("PASS a damaged driver generation fails its revalidation: no host starts, the job is in Error\n");

    /* No generation for the binding (a removed store entry): Error, no host. */
    uint8_t other[32]; memset(other, 0x42, 32);
    assert(!cp_binding_set(root, slot, "Bound Laser", other, "Authored Laser Printer"));
    id = cp_submit_emf(root, slot, "Missing", emf, sizeof(emf), NULL, NULL); assert(id > 0);
    drain();
    assert(spawns == 2 && job_state(id) == CP_ERROR);
    assert(!cp_job_control(root, (unsigned)id, CP_CANCEL)); drain();
    printf("PASS a binding without its generation leaves the job in Error\n");

    /* A producer-side host hook that refuses still decides; RAW to the bound printer is untouched. */
    cp_bound_driver_host = refuse;
    assert(cp_submit_emf(root, slot, "Refused", emf, sizeof(emf), NULL, NULL) == -1 && errno == ENOTSUP);
    cp_bound_driver_host = NULL;
    id = cp_submit_raw(root, slot, "Raw", "abc", 3, NULL, NULL); assert(id > 0); drain();
    assert(file_size(port_file) == 3);
    printf("PASS RAW data still passes to a bound printer; a refusing producer-side host hook still refuses EMF (ENOTSUP)\n");
    char command[600]; snprintf(command, sizeof(command), "rm -rf '%s'", scratch); assert(!system(command));
    (void)page;
    return 0;
}
