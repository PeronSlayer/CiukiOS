/* SPDX-License-Identifier: MIT
 * Internal native printing API; shared by the native and Win32 spool producers. */
#ifndef CIUKI_NATIVE_PRINT_H
#define CIUKI_NATIVE_PRINT_H
#include <stddef.h>
#include <stdint.h>
#ifndef CP_ROOT                /* host tests point the queue at a scratch folder */
#define CP_ROOT "/WINDOWS/SPOOL"
#endif
/* fx-pointprint continuation 19: the printer list a reader sees is the merge of the machine list (CP_ROOT/printers, slots
 * 0..CP_MACHINE_PRINTERS-1, written by administrators) and the user's own connections (<queue>/connections, slots
 * CP_MACHINE_PRINTERS..CP_PRINTERS-1, written by the user: Windows XP's HKCU\Printers\Connections). Slot numbers are the
 * merged numbers everywhere (jobs, capture, bindings, offline flags). */
#define CP_MACHINE_PRINTERS 8u
#define CP_USER_PRINTERS 8u
#define CP_PRINTERS (CP_MACHINE_PRINTERS+CP_USER_PRINTERS)
#define CP_JOBS 128u
#define CP_TITLE 96u
#define CP_PATH 256u
#define CP_JOB_MAGIC 0x314a5043u
#define CP_CONFIG_MAGIC 0x31435043u
/* Paper provenance in the existing present word; version-1 layout is unchanged. */
#define CP_PRESENT 1u
#define CP_PAPER_AUTO 2u
#define CP_PAPER_KNOWN 4u
#define CP_USER_MAGIC 0x31555043u      /* the per-user connections record */
#define CP_MAX_BYTES (16u * 1024u * 1024u)
#include "binding.h"   /* the pointprint.bind format and struct cp_binding (continuation 18) */
enum cp_driver { CP_TEXT, CP_POSTSCRIPT, CP_PCL };
enum cp_state { CP_QUEUED, CP_PAUSED, CP_PRINTING, CP_OFFLINE, CP_ERROR };
enum cp_control { CP_PAUSE = 1, CP_RESUME, CP_CANCEL, CP_RESTART };
/* Dimensions and margins are points (1/72 inch); ranges are inclusive, 0=all. */
struct cp_page {
    uint32_t width, height, landscape;
    uint32_t left, top, right, bottom;
    uint32_t copies, first, last;
};
struct cp_printer {
    uint32_t present, driver, paused;
    char name[64];
    char port[CP_PATH];
    struct cp_page page;
};
/* Lead decision: legacy Letter was the unasked default. Other sizes were
 * chosen explicitly. AUTO records from before KNOWN already have provenance. */
static inline int cp_paper_migrate(struct cp_printer *p)
{
    if (!p->present || (p->present & CP_PAPER_KNOWN)) return 0;
    if (p->page.width==612 && p->page.height==792) p->present|=CP_PAPER_AUTO;
    p->present|=CP_PAPER_KNOWN;
    return 1;
}
/* The merged view readers get from cp_config_load. default_printer is the effective default (the user's own choice when it is
 * still installed, else the machine default, else the first printer); when NO printer is installed it is 0 and
 * printers[0].present is 0: readers test `printers[default_printer].present`, never the index alone. */
struct cp_config {
    uint32_t magic, version, default_printer;
    struct cp_printer printers[CP_PRINTERS];
    /* What the two stored sides said, kept by cp_view_merge for writers that rewrite one side (the Win32 spooler layer):
     * the machine list's default slot (0 when it has no printer) and the user's own default (CP_NO_SLOT: none). */
    uint32_t machine_default, user_default;
};
/* The record of ONE side as stored: the machine list <config>/printers (the layout of every earlier version, also what the
 * kernel's DOS capture reads) and the user's <queue>/connections (magic CP_USER_MAGIC; its default_printer is a merged slot
 * number or 0xffffffff for "follow the machine default"). A machine list without printers has default_printer 0. */
struct cp_config_file {
    uint32_t magic, version, default_printer;
    struct cp_printer printers[CP_MACHINE_PRINTERS];
};
#define CP_NO_SLOT 0xffffffffu
/* The merge every reader of the two stored sides uses (print.c, the Files namespace, the Win32 layer). `u` may be NULL (no
 * connections record). The default is the user's own choice while it is installed, else the machine's, else the first
 * printer; with no printer at all it is slot 0, not present. The caller validated both records. */
