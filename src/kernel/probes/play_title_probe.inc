/* Selected titles-tier sibling of the installer observer. Identity/config
 * come only from the run disk. The host/operator still drives the real UI.
 * Included after the title parameter helpers. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/audio.h>
#include <ciuki/w32_objects.h>
#include "play_observer.h"
static void play_ledger(uint32_t counts[6])
{
    struct proc_ledger proc;
    struct w32_account win;
    struct desktop_ledger desk;
    struct mm_ledger memory;
    proc_snapshot(&proc); w32_snapshot(&win); desktop_snapshot(&desk); ledger_snapshot(&memory);
    counts[0]=proc.processes; counts[1]=proc.handles+win.handles;
    counts[2]=win.sections; counts[3]=0; counts[4]=desk.channels;
    uint32_t flags=irq_save();
    for (unsigned i=0; i<AUDIO_STREAMS; i++) if (audio.streams[i]) counts[3]++;
    irq_restore(flags);
    counts[5]=0; /* commit_pagefile is a subset of these promises */
    for (unsigned i=0; i<MM_OWNERS; i++) counts[5]+=memory.commit_ram[i];
}
static void play_ledger_publish(const char *name, const char *segment, const char *when, const uint32_t counts[6])
{
    static const char *kinds[]={"process","handle","section","stream","channel","commit"};
    for (unsigned i=0; i<6; i++) rec_emit(name,"DATA","case=ledger segment=%s when=%s kind=%s count=%u guest_ms=%llu",segment,when,kinds[i],counts[i],g_ticks);
}
static void play_launch_name(const char *name, uint32_t pid, const char *path)
{
    rec_emit(name,"DATA","case=launch segment=start pid=%u kind=command id=1",pid);
    unsigned length=(unsigned)strlen(path);
    for (unsigned at=0; at<length; at+=40) {
        char hex[81]; unsigned n=length-at<40 ? length-at : 40;
        static const char digits[]="0123456789abcdef";
        for (unsigned i=0; i<n; i++) { unsigned ch=(uint8_t)path[at+i]; hex[i*2]=digits[ch>>4]; hex[i*2+1]=digits[ch&15]; }
        hex[n*2]=0;
        rec_emit(name,"DATA","case=name segment=start id=1 field=path offset=%u bytes=%u hex=%s",at,n,hex);
    }
}
static int probe_play_title(const char *name, const char *identity)
{
    struct play_observation *o=play_runtime_get();
    if (!o || !desktop_probe_storage) return -ENOMEM;
    static struct play_config config;
    if (!play_parse_config(identity,&config)) {
        rec_emit(name,"END","status=NOT_RUN reason=play_parameters_absent");
        vfs_table_destroy(&title_obs.table); return 0;
    }
    rec_emit(name,"DATA","case=identity payload_sha256=%s scene=%s",title_obs.payload,title_obs.scene);
    const char *failure="desktop_launch";
    struct process *owner=0,*server=0;
    uint32_t generation=0, before[6],after[6];
    bool play_open=false,exit_open=false,pass=false;
    memset(o,0,sizeof(*o));
    if (!fbdev_get()->present || (g_boot.flags&CBI_F_SAFE_MODE) || !native_payload_present()) {
        failure="desktop_unavailable"; goto finished;
    }
    failure="write_gate";
    if (storage_enable_write(storage_get(),2)) goto finished;
    (void)supervisor_probe_system_volume(); /* fx-acc28: before the desktop credential */
    failure="desktop_launch";
    memset(&native_reports,0,sizeof(native_reports));
    native_reports.play=true; /* suppress the generic gate's foreign-probe rows */
    if (proc_prepare(proc_supervisor(),&owner)) goto finished;
    proc_publish(owner,0);
    if (supervisor_spawn_desktop_probe(&server)<0) goto cleanup;
    server->ppid=owner->pid;
    native_reports.active=true; native_reports.server=server->pid;
    uint64_t deadline=g_ticks+20000;
    while (native_live(server) && native_reports.survivor_stage!=2 && g_ticks<deadline) task_sleep_ms(1);
    if (!native_live(server) || native_reports.survivor_stage!=2 || !native_command(server,GATE_SNAPSHOT,&generation)) goto cleanup;
    if (!native_command(server,GATE_PLAY,&generation)) goto cleanup;
    deadline=g_ticks+20000;
    while (native_live(server) && !native_reports.play_ready && g_ticks<deadline) task_sleep_ms(1);
    if (!native_live(server) || !native_reports.play_ready) { failure="win32_service_readiness"; goto cleanup; }
    play_ledger(before);
    play_arm(o,&config); o->desktop_pid=server->pid;
    title_segment_record("start","begin");
    play_ledger_publish(name,"start","pre",before);
    rec_emit(name,"ARM","segment=start action=script");
    deadline=g_ticks+560000;
    failure="play_timeout";
    while (native_live(server) && g_ticks<deadline) {
        play_runtime_sample();
        if (!play_open) {
            play_publish_start(o,name,rec_emit);
            if (o->playing || o->measured) {
                play_launch_name(name,o->pid,config.exe);
                /* End start/begin play at exactly the measurement boundary. */
                rec_emit(name,"DATA","case=segment segment=start op=end guest_ms=%llu icount=0",o->begin_ms);
                rec_emit(name,"DATA","case=segment segment=play op=begin guest_ms=%llu icount=0",o->begin_ms);
                rec_emit(name,"ARM","segment=play action=script"); play_open=true;
            }
        }
        if (play_open && o->measured && !o->ending && !exit_open) {
            play_publish_summary(o,name,rec_emit);
            rec_emit(name,"DATA","case=segment segment=play op=end guest_ms=%llu icount=0",o->end_ms);
            rec_emit(name,"DATA","case=segment segment=exit op=begin guest_ms=%llu icount=0",o->end_ms);
            rec_emit(name,"ARM","segment=exit action=script"); exit_open=true;
        }
        if (o->stopped) {
            if (!exit_open) { failure="exit_before_play"; break; }
            uint64_t exited=o->exit_ms;
            play_publish_exit(o,name,rec_emit,exited);
            uint64_t drain=exited+2000;
            do {
                play_ledger(after);
                if (!memcmp(before,after,sizeof(before))) break;
                if (g_ticks>=drain) break;
                task_sleep_ms(1);
            } while (true);
            play_ledger_publish(name,"exit","post",after);
            title_segment_record("exit","end");
            pass=!o->failed && o->end_ms-o->begin_ms>=config.duration_ms &&
                !o->exit_reason && o->exit_code==config.exit_code && !memcmp(before,after,sizeof(before));
            failure=o->failed ? "observer_overflow_or_measurement" : o->exit_reason ? "forced_exit" :
                o->exit_code!=config.exit_code ? "exit_code" : "resource_ledger";
            break;
        }
        task_sleep_ms(1);
    }
cleanup:
    o->armed=false;
    native_reports.active=false;
    if (server) {
        struct ciuki_proc_record *children=desktop_probe_storage->snapshots[10];
        unsigned n=proc_list_snapshot(children,CIUKI_PROCESS_MAX,0);
        for (unsigned i=0; i<n; i++) if (children[i].ppid==server->pid) desktop_remove(server,proc_find(children[i].pid));
        desktop_remove(owner,server);
    }
    if (owner) { proc_stop(owner,0,0); proc_collect(); }
finished:
    if (vfs_flush_drive(&title_obs.table,2) && pass) { pass=false; failure="final_flush"; }
    vfs_table_destroy(&title_obs.table);
    if (pass) rec_emit(name,"END","status=PASS");
    else rec_emit(name,"END","status=FAIL reason=%s",failure);
    return pass ? 0 : 1;
}
