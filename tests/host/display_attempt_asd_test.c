/* fx-glacc: the DM8 gate with the Windows 98 Automatic Skip Driver rule, on
 * the production registry (src/kernel/drivers/video/attempt.c) and the DM8
 * fixture's committed/cache VFS (display_attempt_test.c: a cut discards the
 * cache, as a reboot does). The boot history comes from fakes of the
 * production providers: the boot-status record (core/bootstat.c
 * bootstat_update_get: boot number, blamed classes), the previous boot's end
 * (core/hangdiag.c hangdiag_report) and its black-box replay
 * (core/blackbox.c blackbox_replay, with fx-hlpanic's panic records).
 *
 * The trial sequence (T23, private logs): upd12r boot 73, Half-Life's
 * 640x480 mode change, the display marker worker wrote the Savage 2D marker
 * ("[accel] savage phase=marker_write"), the activation logged "ready", then
 * Half-Life's wglCreateContext panicked in its own thread ("sync: blocking
 * operation outside thread context") before the CLEAR. Boots 74 to 76
 * logged "[accel] attempt retained ... accel-s3savage-5333-8c2e.cfg", the
 * render3d QUERY found no Savage service (Quake III "[gl] ...
 * reason=target_unqualified", Mesa open -13). SPDX-License-Identifier: GPL-2.0-only */
#define main display_attempt_base_main
#define klog display_attempt_base_klog
#include "display_attempt_test.c"
#undef klog
#undef main
#include <ciuki/abi.h>
#include <ciuki/bootstat.h>
#include <ciuki/hangdiag.h>

void display_attempt_host_boot(void);
bool native_layout_active(void) { return false; }

#define RECORD "C:/System/Settings/accel-s3savage-5333-8c2e-asd.cfg"
#define THREE "C:/System/Settings/accel-3d-s3savage-5333-8c2e.cfg"
/* The production Savage declaration (s3savage/register.c). */
static const struct display_driver savage_prod={.id="s3savage",
    .attempt_files={"accel.cfg","accel-3d-s3savage-5333-%04x.cfg"},.attempt_3d_mask=1u<<1};

static struct bootstat_record boot_record;
static struct ciuki_hang_report hang;
static char replay_text[4096];
static size_t replay_length;
static bool history_linked=true;
void bootstat_update_get(struct bootstat_record *out) { *out=history_linked ? boot_record : (struct bootstat_record){0}; }
void hangdiag_report(struct ciuki_hang_report *r) { *r=hang; }
const char *blackbox_replay(size_t *n) { *n=replay_length; return replay_text; }

static char lines[32][256];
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
static const char hl_panic[]=
    "[blackbox] [accel] savage phase=marker_write us=394708 error=0\n"
    "[blackbox] [accel] savage attempt persisted\n"
    "[blackbox] [accel] savage ready us=1018193 reset_us=0 poll_us=18612323 trace_us=299641 status=07e00000 status_valid=1\n"
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000267 probe=panic event=DATA group=context task=hl.exe#153 if=0 state=1 "
        "crit=w32_render3d_call crit_site=c02da895 crit_owner=- holds=0 sys=257:00000000 inside=1\n"
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000268 probe=panic event=DATA group=stack ebp=c8e1fd40 "
        "calls=c02ed238,c02ed745,c0329296,c0423ffd,c03e91a0,c02da895,c02dae10,c02b1c22\n"
    "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000269 probe=panic event=PANIC vector=none "
        "reason=sync:_blocking_operation_outside_thread_context\n";
static void set_replay(const char *text)
{
    snprintf(replay_text,sizeof(replay_text),"%s",text ? text : "");
    replay_length=strlen(replay_text);
}
/* A reboot: the cache is lost (display_attempt_test.c reboot), the kernel's
 * per-boot statics are zero, and the boot history describes how the
 * previous boot ended. event < 0: hangdiag knows nothing. */