static inline void cp_view_merge(struct cp_config *c, const struct cp_config_file *m, const struct cp_config_file *u)
{
    /* no libc here: this header also builds into the freestanding Win32 spooler layer */
    unsigned char *raw = (unsigned char *)c;
    for (unsigned long i = 0; i < sizeof(*c); i++) raw[i] = 0;
    c->magic = CP_CONFIG_MAGIC; c->version = 1;
    c->machine_default = m->default_printer; c->user_default = u ? u->default_printer : CP_NO_SLOT;
    for (unsigned i = 0; i < CP_MACHINE_PRINTERS; i++) c->printers[i] = m->printers[i];
    if (u) for (unsigned i = 0; i < CP_USER_PRINTERS; i++) c->printers[CP_MACHINE_PRINTERS + i] = u->printers[i];
    unsigned d = CP_PRINTERS;
    if (u && u->default_printer < CP_PRINTERS && c->printers[u->default_printer].present) d = u->default_printer;
    else if (m->default_printer < CP_MACHINE_PRINTERS && m->printers[m->default_printer].present) d = m->default_printer;
    else for (unsigned i = 0; i < CP_PRINTERS; i++) if (c->printers[i].present) { d = i; break; }
    c->default_printer = d == CP_PRINTERS ? 0 : d;
}
/* Fixed little-endian record, no pointers/size_t. Slot id is 1..128.
 * /WINDOWS/SPOOL/j%03u/{data,job}; slot directory is exclusively mkdir'd.
 * Publish data then job.tmp -> job; worker ignores directories without job.
 * Control is separate ctl file (ASCII p/r/c) to avoid worker metadata races. */
struct cp_job {
    uint32_t magic, version, id, printer, state, bytes, offset, completed;
    struct cp_page page;
    char title[CP_TITLE];
    char target[CP_PATH]; /* explicit output, or worker-pinned delivery route */
};
void cp_page_default(struct cp_page *);
int cp_page_valid(const struct cp_page *);
int cp_init(const char *root);
int cp_config_load(const char *root, struct cp_config *);
/* Saves the machine slots to the machine list and, when any user slot is present or the file exists, the user slots to the user
 * file (its default = the view's). Machine writes need the rights of the machine folder. */
int cp_config_save(const char *root, const struct cp_config *);
/* 1 when the view has a default printer (some printer is installed). */
static inline int cp_config_has_default(const struct cp_config *c) { return c && c->default_printer < CP_PRINTERS && c->printers[c->default_printer].present; }
/* A Point and Print or other per-user connection (Windows XP's HKCU\Printers\Connections): the user's own list, written without
 * administrator rights. cp_add_printer adds a machine (local) printer and needs them. Both fail with EEXIST for a name
 * already in the merged list and ENOSPC when their side is full; *index is the merged slot. */
int cp_add_connection(const char *root, const char *name, const char *port, unsigned driver, unsigned *index);
/* 1 for a slot of the user's list, 0 for the machine's. */
static inline int cp_slot_is_user(unsigned slot) { return slot >= CP_MACHINE_PRINTERS; }
int cp_add_printer(const char *root, const char *name, const char *port, unsigned driver, unsigned *index);
int cp_set_default(const char *root, unsigned printer);
int cp_printer_pause(const char *root, unsigned printer, int pause);
/* fx-pointprint continuations 18-19. Delete Printer as Windows 98's printer folder does: the printer leaves the configuration, a
 * default printer is replaced by the first remaining one (none when it was the last: Windows lets the user delete them all),
 * and its DOS capture, offline flag and driver binding go with it. A user's connection is removed from the user's list
 * without administrator rights; a machine printer needs the rights of the machine folder.
 * -1/errno: EINVAL (no such printer), EBUSY (a document of the printer is still queued: cancel it with cp_purge and let the
 * worker clear it first). The slot is reset again whenever it is reused, so nothing of a removed printer reaches the next one. */
