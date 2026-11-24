/* F3 video row (directive f3-02): per-VM virtual VGA and its presenter.
 * VMVIDEO.COM draws six deterministic stages (text 80x25/80x50, mode 13h,
 * Mode X, mode 12h, text restored); the controller hashes the complete
 * 640x480 presenter frame of each stage at a fixed blink/cursor clock. The
 * suite compares the digests with goldens computed by tests/host/dosvm_test.c
 * from the same patterns. Guest text never supplies the verdict.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/probe.h>
#include <ciuki/dosvm.h>
#include <ciuki/task.h>
#include <ciuki/storage.h>
#include <ciuki/sha256.h>
#include <ciuki/sync.h>
#include <ciuki/process.h>
#include <ciuki/desktop.h>
#include <ciuki/supervisor.h>

#define VIDEO_PROBE "vm-video"
#define VIDEO_STAGES 5u       /* framed stages; stage 6 restores text and exits */

static bool video_prompt(struct dosvm *v)
{
    const uint16_t *text = dosvm_text(v, 0);
    for (unsigned row = 0; row < 25; row++) {
        bool drive = false;
        for (unsigned col = 0; col < 80; col++) {
            unsigned i = row * 80 + col;
            if (col < 78 && (uint8_t)text[i] == 'C' && (uint8_t)text[i + 1] == ':' &&
                (uint8_t)text[i + 2] == '\\') drive = true;
            if (drive && (uint8_t)text[i] == '>') return true;
        }
    }
    return false;
}
static int video_wait(struct dosvm *v, uint32_t ms, bool (*done)(struct dosvm *, void *), void *arg)
{
    uint64_t until = deadline_after_ms(ms);
    for (;;) {
        struct dosvm_info info;
        dosvm_info(v, &info);
        if (info.state >= DOSVM_STOPPING) return -V86_EIO;
        if (done(v, arg)) return 0;
        if (deadline_passed(until)) return -V86_ETIMEDOUT;
        task_sleep_ms(1);
    }
}
static bool ready_prompt(struct dosvm *v, void *arg)
{
    (void)arg;
    struct dosvm_info info;
    dosvm_info(v, &info);
    return info.dos_ready && video_prompt(v);
}
static bool stage_reached(struct dosvm *v, void *arg)
{
    struct dosvm_info info;
    dosvm_info(v, &info);
    return info.video_stage >= *(const uint32_t *)arg;
}
static bool blocked_for_key(struct dosvm *v, void *arg)
{
    (void)arg;
    struct dosvm_info info;
    dosvm_info(v, &info);
    return info.state == DOSVM_BLOCKED;
}
static int type_line(struct dosvm *v, const char *text)
{
    struct dosvm_key key = dosvm_key(v);
    for (unsigned i = 0; text[i]; i++)
        if (!dosvm_keyboard(key, (uint8_t)text[i])) return -ENOSPC;
    return dosvm_keyboard(key, 0x1C0D) ? 0 : -ENOSPC;
}
static bool ledger_same(const struct dosvm_ledger *a, const struct dosvm_ledger *b)
{
    return a->vms == b->vms && a->tasks == b->tasks && a->pages == b->pages &&
           a->handles == b->handles && a->devices == b->devices &&
           a->reserved == b->reserved && a->resident == b->resident;
}
/* Lead diagnostic: the f3-01 device view when a stage does not arrive
 * (a lost keyboard IRQ or a masked timer shows up here first). */
static void video_devices(const char *probe, struct dosvm *v)
{
    struct dosvm_device_info d = {0};
    if (!dosvm_device_info(dosvm_key(v), &d)) return;
    rec_emit(probe, "DATA", "group=vm_devices irr0=%02x isr0=%02x imr0=%02x queued=%u held=%u irq0=%u irq1=%u last_vector=%u base0=%02x base1=%02x",
             d.irr[0], d.isr[0], d.imr[0], d.queued_bytes, d.held_keys, d.delivered[0], d.delivered[1],
             d.last_vector, d.pic_base[0], d.pic_base[1]);
}

