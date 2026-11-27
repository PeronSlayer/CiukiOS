/* fx-hungdump: the hung-task detector and the task-state dump.
 *
 * A freeze in which the kernel stays alive (tasks blocked on each other,
 * the CPU idle) leaves no record from the lockup detectors (core/hangdiag.c,
 * core/sched_watchdog.c): nothing spins. Linux names such tasks with
 * khungtaskd (kernel/hung_task.c, v6.12): every check interval it walks the
 * tasks and reports, once per task until warnings run out, one that has
 * been in an uninterruptible wait (TASK_UNINTERRUPTIBLE, not KILLABLE or
 * IDLE) without a context switch for hung_task_timeout_secs (default 120,
 * lib/Kconfig.debug DEFAULT_HUNG_TASK_TIMEOUT), with sched_show_task(); since
 * v6.16 also the owner of the mutex or semaphore it waits for
 * (debug_show_blocker, "INFO: task %s:%d is blocked on a mutex likely owned
 * by task %s:%d."). On request, Alt+SysRq+T dumps every task
 * (drivers/tty/sysrq.c sysrq_handle_showstate, "show-task-states(t)") and
 * Alt+SysRq+W the blocked ones (show_state_filter(TASK_UNINTERRUPTIBLE),
 * "show-blocked-tasks(w)").
 *
 * CiukiOS has one blocked state. The Linux D/S split is drawn from the wait
 * itself (ht_dependent): a task is in a DEPENDENT wait (reported, 'D') when
 * another known party must act for it to continue (a kwait owner: a mutex
 * holder or a channel's request handler; a reservation or I/O dependency,
 * sync.h ksync_depend; a channel receive while this side has a request
 * outstanding; a channel send waiting for queue space); every other wait
 * (sleep, futex word, poll or receive without a request, Win32 declared
 * waits, idle workers) is an IDLE wait ('S'), shown by the dumps and never
 * reported, as Linux leaves TASK_INTERRUPTIBLE sleepers alone.
 *
 * Thresholds: HT_CRITICAL_MS for the desktop, w32srv, logon and storage
 * tasks (ht_critical), HT_DEFAULT_MS (Linux's 120 s) for the others. The
 * desktop has a second check: no frame presented and no input read for
 * HT_DESKTOP_MS while input or a client message has been waiting that long
 * (ht_desktop_check), which also catches a desktop thread deadlocked on a
 * futex (an idle wait to the kernel).
 *
 * Cost: nothing in the PIT tick. The wait primitives store four words when
 * a task blocks; the scan is a kernel task ("hungtask") every HT_SCAN_MS.
 * Records, sources and decisions: docs/validation/fx-hungdump.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_HUNGTASK_H
#define CIUKI_HUNGTASK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HT_SCAN_MS 2000u
#define HT_CRITICAL_MS 10000u
#define HT_DEFAULT_MS 120000u           /* Linux DEFAULT_HUNG_TASK_TIMEOUT */
#define HT_DESKTOP_MS 10000u
#define HT_REPORT_WINDOW_MS 60000u
#define HT_REPORTS_PER_WINDOW 8u         /* blocked + desktop-stall records */
#define HT_AUTO_DUMP_GAP_MS 60000u       /* a report's dump at most once a minute */
#define HT_AUTO_DUMPS_MAX 4u             /* and four times per boot */
#define HT_LOG_DUMP_GAP_MS 5000u         /* SysRq/remote dumps logged at most every 5 s */
#define HT_CHAIN_MAX 4u
#define HT_STACK_MAX 4u
#define HT_REQUEST_WORDS 8u
#define HT_DUMP_BYTES 32768u             /* one dump's text (kernel buffer) */
#define HT_LINE_MAX 240u                 /* klog's record limit (core/output.c) */

