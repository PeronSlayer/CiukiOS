/* fx-selftest check table on the host: the production checks
 * (core/selftest_checks.c, vm/dosvm_selftest.c) and model run against
 * fake subsystems on a fake millisecond clock, in two machines:
 *   bare - no framebuffer, desktop, UART, ACPI/APM, optical, audio, NIC,
 *          USB or ATA: every device check SKIPs, only desktop.start fails;
 *   t23  - the owner's ThinkPad T23 profile (S3 SuperSavage 5333:8c2e,
 *          1024x768 panel, ATAPI CD on the secondary channel without a
 *          disc, ICH3-M UHCI, AC'97, APM 1.2 + ACPI 1.0, a DOS box that
 *          runs FSTEST.COM): every check PASSes but optical.disc (no disc).
 * Every check stays inside its bound, opens no file writable and keeps the
 * DOS box's overlay rule. argv[1] receives the t23 SELFTEST.LOG and serial
 * capture for the parser tests.
 * fx-selftest2: the basics (acceleration after the hardware paths, pointer
 * integrity, desktop frame time, large-file read cost, idle cost) PASS on the
 * t23 profile and SKIP on the bare one; test_basics replays the trial of T23
 * image 74f361b1 against each of them and every threshold at its edge.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/abi.h>
#include <ciuki/storage.h>
#include <ciuki/ata.h>
#include <ciuki/usb.h>
#include <ciuki/net.h>
#include <ciuki/audio.h>
#include <ciuki/audio_backend.h>
#include <ciuki/fbdev.h>
#include <ciuki/display.h>
#include <ciuki/display_driver.h>
#include <ciuki/biosvm.h>
#include <ciuki/thinkpad_ec.h>
#include <ciuki/power.h>
#include <ciuki/power_source.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/supervisor.h>
#include <ciuki/com.h>
#include <ciuki/dosvm.h>
#include <ciuki/process.h>
#include <ciuki/selftest.h>
#include <ciuki/security.h>
#include <ciuki/desktop.h>
#include <ciuki/files.h>
#include <ciuki/cpustat.h>
#include <ciuki/bootlog.h>
#include "dosvm_internal.h"

/* <stdlib.h> clashes with the kernel ABI's wait-status names. */
void exit(int) __attribute__((noreturn));

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
struct audio_state audio;
static bool t23, desktop_running, no_3d;
static uint64_t desktop_at, frames_at, display_at, session_observed_at;

/* ---- report sinks (as probes/selftest.c, without the disk) -------------- */
static char log_text[65536], serial_out[131072];
static unsigned seq;
static uint64_t op_now(void *ctx) { (void)ctx; return g_ticks; }
static void append(char *buf, size_t size, const char *s)
{
    size_t used = strlen(buf), n = strlen(s);
    CHECK(used + n + 1 < size);
    memcpy(buf + used, s, n + 1);
}
static void op_line(void *ctx, const char *line) { (void)ctx; append(log_text, sizeof(log_text), line); append(log_text, sizeof(log_text), "\n"); }
static void op_record(void *ctx, const char *event, const char *fields)
{
    (void)ctx;
    char line[300];
    int n = snprintf(line, sizeof(line), "CIUKI_TEST v=1 run=0badf00d seq=%06u probe=selftest event=%s%s%s",
                     ++seq, event, *fields ? " " : "", fields);
    CHECK(n > 0 && n <= 240);
    append(serial_out, sizeof(serial_out), line);
    append(serial_out, sizeof(serial_out), "\n");
}
static const struct selftest_ops ops = { 0, op_now, op_line, op_record, 0 };
static char details[SELFTEST_DETAIL_BYTES];
static size_t details_used;
void selftest_detail(const char *id, const char *fmt, ...)
{
    char tokens[SELFTEST_FIGURES];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(tokens, sizeof(tokens), fmt, ap);
    va_end(ap);
    selftest_model_detail(&ops, details, sizeof(details), &details_used, id, tokens);
}

/* ---- fake DOS box: COMMAND.COM prompt and FSTEST.COM's three stages ---- */
static struct dosvm fake_vm;
static bool dosbox_requested, vm_live_flag, vm_created, fs_active, overlay_exists;
static bool bad_dos_restore;
static uint64_t dosbox_at;
static enum { DOS_PROMPT, DOS_STAGE1, DOS_STAGE2 } dos_stage;
static uint8_t dos_mode;
static char typed[64];
static unsigned typed_len, fullscreen_entries, fsprog_runs;
static uint16_t text_cells[80 * 25];
static struct fb_device fb, dos_desktop_fb;
static const struct dosvm_key vm_key = { .id = 1, .generation = 7 };
static void draw_prompt(const char *before)
{
    for (unsigned i = 0; i < 80 * 25; i++) text_cells[i] = 0x0720;
    const char *rows[2] = { before, "C:\\APPS>" };
    for (unsigned r = 0; r < 2; r++)
        for (unsigned c = 0; rows[r] && rows[r][c]; c++) text_cells[r * 80 + c] = (uint16_t)(0x0700 | (uint8_t)rows[r][c]);
}
void selftest_request_dosbox(void) { dosbox_requested = true; dosbox_at = g_ticks; }
void selftest_device_running(void) { dosbox_requested = false; }
static void machine_tick(void)
{
    if (t23 && desktop_running && dosbox_requested && !vm_created && g_ticks - dosbox_at >= 1500) {
        vm_created = vm_live_flag = overlay_exists = true;
        memset(&fake_vm, 0, sizeof(fake_vm));
        fake_vm.info.key = vm_key;
        fake_vm.kernel = 2; fake_vm.window_input = true; fake_vm.overlay_created = true;
        snprintf(fake_vm.overlay_path, sizeof(fake_vm.overlay_path), "C:\\SYSTEM\\DOS\\VM%08x.COW", vm_key.generation);
        dos_stage = DOS_PROMPT; dos_mode = 3;
        draw_prompt("Ciuki DOS");
    }
}
void task_sleep_ms(uint32_t ms) { g_ticks += ms ? ms : 1; machine_tick(); }

/* ---- sec-user-06: the security figures ---------------------------------
 * The desktop answers the registry-backup request 1.5 s later (an
 * administrator's backup of 1180 ms); the secure attention conceals after
 * 400 ms (neutral 35 ms, trusted frame 410 ms) and LOGON's automatic menu
 * return restores the session 3.6 s after it (restore 220 ms). The session
 * activation at logon is restoration 1. */
static bool backup_requested, attention_sent;
static uint64_t backup_at, attention_at;
static struct grants_console_timing gate;
bool security_roles_active(void) { return t23; }
int input_selftest_attention(void) { CHECK(t23 && desktop_running); attention_sent = true; attention_at = g_ticks; return 0; }
void grants_console_timing(struct grants_console_timing *out)
{
    if (attention_sent && g_ticks - attention_at >= 400 && !gate.concealments) {
        gate.concealments = 1; gate.last_neutral_ms = gate.max_neutral_ms = 35; gate.last_trusted_ms = gate.max_trusted_ms = 410;
    }
    if (attention_sent && g_ticks - attention_at >= 3600 && gate.restorations == 1) {
        gate.restorations = 2; gate.last_restore_ms = 220; if (gate.max_restore_ms < 220) gate.max_restore_ms = 220;
    }
    *out = gate;
}
void selftest_request_registry_backup(void)
{
    CHECK(t23 && desktop_running);
    /* fx-accfix5: backup is requested only after all production DOS-window
     * checks have passed and their fullscreen/VM/overlay state is gone. */
    CHECK(strstr(log_text,"PASS dos.window ") && strstr(log_text,"PASS dos.return "));
    CHECK(vm_created && !vm_live_flag && !fs_active && !overlay_exists);
    backup_requested = true; backup_at = g_ticks;
}
/* fx-selftest2: the desktop's display answers, 0.6 s (two frames and the
 * 500 ms inventory poll) and 1.5 s (the scripted repaint) after the request. */
static bool accel_requested, frames_requested;
static uint64_t accel_request_at, frames_request_at;
static char accel_answer[200], frames_answer[240];
static bool answers_silent;
void selftest_request_figure(const char *request, const char *figure)
{
    CHECK(t23 && desktop_running && !fs_active);
    if (!strcmp(request, "accel-state")) { CHECK(!strcmp(figure, "desktop_accel")); accel_requested = true; accel_request_at = g_ticks; }
    else { CHECK(!strcmp(request, "frame-test") && !strcmp(figure, "desktop_frames")); frames_requested = true; frames_request_at = g_ticks; }
}
bool selftest_figure(const char *name, char *tokens, size_t size)
{
    if (!strcmp(name, "registry_backup")) {
        if (!backup_requested || g_ticks - backup_at < 1500) return false;
        snprintf(tokens, size, "backup_ms=1180 result=0 bytes=262144 files=9");
        return true;
    }
    if (answers_silent) return false;
    if (!strcmp(name, "desktop_accel") && accel_requested && g_ticks - accel_request_at >= 600) {
        accel_requested = false; snprintf(tokens, size, "%s", accel_answer); return true;
    }
    if (!strcmp(name, "desktop_frames") && frames_requested && g_ticks - frames_request_at >= 1500) {
        frames_requested = false; snprintf(tokens, size, "%s", frames_answer); return true;
    }
    return false;
}
struct dosvm *dosvm_client_first(uint32_t *owner) { if (!vm_live_flag) return 0; if (owner) *owner = 42; return &fake_vm; }
void dosvm_client_poll(void) {}
struct dosvm_key dosvm_key(const struct dosvm *v) { return v->info.key; }
bool dosvm_valid(struct dosvm_key k) { return vm_live_flag && k.id == vm_key.id && k.generation == vm_key.generation; }
struct dosvm_key dosvm_focused_key(void) { return vm_live_flag ? vm_key : (struct dosvm_key){0}; }
void dosvm_info(const struct dosvm *v, struct dosvm_info *out)
{
    memset(out, 0, sizeof(*out));
    out->key = v->info.key; out->dos_ready = true; out->dos_major = 7; out->dos_minor = 10; out->free_paragraphs = 0x9000;
}
bool dosvm_video_info(struct dosvm_key k, struct dosvm_video_info *out)
{
    if (!dosvm_valid(k)) return false;
    memset(out, 0, sizeof(*out)); out->mode = dos_mode; return true;
}
const uint16_t *dosvm_text(const struct dosvm *v, unsigned *cursor) { (void)v; if (cursor) *cursor = 88; return dos_mode == 3 ? text_cells : 0; }
bool dosvm_keyboard(struct dosvm_key k, uint16_t bios_key)
{
    if (!dosvm_valid(k)) return false;
    if (bios_key != 0x1C0D) {
        CHECK(dos_stage == DOS_PROMPT && typed_len + 1 < sizeof(typed));
        typed[typed_len++] = (char)bios_key; typed[typed_len] = 0;
        return true;
    }
    if (dos_stage == DOS_STAGE1) {
        dos_stage = DOS_STAGE2; fake_vm.vbe_mode = 0x101;
        /* Real VBE mode setting can enter full screen before the self-test
         * calls enter explicitly (fx-dosfsmode/fx-dosvesa). */
        dos_desktop_fb=fb;fb.width=640;fb.height=480;fb.bpp=8;fb.pitch=640;fs_active=true;
    }
    else if (dos_stage == DOS_STAGE2) { dos_stage = DOS_PROMPT; fake_vm.vbe_mode = 0; dos_mode = 3; draw_prompt("FSTEST done"); }
    else if (!strcmp(typed, "\\FSTEST.COM")) { dos_stage = DOS_STAGE1; dos_mode = 0x13; fsprog_runs++; }
    else if (!strcmp(typed, "EXIT")) { vm_live_flag = false; overlay_exists = false; }
    typed_len = 0; typed[0] = 0;
    return true;
}
int dosvm_fullscreen_enter(struct dosvm_key k)
{
    if (!dosvm_valid(k)) return -ESRCH;
    CHECK(dos_mode == 0x13);           /* FSTEST holds 13h or VBE 101h */
    fs_active = true; fullscreen_entries++;
    return 0;
}
int dosvm_fullscreen_leave(struct dosvm_key k, bool background)
{
    (void)k;CHECK(!background);
    if(fake_vm.vbe_mode) { fb=dos_desktop_fb;if(bad_dos_restore)fb.width=800; }
    fs_active=false;return 0;
}
bool dosvm_fullscreen_active(struct dosvm_key k) { return dosvm_valid(k) && fs_active; }
void dosvm_snapshot(struct dosvm_ledger *out) { memset(out, 0, sizeof(*out)); out->vms = vm_live_flag; out->pages = vm_live_flag ? 160 : 0; }
struct process *proc_find(uint32_t pid) { (void)pid; return 0; }
void proc_stop(struct process *p, int raw, uint32_t signal) { (void)p; (void)raw; (void)signal; CHECK(!"forced stop"); }