int cp_remove_printer(const char *root, unsigned printer);
/* The binding of a printer to an installed external driver (the Point and Print generation the SYSTEM broker holds):
 * <config>/pointprint.bind, one "<slot> <digest> <model>\t<name>" line per printer. cp_binding_get matches slot and name;
 * 0, or -1: ENOENT (not bound), EILSEQ (the file is damaged: the binding is unknown and the print path refuses the
 * printer, never rendering it as a text printer), others as I/O. */
int cp_binding_set(const char *root, unsigned printer, const char *name, const uint8_t digest[32], const char *model);
int cp_binding_get(const char *root, unsigned printer, const char *name, struct cp_binding *);
int cp_binding_clear(const char *root, unsigned printer);
/* The driver host seam of the print path (design: "Print path after installation"). A printer bound to an external driver
 * is rendered only by a host for that driver, which sets this hook (0 or -1/errno). Native text/image/document/EMF
 * submissions to a bound printer fail with ENODEV while it is NULL; RAW submissions (DOS capture, RAW datatype) pass. */
extern int (*cp_bound_driver_host)(const char *root, unsigned printer, const struct cp_binding *);
/* fx-pointprint c28: the spooler's rendering of an EMF job for a bound printer (w16render.c): the binding's installed Win16
 * driver plays `input` (the job's EMF) in the Win16 host and its device data becomes `output`. 0, or -1/errno: ENOTSUP (no
 * host for this driver: a PE driver, or w16render.c not linked), ENOENT/EIO/EILSEQ (the generation is missing or fails its
 * revalidation), ETIMEDOUT, EIO (the driver failed or crashed: no output is left). The worker sends nothing for a failure. */
int cp_bound_render(const char *root, unsigned printer, const struct cp_binding *, const char *input, const char *output,
                    const char *title, const char *port);
/* fx-pointprint c29: the same with the job's page (the driver receives it as a DEVMODE; NULL: the driver's defaults) and
 * flags; CP_RENDER_POSTSCRIPT renders only for a PostScript driver (GETTECHNOLOGY): 0 rendered, 1 not a PostScript driver
 * (no output), -1 failed (errno). Without CP_RENDER_POSTSCRIPT 0 or -1. */
#define CP_RENDER_POSTSCRIPT 1u
int cp_bound_render_ex(const char *root, unsigned printer, const struct cp_binding *, const char *input, const char *output,
                       const char *title, const char *port, const struct cp_page *page, unsigned flags);
/* fx-pointprint c29: "printspool --render-postscript <root|-> <printer> <EMF> <output> <title> <width> <height>
 * <landscape>" (w16render.c): exit 0 rendered RAW PostScript, 3 not a PostScript driver, 1 failure. */
int cp_render_postscript_command(int argc, char **argv);
/* fx-pointprint c30: the printer's default DEVMODE, as Windows keeps the "Default DevMode" of every printer in its registry key
 * (Printers\<name>, Wine 10.0 dlls/winspool.drv/info.c set_reg_devmode) and gives it to the driver as the starting settings
 * of every document. A printer bound to a Windows driver gets it from the driver's own Setup dialog (cp_setup_start below);
 * the spooler hands it to the driver for every job, with the job's orientation and paper over it (w16render.c). It lives
 * in the printer's side: <config>/devmode<slot> for a machine printer, the user's folder for a connection. A user who may
 * not change a machine printer keeps his own (the per-user printing preferences of Windows XP, HKCU\Printers\DevModePerUser,
 * as the owner's XP-class roles have it) in <user folder>/devmode-m<slot>, which readers prefer. Each record names its
 * printer, so nothing follows a slot to another printer. cp_devmode_get: 0 (*bytes), -1/errno ENOENT (none), EILSEQ
 * (damaged), ENOSPC (cap too small). cp_devmode_set: 0 (*per_user says where it went), -1/errno; EINVAL for a DEVMODE whose
 * dmSize + dmDriverExtra is not its length, shorter than the Windows 3.1 DEVMODE (68 bytes) or longer than CP_DEVMODE_MAX. */