/* The primitive a blocked task waits in (task.wait_kind). */
enum ht_wait {
    HT_WAIT_NONE,       /* not blocked, or blocked before this field existed */
    HT_WAIT_OTHER,      /* schedule() from an unannotated site */
    HT_WAIT_KWAIT,      /* sync.c kwait_wait_until / _ticket_until */
    HT_WAIT_MUTEX,      /* sync.c kmutex_lock / _until */
    HT_WAIT_SLEEP,      /* task_sleep_ms, clock_nanosleep */
    HT_WAIT_WORD,       /* proc/waitword.c (futex word) */
    HT_WAIT_COUNT
};
/* A subsystem's description of the same wait (task.wait_note). */
enum ht_note {
    HT_NOTE_NONE,
    HT_NOTE_CHANNEL_RECV,   /* proc/channel.c receive; wait_peer = peer pid */
    HT_NOTE_CHANNEL_SEND,   /* proc/channel.c send, peer queue full */
    HT_NOTE_COUNT
};
/* sync.h KSYNC_DEPEND_* plus a kwait owner (0). */
#define HT_HOLDER_OWNER 0u

/* One task as the scan and the dump see it: a copy taken by the kernel glue
 * from struct task without yielding (core/hungtask.c ht_view_task), so the
 * model never touches kernel objects. Times are g_ticks (ms). */
struct ht_view {
    uint32_t id, pid, tid;
    char name[16];
    uint8_t state;                  /* enum task_state: 0 ready, 1 running, 2 blocked, 3 zombie, 4 dead */
    uint8_t cls, base, effective;   /* task_prio and levels */
    bool user, current;
    uint8_t wait_kind, wait_note;
    bool wait_request;              /* NOTE_CHANNEL_RECV: this side awaits a reply */
    uint32_t wait_site, wait_object, wait_peer;
    uint64_t deadline;              /* task.wake_tick, 0: none */
    uint64_t blocked_since;         /* when it blocked (task.blocked_since), valid when blocked */
    uint64_t seen;                  /* ht_track_floor (Linux last_switch_time) */
    uint32_t holder_id;             /* waiting_on->owner or depends_on, 0 none */
    char holder_name[16];
    uint8_t holder_reason;          /* HT_HOLDER_OWNER or KSYNC_DEPEND_* */
    /* The persistent dependency edge (task.depends_on, depend_object): a
     * polling waiter keeps it across its short sleeps (sync.h ksync_depend). */
    uint32_t depend_holder, depend_object;
    uint64_t depend_since;          /* when the scan first saw this edge (ht_check) */
    uint32_t user_ms, kernel_ms, dispatches;
    uint32_t sys_nr, sys_op;
    uint64_t sys_tick;
    bool sys_inside;
    uint32_t w32_wait;              /* task.w32_wait_kind (proc/win32/syscall.c names) */
    bool w32_deliberate;
    uint32_t stack[HT_STACK_MAX];
    uint8_t stack_n;
    bool request_valid;             /* the last request message this task sent */
    uint32_t request_peer, request_length;
    uint64_t request_tick;
    uint32_t request_words[HT_REQUEST_WORDS];
};

/* ---- pure decisions (core/hungtask_model.c, host-tested) ---- */
/* The desktop, w32srv, logon and storage tasks get HT_CRITICAL_MS. */
bool ht_critical(const char *name);
uint32_t ht_threshold_ms(const char *name);
/* A dependent ('D') wait, as described at the top of this file. */
bool ht_dependent(const struct ht_view *);
/* Linux task_state_to_char, CiukiOS states: R ready or running, D, S, Z, X. */
char ht_state_char(const struct ht_view *);
const char *ht_wait_name(unsigned kind);
const char *ht_note_name(unsigned note);
const char *ht_holder_name(unsigned reason);
/* How long the task has been blocked without running: Linux's
 * last_switch_time rule (the later of its block and the scan that last saw
 * it dispatched). 0 when not blocked. */
uint64_t ht_blocked_ms(const struct ht_view *, uint64_t now);