static void next_boot(bool display_blamed, int event, const char *replay)
{
    reboot(); display_attempt_host_boot();
    boot_record.boots++;
    boot_record.blamed=display_blamed ? 1u<<BOOTSTAT_DISPLAY : 0;
    hang=(struct ciuki_hang_report){.version=CIUKI_HANG_VERSION,.size=sizeof(hang)};
    if (event>=0) { hang.flags=CIUKI_HANG_VALID; hang.event=(uint32_t)event; }
    set_replay(replay);
    line_count=0; retained_logs=retry_logs=0;
}
static void fresh(uint32_t boots)
{
    reset(); display_attempt_host_boot();
    boot_record=(struct bootstat_record){.boots=boots};
    hang=(struct ciuki_hang_report){0}; set_replay(0); line_count=0; history_linked=true;
}
static bool record_is(unsigned failures, unsigned exempt)
{
    int i=file(RECORD);
    if (i<0 || !files[i].size) return false;
    char expected[64];
    snprintf(expected,sizeof(expected),"failures=%02u\nexempt=%u\nboot=%010u\n",failures,exempt,(unsigned)boot_record.boots);
    return files[i].size==strlen(expected) && !memcmp(files[i].disk,expected,files[i].size);
}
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
    /* fx-glacc: boot 74 with the boot history. */
    history_linked=true; boot_record.boots--; next_boot(true,HD_EVENT_FATAL,hl_panic);
    assert(boot_record.boots==74);
    assert(!prepare_prod(&retained) && !retained && !retained_logs);
    assert(!size_of(KEY) && record_is(0,1));
    const char *line=logged("[accel] attempt cleared driver=s3savage pci=5333:8c2e reason=unrelated_panic task=hl.exe#153 failures=0 cleared=1");
    assert(line);
    savage_begin(); savage_clear();                   /* the 2D activation runs and ends */
    assert(!prepare_prod(&retained) && !retained);    /* a later mode change: no second evaluation */
    assert(record_is(0,1) && !logged("history cleared"));
    next_boot(false,-1,0);                            /* boot 75: the history ends */
    assert(!prepare_prod(&retained) && !retained && !size_of(RECORD));
    assert(logged("[accel] attempt history cleared driver=s3savage pci=5333:8c2e failures=0 boot=75"));
    puts("trial sequence (upd12r boot 73 -> upd12s): first-failure rule retains the Savage marker (attempt retained, no write), "
         "ASD clears it as Half-Life's panic (task=hl.exe#153), the activation runs, a clean boot ends the record PASS");
}
/* 2. The trial machine after this fix is installed: the boot-73 marker is
 * still there and the previous boot ended in order (no blame). */
static void installed_on_trial_machine(void)
{
    bool retained=true;
    fresh(76); put(KEY,"accel=attempt\n");
    next_boot(false,0,"[blackbox] [hangdiag] phase=restart detail=- event=none ms=16259671\n");
    assert(!prepare_prod(&retained) && !retained && !size_of(KEY) && record_is(1,0));
    assert(logged("[accel] attempt rearmed driver=s3savage pci=5333:8c2e failures=1 limit=2 blamed=0 task=- cleared=1"));
    savage_begin(); savage_clear();
    puts("installed on the trial machine: the retained boot-73 marker counts once (failures=1) and the Savage attempt runs again PASS");
}
/* 3. Two consecutive failed boots (a hang: no panic record) disable the
 * driver until a user retry; the disabled state writes nothing. */
