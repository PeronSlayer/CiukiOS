/* SPDX-License-Identifier: MIT
 * Included by desktop.c. The media worker owns disk queries; call 76 is a
 * bounded ledger/console snapshot with no device I/O or allocation. */
static void lowres_service(struct desktop *d)
{
#ifdef __i386__
    if (!d->shell || d->sh.gate) return;
    struct lr_state *s=&d->sh.lowres;
    /* fx-accellost: desktop.c watchdog labels for each call below. */
    if (!s->next_disk_ns || d->now_ns>=s->next_disk_ns) {
        desktop_wait("lowres-disk");
        if (!media_lock()) {
            media_worker.lowres_request=1; media_worker.rescan=1;
            pthread_mutex_unlock(&media_worker.lock);
            (void)media_read(d);
            s->next_disk_ns=d->now_ns+10000000000ull;
        }
    }
    desktop_wait("lowres-media");
    if (!media_lock()) {
        if (media_worker.lowres_ready) {
            for (unsigned i=2;i<26;i++) {
                const struct lr_disk_sample *v=&media_worker.lowres_spaces[i];
                lr_disk_sample(s,i,v->generation,v->fixed,v->valid,v->capacity,v->available);
            }
            media_worker.lowres_ready=0;
        }
        pthread_mutex_unlock(&media_worker.lock);
    }
    if (s->next_memory_ns && d->now_ns<s->next_memory_ns) return;
    s->next_memory_ns=d->now_ns+2000000000ull;
    desktop_wait("lowres-memory");
    {
        struct ciuki_resource_status sample={.version=CIUKI_RESOURCE_STATUS_VERSION,.size=sizeof(sample)};
        int result=(int32_t)CU_CALL(DEVICES,CU_PTR(&sample),sizeof(sample),0,0,0,0);
        if (result) { s->memory.interactive=0; return; }
        lr_memory_sample(s,&sample);
    }
    if (s->memory_pending && s->memory.interactive && !s->memory.fullscreen &&
        !d->v3_lease_state && !d->sh.notification.active) {
        /* Fixed storage; no allocation while the machine is under pressure. */
        static struct {
            struct ciuki_proc_system system;
            struct ciuki_proc_record records[CIUKI_PROCESS_MAX];
        } list;
        desktop_wait("lowres-processes");
        int n=ciuki_proc_list(&list,sizeof(list));
        s->largest_count=0;
        if (n>=0 && (unsigned)n<=CIUKI_PROCESS_MAX && list.system.version==CIUKI_PROC_VERSION &&
            list.system.size==sizeof(list.system)) {
            for (int i=0;i<n;i++) {
                int visible_program=0;
                for (unsigned k=0;k<DESK_CLIENTS;k++) if (d->clients[k].window && !d->clients[k].internal &&
                    d->clients[k].pid==list.records[i].pid) visible_program=1;
                if (!visible_program) list.records[i].state=CIUKI_PROC_ZOMBIE;
            }
            lr_largest(s,list.records,(unsigned)n);
        }
    }
    desktop_wait("lowres-present");
    desk_shell_lowres_present(d);
#else
    (void)d;
#endif
}
