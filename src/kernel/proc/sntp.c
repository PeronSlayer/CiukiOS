/* Nonblocking Internet Time control; storage/RTC belong to this worker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/clock.h>
#include <ciuki/systime.h>
#include <ciuki/sntp.h>
#include <ciuki/security_device.h>
extern int sntp_store_read(char *, size_t, size_t *);
extern int sntp_store_write(const char *, size_t);
static struct task *service;
static bool loaded, settings_pending;
static struct ciuki_sntp wanted;
int64_t sntp_utc_ms(void)
{
    struct ciuki_timespec t;
    if (file_clock_now(CLOCK_REALTIME, 0, &t)) return 0;
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
int sntp_call(struct process *p, struct ciuki_sntp *q)
{
    if (q->version != CIUKI_SNTP_VERSION || q->size != sizeof(*q) || q->operation > CIUKI_SNTP_UPDATE) return -EINVAL;
    uint32_t op = q->operation;
    bool admin = security_device_admin(p);
    if (op != CIUKI_SNTP_GET && !admin) return -EPERM;
    uint32_t f = irq_save();
    if (op != CIUKI_SNTP_GET && (!loaded || !service)) { irq_restore(f); return -EAGAIN; }
    if (op != CIUKI_SNTP_GET && settings_pending) { irq_restore(f); return -EBUSY; }
    if (op == CIUKI_SNTP_SET) {
        if ((q->flags & ~CIUKI_SNTP_ENABLED) || !sntp_server_valid(q->server)) { irq_restore(f); return -EINVAL; }
        wanted = *q; settings_pending = true;
    }
    bool pending = settings_pending;
    irq_restore(f);
    if (op == CIUKI_SNTP_UPDATE) {
        int e = sntp_transport_update(); if (e) return e;
    }
    sntp_transport_snapshot(q); q->operation = op;
    if (admin) q->flags |= CIUKI_SNTP_AUTHORITY;
    if (pending) q->flags |= CIUKI_SNTP_PENDING;
    return 0;
}
static void service_step(void)
{
    uint32_t f = irq_save(); bool pending = settings_pending;
    struct ciuki_sntp q = wanted; irq_restore(f);
    int64_t offset;
    if (sntp_transport_sample(&offset)) {
        int e = timezone_discipline(offset);
        sntp_transport_complete(e ? CIUKI_SNTP_IO : offset >= -1000 && offset <= 1000 ? CIUKI_SNTP_SLEW : CIUKI_SNTP_STEP,
                                e, e ? 0 : sntp_utc_ms()/1000);
    }
    if (pending) {
        char text[160];
        int n = ksnprintf(text,sizeof(text),"version=1\nenabled=%u\nserver=%s\n",!!(q.flags & CIUKI_SNTP_ENABLED),q.server);
        int e = n <= 0 || (size_t)n >= sizeof(text) ? -EINVAL : sntp_store_write(text,(size_t)n);
        if (!e) sntp_transport_configure(q.server,!!(q.flags & CIUKI_SNTP_ENABLED));
        else sntp_transport_complete(CIUKI_SNTP_IO,e,0);
        f = irq_save(); settings_pending = false; irq_restore(f);
    }
}
static void service_load(void)
{
    char text[161] = {0}, server[128] = "pool.ntp.org"; size_t n = 0;
    bool on = true;
    int e = sntp_store_read(text,sizeof(text)-1,&n);
    if (!e) (void)sntp_config_parse(text,n,server,&on);
    sntp_transport_configure(server,on);
    uint32_t f = irq_save(); loaded = true; irq_restore(f);
}
static void service_main(void *unused)
{
    (void)unused; service_load();
    for (;;) { service_step(); task_sleep_ms(250); }
}
void sntp_service_start(void)
{
    if (service) return;
    service = task_create_kernel("internet-time",service_main,0,P_NORMAL);
    if (service) task_start(service);
    else klog("[time] sntp server=pool.ntp.org offset_ms=0 result=unavailable");
}
