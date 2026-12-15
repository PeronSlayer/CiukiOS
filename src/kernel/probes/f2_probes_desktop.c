/* Interim ring-3 object-isolation controller; no simulated fault success.
 * Payload execution and progress require the lead's QEMU evidence.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/supervisor.h>
#include <ciuki/probe.h>
#include <ciuki/storage.h>
#include <ciuki/files.h>
#include <ciuki/net_stack.h>
#include <ciuki/entropy.h>
#include <ciuki/entropy_pool.h>
#include "selector.h"
#include "play_observer.h"
#include "browser_progress.h"
#include "../fs/vfs_table_pages.h" /* fx-bootmap: tables outside the boot map */
#pragma weak play_runtime_window

extern bool probes_operator_mode;
extern bool probes_operator_wait(bool (*)(void *), uint64_t (*)(uint32_t),
                                void (*)(uint32_t), void (*)(bool), void *);
extern void console_operator_prompt(bool);

#ifdef CIUKI_DESKTOP_PAYLOAD_BIN
__asm__(".pushsection .rodata.desktop_payload,\"a\"\n"
        ".balign 4\n"
        "desktop_payload_start:\n"
        ".incbin \"" CIUKI_DESKTOP_PAYLOAD_BIN "\"\n"
        "desktop_payload_end:\n"
        ".popsection\n");
extern const uint8_t desktop_payload_start[], desktop_payload_end[];
#define DESKTOP_RESULT (CIUKI_IMAGE_BASE + CIUKI_PAGE_SIZE)
struct desktop_result {
    uint32_t mode, stage, errors, turns, ticks;
    int32_t endpoint, victim_endpoint;
    uint32_t release, surface, mapping;
    int32_t display, input;
    uint32_t unauthorized, ack;
};
_Static_assert(offsetof(struct desktop_result, ack) == 52, "private NASM controller layout");
static int desktop_image_read(void *cookie, uint32_t off, void *dst, uint32_t bytes)
{
    (void)cookie;
    uint32_t size = (uint32_t)(desktop_payload_end - desktop_payload_start);
    if (off > size || bytes > size - off) return -EIO;
    memcpy(dst, desktop_payload_start + off, bytes);
    return 0;
}
static int desktop_payload(struct process *parent, unsigned mode, int32_t endpoint, struct process **out)
{
    struct proc_strings *strings = proc_strings_new();
    if (!strings) return -ENOMEM;
    int err = proc_strings_add(strings, "standin", sizeof("standin"), false);
    struct ciuki_file file = { .bytes = (uint32_t)(desktop_payload_end - desktop_payload_start), .read = desktop_image_read };
    struct ciuki_spawn_fd inherit = { endpoint, 4 };
    if (!err) err = proc_spawn_file(parent, &file, strings, endpoint < 0 ? 0 : &inherit,
                                    endpoint < 0 ? 0 : 1, CIUKI_SPAWN_NEW_GROUP, 0, out);
    proc_strings_free(strings);
    if (err < 0) return err;
    struct desktop_result initial = { .mode = mode, .endpoint = endpoint < 0 ? -1 : 4,
        .victim_endpoint = -1, .display = -1, .input = -1 };
    ua_write((*out)->memory, DESKTOP_RESULT, &initial, sizeof(initial));
    return err;
}
static bool desktop_result_read(struct process *p, struct desktop_result *r)
{
    return p && p->state == PROC_LIVE && p->memory &&
        !ua_read(p->memory, r, DESKTOP_RESULT, sizeof(*r));
}
static void desktop_word(struct process *p, unsigned offset, uint32_t value)
{
    if (p && p->state == PROC_LIVE) ua_write(p->memory, DESKTOP_RESULT + offset, &value, sizeof(value));
}
static void desktop_activity_record(struct process *server, int32_t grant, const char *stage)
{
    struct desktop_activity a;
    desktop_activity_snapshot(&a);
    struct ciuki_framebuffer_info info;
    int err = grant_display_info(server, grant, &info);
    uint32_t digest = 0;
    if (!err) {
        const struct fb_device *d = fbdev_get();
        digest = fnv1a32(d->mapped, d->size, 2166136261u);
    }
    rec_emit("crash-isolation", "DATA", "case=display server=standin stage=%s presents=%llu input_events=%llu pixel_digest=%08x display_error=%d",
             stage, a.presents, a.input_events, digest, err);
}
static bool desktop_pause(struct process *survivor)
{
    desktop_word(survivor, offsetof(struct desktop_result, ack), 1);
    struct desktop_result r;
    uint64_t deadline = g_ticks + 1000;
    while (g_ticks < deadline && desktop_result_read(survivor, &r)) {
        if (r.stage == 2) return true;
        task_sleep_ms(1);
    }
    return false;
}

#endif

/* fx-accmisc: a thread still inside a kernel call when the bound expires
 * (diagnostic line only; the ledger record reports the failure). */
static void desktop_remove_overdue(const struct process *p)
{
    unsigned in_call=0;
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *t=proc_thread_slot(i);
        if (t && t->process==p && t->task && task_alive(t->task) && t->in_syscall) in_call++;
    }
    klog("[probe] teardown overdue pid=%u state=%u live_threads=%u in_call=%u bound_ms=%u",
         p->pid,(unsigned)p->state,p->live_threads,in_call,PROBE_TEARDOWN_MS);
}
static void desktop_remove(struct process *parent, struct process *p)
{
    if (!p) return;
    uint32_t pid=p->pid;
    if (p->state != PROC_ZOMBIE) proc_stop(p, 0, 0);
    uint64_t deadline = g_ticks + PROBE_TEARDOWN_MS;
    while ((p=proc_find(pid)) && p->state != PROC_ZOMBIE && g_ticks < deadline) { proc_collect(); task_sleep_ms(1); }
    if (p && p->state == PROC_ZOMBIE) proc_reap(parent, p);
    else if (p) desktop_remove_overdue(p);
}
static bool desktop_ledgers_equal(const struct desktop_ledger *a, const struct desktop_ledger *b)
{
    return a->descriptions == b->descriptions && a->surfaces == b->surfaces &&
        a->pages == b->pages && a->channels == b->channels && a->messages == b->messages && a->grants == b->grants;
}

/* Native summaries enter through the existing call-3 hook below. Only the
 * controller-selected desktop and its registered children can update state.
 * The desktop explicitly publishes a dedicated anonymous control page. */
#include "../../../apps/desktop/gate.h"
#include "../../probes/desktop_v3/controller.h"
#include "../../probes/win32_dialogs/controller.h"
#include "../../probes/win32_upper/controller.h"
#include "../../probes/win32_media/controller.h"
#include "../../probes/win32_installers/controller.h"
#include "../../probes/win32_gl/controller.h"
#include "../../probes/win32_restart/controller.h"
#include "../../probes/win32_kernel32/controller.h"
#include "../../probes/win32_core/controller.h"
#include <ciuki/shell_probe.h>
#include <ciuki/boot_buffers.h>
struct native_handle_baseline {uint32_t pid;uint8_t kind[CIUKI_OPEN_MAX];};
static struct desktop_probe_buffers {
    struct native_handle_baseline handles[CIUKI_PROCESS_MAX];
    struct ciuki_proc_record snapshots[11][CIUKI_PROCESS_MAX];
    uint8_t installer_bytes[4096], restart_link_bytes[4096];
    char title_identity[4096];
} *desktop_probe_storage;
#define native_handles (desktop_probe_storage->handles)
int desktop_probe_buffers_reserve(void)
{
    if (desktop_probe_storage) return 0;
    desktop_probe_storage=kpages_alloc(sizeof(*desktop_probe_storage));
    return desktop_probe_storage ? 0 : -ENOMEM;
}

extern int supervisor_spawn_desktop_probe(struct process **out);
extern bool probes_desktop_v3_selected(const char *,unsigned,uint32_t);
extern int probes_crash_server(const char *, unsigned, uint32_t, bool, bool);
static bool report_unsigned(const char *, const char *, uint32_t *);
static bool report_token(const char *, const char *, char *, size_t, bool);
static struct {
    bool active, invalid, input_recorded;
    const char *invalid_check;
    uint32_t reported_control, reported_survivor, reported_stage;
    uint32_t setup_step, setup_error;
    uint32_t server, survivor, victim, control, generation, cycles, replies;
    uint32_t survivor_stage, survivor_turns, survivor_snapshot, victim_stage, unauthorized, keys, motion, buttons;
    /* f2-31/f2-32 app cases (files-qemu-t23, ciuknote-qemu-t23): write gate request and
     * per-checkpoint digests. app is 0 for every other desktop case, 1 for Files, 2 for CiukNote. */
    uint32_t app, checkpoint, checkpoint_digest[6];
    uint32_t shell_stage;
    bool shell;
    /* f5-10C2 w32-dialogs: armed by that probe only; the desktop names the
     * fixture it spawned, the kernel validates and reads it. */
    bool dialogs;
    uint32_t dialogs_child;
    /* f5-20D w32-upper-dlls: the same arrangement. */
    bool upper;
    uint32_t upper_child;
    bool installer;
    uint32_t installer_child;
    /* f5-15C installers tier: armed by probe_title only (installer_title_probe.inc). */
    bool title;
    bool play,play_ready;
    unsigned core_fixture; /* shared fixture ID + 1; zero leaves the gate unarmed */
    uint32_t core_child;
    /* f6-18 f6:browser: the desktop names the browser it spawned (GATE_BROWSER);
     * the browser then reports one page outcome through probe call 3. */
    bool browser, browser_done;
    uint32_t browser_child, page_status, page_bytes;
    struct browser_progress download_progress;
    char page_tls[17], page_url[97];
} native_reports;
static bool installer_report_stage(unsigned,unsigned,unsigned);
static bool title_report(struct process *,const char *);
static struct {
    bool active,failed;
    uint32_t children[4],services[4],launches,exits,prompts,begins,resumes,registry;
} restart_observation;
static void restart_report(struct process *,const char *);
static struct desktop_v3_observation v3_observation;
static uint32_t native_digest(void);
/* Case-name prefix and checkpoint count of the reporting app scenario (Files: 5, CiukNote: 3). */
static const char *native_app_case(void) { return native_reports.app==2 ? "note" : "files"; }
static uint32_t native_app_checkpoints(void) { return native_reports.app==2 ? 3 : 5; }

static void native_invalid(const char *check)
{
    if (!native_reports.invalid) native_reports.invalid_check=check;
    native_reports.invalid=true;
}

/* True means a desktop participant's report was consumed, even if invalid.
 * Identity comes from the kernel process, never the report's text. */
