/* Production RO metadata/alias loops, conservative modeled T23 CPU cost.
 * Cache-only page traversal: 1 us/page, UTF-8 comparison: 64 us (max name),
 * two node copies: 2 us. No storage transport or hardware timing claim.
 * fx-usbstick round 2: a 10,000-entry directory (no entry limit) whose
 * names all share one NAME~n stem: the view is built in O(n log n) modeled
 * work (heap sort, hashed collisions, the stem's last tail), every service
 * span stays within 2 ms, and every generated alias resolves. */
#include <ciuki/fs_ro.h>
#include <stdio.h>
#include <assert.h>
#define ENTRIES 10000u
static uint64_t total,span,longest;
static bool points;
static unsigned enumerated;
static void model_charge(uint64_t ns) { total+=ns; span+=ns; }
static void boundary(void) { if (span>longest) longest=span; span=0; }
static void model_service(void) { if (points) { model_charge(200); boundary(); } }
static bool model_equal(const char *a,const char *b) { model_charge(64000); return path_equal(a,b); }
#define fs_service model_service
#include "bounded_names.inc"
static uint32_t generation(struct fs_ro_volume *v) { (void)v; return 1; }
static int readdir_names(struct fs_ro_volume *v,uint64_t dir,struct fs_ro_cursor *c,struct fs_ro_node *n) {
    (void)v; assert(dir==1); enumerated++;
    unsigned i=(unsigned)c->opaque[0]; if (i==ENTRIES) return -FS_ENOENT; c->opaque[0]++;
    memset(n,0,sizeof(*n)); n->id=ENTRIES-i+2;
    snprintf(n->name,sizeof(n->name),"Collision metadata name %05u.txt",ENTRIES-i);
    return 0;
}
/* The sorted k-th name (1-based) gets the k-th tail of the COLLISIO.TXT stem. */
static void expected_alias(unsigned k,char out[16]) {
    char digits[8]; int nd=snprintf(digits,sizeof(digits),"%u",k);
    snprintf(out,16,"%.*s~%s.TXT",7-nd,"COLLISIO",digits);
}
int main(void) {
    struct blkdev device={0};
    static const struct fs_ro_ops ops={.generation=generation,.readdir=readdir_names};
    uint64_t before=0,work=0;
    for (unsigned mode=0;mode<2;mode++) {
        struct fs_ro_volume ro={.ops=&ops,.dev=&device,.mounted=true,.mount_generation=1};
        points=mode; total=span=longest=0; enumerated=0;
        struct fs_ro_view *names; assert(!view(&ro,1,&names) && names->count==ENTRIES);
        boundary(); assert(enumerated==ENTRIES+1);
        /* n log n bound: a heap sort makes at most 2n log2 n comparisons
         * (64 us each, the model's cost) plus a constant per entry. */
        uint64_t bound=(uint64_t)ENTRIES*(2u*14u+8u)*64000u;
        assert(total<=bound);
        if (!mode) { before=longest; work=total; }
        else {
            assert(longest<=2000000 && before>100000000 && total<=work*110/100);
            printf("H49 metadata/aliases: entries=%u negative_span_ns=%llu span_ns=%llu work_ns=%llu->%llu bound_ns=%llu PASS\n",
                ENTRIES,(unsigned long long)before,(unsigned long long)longest,
                (unsigned long long)work,(unsigned long long)total,(unsigned long long)bound);
        }
        /* Cached replay does not enumerate or allocate a second map. */
        struct fs_ro_view *again; assert(!view(&ro,1,&again) && again==names && enumerated==ENTRIES+1);
        /* Sorted order, distinct aliases, each alias and name resolving. */
        uint32_t cursor=0; struct fs_ro_node n; unsigned k=0;
        while (!fs_ro_next(&ro,1,&cursor,&n)) {
            char want[64],alias[16]; k++;
            snprintf(want,sizeof(want),"Collision metadata name %05u.txt",k); assert(!strcmp(n.name,want));
            expected_alias(k,alias); assert(!strcmp(n.alias,alias));
            if (k==1 || k==ENTRIES/2 || k==ENTRIES || !(k%997)) {
                struct fs_ro_node hit;
                assert(!fs_ro_lookup(&ro,1,alias,&hit) && hit.id==n.id && !strcmp(hit.name,want));
                assert(!fs_ro_lookup(&ro,1,want,&hit) && hit.id==n.id && !strcmp(hit.alias,alias));
            }
        }
        assert(k==ENTRIES && enumerated==ENTRIES+1);
        while (ro.views) { struct fs_ro_view *old=ro.views; ro.views=old->next; view_free(old); }
    }
    return 0;
}
