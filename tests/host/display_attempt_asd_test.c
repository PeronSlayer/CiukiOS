/* fx-glacc: the DM8 gate with the Windows 98 Automatic Skip Driver rule, on
 * the production registry (src/kernel/drivers/video/attempt.c) and the DM8
 * fixture's committed/cache VFS (display_attempt_test.c: a cut discards the
 * cache, as a reboot does). The boot history comes from fakes of the
 * production providers: the boot-status record (core/bootstat.c
 * bootstat_update_get: boot number, blamed classes), the previous boot's end
 * (core/hangdiag.c hangdiag_previous over the production classifier
 * core/hangdiag_model.c, and the ABI report hangdiag_report built the same
 * way core/hangdiag.c builds it) and its black-box replay (core/blackbox.c
 * blackbox_replay, with fx-hlpanic's panic records).
 *
 * The trial sequence (T23, private logs): upd12r boot 73, Half-Life's
 * 640x480 mode change, the display marker worker wrote the Savage 2D marker
 * ("[accel] savage phase=marker_write"), the activation logged "ready", then
 * Half-Life's wglCreateContext panicked in its own thread ("sync: blocking
 * operation outside thread context") before the CLEAR. Boots 74 to 76
 * logged "[accel] attempt retained ... accel-s3savage-5333-8c2e.cfg", the
 * render3d QUERY found no Savage service (Quake III "[gl] ...
 * reason=target_unqualified", Mesa open -13).
 *
 * fx-glacc round 2 (build/codex/review-glacc-1.md findings 2 and 3): the
 * record's phase (held/counted/armed/activated) against every storage cut,
 * and the hangdiag breadcrumb as the only known end of the previous boot.
 * Groups run by name (argv) or all; the assertions that carry a finding read
 * the record's fields, so the group also runs against an older attempt.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main display_attempt_base_main
#define klog display_attempt_base_klog
#include "display_attempt_test.c"
#undef klog
#undef main
#include <stdlib.h>
#include <ciuki/abi.h>
#include <ciuki/bootstat.h>
#include <ciuki/hangdiag.h>
#include <ciuki/keyed_attempt.h>
#include "../../src/kernel/drivers/video/attempt_session.h"

void display_attempt_host_boot(void);
bool native_layout_active(void) { return false; }

#define RECORD "C:/System/Settings/accel-s3savage-5333-8c2e-asd.cfg"
#define THREE "C:/System/Settings/accel-3d-s3savage-5333-8c2e.cfg"
/* The production Savage declaration (s3savage/register.c). */
static const struct display_driver savage_prod={.id="s3savage",
    .attempt_files={"accel.cfg","accel-3d-s3savage-5333-%04x.cfg"},.attempt_3d_mask=1u<<1};

static struct bootstat_record boot_record;
static char replay_text[4096];
static size_t replay_length;
static bool history_linked=true;
void bootstat_update_get(struct bootstat_record *out) { *out=history_linked ? boot_record : (struct bootstat_record){0}; }
const char *blackbox_replay(size_t *n) { *n=replay_length; return replay_text; }
/* The previous boot as core/hangdiag.c classifies it at hangdiag_start
 * (previous_boot: hd_prev_parse of the replay, hd_prev_classify with the
 * TCO status and breadcrumb). */
static struct hd_prev prev_boot;
static bool prev_valid;
bool hangdiag_previous(struct hd_prev *out) { if (!prev_valid) return false; *out=prev_boot; return true; }
void hangdiag_report(struct ciuki_hang_report *r)
{
    memset(r,0,sizeof(*r)); r->version=CIUKI_HANG_VERSION; r->size=sizeof(*r);
    if (!prev_valid) return;
    r->flags|=CIUKI_HANG_VALID;   /* production: VALID whenever hangdiag classified the previous boot */
    r->end=prev_boot.end; r->phase=prev_boot.phase; r->event=prev_boot.event;
}

static char lines[48][256];
static unsigned line_count;
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap,fmt);
    char line[256]; vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (strstr(line,"[accel] retry ")) retry_logs++;
    if (strstr(line,"attempt retained")) retained_logs++;
    assert(line_count<ARRAY_SIZE(lines));
    snprintf(lines[line_count++],sizeof(lines[0]),"%s",line);
}
static const char *logged(const char *text)
{
    for (unsigned i=0; i<line_count; i++) if (strstr(lines[i],text)) return lines[i];
    return 0;
}

/* The black-box tail of upd12r boot 73 as the upd12s kernel records it
 * (core/output.c panic_records: context, stack, then the PANIC record). */
#define HL_PANIC \
    "[blackbox] [accel] savage phase=marker_write us=394708 error=0\n" \
    "[blackbox] [accel] savage attempt persisted\n" \
    "[blackbox] [accel] savage ready us=1018193 reset_us=0 poll_us=18612323 trace_us=299641 status=07e00000 status_valid=1\n" \
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000267 probe=panic event=DATA group=context task=hl.exe#153 if=0 state=1 " \
        "crit=w32_render3d_call crit_site=c02da895 crit_owner=- holds=0 sys=257:00000000 inside=1\n" \
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000268 probe=panic event=DATA group=stack ebp=c8e1fd40 " \
        "calls=c02ed238,c02ed745,c0329296,c0423ffd,c03e91a0,c02da895,c02dae10,c02b1c22\n" \
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000269 probe=panic event=PANIC vector=none " \
        "reason=sync:_blocking_operation_outside_thread_context\n"
static const char hl_panic[]=HL_PANIC;
static void set_replay(const char *text)
{
    snprintf(replay_text,sizeof(replay_text),"%s",text ? text : "");
    replay_length=strlen(replay_text);
}
/* How the previous boot's end is known (core/hangdiag_model.c): */
#define NO_CRUMB (-1)     /* no TCO_WDSTATUS breadcrumb (no ICH TCO, RSMRST#): the event is unknown */
#define NO_HANGDIAG (-2)  /* hangdiag_start did not classify it */
/* A reboot: the cache is lost (display_attempt_test.c reboot), the kernel's
 * per-boot statics are zero, and the boot history describes how the
 * previous boot ended. crumb >= 0: the breadcrumb's event (enum hd_event)
 * during the desktop phase. */