static int probe_f3_vm_video(void)
{
    rec_emit(VIDEO_PROBE, "BEGIN", "version=1");
    struct dosvm *v = 0;
    int error = 0;
    unsigned framed = 0;
    struct dosvm_ledger before, after;
    dosvm_snapshot(&before);
    const struct dosvm_config config = {.commitment = DOSVM_LOW_CAP, .probe = VIDEO_PROBE};
    if ((error = storage_enable_write(storage_get(), 2))) goto cleanup;
    if ((error = dosvm_create(&config, &v)) || (error = dosvm_boot(v)) ||
        (error = video_wait(v, 30000, ready_prompt, 0))) goto cleanup;
    struct dosvm_info info;
    dosvm_info(v, &info);
    rec_emit(VIDEO_PROBE, "DATA", "case=boot ready=%u prompt=1 free_paras=%u", info.dos_ready, info.free_paragraphs);
    /* The DOS prompt itself, through the BIOS teletype and the 8x16 ROM font. */
    struct dosvm_frame frame;
    if ((error = dosvm_frame_digest(v, 0, &frame))) goto cleanup;
    char hex[65];
    sha256_hex(frame.digest, hex);
    rec_emit(VIDEO_PROBE, "DATA", "case=prompt mode=%u width=%u height=%u digest=%s",
             frame.mode, frame.width, frame.height, hex);
    if ((error = type_line(v, "\\VMVIDEO.COM"))) goto cleanup;
    for (uint32_t stage = 1; stage <= VIDEO_STAGES; stage++) {
        if ((error = video_wait(v, 60000, stage_reached, &stage))) break;
        /* The stage is drawn before its line; INT 16h then blocks the VM. */
        if ((error = video_wait(v, 5000, blocked_for_key, 0))) break;
        dosvm_info(v, &info);
        if ((error = dosvm_frame_digest(v, 0, &frame))) break;
        sha256_hex(frame.digest, hex);
        rec_emit(VIDEO_PROBE, "DATA", "case=frame stage=%u mode=%u width=%u height=%u scale=%u text=%u flags=%u digest=%s",
                 stage, frame.mode, frame.width, frame.height, frame.scale, frame.text, info.video_flags, hex);
        framed++;
        if (!dosvm_keyboard(dosvm_key(v), 0x1C0D)) { error = -ENOSPC; break; }
    }
    if (!error) {
        uint32_t last = VIDEO_STAGES + 1;
        if ((error = video_wait(v, 30000, stage_reached, &last)) ||
            (error = video_wait(v, 30000, ready_prompt, 0))) goto cleanup;
        dosvm_info(v, &info);
        rec_emit(VIDEO_PROBE, "DATA", "case=return stage=%u prompt=1 records=%u dropped=%u",
                 info.video_stage, info.guest_records, info.dropped_records);
        if ((error = type_line(v, "EXIT"))) goto cleanup;
        uint64_t until = deadline_after_ms(5000);
        for (;;) {
            dosvm_info(v, &info);
            if (info.state >= DOSVM_STOPPING) break;
            if (deadline_passed(until)) { error = -V86_ETIMEDOUT; goto cleanup; }
            task_sleep_ms(1);
        }
        if (info.reason != DOSVM_EXIT) { error = -EFAULT; goto cleanup; }
        error = dosvm_destroy(dosvm_key(v), false);
        v = 0;
    }
cleanup:
    if (error && v) {
        dosvm_info(v, &info);
        rec_emit(VIDEO_PROBE, "DATA", "group=boot_state ready=%u state=%u reason=%u stage=%u",
                 info.dos_ready, info.state, info.reason, info.video_stage);
        video_devices(VIDEO_PROBE, v);
        probe_dos_screen(VIDEO_PROBE, v);
    }
    if (v) { int e = dosvm_destroy(dosvm_key(v), true); if (!error) error = e; }
    dosvm_snapshot(&after);
    bool cleaned = ledger_same(&before, &after);
    if (!cleaned && !error) error = -ENOMEM;
    rec_emit(VIDEO_PROBE, "DATA", "case=cleanup frames=%u vms=%u tasks=%u pages=%u handles=%u devices=%u restored=%u",
             framed, after.vms, after.tasks, after.pages, after.handles, after.devices, cleaned);
    rec_emit(VIDEO_PROBE, "END", "status=%s error=%d", error ? "FAIL" : "PASS", error);
    return !!error;
}
CIUKI_F3_PROBE("vm-video", probe_f3_vm_video);

/* F3 desktop row (directive f3-02 item 4): the desktop launches /Programs/dosbox
 * through its menu path (--launch=dosbox); the window VM boots to the prompt;
 * the runner types \VMVIDEO.COM through QMP (desktop -> dosbox -> syscall 72
 * -> virtual 8042 -> IRQ1 -> guest INT 9 -> BIOS buffer); stage 1 is held for
 * the runner's window_screen screendump of the composited window; the
 * controller then finishes the stages and types EXIT: the VM stops,
 * /Programs/dosbox closes its window and exits, and every VM and desktop object
 * returns to its baseline.
 * Stimulus: a runner (fw_cfg) case declares the typed keys, so the
 * controller never types for it: it waits WINDOW_INPUT_MS (31 QMP batches
 * take about 10 s under TCG) and fails with the device diagnostics when the
 * keys do not arrive. Only a BOOT.CFG sweep (probes_operator_mode, no runner)
 * falls back to kernel typing after WINDOW_OPERATOR_MS and says typed=kernel. */