/* ---- storage: read-only views only ------------------------------------ */
static struct storage fake_storage;
static struct fat_volume *fake_c = (struct fat_volume *)&fake_storage;
static unsigned opens;
struct storage *storage_get(void) { return &fake_storage; }
/* fx-gap61 dos.mode: the T23 profile's installed CiukiDOS mode payload. */
static int dos_mode_case;   /* 0 good, 1 armed selector, 2 sector mismatch, 3 missing driver */
int dosvm_dos_mode_probe(struct dosvm_dos_mode_probe *p)
{
    memset(p, 0, sizeof(*p));
    if (!t23) return -5;
    p->kernel_bytes = 71812; p->selector = dos_mode_case == 1 ? 2 : 1; p->runs = 3; p->lba = 2049024;
    p->match = dos_mode_case != 2; p->missing = dos_mode_case == 3 ? 1u << 4 : 0;
    return 0;
}
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned drive) { (void)v; (void)t; CHECK(drive == 2); return 0; }
void vfs_table_destroy(struct vfs_table *t) { (void)t; }
/* fx-selftest2: C: as the canonical image ships it, in part: the largest
 * file is FluidR3_GM.sf2 (148,398,306 bytes, 36,231 clusters of 4 KiB). */
static const struct { const char *dir, *name; uint8_t attr; uint32_t size; } tree[] = {
    { "C:", "WINDOWS", 0x10, 0 }, { "C:", "SYSTEM", 0x10, 0 }, { "C:", "BOOT.CFG", 0x20, 512 },
    { "C:\\WINDOWS", ".", 0x10, 0 }, { "C:\\WINDOWS", "..", 0x10, 0 }, { "C:\\WINDOWS", "SYSTEM", 0x10, 0 },
    { "C:\\WINDOWS\\SYSTEM", ".", 0x10, 0 }, { "C:\\WINDOWS\\SYSTEM", "..", 0x10, 0 },
    { "C:\\WINDOWS\\SYSTEM", "FluidR3_Ciuki.sf2", 0x21, 18726708 },
    { "C:\\WINDOWS\\SYSTEM", "FluidR3_GM.sf2", 0x21, 148398306 },
    { "C:\\SYSTEM", ".", 0x10, 0 }, { "C:\\SYSTEM", "..", 0x10, 0 }, { "C:\\SYSTEM", "LOGS", 0x10, 0 },
    { "C:\\SYSTEM", "VMM.ELF", 0x20, 4951488 },
    { "C:\\SYSTEM\\LOGS", ".", 0x10, 0 }, { "C:\\SYSTEM\\LOGS", "..", 0x10, 0 },
    { "C:\\SYSTEM\\LOGS", "BOOTLOG.TXT", 0x20, 4194304 },
};
static bool tree_small;                    /* only files under 1 MiB */
#define LARGE_PATH "C:\\WINDOWS\\SYSTEM\\FluidR3_GM.sf2"
#define LARGE_NATIVE "/WINDOWS/SYSTEM/FluidR3_GM.sf2"
static uint64_t large_offset;
static unsigned native_reopen, dos_reopen; /* chain steps of a reopen; READ_FULL: the whole walk */
#define READ_FULL 0xffffffffu
static unsigned native_reads, dos_reads, read_ms;
static const struct vfs_request *current_request;
const struct vfs_request *fs_request_current(void) { return current_request; }
void fs_request_enter(struct fs_request_scope *s, const struct vfs_request *r) { s->request = current_request; current_request = r; }
void fs_request_leave(struct fs_request_scope *s) { current_request = s->request; }
/* The FAT link decodes of one 28-byte read: a cold read walks to the offset's
 * cluster from the first; a reopen walks what the fx-chainwalk runs leave. */
static void chain_read(unsigned *reads, unsigned reopen, uint64_t offset)
{
    unsigned walk = (unsigned)(offset / 4096u) + 1u;
    unsigned steps = !*reads || reopen == READ_FULL ? walk : reopen;
    ++*reads;
    CHECK(current_request && current_request->read_evidence && current_request->now && current_request->pause);
    current_request->read_evidence->chain_steps += steps;
    g_ticks += read_ms;
}
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{
    (void)t; (void)share; (void)attr;
    CHECK(flags == VFS_READ);          /* no check opens a file writable */
    opens++;
    if (t23 && !tree_small && !strcmp(path, LARGE_PATH)) { CHECK(!current_request); return 7; }
    return !strcmp(path, fake_vm.overlay_path) && overlay_exists ? 5 : -FS_ENOENT;
}
int vfs_close(struct vfs_table *t, int fd) { (void)t; (void)fd; return 0; }
int vfs_seek(struct vfs_table *t, int fd, int64_t offset, enum vfs_whence whence, uint64_t *position)
{ (void)t; CHECK(fd == 7 && whence == VFS_SEEK_SET && offset >= 0); large_offset = *position = (uint64_t)offset; return 0; }
int vfs_read(struct vfs_table *t, int fd, void *b, size_t n, size_t *done)
{
    (void)t;
    if (fd != 7) { (void)b; (void)n; *done = 0; return -FS_EIO; }
    CHECK(n == 28 && large_offset + n <= 148398306u);
    chain_read(&dos_reads, dos_reopen, large_offset);
    memset(b, 0x5a, n); *done = n;
    return 0;
}
static unsigned tree_dir(const char *pattern)
{
    size_t n = strlen(pattern);
    CHECK(n > 4 && !strcmp(pattern + n - 4, "\\*.*"));
    return (unsigned)(n - 4);
}
static int tree_next(struct vfs_find *f, struct fat_entry *e)
{
    for (; f->cursor < ARRAY_SIZE(tree); f->cursor++) {
        if (strlen(tree[f->cursor].dir) != f->directory || strncmp(tree[f->cursor].dir, f->pattern, f->directory)) continue;
        if (tree_small && tree[f->cursor].size >= (1u << 20)) continue;
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%s", tree[f->cursor].name);
        e->attr = tree[f->cursor].attr; e->size = tree[f->cursor].size;
        f->cursor++;
        return 0;
    }
    return -FS_ENOENT;
}
int vfs_find_first(struct vfs_table *t, const char *p, uint8_t m, struct vfs_find *f, struct fat_entry *e)
{
    (void)t;
    if (!t23 || p[0] != 'C') return -FS_ENOENT;
    CHECK(m == 0x37);
    memset(f, 0, sizeof(*f));
    f->directory = tree_dir(p); snprintf(f->pattern, sizeof(f->pattern), "%s", p);
    return tree_next(f, e);
}
int vfs_find_next(struct vfs_table *t, struct vfs_find *f, struct fat_entry *e) { (void)t; return t23 ? tree_next(f, e) : -FS_ENOENT; }
/* The native description path (px_open_locked + file_io_locked). */
static struct file_description native_description;
static struct px_node native_root, native_node;
static struct px_namespace native_space = { .root = &native_root };
static unsigned lock_depth, descriptions;
void vfs_lock(struct vfs *v, uint32_t drives) { (void)v; (void)drives; CHECK(!lock_depth); lock_depth++; }
void vfs_unlock(struct vfs *v) { (void)v; CHECK(lock_depth == 1); lock_depth--; }
struct file_description *file_description_new(uint32_t flags)
{
    CHECK(flags == O_RDONLY && !descriptions);   /* never writable, one at a time */
    descriptions++; memset(&native_description, 0, sizeof(native_description));
    return &native_description;
}
int file_description_close(struct file_description *d) { CHECK(d == &native_description && descriptions == 1); descriptions--; return 0; }
struct px_namespace *files_namespace_locked(struct vfs *v) { CHECK(lock_depth == 1 && v == &fake_storage.vfs); return &native_space; }
int px_open_locked(struct px_namespace *s, struct px_node *cwd, const char *path, uint32_t flags, struct file_description *d)
{
    CHECK(s == &native_space && cwd == &native_root && flags == O_RDONLY && lock_depth == 1);
    if (!t23 || tree_small || strcmp(path, LARGE_NATIVE)) return -ENOENT;
    native_node.kind = PX_FILE; native_node.entry.size = 148398306u; d->node = &native_node;
    return 0;
}
int px_error(int error) { return error; }
int vfs_identity_get(struct vfs *v, struct fat_volume *vol, struct fat_entry *e, struct vfs_file_identity **out)
{ (void)v; (void)vol; (void)e; (void)out; CHECK(!"no volume in the fake node"); return -EIO; }
int file_io_locked(struct file_description *d, void *b, size_t n, bool write, bool positioned, uint64_t offset, size_t *done)
{
    CHECK(d == &native_description && d->node == &native_node && !write && positioned && n == 28 && lock_depth == 1);
    chain_read(&native_reads, native_reopen, offset);
    memset(b, 0x5a, n); *done = n;
    return 0;
}
uint32_t fnv1a32(const void *data, size_t len, uint32_t h)
{ const uint8_t *p = data; for (size_t i = 0; i < len; i++) h = (h ^ p[i]) * 16777619u; return h; }
static struct ata_channel primary = { .index = 0 }, secondary = { .index = 1 };
static struct ata_device disk = { .channel = &primary, .present = true, .lba48 = true, .dma_enabled = true, .udma_mode = 5,
                                  .firmware_udma = 5, .model = "IBM-DJSA-220", .commands = 4000 };
static struct ata_device cd = { .channel = &secondary, .present = true, .atapi = true, .model = "TOSHIBA_DVD-ROM_SD-C2502",
                                .firmware = "1105", .packet_bytes = 12, .media = ATAPI_NO_MEDIUM, .ready_stage = "tur",
                                .sense_key = 2, .asc = 0x3a };