static void next_boot(bool display_blamed, int crumb, const char *replay)
{
    reboot(); display_attempt_host_boot();
    boot_record.boots++;
    boot_record.blamed=display_blamed ? 1u<<BOOTSTAT_DISPLAY : 0;
    set_replay(replay);
    prev_valid=crumb!=NO_HANGDIAG;
    if (prev_valid) {
        struct hd_prev_log log;
        hd_prev_parse(replay_text,replay_length,&log);
        hd_prev_classify(0,crumb>=0 ? hd_wd_encode(HD_PHASE_DESKTOP,(enum hd_event)crumb) : 0,crumb>=0,&log,&prev_boot);
    }
    line_count=0; retained_logs=retry_logs=0;
}
static void fresh(uint32_t boots)
{
    reset(); display_attempt_host_boot();
    boot_record=(struct bootstat_record){.boots=boots};
    prev_valid=false; set_replay(0); line_count=0; history_linked=true;
}
/* The record's fields (phase: -1 without one, the round-1 format). */
enum { HELD, COUNTED, ARMED, ACTIVATED };
static long field(const char *key)
{
    int i=file(RECORD);
    if (i<0 || !files[i].size) return -1;
    const char *at=strstr(files[i].disk,key);
    return at ? strtol(at+strlen(key),0,10) : -1;
}
static long failures_of(void) { return field("failures="); }
static long exempt_of(void) { return field("exempt="); }
static long phase_of(void) { return field("phase="); }
static bool record_at(unsigned failures, unsigned exempt, unsigned phase, uint32_t boot)
{
    int i=file(RECORD);
    if (i<0 || !files[i].size) return false;
    char expected[64];
    snprintf(expected,sizeof(expected),"failures=%02u\nexempt=%u\nboot=%010u\nphase=%u\n",failures,exempt,(unsigned)boot,phase);
    return files[i].size==strlen(expected) && !memcmp(files[i].disk,expected,files[i].size);
}
static bool record_is(unsigned failures, unsigned exempt, unsigned phase)
{ return record_at(failures,exempt,phase,boot_record.boots); }
static void savage_begin(void)
{
    bool previous=true;
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,LEGACY_LEAF,false,&previous,NULL) && !previous);
    assert(size_of(KEY)==14);
}
static void savage_clear(void)
{ assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,true,NULL,NULL) && !size_of(KEY)); }
static int prepare_prod(bool *retained) { return display_attempt_prepare(&storage,&savage_prod,&savage_pci,false,retained); }

/* 1. The trial sequence: boot 73 begins the 2D attempt and dies in another
 * task; the first-failure rule (no boot history) retains it, as upd12s did;
 * the ASD step clears it as an unrelated panic's, the Savage attempt runs. */
static void trial_sequence(void)
{
    bool retained=true;
    fresh(73);
    assert(!prepare_prod(&retained) && !retained && !commits);
    savage_begin();                                   /* marker_write; "ready"; no CLEAR: the panic */
    /* upd12s: a kernel without the boot history keeps it (boots 74-76). */
    history_linked=false; next_boot(true,HD_EVENT_FATAL,hl_panic); history_linked=false;
    unsigned writes_before=writes;
    assert(!prepare_prod(&retained) && retained && retained_logs==1 && writes==writes_before);
    assert(logged("[accel] attempt retained driver=s3savage pci=5333:8c2e file=C:/System/Settings/accel-s3savage-5333-8c2e.cfg"));
    /* fx-glacc: boot 74 with the boot history (the T23's ICH3-M breadcrumb: fatal). */
    history_linked=true; boot_record.boots--; next_boot(true,HD_EVENT_FATAL,hl_panic);
    assert(boot_record.boots==74);
    assert(!prepare_prod(&retained) && !retained && !retained_logs);
    assert(!size_of(KEY) && record_is(0,1,ARMED));
    const char *line=logged("[accel] attempt cleared driver=s3savage pci=5333:8c2e reason=unrelated_panic task=hl.exe#153 failures=0 cleared=1");
    assert(line);
    savage_begin(); savage_clear();                   /* the 2D activation runs and ends */
    assert(record_is(0,1,ACTIVATED) && logged("[accel] attempt activated record=" RECORD " failures=0 exempt=1 error=0"));
    assert(!prepare_prod(&retained) && !retained);    /* a later mode change: no second evaluation */
    savage_begin(); savage_clear();
    assert(record_is(0,1,ACTIVATED) && !logged("history cleared"));
    next_boot(false,HD_EVENT_NONE,0);                 /* boot 75: the history ends */
    assert(!prepare_prod(&retained) && !retained && !size_of(RECORD));
    assert(logged("[accel] attempt history cleared driver=s3savage pci=5333:8c2e failures=0 boot=75"));
    puts("trial sequence (upd12r boot 73 -> upd12s): first-failure rule retains the Savage marker (attempt retained, no write), "
         "ASD clears it as Half-Life's panic (task=hl.exe#153), the activation runs (record activated), a clean boot ends the record PASS");
}
/* 2. The trial machine after this fix is installed: the boot-73 marker is
 * still there and the previous boot ended in order (no blame). */
static void installed_on_trial_machine(void)
{
    bool retained=true;
    fresh(76); put(KEY,"accel=attempt\n");
    next_boot(false,HD_EVENT_NONE,"[blackbox] [hangdiag] phase=restart detail=- event=none ms=16259671\n");
    assert(!prepare_prod(&retained) && !retained && !size_of(KEY) && !size_of(RECORD));
    assert(logged("decision=retry reason=reset_without_display_fault"));
    savage_begin(); savage_clear();
    assert(!size_of(RECORD));
    puts("installed on the trial machine: the retained marker after an orderly session re-arms without counting a display failure PASS");
}
/* 3. Two consecutive failed boots (a hang: no panic record) disable the
 * driver until a user retry; the disabled state writes nothing. */
static void two_failures(void)
{
    bool retained=false;
    fresh(10); assert(!prepare_prod(&retained) && !retained); savage_begin();
    next_boot(true,HD_EVENT_LOCKUP,"[blackbox] [hangdiag] lockup\n");
    assert(!prepare_prod(&retained) && !retained && record_is(1,0,ARMED) && !size_of(KEY));
    savage_begin();                                    /* hangs again */
    next_boot(true,HD_EVENT_LOCKUP,"[blackbox] [hangdiag] lockup\n");
    assert(!prepare_prod(&retained) && retained && size_of(KEY) && record_is(2,0,HELD));
    assert(logged("[accel] attempt disabled driver=s3savage pci=5333:8c2e failures=2 limit=2 blamed=1 task=-"));
    assert(logged("[accel] attempt retained driver=s3savage"));
    assert(!prepare_prod(&retained) && retained);      /* same boot: still off */
    unsigned writes_before=writes, truncates_before=truncates;
    next_boot(false,HD_EVENT_LOCKUP,0); /* fault evidence still present */
    assert(!prepare_prod(&retained) && retained && writes==writes_before && truncates==truncates_before);
    assert(logged("[accel] attempt disabled driver=s3savage pci=5333:8c2e failures=2 limit=2 since_boot=12"));
    /* Control Panel / ciuki-accel retry: marker and record cleared, request consumed. */
    next_boot(false,HD_EVENT_NONE,0); put(DISPLAY_RETRY_PATH,savage_request);
    assert(!prepare_prod(&retained) && !retained && retry_logs==1);
    assert(!size_of(KEY) && !size_of(RECORD) && !size_of(DISPLAY_RETRY_PATH));
    savage_begin(); savage_clear();
    assert(!size_of(RECORD) && !logged("attempt activated"));   /* nothing to promote after a retry */
    puts("two consecutive failed boots: failures=1 re-armed, failures=2 held (retained, no further writes), user retry clears marker and record PASS");
}
/* 4-6. Attribution: the attempt worker's own stack, an interrupt-like
 * context and the boot stack count; one exemption per run of failures. */