#define WINDOW_PROBE "vm-window"
#define WINDOW_HOLD_MS 6000u
#define WINDOW_INPUT_MS 120000u
#define WINDOW_OPERATOR_MS 30000u
extern bool probes_operator_mode;
static bool process_live(uint32_t pid)
{
    struct process *p = proc_find(pid);
    return p && p->state == PROC_LIVE;
}
static void process_remove(struct process *parent, uint32_t pid)
{
    struct process *p = proc_find(pid);
    if (!p) return;
    if (p->state != PROC_ZOMBIE) proc_stop(p, 0, 0);
    /* fx-accmisc: a stopped process finishes a durable file call first (ciuki/probe.h). */
    uint64_t until = deadline_after_ms(PROBE_TEARDOWN_MS);
    while ((p = proc_find(pid)) && p->state != PROC_ZOMBIE && !deadline_passed(until)) { proc_collect(); task_sleep_ms(1); }
    if (p && p->state == PROC_ZOMBIE && parent && p->ppid == parent->pid) proc_reap(parent, p);
}
static bool objects_same(const struct desktop_ledger *a, const struct desktop_ledger *b)
{
    return a->descriptions == b->descriptions && a->surfaces == b->surfaces && a->pages == b->pages &&
           a->channels == b->channels && a->messages == b->messages && a->grants == b->grants;
}
static int finish_stages(struct dosvm *v, uint32_t from)
{
    int error = 0;
    for (uint32_t stage = from; stage <= VIDEO_STAGES && !error; stage++) {
        if ((error = video_wait(v, 60000, stage_reached, &stage)) ||
            (error = video_wait(v, 5000, blocked_for_key, 0))) break;
        if (!dosvm_keyboard(dosvm_key(v), 0x1C0D)) error = -ENOSPC;
    }
    return error;
}
static int probe_f3_vm_window(void)
{
    rec_emit(WINDOW_PROBE, "BEGIN", "version=1");
    int error = 0;
    struct process *owner = 0, *desktop = 0;
    struct dosvm *v = 0;
    uint32_t client = 0, desktop_pid = 0;
    bool closed = false;
    struct dosvm_info info;
    struct dosvm_ledger before, after;
    struct desktop_ledger objects_before, objects_after;
    dosvm_snapshot(&before);
    desktop_snapshot(&objects_before);
    if ((error = storage_enable_write(storage_get(), 2))) goto cleanup;
    /* fx-acc28: the first account batch before the desktop credential; the
     * object baseline is taken again after the account service started. */
    (void)supervisor_probe_system_volume();
    desktop_snapshot(&objects_before);
    if ((error = proc_prepare(proc_supervisor(), &owner))) { owner = 0; goto cleanup; }
    proc_publish(owner, 0);
    const char *argv[] = {"desktop", "--launch=dosbox", 0};
    int made = supervisor_spawn("/Programs/desktop", argv, 0, true, &desktop);
    if (made < 0) { error = made; desktop = 0; goto cleanup; }
    desktop->ppid = owner->pid;
    desktop_pid = desktop->pid;
    uint64_t until = deadline_after_ms(20000);
    while (!(v = dosvm_client_first(&client))) {
        if (!process_live(desktop_pid)) { error = -ESRCH; goto cleanup; }
        if (deadline_passed(until)) { error = -V86_ETIMEDOUT; goto cleanup; }
        task_sleep_ms(1);
    }
    if ((error = video_wait(v, 30000, ready_prompt, 0))) goto cleanup;
    dosvm_info(v, &info);
    rec_emit(WINDOW_PROBE, "DATA", "case=window vm=%u generation=%u client=%u desktop=%u ready=%u prompt=1",
             info.key.id, info.key.generation, client, desktop_pid, info.dos_ready);
    rec_emit(WINDOW_PROBE, "ARM", "action=window_input vm=%u", info.key.id);
    uint32_t first = 1;
    const char *typed = "window";
    error = video_wait(v, probes_operator_mode ? WINDOW_OPERATOR_MS : WINDOW_INPUT_MS, stage_reached, &first);
    if (error == -V86_ETIMEDOUT && probes_operator_mode) {
        typed = "kernel";
        if ((error = type_line(v, "\\VMVIDEO.COM"))) goto cleanup;
        error = video_wait(v, 60000, stage_reached, &first);
    }
    if (error || (error = video_wait(v, 5000, blocked_for_key, 0))) goto cleanup;
    /* The sample is the stage-1 text frame (mode 3, 640x400, flags 3): the
     * typed line ends with Enter, so no key may have advanced VMVIDEO yet. */
    struct dosvm_frame frame;
    if ((error = dosvm_frame_digest(v, 0, &frame))) goto cleanup;
    char hex[65];
    sha256_hex(frame.digest, hex);
    dosvm_info(v, &info);
    uint32_t sampled = info.video_stage;
    rec_emit(WINDOW_PROBE, "DATA", "case=frame stage=%u typed=%s mode=%u width=%u height=%u scale=%u text=%u flags=%u digest=%s",
             sampled, typed, frame.mode, frame.width, frame.height, frame.scale, frame.text, info.video_flags, hex);
    if (sampled != 1) { error = -EFAULT; goto cleanup; }
    rec_emit(WINDOW_PROBE, "ARM", "action=window_screen digest=%s", hex);
    /* Stage 1 stays in place while the runner composites and captures it. */
    until = deadline_after_ms(WINDOW_HOLD_MS);
    while (!deadline_passed(until)) {
        dosvm_info(v, &info);
        if (info.state >= DOSVM_STOPPING || !process_live(client)) { error = -V86_EIO; goto cleanup; }
        if (info.video_stage != 1) { error = -EFAULT; goto cleanup; }
        task_sleep_ms(10);
    }
    if (!dosvm_keyboard(dosvm_key(v), 0x1C0D)) { error = -ENOSPC; goto cleanup; }
    uint32_t last = VIDEO_STAGES + 1;
    if ((error = finish_stages(v, 2)) || (error = video_wait(v, 30000, stage_reached, &last)) ||
        (error = video_wait(v, 30000, ready_prompt, 0)) || (error = type_line(v, "EXIT"))) goto cleanup;
    /* VM exit closes the window: dosbox sees STOPPED, closes the VM and exits. */
    struct dosvm_key key = dosvm_key(v);
    until = deadline_after_ms(10000);
    while (dosvm_client_first(0) || process_live(client)) {
        if (deadline_passed(until)) { error = -V86_ETIMEDOUT; goto cleanup; }
        task_sleep_ms(1);
    }
    dosvm_info(v, &info); /* the released slot keeps its final record */
    closed = true;
    rec_emit(WINDOW_PROBE, "DATA", "case=closed reason=%u dead=%u window_released=1 client_live=0",
             info.reason, !dosvm_valid(key) && info.state == DOSVM_DEAD);
    if (info.reason != DOSVM_EXIT) error = -EFAULT;
    v = 0;
cleanup:
    if (error && v && dosvm_client_first(0) == v) {
        dosvm_info(v, &info);
        rec_emit(WINDOW_PROBE, "DATA", "group=boot_state ready=%u state=%u reason=%u stage=%u",
                 info.dos_ready, info.state, info.reason, info.video_stage);
        video_devices(WINDOW_PROBE, v);
        probe_dos_screen(WINDOW_PROBE, v);
    }
    if (client) process_remove(0, client);
    if (desktop_pid) process_remove(owner, desktop_pid);
    if (owner) { proc_stop(owner, 0, 0); proc_collect(); }
    /* Owner death reaches the supervisor's collection pass; wait for it. */
    until = deadline_after_ms(10000);
    do {
        dosvm_client_poll();
        dosvm_snapshot(&after);
        desktop_snapshot(&objects_after);
        if (ledger_same(&before, &after) && objects_same(&objects_before, &objects_after)) break;
        task_sleep_ms(10);
    } while (!deadline_passed(until));
    bool restored = ledger_same(&before, &after), objects = objects_same(&objects_before, &objects_after);
    if ((!restored || !objects) && !error) error = -ENOMEM;
    if (!closed && !error) error = -EFAULT;
    rec_emit(WINDOW_PROBE, "DATA", "case=cleanup vms=%u tasks=%u pages=%u handles=%u restored=%u objects=%u surfaces=%u grants=%u channels=%u",
             after.vms, after.tasks, after.pages, after.handles, restored, objects,
             objects_after.surfaces, objects_after.grants, objects_after.channels);
    rec_emit(WINDOW_PROBE, "END", "status=%s error=%d", error ? "FAIL" : "PASS", error);
    return !!error;
}
CIUKI_F3_PROBE("vm-window", probe_f3_vm_window);