static bool native_report(struct process *p, const char *line, unsigned length)
{
    if (!native_reports.active || !p) return false;
    bool server = p->pid == native_reports.server;
    bool survivor = p->pid == native_reports.survivor;
    bool victim = p->pid == native_reports.victim;
    bool browser = native_reports.browser_child && p->pid == native_reports.browser_child;
    if (!server && !survivor && !victim && !browser) return false;
    if (native_reports.invalid) return true;
    if (!length || length > CIUKI_PROBE_REPORT_MAX) { native_invalid("length"); return true; }
    if (server && !strncmp(line, "case=native-desktop ", 20)) {
        uint32_t control, generation, child, fault, cycle, replies, keys, motion, buttons;
        /* Preserve the first rejection, rather than overwriting it with a
         * subsequent report. Parsed identities remain visible on failure. */
#define NATIVE_REQUIRE(test, check) do { if (!(test)) { native_invalid(check); return true; } } while (0)
#define NATIVE_FIELD(field) NATIVE_REQUIRE(report_unsigned(line,#field,&field), #field)
        NATIVE_FIELD(control); native_reports.reported_control=control;
        NATIVE_FIELD(generation);
        NATIVE_REQUIRE(report_unsigned(line,"survivor",&child),"survivor"); native_reports.reported_survivor=child;
        NATIVE_REQUIRE(report_unsigned(line,"victim",&fault),"victim");
        NATIVE_FIELD(cycle); NATIVE_FIELD(replies); NATIVE_FIELD(keys); NATIVE_FIELD(motion); NATIVE_FIELD(buttons);
        struct process *c=proc_find(child), *v=fault ? proc_find(fault) : 0;
        NATIVE_REQUIRE(c,"survivor_pid");
        NATIVE_REQUIRE(c->ppid==p->pid,"survivor_parent");
        NATIVE_REQUIRE(c->pgid!=p->pgid,"survivor_group");
        NATIVE_REQUIRE(!fault || (v && v->ppid==p->pid && v->pgid!=p->pgid && fault!=child),"victim_identity");
        NATIVE_REQUIRE(!(control & (CIUKI_PAGE_SIZE-1)),"control_align");
        NATIVE_REQUIRE(control>=CIUKI_MMAP_BASE,"control_arena");
        NATIVE_REQUIRE(p->memory && ua_range(p->memory,control,CIUKI_PAGE_SIZE,PROT_READ|PROT_WRITE),"control_range");
        NATIVE_REQUIRE(!native_reports.control || control==native_reports.control,"control_changed");
        NATIVE_REQUIRE(!native_reports.survivor || child==native_reports.survivor,"survivor_changed");
        NATIVE_REQUIRE(generation>=native_reports.generation,"generation_order");
        NATIVE_REQUIRE(cycle>=native_reports.cycles && cycle<=100,"cycle_order");
        NATIVE_REQUIRE(replies>=native_reports.replies,"replies_order");
        NATIVE_REQUIRE(keys>=native_reports.keys && motion>=native_reports.motion && buttons>=native_reports.buttons,"input_order");
        bool publish_input=!native_reports.input_recorded || keys!=native_reports.keys ||
            motion!=native_reports.motion || buttons!=native_reports.buttons;
        native_reports.control=control; native_reports.generation=generation;
        native_reports.survivor=child; native_reports.victim=fault;
        native_reports.cycles=cycle; native_reports.replies=replies;
        native_reports.keys=keys; native_reports.motion=motion; native_reports.buttons=buttons;
        uint32_t shell, shell_stage;
        if (report_unsigned(line,"shell",&shell)) {
            NATIVE_REQUIRE(shell==1 && report_unsigned(line,"shell_stage",&shell_stage),"shell");
            NATIVE_REQUIRE(shell_stage<=6 && shell_stage>=native_reports.shell_stage,"shell_stage");
            native_reports.shell=true; native_reports.shell_stage=shell_stage;
        }
        /* Optional app-case fields (files=1 or note=1); absent in every other desktop case.
         * The desktop reports a checkpoint only after presenting its frame,
         * and stays inside this call while the framebuffer is hashed. */
        uint32_t files, note, checkpoint;
        bool has_files=report_unsigned(line,"files",&files), has_note=report_unsigned(line,"note",&note);
        if (has_files || has_note) {
            NATIVE_REQUIRE(!(has_files && has_note),"app");
            NATIVE_REQUIRE(has_files ? files==1 : note==1,has_files ? "files" : "note");
            NATIVE_REQUIRE(!native_reports.app || native_reports.app==(has_files ? 1u : 2u),"app_changed");
            native_reports.app=has_files ? 1 : 2;
            NATIVE_REQUIRE(report_unsigned(line,"checkpoint",&checkpoint),"checkpoint");
            NATIVE_REQUIRE(checkpoint==native_reports.checkpoint || checkpoint==native_reports.checkpoint+1,"checkpoint_order");
            NATIVE_REQUIRE(checkpoint<ARRAY_SIZE(native_reports.checkpoint_digest),"checkpoint_range");
            if (checkpoint>native_reports.checkpoint) {
                native_reports.checkpoint_digest[checkpoint]=native_digest();
                native_reports.checkpoint=checkpoint;
            }
        }
        /* Forward only fully validated summaries. The desktop already
         * coalesces input reports at 100 ms; unchanged command reports need
         * no serial traffic. The first summary supplies the zero baseline. */
        if (publish_input && !native_reports.play) {
            /* The f6:browser probe shares this controller: its records carry
             * the active probe's name, or the runner refuses the run. */
            rec_emit(native_reports.browser ? "browser" : "crash-isolation","DATA",
                "case=gate server=desktop keys=%u motion=%u buttons=%u",keys,motion,buttons);
            native_reports.input_recorded=true;
        }
    } else if (server && !strncmp(line,"case=desktop-v3 ",16)) {
        uint32_t phase,generation,windows,errors,child;
        if (!probes_desktop_v3_selected(g_boot.test_request,g_boot.test_request_len,g_boot.flags) ||
            !report_unsigned(line,"phase",&phase) || !report_unsigned(line,"generation",&generation) ||
            !report_unsigned(line,"windows",&windows) || !report_unsigned(line,"errors",&errors) ||
            !report_unsigned(line,"child",&child)) {native_invalid("v3_fields");return true;}
        struct process *peer=proc_find(child);
        struct desktop_v3_observation next={phase,generation,windows,errors,child};
        if (!peer || peer->ppid!=p->pid || peer->personality!=PROC_WIN32 || peer->state!=PROC_LIVE ||
            !desktop_v3_observe(&v3_observation,&next,v3_observation.pid ? v3_observation.pid : child)) {
            native_invalid("v3_observation");return true;
        }
        desktop_v3_publish(&v3_observation,rec_emit);
    } else if (server && restart_observation.active && !strncmp(line,"case=w32-restart ",17)) {
        restart_report(p,line);
    } else if (server && native_reports.dialogs && (!strncmp(line,"case=w32-dialogs ",17) || !strncmp(line,"case=w32-media ",15))) {
        uint32_t child;
        NATIVE_REQUIRE(report_unsigned(line,"child",&child),"dialogs_fields");
        struct process *fixture=proc_find(child);
        NATIVE_REQUIRE(!native_reports.dialogs_child,"dialogs_repeat");
        NATIVE_REQUIRE(fixture && fixture->ppid==p->pid && fixture->personality==PROC_WIN32,"dialogs_identity");
        native_reports.dialogs_child=child;
    } else if (server && native_reports.upper && !strncmp(line,"case=w32-upper-dlls ",20)) {
        uint32_t child;
        NATIVE_REQUIRE(report_unsigned(line,"child",&child),"upper_fields");
        struct process *fixture=proc_find(child);
        NATIVE_REQUIRE(!native_reports.upper_child,"upper_repeat");
        NATIVE_REQUIRE(fixture && fixture->ppid==p->pid && fixture->personality==PROC_WIN32,"upper_identity");
        native_reports.upper_child=child;
    } else if (server && native_reports.installer && !strncmp(line,"case=w32-installer-child ",25)) {
        uint32_t child;
        NATIVE_REQUIRE(report_unsigned(line,"child",&child),"installer_child_fields");
        struct process *fixture=proc_find(child);
        NATIVE_REQUIRE(fixture && fixture->ppid==p->pid && fixture->personality==PROC_WIN32,"installer_child_identity");
        native_reports.installer_child=child;
    } else if (server && native_reports.installer && !strncmp(line,"case=w32-installer ",19)) {
        uint32_t stage,child,code,errors,ui_keys;
        NATIVE_REQUIRE(report_unsigned(line,"stage",&stage) && report_unsigned(line,"child",&child) &&
            report_unsigned(line,"exit",&code) && report_unsigned(line,"registry_errors",&errors) &&
            report_unsigned(line,"ui_keys",&ui_keys),"installer_fields");
        NATIVE_REQUIRE(child && child==native_reports.installer_child && errors<=16,"installer_identity");
        struct installer_checkpoint checkpoint;
        NATIVE_REQUIRE(!ua_read(p->memory,&checkpoint,INSTALLER_RESULT_VA,sizeof(checkpoint)),"installer_result_page");
        NATIVE_REQUIRE(checkpoint.magic==INSTALLER_CHECKPOINT_MAGIC && checkpoint.stage==stage &&
            checkpoint.child==child && checkpoint.exit_code==code && checkpoint.registry_errors==errors &&
            checkpoint.ui_keys==ui_keys,"installer_checkpoint");
        NATIVE_REQUIRE(stage!=2 || ui_keys>=2,"installer_pages");
        NATIVE_REQUIRE(installer_report_stage(stage,code,errors),"installer_order");
    } else if (server && native_reports.play && !strncmp(line,"case=play-frame ",16)) {
        uint32_t pid,sources;
        NATIVE_REQUIRE(report_unsigned(line,"pid",&pid) && pid &&
            report_unsigned(line,"sources",&sources) && sources && sources<=3,"play_frame_fields");
        if (play_runtime_window) play_runtime_window(pid,sources);
    } else if (server && native_reports.play && !strncmp(line,"case=play-ready",16)) {
        NATIVE_REQUIRE(!native_reports.play_ready,"play_ready_repeat");
        native_reports.play_ready=true;
    } else if (server && native_reports.title && !strncmp(line,"case=w32-title ",15)) {
        NATIVE_REQUIRE(title_report(p,line),"title_report");
    } else if (server && native_reports.core_fixture && !strncmp(line,"case=w32-fixture ",17)) {
        uint32_t child,fixture;
        NATIVE_REQUIRE(report_unsigned(line,"fixture",&fixture) && fixture+1==native_reports.core_fixture,"fixture_name");
        NATIVE_REQUIRE(report_unsigned(line,"child",&child),"fixture_fields");
        NATIVE_REQUIRE(!native_reports.core_child,"fixture_repeat");
        struct process *peer=proc_find(child);
        NATIVE_REQUIRE(peer && peer->ppid==p->pid && peer->personality==PROC_WIN32 && peer->state==PROC_LIVE,"fixture_identity");
        native_reports.core_child=child;
    } else if (server && native_reports.browser && !strncmp(line,"case=browser ",13)) {
        uint32_t child;
        NATIVE_REQUIRE(report_unsigned(line,"child",&child),"browser_fields");
        NATIVE_REQUIRE(!native_reports.browser_child,"browser_repeat");
        struct process *peer=proc_find(child);
        NATIVE_REQUIRE(peer && peer->ppid==p->pid && peer->personality==PROC_NATIVE && peer->state==PROC_LIVE,"browser_identity");
        native_reports.browser_child=child;
    } else if (browser && !strncmp(line,"case=browser-download ",22)) {
        uint32_t phase,bytes;
        NATIVE_REQUIRE(report_unsigned(line,"phase",&phase) && phase<=1,"download_phase");
        NATIVE_REQUIRE(report_unsigned(line,"bytes",&bytes) && bytes<=256u*1024u*1024u,"download_bytes");
        (void)browser_progress_update(&native_reports.download_progress,phase,bytes,g_ticks);
    } else if (browser && !strncmp(line,"case=browser-page ",18)) {
        /* One outcome per case; every field is re-validated here so that no
         * browser text reaches the record grammar unchecked. */
        uint32_t status,bytes;
        NATIVE_REQUIRE(!native_reports.browser_done,"page_repeat");
        NATIVE_REQUIRE(report_unsigned(line,"status",&status) && status<=999,"page_status");
        NATIVE_REQUIRE(report_unsigned(line,"bytes",&bytes),"page_bytes");
        NATIVE_REQUIRE(report_token(line,"tls",native_reports.page_tls,sizeof(native_reports.page_tls),false),"page_tls");
        NATIVE_REQUIRE(report_token(line,"url",native_reports.page_url,sizeof(native_reports.page_url),true),"page_url");
        native_reports.page_status=status; native_reports.page_bytes=bytes;
        native_reports.browser_done=true;
    } else if (!server && !strncmp(line,"case=native-demo ",17)) {
        uint32_t stage, turns, unauthorized, generation;
        NATIVE_FIELD(stage); native_reports.reported_stage=stage;
        NATIVE_FIELD(turns); NATIVE_FIELD(unauthorized); NATIVE_FIELD(generation);
        native_reports.unauthorized |= unauthorized;
        NATIVE_REQUIRE(!unauthorized,"unauthorized");
        NATIVE_REQUIRE(survivor ? stage==2 : stage==1 || stage==3,"stage");
        NATIVE_REQUIRE(!survivor || turns>=native_reports.survivor_turns,"turns_order");
        if (survivor) { native_reports.survivor_stage=stage; native_reports.survivor_turns=turns; native_reports.survivor_snapshot=generation; }
        else native_reports.victim_stage=stage;
    } else if (server && !strncmp(line,"case=native-setup ",18)) {
        uint32_t step,error; NATIVE_FIELD(step); NATIVE_FIELD(error);
        NATIVE_REQUIRE(step && step<ARRAY_SIZE(gate_setup_checks),"setup_step");
        if (!native_reports.setup_step) { native_reports.setup_step=step; native_reports.setup_error=error; }
    } else native_invalid("case");
#undef NATIVE_FIELD
#undef NATIVE_REQUIRE
    return true;
}
static bool native_live(struct process *p)
{
    return p && p->state==PROC_LIVE && p->memory && !native_reports.invalid && !native_reports.setup_step;
}
struct operator_desktop_input {
    struct process *server, *survivor;
    uint64_t events;
};
static bool operator_desktop_event(void *arg)
{
    struct operator_desktop_input *wait = arg;
    struct desktop_activity activity;
    desktop_activity_snapshot(&activity);
    /* A dead participant/invalid report must take the ordinary failure path,
     * rather than disguising a desktop fault as an absent operator. */
    return !native_live(wait->server) || !native_live(wait->survivor) ||
           activity.input_events > wait->events;
}
static void native_reason(char reason[64], const char *fallback)
{
    struct process *server=proc_find(native_reports.server), *survivor=proc_find(native_reports.survivor);
    if (native_reports.invalid)
        ksnprintf(reason,64,"invalid_report:%s",native_reports.invalid_check);
    else if (native_reports.setup_step)
        ksnprintf(reason,64,"setup:%s:%u",gate_setup_checks[native_reports.setup_step],native_reports.setup_error);
    else if (native_reports.server && (!server || server->state!=PROC_LIVE))
        ksnprintf(reason,64,"server_exit:%d",server ? server->status : -1);
    else if (native_reports.survivor && (!survivor || survivor->state!=PROC_LIVE))
        ksnprintf(reason,64,"survivor_exit:%d",survivor ? survivor->status : -1);
    else ksnprintf(reason,64,"%s",fallback);
}
static void native_launch_record(uint64_t start, const char *failure)
{
    char reason[64]; native_reason(reason,failure ? failure : "ok");
    rec_emit("crash-isolation","DATA","case=launch server=desktop pid=%u survivor=%u control=%08x stage=%u ticks=%llu reason=%s",
        native_reports.server,native_reports.reported_survivor,native_reports.reported_control,
        native_reports.reported_stage,g_ticks-start,reason);
}
static void native_step_record(unsigned command, uint32_t generation, const char *failure)
{
    struct process *server=proc_find(native_reports.server), *survivor=proc_find(native_reports.survivor), *victim=proc_find(native_reports.victim);
    char reason[64];
    if (command) native_reason(reason,failure);
    else ksnprintf(reason,sizeof(reason),"%s",failure);
    rec_emit("crash-isolation","DATA","case=step server=desktop command=%u generation=%u reached=%u live=%u survivor=%u victim=%u reason=%s",
        command,generation,native_reports.generation,server && server->state==PROC_LIVE,
        survivor && survivor->state==PROC_LIVE,victim && victim->state==PROC_LIVE,reason);
}
static const char *native_command_failure;
static bool native_command_argument(struct process *server, unsigned command, uint32_t *generation,const char *argument)
{
    native_command_failure="missing_control";
    if (!native_live(server) || !native_reports.control) return false;
    struct gate_control control={.command=command,.generation=++*generation};
    if(argument)ksnprintf(control.fixture,sizeof(control.fixture),"%s",argument);
    native_command_failure="control_write";
    if (ua_write(server->memory,native_reports.control,&control,sizeof(control))) return false;
    uint64_t deadline=g_ticks+3000;
    while (native_live(server) && (native_reports.generation<*generation || (command==GATE_SNAPSHOT && native_reports.survivor_snapshot<*generation)) && g_ticks<deadline) task_sleep_ms(1);
    native_command_failure=command==GATE_SNAPSHOT ? "snapshot_timeout" : "command_timeout";
    bool ready=native_live(server) && native_reports.generation==*generation && (command!=GATE_SNAPSHOT || native_reports.survivor_snapshot==*generation);
    if (native_reports.generation>*generation || (command==GATE_SNAPSHOT && native_reports.survivor_snapshot>*generation)) native_command_failure="generation_mismatch";
    return ready;
}
static bool native_command(struct process *server,unsigned command,uint32_t *generation)
{ return native_command_argument(server,command,generation,0); }
static uint32_t native_digest(void)
{
    const struct fb_device *d=fbdev_get();
    if (!d->present || !d->mapped) return 0;
    /* The cfg-only console prompt occupies the first 16 pixel rows. Its
     * pixels cannot supply evidence that the desktop responded to input.
     * Ordinary runner boots still hash the complete framebuffer. */
    uint32_t first=probes_operator_mode && d->pitch && d->size/d->pitch>16 ? 16*d->pitch : 0;
    return fnv1a32(d->mapped+first,d->size-first,2166136261u);
}
static bool native_payload_present(void)
{
    const struct ciuki_file_ops *ops=proc_get_file_ops();
    struct ciuki_file file={0};
    if (!ops || !ops->open || ops->open(proc_supervisor()->cwd,"/Programs/desktop",&file)) return false;
    if (file.close) file.close(file.cookie);
    return true;
}
static bool native_proc_equal(const struct proc_ledger *a,const struct proc_ledger *b)
{
    return a->processes==b->processes && a->threads==b->threads && a->zombies==b->zombies &&
        a->handles==b->handles && a->extents==b->extents && a->backing==b->backing && a->tables==b->tables;
}
/* Diagnostic only: retain kinds, never references or a tolerance in the ledger.
 * Static storage avoids putting the 64 x 128 slot map on the kernel stack. */

