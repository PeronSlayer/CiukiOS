/* fx-mouseaccel: logon read and durable SPI/Control Panel writes. No registry
 * I/O on the frame thread. A write during the logon read wins; session-only
 * SPI settings never overwrite HKCU. SPDX-License-Identifier: MIT */
#include "mouse_settings.h"
static struct {
    struct cp_job job;
    uint32_t sent[4], found[4], last[4], baseline[4];
    unsigned present, mask;
    int logon, reading, read_error, write_error, valid;
    uint64_t retry_ns;
} mouse_registry;
static unsigned mouse_input_key(unsigned i)
{ return i<3 ? DESK_INPUT_MOUSE_THRESHOLD1+i : DESK_INPUT_MOUSE_SPEED; }
static void mouse_registry_work(void *unused)
{
    (void)unused; desk_worker_role("mouse-registry");
    mouse_registry.read_error=mouse_registry.reading ?
        desk_mouse_registry_read(desk_w32_exchange,mouse_registry.found,&mouse_registry.present) : 0;
    mouse_registry.write_error=mouse_registry.mask ?
        desk_mouse_registry_write(desk_w32_exchange,mouse_registry.sent,mouse_registry.mask) : 0;
}
static void mouse_registry_service_for(struct desktop *d,int draining)
{
    if(cp_job_ready(&mouse_registry.job)) {
        cp_job_finish(&mouse_registry.job);
        if(mouse_registry.reading && !mouse_registry.read_error) {
            mouse_registry.logon=0; mouse_registry.valid=1;
            for(unsigned i=0;i<4;i++) {
                unsigned key=mouse_input_key(i); int *v=cfg_input_field(&d->sh.cfg,key);
                uint64_t bit=UINT64_C(1)<<(key-1);
                if((mouse_registry.present&(1u<<i)) && !(d->mouse_registry_dirty&(1u<<i))) {
                    if(d->input_volatile_mask&bit) {
                        if(d->input_saved[key-1]==mouse_registry.baseline[i]) {
                            d->input_saved[key-1]=mouse_registry.found[i]; d->sh.want_save=1;
                        }
                    } else if((uint32_t)*v==mouse_registry.baseline[i] && (uint32_t)*v!=mouse_registry.found[i]) {
                        *v=(int)mouse_registry.found[i]; d->sh.want_save=1;
                    }
                }
                mouse_registry.last[i]=(mouse_registry.present&(1u<<i)) ? mouse_registry.found[i] : UINT32_MAX;
            }
            desk_preferences_changed(d);
        }
        /* Never mirror an unread hive after an outage: its saved values may
         * differ from desktop.cfg. Retry the import before any writes. */
        if(!mouse_registry.write_error && mouse_registry.mask) {
            for(unsigned i=0;i<4;i++) if(mouse_registry.mask&(1u<<i)) mouse_registry.last[i]=mouse_registry.sent[i];
            mouse_registry.valid=1;
        }
        if(mouse_registry.read_error || mouse_registry.write_error) mouse_registry.retry_ns=d->now_ns+2000000000ull;
    }
    if(mouse_registry.job.started || !desk_w32_exchange || !d->shell || (!draining && (d->sh.gate || d->power.state)) ||
       d->now_ns<mouse_registry.retry_ns) return;
    mouse_registry.retry_ns=0;
    mouse_registry.reading=mouse_registry.logon; mouse_registry.mask=0;
    for(unsigned i=0;i<4;i++) {
        unsigned key=mouse_input_key(i);
        uint32_t value=(d->input_volatile_mask&(UINT64_C(1)<<(key-1))) ?
            d->input_saved[key-1] : (uint32_t)*cfg_input_field(&d->sh.cfg,key);
        mouse_registry.sent[i]=value;
        if(!mouse_registry.valid || value!=mouse_registry.last[i]) mouse_registry.mask|=1u<<i;
    }
    if(mouse_registry.reading) mouse_registry.mask=0;
    if(!mouse_registry.reading && !mouse_registry.mask) return;
    if(cp_job_start(&mouse_registry.job,mouse_registry_work,NULL,d->wake,d->wake_ctx))
        mouse_registry.retry_ns=d->now_ns+2000000000ull;
}
static void mouse_registry_service(struct desktop *d)
{ mouse_registry_service_for(d,0); }
/* The existing session-flush retry/Cancel/Force policy bounds this drain.
 * Complete the user's writes before flushing or changing that user's hive. */
static int mouse_registry_drain(struct desktop *d)
{
    if(!desk_w32_exchange || !d->shell) return 0;
    mouse_registry_service_for(d,1);
    if(mouse_registry.job.started || mouse_registry.logon || !mouse_registry.valid) return -EAGAIN;
    for(unsigned i=0;i<4;i++) {
        unsigned key=mouse_input_key(i);
        uint32_t value=(d->input_volatile_mask&(UINT64_C(1)<<(key-1))) ?
            d->input_saved[key-1] : (uint32_t)*cfg_input_field(&d->sh.cfg,key);
        if(value!=mouse_registry.last[i]) return -EAGAIN;
    }
    return 0;
}
static void mouse_registry_logon(struct desktop *d)
{
    d->mouse_registry_dirty=0;
    mouse_registry.logon=1; mouse_registry.valid=0; mouse_registry.retry_ns=0;
    for(unsigned i=0;i<4;i++) mouse_registry.baseline[i]=(uint32_t)*cfg_input_field(&d->sh.cfg,mouse_input_key(i));
}
static uint64_t mouse_registry_deadline(const struct desktop *d)
{
    return !mouse_registry.job.started && desk_w32_exchange && d->shell && !d->sh.gate && !d->power.state &&
           mouse_registry.retry_ns ? mouse_registry.retry_ns : UINT64_MAX;
}