/* f3-20: exercise the real mode/lease transaction, then a paused second
 * round trip for byte-identical complete screendumps (no masked regions).
 * Internal state is used only to park the guest for that observation. */
#include "../vm/dosvm_internal.h"
#include <ciuki/display.h>
#define FS_PROBE "vm-fullscreen"
static int fullscreen_type(struct dosvm *v,const char *text)
{
    for (unsigned i=0;text[i];i++) {
        uint64_t until=deadline_after_ms(10000);
        while (!dosvm_keyboard(dosvm_key(v),(uint8_t)text[i])) {
            if (!dosvm_valid(dosvm_key(v)) || deadline_passed(until)) return -EIO;
            task_sleep_ms(10);
        }
        task_sleep_ms(10);
    }
    return dosvm_keyboard(dosvm_key(v),0x1C0D) ? 0 : -EIO;
}
static int fullscreen_wait(struct dosvm *v,bool active)
{
    uint64_t until=deadline_after_ms(10000);
    while (dosvm_fullscreen_active(dosvm_key(v))!=active) {
        if (!dosvm_valid(dosvm_key(v)) || deadline_passed(until)) return -EIO;
        task_sleep_ms(10);
    }
    return 0;
}
/* Frozen transport cases complement the live DOOM first-frame observation.
 * QEMU has no SuperSavage device: its VBE rows must not claim native
 * SuperSavage scanout. war2vbe (2026-10-25): each VBE mode is set in the
 * window from the VM's own buffer and full-screen entry stays windowed.
 * Host tests exercise all four native recipes. */
