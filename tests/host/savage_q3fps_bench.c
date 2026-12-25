/* Production verifier + production FIFO owner replay. No raster timing claim.
 * Input contains pointer-free CIUKI_DRM_CONTROL records, never executable code.
 * SPDX-License-Identifier: MIT */
#include "savage2d_fixture.inc"
#include <time.h>
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../third_party/linux-savage-drm/savage_drm.h"

static uint32_t status_page[1024];
static uint64_t payload_hash, payload_words, status_reads, bulk_calls;
static uint64_t cpu_ns(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t));
    return (uint64_t)t.tv_sec*1000000000u+t.tv_nsec;
}
static uint32_t ready_read(void *ctx,uint32_t reg)
{
    (void)ctx; status_reads++;
    return reg==SAVAGE_EVENT_STATUS ? test_engine.event_tag : 0x00e00000u;
}
static void bulk_write(void *ctx,const uint32_t *p,unsigned n)
{ bulk_calls++; hw_write_bci(ctx,p,n); }
static uint64_t audit_hash;
static void audit_word(void *ctx,uint32_t offset,uint32_t value)
{
    hw_write(ctx,offset,value);
    assert(*(volatile uint32_t *)(registers+offset)==value);
    audit_hash=(audit_hash^offset)*1099511628211ull;
    audit_hash=(audit_hash^value)*1099511628211ull;
}
static void audit_bulk(void *ctx,const uint32_t *p,unsigned n)
{
    assert(n && n<=DMA_PAGE_WORDS && n<=fifo_free);
    hw_write_bci(ctx,p,n);
    for (unsigned i=0;i<n;i++) {
        uint32_t offset=SAVAGE_BCI+i*4;
        assert(*(volatile uint32_t *)(registers+offset)==p[i]);
        audit_hash=(audit_hash^offset)*1099511628211ull;
        audit_hash=(audit_hash^p[i])*1099511628211ull;
    }
}
static void bulk_equivalence(void)
{
    static uint32_t p[35000];
    for (unsigned i=0;i<ARRAY_SIZE(p);i++) p[i]=i*12347u+17;
    struct savage2d *s=&test_engine;
    s->io.write32=audit_word;
    for (unsigned shadow=0;shadow<2;shadow++) {
        uint64_t hash=0,reads=0;
        s->shadow_on=shadow!=0;
        for (unsigned bulk=0;bulk<2;bulk++) {
            fifo_free=0; fifo_busy=false; status_reads=s->shadow_reads=0;
            audit_hash=14695981039346656037ull;
            s->io.write_bci=bulk ? audit_bulk : NULL;
            struct bci_budget budget={.untimed=true,.deadline=UINT64_MAX};
            assert(!fifo_send_budget(s,p,ARRAY_SIZE(p),&budget));
            uint64_t r=shadow ? s->shadow_reads : status_reads;
            assert(r==(shadow ? 35u : 2u)); /* known credit, no per-word poll */
            if (!bulk) { hash=audit_hash; reads=r; }
            else assert(hash==audit_hash && reads==r);
        }
    }
    s->io.write32=hw_write; fifo_free=0; fifo_busy=false;
    status_reads=s->shadow_reads=0;
    puts("Q3FPS_FIFO_EQUIVALENCE words=35000 mmio_reads=2 shadow_reads=35 identical_offsets_values=1 credit_bound=1");
}
static void *bench_alloc(void *ctx,size_t n) { (void)ctx; return malloc(n); }
static void bench_free(void *ctx,void *p) { (void)ctx; free(p); }
static int feed(void *ctx,const uint32_t *p,unsigned n,bool last)
{
    (void)ctx;
    for (unsigned i=0;i<n;i++) { payload_hash=(payload_hash^p[i])*1099511628211ull; payload_words++; }
    unsigned done=0;
    int e=last ? savage2d_drm_queue(&test_engine,p,n,&done,false) :
                 savage2d_drm_queue_more(&test_engine,p,n,&done,false);
    assert(e || done==n);
    /* A sink accepting words immediately, not a model of GPU execution. */
    status_page[1]=test_engine.event_tag;
    return e;
}
static int feed_last(void *ctx,const uint32_t *p,unsigned n) { return feed(ctx,p,n,true); }
static int feed_more(void *ctx,const uint32_t *p,unsigned n) { return feed(ctx,p,n,false); }
struct record { uint32_t command,flags,bytes,end_frame; unsigned char *data; };
static void read_exact(FILE *f,void *p,size_t n) { assert(fread(p,1,n,f)==n); }
#ifndef Q3FPS_MAIN
#define Q3FPS_MAIN main
#endif
int Q3FPS_MAIN(int argc,char **argv)
{
    assert(argc==4);
    unsigned loops=(unsigned)strtoul(argv[3],NULL,10); assert(loops && loops<=10000);
    FILE *f=fopen(argv[1],"rb"); assert(f);
    char magic[8]; read_exact(f,magic,8); assert(!memcmp(magic,"CQ3F0001",8));
    struct mesa_drm_config c; read_exact(f,&c,sizeof(c));
    uint32_t count; read_exact(f,&count,4); assert(count && count<=65536);
    struct record *records=calloc(count,sizeof(*records)); assert(records);
    unsigned frames=0; size_t total=0;
    for (unsigned i=0;i<count;i++) {
        struct record *r=&records[i]; read_exact(f,r,16);
        /* Frame CPU here is command staging/verification and PIO. Event
         * waits, uploads and hardware raster time belong to the trial. */
        assert(r->command==DRM_SAVAGE_BCI_CMDBUF && !r->flags);
        assert(r->end_frame<=1 && r->bytes<=1024*1024 && total+r->bytes<=64*1024*1024);
        total+=r->bytes; frames+=r->end_frame;
        r->data=malloc(r->bytes ? r->bytes : 1); assert(r->data); read_exact(f,r->data,r->bytes);
    }
    assert(frames && records[count-1].end_frame && fgetc(f)==EOF); fclose(f);
    prepare(32);
    registers=calloc(1,SAVAGE_MMIO_BYTES); assert(registers);
    struct savage2d *s=&test_engine;
    s->io.read32=ready_read; s->io.write32=hw_write;
    bool bulk=!strcmp(argv[2],"bulk"); assert(bulk || !strcmp(argv[2],"word"));
    s->io.write_bci=bulk ? bulk_write : NULL;
    bool shadow=getenv("Q3FPS_SHADOW")!=NULL;
    s->render3d_qualified=true; s->cob_entries=SAVAGE_COB_BYTES/4;
    s->shadow_on=shadow; s->shadow=status_page; s->shadow_hi=s->cob_entries+32-2560;
    bulk_equivalence();
    s->shadow_on=shadow; s->io.write_bci=bulk ? bulk_write : NULL;
    const struct mesa_drm_host host={.alloc=bench_alloc,.free=bench_free,.submit=feed_last,.submit_more=feed_more};
    struct mesa_drm *drm=mesa_drm_create(&host,&c); assert(drm && !mesa_drm_start(drm));
    payload_hash=14695981039346656037ull;
    uint64_t start=cpu_ns(); unsigned rejected=0;
    for (unsigned run=0;run<loops;run++) for (unsigned i=0;i<count;i++) {
        struct record *r=&records[i]; uint32_t event=0;
        int e=mesa_drm_wire_control(drm,r->command,r->flags,r->data,r->bytes,&event);
        if (e) { rejected++; fprintf(stderr,"replay refused record=%u error=%d\n",i,e); }
        assert(!e);
    }
    uint64_t elapsed=cpu_ns()-start;
    struct mesa_drm_stats stats; mesa_drm_get_stats(drm,&stats);
    printf("Q3FPS_REPLAY mode=%s shadow=%u frames=%u cpu_ns_per_frame=%.1f words=%llu hash=%016llx status_reads=%llu shadow_reads=%llu bulk_calls=%llu copied_bytes=%llu recopied_bytes=%llu vertex_checks=%llu rejected=%u\n",
        argv[2],shadow,frames*loops,(double)elapsed/(frames*loops),
        (unsigned long long)payload_words,(unsigned long long)payload_hash,(unsigned long long)status_reads,
        (unsigned long long)s->shadow_reads,(unsigned long long)bulk_calls,
        (unsigned long long)stats.copied_bytes,(unsigned long long)stats.recopied_bytes,
        (unsigned long long)stats.vertex_checks,rejected);
    mesa_drm_destroy(drm); free((void *)registers); registers=NULL;
    /* No drawing happened; the original framebuffer guards remain intact. */
    finish();
    for (unsigned i=0;i<count;i++) free(records[i].data);
    free(records);
    assert(!failures); return 0;
}