#define CP_DEVMODE_MAX 8192u
int cp_devmode_get(const char *root, unsigned printer, const char *name, void *out, size_t cap, size_t *bytes);
int cp_devmode_set(const char *root, unsigned printer, const char *name, const void *devmode, size_t bytes, int *per_user);
/* fx-pointprint c32 (round c32 decision 2): the drivers' private settings, the PrinterDriverData values a Windows 9x driver
 * keeps with DrvSetPrinterData (GDI.281; Windows 98 keeps them under the printer's key, Printers\<name>\PrinterDriverData),
 * persist per printer with the rules of the default DEVMODE above: the printer's side (prndata<slot>), and a user who may
 * not change a machine printer keeps his own in <user folder>/prndata-m<slot>, read first. The data is the Win16 host's store
 * as it writes it back (the W16PD1 record of sdk/win16/host/prndata.c, at most CP_PRNDATA_MAX bytes); the host checks every
 * value when it reads it. Errors as cp_devmode_get/cp_devmode_set (EINVAL: not a W16PD1 store or too long). */
#define CP_PRNDATA_MAX (12u + 64u * (2u + 64u + 8u) + 131072u)
int cp_prndata_get(const char *root, unsigned printer, const char *name, void *out, size_t cap, size_t *bytes);
int cp_prndata_set(const char *root, unsigned printer, const char *name, const void *data, size_t bytes, int *per_user);
/* The public fields of a Windows 3.1 DEVMODE (dmOrientation, dmPaperSize or dmPaperLength/dmPaperWidth in tenths of a
 * millimetre, as dmFields marks them) applied to a page: 1 changed, 0 unchanged (the page stays valid). */
int cp_devmode_page(const void *devmode, size_t bytes, struct cp_page *page);
/* fx-pointprint c30: the printer's Setup for a printer bound to an installed Windows driver (w16render.c): the driver is started
 * in the Win16 host with /PRINTERSETUP (sdk/win16/host/main.c) and shows its own dialog over the printer's default DEVMODE;
 * the caller polls without blocking its window. cp_setup_start: 0 started, -1/errno (ENOENT not bound, ENOTSUP no Win16
 * driver, as cp_bound_render). cp_setup_poll: 0 running, 1 OK (the new DEVMODE is stored, *per_user as cp_devmode_set; a
 * Windows 3.0 driver keeps its own settings and nothing is stored), 2 cancelled, -1 failed (errno; ETIMEDOUT after an
 * hour). cp_setup_abort ends a run (the window closes). */
struct cp_setup_run { int pid, per_user; unsigned printer; uint64_t deadline; char name[64], model[128], in[CP_PATH + 104], out[CP_PATH + 112]; };
int cp_setup_start(const char *root, unsigned printer, struct cp_setup_run *);
int cp_setup_poll(const char *root, struct cp_setup_run *);
void cp_setup_abort(struct cp_setup_run *);
/* Offline is a durable user choice, independent of printer/job pause. */
int cp_printer_offline(const char *root, unsigned printer, int offline);
int cp_printer_is_offline(const char *root, unsigned printer);
/* Capture Printer Port (Windows 98, fx-netprint): CiukiDOS-mode output to
 * LPT1..LPT3 (port 0..2) of this queue's VMs goes to `printer`, normally a
 * network printer; CP_PRINTERS ends the capture. The record is
 * <queue>/capture (struct cp_capture), read by the DOS VM print capture
 * (src/kernel/vm/dosvm_print.c) before its port-to-printer routing. */
#define CP_CAPTURE_MAGIC 0x32504143u      /* continuation 19: "no printer" is CP_PRINTERS (16) */
#define CP_CAPTURE_MAGIC_V1 0x31504143u   /* earlier records: "no printer" is 8 and slots are machine slots */
struct cp_capture { uint32_t magic, printer[3]; };
int cp_capture_set(const char *root, unsigned port, unsigned printer);
int cp_capture_get(const char *root, unsigned port, unsigned *printer);
/* NET USE LPTn: uses the same per-user capture record as Printers and DOS. */
int cp_capture_connect(const char *root, unsigned port, const char *target);
int cp_capture_target(const char *root, unsigned port, char target[CP_PATH]);
/* Change one printer without replacing unrelated concurrent settings. */
int cp_printer_update(const char *root, unsigned printer, const struct cp_printer *);
/* Reclaim only reservations whose producer owner PID is known to be dead.
 * A complete job.tmp with matching data is published; incomplete jobs are
 * discarded. Unknown/live owners are retained. Called by the worker. */