static int fullscreen_modes(struct dosvm *v)
{
    static const struct { uint16_t mode,width,height; } modes[]={
        {0x13,320,240},{0x13,360,240},{0x13,320,400},{0x13,360,400},
        {0x13,320,480},{0x13,360,480},{0x12,640,400},{0x12,640,480}
    };
    for (unsigned n=0;n<ARRAY_SIZE(modes);n++) {
        dosvm_vga_sync(v,true);
        if (!cvga_set_bios_mode(&v->vga,modes[n].mode,0)) return -EIO;
        uint8_t mode=modes[n].mode;
        if (dosvm_write(v,0x449,&mode,1)) return -EFAULT;
        if (mode==0x13) {
            v->vga.seq[4]=6;v->vga.crtc[0x14]=0;v->vga.crtc[0x17]=0xE3;
            if (modes[n].height==240 || modes[n].height==480) {
                const cvga_mode_params *p=cvga_find_mode(0x12);
                const unsigned vertical[]={6,7,9,0x10,0x11,0x12,0x15,0x16};
                for (unsigned k=0;k<ARRAY_SIZE(vertical);k++) v->vga.crtc[vertical[k]]=p->crtc[vertical[k]];
            }
            v->vga.crtc[9]=(v->vga.crtc[9]&0xE0)|(modes[n].height==240 ? 1 : 0);
            if (modes[n].width==360) {
                v->vga.misc=0x67;v->vga.crtc[0]=0x6B;v->vga.crtc[1]=0x59;v->vga.crtc[2]=0x5A;
                v->vga.crtc[3]=0x8E;v->vga.crtc[4]=0x5E;v->vga.crtc[5]=0x8A;v->vga.crtc[0x13]=45;
            }
        } else if (modes[n].height==400) {
            const cvga_mode_params *p=cvga_find_mode(0x13);
            const unsigned vertical[]={6,7,9,0x10,0x11,0x12,0x15,0x16};
            for (unsigned k=0;k<ARRAY_SIZE(vertical);k++) v->vga.crtc[vertical[k]]=p->crtc[vertical[k]];
            v->vga.crtc[9]&=0xE0;
        }
        for (unsigned p=0;p<4;p++) memset(v->vga.plane[p],17+p,CVGA_PLANE_SIZE);
        v->vga.display_changes++;
        cvga_geometry g;
        if (!cvga_get_geometry(&v->vga,&g) || g.width!=modes[n].width || g.height!=modes[n].height) return -EIO;
        uint64_t until=deadline_after_ms(5000);int e;
        do { e=dosvm_fullscreen_enter(dosvm_key(v));if (e==-EBUSY) task_sleep_ms(10); }
        while (e==-EBUSY && !deadline_passed(until));
        if (e) return e;
        task_sleep_ms(50);
        if ((e=dosvm_fullscreen_leave(dosvm_key(v),true))) return e;
        task_sleep_ms(500);
        if (!fbdev_get()->present || fbdev_get()->width!=1024 || fbdev_get()->height!=768) return -EIO;
        rec_emit(FS_PROBE,"DATA","case=mode index=%u mode=%u width=%u height=%u entered=1 restored=1",
                 n,mode,g.width,g.height);
    }
    const uint16_t vbe[]={0x101,0x103,0x111,0x114};
    for (unsigned i=0;i<ARRAY_SIZE(vbe);i++) {
        struct v86_frame f={.tf={.eax=0x4F02,.ebx=vbe[i]|0x4000}};
        int e=dosvm_vga_bios(v,&f);
        if (e || (uint16_t)f.tf.eax!=0x004F || v->vbe_mode!=vbe[i]) return -EIO;
        e=dosvm_fullscreen_enter(dosvm_key(v));
        if (e!=DISPLAY_FULLSCREEN_WINDOWED) {
            if (!e) dosvm_fullscreen_leave(dosvm_key(v),false);
            return -EIO;
        }
        rec_emit(FS_PROBE,"DATA","case=vbe_window mode=%u status=%u active=%u",vbe[i],(uint16_t)f.tf.eax,dosvm_fullscreen_active(dosvm_key(v)));
    }
    struct v86_frame text={.tf={.eax=3}};
    return dosvm_vga_bios(v,&text);
}
static int probe_f3_vm_fullscreen(void)
{
    rec_emit(FS_PROBE,"BEGIN","version=1");
    int error=0; struct process *desktop=0;
    struct dosvm *v=0; uint32_t client=0,desktop_pid=0;
    struct dosvm_ledger before,after; dosvm_snapshot(&before);
    if ((error=storage_enable_write(storage_get(),2))) goto cleanup_fs;
    (void)supervisor_probe_system_volume(); /* fx-acc28 */
    const char *argv[]={"desktop","--test=vm-fullscreen","--launch=dosbox",0};
    int made=supervisor_spawn("/Programs/desktop",argv,0,true,&desktop);
    if (made<0) { error=made; goto cleanup_fs; }
    desktop_pid=desktop->pid;
    uint64_t until=deadline_after_ms(30000);
    while (!(v=dosvm_client_first(&client))) {
        if (!process_live(desktop_pid) || deadline_passed(until)) { error=-EIO; goto cleanup_fs; }
        task_sleep_ms(10);
    }
    v->probe=FS_PROBE;
    if ((error=video_wait(v,30000,ready_prompt,0))) goto cleanup_fs;
    if ((error=fullscreen_type(v,"CD \\DOOM"))) goto cleanup_fs;
    task_sleep_ms(1000);
    if ((error=fullscreen_type(v,"DOOM.EXE -config CIUKI.CFG -nosound -demo demo1"))) goto cleanup_fs;
    uint64_t launch_started=g_ticks;
    until=deadline_after_ms(300000);
    struct dosvm_video_info video;
    do {
        if (!dosvm_valid(dosvm_key(v)) || deadline_passed(until)) { error=-EIO; goto cleanup_fs; }
        dosvm_video_info(dosvm_key(v),&video); task_sleep_ms(10);
    } while (video.mode!=0x13 || !video.unchained);
    rec_emit(FS_PROBE,"DATA","case=launch ms=%llu",g_ticks-launch_started);
    rec_emit(FS_PROBE,"ARM","action=fullscreen_enter");
    if ((error=fullscreen_wait(v,true))) goto cleanup_fs;
    uint64_t started=g_ticks;
    task_sleep_ms(1000);
    rec_emit(FS_PROBE,"ARM","action=fullscreen_demo_start");
    task_sleep_ms(4000);
    rec_emit(FS_PROBE,"ARM","action=fullscreen_demo_end");
    while (g_ticks-started<10000) {
        if (!dosvm_fullscreen_active(dosvm_key(v))) { error=-EIO; goto cleanup_fs; }
        task_sleep_ms(10);
    }
    rec_emit(FS_PROBE,"DATA","case=demo active=1 ms=%u mode=%u",(uint32_t)(g_ticks-started),video.mode);
    rec_emit(FS_PROBE,"ARM","action=fullscreen_leave");
    if ((error=fullscreen_wait(v,false))) goto cleanup_fs;
    /* Pause at the existing worker checkpoint. The first switch ran DOOM;
     * only this equality observation is frozen, with a fixed desktop clock. */
    v->fullscreen_suspended=true; dosvm_idle_wake(v);
    until=deadline_after_ms(3000);
    while (!v->fullscreen_parked) {
        if (deadline_passed(until)) { error=-EBUSY; goto cleanup_fs; }
        task_sleep_ms(1);
    }
    task_sleep_ms(2000);
    rec_emit(FS_PROBE,"ARM","action=fullscreen_before");
    task_sleep_ms(4000);
    v->fullscreen_pause=true;
    if ((error=dosvm_fullscreen_enter(dosvm_key(v)))) goto cleanup_fs;
    task_sleep_ms(500);
    if ((error=dosvm_fullscreen_leave(dosvm_key(v),true))) goto cleanup_fs;
    task_sleep_ms(2000);
    rec_emit(FS_PROBE,"ARM","action=fullscreen_after");
    task_sleep_ms(4000);
    rec_emit(FS_PROBE,"DATA","case=restore active=%u display=%u width=%u height=%u",
        dosvm_fullscreen_active(dosvm_key(v)),fbdev_get()->present,fbdev_get()->width,fbdev_get()->height);
    if ((error=fullscreen_modes(v))) goto cleanup_fs;
cleanup_fs:
    if (v && dosvm_fullscreen_active(dosvm_key(v))) dosvm_fullscreen_leave(dosvm_key(v),false);
    if (client) process_remove(0,client);
    if (desktop_pid) process_remove(proc_supervisor(),desktop_pid);
    until=deadline_after_ms(10000);
    do {
        dosvm_client_poll(); dosvm_snapshot(&after);
        if (ledger_same(&before,&after)) break;
        task_sleep_ms(10);
    } while (!deadline_passed(until));
    bool restored=ledger_same(&before,&after);
    if (!restored && !error) error=-ENOMEM;
    rec_emit(FS_PROBE,"DATA","case=cleanup restored=%u vms=%u tasks=%u pages=%u handles=%u",
        restored,after.vms,after.tasks,after.pages,after.handles);
    rec_emit(FS_PROBE,"END","status=%s error=%d",error ? "FAIL" : "PASS",error);
    return !!error;
}
CIUKI_F3_PROBE(FS_PROBE,probe_f3_vm_fullscreen);

/* f3-61 f3:vm-game run=<id> [kernel=unified]: DOOM shareware launched
 * exactly as Programs > Games does it: the desktop starts /Programs/dosbox
 * with the catalog command and an optional --dos-kernel=unified assertion.
 * DOS Box types CD \DOOM and DOOM.EXE -config CIUKI.CFG (default sound); the runner
 * presses Alt+Enter. Evidence, not a game patch: the VM text screen at the
 * prompt, before the game's mode set and after it ends (hex rows), the first
 * windowed mode-13h frame digests, the unified binding state, one full-screen
 * sample per second (scanout writes, PM timer IRQs, OPL/SB progress, IFS
 * reads) and the outcome: running (frames in every observed second),
 * watchdog (the kernel ended full screen: its cause), exited (the game
 * returned to the shell) or stopped (VM stop reason/vector). */