static void two_failures(void)
{
    bool retained=false;
    fresh(10); assert(!prepare_prod(&retained) && !retained); savage_begin();
    next_boot(true,HD_EVENT_LOCKUP,"[blackbox] [hangdiag] lockup\n");
    assert(!prepare_prod(&retained) && !retained && record_is(1,0) && !size_of(KEY));
    savage_begin();                                    /* hangs again */
    next_boot(true,HD_EVENT_LOCKUP,"[blackbox] [hangdiag] lockup\n");
    assert(!prepare_prod(&retained) && retained && size_of(KEY) && record_is(2,0));
    assert(logged("[accel] attempt disabled driver=s3savage pci=5333:8c2e failures=2 limit=2 blamed=1 task=-"));
    assert(logged("[accel] attempt retained driver=s3savage"));
    assert(!prepare_prod(&retained) && retained);      /* same boot: still off */
    unsigned writes_before=writes, truncates_before=truncates;
    next_boot(false,0,0);
    assert(!prepare_prod(&retained) && retained && writes==writes_before && truncates==truncates_before);
    assert(logged("[accel] attempt disabled driver=s3savage pci=5333:8c2e failures=2 limit=2 since_boot=12"));
    /* Control Panel / ciuki-accel retry: marker and record cleared, request consumed. */
    next_boot(false,0,0); put(DISPLAY_RETRY_PATH,savage_request);
    assert(!prepare_prod(&retained) && !retained && retry_logs==1);
    assert(!size_of(KEY) && !size_of(RECORD) && !size_of(DISPLAY_RETRY_PATH));
    savage_begin(); savage_clear();
    puts("two consecutive failed boots: failures=1 re-armed, failures=2 disabled (retained, no further writes), user retry clears marker and record PASS");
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
        assert(!prepare_prod(&retained) && !retained && record_is(1,0) && logged("attempt rearmed"));
    }
    /* The previous boot did not end in a fatal error (hangdiag knows): even
     * a well-formed panic tail belongs to an older boot. */
    fresh(20); put(KEY,"accel=attempt\n"); next_boot(true,HD_EVENT_LOCKUP,hl_panic);
    assert(!prepare_prod(&retained) && !retained && record_is(1,0));
    /* No blame: the display class was not active when that boot failed. */
    fresh(20); put(KEY,"accel=attempt\n"); next_boot(false,HD_EVENT_FATAL,hl_panic);
    assert(!prepare_prod(&retained) && !retained && record_is(1,0));
    /* hangdiag without a breadcrumb: the replay alone decides. */
    fresh(20); put(KEY,"accel=attempt\n"); next_boot(true,-1,hl_panic);
    assert(!prepare_prod(&retained) && !retained && record_is(0,1));
    /* One exemption per run: Half-Life's panic three boots in a row. */
    fresh(30); put(KEY,"accel=attempt\n");
    next_boot(true,HD_EVENT_FATAL,hl_panic); assert(!prepare_prod(&retained) && !retained && record_is(0,1)); savage_begin();
    next_boot(true,HD_EVENT_FATAL,hl_panic); assert(!prepare_prod(&retained) && !retained && record_is(1,1)); savage_begin();
    next_boot(true,HD_EVENT_FATAL,hl_panic); assert(!prepare_prod(&retained) && retained && record_is(2,1));
    puts("attribution: worker stack, interrupt-like context (IF=0, no section), boot stack, missing context, non-final PANIC, "
         "non-fatal end and unblamed display count; one unrelated-panic exemption per run of failures PASS");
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
    next_boot(false,0,0);
    assert(!prepare_prod(&retained) && !retained && record_is(1,0) && !size_of(KEY));
    /* A BEGIN of this boot before its first activation (the hardware check). */
    fresh(50); savage_begin();
    assert(!prepare_prod(&retained) && retained && !size_of(RECORD) && !logged("rearmed"));
    /* The 3D owner's marker guards 3D only: no count, no 2D veto. */
    fresh(60); put(THREE,"accel=attempt\n");
    next_boot(true,HD_EVENT_FATAL,0);
    assert(!prepare_prod(&retained) && !retained && size_of(THREE) && !size_of(RECORD));
    /* A legacy shared marker (an older build) is a declared leftover too. */
    fresh(70); retry_mode=true; legacy("accel=attempt\n");
    next_boot(false,0,0);
    assert(!prepare_prod(&retained) && !retained && !size_of(LEGACY) && record_is(1,0));
    retry_mode=false;
    puts("scope: this boot's failure stays retained until the next boot, a marker begun this boot is not a leftover, "
         "3D-only markers never count, the legacy shared marker counts as the driver's PASS");
}
/* 8. Storage: the count is durable before any file is re-armed. Cut every
 * storage step of the first activation, reboot, and check the outcome. */
static void storage_cuts(void)
{
    bool retained;
    fresh(80); put(KEY,"accel=attempt\n"); next_boot(false,0,0);
    assert(!prepare_prod(&retained) && !retained);
    unsigned steps=step;
    for (unsigned cut=1; cut<=steps; cut++) {
        fresh(80); put(KEY,"accel=attempt\n"); next_boot(false,0,0);
        fail_step=cut;
        int e=prepare_prod(&retained);
        assert(e<0);
        assert(size_of(KEY) || record_is(1,0));       /* never re-armed without the count */
        next_boot(false,0,0);
        assert(!prepare_prod(&retained));
        if (size_of(KEY)) assert(retained && file(RECORD)>=0 && strstr(files[file(RECORD)].disk,"failures=02\n"));
        else assert(!retained && (record_is(1,0) || (!retained && file(RECORD)>=0)));
        assert(!table_open && !opened);
    }
    /* A read-only system volume keeps DM8's status only. */
    fresh(90); put(KEY,"accel=attempt\n"); next_boot(false,0,0); volume.readonly=true;
    unsigned writes_before=writes;
    assert(!prepare_prod(&retained) && retained && writes==writes_before && !size_of(RECORD));
    volume.readonly=false;
    /* A malformed record counts as one failure with its exemption used. */
    fresh(95); put(KEY,"accel=attempt\n"); put(RECORD,"garbage\n"); next_boot(true,HD_EVENT_FATAL,hl_panic);
    assert(!prepare_prod(&retained) && retained && record_is(2,1));
    /* No boot-status record (boots 0): the first-failure rule, nothing written. */
    fresh(0); put(KEY,"accel=attempt\n"); writes_before=writes;
    assert(!prepare_prod(&retained) && retained && writes==writes_before && !size_of(RECORD));
    printf("storage: %u cuts of the first activation never re-arm without a durable count, read-only volume and "
           "missing boot-status record keep the first-failure rule, a malformed record counts PASS\n",steps);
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
int main(void)
{
    trial_sequence();
    installed_on_trial_machine();
    two_failures();
    attribution();
    same_boot_and_scope();
    storage_cuts();
    parser();
    puts("display-attempt-asd: PASS");
    return 0;
}