int cp_recover_queue(const char *root);
int cp_job_read(const char *root, unsigned id, struct cp_job *);
/* The slots that exist (jNNN folders), ascending, from one directory read:
 * returns their count, or -1/errno. Scanners read only these slots. */
int cp_job_ids(const char *root, unsigned ids[CP_JOBS]);
int cp_job_comment(const char *root, unsigned id, const char *title);
int cp_job_control(const char *root, unsigned id, enum cp_control);
int cp_purge(const char *root, unsigned printer);
/* printer=CP_PRINTERS selects default; target overrides port for Print to File.
 * Return positive job id, or -1/errno. Text and images rendered before publish.
 * Image pixels are tightly packed 0x00RRGGBB, row-major, top-to-bottom. */
int cp_submit_text(const char *root, unsigned printer, const char *title, const void *text, size_t bytes, const struct cp_page *, const char *target);
int cp_submit_image(const char *root, unsigned printer, const char *title, const uint32_t *pixels, unsigned width, unsigned height, const struct cp_page *, const char *target);
int cp_submit_raw(const char *root, unsigned printer, const char *title, const void *data, size_t bytes, const struct cp_page *, const char *target);
/* Consecutive standard EMF pages; replay is deferred to printspool. */
int cp_submit_emf(const char *root, unsigned printer, const char *title, const void *data, size_t bytes, const struct cp_page *, const char *target);
/* G28b: a formatted document for word processors: pages of positioned text, rules and pictures. Coordinates are twips
 * (1/20 point) from the top left of the paper, whatever the orientation; ops are in page order. family 0 sans, 1 serif,
 * 2 mono; flags 1 bold, 2 italic; size in half-points; text is UTF-8 in `text` (the op's offset and length). PostScript
 * prints the base-14 faces (Helvetica, Times, Courier), PCL its scalable Univers, CG Times and Courier, a text-only
 * printer the `plain` rendering. The producer allocates every array with malloc; cp_doc_free releases them. */
enum { CP_OP_TEXT, CP_OP_RULE, CP_OP_IMAGE };
struct cp_op {
    uint8_t kind, family, flags, pad;
    uint16_t size, pad2;
    uint32_t page;                      /* 1-based */
    int32_t x, y, w, h;                 /* text: the baseline origin (x, y); rule and image: the rectangle */
    uint32_t rgb;                       /* text and rule colour, 0xRRGGBB */
    uint32_t offset, length;            /* text: bytes of cp_doc.text; image: offset is the index into cp_doc.images */
};
struct cp_image { uint32_t *pixels; unsigned width, height; };   /* 0x00RRGGBB, top-down */
struct cp_doc {
    struct cp_op *ops; unsigned nops, pages;
    char *text; size_t text_bytes;
    struct cp_image *images; unsigned nimages;
    char *plain; size_t plain_bytes;
};
void cp_doc_free(struct cp_doc *);
/* page selects paper, margins and the page range as for the other submitters (NULL: the printer's page). */
int cp_submit_doc(const char *root, unsigned printer, const char *title, const struct cp_doc *, const struct cp_page *, const char *target);
/* fx-gap61 CD-3: what the Windows 98 Print and Page Setup dialogs add to a page (PRINTDLG PD_COLLATE, DEVMODE
 * dmDefaultSource). They are properties of one submission, not of the stored page (struct cp_page and the job and
 * config records are shared with the kernel DOS capture and the Win32 spooler bridge and keep their layout).
 * uncollated: with copies > 1 the pages of the document are emitted page by page (1 1 2 2) instead of the whole
 * document repeated (1 2 1 2); the job is then queued with one copy. It applies to paginated documents (text,
 * cp_doc); a single page, a picture or an opaque raw stream is the same either way.
 * source: enum cp_source, or CP_SOURCE_PRINTER (the printer's default from its extension record). Honoured by
 * PostScript (setpagedevice ManualFeed/MediaPosition) and PCL (Esc & l # H); a text-only printer has no trays. */