static void attribution(void)
{
    static const char *const counted[]={
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000001 probe=panic event=DATA group=context task=display-marker#38 if=1 state=1 crit=none crit_site=00000000 crit_owner=- holds=0 sys=0:00000000 inside=0\n"
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000002 probe=panic event=DATA group=stack ebp=c0000000 calls=c0100000\n"
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000003 probe=panic event=PANIC vector=none reason=x\n",
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000001 probe=panic event=DATA group=context task=desktop#49 if=0 state=1 crit=none crit_site=00000000 crit_owner=- holds=0 sys=0:00000000 inside=0\n"
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000003 probe=panic event=PANIC vector=none reason=x\n",
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000001 probe=panic event=DATA group=context task=boot#0 if=1 state=0 crit=none crit_site=00000000 crit_owner=- holds=0 sys=0:00000000 inside=0\n"
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000003 probe=panic event=PANIC vector=none reason=x\n",
        /* the fx-hlpanic records missing (an older kernel): no attribution */
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000269 probe=panic event=PANIC vector=none reason=sync:_blocking_operation_outside_thread_context\n",
        /* a PANIC that is not the last record belongs to no boot end */
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000001 probe=panic event=DATA group=context task=hl.exe#153 if=0 state=1 crit=w32_render3d_call crit_site=0 crit_owner=- holds=0 sys=0:0 inside=1\n"
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000002 probe=panic event=PANIC vector=none reason=x\n"
        "[blackbox] [storage] barrier task=storage-writer#15\n",
    };
    bool retained;
    for (unsigned i=0; i<ARRAY_SIZE(counted); i++) {
        fresh(20); put(KEY,"accel=attempt\n");
        next_boot(true,HD_EVENT_FATAL,counted[i]);
        assert(!prepare_prod(&retained) && !retained && record_is(1,0,ARMED) && logged("attempt rearmed"));
    }
    /* No blame: the display class was not active when that boot failed. */
    fresh(20); put(KEY,"accel=attempt\n"); next_boot(false,HD_EVENT_FATAL,hl_panic);
    assert(!prepare_prod(&retained) && !retained && record_is(1,0,ARMED));
    /* One exemption per run: Half-Life's panic three boots in a row. */
    fresh(30); put(KEY,"accel=attempt\n");
    next_boot(true,HD_EVENT_FATAL,hl_panic); assert(!prepare_prod(&retained) && !retained && record_is(0,1,ARMED)); savage_begin();
    next_boot(true,HD_EVENT_FATAL,hl_panic); assert(!prepare_prod(&retained) && !retained && record_is(1,1,ARMED)); savage_begin();
    next_boot(true,HD_EVENT_FATAL,hl_panic); assert(!prepare_prod(&retained) && retained && record_is(2,1,HELD));
    puts("attribution: worker stack, interrupt-like context (IF=0, no section), boot stack, missing context, non-final PANIC "
         "and unblamed display count; one unrelated-panic exemption per run of failures PASS");
}
/* 3b (review finding 3). hangdiag knows how the previous boot ended only
 * from the breadcrumb it left in TCO_WDSTATUS (a panic always stores
 * "fatal" there, hangdiag_panic). Production hangdiag_report sets VALID for
 * every classified boot, with event "none" when there is no breadcrumb (no
 * TCO, RSMRST#) and "lockup"/"stall" from any such log record, even one the
 * boot recovered from: neither is the boot's end, the replay's final PANIC
 * is. A known breadcrumb other than "fatal" keeps the veto. */
static void breadcrumb(void)
{
    static const char logged_phase[]=
        "[blackbox] [hangdiag] phase=3d detail=hl.exe event=none ms=1100000\n" HL_PANIC;
    static const char recovered[]=
        "[blackbox] [hangdiag] phase=desktop detail=- event=none ms=50000\n"
        "[blackbox] [hangdiag] hard-lockup recovered episode=1\n"
        "[blackbox] [hangdiag] soft-lockup ms=10000 task=desktop#49\n" HL_PANIC;
    static const struct { int crumb; const char *replay; bool exempt; const char *what; } cases[]={
        {NO_CRUMB,hl_panic,true,"no breadcrumb, replay only"},
        {NO_CRUMB,logged_phase,true,"no breadcrumb, logged phase"},
        {NO_CRUMB,recovered,true,"no breadcrumb, recovered lockup and stall records"},
        {NO_HANGDIAG,hl_panic,true,"hangdiag did not classify"},
        {HD_EVENT_FATAL,hl_panic,true,"breadcrumb fatal"},
        {HD_EVENT_FATAL,recovered,true,"breadcrumb fatal after a recovered lockup"},
        {HD_EVENT_NONE,hl_panic,false,"breadcrumb none (an older boot's tail)"},
        {HD_EVENT_STALL,hl_panic,false,"breadcrumb stall"},
        {HD_EVENT_LOCKUP,hl_panic,false,"breadcrumb lockup"},
        {HD_EVENT_GPU,hl_panic,false,"breadcrumb graphics engine hang"},
    };
    bool retained;
    for (unsigned i=0; i<ARRAY_SIZE(cases); i++) {
        fresh(25); put(KEY,"accel=attempt\n"); next_boot(true,cases[i].crumb,cases[i].replay);
        if (cases[i].crumb==NO_CRUMB) assert(prev_valid && !prev_boot.crumb);   /* VALID, but unknown */
        assert(!prepare_prod(&retained) && !retained && !size_of(KEY));
        if (failures_of()!=(cases[i].exempt ? 0 : 1) || exempt_of()!=(cases[i].exempt ? 1 : 0)) {
            fprintf(stderr,"breadcrumb case '%s': failures=%ld exempt=%ld, expected %s\n",cases[i].what,
                failures_of(),exempt_of(),cases[i].exempt ? "the unrelated-panic exemption" : "a count");
            abort();
        }
        assert(cases[i].exempt ? record_is(0,1,ARMED) && logged("reason=unrelated_panic task=hl.exe#153")
                               : record_is(1,0,ARMED) && logged("attempt rearmed"));
    }
    puts("breadcrumb: an unknown end (no TCO breadcrumb, log-only phase/lockup/stall, unclassified) lets the replay attribute "
         "Half-Life's panic; a known breadcrumb keeps the veto unless it is fatal PASS");
}
/* 7. A failure of this boot stays retained until the next boot; a file
 * this boot began is never a leftover; 3D-only files never count. */