/* The per-task episode. Linux check_hung_task: a task in a dependent wait
 * whose dispatch count has not moved; here also a task that keeps the same
 * dependency edge (holder and object) across scans although it runs: the
 * VFS reservation and registry transports wait by polling (1 ms sleeps with
 * a persistent ksync_depend edge), which no context-switch rule can see.
 * Reported once per episode; the episode's end is recorded (UNBLOCKED). */
struct ht_track {
    uint32_t dispatches;      /* at the last scan */
    uint64_t first;           /* the first scan that saw the task */
    uint64_t seen;            /* scan time the dispatch count last changed, 0 never */
    uint32_t dep_holder, dep_object;
    uint64_t dep_since;       /* start of the current dependency edge, 0 none */
    uint64_t reported_since;  /* start of the reported episode, 0 none */
    bool reported;
};
/* The earliest time the task can have been blocked from, by the track: the
 * last observed dispatch, or (a block of unknown start) the first scan. */
uint64_t ht_track_floor(const struct ht_track *, uint64_t blocked_since);
enum ht_event { HT_NONE, HT_HUNG, HT_UNBLOCKED };
/* One scan of one task: updates the track from the view's dispatch count
 * and dependency edge, then HUNG once when the episode reaches `threshold`,
 * UNBLOCKED when a reported episode ended (the task ran out of a dependent
 * block, or its edge changed or dropped; *blocked_ms: the episode's length). */
enum ht_event ht_check(struct ht_track *, struct ht_view *, uint64_t now, uint32_t threshold,
                       uint64_t *blocked_ms);

/* Desktop liveness (from the kernel side). progress = the later of the last
 * frame the session presented and the last input read by its reader thread;
 * pending = the age of the oldest unread input event and of the oldest
 * unread message on the desktop's channel endpoints (0: none). STALL once
 * when progress is at least `threshold` old and something has been pending
 * that long; RECOVERED at the first progress after a reported stall. */
struct ht_desktop {
    bool stalled;
    uint64_t since;           /* progress time at the stall */
    uint32_t episodes;
};
struct ht_desktop_sample {
    uint64_t now, last_frame, last_input;
    uint64_t input_age, backlog_age;
    uint32_t input_pending, backlog;
};
enum ht_desk_event { HT_DESK_NONE, HT_DESK_STALL, HT_DESK_RECOVERED };
enum ht_desk_event ht_desktop_check(struct ht_desktop *, const struct ht_desktop_sample *, uint32_t threshold);

/* Report budget: HT_REPORTS_PER_WINDOW per HT_REPORT_WINDOW_MS (Linux:
 * hung_task_warnings = 10 per boot; here per window, the rest counted). */
struct ht_budget { uint64_t window; uint32_t used, suppressed; };
bool ht_budget_take(struct ht_budget *, uint64_t now);
/* Dump admission: automatic dumps HT_AUTO_DUMP_GAP_MS apart and at most
 * HT_AUTO_DUMPS_MAX per boot; logged manual dumps HT_LOG_DUMP_GAP_MS apart. */
struct ht_dump_gate { uint64_t last_auto, last_log; uint32_t autos, refused; bool any_auto, any_log; };
bool ht_dump_auto_ok(struct ht_dump_gate *, uint64_t now);
bool ht_dump_log_ok(struct ht_dump_gate *, uint64_t now);

/* Alt+SysRq on the keyboard (drivers/tty/sysrq.c sysrq_filter): Alt held,
 * SysRq pressed (set-1 0x54, the code a PS/2 keyboard sends for Alt+Print
 * Screen: set 2 0x84, Linux atkbd KEY_SYSRQ; or Print Screen 0x137 with Alt
 * held, the USB keyboard's KEY_SYSRQ) makes the next command key a request
 * until Alt is released. T (0x14) dumps every task, W (0x11) the blocked
 * ones. The SysRq key itself still reaches the desktop (Alt+Print Screen
 * keeps its meaning); only the command key's press and release are
 * swallowed. Codes are set-1 positions with 0x100 for E0 keys. */