const struct ata_device *ata_inventory_get(unsigned ch, unsigned unit)
{
    if (!t23 || unit) return 0;
    return ch == 0 ? &disk : ch == 1 ? &cd : 0;
}

/* ---- display service --------------------------------------------------- */
static struct fb_device saved_fb;
static struct biosvm_video_state vbe_state;
static bool frame_pending;
/* fx-kmod K2 (KM10.7.1 "Convert"): the bound provider's qualification
 * report operation; the self-test reaches it only under a binding entry. */
static void fake_qualification_report(struct display_3d_report *out);
static const struct display_driver savage = { .id = "s3savage", .name = "S3 SuperSavage",
                                              .qualification_report = fake_qualification_report };
static unsigned entries_live, entries_taken, entries_refused;
static bool entry_refuse;
bool display_driver_enter(struct display_binding_ref *token)
{
    if (entry_refuse) { entries_refused++; return false; }
    *token = (struct display_binding_ref){1, 1}; entries_live++; entries_taken++; return true;
}
void display_driver_leave(const struct display_binding_ref *token)
{ CHECK(token->index == 1 && entries_live); entries_live--; }
static struct pci_func savage_pci = { .vendor = 0x5333, .device = 0x8c2e };
const struct fb_device *fbdev_get(void) { return &fb; }
const struct display_driver *display_driver_bound(void) { return t23 ? &savage : 0; }
const struct pci_func *display_driver_owner(void) { return t23 ? &savage_pci : 0; }
int display_check_begin(uint16_t id)
{
    CHECK(!desktop_running);           /* mode checks run before the desktop */
    for (unsigned i = 0; i < g_boot.display.mode_count; i++)
        if (g_boot.display.modes[i].id == id) {
            saved_fb = fb;
            fb.width = g_boot.display.modes[i].width; fb.height = g_boot.display.modes[i].height;
            fb.bpp = (uint8_t)g_boot.display.modes[i].bpp; fb.pitch = g_boot.display.modes[i].pitch;
            fb.mode_id = id; fb.generation++;
            g_ticks += 120;
            return 0;
        }
    return -EOPNOTSUPP;
}
int display_check_end(void) { uint32_t generation = fb.generation; fb = saved_fb; fb.generation = generation + 1; g_ticks += 90; return 0; }
bool display_fullscreen_supported(uint16_t mode) { return t23 && (mode == 0x101 || mode == 0x13); }
int display_fullscreen_begin(uint16_t mode)
{
    CHECK(desktop_running && t23 && (mode == 0x101 || mode == 0x13));
    vbe_state.queries++; vbe_state.saves++; vbe_state.bytes = 3776;
    g_ticks += 180;
    return 0;
}
int display_fullscreen_end(void) { vbe_state.restores++; frame_pending = true; g_ticks += 150; return 0; }
/* fx-selftest2: mode-set failures since boot (the trial: framebuffer-begin EIO). */
static uint32_t mode_failures;
static int lease_error;                    /* the lease's mode set fails with it */
static unsigned lease_calls;
static uint16_t lease_mode_seen;
void display_selftest_info(struct display_selftest_info *out)
{
    if (frame_pending) frame_pending = false;  /* the desktop repaints on the next look */
    *out = (struct display_selftest_info){ .desktop_frames = desktop_running && g_ticks >= frames_at ? 40 : 0, .last_provider = 2,
        .mode_failures = mode_failures, .failed_mode = mode_failures ? lease_mode_seen : 0,
        .failed_error = mode_failures ? -5 : 0, .failed_stage = mode_failures ? "framebuffer-begin" : 0 };
}
bool display_fullscreen_active(void) { return fs_active; }
int display_present_selftest(uint16_t mode, uint32_t hold_ms, struct display_lease_selftest *out)
{
    CHECK(t23 && desktop_running && !fs_active && hold_ms == 500);
    *out = (struct display_lease_selftest){ .mode = mode, .desktop_mode = fb.mode_id, .before_generation = fb.generation };
    lease_calls++; lease_mode_seen = mode;
    if (lease_error == -EBUSY) return -EBUSY;   /* a lease or full screen in progress: no step ran */
    if (lease_error) {
        /* T23 74f361b1: every lease after the abandoned stop, framebuffer-begin EIO. */
        mode_failures++; out->set = -EIO; out->width = fb.width; out->height = fb.height; out->bpp = fb.bpp;
        g_ticks += 40;
        return -EIO;
    }
    for (unsigned i = 0; i < g_boot.display.mode_count; i++)
        if (g_boot.display.modes[i].id == mode) {
            out->width = g_boot.display.modes[i].width; out->height = g_boot.display.modes[i].height;
            out->bpp = g_boot.display.modes[i].bpp;
        }
    out->set_ms = 420; out->restore_ms = 380; out->lease_generation = fb.generation + 1;
    g_ticks += 420 + hold_ms + 380;
    fb.generation += 2; out->restored_mode = fb.mode_id;
    frame_pending = true;                  /* the revoke's repaint request */
    return 0;
}
/* The accelerator's session evidence and the driver's cursor read-back. */
static struct fbdev_selftest accel_model;
static int cursor_model;                   /* the read-back: 1, 0 or -errno */
int fbdev_selftest(struct fbdev_selftest *out, bool read_cursor)
{
    *out = accel_model;
    if (!t23) { memset(out, 0, sizeof(*out)); out->cursor = -ENODEV; return -ENODEV; }
    out->cursor = !out->driver_evidence ? -ENODEV : read_cursor ? cursor_model : -ENODEV;
    return 0;
}
void biosvm_video_state_snapshot(struct biosvm_video_state *out) { *out = vbe_state; }
void biosvm_last_failure(struct biosvm_failure *out) { memset(out, 0, sizeof(*out)); }
static bool engine_quarantined;            /* fx-selftest2: the driver's recorded quarantine */
static uint64_t engine_use_at;
static bool engine_never_used, engine_not_ready, engine_disabled, engine_software;
void display_driver_info(struct ciuki_display_engine_info *info)
{
    uint32_t version = info->version, size = info->size;
    memset(info, 0, sizeof(*info)); info->version = version; info->size = size;
    if (!t23) return;
    info->kind = CIUKI_ENGINE_NATIVE; info->ready = info->native_used = info->cpu_ready = 1;
    snprintf(info->driver_id, sizeof(info->driver_id), "s3savage");
    snprintf(info->reason, sizeof(info->reason), "active");
    if (engine_never_used || g_ticks < engine_use_at) info->native_used = 0;
    if (engine_not_ready) info->ready = 0;
    if (engine_software) {
        info->kind = CIUKI_ENGINE_SOFTWARE;
        snprintf(info->reason, sizeof(info->reason), "no_driver");
    }
    if (engine_quarantined) {
        info->kind = CIUKI_ENGINE_SOFTWARE; info->ready = 0; info->quarantined = 1;
        snprintf(info->reason, sizeof(info->reason), "render3d_fault");
    }
    if (info->native_used) for (unsigned i = 0; i < CIUKI_ENGINE_OPERATIONS; i++) info->native[i] = 100 + i;
}
bool display_accel_disabled(const char **reason) { (void)reason; return engine_disabled; }
static bool r3d_unreadable;
/* The strings stand for the module's rodata: the operation copies them
 * (display_report_text) and a test poisons them after the call. */
static char module_result[16], module_reason[40], module_marker[16], module_phase[5][24];
static unsigned report_calls;
/* After the call the "module" strings are overwritten (an unloaded module's
 * rodata): every record the self-test prints later must come from its copy. */
static void poison_module_strings(void)
{
    memset(module_result, 'X', sizeof(module_result) - 1); memset(module_reason, 'X', sizeof(module_reason) - 1);
    memset(module_marker, 'X', sizeof(module_marker) - 1);
    for (unsigned i = 0; i < 5; i++) memset(module_phase[i], 'X', sizeof(module_phase[i]) - 1);
}
static void fake_qualification_report(struct display_3d_report *out)
{
    CHECK(entries_live == 1);            /* KM10.3: only between display_driver_enter and _leave */
    report_calls++;
    out->present = t23;                  /* the T23's adapter has the qualified backend */
    if (!t23 || no_3d) return;           /* no_3d: the 2D activation never scheduled it */
    if (r3d_unreadable) {
        /* fx-accellost: a refusal before the first 3D write names the register. */
        *out = (struct display_3d_report){ .present = true, .scheduled = true, .finished = true, .error = -ENXIO,
            .failed_phase = 1, .expected = 0x00048584u, .actual = 0xffffffffu };
        strcpy(module_result, "blocked"); strcpy(module_reason, "state_unreadable"); strcpy(module_marker, "clear");
        display_report_text(out->result, sizeof(out->result), module_result);
        display_report_text(out->reason, sizeof(out->reason), module_reason);
        display_report_text(out->marker, sizeof(out->marker), module_marker);
        poison_module_strings();
        return;
    }
    *out = (struct display_3d_report){ .present = true, .scheduled = true, .finished = true, .qualified = true, .fullsize = true,
        .perspective = true, .depth24 = true, .color565 = true, .elapsed_us = 2400000, .packets = 3100,
        .triangles = 1800, .copies = 12, .heap_bytes = 4194304, .required = 3145728, .free_vram = 5242880,
        .largest_vram = 4194304, .texture_bytes = 1048576, .phase_count = 5 };
    strcpy(module_result, "qualified"); strcpy(module_reason, "pixel_depth_copy_guards_restore"); strcpy(module_marker, "clear");
    display_report_text(out->result, sizeof(out->result), module_result);
    display_report_text(out->reason, sizeof(out->reason), module_reason);
    display_report_text(out->marker, sizeof(out->marker), module_marker);
    static const char *const names[] = { "prepare", "marker_begin", "pixel", "depth", "marker_clear" };
    for (unsigned i = 0; i < 5; i++) {
        strcpy(module_phase[i], names[i]);
        display_report_text(out->phases[i].name, sizeof(out->phases[i].name), module_phase[i]);
        out->phases[i].us = 1000 * (i + 1);
    }
    poison_module_strings();
}
int w32_render3d_selftest(struct render3d_selftest *out, uint32_t timeout_ms)
{
    CHECK(timeout_ms && timeout_ms <= 8000);
    *out = (struct render3d_selftest){ .width = 64, .height = 64, .expected = 0xFF00FF00u, .stage = t23 ? "done" : "context" };
    if (!t23) return out->error = -EOPNOTSUPP;
    out->hardware = true; out->actual = out->expected; out->elapsed_ms = 18; g_ticks += 18;
    return 0;
}