static uint8_t native_handle_kind(struct process *p, unsigned fd)
{
    if (!p || !p->fds || !p->fds[fd].object) return 0;
    struct file_description *f=file_fd(p,(int32_t)fd);
    if (f && f->node) return 1+(uint8_t)f->node->kind;
    struct desktop_description *d=desktop_fd(p,(int32_t)fd);
    return d ? 32+(uint8_t)d->kind : 255;
}
static const char *native_handle_name(uint8_t kind)
{
    switch (kind) {
    case 0: return "none";
    case 1+PX_MEDIA: return "media";
    case 1+PX_SESSION: return "session";
    case 1+PX_NET: return "net";
    case 1+PX_MIXER: return "mixer";
    case 1+PX_AUDIO: return "audio";
    case 1+PX_FILE: return "file";
    case 1+PX_DIRECTORY: return "directory";
    case 1+PX_CONSOLE: return "console";
    case 1+PX_NULL: return "null";
    case 32+DESKTOP_SURFACE: return "surface";
    case 32+DESKTOP_CHANNEL: return "channel";
    case 32+DESKTOP_DISPLAY: return "display";
    case 32+DESKTOP_INPUT: return "input";
    case 32+DESKTOP_LISTEN: return "listen";
    default: return "other";
    }
}
static void native_handles_snapshot(void)
{
    if (!desktop_probe_storage) return;
    memset(native_handles,0,sizeof(native_handles));
    for (unsigned slot=0;slot<CIUKI_PROCESS_MAX;slot++) {
        struct process *p=proc_at_slot(slot);
        if (!p) continue;
        native_handles[slot].pid=p->pid;
        for (unsigned fd=0;fd<CIUKI_OPEN_MAX;fd++)
            native_handles[slot].kind[fd]=native_handle_kind(p,fd);
    }
}
static void native_handles_record(unsigned cycle)
{
    if (!desktop_probe_storage) return;
    for (unsigned slot=0;slot<CIUKI_PROCESS_MAX;slot++) {
        struct process *p=proc_at_slot(slot);
        const struct native_handle_baseline *b=&native_handles[slot];
        for (unsigned fd=0;fd<CIUKI_OPEN_MAX;fd++) {
            uint8_t now=native_handle_kind(p,fd), before=b->kind[fd];
            if (before==now && (!p || b->pid==p->pid)) continue;
            if (before) rec_emit("crash-isolation","DATA",
                "case=handle server=desktop cycle=%u pid=%u fd=%u stage=baseline kind=%s",
                cycle,b->pid,fd,native_handle_name(before));
            if (now) rec_emit("crash-isolation","DATA",
                "case=handle server=desktop cycle=%u pid=%u fd=%u stage=restored kind=%s",
                cycle,p->pid,fd,native_handle_name(now));
        }
    }
}
static int native_crash_isolation(void)
{
    if (!desktop_probe_storage) return -ENOMEM;
    const char *name="crash-isolation";
    int gate=storage_enable_write(storage_get(),2);
    rec_emit(name,"DATA","case=write-gate expected=0 observed=%d",gate);
    if (gate) { rec_emit(name,"END","status=FAIL reason=write_gate"); return 1; }
    /* fx-acc28: the first account batch before the ledgers and the desktop credential. */
    (void)supervisor_probe_system_volume();
    struct desktop_ledger initial,final;
    struct proc_ledger before,after;
    desktop_snapshot(&initial); proc_snapshot(&before);
    struct process *owner=0,*server=0,*survivor=0;
    uint32_t deaths=supervisor_desktop_deaths(), generation=0, cycles=0;
    bool operator_absent=false;
    uint64_t launch_start=g_ticks;
    memset(&native_reports,0,sizeof(native_reports));
    memset(&v3_observation,0,sizeof(v3_observation));
    bool pass=!proc_prepare(proc_supervisor(),&owner);
    if (!pass) { native_launch_record(launch_start,"controller_setup"); goto finished; }
    proc_publish(owner,0);
    int made=supervisor_spawn_desktop_probe(&server);
    if (made<0) { rec_emit(name,"ERROR","server=desktop reason=desktop_launch error=%d",made); native_launch_record(launch_start,"desktop_launch"); pass=false; goto cleanup; }
    server->ppid=owner->pid;
    native_reports.active=true; native_reports.server=server->pid;
    rec_emit(name,"DATA","case=payload server=desktop path=/Programs/desktop clients=/System/tests/demo");
    uint32_t server_pid=server->pid,server_cr3=server->memory->as.pd_phys,server_pgid=server->pgid;
    uint64_t deadline=g_ticks+10000;
    while (native_live(server) && !native_reports.survivor_stage && g_ticks<deadline) task_sleep_ms(1);
    survivor=proc_find(native_reports.survivor);
    const char *launch_failure="survivor_timeout";
    pass=native_live(server) && native_live(survivor) && native_reports.survivor_stage==2;
    if (pass) { pass=native_command(server,GATE_SNAPSHOT,&generation); launch_failure=native_command_failure; }
    native_launch_record(launch_start,pass ? 0 : launch_failure);
    if (!pass) goto cleanup;
    uint32_t survivor_pid=survivor->pid,survivor_cr3=survivor->memory->as.pd_phys,survivor_pgid=survivor->pgid;
    pass=server_cr3!=survivor_cr3 && server_pgid!=survivor_pgid;
    if (!pass) native_step_record(GATE_SNAPSHOT,generation,"identity");
    rec_emit(name,"DATA","case=identity server=desktop server_pid=%u survivor_pid=%u server_pgid=%u survivor_pgid=%u",
        server_pid,survivor_pid,server_pgid,survivor_pgid);
    rec_emit(name,"DATA","case=spaces server=desktop server_cr3=%08x survivor_cr3=%08x",server_cr3,survivor_cr3);
    for (;pass && cycles<100;cycles++) {
        struct desktop_ledger baseline,restored;
        struct proc_ledger baseline_proc,restored_proc;
        desktop_snapshot(&baseline); proc_snapshot(&baseline_proc);
        native_handles_snapshot();
        native_reports.victim_stage=0;
        pass=native_command(server,GATE_SPAWN,&generation);
        if (!pass) { native_step_record(GATE_SPAWN,generation,native_command_failure); break; }
        struct process *victim=proc_find(native_reports.victim);
        pass=native_live(victim);
        if (!pass) {
            char reason[64]; ksnprintf(reason,sizeof(reason),"victim_exit:%d",victim ? victim->status : -1);
            native_step_record(GATE_SPAWN,generation,reason); break;
        }
        uint32_t victim_pid=victim->pid,victim_cr3=victim->memory->as.pd_phys,victim_pgid=victim->pgid;
        pass=victim_cr3!=server_cr3 && victim_cr3!=survivor_cr3 && victim_pgid!=server_pgid && victim_pgid!=survivor_pgid;
        deadline=g_ticks+3000;
        while (pass && native_live(victim) && native_reports.victim_stage!=1 && g_ticks<deadline) task_sleep_ms(1);
        if (!pass || native_reports.victim_stage!=1) {
            native_step_record(GATE_SPAWN,generation,pass ? "victim_timeout" : "victim_identity"); pass=false; break;
        }
        pass=native_command(server,GATE_RELEASE,&generation);
        if (!pass) { native_step_record(GATE_RELEASE,generation,native_command_failure); break; }
        deadline=g_ticks+3000;
        while (pass && victim->state!=PROC_ZOMBIE && g_ticks<deadline) { proc_collect(); task_sleep_ms(1); }
        int status=victim->state==PROC_ZOMBIE ? victim->status : -1;
        unsigned expected=cycles%5==1 ? SIGPIPE : SIGSEGV;
        pass=pass && native_reports.victim_stage==3 && status==(int)expected;
        rec_emit(name,"DATA","case=victim server=desktop cycle=%u pid=%u cr3=%08x pgid=%u kind=%s expected=%u status=%d",
            cycles+1,victim_pid,victim_cr3,victim_pgid,gate_faults[cycles%5],expected,status);
        if (!pass) { native_step_record(GATE_RELEASE,generation,native_reports.victim_stage!=3 ? "victim_stage" : status==-1 ? "victim_exit_timeout" : "victim_status"); break; }
        if (!native_command(server,GATE_REAP,&generation)) { native_step_record(GATE_REAP,generation,native_command_failure); pass=false; break; }
        uint32_t start_server=native_reports.replies,start_client=native_reports.survivor_turns;
        native_reports.survivor_stage=0;
        uint64_t start_tick=g_ticks;
        pass=native_command(server,GATE_RUN,&generation);
        if (!pass) { native_step_record(GATE_RUN,generation,native_command_failure); break; }
        deadline=start_tick+3000;
        while (pass && native_live(server) && native_live(survivor) && g_ticks<deadline &&
               (native_reports.survivor_stage!=2 || native_reports.survivor_turns-start_client<100 || g_ticks-start_tick<100)) task_sleep_ms(1);
        pass=native_live(server) && native_live(survivor) && native_reports.survivor_stage==2 && native_reports.survivor_turns-start_client>=100 && g_ticks-start_tick>=100;
        if (!pass) { native_step_record(GATE_RUN,generation,"progress_timeout"); break; }
        if (!native_command(server,GATE_SNAPSHOT,&generation)) { native_step_record(GATE_SNAPSHOT,generation,native_command_failure); pass=false; break; }
        desktop_snapshot(&restored); proc_snapshot(&restored_proc);
        if (baseline_proc.handles!=restored_proc.handles) native_handles_record(cycles+1);
        pass=pass && native_live(server) && native_live(survivor) &&
            server->pid==server_pid && survivor->pid==survivor_pid &&
            server->memory->as.pd_phys==server_cr3 && survivor->memory->as.pd_phys==survivor_cr3 &&
            server->pgid==server_pgid && survivor->pgid==survivor_pgid &&
            native_reports.replies-start_server>=100 && native_reports.survivor_turns-start_client>=100 &&
            native_reports.survivor_stage==2 && g_ticks-start_tick>=100 &&
            !native_reports.unauthorized && desktop_ledgers_equal(&baseline,&restored) && native_proc_equal(&baseline_proc,&restored_proc) &&
            supervisor_desktop_deaths()==deaths;
        rec_emit(name,"DATA","case=progress server=desktop cycle=%u server_replies=%u replies=%u ticks=%llu unauthorized_access=%u desktop_restarts=%u",
            cycles+1,native_reports.replies-start_server,native_reports.survivor_turns-start_client,g_ticks-start_tick,
            native_reports.unauthorized,supervisor_desktop_deaths()-deaths);
        rec_emit(name,"DATA","case=restored server=desktop cycle=%u equal=%u processes_equal=%u procs=%u/%u threads=%u/%u zombies=%u/%u handles=%u/%u extents=%u/%u backing=%u/%u tables=%u/%u",cycles+1,desktop_ledgers_equal(&baseline,&restored),native_proc_equal(&baseline_proc,&restored_proc),
                 baseline_proc.processes,restored_proc.processes,baseline_proc.threads,restored_proc.threads,baseline_proc.zombies,restored_proc.zombies,baseline_proc.handles,restored_proc.handles,
                 baseline_proc.extents,restored_proc.extents,baseline_proc.backing,restored_proc.backing,baseline_proc.tables,restored_proc.tables);
        if (!pass) native_step_record(GATE_SNAPSHOT,generation,"restored_contract");
    }
    rec_emit(name,"DATA","case=cycles server=desktop cycles=%u desktop_restarts=%u",cycles,supervisor_desktop_deaths()-deaths);
    if (pass && probes_desktop_v3_selected(g_boot.test_request,g_boot.test_request_len,g_boot.flags)) {
        pass=native_command(server,GATE_V3,&generation);
        deadline=g_ticks+20000;
        while(pass && native_live(server) && v3_observation.phase<2 && g_ticks<deadline)task_sleep_ms(1);
        pass=pass && native_live(server) && v3_observation.phase==2;
        if(pass)rec_emit(name,"ARM","server=desktop action=desktop_v3");
        deadline=g_ticks+60000;
        while(pass && native_live(server) && v3_observation.phase<8 && g_ticks<deadline)task_sleep_ms(1);
        pass=pass && native_live(server) && v3_observation.phase==8;
        task_sleep_ms(3000);
        goto cleanup;
    }
    if (pass) {
        pass=native_command(server,GATE_INTERACT,&generation);
        if (!pass) { native_step_record(GATE_INTERACT,generation,native_command_failure); goto cleanup; }
        /* Let the desktop restore pixels after the command's report. */
        task_sleep_ms(20);
        struct desktop_activity a,b;
        desktop_activity_snapshot(&a); uint32_t digest=native_digest();
        const char *criteria=probes_operator_mode ? "operator" : "exact";
        rec_emit(name,"ARM","server=desktop action=post_fault_input criteria=%s presents=%llu input_events=%llu pixel_digest=%08x",criteria,a.presents,a.input_events,digest);
        if (probes_operator_mode) {
            struct operator_desktop_input wait={server,survivor,a.input_events};
            operator_absent=!probes_operator_wait(operator_desktop_event,deadline_after_ms,
                                                  task_sleep_ms,console_operator_prompt,&wait);
            if (operator_absent) {
                rec_emit(name,"DATA","case=interaction server=desktop criteria=operator subcase=interaction status=not_run reason=operator_absent");
                pass=native_live(server) && native_live(survivor) && supervisor_desktop_deaths()==deaths;
                goto cleanup;
            }
        }
        uint64_t start=g_ticks; deadline=start+60000; /* QMP delivers ~0.3 s per batch; the loop ends early on success */
        unsigned app_emitted=0; int app_gate=1;
        do {
            task_sleep_ms(10); desktop_activity_snapshot(&b);
            /* f2-31/f2-32: the Files and CiukNote cases write to C: and run a longer script. */
            if (native_reports.app && app_gate==1) {
                app_gate=storage_enable_write(storage_get(),2);
                rec_emit(name,"DATA","case=%s-write-gate server=desktop expected=0 observed=%d",native_app_case(),app_gate);
                deadline=start+180000; /* app scripts: ~300 batches at ~0.3 s each through QMP */
            }
            while (app_emitted<native_reports.checkpoint) {
                app_emitted++;
                rec_emit(name,"DATA","case=%s-checkpoint server=desktop checkpoint=%u pixel_digest=%08x",
                         native_app_case(),app_emitted,native_reports.checkpoint_digest[app_emitted]);
            }
        }
        while (native_live(server) && g_ticks<deadline && (native_reports.keys<2 || native_reports.motion<1 || native_reports.buttons<2 || b.presents<=a.presents || g_ticks-start<500 ||
               (native_reports.shell && shell_probe_pending(native_reports.shell_stage,native_reports.keys,native_reports.buttons))));
        while (app_emitted<native_reports.checkpoint) {
            app_emitted++;
            rec_emit(name,"DATA","case=%s-checkpoint server=desktop checkpoint=%u pixel_digest=%08x",
                     native_app_case(),app_emitted,native_reports.checkpoint_digest[app_emitted]);
        }
        if (native_reports.app) pass=pass && !app_gate && native_reports.checkpoint==native_app_checkpoints();
        uint32_t next_digest=native_digest();
        pass=pass && native_live(server) && native_live(survivor) && b.input_events>a.input_events && b.presents>a.presents &&
            next_digest!=digest && native_reports.keys>=2 && native_reports.motion>=1 && native_reports.buttons>=2 &&
            (!native_reports.shell || !shell_probe_pending(native_reports.shell_stage,native_reports.keys,native_reports.buttons)) &&
            server->pid==server_pid && survivor->pid==survivor_pid && supervisor_desktop_deaths()==deaths;
        rec_emit(name,"DATA","case=interaction server=desktop criteria=%s stage=before presents=%llu input_events=%llu pixel_digest=%08x",criteria,a.presents,a.input_events,digest);
        rec_emit(name,"DATA","case=interaction server=desktop criteria=%s stage=after presents=%llu input_events=%llu pixel_digest=%08x changed=%u keys=%u motion=%u buttons=%u",criteria,b.presents,b.input_events,next_digest,pass,native_reports.keys,native_reports.motion,native_reports.buttons);
        if (!pass) native_step_record(GATE_INTERACT,generation,"interaction_contract");
        /* Runner observes the frame while its owning desktop is still live.
         * Capture failure/deadline cannot be turned into guest qualification. */
        task_sleep_ms(3000);
    }
cleanup:
    native_reports.active=false;
    if (server) {
        /* Test children belong to the production desktop. Collect them before
         * the desktop, retaining no private result mappings after teardown. */
        for (unsigned i=0;i<2;i++) {
            struct process *child=proc_find(i ? native_reports.victim : native_reports.survivor);
            if (child) desktop_remove(server,child);
        }
        /* f2-33: programs the desktop launched during a scripted interaction
         * (Task Manager, menu children) are its test children too. Collect them
         * before the desktop so they are not adopted by PID 1 past the ledger. */
        struct ciuki_proc_record *children=desktop_probe_storage->snapshots[0];
        unsigned listed=proc_list_snapshot(children,CIUKI_PROCESS_MAX,0);
        for (unsigned i=0;i<listed;i++)
            if (children[i].ppid==server->pid) desktop_remove(server,proc_find(children[i].pid));
        desktop_remove(owner,server);
    }
    if (owner) { proc_stop(owner,0,0); proc_collect(); }
    if (native_reports.app) {
        /* Publish the app case's writes cleanly for the host checker. */
        int flushed=storage_sync();
        rec_emit(name,"DATA","case=%s-durable server=desktop flush_result=%d checker=host_required",native_app_case(),flushed);
        pass=pass && !flushed;
    }
finished:
    desktop_snapshot(&final); proc_snapshot(&after);
    bool objects=desktop_ledgers_equal(&initial,&final), processes=native_proc_equal(&before,&after);
    if (!objects || !processes) native_step_record(0,generation,"cleanup_ledger");
    pass=pass && objects && processes;
    rec_emit(name,"DATA","case=ledger server=desktop objects_equal=%u processes_equal=%u descriptions=%u surfaces=%u pages=%u channels=%u messages=%u grants=%u",
        objects,processes,final.descriptions,final.surfaces,final.pages,final.channels,final.messages,final.grants);
    if (pass && operator_absent) {
        rec_emit(name,"END","server=desktop status=NOT_RUN reason=operator_absent");
        return -ECANCELED;
    }
    rec_emit(name,"END",pass ? "server=desktop status=PASS" : "server=desktop status=FAIL reason=desktop_contract");
    return pass ? 0 : 1;
}