static void same_boot_and_scope(void)
{
    bool retained=false;
    fresh(40); assert(!prepare_prod(&retained) && !retained); savage_begin();
    static const char status[]="accel=attempt\nstatus=deadbeef\n";   /* the quarantine annotation */
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,false,NULL,status));
    assert(!prepare_prod(&retained) && retained && !size_of(RECORD));
    next_boot(false,HD_EVENT_NONE,0);
    assert(!prepare_prod(&retained) && !retained && record_is(1,0,ARMED) && !size_of(KEY));
    /* A BEGIN of this boot before its first activation (the hardware check). */
    fresh(50); savage_begin();
    assert(!prepare_prod(&retained) && retained && !size_of(RECORD) && !logged("rearmed"));
    /* The 3D owner's marker guards 3D only: no count, no 2D veto. */
    fresh(60); put(THREE,"accel=attempt\n");
    next_boot(true,HD_EVENT_FATAL,0);
    assert(!prepare_prod(&retained) && !retained && size_of(THREE) && !size_of(RECORD));
    /* A legacy shared marker (an older build) is a declared leftover too. */
    fresh(70); retry_mode=true; legacy("accel=attempt\n");
    next_boot(false,HD_EVENT_NONE,0);
    assert(!prepare_prod(&retained) && !retained && !size_of(LEGACY) && !size_of(RECORD));
    retry_mode=false;
    puts("scope: this boot's failure stays retained until the next boot, a marker begun this boot is not a leftover, "
         "3D-only markers never count, the legacy shared marker counts as the driver's PASS");
}

/* ---- 8 (review finding 2). Crash consistency: every storage cut. ---- */
/* The first count: two leftovers (the keyed marker and the legacy shared
 * marker the Savage declares), a previous boot that ended with a hang. */
static void first_count_setup(void)
{
    fresh(80); retry_mode=true; legacy("accel=attempt\n"); put(KEY,"accel=attempt\n");
    next_boot(true,HD_EVENT_LOCKUP,0);
}
static void expect_counted_once(const char *where, unsigned cut)
{
    if (failures_of()!=1 || exempt_of()!=0 || size_of(KEY) || size_of(LEGACY)) {
        fprintf(stderr,"%s cut %u: failures=%ld exempt=%ld key=%zu legacy=%zu, expected one count and both leftovers re-armed\n",
            where,cut,failures_of(),exempt_of(),size_of(KEY),size_of(LEGACY));
        abort();
    }
    assert(phase_of()==ARMED);
}
static void cuts_first_count(void)
{
    bool retained;
    first_count_setup(); step=0;
    assert(!prepare_prod(&retained) && !retained && record_is(1,0,ARMED) && logged("attempt rearmed") && logged("cleared=2"));
    unsigned steps=step, resumed=0, kept=0;
    for (unsigned cut=1; cut<=steps; cut++) {
        first_count_setup(); step=0; fail_step=cut;
        assert(prepare_prod(&retained)<0 && !table_open && !opened);
        /* Never re-armed without the count on disk. */
        assert((size_of(KEY) && size_of(LEGACY)) || failures_of()==1);
        next_boot(true,HD_EVENT_LOCKUP,0);           /* the cut ended that boot */
        assert(!prepare_prod(&retained) && !retained);
        expect_counted_once("first count",cut);
        if (logged("attempt rearm resumed")) resumed++;
        else if (logged("attempt history kept")) kept++;   /* the armed record committed, its close was cut */
        else assert(logged("attempt rearmed driver=s3savage pci=5333:8c2e failures=1"));
        /* The re-armed attempt runs and ends: the next clean boot ends the run. */
        savage_begin(); savage_clear(); assert(phase_of()==ACTIVATED);
        next_boot(false,HD_EVENT_NONE,0);
        assert(!prepare_prod(&retained) && !retained && !size_of(RECORD) && logged("history cleared"));
    }
    retry_mode=false;
    assert(resumed && kept);
    printf("cuts, first count: %u cut points (count, two truncations, armed), one count each, %u interrupted re-arms resumed "
           "without a second count, %u already armed PASS\n",steps,resumed,kept);
}
/* The review's cut (build/codex/review-glacc-1.md finding 2): the count is on
 * disk, the leftovers are not truncated yet. The next boot must not count
 * the same leftovers again. Format-agnostic: it also runs on round 1. */
static void count_cut(void)
{
    bool retained;
    unsigned found=0;
    for (unsigned cut=1; cut<64 && !found; cut++) {
        first_count_setup(); step=0; fail_step=cut;
        if (!prepare_prod(&retained)) break;          /* past the last step */
        if (!(size_of(KEY) && size_of(LEGACY) && failures_of()==1)) continue;
        found=cut;
        next_boot(true,HD_EVENT_LOCKUP,0);
        assert(!prepare_prod(&retained));
        if (failures_of()!=1 || retained) {
            fprintf(stderr,"count cut %u: the next boot counted the same leftovers again (failures=%ld retained=%d)\n",
                cut,failures_of(),retained);
            abort();
        }
    }
    retry_mode=false;
    assert(found);
    printf("count cut: a cut after the durable count (step %u), before the re-arm, counts those leftovers once PASS\n",found);
}
/* The re-arm completed, the boot ended before the fresh BEGIN (a pending
 * BEGIN): no successful start, so the history stays. */