/* ---- serial, memory, desktop ------------------------------------------ */
void serial_snapshot(struct serial_stats *out)
{
    memset(out, 0, sizeof(*out));
    out->present = t23; out->probe_result = t23 ? SERIAL_PROBE_OK : SERIAL_PROBE_UNKNOWN;
    out->accepted = out->sent = seq * 180u;
}
unsigned serial_fifo_size(void) { return t23 ? 16 : 0; }
/* COM1 from the BIOS data area, as com_bda_discover admits it on the T23. */
bool com_snapshot(unsigned i, struct ciuki_com_status *out, const char **reason)
{
    if (!t23 || i) return false;
    *out = (struct ciuki_com_status){ .number = 1, .base = 0x3f8, .irq = 4, .origin = CIUKI_COM_BDA, .flags = CIUKI_COM_READY };
    if (reason) *reason = "Qualified UART; exclusive native COM available.";
    return true;
}
bool ledger_reconcile(void) { return true; }
void ledger_snapshot(struct mm_ledger *out) { memset(out, 0, sizeof(*out)); out->zone[ZONE_NORMAL].free = 30000; out->zone[ZONE_DMA].free = 2000; }
void kheap_snapshot(struct kheap_ledger *out) { *out = (struct kheap_ledger){ .pages = 96, .in_use = 200000, .peak = 260000 }; }
uint32_t pmm_free_count(void) { return 32000; }
uint32_t pmm_total_usable(void) { return 65000; }
uint32_t pmm_refusals(void) { return 0; }
uint32_t supervisor_desktop_pid(void) { return desktop_running && g_ticks >= desktop_at ? 77 : 0; }
/* fx-selftest2: the scheduler's cumulative window counters and the boot-log
 * writer. Per mille figures are exact per tick; switches and log bytes step
 * once every 10 s, so a 10,000 ms window sees exactly one step. */
static unsigned idle_pm_model, device_pm_model, irq_pm_model, switches_10s, log_10s;
void cpu_totals_snapshot(struct cpu_totals *out)
{
    uint64_t t = g_ticks;
    *out = (struct cpu_totals){ .cycles = t * 1000u, .idle = t * idle_pm_model, .device = t * device_pm_model,
        .irq = t * irq_pm_model, .switches = (t / 10000u) * switches_10s, .per_ms = 1000u };
}
void bootlog_snapshot(struct bootlog_stats *out)
{
    memset(out, 0, sizeof(*out));
    out->bytes_written = (g_ticks / 10000u) * log_10s; out->writes = (g_ticks / 10000u) * (log_10s ? log_10s / 4096u + 1u : 0u);
}
/* The logon session's desktop owns the display some time after the trusted
 * logon screen's first frames (acc-selftest 2026-10-29: about 30 s on QEMU). */
static uint64_t session_at;
bool security_console_created(uint64_t *ms)
{
    if (!t23 || g_ticks < session_at || g_ticks < session_observed_at) return false;
    *ms = session_at;
    return true;
}
uint32_t grants_display_pid(void) { return desktop_running && g_ticks >= session_at && g_ticks >= display_at ? 78 : 0; }
uint32_t supervisor_desktop_deaths(void) { return 0; }
uint32_t supervisor_desktop_restarts(void) { return 0; }

/* ---- power ------------------------------------------------------------- */
void apm_platform_selftest(struct apm_selftest *out)
{
    *out = (struct apm_selftest){ .attempted = true, .finished = true, .state = t23 ? 4 : 1, .connected = t23,
        .capabilities_valid = t23, .version = t23 ? 0x0102 : 0, .flags = t23 ? 0x0003 : 0, .capabilities = t23 ? 0x000F : 0,
        .units = t23 ? 1 : 0, .reason = t23 ? "connected" : "no_apm_bios" };
}
bool power_s5_fallback_qualified(void) { return t23; }
const char *power_s5_fallback_state(void) { return t23 ? "qualified" : "absent"; }
bool power_s5_fallback_data(struct acpi_soft_off *out)
{
    if (!t23) return false;
    *out = (struct acpi_soft_off){ .pm1a_cnt = 0x1004, .slp_typa = 7, .slp_typb = 7, .fadt_revision = 1,
                                   .smi_cmd = 0xB2, .acpi_enable = 0xF0, .sci_int = 9, .flags = 0x2D };
    return true;
}
void power_source_snapshot(struct power_source_snapshot *out)
{ memset(out, 0, sizeof(*out)); out->provider = 1; out->active = t23; out->status.ac = 1; out->status.percent = 87; }
void thinkpad_ec_smbios_snapshot(struct thinkpad_ec_smbios *out)
{
    memset(out, 0, sizeof(*out));
    out->verdict = t23 ? "thinkpad" : "not_thinkpad"; out->valid = t23; out->eligible = t23;
    if (t23) { strcpy(out->vendor, "IBM"); strcpy(out->product, "2647NG1"); strcpy(out->bios_version, "1AET69WW (1.09 )"); }
}
int thinkpad_ec_poll_state(void) { return t23 ? 500 : -ENODEV; }

/* ---- audio ------------------------------------------------------------- */
static struct audio_stream stream;
static int midi_token;
int audio_stream_open(struct audio_stream **out) { if (!audio.ready) return -ENODEV; memset(&stream, 0, sizeof(stream)); *out = &stream; return 0; }
void audio_stream_close(struct audio_stream *s) { CHECK(s == &stream && !s->midi); }
int audio_stream_enqueue(struct audio_stream *s, const void *b, uint32_t bytes)
{
    (void)b; CHECK(bytes % 4 == 0);
    if (bytes > 2048) bytes = 2048;
    s->accepted += bytes / 4;
    audio.played_output += bytes / 4;
    if (s->draining && s->accepted >= s->drain_goal) { s->drain_latched = true; s->drain_output = audio.played_output; }
    return (int)bytes;
}
void audio_backend_snapshot(struct audio_transport *t) { static uint64_t irqs; memset(t, 0, sizeof(*t)); t->irqs = irqs += 12; }
int audio_midi_write(struct audio_stream *s, struct ciuki_midi_data *m)
{ s->midi = (struct audio_midi *)&midi_token; m->accepted = m->bytes; return 0; }
void audio_midi_close(struct audio_stream *s) { s->midi = 0; }
bool audio_midi_active(struct audio_stream *s) { (void)s; return false; }

/* ---- network and USB ---------------------------------------------------- */
static uint64_t lease_at;
void net_state_snapshot(struct ciuki_net_state *out)
{
    memset(out, 0, sizeof(*out));
    if (!t23) return;
    out->present = 1; out->state = CIUKI_NET_RUNNING; out->link = CIUKI_NET_LINK_UP;
    snprintf(out->driver, sizeof(out->driver), "e100");
    memcpy(out->mac, "\x00\x02\xb3\x11\x22\x33", 6);
    out->address_configured = g_ticks >= lease_at;
    if (out->address_configured) memcpy(out->ipv4, "\xc0\xa8\x01\x17", 4);
}
void net_settings_get(unsigned i, struct ciuki_net_config *cfg) { (void)i; memset(cfg, 0, sizeof(*cfg)); cfg->enabled = cfg->dhcp = 1; }
int net_stack_dhcp_error(unsigned i) { (void)i; return 0; }
/* fx-gap61 NW-1 network.adapters: the T23 profile's PCI network controller
 * (8086:1031, ICH3-M PRO/100 VE, docs/design/hardware-id-coverage.md) bound
 * to e100, beside a host bridge and the Savage. The subsystem and revision
 * are this fake's values, not a T23 measurement (the check exists to take one). */
static struct pci_func pci_fake[3] = {
    { .bus = 0, .dev = 0, .fn = 0, .vendor = 0x8086, .device = 0x1130, .class_code = 0x06 },
    { .bus = 1, .dev = 0, .fn = 0, .vendor = 0x5333, .device = 0x8c2e, .class_code = 0x03 },
    { .bus = 2, .dev = 8, .fn = 0, .vendor = 0x8086, .device = 0x1031, .sub_vendor = 0x1014, .sub_device = 0x0209,
      .revision = 0x42, .class_code = 0x02 },
};
static bool nic_unbound;
static struct netif nic_fake;
unsigned pci_count(void) { return t23 ? 3 : 0; }
const struct pci_func *pci_get(unsigned i) { return t23 && i < 3 ? &pci_fake[i] : 0; }
unsigned net_count(void) { return t23 && !nic_unbound ? 1 : 0; }
struct netif *net_get(unsigned i)
{
    if (!net_count() || i) return 0;
    nic_fake.driver = &net_e100; nic_fake.pci = pci_fake[2]; nic_fake.running = true;
    return &nic_fake;
}
const struct netif_driver net_e100 = { .name = "e100" };
static struct usb_host hosts[3];
unsigned usb_count(void) { return t23 ? 3 : 0; }
const struct usb_host *usb_get(unsigned i) { return t23 && i < 3 ? &hosts[i] : 0; }