/* f5-10C2 w32-dialogs: the production desktop (gate mode) starts w32srv and
 * the authored PE fixture /System/Win32/Fixtures/dialogs-exercise.exe. The
 * kernel validates the fixture's identity (child of this desktop, Win32
 * personality), reads its result block from the fixture's own address space
 * (src/probes/win32_dialogs/controller.h), releases it, and publishes the
 * records; application output is never evidence. The result page at
 * W32_DIALOGS_RESULT_VA (0x10000000) avoids the loader's top-down metadata
 * at 0x6fff0000; controller.h owns the fixture's address agreement. */
static void w32_fixture_remove_tree(struct process *,struct process *);
static int probe_w32_fixture(unsigned kind)
{
    if (!desktop_probe_storage) return -ENOMEM;
    bool media=kind==1,gl=kind==2;
    const char *name=gl ? "w32-gl" : media ? "w32-media" : "w32-dialogs";
    rec_emit(name,"BEGIN",0);
    const struct fb_device *display=fbdev_get();
    if (!display->present || (g_boot.flags & CBI_F_SAFE_MODE) || !native_payload_present()) {
        rec_emit(name,"END","status=FAIL reason=desktop_unavailable");
        return 1;
    }
    /* Test selectors start with C: read-only (mount.c storage_probe_readonly).
     * w32srv commits its registry directory (C:\WINDOWS\SERVICE.CRS.<slot>)
     * before it issues the first handle; without the F1 write gate every
     * commit fails with EROFS, no registry round trip completes and the
     * desktop never starts the fixture (first QEMU run, image ec9f5854). */
    int gate=storage_enable_write(storage_get(),2);
    rec_emit(name,"DATA","case=write-gate expected=0 observed=%d",gate);
    if (gate) { rec_emit(name,"END","status=FAIL reason=write_gate"); return 1; }
    /* fx-acc28: the first account batch before the ledgers and the desktop credential. */
    (void)supervisor_probe_system_volume();
    struct desktop_ledger initial,final;
    struct proc_ledger before,after;
    desktop_snapshot(&initial); proc_snapshot(&before);
    struct process *owner=0,*server=0,*child=0;
    uint32_t generation=0,child_pid=0,exit_code=0xffffffffu;
    union { struct w32_dialogs_result r; struct w32_media_result m; struct w32_gl_result gl; } result;
    memset(&result,0,sizeof(result));
    struct w32_dialogs_result *r=&result.r;
    memset(&native_reports,0,sizeof(native_reports));
    bool valid=false,released=false;
    const char *failure="controller_setup";
    bool pass=!proc_prepare(proc_supervisor(),&owner);
    if (!pass) goto finished;
    proc_publish(owner,0);
    int made=supervisor_spawn_desktop_probe(&server);
    if (made<0) { failure="desktop_launch"; pass=false; goto cleanup; }
    server->ppid=owner->pid;
    native_reports.active=true; native_reports.server=server->pid;
    native_reports.dialogs=!gl;
    native_reports.core_fixture=gl ? W32_FIXTURE_GL+1 : 0;
    uint64_t deadline=g_ticks+10000;
    while (native_live(server) && !native_reports.survivor_stage && g_ticks<deadline) task_sleep_ms(1);
    pass=native_live(server) && native_reports.survivor_stage==2;
    if (!pass) { failure="survivor_timeout"; goto cleanup; }
    pass=native_command(server,GATE_SNAPSHOT,&generation) &&
        (gl ? native_command_argument(server,GATE_W32_FIXTURE,&generation,"gl-exercise") :
              native_command(server,media ? GATE_MEDIA : GATE_DIALOGS,&generation));
    if (!pass) { failure=native_command_failure; goto cleanup; }
    /* The desktop spawns the fixture only once w32srv has registered its
     * endpoint (first QEMU run: the fixture's startup met no server, 1062,
     * and exited c0000142); w32srv takes 1-2 s to start under TCG. */
    deadline=g_ticks+20000;
    while (native_live(server) && !(gl ? native_reports.core_child : native_reports.dialogs_child) && g_ticks<deadline) task_sleep_ms(1);
    child_pid=gl ? native_reports.core_child : native_reports.dialogs_child;
    child=child_pid ? proc_find(child_pid) : 0;
    pass=child && child->ppid==server->pid && child->personality==PROC_WIN32 && !native_reports.invalid;
    rec_emit(name,"DATA","case=fixture path=%s pid=%u server_pid=%u",gl ? W32_GL_PATH : media ? W32_MEDIA_PATH : W32_DIALOGS_PATH,child_pid,server->pid);
    if (!pass) { failure=native_reports.invalid ? native_reports.invalid_check : "fixture_identity"; goto cleanup; }
    /* The fixture waits up to 5 s for w32srv, then runs; 120 s bound. */
    deadline=g_ticks+120000;
    while (g_ticks<deadline && (child=proc_find(child_pid)) && child->state==PROC_LIVE) {
        if (!ua_read(child->memory,&result,gl ? W32_GL_RESULT_VA : media ? W32_MEDIA_RESULT_VA : W32_DIALOGS_RESULT_VA,sizeof(result)) && r->done) break;
        task_sleep_ms(5);
    }
    child=proc_find(child_pid);
    valid=child && child->state==PROC_LIVE && (gl ? w32_gl_valid(&result.gl) : media ? w32_media_valid(&result.m) : w32_dialogs_valid(r));
    if (valid) {
        uint32_t one=1;
        released=!ua_write(child->memory,(gl ? W32_GL_RESULT_VA : media ? W32_MEDIA_RESULT_VA : W32_DIALOGS_RESULT_VA)+offsetof(struct w32_dialogs_result,release),&one,4);
    }
    /* In gate mode the desktop does not reap this child: its exit stays. */
    deadline=g_ticks+5000;
    while ((child=proc_find(child_pid)) && child->state!=PROC_ZOMBIE && g_ticks<deadline) task_sleep_ms(1);
    if (child && child->state==PROC_ZOMBIE) exit_code=(uint32_t)child->raw_exit;
    if (valid) {
        if(gl) w32_gl_publish(&result.gl,exit_code,rec_emit);
        else if (media) w32_media_publish(&result.m,exit_code,rec_emit);
        else w32_dialogs_publish(r,exit_code,rec_emit);
    }
    pass=valid && released && !native_reports.invalid && !exit_code && !r->errors && (gl || media || (!r->teardown_errors && !r->live_windows && !r->live_menus));
    if (!pass) failure=!valid ? "fixture_result" : exit_code ? "fixture_exit" : "fixture_errors";
cleanup:
    native_reports.active=false;
    native_reports.dialogs=false;
    native_reports.core_fixture=0;
    if (server && gl) w32_fixture_remove_tree(owner,server);
    else if (server) {
        /* The fixture and w32srv are the desktop's children: collect them
         * before the desktop so nothing is adopted past the ledger. */
        struct ciuki_proc_record *children=desktop_probe_storage->snapshots[1];
        unsigned listed=proc_list_snapshot(children,CIUKI_PROCESS_MAX,0);
        for (unsigned i=0;i<listed;i++)
            if (children[i].ppid==server->pid) desktop_remove(server,proc_find(children[i].pid));
        desktop_remove(owner,server);
    }
    if (owner) { proc_stop(owner,0,0); proc_collect(); }
finished:
    desktop_snapshot(&final); proc_snapshot(&after);
    bool objects=desktop_ledgers_equal(&initial,&final), processes=native_proc_equal(&before,&after);
    rec_emit(name,"DATA","case=ledger objects_equal=%u processes_equal=%u",objects,processes);
    if (pass && (!objects || !processes)) { pass=false; failure="cleanup_ledger"; }
    if (pass) rec_emit(name,"END","status=PASS");
    else rec_emit(name,"END","status=FAIL reason=%s",failure ? failure : "unknown");
    return pass ? 0 : 1;
}
#include "f5_restart_observer.inc"
CIUKI_F5_PROBE("w32-restart",probe_w32_restart);