#define HT_KEY_ALT 0x38u
#define HT_KEY_ALTGR 0x138u
#define HT_KEY_SYSRQ 0x54u
#define HT_KEY_PRINT 0x137u
#define HT_KEY_T 0x14u
#define HT_KEY_W 0x11u
struct ht_sysrq { bool alt_left, alt_right, active; uint16_t swallow; };
enum ht_sysrq_action { HT_SYSRQ_PASS, HT_SYSRQ_SWALLOW, HT_SYSRQ_DUMP_ALL, HT_SYSRQ_DUMP_BLOCKED };
/* value: 0 release, 1 press, 2 autorepeat (input.h KEY semantics). */
enum ht_sysrq_action ht_sysrq_key(struct ht_sysrq *, uint16_t code, int32_t value);

/* ---- record formats (one klog record each, at most HT_LINE_MAX bytes) ---- */
/*   [hungtask] task NAME#ID pid= tid= state= prio=CLASS/BASE/EFF cpu_ms=USER/KERNEL runs= sys=NR:OP sys_age_ms= in_sys= */
size_t ht_format_task(char *out, size_t cap, const struct ht_view *, uint64_t now);
/*   [hungtask] wait NAME#ID for_ms= kind=KIND[/NOTE] site= object= peer= holder=NAME#ID/REASON deadline_ms= w32= stack=A,B,C,D */
size_t ht_format_wait(char *out, size_t cap, const struct ht_view *, uint64_t now);
/*   [hungtask] request NAME#ID peer= age_ms= len= w32r=KIND:op=OP:id=ID  (or head=XXXXXXXX) */
size_t ht_format_request(char *out, size_t cap, const struct ht_view *, uint64_t now);
/* The decoded start of a request message: a W32R packet (sdk/win32/include/
 * w32/server.h struct w32r_packet; BEGIN carries struct w32r_request, whose
 * op is word 7) as "w32r=begin:op=N:id=N", other W32R packets by kind, any
 * other protocol only by its first four bytes ("head=XXXXXXXX": a desktop
 * packet's version and opcode); never the payload text. */
size_t ht_request_text(char *out, size_t cap, const uint32_t words[HT_REQUEST_WORDS], uint32_t length);
#define HT_W32R_BEGIN 1u
#define HT_W32R_WRITE 2u
#define HT_W32R_READ 3u
#define HT_W32R_CALLER 4u
#define HT_W32R_PACKET 1u
#define HT_W32R_PACKET_INLINE 2u
#define HT_W32R_REQUEST 1u

/* ---- kernel glue (core/hungtask.c), weak at every call site ---- */
struct task;
struct process;
void hungtask_start(void);                    /* init, task context: starts the "hungtask" task */
void hungtask_desktop_frame(void);            /* a frame was presented (proc/grants.c) */
void hungtask_desktop_input(void);            /* the desktop's reader read the input queue */
/* i8042.c key_emit for the merged queue (IRQs off): true swallows the event. */
bool hungtask_sysrq_key(uint16_t code, int32_t value);
/* call 99 op CIUKI_RECOVERY_TASK_DUMP (proc/syscalls_recovery.c): the dump
 * text into the caller's buffer, logged too when asked and admitted. */
struct ciuki_task_dump;
int hungtask_dump_call(struct ciuki_task_dump *r, uint32_t user_buffer);
/* proc/channel.c: messages unread on p's channel endpoints and the age of
 * the oldest (ms); weak (harnesses without channels). */
unsigned channel_process_backlog(const struct process *p, uint64_t now, uint64_t *oldest_ms);
/* drivers/i8042.c: unread events of the merged input queue and the age of
 * the oldest (ms); weak (harnesses without the keyboard driver). */
unsigned input_pending_age(uint64_t now, uint64_t *age_ms);
#endif