/* ---- the run ------------------------------------------------------------ */
static void machine(bool profile)
{
    t23 = profile; desktop_running = false;
    desktop_at = frames_at = display_at = session_observed_at = 0;
    session_at = UINT64_MAX;
    g_ticks = 5000; seq = 0; log_text[0] = serial_out[0] = 0; details_used = 0; details[0] = 0;
    memset(&g_boot, 0, sizeof(g_boot)); memset(&audio, 0, sizeof(audio)); memset(&fb, 0, sizeof(fb));
    memset(&fake_storage, 0, sizeof(fake_storage)); memset(&vbe_state, 0, sizeof(vbe_state));
    memset(hosts, 0, sizeof(hosts));
    vm_created = vm_live_flag = dosbox_requested = fs_active = overlay_exists = false;
    bad_dos_restore = false;
    fullscreen_entries = fsprog_runs = opens = 0;
    backup_requested = attention_sent = false;   /* sec-user-06 */
    memset(&gate, 0, sizeof(gate)); gate.restorations = 1; gate.last_restore_ms = gate.max_restore_ms = 180;
    fake_storage.ready = true; fake_storage.vfs.volumes[2] = fake_c;
    /* fx-selftest2: a healthy accelerated session (the trial's working
     * window: caps=3 vram_rows=1280 pointer=hw), a contiguous large file
     * after fx-chainwalk, an idle desktop. */
    accel_model = (struct fbdev_selftest){ .initialized = true, .accelerated = true, .capabilities = 3,
        .offscreen_rows = 1280, .driver_evidence = true, .cursor = -ENODEV };
    cursor_model = 1; engine_quarantined = r3d_unreadable = false;
    mode_failures = 0; lease_error = 0; lease_calls = 0; lease_mode_seen = 0;
    accel_requested = frames_requested = answers_silent = false;
    snprintf(accel_answer, sizeof(accel_answer), "caps=3 vram_rows=1280 pointer=hw shown=1 accel=1 frames=2 complete=1");
    snprintf(frames_answer, sizeof(frames_answer), "full=4 full_composite_us=96000 full_present_us=30000 move=16 "
             "move_composite_us=1800 move_present_us=2600 move_copies=16 move_bytes=48000 window=652x512 step=24 complete=1");
    tree_small = false; native_reopen = 0; dos_reopen = 2; native_reads = dos_reads = 0; read_ms = 2;
    current_request = 0; lock_depth = descriptions = 0;
    idle_pm_model = 962; device_pm_model = 6; irq_pm_model = 11; switches_10s = 9000; log_10s = 8192;
    if (!profile) return;
    g_boot.uart_state = 1; g_boot.uart_base = 0x3F8; g_boot.uart_divisor = 1;
    g_boot.flags = CBI_F_EDID_VALID | CBI_F_SELF_TEST;
    g_boot.edid[56] = 0x00; g_boot.edid[58] = 0x40; g_boot.edid[59] = 0x00; g_boot.edid[61] = 0x30; /* 1024x768 */
    memset(g_boot.edid+1,255,6);g_boot.edid[8]=0x4c;g_boot.edid[9]=0x2d;
    g_boot.edid[18]=1;g_boot.edid[19]=3;g_boot.edid[24]=2;
    g_boot.edid[54]=0x64;g_boot.edid[55]=0x19;g_boot.edid[57]=0x40;g_boot.edid[58]|=1;g_boot.edid[60]=38;
    unsigned edid_sum=0;for (unsigned i=0;i<127;i++) edid_sum+=g_boot.edid[i];g_boot.edid[127]=(uint8_t)-edid_sum;
    g_boot.acpi_rsdp_phys = 0xF6B50;
    g_boot.display.vbe_version = 0x300; g_boot.display.vram_bytes = 8u << 20;
    snprintf(g_boot.display.oem, sizeof(g_boot.display.oem), "S3 Incorporated. M7 BIOS");
    snprintf(g_boot.display.vendor, sizeof(g_boot.display.vendor), "S3 Incorporated.");
    snprintf(g_boot.display.product, sizeof(g_boot.display.product), "SuperSavage/IXC 1014");
    static const struct ciuki_boot_display_mode modes[] = {
        { 0x101, 640, 480, 8, 640, 1, 0 }, { 0x112, 640, 480, 32, 2560, 1, 0 },
        { 0x111, 640, 480, 16, 1280, 1, 0 }, { 0x105, 1024, 768, 8, 1024, 1, 0 },
        { 0x117, 1024, 768, 16, 2048, 1, 0 }, { 0x118, 1024, 768, 32, 4096, 1, 0 },
        { 0x103, 800, 600, 8, 800, 0, 0 },
    };
    memcpy(g_boot.display.modes, modes, sizeof(modes));
    g_boot.display.mode_count = ARRAY_SIZE(modes);
    fb = (struct fb_device){ .width = 1024, .height = 768, .pitch = 2048, .size = 1536u << 10, .phys = 0xF0000000u,
                             .bpp = 16, .mode_id = 0x117, .present = true, .generation = 3 };
    fake_storage.optical_bindings[1].device = &cd;
    audio.ready = audio.backend_touched = true; audio.backend_name = "ac97"; audio.reason = "running";
    audio.backend_pci.vendor = 0x8086; audio.backend_pci.device = 0x2485;
    static const uint16_t uhci[3] = { 0x2482, 0x2484, 0x2487 };
    for (unsigned i = 0; i < 3; i++) {
        hosts[i].pci.vendor = 0x8086; hosts[i].pci.device = uhci[i]; hosts[i].pci.prog_if = 0x00;
        hosts[i].ready = hosts[i].scanned = hosts[i].irq_attached = true; hosts[i].ports = 2;
    }
    hosts[0].device_count = 1;
    hosts[0].devices[0] = (struct usb_device){ .present = true, .configured = true, .address = 1,
                                               .vendor = 0x046d, .product = 0xc00e, .class_code = 0 };
    lease_at = g_ticks + 30000;        /* the lease arrives during the run */
}
static void run(bool profile, bool unscheduled_3d, const char *folder)
{
    machine(profile);
    no_3d = unscheduled_3d;
    static struct selftest_result r1[40], r2[40];   /* PHASE_MAX (probes/selftest.c) */
    struct selftest_summary s;
    selftest_model_begin(&ops, &s, "0badf00d", "12345678", "1.0.1 alpha");
    selftest_checks_begin();
    uint64_t began = g_ticks;
    CHECK(selftest_phase1_count <= 40 && selftest_phase2_count <= 40);
    selftest_model_run(&ops, selftest_phase1, selftest_phase1_count, r1, &s);
    desktop_running = profile;         /* supervisor_bootstrap starts the desktop */
    session_at = g_ticks + 25000;      /* autologon after the logon screen */
    selftest_model_run(&ops, selftest_phase2, selftest_phase2_count, r2, &s);
    selftest_model_end(&ops, &s, details);
    uint64_t took = g_ticks - began;
    unsigned limit_total = 0;
    const struct { const struct selftest_check *table; unsigned count; const struct selftest_result *results; } phases[] = {
        { selftest_phase1, selftest_phase1_count, r1 }, { selftest_phase2, selftest_phase2_count, r2 } };
    for (unsigned p = 0; p < 2; p++)
        for (unsigned i = 0; i < phases[p].count; i++) {
            const struct selftest_check *c = &phases[p].table[i];
            const struct selftest_result *r = &phases[p].results[i];
            limit_total += c->limit_ms;
            if (r->ms > c->limit_ms || selftest_has_token(r->figures, "deadline_exceeded"))
                fprintf(stderr, "%s overran: %u > %u\n", c->id, r->ms, c->limit_ms);
            CHECK(r->ms <= c->limit_ms);
            const char *expected = "SKIP";
            if (!strncmp(c->id, "memory.", 7) || !strcmp(c->id, "security.kdf")) expected = "PASS";  /* the CPU alone */
            else if (profile && no_3d && !strcmp(c->id, "display.3d_qualification")) expected = "FAIL";
            else if (profile && no_3d && !strcmp(c->id, "display.gl_draw")) expected = "SKIP";
            else if (profile) expected = !strcmp(c->id, "optical.disc") ? "SKIP" : "PASS";
            else if (!strcmp(c->id, "desktop.start")) expected = "FAIL";
            if (strcmp(selftest_status_text(r->status), expected))
                fprintf(stderr, "%s: %s %s (expected %s)\n", c->id, selftest_status_text(r->status), r->figures, expected);
            CHECK(!strcmp(selftest_status_text(r->status), expected));
            if (r->status == SELFTEST_SKIP) CHECK(selftest_has_token(r->figures, "reason"));
            if (!strcmp(c->id, "desktop.start")) CHECK(strstr(r->figures, profile ? "logon_ms=25000" : "reason=no_logon"));
        }
    CHECK(took <= limit_total);
    printf("%s: %u passed, %u failed, %u skipped in %llu ms (bounds %u ms), %u records\n",
           profile ? no_3d ? "t23 without 3D" : "t23" : "bare",
           s.passed, s.failed, s.skipped, (unsigned long long)took, limit_total, seq);
    if (profile && no_3d) {
        /* An unscheduled qualification fails after its 15 s grace, not 60 s. */
        CHECK(strstr(log_text, "FAIL display.3d_qualification ms=15000 wait_ms=15000 scheduled=0 active=0 engine_kind=2 "));
        CHECK(strstr(log_text, " reason=not_scheduled\n") && strstr(log_text, "SKIP display.gl_draw ms=0 reason=3d_not_qualified"));
        return;
    }
    if (profile) {
        /* fx-isoselftest3: the wall bound includes ten minutes for logon;
         * automatic logon still completes in the original expected time. */
        CHECK(took < 120000 && limit_total <= 1320000);
        CHECK(fsprog_runs == 1 && fullscreen_entries == 2 && !vm_live_flag && !overlay_exists && !fs_active);
        CHECK(strstr(log_text, "PASS dos.return ") && strstr(log_text, " overlay_left=0"));
        CHECK(strstr(log_text, "PASS display.fs_640x480x8 ") && strstr(log_text, " provider=firmware"));
        CHECK(strstr(log_text, "PASS display.vbe_state ms=0 bytes=3776 "));
        CHECK(strstr(log_text, "SKIP optical.disc ms=0 media=no_medium reason=no_disc"));
        CHECK(strstr(log_text, "display.info line=0 modes=101:640x480x8,112:640x480x32,"));
        CHECK(strstr(log_text, "display.3d_qualification p0=prepare:1000:0 "));
        CHECK(strstr(log_text, "PASS network.dhcp ") && strstr(log_text, " address=192.168.1.23 "));
        CHECK(strstr(log_text, "PASS network.adapters ") && strstr(log_text, " adapters=1 bound=1 unbound=0 running=1 quarantined=0"));
        CHECK(strstr(log_text, " kernel_present=1 probe_result=1 fifo=16 com_ports=1 bda_ports=1 com=1:3f8:4:bda:ready"));
        CHECK(strstr(log_text, "PASS audio.silent_stream ") && strstr(log_text, " frames=24000 stream_ms="));
        CHECK(strstr(log_text, " consumed=1 midi_ms="));
        CHECK(strstr(log_text, " model=TOSHIBA_DVD-ROM_SD-C2502\n"));
        CHECK(fb.width == 1024 && fb.height == 768 && fb.mode_id == 0x117);
        /* sec-user-06 */
        CHECK(strstr(log_text, "PASS security.kdf ") && strstr(log_text, " iterations=10000 runs=5 "));
        CHECK(strstr(log_text, "PASS security.registry_backup ") && strstr(log_text, " answered=1 wait_ms=1500 backup_ms=1180 result=0 bytes=262144 deadline_ms=5000"));
        CHECK(strstr(log_text, "PASS security.lock_latency ") &&
              strstr(log_text, " path=attention concealed=1 restored=1 wait_ms=3600 neutral_ms=35 trusted_ms=410 restore_ms=220 "));
        /* fx-selftest2: the desktop is 1024x768x16 here, so the lease sets the
         * directive's 1024x768x32 (118h) and restores 117h. */
        CHECK(lease_calls == 1 && lease_mode_seen == 0x118);
        CHECK(strstr(log_text, "PASS display.win32_mode ") && strstr(log_text, " mode=0x118 desktop_mode=0x117 result=0 suspend=0 set=0 set_ms=420 lease=1024x768x32 "));
        CHECK(strstr(log_text, "PASS display.accel_after ") && strstr(log_text, " caps=3 offscreen_rows=1280 desktop=1 desktop_caps=3 vram_rows=1280 pointer=hw stop_failed=0 abandoned=0 "));
        CHECK(strstr(log_text, "PASS display.pointer ") && strstr(log_text, " desktop=1 caps=3 cursor=1 shown=1 evidence=1 pointer=hw\n"));
        CHECK(strstr(log_text, "PASS desktop.frame_time ") && strstr(log_text, " full_us=126000 move_us=4400 full_limit_us=393216 move_limit_us=16667\n"));
        CHECK(strstr(log_text, "desktop.frame_time full=4 full_composite_us=96000 "));
        CHECK(strstr(log_text, "PASS storage.large_read ") && strstr(log_text, " size=148398306 entries=17 ") &&
              strstr(log_text, " file=/WINDOWS/SYSTEM/FluidR3_GM.sf2 native_cycles=48 native_cold_steps=36231 native_reopen_max=0 ") &&
              strstr(log_text, " dos_cycles=48 dos_cold_steps=36231 dos_reopen_max=2 "));
        CHECK(native_reads == 48 && dos_reads == 48 && !descriptions && !lock_depth && !current_request);
        CHECK(strstr(log_text, "PASS system.idle ") && strstr(log_text, " window_ms=10000 idle_pm=962 device_pm=6 irq_pm=11 interactive_pm=0 normal_pm=21 switches_s=900 log_bytes=8192 log_writes=3 drained=1 "));
    } else {
        CHECK(s.passed == 3 && s.failed == 1 && s.skipped == selftest_phase1_count + selftest_phase2_count - 4);
        CHECK(strstr(log_text, "FAIL desktop.start ") && strstr(log_text, " reason=no_desktop"));
        CHECK(opens == 0 && !dosbox_requested && !vm_created);
    }
    if (folder) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.LOG", folder, profile ? "T23" : "BARE");
        FILE *out = fopen(path, "wb"); CHECK(out); fputs(log_text, out); fclose(out);
        snprintf(path, sizeof(path), "%s/%s-serial.txt", folder, profile ? "t23" : "bare");
        out = fopen(path, "wb"); CHECK(out); fputs(serial_out, out); fclose(out);
    }
}