static int probe_w32_dialogs(void) { return probe_w32_fixture(false); }
static int probe_w32_media(void) { return probe_w32_fixture(true); }
CIUKI_F5_PROBE("w32-dialogs",probe_w32_dialogs);
CIUKI_F5_PROBE("w32-media",probe_w32_media);

static int probe_w32_gl(void) { return probe_w32_fixture(2); }
CIUKI_F5_PROBE("w32-gl",probe_w32_gl);

/* f6-18 f6:browser run=<id> url=<url> [now=1]: the desktop (gate mode) starts
 * /Programs/netsurf --test=browser <url> through GATE_BROWSER; the browser
 * reports one page outcome (status, decoded bytes, TLS verdict, final URL)
 * through probe call 3, validated above and republished as DATA case=page.
 * Test-profile state armed here and disarmed on every exit: the resolver
 * entries fixture.test/untrusted.test -> 10.0.2.100 (the runner's guestfwd
 * address); the browser's test trust anchor is gated by the same selector,
 * which it reads through probe call 5. Nothing here runs on a normal boot. */
#define BROWSER_FIXTURE_ADDRESS ((uint32_t)10 | (uint32_t)0 << 8 | (uint32_t)2 << 16 | (uint32_t)100 << 24)
static int probe_browser(void)
{
    if (!desktop_probe_storage) return -ENOMEM;
    const char *name="browser";
    rec_emit(name,"BEGIN",0);
    struct probe_selection selected;
    if (!probes_parse_selector(g_boot.test_request,g_boot.test_request_len,g_boot.flags,&selected) ||
        selected.phase!=6 || strncmp(selected.probe,"browser",8) || !selected.url[0]) {
        rec_emit(name,"END","status=FAIL reason=selector"); return 1;
    }
    bool now=!!(selected.flags & PROBE_BROWSER_NOW);
    const struct fb_device *display=fbdev_get();
    if (!display->present || (g_boot.flags & CBI_F_SAFE_MODE) || !native_payload_present()) {
        rec_emit(name,"END","status=FAIL reason=desktop_unavailable"); return 1;
    }
    int gate=storage_enable_write(storage_get(),2);
    rec_emit(name,"DATA","case=write-gate expected=0 observed=%d",gate);
    if (gate) { rec_emit(name,"END","status=FAIL reason=write_gate"); return 1; }
    /* fx-acc28: the first account batch before the ledgers and the desktop credential. */
    (void)supervisor_probe_system_volume();
    /* The user network's DHCP (slirp) answers within seconds; 30 s bound. */
    uint64_t start=g_ticks; uint32_t ip=0; int port=net_stack_primary();
    while (port>=0 && g_ticks-start<30000) { net_stack_address((unsigned)port,&ip); if (ip) break; task_sleep_ms(50); }
    rec_emit(name,"DATA","case=network primary=%d address=%u.%u.%u.%u dhcp_error=%d wait_ms=%llu",port,
             ip & 255,(ip>>8) & 255,(ip>>16) & 255,ip>>24,port>=0 ? net_stack_dhcp_error((unsigned)port) : 0,
             (unsigned long long)(g_ticks-start));
    if (port<0 || !ip) { rec_emit(name,"END","status=FAIL reason=network_unavailable"); return 1; }
    int armed=net_resolve_override("fixture.test",BROWSER_FIXTURE_ADDRESS);
    if (!armed) armed=net_resolve_override("untrusted.test",BROWSER_FIXTURE_ADDRESS);
    rec_emit(name,"DATA","case=resolver names=fixture.test,untrusted.test address=10.0.2.100 armed=%d",armed);
    if (armed) { rec_emit(name,"END","status=FAIL reason=resolver_override"); return 1; }
    /* Ready cases wait for the pool (EAGAIN until seeded, 90 s bound); the
     * now=1 case launches at once so the browser meets the not-ready path. */
    start=g_ticks; bool ready=false; unsigned polls=0;
    while (!now && g_ticks-start<90000) {
        uint8_t seed[32]; int e=entropy_get(seed,sizeof(seed)); polls++;
        entropy_erase(seed,sizeof(seed));
        if (e!=-EAGAIN) { ready=e==0; break; }
        task_sleep_ms(250);
    }
    rec_emit(name,"DATA","case=entropy waited=%u ready=%u polls=%u wait_ms=%llu",!now,ready,polls,(unsigned long long)(g_ticks-start));
    if (!now && !ready) {
        net_resolve_override("fixture.test",0); net_resolve_override("untrusted.test",0);
        rec_emit(name,"END","status=FAIL reason=entropy_not_ready"); return 1;
    }
    struct desktop_ledger initial,final;
    struct proc_ledger before,after;
    desktop_snapshot(&initial); proc_snapshot(&before);
    struct process *owner=0,*server=0,*child=0;
    uint32_t generation=0,child_pid=0;
    memset(&native_reports,0,sizeof(native_reports));
    const char *failure="controller_setup";
    bool pass=!proc_prepare(proc_supervisor(),&owner);
    if (!pass) goto finished;
    proc_publish(owner,0);
    int made=supervisor_spawn_desktop_probe(&server);
    if (made<0) { failure="desktop_launch"; pass=false; goto cleanup; }
    server->ppid=owner->pid;
    native_reports.active=true; native_reports.server=server->pid; native_reports.browser=true;
    uint64_t deadline=g_ticks+10000;
    while (native_live(server) && !native_reports.survivor_stage && g_ticks<deadline) task_sleep_ms(1);
    pass=native_live(server) && native_reports.survivor_stage==2;
    if (!pass) { failure="survivor_timeout"; goto cleanup; }
    pass=native_command(server,GATE_SNAPSHOT,&generation) && native_command_argument(server,GATE_BROWSER,&generation,selected.url);
    if (!pass) { failure=native_command_failure; goto cleanup; }
    deadline=g_ticks+20000;
    while (native_live(server) && !native_reports.browser_child && g_ticks<deadline) task_sleep_ms(1);
    child_pid=native_reports.browser_child;
    child=child_pid ? proc_find(child_pid) : 0;
    pass=child && child->ppid==server->pid && child->personality==PROC_NATIVE && !native_reports.invalid;
    rec_emit(name,"DATA","case=fixture path=/Programs/netsurf pid=%u server_pid=%u url=%s now=%u",child_pid,server->pid,selected.url,now);
    if (!pass) { failure=native_reports.invalid ? native_reports.invalid_check : "browser_identity"; goto cleanup; }
    /* Page/setup is bounded; a download renews only on increasing payload
     * counts from the identified browser child, never polling or log spam. */
    deadline=g_ticks+120000;
    while (g_ticks<browser_progress_deadline(&native_reports.download_progress,deadline) &&
           native_live(server) && !native_reports.browser_done && !native_reports.invalid &&
           (child=proc_find(child_pid)) && child->state==PROC_LIVE) task_sleep_ms(5);
    child=proc_find(child_pid);
    pass=native_reports.browser_done && !native_reports.invalid;
    if (pass) rec_emit(name,"DATA","case=page status=%u bytes=%u tls=%s url=%s",native_reports.page_status,
                       native_reports.page_bytes,native_reports.page_tls,native_reports.page_url);
    else failure=native_reports.invalid ? native_reports.invalid_check : !child || child->state!=PROC_LIVE ? "browser_exit" : "page_timeout";
cleanup:
    native_reports.active=false; native_reports.browser=false;
    net_resolve_override("fixture.test",0); net_resolve_override("untrusted.test",0);
    if (server) {
        /* The browser is the desktop's child: collect it before the desktop
         * so nothing is adopted past the ledger (as the w32 fixtures). */
        struct ciuki_proc_record *children=desktop_probe_storage->snapshots[2];
        unsigned listed=proc_list_snapshot(children,CIUKI_PROCESS_MAX,0);
        for (unsigned i=0;i<listed;i++)
            if (children[i].ppid==server->pid) desktop_remove(server,proc_find(children[i].pid));
        desktop_remove(owner,server);
    }
    if (owner) { proc_stop(owner,0,0); proc_collect(); }
finished:
    desktop_snapshot(&final); proc_snapshot(&after);
    bool objects=desktop_ledgers_equal(&initial,&final), processes=native_proc_equal(&before,&after);
    rec_emit(name,"DATA","case=ledger objects_equal=%u processes_equal=%u",objects,processes);
    if (pass && (!objects || !processes)) { pass=false; failure="cleanup_ledger"; }
    if (pass) rec_emit(name,"END","status=PASS");
    else rec_emit(name,"END","status=FAIL reason=%s",failure ? failure : "unknown");
    return pass ? 0 : 1;
}
CIUKI_F6_PROBE("browser",probe_browser);
/* f5-21b: one authenticated desktop gate and result reader for the core PEs.
 * The registered wrappers live in f5_probes_observers.c. */
