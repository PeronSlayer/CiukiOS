/* SPDX-License-Identifier: MIT
 * Verified Mesa packet shapes use the qualified owner's existing bounded
 * FIFO/event path. The bus is mocked; no silicon timing is inferred. */
#include "savage2d_fixture.inc"
static unsigned emitted;
static void mesa_write(void *ctx,uint32_t offset,uint32_t value)
{
    struct model *p=ctx;
    if(offset<SAVAGE_BCI || offset>=SAVAGE_BCI+128) { model_write(ctx,offset,value);return; }
    emitted++;
    if((value&0xffff0000u)==0x98000000u) p->reg[SAVAGE_EVENT_STATUS/4]=value&65535u;
}
int main(void)
{
    prepare(32);struct savage2d *s=&test_engine;s->io.write32=mesa_write;
    uint32_t words[64]={0x9603001e,0,0,0,0x800300c8};
    unsigned n=26; /* SET_REG + 3 vertices with seven words each. */
    const uint32_t tail[]={0x4bcc8c00,0,0,0,0,0,0x960400e2,0x1000,0x10000280,0x2000,0x10000280,0x4bcc0900,0,0,0x01e00280,0xc0030000,0x40000000};
    memcpy(words+n,tail,sizeof(tail));n+=sizeof(tail)/4;
    unsigned consumed=99;
    CHECK(savage2d_drm_stream(s,words,n,&consumed)==-EOPNOTSUPP && !consumed && !emitted);
    s->render3d_qualified=true;
    words[n++]=0x12345678;
    CHECK(savage2d_drm_stream(s,words,n,&consumed)==-EINVAL && !consumed && !emitted);
    n--;
    CHECK(!savage2d_drm_stream(s,words,n,&consumed) && consumed==n && emitted==n+2);
    CHECK(!s->event_pending && s->cpu_safe && !s->quarantined);
    unsigned before=emitted;
    CHECK(savage2d_drm_stream(s,words,n-3,&consumed)==-EINVAL && !consumed && emitted==before);
    finish();
    puts("Mesa owner FIFO: qualification gate, state/triangle/clear/private swap, event completion and invalid-tail no-write PASS");
}