/* Retain the real KDF and advance only the fixture clock to model slower CPUs. */
static uint32_t kdf_ms;
int __real_pbkdf2_hmac_sha256(const void *, size_t, const void *, size_t, uint32_t, uint8_t[32]);
int __wrap_pbkdf2_hmac_sha256(const void *key, size_t key_bytes, const void *salt,
                            size_t salt_bytes, uint32_t iterations, uint8_t out[32])
{
    int error = __real_pbkdf2_hmac_sha256(key, key_bytes, salt, salt_bytes, iterations, out);
    g_ticks += kdf_ms;
    return error;
}
static void test_kdf_timing(void)
{
    const struct selftest_check *kdf = NULL;
    for (unsigned i = 0; i < selftest_phase2_count; i++)
        if (!strcmp(selftest_phase2[i].id, "security.kdf")) { CHECK(!kdf); kdf = &selftest_phase2[i]; }
    CHECK(kdf && kdf->limit_ms == 8000);
    static const struct { uint32_t ms; unsigned runs; bool warning; enum selftest_status status; } cases[] = {
        { 1000, 5, false, SELFTEST_PASS }, { 1200, 5, true, SELFTEST_PASS },
        { 2200, 2, true, SELFTEST_PASS }, { 9000, 1, true, SELFTEST_FAIL }
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
        machine(false); kdf_ms = cases[i].ms;
        struct selftest_summary summary;
        struct selftest_result result;
        selftest_model_begin(&ops, &summary, "0badf00d", "12345678", "test");
        selftest_model_run(&ops, kdf, 1, &result, &summary);
        CHECK(result.status == cases[i].status);
        char token[32]; snprintf(token, sizeof(token), "runs=%u ", cases[i].runs);
        CHECK(strstr(result.figures, token));
        CHECK(!!strstr(result.figures, "warning=WARN") == cases[i].warning);
        CHECK(selftest_has_token(result.figures, "deadline_exceeded") == (cases[i].status == SELFTEST_FAIL));
        if (cases[i].status == SELFTEST_PASS) CHECK(result.ms <= 8000);
    }
    kdf_ms = 0;
    puts("KDF timing: threshold, WARN, partial sampling and deadline enforced");
}