static void w32_fixture_remove_tree(struct process *owner,struct process *server)
{
    if (!desktop_probe_storage) return;
    /* Capture the crash coordinator's descendants before parent exit adopts
     * them to PID 1. Stop every captured process, including on a timeout. */
    struct ciuki_proc_record *records=desktop_probe_storage->snapshots[3];
    static unsigned depth[CIUKI_PROCESS_MAX];
    unsigned count=proc_list_snapshot(records,CIUKI_PROCESS_MAX,0);
    memset(depth,0,sizeof(depth));
    for(unsigned round=0;round<count;round++) {
        bool changed=false;
        for(unsigned i=0;i<count;i++)if(!depth[i]) {
            if(records[i].ppid==server->pid)depth[i]=1;
            else for(unsigned j=0;j<count;j++)
                if(depth[j] && records[i].ppid==records[j].pid){depth[i]=depth[j]+1;break;}
            if(depth[i])changed=true;
        }
        if(!changed)break;
    }
    /* Freeze the desktop first: it must not supervise a replacement w32srv
     * while its old child is stopped or collected. */
    proc_stop(server,0,0);
    for(unsigned i=0;i<count;i++)if(depth[i]) {
        struct process *p=proc_find(records[i].pid);
        if(p)proc_stop(p,0,0);
    }
    desktop_remove(owner,server);
    /* proc_collect adopts descendants to PID 1 and reaps them. Do not keep
     * pointers to their old parents across a collection or scheduling point.
     * fx-accmisc: the same teardown bound as desktop_remove (ciuki/probe.h). */
    uint64_t deadline=g_ticks+PROBE_TEARDOWN_MS;
    for(;;) {
        proc_collect();
        struct process *left=0;
        for(unsigned i=0;i<count;i++)if(depth[i] && (left=proc_find(records[i].pid)))break;
        if(!left)break;
        if(g_ticks>=deadline){desktop_remove_overdue(left);break;}
        task_sleep_ms(1);
    }
}
static int w32_fixture_restart_server(struct process *desktop)
{
    if (!desktop_probe_storage) return -ENOMEM;
    struct ciuki_proc_record *records=desktop_probe_storage->snapshots[4];
    unsigned count=proc_list_snapshot(records,CIUKI_PROCESS_MAX,0),matches=0;
    uint32_t pid=0;
    for(unsigned i=0;i<count;i++)
        if(records[i].ppid==desktop->pid && records[i].state==CIUKI_PROC_LIVE) {
            struct process *p=proc_find(records[i].pid);
            if(p && p->personality==PROC_NATIVE && !strncmp(p->name,"w32srv",7)){pid=p->pid;matches++;}
        }
    if(matches!=1)return -ESRCH;
    proc_stop(proc_find(pid),137,SIGKILL);
    uint64_t deadline=g_ticks+3000;
    struct process *old;
    while((old=proc_find(pid)) && old->state!=PROC_ZOMBIE && g_ticks<deadline) {
        proc_collect();task_sleep_ms(1);
    }
    old=proc_find(pid);
    return old && old->state!=PROC_ZOMBIE ? -ETIMEDOUT : 0;
}
int probes_w32_core_fixture(unsigned id)
{
    if(id>=W32_FIXTURE_COUNT)return 1;
    const char *name=w32_core_schemas[id].probe;
    rec_emit(name,"BEGIN",0);
    const struct fb_device *display=fbdev_get();
    if(!display->present || (g_boot.flags & CBI_F_SAFE_MODE) || !native_payload_present()) {
        rec_emit(name,"END","status=FAIL reason=desktop_unavailable");return 1;
    }
    int gate=storage_enable_write(storage_get(),2);
    rec_emit(name,"DATA","case=write-gate expected=0 observed=%d",gate);
    if(gate){rec_emit(name,"END","status=FAIL reason=write_gate");return 1;}
    /* fx-acc28: the first account batch before the ledgers and the desktop credential. */
    (void)supervisor_probe_system_volume();
    struct desktop_ledger initial,final;
    struct proc_ledger before,after;
    desktop_snapshot(&initial);proc_snapshot(&before);
    struct process *owner=0,*server=0,*child=0;
    uint32_t generation=0,child_pid=0,exit_code=0xffffffffu,acknowledged=0;
    union {struct w32_core_result core;struct w32_kernel32_result k32;} result;
    memset(&result,0,sizeof(result));memset(&native_reports,0,sizeof(native_reports));
    bool valid=false,released=false;
    const char *failure="controller_setup";
    bool pass=!proc_prepare(proc_supervisor(),&owner);
    if(!pass)goto finished;
    proc_publish(owner,0);
    int made=supervisor_spawn_desktop_probe(&server);
    if(made<0){failure="desktop_launch";pass=false;goto cleanup;}
    server->ppid=owner->pid;
    native_reports.active=true;native_reports.server=server->pid;native_reports.core_fixture=id+1;
    uint64_t deadline=g_ticks+10000;
    while(native_live(server) && !native_reports.survivor_stage && !native_reports.invalid && g_ticks<deadline)task_sleep_ms(1);
    pass=native_live(server) && native_reports.survivor_stage==2 && !native_reports.invalid;
    if(!pass){failure="survivor_timeout";goto cleanup;}
    pass=native_command(server,GATE_SNAPSHOT,&generation) &&
        native_command_argument(server,GATE_W32_FIXTURE,&generation,w32_fixtures[id].name);
    if(!pass){failure=native_command_failure;goto cleanup;}
    deadline=g_ticks+20000;
    while(native_live(server) && !native_reports.core_child && !native_reports.invalid && g_ticks<deadline)task_sleep_ms(1);
    child_pid=native_reports.core_child;child=child_pid ? proc_find(child_pid) : 0;
    pass=child && child->ppid==server->pid && child->personality==PROC_WIN32 && !native_reports.invalid;
    rec_emit(name,"DATA","case=fixture path=%s pid=%u server_pid=%u",w32_fixtures[id].path,child_pid,server->pid);
    if(!pass){failure=native_reports.invalid ? native_reports.invalid_check : "fixture_identity";goto cleanup;}
    unsigned bytes=id ? sizeof(result.core) : sizeof(result.k32);
    deadline=g_ticks+60000;
    while(g_ticks<deadline && (child=proc_find(child_pid)) && child->state==PROC_LIVE) {
        if(!ua_read(child->memory,&result,w32_fixtures[id].address,bytes)) {
            if(id==W32_FIXTURE_REGISTRY && result.core.magic==W32_CORE_MAGIC &&
               result.core.version==1 && result.core.fixture==id && result.core.request>acknowledged) {
                int error=result.core.request==acknowledged+1 && result.core.request<=2 ?
                    w32_fixture_restart_server(server) : -EINVAL;
                uint32_t reply[2]={result.core.request,(uint32_t)(error<0 ? -error : error)};
                if(ua_write(child->memory,w32_fixtures[id].address+offsetof(struct w32_core_result,acknowledged),reply,sizeof(reply))) {
                    failure="restart_ack";pass=false;goto cleanup;
                }
                acknowledged=reply[0];
                rec_emit(name,"DATA","case=service-restart sequence=%u error=%u",acknowledged,reply[1]);
            }
            if(result.core.done==1)break;
        }
        task_sleep_ms(5);
    }
    child=proc_find(child_pid);
    valid=child && child->state==PROC_LIVE && child->ppid==server->pid &&
        (id ? w32_core_valid(&result.core,id) : w32_kernel32_valid(&result.k32));
    if(valid) {
        uint32_t one=1;
        released=!ua_write(child->memory,w32_fixtures[id].address+offsetof(struct w32_core_result,release),&one,4);
    }
    deadline=g_ticks+5000;
    while((child=proc_find(child_pid)) && child->state!=PROC_ZOMBIE && g_ticks<deadline)task_sleep_ms(1);
    if(child && child->state==PROC_ZOMBIE)exit_code=(uint32_t)child->raw_exit;
    if(valid) {
        if(id)w32_core_publish(&result.core,id,rec_emit);
        else w32_kernel32_publish(&result.k32,rec_emit);
    }
    pass=valid && released && !native_reports.invalid &&
        (id!=W32_FIXTURE_REGISTRY || (acknowledged==2 && result.core.acknowledged==acknowledged)) &&
        (id ? w32_core_pass(&result.core,id,exit_code) : w32_kernel32_pass(&result.k32,exit_code));
    if(!pass)failure=!valid ? "fixture_result" : !released ? "fixture_release" :
        id && result.core.unsupported ? "observation_incomplete" : exit_code ? "fixture_exit" : "fixture_predicates";
cleanup:
    native_reports.active=false;native_reports.core_fixture=0;
    if(server) {
        w32_fixture_remove_tree(owner,server);
    }
    if(owner){proc_stop(owner,0,0);proc_collect();}
finished:
    desktop_snapshot(&final);proc_snapshot(&after);
    bool objects=desktop_ledgers_equal(&initial,&final),processes=native_proc_equal(&before,&after);
    rec_emit(name,"DATA","case=ledger objects_equal=%u processes_equal=%u",objects,processes);
    if(pass && (!objects || !processes)){pass=false;failure="cleanup_ledger";}
    if(pass)rec_emit(name,"END","status=PASS");
    else rec_emit(name,"END","status=FAIL reason=%s",failure);
    return pass ? 0 : 1;
}