static void pending_begin(void)
{
    bool retained;
    first_count_setup(); assert(!prepare_prod(&retained) && !retained);
    uint32_t counted=boot_record.boots;
    next_boot(true,HD_EVENT_NONE,0);
    assert(!prepare_prod(&retained) && !retained);
    if (failures_of()!=1) {
        fprintf(stderr,"pending BEGIN: failures=%ld, expected the history kept (failures=1) without a successful start\n",failures_of());
        abort();
    }
    assert(record_at(1,0,ARMED,counted) && logged("[accel] attempt history kept driver=s3savage pci=5333:8c2e failures=1 exempt=0 phase=armed"));
    savage_begin();                                  /* and now it hangs: the second failure */
    next_boot(true,HD_EVENT_LOCKUP,0);
    assert(!prepare_prod(&retained) && retained && record_is(2,0,HELD));
    retry_mode=false;
    puts("pending BEGIN: a boot that ended between the re-arm and the BEGIN keeps failures=1, the next unended attempt disables PASS");
}
/* A CLEAR after the re-arm: the marker, then the record "activated". */
static void cuts_clear(void)
{
    bool retained;
    first_count_setup(); assert(!prepare_prod(&retained)); savage_begin();
    step=0; savage_clear();
    unsigned steps=step, held=0, kept=0, cleared=0;
    for (unsigned cut=1; cut<=steps; cut++) {
        first_count_setup(); assert(!prepare_prod(&retained)); savage_begin();
        uint32_t counted=boot_record.boots;
        step=0; fail_step=cut;
        (void)display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,true,NULL,NULL);
        assert(!table_open && !opened);
        bool left=size_of(KEY)!=0;
        long phase=phase_of();
        next_boot(true,HD_EVENT_LOCKUP,0);
        assert(!prepare_prod(&retained));
        if (left) { assert(retained && record_is(2,0,HELD)); held++; }   /* the attempt did not end */
        else if (phase==ACTIVATED) { assert(!retained && !size_of(RECORD)); cleared++; }
        else { assert(!retained && phase==ARMED && record_at(1,0,ARMED,counted)); kept++; }
    }
    retry_mode=false;
    assert(held && kept && cleared);
    printf("cuts, CLEAR: %u cut points: marker kept -> second failure (%u), marker clear but not yet activated -> history kept (%u), "
           "activated -> history ended (%u) PASS\n",steps,held,kept,cleared);
}
/* The second count (the limit): its single write. */
static void cuts_limit(void)
{
    bool retained;
    first_count_setup(); assert(!prepare_prod(&retained)); savage_begin();
    next_boot(true,HD_EVENT_LOCKUP,0); step=0;
    assert(!prepare_prod(&retained) && retained && record_is(2,0,HELD));
    unsigned steps=step;
    for (unsigned cut=1; cut<=steps; cut++) {
        first_count_setup(); assert(!prepare_prod(&retained)); savage_begin();
        next_boot(true,HD_EVENT_LOCKUP,0); step=0; fail_step=cut;
        assert(prepare_prod(&retained)<0 && !table_open && !opened && size_of(KEY));
        next_boot(true,HD_EVENT_LOCKUP,0);
        assert(!prepare_prod(&retained) && retained && size_of(KEY));
        assert(failures_of()==2 && exempt_of()==0 && phase_of()==HELD);
    }
    retry_mode=false;
    printf("cuts, limit: %u cut points, always failures=2 held and retained PASS\n",steps);
}
/* A re-arm interrupted by a cut, resumed, and cut again at every step. */
static void cuts_resume(void)
{
    static const char counted_record[]="failures=01\nexempt=1\nboot=0000000090\nphase=1\n";
    bool retained;
    fresh(90); retry_mode=true; legacy("accel=attempt\n"); put(KEY,"accel=attempt\n"); put(RECORD,counted_record);
    next_boot(true,HD_EVENT_FATAL,hl_panic); step=0;
    assert(!prepare_prod(&retained) && !retained && record_at(1,1,ARMED,90));
    assert(logged("[accel] attempt rearm resumed driver=s3savage pci=5333:8c2e failures=1 exempt=1 boot=90 cleared=2"));
    unsigned steps=step;
    for (unsigned cut=1; cut<=steps; cut++) {
        fresh(90); retry_mode=true; legacy("accel=attempt\n"); put(KEY,"accel=attempt\n"); put(RECORD,counted_record);
        next_boot(true,HD_EVENT_FATAL,hl_panic); step=0; fail_step=cut;
        assert(prepare_prod(&retained)<0);
        next_boot(true,HD_EVENT_FATAL,hl_panic);
        assert(!prepare_prod(&retained) && !retained && record_at(1,1,ARMED,90) && !size_of(KEY) && !size_of(LEGACY));
    }
    /* No leftover any more, still counted: finished without a count. */
    fresh(90); put(RECORD,counted_record); next_boot(false,HD_EVENT_NONE,0);
    assert(!prepare_prod(&retained) && !retained && record_at(1,1,ARMED,90) && logged("cleared=0"));
    retry_mode=false;
    printf("cuts, resume: %u cut points of a resumed re-arm, never a second count or a second exemption PASS\n",steps);
}
/* A storage error inside the evaluation fails that activation closed (no
 * BEGIN); the next activation of the same boot repeats the evaluation, so an
 * attempt never begins with the record still "counted". */
static void same_boot_repeat(void)
{
    bool retained;
    first_count_setup(); step=0; assert(!prepare_prod(&retained)); unsigned steps=step;
    for (unsigned cut=1; cut<=steps; cut++) {
        first_count_setup(); step=0; fail_step=cut;
        assert(prepare_prod(&retained)<0);
        step=0; fail_step=0;                         /* no reboot: the next mode change */
        assert(!prepare_prod(&retained) && !retained);
        expect_counted_once("same boot",cut);
        savage_begin();                              /* that attempt hangs */
        next_boot(true,HD_EVENT_LOCKUP,0);
        assert(!prepare_prod(&retained) && retained && record_is(2,0,HELD));
    }
    retry_mode=false;
    printf("same boot: after each of %u failed evaluations the next activation completes it before any BEGIN PASS\n",steps);
}
/* Other storage states: round-1 records, read-only, malformed, no history. */
static void storage_states(void)
{
    bool retained;
    /* A round-1 record (no phase) is armed: kept without a leftover, counted with one. */
    fresh(79); put(RECORD,"failures=01\nexempt=0\nboot=0000000079\n"); next_boot(false,HD_EVENT_NONE,0);
    assert(!prepare_prod(&retained) && !retained && failures_of()==1 && phase_of()==-1 && logged("history kept"));
    savage_begin(); savage_clear(); assert(record_at(1,0,ACTIVATED,79));
    next_boot(false,HD_EVENT_NONE,0); assert(!prepare_prod(&retained) && !size_of(RECORD));
    fresh(79); put(RECORD,"failures=01\nexempt=0\nboot=0000000079\n"); put(KEY,"accel=attempt\n");
    next_boot(true,HD_EVENT_LOCKUP,0);
    assert(!prepare_prod(&retained) && retained && record_is(2,0,HELD));
    /* A held record without its leftover (removed outside the retry): the
     * attempt runs; a success ends the run, as for an armed one. */
    fresh(85); put(RECORD,"failures=02\nexempt=0\nboot=0000000084\nphase=0\n"); next_boot(false,HD_EVENT_NONE,0);
    assert(!prepare_prod(&retained) && !retained && logged("phase=held"));
    savage_begin(); savage_clear(); assert(record_at(2,0,ACTIVATED,84));
    /* A read-only system volume keeps DM8's status only. */
    fresh(90); put(KEY,"accel=attempt\n"); next_boot(false,HD_EVENT_NONE,0); volume.readonly=true;
    unsigned writes_before=writes;
    assert(!prepare_prod(&retained) && retained && writes==writes_before && !size_of(RECORD));
    volume.readonly=false;
    /* A malformed record (or an unknown phase) counts as one failure with its exemption used. */
    static const char *const malformed[]={"garbage\n","failures=01\nexempt=0\nboot=0000000001\nphase=7\n",
        "failures=01\nexempt=0\nboot=0000000001\nphase=\n"};
    for (unsigned i=0; i<ARRAY_SIZE(malformed); i++) {
        fresh(95); put(KEY,"accel=attempt\n"); put(RECORD,malformed[i]); next_boot(true,HD_EVENT_FATAL,hl_panic);
        assert(!prepare_prod(&retained) && retained && record_is(2,1,HELD));
    }
    /* No boot-status record (boots 0): the first-failure rule, nothing written. */
    fresh(0); put(KEY,"accel=attempt\n"); writes_before=writes;
    assert(!prepare_prod(&retained) && retained && writes==writes_before && !size_of(RECORD));
    puts("storage states: round-1 records are armed, a held record without leftover runs, read-only volume and "
         "missing boot-status record keep the first-failure rule, malformed records count PASS");
}
/* 9. The panic parser on its own. */
static void parser(void)
{
    struct display_attempt_panic p;
    display_attempt_panic_parse(hl_panic,strlen(hl_panic),DISPLAY_ATTEMPT_WORKER,&p);
    assert(p.found && p.context && !p.worker && !p.interrupt && !strcmp(p.task,"hl.exe#153"));
    display_attempt_panic_parse("",0,DISPLAY_ATTEMPT_WORKER,&p); assert(!p.found);
    display_attempt_panic_parse(0,0,DISPLAY_ATTEMPT_WORKER,&p); assert(!p.found);
    /* panic_frame order: registers, context, stack, PANIC; no [blackbox] tag. */
    static const char frame[]=
        "CIUKI_TEST v=1 run=0 seq=1 probe=panic event=DATA group=registers eax=0 ebx=0 ecx=0 edx=0 esi=0 edi=0 ebp=0\n"
        "CIUKI_TEST v=1 run=0 seq=2 probe=panic event=DATA group=context task=display-marker#38 if=1 state=1 crit=none crit_site=0 crit_owner=- holds=0 sys=0:0 inside=0\n"
        "CIUKI_TEST v=1 run=0 seq=3 probe=panic event=DATA group=stack ebp=0 calls=none\n"
        "CIUKI_TEST v=1 run=0 seq=4 probe=panic event=PANIC vector=14 error=0 eip=0 cr2=0\n\n";
    display_attempt_panic_parse(frame,strlen(frame),DISPLAY_ATTEMPT_WORKER,&p);
    assert(p.found && p.context && p.worker && !p.interrupt && !strcmp(p.task,"display-marker#38"));
    /* A task name that only starts like the worker's is another task. */
    static const char similar[]=
        "[blackbox] CIUKI_TEST v=1 run=0 seq=2 probe=panic event=DATA group=context task=display-marker2#9 if=1 state=1 crit=none\n"
        "[blackbox] CIUKI_TEST v=1 run=0 seq=4 probe=panic event=PANIC vector=none reason=x\n";
    display_attempt_panic_parse(similar,strlen(similar),DISPLAY_ATTEMPT_WORKER,&p);
    assert(p.found && p.context && !p.worker);
    /* The record cut short (a truncated context line) gives no attribution. */
    static const char cut[]="[blackbox] CIUKI_TEST v=1 run=0 seq=2 probe=panic event=DATA group=context task=x#1\n"
        "[blackbox] CIUKI_TEST v=1 run=0 seq=4 probe=panic event=PANIC vector=none reason=x\n";
    display_attempt_panic_parse(cut,strlen(cut),DISPLAY_ATTEMPT_WORKER,&p);
    assert(p.found && !p.context);
    /* Bounded: any length, no NUL needed. */
    char big[600]; memset(big,'x',sizeof(big));
    display_attempt_panic_parse(big,sizeof(big),DISPLAY_ATTEMPT_WORKER,&p); assert(!p.found);
    puts("panic parser: last-record PANIC, context/stack/registers walk, worker and boot stacks, interrupt-like, prefix-only names, cut records, bounded PASS");
}