/* ---- fx-selftest2: the trial and every threshold at its edge ----------- */
static const struct selftest_check *check_named(const char *id)
{
    for (unsigned i = 0; i < selftest_phase2_count; i++) if (!strcmp(selftest_phase2[i].id, id)) return &selftest_phase2[i];
    CHECK(!"no such check");
    return 0;
}
/* The T23 profile with its desktop and session up, baselines taken. */
static void desktop_machine(void)
{
    machine(true); desktop_running = true; session_at = 0;
    selftest_checks_begin();
}
static struct selftest_result one(const char *id)
{
    const struct selftest_check *c = check_named(id);
    struct selftest_summary summary; struct selftest_result r;
    selftest_model_begin(&ops, &summary, "0badf00d", "12345678", "test");
    selftest_model_run(&ops, c, 1, &r, &summary);
    if (r.ms > c->limit_ms) fprintf(stderr, "%s overran: %u > %u\n", id, r.ms, c->limit_ms);
    CHECK(r.ms <= c->limit_ms && !selftest_has_token(r.figures, "deadline_exceeded"));
    return r;
}
static void test_logon_timing(void)
{
    /* Real check and model, independent session creation, desktop launch,
     * frame and activation clocks; no credentials or logon bypass. */
    static const struct {
        uint64_t logon, desktop, frames, display, observed;
        const char *reason;
        uint32_t elapsed, logon_ms;
    } cases[] = {
        { 0, 0, 0, 0, 0, 0, 0, 0 },                      /* autologon already done */
        { 25000, 25000, 25000, 25000, 0, 0, 25000, 25000 },
        { 120000, 125000, 130000, 135000, 0, 0, 135000, 120000 },
        { 600000, 601000, 601000, 601000, 0, 0, 601000, 600000 },
        { 600010, 600010, 600010, 600010, 0, "no_logon", 600000, 600000 },
        { UINT64_MAX, 0, 0, 0, 0, "no_logon", 600000, 600000 },
        { 120000, UINT64_MAX, 120000, 120000, 0, "no_desktop", 209800, 120000 },
        { 120000, 120000, UINT64_MAX, 120000, 0, "no_frame", 209800, 120000 },
        { 120000, 120000, 120000, UINT64_MAX, 0, "no_session", 209800, 120000 },
        /* Observing a session late must not restart its startup deadline. */
        { 100000, 200000, 200000, 200000, 150000, "no_desktop", 189800, 100000 },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
        desktop_machine();
        uint64_t start = g_ticks;
        session_at = cases[i].logon == UINT64_MAX ? UINT64_MAX : start + cases[i].logon;
        desktop_at = cases[i].desktop == UINT64_MAX ? UINT64_MAX : start + cases[i].desktop;
        frames_at = cases[i].frames == UINT64_MAX ? UINT64_MAX : start + cases[i].frames;
        display_at = cases[i].display == UINT64_MAX ? UINT64_MAX : start + cases[i].display;
        session_observed_at = start + cases[i].observed;
        struct selftest_result r = one("desktop.start");
        CHECK(r.status == (cases[i].reason ? SELFTEST_FAIL : SELFTEST_PASS));
        if (cases[i].reason) {
            char token[64]; snprintf(token, sizeof(token), "reason=%s", cases[i].reason);
            CHECK(strstr(r.figures, token));
        } else CHECK(!selftest_has_token(r.figures, "reason"));
        char token[64]; snprintf(token, sizeof(token), "logon_ms=%u", cases[i].logon_ms);
        CHECK(strstr(r.figures, token));
        CHECK(r.ms == cases[i].elapsed);
    }
    /* A session created before the check cannot acquire a fresh 90 s. */
    desktop_machine(); session_at = 0; g_ticks = 100000;
    struct selftest_result old = one("desktop.start");
    CHECK(old.status == SELFTEST_FAIL && old.ms == 0);
    puts("fx-isoselftest3: bounded logon wait, exact session deadline, frames and display ownership");
}
static void expect(const char *id, const struct selftest_result *r, enum selftest_status status, const char *reason)
{
    char token[80];
    snprintf(token, sizeof(token), "reason=%s", reason ? reason : "");
    bool ok = r->status == status && (reason ? strstr(r->figures, token) != 0 : !selftest_has_token(r->figures, "reason"));
    if (!ok) fprintf(stderr, "%s: %s %s (expected %s %s)\n", id, selftest_status_text(r->status), r->figures,
                     selftest_status_text(status), reason ? reason : "");
    CHECK(ok);
}
#define EXPECT(id, status, reason) do { struct selftest_result r_ = one(id); expect(id, &r_, status, reason); } while (0)
static unsigned basics_cases;
static void frames_case(const char *answer, enum selftest_status status, const char *reason)
{
    desktop_machine(); snprintf(frames_answer, sizeof(frames_answer), "%s", answer);
    EXPECT("desktop.frame_time", status, reason); basics_cases++;
}
static void idle_case(unsigned idle, unsigned device, unsigned irq, unsigned switches, unsigned log, enum selftest_status status,
                      const char *reason)
{
    desktop_machine();
    idle_pm_model = idle; device_pm_model = device; irq_pm_model = irq; switches_10s = switches; log_10s = log;
    EXPECT("system.idle", status, reason); basics_cases++;
}
static void read_case(unsigned native, unsigned ms, enum selftest_status status, const char *reason)
{
    desktop_machine(); native_reopen = native; read_ms = ms;
    EXPECT("storage.large_read", status, reason); basics_cases++;
    CHECK(!descriptions && !lock_depth && !current_request);
}
static void test_basics(void)
{
    /* fx-idle43: img43 checked a ready engine before the session's first
     * frame. A real desktop draw 40 ms later must pass without counting
     * driver setup/diagnostics. A permanently unused engine still fails. */
    desktop_machine(); engine_use_at = g_ticks + 40;
    struct selftest_result engine_result = one("display.2d_engine");
    expect("display.2d_engine", &engine_result, SELFTEST_PASS, 0);
    CHECK(g_ticks == engine_use_at && strstr(engine_result.figures, "native_used=1"));
    engine_use_at = 0; engine_never_used = true;
    engine_result = one("display.2d_engine");
    expect("display.2d_engine", &engine_result, SELFTEST_FAIL, "unused");
    CHECK(engine_result.ms >= 2800 && engine_result.ms <= 3000);
    engine_not_ready = true;
    engine_result = one("display.2d_engine");
    expect("display.2d_engine", &engine_result, SELFTEST_FAIL, "not_ready");
    CHECK(!engine_result.ms); engine_not_ready = false;
    engine_disabled = true;
    engine_result = one("display.2d_engine");
    expect("display.2d_engine", &engine_result, SELFTEST_SKIP, "disabled");
    CHECK(!engine_result.ms); engine_disabled = false;
    engine_software = true;
    engine_result = one("display.2d_engine");
    expect("display.2d_engine", &engine_result, SELFTEST_SKIP, "no_driver");
    CHECK(!engine_result.ms); engine_software = engine_never_used = false;
    puts("fx-idle43 2D: delayed presenter use passes; unused fails within 3s; failed/disabled/software engines return immediately PASS");

    /* Win32 lease: the desktop already at 1024x768x32 leases 640x480x32 (112h,
     * Quake III Demo's lease in the trial); the trial's framebuffer-begin EIO. */
    desktop_machine();
    fb.mode_id = 0x118; fb.bpp = 32; fb.pitch = 4096;
    struct selftest_result r = one("display.win32_mode");
    expect("display.win32_mode", &r, SELFTEST_PASS, 0);
    CHECK(strstr(r.figures, "mode=0x112 desktop_mode=0x118 ") && lease_mode_seen == 0x112);
    desktop_machine(); lease_error = -EIO;
    r = one("display.win32_mode");
    expect("display.win32_mode", &r, SELFTEST_FAIL, "mode_set");
    CHECK(strstr(r.figures, " failed_mode=0x118 failed_error=-5 failed_stage=framebuffer-begin"));
    desktop_machine(); lease_error = -EBUSY;
    EXPECT("display.win32_mode", SELFTEST_FAIL, "refused");
    basics_cases += 3;

    /* Acceleration: T23 74f361b1 after the Savage probe's state_unreadable
     * and the refused stops: abandoned, quarantined, caps=0, software pointer. */
    desktop_machine();
    accel_model = (struct fbdev_selftest){ .initialized = true, .blocked = true, .driver_evidence = true,
        .blocks = 1, .stop_failures = 3, .stop_abandoned = 3, .last_stop_error = -5, .recover_refused = 1,
        .last_recover_error = -5, .last_recover_trigger = "render3d_fault", .last_recover_why = "stop_refused",
        .stop_resets = 3, .stop_reset_error = -5 };
    engine_quarantined = r3d_unreadable = true; mode_failures = 4; lease_mode_seen = 0x112;
    snprintf(accel_answer, sizeof(accel_answer), "caps=0 vram_rows=0 pointer=sw shown=0 accel=1 frames=2 complete=1");
    r = one("display.accel_after");
    expect("display.accel_after", &r, SELFTEST_FAIL, "abandoned");
    CHECK(strstr(r.figures, " caps=0 offscreen_rows=0 desktop=1 desktop_caps=0 vram_rows=0 pointer=sw stop_failed=3 abandoned=3 quarantines=0 blocks=1 mode_failed=4 recovered=0 recover_refused=1 stop_resets=3 quarantined=1 state=render3d_fault stop_error=-5 r3d=state_unreadable:00048584:ffffffff reason=abandoned"));
    CHECK(strstr(details, "display.accel_after stop_error=-5 stop_reset_error=-5\n"));
    CHECK(strstr(details, "display.accel_after failed_mode=0x112 failed_error=-5 failed_stage=framebuffer-begin\n"));
    CHECK(strstr(details, "display.accel_after recover_error=-5 recoveries=0 recover_trigger=render3d_fault recover_why=stop_refused\n"));
    CHECK(strstr(details, "display.accel_after r3d_phase=1 r3d_expected=00048584 r3d_actual=ffffffff r3d_result=blocked r3d_reason=state_unreadable\n"));
    basics_cases++;
    static const struct { const char *answer; uint32_t latches, recovered, stops, modes; bool silent; const char *reason; } accel[] = {
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 1, 1, 0, 0, false, "quarantined_during_run" },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 0, 0, 1, 0, false, "stop_failed" },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 0, 0, 0, 1, false, "mode_set_failed" },
        { "caps=0 vram_rows=0 pointer=sw shown=0", 0, 0, 0, 0, false, "desktop_unaccelerated" },
        { "caps=3 vram_rows=0 pointer=hw shown=1", 0, 0, 0, 0, false, "no_vram_cache" },
        { "caps=3 vram_rows=1280 pointer=sw shown=0", 0, 0, 0, 0, false, "software_pointer" },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 0, 0, 0, 0, true, "no_desktop_answer" },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 0, 0, 0, 0, false, 0 },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(accel); i++) {
        desktop_machine();
        snprintf(accel_answer, sizeof(accel_answer), "%s", accel[i].answer);
        accel_model.quarantine_latches = accel[i].latches; accel_model.recover_scheduled = accel[i].recovered;
        accel_model.stop_failures = accel_model.stop_refused = accel[i].stops; mode_failures = accel[i].modes;
        answers_silent = accel[i].silent;
        EXPECT("display.accel_after", accel[i].reason ? SELFTEST_FAIL : SELFTEST_PASS, accel[i].reason);
        basics_cases++;
    }
    /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 4): only final
     * stop failures. Two transient refusals (the reap-first order of a
     * game's close) settled by the retry pass and are reported; one still
     * unsettled fails; a refusal from before the run that this run settled
     * is not this run's; an unsafe or abandoned stop always fails. */
    desktop_machine();
    accel_model.stop_failures = accel_model.stop_refused = accel_model.stop_retried = 2;
    r = one("display.accel_after");
    expect("display.accel_after", &r, SELFTEST_PASS, 0);
    CHECK(strstr(r.figures, " stop_failed=0 ") && strstr(r.figures, " stop_retried=2") && !strstr(r.figures, "stop_error="));
    desktop_machine();
    accel_model.stop_failures = accel_model.stop_refused = 3; accel_model.stop_retried = 2; accel_model.last_stop_error = -16;
    r = one("display.accel_after");
    expect("display.accel_after", &r, SELFTEST_FAIL, "stop_failed");
    CHECK(strstr(r.figures, " stop_failed=1 ") && strstr(r.figures, " stop_error=-16") && strstr(r.figures, " stop_retried=2"));
    machine(true); desktop_running = true; session_at = 0;
    accel_model.stop_failures = accel_model.stop_refused = 1; accel_model.stop_retried = 0;
    selftest_checks_begin();                       /* the refusal happened before the run */
    accel_model.stop_retried = 1;                  /* and is settled during it */
    r = one("display.accel_after");
    expect("display.accel_after", &r, SELFTEST_PASS, 0);
    CHECK(strstr(r.figures, " stop_failed=0 ") && !strstr(r.figures, "stop_retried="));
    desktop_machine();
    accel_model.stop_failures = 2; accel_model.stop_refused = accel_model.stop_retried = 1; accel_model.stop_unsafe = 1;
    EXPECT("display.accel_after", SELFTEST_FAIL, "stop_failed");
    basics_cases += 4;

    /* Pointer: the trial's frozen hardware copy beside the software pointer. */
    static const struct { const char *answer; unsigned caps; int cursor; bool evidence, silent; enum selftest_status status; const char *reason; } pointer[] = {
        { "caps=0 vram_rows=0 pointer=sw shown=0", 0, 1, true, false, SELFTEST_FAIL, "hw_cursor_visible" },
        { "caps=0 vram_rows=0 pointer=sw shown=0", 0, 1, true, true, SELFTEST_FAIL, "hw_cursor_visible" },
        { "caps=3 vram_rows=1280 pointer=hiding shown=1", 3, 1, true, false, SELFTEST_FAIL, "hw_cursor_visible" },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 3, 0, true, false, SELFTEST_FAIL, "hw_cursor_hidden" },
        { "caps=0 vram_rows=0 pointer=sw shown=0", 0, 0, true, false, SELFTEST_PASS, 0 },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 3, 1, false, false, SELFTEST_SKIP, "no_readback" },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 3, -EBUSY, true, false, SELFTEST_SKIP, "cursor_unreadable" },
        { "caps=3 vram_rows=1280 pointer=hw shown=1", 3, 1, true, true, SELFTEST_SKIP, "no_desktop_answer" },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(pointer); i++) {
        desktop_machine();
        snprintf(accel_answer, sizeof(accel_answer), "%s", pointer[i].answer);
        accel_model.capabilities = pointer[i].caps; accel_model.driver_evidence = pointer[i].evidence;
        cursor_model = pointer[i].cursor; answers_silent = pointer[i].silent;
        EXPECT("display.pointer", pointer[i].status, pointer[i].reason);
        basics_cases++;
    }

    /* Frame time: one 60 Hz frame per move frame; twice the software full frame. */
    frames_case("full=4 full_composite_us=96000 full_present_us=30000 move=16 move_composite_us=6667 move_present_us=10000 complete=1",
                SELFTEST_PASS, 0);
    frames_case("full=4 full_composite_us=96000 full_present_us=30000 move=16 move_composite_us=6667 move_present_us=10001 complete=1",
                SELFTEST_FAIL, "move_frame_time");
    /* The trial's software path (fx-accellost: 30 MB/s upload, 8.5 px/us). */
    frames_case("full=4 full_composite_us=92000 full_present_us=105000 move=16 move_composite_us=3000 move_present_us=45000 "
                "move_copies=0 move_bytes=1340000 window=652x512 step=24 complete=1", SELFTEST_FAIL, "move_frame_time");
    frames_case("full=4 full_composite_us=293216 full_present_us=100000 move=0 window=none complete=1", SELFTEST_PASS, 0);
    frames_case("full=4 full_composite_us=293216 full_present_us=100001 move=0 window=none complete=1", SELFTEST_FAIL, "full_frame_time");
    frames_case("full=2 full_composite_us=96000 full_present_us=30000 move=0 window=none complete=0", SELFTEST_FAIL, "incomplete");
    desktop_machine(); answers_silent = true;
    EXPECT("desktop.frame_time", SELFTEST_FAIL, "no_answer"); basics_cases++;

    /* Large-file reads before any DOS VM ran: the native path only. */
    read_case(0, 2, SELFTEST_PASS, 0);
    CHECK(strstr(log_text, " native_reopen_max=0 ") && strstr(log_text, " dos=not_run"));
    read_case(READ_FULL, 2, SELFTEST_FAIL, "native_reopen_walk");       /* before fx-chainwalk */
    CHECK(strstr(log_text, " native_cycles=3 native_cold_steps=36231 native_reopen_max=36230 "));
    read_case(32, 2, SELFTEST_PASS, 0);
    read_case(33, 2, SELFTEST_FAIL, "native_reopen_walk");
    read_case(0, 100, SELFTEST_PASS, 0);
    read_case(0, 101, SELFTEST_FAIL, "native_slow_read");
    desktop_machine(); tree_small = true;
    EXPECT("storage.large_read", SELFTEST_SKIP, "no_large_file"); basics_cases++;
    CHECK(strstr(log_text, " size=512 ") && !native_reads);   /* BOOT.CFG: nothing of 1 MiB or more */

    /* Idle: the trial's figures fail every bound; each bound at its edge. */
    idle_case(777, 125, 13, 73000, 327680, SELFTEST_FAIL, "device_work,switch_rate,log_volume,idle_low");
    CHECK(strstr(log_text, " window_ms=10000 idle_pm=777 device_pm=125 irq_pm=13 interactive_pm=0 normal_pm=85 switches_s=7300 log_bytes=327680 "));
    idle_case(850, 50, 10, 30000, 65536, SELFTEST_PASS, 0);
    idle_case(849, 50, 10, 30000, 65536, SELFTEST_FAIL, "idle_low");
    idle_case(850, 51, 10, 30000, 65536, SELFTEST_FAIL, "device_work");
    idle_case(850, 50, 10, 30010, 65536, SELFTEST_FAIL, "switch_rate");
    idle_case(850, 50, 10, 30000, 65537, SELFTEST_FAIL, "log_volume");
    printf("fx-selftest2 basics: %u trial and threshold cases\n", basics_cases);
}
/* The whole table on the T23 profile in the state of the trial (image
 * 74f361b1, bfb587cd): the six basics FAIL with the trial's reasons beside
 * the 3D and 2D checks. TRIAL.LOG and trial-serial.txt feed the parser tests. */