/* f5-20D w32-upper-dlls: the production desktop (gate mode) starts w32srv and
 * the authored PE fixture /System/Win32/Fixtures/upper-exercise.exe, which
 * loads every staged reused Wine DLL through the production loader (DllMain
 * attach), exercises one census entry per DLL and frees them. The kernel
 * validates the fixture's identity (child of this desktop, Win32 personality),
 * reads its result block from the fixture's own address space
 * (src/probes/win32_upper/controller.h), releases it, waits for its exit (the
 * builtin DLLs' DllMain detach runs there: a fault or a nonzero status fails
 * the case) and publishes the records. Application output is never evidence.
 * Authored, unrun (f5-20D). */
static struct w32_upper_result upper_result;
static int probe_w32_upper_dlls(void)
{
    if (!desktop_probe_storage) return -ENOMEM;
    const char *name="w32-upper-dlls";
    rec_emit(name,"BEGIN",0);
    const struct fb_device *display=fbdev_get();
    if (!display->present || (g_boot.flags & CBI_F_SAFE_MODE) || !native_payload_present()) {
        rec_emit(name,"END","status=FAIL reason=desktop_unavailable");
        return 1;
    }
    int gate=storage_enable_write(storage_get(),2);
    rec_emit(name,"DATA","case=write-gate expected=0 observed=%d",gate);
    if (gate) { rec_emit(name,"END","status=FAIL reason=write_gate"); return 1; }
    /* fx-acc28: the first account batch before the ledgers and the desktop credential. */
    (void)supervisor_probe_system_volume();
    struct desktop_ledger initial,final;
    struct proc_ledger before,after;
    desktop_snapshot(&initial); proc_snapshot(&before);
    struct process *owner=0,*server=0,*child=0;
    uint32_t generation=0,child_pid=0,exit_code=0xffffffffu;
    struct w32_upper_result *r=&upper_result;
    memset(r,0,sizeof(*r));
    memset(&native_reports,0,sizeof(native_reports));
    bool valid=false,released=false;
    const char *failure="controller_setup";
    bool pass=!proc_prepare(proc_supervisor(),&owner);
    if (!pass) goto finished;
    proc_publish(owner,0);
    int made=supervisor_spawn_desktop_probe(&server);
    if (made<0) { failure="desktop_launch"; pass=false; goto cleanup; }
    server->ppid=owner->pid;
    native_reports.active=true; native_reports.server=server->pid; native_reports.upper=true;
    uint64_t deadline=g_ticks+10000;
    while (native_live(server) && !native_reports.survivor_stage && g_ticks<deadline) task_sleep_ms(1);
    pass=native_live(server) && native_reports.survivor_stage==2;
    if (!pass) { failure="survivor_timeout"; goto cleanup; }
    pass=native_command(server,GATE_SNAPSHOT,&generation) && native_command(server,GATE_UPPER,&generation);
    if (!pass) { failure=native_command_failure; goto cleanup; }
    /* The desktop spawns the fixture only once w32srv answers a registry
     * round trip (as for w32-dialogs); w32srv takes 1-2 s under TCG. */
    deadline=g_ticks+20000;
    while (native_live(server) && !native_reports.upper_child && g_ticks<deadline) task_sleep_ms(1);
    child_pid=native_reports.upper_child;
    child=child_pid ? proc_find(child_pid) : 0;
    pass=child && child->ppid==server->pid && child->personality==PROC_WIN32;
    rec_emit(name,"DATA","case=fixture path=%s pid=%u server_pid=%u",W32_UPPER_PATH,child_pid,server->pid);
    if (!pass) { failure=native_reports.invalid ? native_reports.invalid_check : "fixture_identity"; goto cleanup; }
    /* Sixteen DLLs and their dependencies load under TCG: 120 s bound. */
    deadline=g_ticks+120000;
    while (g_ticks<deadline && (child=proc_find(child_pid)) && child->state==PROC_LIVE) {
        if (!ua_read(child->memory,r,W32_UPPER_RESULT_VA,sizeof(*r)) && r->done) break;
        task_sleep_ms(5);
    }
    child=proc_find(child_pid);
    valid=child && child->state==PROC_LIVE && w32_upper_valid(r);
    if (valid) {
        uint32_t one=1;
        released=!ua_write(child->memory,W32_UPPER_RESULT_VA+offsetof(struct w32_upper_result,release),&one,4);
    }
    /* In gate mode the desktop does not reap this child: its exit stays. The
     * exit runs every builtin DLL's DllMain(DLL_PROCESS_DETACH). */
    deadline=g_ticks+10000;
    while ((child=proc_find(child_pid)) && child->state!=PROC_ZOMBIE && g_ticks<deadline) task_sleep_ms(1);
    if (child && child->state==PROC_ZOMBIE) exit_code=(uint32_t)child->raw_exit;
    if (valid) w32_upper_publish(r,exit_code,rec_emit);
    pass=valid && released && !exit_code && !r->errors && r->loaded==r->dlls && r->entries==r->dlls &&
        r->freed==r->loaded && !r->free_errors;
    if (!pass) failure=!valid ? "fixture_result" : exit_code ? "fixture_exit" : "fixture_errors";
cleanup:
    native_reports.active=false;
    native_reports.upper=false;
    if (server) {
        /* The fixture and w32srv are the desktop's children: collect them
         * before the desktop so nothing is adopted past the ledger. */
        struct ciuki_proc_record *children=desktop_probe_storage->snapshots[5];
        unsigned listed=proc_list_snapshot(children,CIUKI_PROCESS_MAX,0);
        for (unsigned i=0;i<listed;i++)
            if (children[i].ppid==server->pid) desktop_remove(server,proc_find(children[i].pid));
        desktop_remove(owner,server);
    }
    if (owner) { proc_stop(owner,0,0); proc_collect(); }
finished:
    desktop_snapshot(&final); proc_snapshot(&after);
    bool objects=desktop_ledgers_equal(&initial,&final), processes=native_proc_equal(&before,&after);
    rec_emit(name,"DATA","case=ledger objects_equal=%u processes_equal=%u",objects,processes);
    if (pass && (!objects || !processes)) { pass=false; failure="cleanup_ledger"; }
    if (pass) rec_emit(name,"END","status=PASS");
    else rec_emit(name,"END","status=FAIL reason=%s",failure ? failure : "unknown");
    return pass ? 0 : 1;
}
CIUKI_F5_PROBE("w32-upper-dlls",probe_w32_upper_dlls);
#include "installer_probe.inc"
CIUKI_F5_PROBE("w32-installer-nsis",probe_w32_installer_nsis);
#include "installer_title_probe.inc"
CIUKI_F5_PROBE("win32-diablo-shareware",probe_title_diablo);
CIUKI_F5_PROBE("win32-sc",probe_title_starcraft);
CIUKI_F5_PROBE("win32-aoe-trial",probe_title_aoe);
CIUKI_F5_PROBE("win32-half-life-uplink",probe_title_half_life);
CIUKI_F5_PROBE("win32-ut-demo-348",probe_title_ut);
CIUKI_F5_PROBE("win32-wa",probe_title_worms);
CIUKI_F5_PROBE("win32-heroes3-demo",probe_title_heroes3);
CIUKI_F5_PROBE("win32-rct-demo",probe_title_rct);
CIUKI_F5_PROBE("win32-jazz2-shareware",probe_title_jazz2);
CIUKI_F5_PROBE("win32-ta-demo",probe_title_ta);
CIUKI_F5_PROBE("win32-play",probe_title_play);

int supervisor_spawn_standin(struct process *parent, struct process **out)
{
#ifdef CIUKI_DESKTOP_PAYLOAD_BIN
    int result = desktop_payload(parent, 0, -1, out);
    if (result < 0) return result;
    int32_t fds[2];
    int err = grants_install(*out, fds);
    if (err) {
        proc_stop(*out, 1, 0);
        if (parent != proc_supervisor()) desktop_remove(parent, *out);
        else proc_collect();
        *out = 0;
        return err;
    }
    desktop_word(*out, offsetof(struct desktop_result, display), (uint32_t)fds[0]);
    desktop_word(*out, offsetof(struct desktop_result, input), (uint32_t)fds[1]);
    return result;
#else
    (void)parent; (void)out;
    return -ENOENT;
#endif
}