#include "selector.h"
#define GAME_PROBE "vm-game"
#define GAME_FULL_MS 45000u
#define GAME_WINDOW_MS 25000u   /* f3-61c: windowed continuation, observed 25 s */
#define GAME_WINDOW_MIN_S 20u    /* of which at least 20 sampled seconds */
/* Every vm-game record stays within the 240-byte CIUKI_TEST line for all
 * values (tests/host/test_vm_game_records.py): a text row is two halves of
 * 40 cells, blank halves are not emitted, counters are 32-bit. */
static void game_text(struct dosvm *v,const char *phase,const uint16_t *text)
{
    static const char hex[]="0123456789abcdef";
    for (unsigned row=0;row<25;row++) for (unsigned col=0;col<80;col+=40) {
        unsigned n=40;
        while (n && ((uint8_t)text[row*80+col+n-1]==' ' || !(uint8_t)text[row*80+col+n-1])) n--;
        if (!n) continue;
        char line[81];
        for (unsigned c=0;c<n;c++) {
            uint8_t ch=(uint8_t)text[row*80+col+c];
            line[2*c]=hex[ch>>4]; line[2*c+1]=hex[ch&15];
        }
        line[2*n]=0;
        rec_emit(GAME_PROBE,"DATA","case=console phase=%s row=%u col=%u hex=%s",phase,row,col,line);
        task_sleep_ms(5);
    }
    (void)v;
}
static void game_unified(struct dosvm *v,const char *when)
{
    struct dosvm_unified_info u;
    bool bound=dosvm_file_unified_info && dosvm_file_unified_info(v,&u);
    if (!bound) u=(struct dosvm_unified_info){0};
    rec_emit(GAME_PROBE,"DATA","case=unified when=%s kernel=%u bound=%u active=%u owned=%x start=%u critical=%u "
             "refusals=%u held=%u",when,v->kernel,bound,u.active,u.owned,u.start,u.critical,u.refusals,u.held);
    rec_emit(GAME_PROBE,"DATA","case=unified_io when=%s requests=%u opens=%u closes=%u reads=%u read_kib=%u "
             "failed=%u expired=%u",when,u.requests,u.opens,u.closes,u.reads,(uint32_t)(u.read_bytes>>10),
             u.failed,u.expired);
    /* f3-61c: the first failed requests (at most 8): redirector function,
     * the INT 21h function it serves, DOS error and 8.3 name. A character
     * outside the record grammar is written as '_'; no name is '-'. */
    static const struct { uint8_t fn,dos; } map[]={
        {0x01,0x3a},{0x03,0x39},{0x05,0x3b},{0x06,0x3e},{0x07,0x68},{0x08,0x3f},{0x09,0x40},{0x0a,0x5c},
        {0x0c,0x36},{0x0e,0x43},{0x0f,0x43},{0x11,0x56},{0x13,0x41},{0x16,0x3d},{0x17,0x3c},{0x1b,0x4e},
        {0x1c,0x4f},{0x21,0x42},{0x2e,0x6c}};
    for (unsigned i=0;bound && i<u.failed && i<ARRAY_SIZE(u.failure);i++) {
        char name[13]; unsigned n=0;
        for (;n<12 && u.failure[i].name[n];n++) {
            char c=u.failure[i].name[n];
            bool ok=(c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c==':' ||
                    c=='.' || c==',' || c=='/' || c=='+' || c=='-';
            name[n]=ok ? c : '_';
        }
        if (!n) name[n++]='-';
        name[n]=0;
        unsigned dos=0;
        for (unsigned k=0;k<ARRAY_SIZE(map);k++) if (map[k].fn==(u.failure[i].fn&0xff)) dos=map[k].dos;
        rec_emit(GAME_PROBE,"DATA","case=unified_failed when=%s n=%u of=%u fn=%04x dos=%02x error=%u name=%s",
                 when,i+1,u.failed,u.failure[i].fn,dos,u.failure[i].error,name);
    }
}
/* DOOM's own exit, as a player leaves it: Esc (menu), Up (Quit Game, the
 * last item), Enter, y. Set-1 codes through the window's input path. */
static void game_quit(struct dosvm *v)
{
    static const uint16_t keys[]={0x01,0x148,0x1C,0x15};
    if (!dosvm_input_focus(dosvm_key(v),true)) return;
    for (unsigned i=0;i<ARRAY_SIZE(keys);i++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=keys[i],.value=1};
        dosvm_input_event(dosvm_key(v),&e); task_sleep_ms(300);
        e.value=0; dosvm_input_event(dosvm_key(v),&e); task_sleep_ms(1500);
    }
}
static int probe_f3_vm_game(void)
{
    struct probe_selection selected;
    if (!probes_parse_selector(g_boot.test_request,g_boot.test_request_len,g_boot.flags,&selected)) return 1;
    const char *kernel="unified";
    unsigned expected=CIUKI_DOSVM_UNIFIED;
    rec_emit(GAME_PROBE,"BEGIN","version=1 game=doom kernel=%s",kernel);
    int error=0; struct process *desktop=0;
    struct dosvm *v=0; uint32_t client=0,desktop_pid=0;
    static const char running[]="running";
    const char *outcome="none", *display="none", *threshold="none";
    struct dosvm_ledger before,after; dosvm_snapshot(&before);
    static uint16_t last_text[80*25];
    if ((error=storage_enable_write(storage_get(),2))) goto cleanup;
    (void)supervisor_probe_system_volume(); /* fx-acc28 */
    char game_kernel[32]; ksnprintf(game_kernel,sizeof(game_kernel),"--game-kernel=%s",kernel);
    const char *argv[]={"desktop","--test=vm-fullscreen","--launch-game=DOOM",game_kernel,0};
    int made=supervisor_spawn("/Programs/desktop",argv,0,true,&desktop);
    if (made<0) { error=made; goto cleanup; }
    desktop_pid=desktop->pid;
    uint64_t until=deadline_after_ms(60000);
    while (!(v=dosvm_client_first(&client))) {
        if (!process_live(desktop_pid) || deadline_passed(until)) { error=-V86_ETIMEDOUT; goto cleanup; }
        task_sleep_ms(10);
    }
    v->probe=GAME_PROBE;
    rec_emit(GAME_PROBE,"DATA","case=vm kernel=%u expected=%u bridge=%u",v->kernel,expected,!v->disable_file_bridge);
    if (v->kernel!=expected) { error=-EINVAL; goto cleanup; }
    if ((error=video_wait(v,120000,ready_prompt,0))) goto cleanup;
    game_text(v,"prompt",dosvm_text(v,0));
    game_unified(v,"prompt");
    /* The DOS Box types the command itself. Keep the last text screen seen
     * before the game's mode set: its startup messages. */
    uint64_t typed=g_ticks; until=deadline_after_ms(300000);
    struct dosvm_video_info video;
    bool text_seen=false;
    for (;;) {
        struct dosvm_info info; dosvm_info(v,&info);
        if (info.state>=DOSVM_STOPPING) { error=-V86_EIO; outcome="stopped"; goto observed; }
        dosvm_video_info(dosvm_key(v),&video);
        if (video.mode==0x13 && video.unchained) break;
        if (video.mode<=3) { memcpy(last_text,dosvm_text(v,0),sizeof(last_text)); text_seen=true; }
        if (v->launch_failed) { error=-ENOEXEC; outcome="launch-failed"; goto observed; }
        if (deadline_passed(until)) { error=-V86_ETIMEDOUT; outcome="no-video"; goto observed; }
        task_sleep_ms(20);
    }
    rec_emit(GAME_PROBE,"DATA","case=launch ms=%u mode=%u unchained=%u",(uint32_t)(g_ticks-typed),video.mode,video.unchained);
    if (text_seen) game_text(v,"startup",last_text);
    for (unsigned i=0;i<3;i++) {
        struct dosvm_frame frame; char hex[65]="none";
        task_sleep_ms(1000);
        int e=dosvm_frame_digest(v,g_ticks,&frame);
        if (!e) sha256_hex(frame.digest,hex);
        rec_emit(GAME_PROBE,"DATA","case=frame index=%u error=%d mode=%u w=%u h=%u digest=%s",
                 i,e,e ? 0 : frame.mode,e ? 0 : frame.width,e ? 0 : frame.height,hex);
    }
    /* f3-61c: QEMU's standard VGA does not read back every loaded register
     * (f3-29): the entry is refused with the windowed continuation. Under QEMU
     * the case then verifies the windowed game and reports the refusal as
     * data; on hardware (the T23 expectation) full screen stays required. */
    uint32_t refusals=v->fullscreen_refusals;
    rec_emit(GAME_PROBE,"ARM","action=fullscreen_enter");
    until=deadline_after_ms(30000);
    while (!dosvm_fullscreen_active(dosvm_key(v)) && v->fullscreen_refusals==refusals) {
        if (!dosvm_valid(dosvm_key(v)) || deadline_passed(until)) break;
        task_sleep_ms(10);
    }
    bool entered=dosvm_fullscreen_active(dosvm_key(v)), refused=v->fullscreen_refusals!=refusals;
    bool qemu=(g_boot.flags&CBI_F_SMBIOS_QEMU)!=0;
    rec_emit(GAME_PROBE,"DATA","case=fullscreen entered=%u refused=%u reason=%d continuation=%s policy=%s error=%d",
             entered,refused,refused ? v->fullscreen_refusal : 0,refused ? "windowed" : "none",qemu ? "qemu" : "hardware",
             v->fullscreen_error);
    if (!entered && !(refused && qemu)) { error=-EIO; outcome=refused ? "refused" : "not-entered"; goto observed; }
    display=entered ? "fullscreen" : "window";
    /* f3-61d: one sample per second without the probe's own frame hashing
     * (a 640x480 render + SHA-256 per second took 0.3-0.6 s of the TCG
     * guest's CPU and bunched the samples): full screen counts seconds with
     * scanout writes, the window counts seconds with a CRTC page flip (DOOM
     * flips once per displayed frame). The screendump ARMs are paced on the
     * clock, 5 s apart, never inside a late sample. */
    uint64_t started=g_ticks,sample=g_ticks,demo_at=0;
    uint32_t irq0=v->dpmi.stats.irqs_pm; uint64_t opl0=v->audio.opl_writes; uint32_t sb0=v->audio.sb.units;
    uint32_t seconds=0,frames=0,irq_seconds=0,flips=0,irq_last=irq0;
    bool demo_start=false,demo_end=false;
    struct dosvm_video_info wv; dosvm_video_info(dosvm_key(v),&wv);
    uint32_t starts0=wv.starts,starts=wv.starts;
    outcome=running;
    while (g_ticks-started<(entered ? GAME_FULL_MS : GAME_WINDOW_MS)) {
        while (g_ticks-sample<1000) {
            if (!dosvm_valid(dosvm_key(v)) || v->info.state>=DOSVM_STOPPING ||
                (entered && !dosvm_fullscreen_active(dosvm_key(v))) || (!entered && v->launch_returned)) break;
            if (!demo_start && g_ticks-started>=1000) {
                rec_emit(GAME_PROBE,"ARM","action=fullscreen_demo_start"); demo_start=true; demo_at=g_ticks;
            }
            if (demo_start && !demo_end && g_ticks-demo_at>=5000) {
                rec_emit(GAME_PROBE,"ARM","action=fullscreen_demo_end"); demo_end=true;
            }
            task_sleep_ms(10);
        }
        sample=g_ticks;
        struct dosvm_unified_info u={0};
        if (dosvm_file_unified_info) dosvm_file_unified_info(v,&u);
        uint8_t mode=0; dosvm_read(v,0x449,&mode,1);
        bool active=dosvm_fullscreen_active(dosvm_key(v));
        dosvm_video_info(dosvm_key(v),&wv);
        uint32_t irq=v->dpmi.stats.irqs_pm;
        if (entered) { seconds=v->fullscreen_seconds; frames=v->fullscreen_frame_seconds; }
        else { seconds++; frames+=wv.starts!=starts; }
        irq_seconds+=irq!=irq_last; irq_last=irq;
        starts=wv.starts; flips=wv.starts-starts0;
        uint32_t t=(uint32_t)(g_ticks-started);
        rec_emit(GAME_PROBE,"DATA","case=sample t=%u fs=%u state=%u mode=%u frames=%u/%u dpmi=%u returned=%u cause=%u error=%d",
                 t,active,v->info.state,mode,frames,seconds,v->dpmi.active,
                 v->launch_returned,v->fullscreen_cause,v->fullscreen_error);
        rec_emit(GAME_PROBE,"DATA","case=progress t=%u irq_pm=%u opl=%u sb=%u flips=%u ifs_reads=%u ifs_failed=%u ifs_critical=%u",
                 t,irq-irq0,(uint32_t)(v->audio.opl_writes-opl0),v->audio.sb.units-sb0,flips,
                 u.reads,u.failed,u.critical);
        if (v->info.state>=DOSVM_STOPPING || !dosvm_valid(dosvm_key(v))) { outcome="stopped"; break; }
        if (entered && !active) { outcome=v->launch_returned ? "exited" : "watchdog"; break; }
        if (!entered && v->launch_returned) { outcome="exited"; break; }
    }
    /* Profile-aware progress (f3-61d). Full screen, and a window on hardware:
     * frames in all observed seconds but two. A window under QEMU TCG: the
     * f3-35 TF return tracker single-steps every protected-mode IRQ handler
     * (DOOM with DMX sound: about 400 #DB exits per IRQ), so the game draws
     * only every few seconds there; require a live guest (PM IRQs in all
     * seconds but two) and at least two page flips over at least 20 s. */
    threshold=entered || !qemu ? "frames" : "qemu-tcg";
    if (outcome==running) {
        bool progress=entered || !qemu ? frames+2>=seconds && seconds>=(entered ? 1u : GAME_WINDOW_MIN_S) :
                      seconds>=GAME_WINDOW_MIN_S && irq_seconds+2>=seconds && flips>=2;
        if (!progress) outcome="frozen";
    }
    if (dosvm_fullscreen_active(dosvm_key(v))) {
        rec_emit(GAME_PROBE,"ARM","action=fullscreen_leave");
        until=deadline_after_ms(30000);
        while (dosvm_fullscreen_active(dosvm_key(v)) && !deadline_passed(until)) task_sleep_ms(10);
    }
observed:
    rec_emit(GAME_PROBE,"DATA","case=verdict outcome=%s display=%s threshold=%s",outcome,display,threshold);
    if (!error && outcome!=running) error=-EIO;
    /* f3-61c: end the session through its own idle prompt (DOOM's menu:
     * Esc, Up to Quit Game, Enter, y), so the window closes as an ordinary
     * EXIT (dosvm_shell_idle, no data loss); otherwise record why not. */
    const char *close="forced", *why="no-vm";
    task_sleep_ms(2000);
    if (v && dosvm_valid(dosvm_key(v))) {
        if (v->info.state>=DOSVM_STOPPING) why="vm-stopped";
        else if (dosvm_fullscreen_active(dosvm_key(v))) why="fullscreen";
        else {
            if (v->exec_pending && !v->launch_returned) game_quit(v);
            until=deadline_after_ms(120000);
            while (!dosvm_shell_idle(v) && v->info.state<DOSVM_STOPPING && !deadline_passed(until)) task_sleep_ms(20);
            if (dosvm_shell_idle(v)) { close="idle-prompt"; why="none"; }
            else why=v->info.state>=DOSVM_STOPPING ? "vm-stopped" : v->exec_pending ? "game-running" :
                      v->dpmi.clients ? "dpmi-client" : "shell-busy";
        }
        uint8_t mode=0; dosvm_read(v,0x449,&mode,1);
        rec_emit(GAME_PROBE,"DATA","case=after state=%u reason=%u vector=%u mode=%u dpmi=%u returned=%u exec=%u "
                 "idle=%u cause=%u",v->info.state,v->info.reason,v->info.fault_vector,mode,v->dpmi.active,
                 v->launch_returned,v->exec_pending,dosvm_shell_idle(v),v->fullscreen_cause);
        if (mode<=3) game_text(v,"after",dosvm_text(v,0));
        game_unified(v,"after");
    }
    rec_emit(GAME_PROBE,"DATA","case=close method=%s why=%s",close,why);
cleanup:
    if (v && dosvm_fullscreen_active(dosvm_key(v))) dosvm_fullscreen_leave(dosvm_key(v),false);
    if (client) process_remove(0,client);
    if (desktop_pid) process_remove(proc_supervisor(),desktop_pid);
    until=deadline_after_ms(10000);
    do {
        dosvm_client_poll(); dosvm_snapshot(&after);
        if (ledger_same(&before,&after)) break;
        task_sleep_ms(10);
    } while (!deadline_passed(until));
    bool restored=ledger_same(&before,&after);
    if (!restored && !error) error=-ENOMEM;
    rec_emit(GAME_PROBE,"DATA","case=cleanup restored=%u vms=%u tasks=%u pages=%u handles=%u",
        restored,after.vms,after.tasks,after.pages,after.handles);
    rec_emit(GAME_PROBE,"END","status=%s error=%d",error ? "FAIL" : "PASS",error);
    return !!error;
}
CIUKI_F3_PROBE(GAME_PROBE,probe_f3_vm_game);
