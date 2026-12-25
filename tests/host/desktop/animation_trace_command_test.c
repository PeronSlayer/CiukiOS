/* SPDX-License-Identifier: MIT */
#define main update_main
#include "../../../apps/update/update_main.c"
#undef main
#include <assert.h>
const struct lgn_client_sys lgn_client_ciuki={0};
static unsigned calls, closes, value, mode;
void lgn_client_init(struct lgn_client *link, const struct lgn_client_sys *sys, uint32_t service, uint32_t role)
{
    assert(sys==&lgn_client_ciuki && service==CIUKI_SECURITY_SERVICE_DESKTOP && role==CIUKI_SECURITY_ROLE_DESKTOP);
    memset(link,0,sizeof(*link));
}
void lgn_client_close(struct lgn_client *link) { (void)link; closes++; }
int lgn_client_call(struct lgn_client *link, uint32_t op, uint64_t generation, const void *body, size_t n,
                    void *out, size_t cap, size_t *used, int *status, unsigned timeout)
{
    (void)link; calls++;
    const struct desk_bridge_request *q=body;
    assert(op==DESK_BRIDGE_ANIMATION_TRACE && !generation && n==sizeof(*q) && cap==sizeof(struct desk_bridge_reply));
    assert(q->magic==DESK_BRIDGE_MAGIC && q->version==DESK_BRIDGE_VERSION && q->serial==1);
    assert(q->values[0]==value && timeout==DESK_BRIDGE_TIMEOUT_MS);
    assert(!q->values[1] && !q->values[2] && !q->values[3] && !q->program[0] && !q->argument[0]);
    struct desk_bridge_reply *r=out;
    *r=(struct desk_bridge_reply){.magic=q->magic,.version=q->version,.op=op,.serial=q->serial};
    *used=cap; *status=0;
    if (mode==1) return -EACCES;
    if (mode==2) *status=-EPERM;
    if (mode==3) r->result=-EBUSY;
    if (mode==4) (*used)--;
    if (mode==5) r->magic++;
    if (mode==6) r->version++;
    if (mode==7) r->serial++;
    return 0;
}
int ciuki_update(struct ciuki_update_job *q) { (void)q; return -1; }
int ciuki_update_cache(struct ciuki_update_cache *q) { (void)q; return -1; }   /* fx-updatedist repair */
int ciuki_system_setting_set(unsigned setting, const char *text, size_t length)
{ (void)setting; (void)text; (void)length; return -1; }
int main(void)
{
    char *bad[]={"", "trace=", "trace=-1", "trace=+1", "trace=257", "trace=9999999999999999", "trace=1x", "x=1"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(desktop_trace(1,&bad[i])==2);
    assert(desktop_trace(0,NULL)==2 && !calls && !closes);
    char *zero="trace=0", *max="trace=256";
    assert(!desktop_trace(1,&zero)); value=256; assert(!desktop_trace(1,&max));
    for (mode=1;mode<=7;mode++) assert(desktop_trace(1,&max)==1);
    assert(calls==9 && closes==9);
    puts("PASS SSH desktop trace command: strict bounds, live same-user bridge, refusals and reply identity");
    return 0;
}