enum cp_source { CP_SOURCE_AUTO, CP_SOURCE_UPPER, CP_SOURCE_LOWER, CP_SOURCE_MANUAL, CP_SOURCES };
#define CP_SOURCE_PRINTER 255u
struct cp_submit_options { uint32_t uncollated, source; };
int cp_submit_text_ex(const char *root, unsigned printer, const char *title, const void *text, size_t bytes, const struct cp_page *, const char *target, const struct cp_submit_options *);
int cp_submit_image_ex(const char *root, unsigned printer, const char *title, const uint32_t *pixels, unsigned width, unsigned height, const struct cp_page *, const char *target, const struct cp_submit_options *);
struct cp_doc;
int cp_submit_doc_ex(const char *root, unsigned printer, const char *title, const struct cp_doc *, const struct cp_page *, const char *target, const struct cp_submit_options *);
/* Printer extension record <config>/printers.ext: the Comment and the default paper source of each printer (Windows
 * 98 printer Properties > General Comment, Paper/Setup source). A sidecar of the printer configuration, keyed by
 * the printer's slot and name (an entry whose name differs from the configured printer's is stale and ignored), so
 * the config and job records keep their layout. */
#define CP_COMMENT 64
#define CP_EXT_MAGIC 0x31585043u
struct cp_ext_entry { char name[64]; char comment[CP_COMMENT]; uint32_t source; };
struct cp_ext { uint32_t magic, version; struct cp_ext_entry printers[CP_PRINTERS]; };
int cp_ext_load(const char *root, struct cp_ext *);   /* defaults when absent; -1/errno when damaged */
/* The entry of the printer at `slot` of `config`, or NULL when it has none (absent or a different name). */
const struct cp_ext_entry *cp_ext_for(const struct cp_ext *, const struct cp_config *config, unsigned slot);
/* Stores name/comment/source for a slot (read-modify-write under the configuration lock). */
int cp_ext_set(const char *root, unsigned slot, const char *name, const char *comment, unsigned source);
/* Stream large raw jobs without loading them into memory. */
int cp_submit_file(const char *root, unsigned printer, const char *title, const char *source, const struct cp_page *, const char *target);
/* One bounded (1024 output bytes) background service step. EMF conversion
 * precedes delivery in the worker, bounded by the spool/player limits.
 * Returns 1 progress, 0 idle,
 * -1 error; offline jobs remain queued and are retried on later calls. */
int cp_service_step(const char *root);
/* The same step; *offline (if not NULL) counts the published, runnable jobs
 * whose output could not be opened or written in this pass (state Offline). */
/* fx-notify: called by cp_service_next when a job has printed every copy
 * (ok=1) or failed for good (ok=0, the job stays in the queue in error);
 * the background spooler turns it into a desktop notification. NULL: none. */
extern void (*cp_job_outcome)(const struct cp_job *job, const char *printer, unsigned printer_index, int ok);
int cp_service_next(const char *root, unsigned *offline);
/* Continuation 21: the same pass, also counting in *pending (if not NULL) the jobs whose network provider is working on its own thread (provider.h
 * CP_NETWORK_PENDING). Those jobs keep their state; 0 with *pending > 0 means "nothing to do until the provider rings the doorbell". */
int cp_service_pass(const char *root, unsigned *offline, unsigned *pending);
/* The worker sleeps until a producer rings its doorbell (Windows: AddJob ->
 * ScheduleJob hands the job to the spooler; it does not poll the folder).
 * After a job, control, pause/resume or configuration change is published,
 * producers send SIGCHLD to the PID in worker.lock/owner; the kernel's DOS
 * capture does the same. SIGCHLD because its default action is to ignore:
 * an owner record left by a crash or power loss names a PID that the next
 * boot may give to another program, which must never be terminated by a
 * doorbell (the worker has no children). Returns 0 when a worker was
 * signalled, -1 when none runs (the job waits for the next worker start).
 * An offline job is retried after CP_RETRY_MS (Windows 9x "Device not
 * selected" default, 15 s), never by a polling loop. */
#define CP_WORKER_OWNER "worker.lock/owner"
#ifndef CP_RETRY_MS
#define CP_RETRY_MS 15000u
#endif
/* Safety net for a producer path that publishes without ringing: an idle
 * worker also reads the folder once every CP_IDLE_RESCAN_MS (one readdir;
 * no slot is opened unless a published slot exists). */
#ifndef CP_IDLE_RESCAN_MS
#define CP_IDLE_RESCAN_MS 60000u
#endif
int cp_service_notify(const char *root);
int cp_service_lock(const char *root);
void cp_service_unlock(const char *root);
const char *cp_state_name(unsigned state);
#endif