#define FAMILY "C:/System/Settings/accel-3d-savagefam-5333-8c2e.cfg"
#define FAMILY_RECORD "C:/System/Settings/accel-3d-savagefam-5333-8c2e-asd.cfg"
static const struct display_driver family_decl={.id="s3savage",
    .attempt_files={"accel-3d-savagefam-5333-%04x.cfg"},.attempt_3d_mask=1};
static bool session_begin(void)
{
    bool previous=false;
    assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,false,&previous));
    return previous;
}
static void family_sessions(void)
{
    bool retained=false;
    fresh(10);
    assert(!session_begin() && size_of(FAMILY)); /* hangs */
    next_boot(false,HD_EVENT_LOCKUP,0);
    assert(session_begin() && !size_of(FAMILY)); /* software boot, durable first count */
    assert(strstr(files[file(FAMILY_RECORD)].disk,"failures=01"));
    assert(session_begin() && !size_of(FAMILY)); /* client restart cannot retry */
    /* A successful 2D activation must neither end nor erase session history. */
    assert(!display_attempt_prepare(&storage,&family_decl,&savage_pci,false,&retained) && !retained);
    savage_begin(); savage_clear();
    next_boot(false,HD_EVENT_NONE,0);
    assert(!session_begin() && size_of(FAMILY)); /* retry, hangs again */
    next_boot(false,HD_EVENT_LOCKUP,0);
    assert(session_begin() && size_of(FAMILY));
    assert(strstr(files[file(FAMILY_RECORD)].disk,"failures=02"));
    unsigned before=writes;
    next_boot(false,HD_EVENT_LOCKUP,0); /* positive hang evidence keeps the hold */
    assert(session_begin() && size_of(FAMILY) && writes==before);
    /* Another device's request is consumed, leaving this device held. */
    put(DISPLAY_RETRY_PATH,"driver=s3savage\npci=5333:8a22\n");
    assert(!display_attempt_prepare(&storage,&family_decl,&savage_pci,false,&retained) && !retained);
    assert(size_of(FAMILY) && size_of(FAMILY_RECORD));
    put(DISPLAY_RETRY_PATH,savage_request);
    assert(!display_attempt_prepare(&storage,&family_decl,&savage_pci,false,&retained) && !retained);
    assert(!size_of(FAMILY) && !size_of(FAMILY_RECORD) && !size_of(DISPLAY_RETRY_PATH));
    assert(!session_begin());
    assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,true,0));
    next_boot(false,HD_EVENT_NONE,0);
    assert(!session_begin());
    assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,true,0));
    /* A successful retry ends the failure run only after a clean boot. */
    fresh(20); put(FAMILY,"accel=attempt\n");
    assert(session_begin());
    next_boot(false,HD_EVENT_NONE,0);
    assert(!session_begin());
    assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,true,0));
    assert(strstr(files[file(FAMILY_RECORD)].disk,"phase=3"));
    next_boot(false,HD_EVENT_NONE,0);
    assert(!session_begin() && !size_of(FAMILY_RECORD));
    assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,true,0));
    fresh(50); put(FAMILY,"accel=attempt\n");
    volume.readonly=true;
    unsigned before_readonly=writes;
    assert(session_begin() && size_of(FAMILY) && writes==before_readonly);
    volume.readonly=false;
    fresh(60); history_linked=false; put(FAMILY,"accel=attempt\n");
    assert(session_begin() && size_of(FAMILY) && !size_of(FAMILY_RECORD));
    puts("Savage session ASD: software boot, retry, second hang held, 2D independent, device retry, clean success history PASS");
}