int probe_f2_crash_isolation(void)
{
    const char *name = "crash-isolation";
    const struct fb_device *display=fbdev_get();
    bool payload=display->present && !(g_boot.flags & CBI_F_SAFE_MODE) && native_payload_present();
    int selected=probes_crash_server(g_boot.test_request,g_boot.test_request_len,g_boot.flags,display->present,payload);
    rec_emit(name, "BEGIN", "server=%s",selected>0 ? "desktop" : "standin");
    if (selected<0) { rec_emit(name,"END","status=FAIL reason=selector"); return 1; }
    if (selected) return native_crash_isolation();
#ifndef CIUKI_DESKTOP_PAYLOAD_BIN
    rec_emit(name, "ERROR", "server=standin status=not_run reason=missing_standin_payload");
    rec_emit(name, "END", "server=standin status=FAIL reason=not_run");
    return 1;
#else
    if (!ua_map_shared) {
        rec_emit(name, "ERROR", "server=standin status=not_run reason=missing_shared_mapping_hooks");
        rec_emit(name, "END", "server=standin status=FAIL reason=not_run");
        return 1;
    }
    uint8_t hash[32]; char hex[65];
    sha256(desktop_payload_start, (uint32_t)(desktop_payload_end - desktop_payload_start), hash);
    sha256_hex(hash, hex);
    rec_emit(name, "DATA", "case=payload server=standin sha256=%s", hex);
    struct process *parent = 0, *server = 0, *survivor = 0;
    struct desktop_ledger initial, final;
    desktop_snapshot(&initial);
    struct proc_ledger before, after;
    proc_snapshot(&before);
    bool pass = proc_prepare(proc_supervisor(), &parent) == 0;
    if (!pass) goto finished;
    proc_publish(parent, 0); /* kernel controller's child owner, no runnable user thread */
    int32_t pair[2];
    pass = !channel_pair(parent, pair);
    if (!pass) goto cleanup;
    parent->fds[pair[0]].flags = parent->fds[pair[1]].flags = 0;
    pass = desktop_payload(parent, 0, pair[0], &server) > 0;
    if (!pass) goto cleanup;
    int32_t grants[2];
    pass = !grants_install(server, grants);
    if (!pass) goto cleanup;
    desktop_word(server, offsetof(struct desktop_result, display), (uint32_t)grants[0]);
    desktop_word(server, offsetof(struct desktop_result, input), (uint32_t)grants[1]);
    pass = desktop_payload(parent, 1, pair[1], &survivor) > 0;
    desktop_close(parent, pair[0]); desktop_close(parent, pair[1]);
    if (!pass) goto cleanup;
    uint32_t server_pid = server->pid, survivor_pid = survivor->pid;
    uint32_t server_cr3 = server->memory->as.pd_phys, survivor_cr3 = survivor->memory->as.pd_phys;
    rec_emit(name, "DATA", "case=identity server=standin server_pid=%u survivor_pid=%u server_cr3=%08x survivor_cr3=%08x",
             server_pid, survivor_pid, server_cr3, survivor_cr3);
    struct desktop_result sr = { 0 }, cr = { 0 };
    uint64_t deadline = g_ticks + 2000;
    while (g_ticks < deadline && desktop_result_read(survivor, &cr) && cr.turns < 2) task_sleep_ms(1);
    pass = desktop_result_read(server, &sr) && cr.turns >= 2 && !cr.errors && !sr.errors && desktop_pause(survivor);
    desktop_activity_record(server, grants[0], "before");
    unsigned cycles = 0;
    for (; pass && cycles < 100; cycles++) {
        struct desktop_ledger baseline, restored;
        desktop_snapshot(&baseline);
        struct process *victim = 0;
        int32_t ends[2];
        if (channel_pair(parent, ends)) { pass = false; break; }
        parent->fds[ends[1]].flags = 0;
        int server_fd = desktop_fd_slot(server, 0);
        if (server_fd < 0) { pass = false; break; }
        /* Trusted controller moves one endpoint; client receives only the
         * other through production explicit spawn inheritance. */
        server->fds[server_fd] = parent->fds[ends[0]];
        parent->fds[ends[0]] = (struct proc_fd){ 0 };
        desktop_word(server, offsetof(struct desktop_result, ack), 0);
        desktop_word(server, offsetof(struct desktop_result, victim_endpoint), (uint32_t)server_fd);
        unsigned mode = 2 + cycles % 4;
        int made = desktop_payload(parent, mode, ends[1], &victim);
        desktop_close(parent, ends[1]);
        if (made < 0) { pass = false; desktop_close(server, server_fd); break; }
        uint32_t victim_pid = victim->pid, victim_cr3 = victim->memory->as.pd_phys;
        pass = victim_cr3 != server_cr3 && victim_cr3 != survivor_cr3 && victim->pgid != server->pgid && victim->pgid != survivor->pgid && server->pgid != survivor->pgid && server_cr3 != survivor_cr3;
        bool armed = false;
        struct desktop_result vr = { 0 };
        desktop_word(survivor, offsetof(struct desktop_result, ack), 0);
        deadline = g_ticks + 2000;
        while (g_ticks < deadline && victim->state != PROC_ZOMBIE) {
            if (!armed && desktop_result_read(server, &sr) && sr.ack)
                desktop_word(victim, offsetof(struct desktop_result, ack), 1);
            if (!armed && desktop_result_read(victim, &vr) && vr.stage == 3) {
                pass = pass && !vr.errors && !vr.unauthorized;
                armed = true;
                desktop_word(victim, offsetof(struct desktop_result, ack), 2);
            }
            task_sleep_ms(1);
        }
        int status = victim->state == PROC_ZOMBIE ? victim->status : -1;
        uint32_t expected = mode == 3 ? SIGPIPE : SIGSEGV;
        pass = pass && armed && status == (int)expected;
        /* Closing the receiver drops the pending message and its surface ref. */
        desktop_word(server, offsetof(struct desktop_result, victim_endpoint), UINT32_MAX);
        desktop_close(server, server_fd);
        desktop_remove(parent, victim);
        desktop_result_read(server, &sr); desktop_result_read(survivor, &cr);
        uint32_t start_server = sr.turns, start_client = cr.turns;
        uint64_t start_tick = g_ticks;
        deadline = g_ticks + 2500;
        do {
            task_sleep_ms(1);
            pass = pass && desktop_result_read(server, &sr) && desktop_result_read(survivor, &cr);
        } while (pass && g_ticks < deadline && (sr.turns - start_server < 100 || cr.turns - start_client < 100 || g_ticks - start_tick < 100));
        pass = pass && desktop_pause(survivor);
        desktop_snapshot(&restored);
        pass = pass && server->pid == server_pid && survivor->pid == survivor_pid &&
            server->memory->as.pd_phys == server_cr3 && survivor->memory->as.pd_phys == survivor_cr3 &&
            sr.turns - start_server >= 100 && cr.turns - start_client >= 100 && g_ticks - start_tick >= 100 &&
            !sr.errors && !cr.errors && !cr.unauthorized && desktop_ledgers_equal(&baseline, &restored);
        rec_emit(name, "DATA", "case=victim server=standin cycle=%u pid=%u cr3=%08x mode=%u expected=%u status=%d",
                 cycles + 1, victim_pid, victim_cr3, mode, expected, status);
        rec_emit(name, "DATA", "case=progress server=standin cycle=%u server_replies=%u replies=%u ticks=%llu unauthorized_access=%u desktop_restarts=0",
                 cycles + 1, sr.turns - start_server, cr.turns - start_client, g_ticks - start_tick, cr.unauthorized);
        rec_emit(name,"DATA","case=restored server=standin cycle=%u equal=%u",cycles+1,desktop_ledgers_equal(&baseline,&restored));
        /* Survivor is paused after consuming its reply: both snapshots have
         * no ordinary request in flight, so messages are compared exactly. */
    }
    rec_emit(name, "DATA", "case=cycles server=standin cycles=%u desktop_restarts=0", cycles);
    if (server->state == PROC_LIVE) desktop_activity_record(server, grants[0], "after");
cleanup:
    if (parent) {
        desktop_remove(parent, survivor);
        desktop_remove(parent, server);
        proc_stop(parent, 0, 0);
        proc_collect(); /* PID 1 reaps the kernel controller owner */
    }
finished:
    desktop_snapshot(&final); proc_snapshot(&after);
    pass = pass && desktop_ledgers_equal(&initial, &final) &&
        before.processes == after.processes && before.threads == after.threads &&
        before.handles == after.handles && before.extents == after.extents && before.backing == after.backing;
    rec_emit(name, "DATA", "case=ledger server=standin objects_equal=%u processes_equal=%u descriptions=%u surfaces=%u pages=%u channels=%u messages=%u grants=%u",
             desktop_ledgers_equal(&initial,&final),native_proc_equal(&before,&after),final.descriptions, final.surfaces, final.pages, final.channels, final.messages, final.grants);
    rec_emit(name, "END", pass ? "server=standin status=PASS" : "server=standin status=FAIL reason=desktop_contract");
    return pass ? 0 : 1;
#endif
}

/* Call 3 remains bounded ASCII and is framed by the existing supervisor.
 * Observe the trusted payload's three summaries as well as its exit status. */
static struct { uint32_t pid, stages, checks, failures; bool invalid; } libc_reports;
/* A bounded token field: [a-z_] for a verdict, the record value charset
 * [A-Za-z0-9_:.,/+-] for a URL (scripts/test/evidence.py, token grammar). */
static bool report_token(const char *line, const char *field, char *out, size_t cap, bool url)
{
    size_t length = strlen(field);
    for (const char *p = line; *p; p++) {
        if ((p == line || p[-1] == ' ') && !strncmp(p, field, length) && p[length] == '=') {
            p += length + 1;
            size_t n = 0;
            for (; p[n] && p[n] != ' '; n++) {
                char c = p[n];
                bool ok = (c >= 'a' && c <= 'z') || c == '_' ||
                    (url && ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':' || c == '.' || c == ',' || c == '/' || c == '+' || c == '-'));
                if (!ok) return false;
            }
            if (!n || n >= cap) return false;
            memcpy(out, p, n); out[n] = 0;
            return true;
        }
    }
    return false;
}
static bool report_unsigned(const char *line, const char *field, uint32_t *value)
{
    size_t length = strlen(field);
    for (const char *p = line; *p; p++) {
        if ((p == line || p[-1] == ' ') && !strncmp(p, field, length) && p[length] == '=') {
            p += length + 1;
            if (*p < '0' || *p > '9') return false;
            uint32_t n = 0;
            do {
                unsigned digit = (unsigned)(*p++ - '0');
                if (n > (UINT32_MAX - digit) / 10) return false;
                n = n * 10 + digit;
            } while (*p >= '0' && *p <= '9');
            if (*p && *p != ' ') return false;
            *value = n; return true;
        }
    }
    return false;
}
bool probe_f2_libc_report(struct task *task, const char *line, uint32_t length)
{
    struct proc_thread *t = proc_thread_for(task);
    if (t && native_report(t->process,line,length)) return true;
    if (!libc_reports.pid || !t || t->process->pid != libc_reports.pid) return false;
    if (!length || length > CIUKI_PROBE_REPORT_MAX) { libc_reports.invalid = true; return false; }
    const char *cases[] = { "case=libc-smoke ", "case=atexit ", "case=destructor " };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
        if (strncmp(line, cases[i], strlen(cases[i]))) continue;
        uint32_t failures, checks, order;
        if (libc_reports.stages != i || !report_unsigned(line, "failures", &failures) ||
            !report_unsigned(line, "checks", &checks) || !report_unsigned(line, "order", &order) ||
            !checks || checks < libc_reports.checks || order != i + 2) {
            libc_reports.invalid = true; return false;
        }
        libc_reports.stages++; libc_reports.checks = checks; libc_reports.failures |= failures;
        return false;
    }
    uint32_t observed;
    if (report_unsigned(line, "observed", &observed) && !observed)
        libc_reports.failures |= 1; /* a failed CHECK reports expected=1 observed=0 */
    return false;
}

int probe_f2_libc_smoke(void)
{
    const char *name = "libc-smoke";
    rec_emit(name, "BEGIN", 0);
    /* Test selectors start read-only. Temporary-file assertions require the
     * existing F1 write qualification, as does the fd-table controller. */
    int setup = storage_enable_write(storage_get(), 2);
    rec_emit(name, "DATA", "case=write-gate expected=0 observed=%d", setup);
    if (setup) { rec_emit(name, "END", "status=FAIL reason=write_gate"); return 1; }
    const char *argv[] = { "libc_smoke", 0 };
    struct process *app = 0;
    int result = supervisor_spawn("/System/tests/libc_smoke", argv, 0, false, &app);
    if (result < 0) {
        rec_emit(name, "ERROR", "status=not_run reason=%s error=%d",
                 result == -ENOENT ? "missing_payload" : "application_setup", result);
        rec_emit(name, "END", "status=FAIL reason=not_run");
        return 1;
    }
    uint32_t pid = app->pid;
    /* Retain exit status using a private child owner until the controller
     * consumes it; orphans still go through PID 1 on controller teardown. */
    struct process *owner = 0;
    int err = proc_prepare(proc_supervisor(), &owner);
    if (err) { proc_stop(app, 1, 0); proc_collect(); rec_emit(name, "END", "status=FAIL reason=controller_memory"); return 1; }
    proc_publish(owner, 0);
    app->ppid = owner->pid;
    memset(&libc_reports, 0, sizeof(libc_reports)); libc_reports.pid = pid;
    supervisor_observe(name, pid);
    rec_emit(name, "DATA", "case=launch pid=%u pgid=%u abi_version=%u", pid, app->pgid, CIUKI_ABI_VERSION);
    uint64_t deadline = g_ticks + 180000;
    while (app->state != PROC_ZOMBIE && g_ticks < deadline) task_sleep_ms(1);
    bool pass = app->state == PROC_ZOMBIE && app->status == 0 && libc_reports.stages == 3 &&
        !libc_reports.failures && !libc_reports.invalid;
    rec_emit(name, "DATA", "group=libc-smoke checks=%u failures=%u callback_order=%u report_stages=%u invalid_reports=%u",
             libc_reports.checks, libc_reports.failures, libc_reports.stages ? libc_reports.stages + 1 : 0,
             libc_reports.stages, libc_reports.invalid);
    libc_reports.pid = 0;
    rec_emit(name, "DATA", "case=wait pid=%u status=%d timeout=%u", pid, app->state == PROC_ZOMBIE ? app->status : -1, g_ticks >= deadline);
    supervisor_observe_end();
    if (app->state != PROC_ZOMBIE) {
        proc_stop(app, 1, 0);
        uint64_t cleanup_deadline = g_ticks + 1000;
        while (app->state != PROC_ZOMBIE && g_ticks < cleanup_deadline) { task_sleep_ms(1); proc_collect(); }
    }
    if (app->state == PROC_ZOMBIE) proc_reap(owner, app);
    proc_stop(owner, 0, 0); proc_collect();
    rec_emit(name, "END", pass ? "status=PASS" : "status=FAIL reason=application_status");
    return pass ? 0 : 1;
}
CIUKI_F2_PROBE("crash-isolation", probe_f2_crash_isolation);
CIUKI_F2_PROBE("libc-smoke", probe_f2_libc_smoke);