static void run_trial(const char *folder)
{
    machine(true);
    static struct selftest_result r1[40], r2[40];
    struct selftest_summary s;
    selftest_model_begin(&ops, &s, "0badf00d", "bfb587cd", "1.0.1 alpha");
    selftest_checks_begin();
    selftest_model_run(&ops, selftest_phase1, selftest_phase1_count, r1, &s);
    desktop_running = true; session_at = g_ticks + 25000;
    /* The session the owner found: the probe's state_unreadable refusal, the
     * 2D engine quarantined by the 3D owner, every stop refused (abandoned
     * three times), a frozen hardware cursor, the software desktop, whole-
     * chain reads on every reopen, the idle CPU of the [cpu] windows. */
    accel_model = (struct fbdev_selftest){ .initialized = true, .blocked = true, .driver_evidence = true, .blocks = 1,
        .stop_failures = 3, .stop_abandoned = 3, .last_stop_error = -5, .recover_refused = 1, .last_recover_error = -5,
        .last_recover_trigger = "render3d_fault", .last_recover_why = "stop_refused", .stop_resets = 3, .stop_reset_error = -5 };
    engine_quarantined = r3d_unreadable = true; lease_error = -EIO; cursor_model = 1;
    snprintf(accel_answer, sizeof(accel_answer), "caps=0 vram_rows=0 pointer=sw shown=0 accel=1 frames=2 complete=1");
    snprintf(frames_answer, sizeof(frames_answer), "full=4 full_composite_us=92000 full_present_us=105000 move=16 "
             "move_composite_us=3000 move_present_us=45000 move_copies=0 move_bytes=1340000 window=652x512 step=24 complete=1");
    native_reopen = dos_reopen = READ_FULL;
    idle_pm_model = 777; device_pm_model = 125; irq_pm_model = 13; switches_10s = 73000; log_10s = 327680;
    selftest_model_run(&ops, selftest_phase2, selftest_phase2_count, r2, &s);
    selftest_model_end(&ops, &s, details);
    static const struct { const char *id, *reason; } basics[] = {
        { "display.win32_mode", "mode_set" }, { "display.accel_after", "abandoned" },
        { "display.pointer", "hw_cursor_visible" }, { "desktop.frame_time", "move_frame_time" },
        { "storage.large_read", "native_reopen_walk" }, { "system.idle", "device_work,switch_rate,log_volume,idle_low" },
        { "display.3d_qualification", "not_qualified" }, { "display.2d_engine", "quarantined" },
    };
    for (unsigned i = 0; i < selftest_phase2_count; i++) {
        CHECK(r2[i].ms <= selftest_phase2[i].limit_ms);
        bool listed = false;
        for (unsigned k = 0; k < ARRAY_SIZE(basics); k++)
            if (!strcmp(selftest_phase2[i].id, basics[k].id)) { listed = true; expect(basics[k].id, &r2[i], SELFTEST_FAIL, basics[k].reason); }
        if (!listed && r2[i].status == SELFTEST_FAIL) fprintf(stderr, "trial: unexpected FAIL %s %s\n", selftest_phase2[i].id, r2[i].figures);
        CHECK(listed || r2[i].status != SELFTEST_FAIL);
    }
    CHECK(s.failed == ARRAY_SIZE(basics));
    CHECK(strstr(log_text, "Self-test complete: 32 passed, 8 failed, 2 skipped\n"));
    printf("t23 trial 74f361b1: %u passed, %u failed, %u skipped\n", s.passed, s.failed, s.skipped);
    if (folder) {
        char path[512];
        snprintf(path, sizeof(path), "%s/TRIAL.LOG", folder);
        FILE *out = fopen(path, "wb"); CHECK(out); fputs(log_text, out); fclose(out);
        snprintf(path, sizeof(path), "%s/trial-serial.txt", folder);
        out = fopen(path, "wb"); CHECK(out); fputs(serial_out, out); fclose(out);
    }
}
/* After a run whose dos.window started a VM: the DOS file path is measured. */
static void test_basics_dos(void)
{
    CHECK(selftest_dos_ran());
    desktop_machine(); dos_reopen = READ_FULL;                         /* fx-chainwalk round 1 */
    EXPECT("storage.large_read", SELFTEST_FAIL, "dos_reopen_walk");
    CHECK(strstr(log_text, " native_reopen_max=0 ") && strstr(log_text, " dos_cycles=3 dos_cold_steps=36231 dos_reopen_max=36230 "));
    desktop_machine(); dos_reopen = 32;
    EXPECT("storage.large_read", SELFTEST_PASS, 0);
    puts("fx-selftest2 basics: DOS file path after a DOS VM run");
}
static void test_dos_restoration(void)
{
    desktop_machine();
    EXPECT("dos.window",SELFTEST_PASS,0);
    EXPECT("dos.fullscreen_13h",SELFTEST_PASS,0);
    bad_dos_restore=true;
    EXPECT("dos.fullscreen_101h",SELFTEST_FAIL,"desktop_mode");
    puts("fx-accreg: automatic DOS VBE entry accepts the original desktop and rejects a wrong restore");
}

/* fx-gap61 DOS-9: dos.mode on the T23 profile and each refusal. */
static void test_dos_mode(void)
{
    desktop_machine(); dos_mode_case = 0;
    EXPECT("dos.mode", SELFTEST_PASS, 0);
    CHECK(strstr(log_text, "PASS dos.mode ") && strstr(log_text, " payload_missing=0x0 kernel_bytes=71812 selector=disarmed map_error=0 lba=2049024 runs=3 match=1"));
    desktop_machine(); dos_mode_case = 1; EXPECT("dos.mode", SELFTEST_FAIL, "selector_armed");
    desktop_machine(); dos_mode_case = 2; EXPECT("dos.mode", SELFTEST_FAIL, "physical_mismatch");
    desktop_machine(); dos_mode_case = 3; EXPECT("dos.mode", SELFTEST_FAIL, "payload_missing");
    machine(false); dos_mode_case = 0; EXPECT("dos.mode", SELFTEST_SKIP, "no_storage");
    puts("fx-gap61 dos.mode: payload, one-shot selector and whole-disk sector map; refusals named");
}

/* fx-gap61 NW-1: network.adapters records each network controller's IDs. */
static void test_nic_ids(void)
{
    machine(true);
    EXPECT("network.adapters", SELFTEST_PASS, 0);
    CHECK(strstr(log_text, "PASS network.adapters ") && strstr(log_text, " first=8086:1031 first_subsystem=1014:0209 first_revision=42 adapters=1 bound=1 unbound=0 running=1 quarantined=0"));
    CHECK(strstr(details, "network.adapters index=0 location=02:08.0 pci=8086:1031 subsystem=1014:0209 revision=42 class=020000 running=1 quarantined=0 driver=e100"));
    machine(true); nic_unbound = true;
    EXPECT("network.adapters", SELFTEST_PASS, 0);
    CHECK(strstr(details, " running=0 quarantined=0 driver=none") && strstr(log_text, " bound=0 unbound=1 "));
    nic_unbound = false;
    machine(false); EXPECT("network.adapters", SELFTEST_SKIP, "no_adapter");
    puts("fx-gap61 network.adapters: PCI vendor/device/subsystem/revision and driver of each network controller");
}

/* fx-piixmwdma rounds 1-2: storage.ata names a multiword DMA unit (mwdma=,
 * disk0_mwdma=; udma= stays -1) and a Linux ATA_QUIRK_NODMA unit, which runs
 * PIO (nodma_quirk=1). */
static void test_ata_modes(void)
{
    const struct ata_device saved = disk;
    machine(true);
    EXPECT("storage.ata", SELFTEST_PASS, 0);
    CHECK(strstr(log_text, "PASS storage.ata ms=0 disk0_dma=1 disk0_udma=5 disk0_mwdma=-1 disk0_errors=0 disks=1 atapi=1 dma_devices=1 faulted=0"));
    CHECK(strstr(details, "storage.ata channel=0 unit=0 atapi=0 lba48=1 dma=1 udma=5 mwdma=-1 nodma_quirk=0 firmware_udma=5 "));
    CHECK(strstr(details, "storage.ata channel=1 unit=0 atapi=1 lba48=0 dma=0 udma=-1 mwdma=-1 nodma_quirk=0 firmware_udma=0 "));
    disk.mwdma = true; disk.udma_mode = 2;
    machine(true);
    EXPECT("storage.ata", SELFTEST_PASS, 0);
    CHECK(strstr(log_text, "PASS storage.ata ms=0 disk0_dma=1 disk0_udma=-1 disk0_mwdma=2 disk0_errors=0 disks=1 atapi=1 dma_devices=1 faulted=0"));
    CHECK(strstr(details, "storage.ata channel=0 unit=0 atapi=0 lba48=1 dma=1 udma=-1 mwdma=2 nodma_quirk=0 firmware_udma=5 "));
    disk.dma_enabled = false; disk.mwdma = false; disk.quirks = ATA_QUIRK_NODMA;
    cd.quirks = ATA_QUIRK_NODMA;
    machine(true);
    EXPECT("storage.ata", SELFTEST_PASS, 0);
    CHECK(strstr(log_text, "PASS storage.ata ms=0 disk0_dma=0 disk0_udma=-1 disk0_mwdma=-1 disk0_errors=0 disks=1 atapi=1 dma_devices=0 faulted=0"));
    CHECK(strstr(details, "storage.ata channel=0 unit=0 atapi=0 lba48=1 dma=0 udma=-1 mwdma=-1 nodma_quirk=1 firmware_udma=5 "));
    CHECK(strstr(details, "storage.ata channel=1 unit=0 atapi=1 lba48=0 dma=0 udma=-1 mwdma=-1 nodma_quirk=1 firmware_udma=0 "));
    disk = saved; cd.quirks = 0;
    puts("fx-piixmwdma storage.ata: udma=/mwdma=/disk0_mwdma= per DMA class, nodma_quirk=1 for a Linux NODMA unit");
}

/* fx-kmod K2 (KM10.3, KM10.7.1 "Convert"): the 3D check reads the report
 * through the bound provider's operation, inside one binding entry; a
 * refused entry (the binding is stopping) reads as no 3D backend and calls
 * no module code. The runs above balanced every entry and printed copies
 * (the module strings were poisoned after each call). */
static void test_report3d_entry(void)
{
    const struct selftest_check *c3 = 0;
    for (unsigned i = 0; i < selftest_phase2_count && !c3; i++)
        if (!strcmp(selftest_phase2[i].id, "display.3d_qualification")) c3 = &selftest_phase2[i];
    for (unsigned i = 0; i < selftest_phase1_count && !c3; i++)
        if (!strcmp(selftest_phase1[i].id, "display.3d_qualification")) c3 = &selftest_phase1[i];
    CHECK(c3 && report_calls && entries_taken >= report_calls && !entries_live);
    machine(true); no_3d = false; r3d_unreadable = false;
    unsigned calls = report_calls, refused = entries_refused;
    struct selftest_result r = {0};
    entry_refuse = true;
    c3->run(0, c3, g_ticks + 60000, &r);
    entry_refuse = false;
    CHECK(r.status == SELFTEST_SKIP && strstr(r.figures, "no_3d_backend"));
    CHECK(report_calls == calls && entries_refused > refused && !entries_live);
    printf("PASS kmod report3d: the qualification report is the provider operation, read under a binding entry "
           "(%u calls, %u entries, balanced); copies printed after the module strings were poisoned; a refused "
           "entry reads no_3d_backend with no module call\n", report_calls, entries_taken);
}
int main(int argc, char **argv)
{
    test_logon_timing();
    test_kdf_timing();
    test_dos_mode();
    test_nic_ids();
    test_ata_modes();
    test_basics();
    run(false, false, argc > 1 ? argv[1] : 0);
    run(true, true, 0);
    run(true, false, argc > 1 ? argv[1] : 0);
    test_basics_dos();
    test_dos_restoration();
    run_trial(argc > 1 ? argv[1] : 0);
    test_report3d_entry();
    printf("selftest checks: 0 failures\n");
    return 0;
}