static void family_storage_cuts(void)
{
    for (unsigned cut=1; cut<=40; cut++) {
        fresh(30); put(FAMILY,"accel=attempt\n");
        fail_step=cut; step=0;
        bool previous=false;
        (void)display_attempt_session(&storage,"3d-savagefam",&savage_pci,false,&previous);
        next_boot(false,HD_EVENT_LOCKUP,0);
        (void)session_begin();
        int index=file(FAMILY_RECORD);
        assert(index>=0 && strstr(files[index].disk,"failures=01"));
    }
    for (unsigned cut=1; cut<=36; cut++) {
        fresh(40);
        put(FAMILY,"accel=attempt\n");
        put(FAMILY_RECORD,"failures=02\nexempt=0\nboot=0000000039\nphase=0\n");
        put(DISPLAY_RETRY_PATH,savage_request);
        fail_step=cut; step=0;
        bool retained=false;
        (void)display_attempt_prepare(&storage,&family_decl,&savage_pci,false,&retained);
        next_boot(false,HD_EVENT_LOCKUP,0);
        assert(!display_attempt_prepare(&storage,&family_decl,&savage_pci,false,&retained) && !retained);
        assert(!size_of(FAMILY) && !size_of(FAMILY_RECORD) && !size_of(DISPLAY_RETRY_PATH));
        assert(!session_begin());
        assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,true,0));
    }
    puts("Savage session ASD storage cuts: 40 count/rearm/BEGIN cuts never double count, 36 device retry cuts clear marker and history before consume PASS");
}

/* fx-kmod K1: the policy is include/ciuki/keyed_attempt.h, the one DM8's files
 * and the raw CKA1 store (tests/host/kmod_attempt_store_test.c) apply. The
 * vectors above run it through DM8's files; this group pins the pure
 * functions themselves, record by record, so that neither store can drift. */
static void shared_policy(void)
{
    static const struct { unsigned f, e, phase; bool present, left, session, readonly; uint32_t boot; enum kattempt_action want; } rows[]={
        /* a leftover: count below the limit, held at it */
        {0,0,ARMED,false,true,false,false,5,KATTEMPT_COUNT},
        {1,0,ARMED,true,true,false,false,5,KATTEMPT_COUNT},
        {1,1,ARMED,true,true,false,false,5,KATTEMPT_COUNT},
        {2,0,HELD,true,true,false,false,5,KATTEMPT_DISABLED},
        {2,1,HELD,true,true,false,true,5,KATTEMPT_DISABLED},
        /* a cut re-arm resumes, once; a read-only store resumes nothing */
        {1,0,COUNTED,true,true,false,false,5,KATTEMPT_RESUME},
        {1,0,COUNTED,true,false,false,false,5,KATTEMPT_RESUME},
        {1,0,COUNTED,true,true,false,true,5,KATTEMPT_NONE},
        /* no leftover: an activated record ends the run, anything else stays */
        {1,0,ACTIVATED,true,false,false,false,5,KATTEMPT_CLEAR_HISTORY},
        {1,0,ACTIVATED,true,false,false,true,5,KATTEMPT_KEPT},
        {1,0,ARMED,true,false,false,false,5,KATTEMPT_KEPT},
        {2,0,HELD,true,false,false,false,5,KATTEMPT_KEPT},
        {0,0,ARMED,false,false,false,false,5,KATTEMPT_NONE},
        /* a session never counts its own boot twice */
        {1,0,ARMED,true,true,true,false,5,KATTEMPT_ALREADY},
        {1,0,ARMED,true,true,true,false,6,KATTEMPT_COUNT},
    };
    for (unsigned i=0; i<ARRAY_SIZE(rows); i++) {
        struct kattempt_record r={.failures=rows[i].f,.exempt=rows[i].e,.phase=rows[i].phase,.boot=5,.present=rows[i].present};
        if (kattempt_classify(&r,rows[i].left,rows[i].session,rows[i].readonly,rows[i].boot)!=rows[i].want) {
            fprintf(stderr,"policy row %u\n",i); assert(!"kattempt_classify");
        }
    }
    struct kattempt_record r={.failures=0,.exempt=0,.phase=ARMED,.boot=3,.present=true}, n;
    n=kattempt_count(&r,9,false); assert(n.failures==1 && !n.exempt && n.phase==COUNTED && n.boot==9);
    r.failures=1; n=kattempt_count(&r,9,false); assert(n.failures==2 && n.phase==HELD);
    n=kattempt_count(&r,9,true); assert(n.failures==1 && n.exempt==1 && n.phase==COUNTED);   /* unrelated: the exemption, no count */
    struct kattempt_record m=kattempt_malformed(); assert(m.present && m.failures==1 && m.exempt==1 && m.phase==ARMED);
    assert(kattempt_session_previous(&(struct kattempt_record){0},true,5));
    assert(kattempt_session_previous(&(struct kattempt_record){.failures=2,.phase=HELD,.present=true},false,5));
    assert(kattempt_session_previous(&(struct kattempt_record){.failures=1,.phase=ARMED,.boot=5,.present=true},false,5));
    assert(!kattempt_session_previous(&(struct kattempt_record){.failures=1,.phase=ACTIVATED,.boot=5,.present=true},false,5));
    assert(!kattempt_session_previous(&(struct kattempt_record){.failures=1,.phase=ARMED,.boot=4,.present=true},false,5));
    puts("shared policy: classify and count rows, malformed record, session previous PASS");
}

static void shutdown_before_history(void)
{
    fresh(99);
    put(FAMILY,"accel=attempt\n");put(KEY,"accel=attempt\n");
    volume.readonly=true;
    display_attempt_shutdown(true);
    unsigned before=writes;
    bool previous=true;
    assert(display_attempt_session(&storage,"3d-savagefam",&savage_pci,false,&previous)==-ECANCELED);
    assert(!previous && writes==before);
    previous=true;
    assert(display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,0,false,&previous,0)==-ECANCELED);
    assert(!previous && writes==before);
    volume.readonly=false;
    assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,true,0));
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,0,true,0,0));
    display_attempt_shutdown(false);
    puts("Attempt shutdown: BEGIN cancelled before retained/read-only history; END cleanup allowed PASS");
}

/* fx-q3fps: the real marker store, with the same previous-boot providers. */
static void reset_recovery(void)
{
    static const char *const keys[]={"shadow","agp","shadow-area","3d-tdfx","agp-r300kms","3d-unichrome"};
    for (unsigned i=0;i<ARRAY_SIZE(keys);i++) {
        fresh(109);
        char path[80];
        snprintf(path,sizeof(path),"C:/System/Settings/accel-%s-5333-8c2e.cfg",keys[i]);
        put(path,"accel=attempt\n");
        if (i==2) put(path,"driver=s3savage\npci=5333:8c2e\naccel=attempt\n");
        prev_valid=true;
        prev_boot=(struct hd_prev){.end=HD_END_UNCLEAN,.phase=i ? HD_PHASE_3D : HD_PHASE_DESKTOP,.crumb=true};
        set_replay("[accel] driver=savage quarantined=0 status=07e00000\n");
        bool previous=true;
        assert(!display_attempt_marker(&storage,keys[i],0x5333,0x8c2e,0,false,&previous,0) && !previous);
        assert(size_of(path)==14 && display_attempts_open()==1);
        assert(logged("decision=retry reason=reset_without_display_fault"));
        /* The same marker cannot excuse an unfinished session of this boot. */
        assert(!display_attempt_marker(&storage,keys[i],0x5333,0x8c2e,0,false,&previous,0) && previous);
        assert(!display_attempt_marker(&storage,keys[i],0x5333,0x8c2e,0,true,0,0));
        assert(!display_attempts_open() && !size_of(path));
    }
    static const char *const faults[]={
        "[3d] shadow fault reason=event_timeout marker=retained\n",
        "[agp] fault reason=engine_fault marker=retained\n",
        "[accel] savage shadow area fault reason=fifo_timeout marker=retained\n",
        "[3d] mesa close_refused error=-5\n",
        "[3d] mesa close_quarantined frames=2957 error=-5 markers=retained gpu_memory=retained\n",
        "[3d] engine_hang phase=submit reason=fifo_timeout\n",
    };
    for (unsigned i=0;i<ARRAY_SIZE(faults)+3;i++) {
        fresh(109); put(KEY,"accel=attempt\n"); prev_valid=true;
        prev_boot=(struct hd_prev){.end=HD_END_UNCLEAN,.phase=HD_PHASE_3D,.crumb=true};
        if (i<ARRAY_SIZE(faults)) set_replay(faults[i]);
        else if (i==ARRAY_SIZE(faults)) prev_boot.end=HD_END_WATCHDOG;
        else if (i==ARRAY_SIZE(faults)+1) prev_boot.event=HD_EVENT_GPU;
        else set_replay("probe=panic event=DATA group=context task=display-marker#9 if=1 crit=none\nprobe=panic event=PANIC\n");
        bool previous=false;
        unsigned before=commits;
        assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,0,false,&previous,0) && previous);
        assert(commits==before && size_of(KEY)==14);
    }
    /* Real disk parser/classifier, both absent TCO and reset WDSTATUS. */
    for (unsigned soft=0;soft<2;soft++) for (unsigned tco=0;tco<2;tco++) {
        fresh(109);
        set_replay(soft ? "[hangdiag] phase=3d detail=quake3 event=none\n[hangdiag] soft-lockup ms=10000\n" :
                         "[hangdiag] phase=desktop detail=- event=none\n[hangdiag] hard-lockup episode=1\n");
        struct hd_prev_log log;
        hd_prev_parse(replay_text,replay_length,&log);
        hd_prev_classify(0,0,tco,&log,&prev_boot); prev_valid=true;
        assert(!prev_boot.crumb && prev_boot.event==(soft ? HD_EVENT_STALL : HD_EVENT_LOCKUP));
        for (unsigned key=0;key<2;key++) {
            bool previous=false;
            const char *name=key ? "agp" : "shadow";
            put(key ? "C:/System/Settings/accel-agp-5333-8c2e.cfg" :
                      "C:/System/Settings/accel-shadow-5333-8c2e.cfg","accel=attempt\n");
            assert(!display_attempt_marker(&storage,name,0x5333,0x8c2e,0,false,&previous,0) && previous);
        }
    }
    fresh(109); put(KEY,"accel=attempt\n"); prev_valid=true;
    prev_boot=(struct hd_prev){.end=HD_END_UNCLEAN,.phase=HD_PHASE_3D,.crumb=true};
    volume.readonly=true;
    bool previous=false;
    assert(display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,0,false,&previous,0)==-FS_EROFS);
    assert(size_of(KEY)==14 && !display_attempts_open());
    volume.readonly=false;
    /* A durable diagnostic survives even when the black-box tail did not. */
    put(KEY,"accel=attempt\nstatus=deadbeef\n");
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,0,false,&previous,0) && previous);
    put(KEY,"accel=attempt\n");
    /* A registered 2D key held by old history also recovers, without
     * touching the driver's separately declared 3D attempt. */
    put(RECORD,"failures=02\nexempt=0\nboot=0000000108\nphase=0\n");
    bool retained=true;
    assert(!prepare_prod(&retained) && !retained && !size_of(KEY) && !size_of(RECORD));
    for (unsigned cut=1;cut<40;cut++) {
        fresh(109); put(KEY,"accel=attempt\n"); prev_valid=true;
        prev_boot=(struct hd_prev){.end=HD_END_UNCLEAN,.phase=HD_PHASE_3D,.crumb=true};
        fail_step=cut;
        int e=display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,0,false,&previous,0);
        assert(!e || !display_attempts_open());
        fail_step=0;
        next_boot(false,HD_EVENT_NONE,0); prev_boot.phase=HD_PHASE_3D;
        assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,0,false,&previous,0) && !previous);
    }
    for (unsigned cut=1;cut<40;cut++) {
        fresh(109); put(FAMILY,"accel=attempt\n");
        put(FAMILY_RECORD,"failures=02\nexempt=0\nboot=0000000108\nphase=0\n");
        prev_valid=true;
        prev_boot=(struct hd_prev){.end=HD_END_UNCLEAN,.phase=HD_PHASE_3D,.crumb=true};
        fail_step=cut;
        (void)display_attempt_session(&storage,"3d-savagefam",&savage_pci,false,&previous);
        next_boot(false,HD_EVENT_NONE,0); prev_boot.phase=HD_PHASE_3D;
        assert(!session_begin());
        assert(!display_attempt_session(&storage,"3d-savagefam",&savage_pci,true,0));
    }
    puts("Display reset recovery: optional keys, current-boot exclusion, GPU/watchdog/refused-close evidence, read-only, ASD hold and storage cuts PASS");
}

static const struct { const char *name; void (*run)(void); } groups[]={
    {"reset_recovery",reset_recovery},
    {"shutdown",shutdown_before_history},
    {"policy",shared_policy},
    {"family_sessions",family_sessions},{"family_cuts",family_storage_cuts},{"trial",trial_sequence},{"installed",installed_on_trial_machine},{"two_failures",two_failures},
    {"attribution",attribution},{"breadcrumb",breadcrumb},{"scope",same_boot_and_scope},
    {"count_cut",count_cut},{"cuts_first_count",cuts_first_count},{"pending_begin",pending_begin},{"cuts_clear",cuts_clear},
    {"cuts_limit",cuts_limit},{"cuts_resume",cuts_resume},{"same_boot",same_boot_repeat},
    {"storage_states",storage_states},{"parser",parser},
};
int main(int argc, char **argv)
{
    for (unsigned i=0; i<ARRAY_SIZE(groups); i++) {
        bool run=argc<2;
        for (int a=1; a<argc; a++) if (!strcmp(argv[a],groups[i].name)) run=true;
        if (run) groups[i].run();
    }
    puts("display-attempt-asd: PASS");
    return 0;
}
