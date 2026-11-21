/* H0 costs over the production loader and host services. No PE execution.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "adapter/linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "startup cost line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
void w32_stub_vm_teardown(void); /* services/ciuki_stub.c */
unsigned w32_stub_vm_mapped(void);
static struct w32_services original;
static unsigned protects, pages, opens, maps, attaches;
static uint64_t protect_ns, open_ns, map_ns, attach_ns;
static uint64_t parse_ns, copy_ns, validate_ns, relocate_ns;
static uint64_t now(void) {
    struct timespec t;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &t));
    return (uint64_t)t.tv_sec * 1000000000u + t.tv_nsec;
}
/* Link wrappers time actual production PE work, separately from the host
 * service's VA allocation. No alternate PE algorithm is used by the probe. */
extern int __real_w32_pe_parse(struct w32_pe *, const void *, ULONG, struct w32_error *);
int __wrap_w32_pe_parse(struct w32_pe *p,const void *bytes,ULONG n,struct w32_error *e) {
    uint64_t start=now();int ok=__real_w32_pe_parse(p,bytes,n,e);
    parse_ns+=now()-start;return ok;
}
extern int __real_w32_pe_copy_image(struct w32_pe *, void *);
int __wrap_w32_pe_copy_image(struct w32_pe *p,void *image) {
    uint64_t start=now();int ok=__real_w32_pe_copy_image(p,image);
    copy_ns+=now()-start;return ok;
}
extern int __real_w32_pe_validate(struct w32_pe *);
int __wrap_w32_pe_validate(struct w32_pe *p) {
    uint64_t start=now();int ok=__real_w32_pe_validate(p);
    validate_ns+=now()-start;return ok;
}
extern int __real_w32_pe_relocate(struct w32_pe *, ULONG);
int __wrap_w32_pe_relocate(struct w32_pe *p,ULONG base) {
    uint64_t start=now();int ok=__real_w32_pe_relocate(p,base);
    relocate_ns+=now()-start;return ok;
}
static int protect(void *o, void *p, ULONG n, ULONG mode) {
    uint64_t start = now();
    int ok = original.protect(o, p, n, mode);
    protect_ns += now() - start;
    protects++;
    pages += n / 4096;
    return ok;
}
static int open_image(void *o, const char *path, struct w32_file *f) {
    uint64_t start = now();
    int ok = original.open(o, path, f);
    open_ns += now() - start;
    opens++;
    return ok;
}
static void *map_image(void *o, ULONG at, ULONG n, int exact) {
    uint64_t start = now();
    void *p = original.map(o, at, n, exact);
    map_ns += now() - start;
    maps++;
    return p;
}
static int attach(void *o, void *proc, void *module, ULONG reason, int dll) {
    (void)o; (void)proc; (void)module;
    uint64_t start = now();
    if (reason == 1 && dll) attaches++;
    /* Callback observation only: actual DLL code is not executed in H0. */
    attach_ns += now() - start;
    return 1;
}
static unsigned observed[2048], calls, fail_call;
static uint8_t *image;
static int observe(void *o, void *p, ULONG n, ULONG mode) {
    (void)o;
    ULONG off = (uint8_t *)p - image;
    CHECK(!(off & 4095) && n && !(n & 4095) && off + n <= sizeof(observed) / sizeof(*observed) * 4096);
    calls++;
    if (calls == fail_call) return 0;
    for (ULONG at = off / 4096; at < (off + n) / 4096; at++) {
        CHECK(observed[at] == 99);
        observed[at] = mode;
    }
    return 1;
}
static void protection_oracle(void) {
    /* Low-alignment sections share header/end pages; zero spans do not
     * contribute. Deliberately unsorted sections and an unaligned image end. */
    struct w32_pe p = {0};
    struct w32_error error = {0};
    p.error = &error;
    p.size = 0x9001; p.headers = 0x600; p.section_count = 4;
    p.sections[0] = (struct w32_section){.rva=0x1800,.span=0x2000,.flags=0xc0000000};
    p.sections[1] = (struct w32_section){.rva=0x600,.span=0x1200,.flags=0x60000000};
    p.sections[2] = (struct w32_section){.rva=0x7000,.span=0x2001,.flags=0x40000000};
    p.sections[3] = (struct w32_section){.rva=0x5000,.span=0,.flags=0xe0000000};
    image = calloc(1, 0xa000); CHECK(image); p.image = image;
    struct w32_services s = {.protect=observe};
    const unsigned expected[] = {5,7,3,3,0,0,0,1,1,1};
    for (unsigned i=0;i<2048;i++) observed[i]=99;
    calls=0; fail_call=0;
    CHECK(w32_pe_protect(&p,&s));
    for (unsigned i=0;i<10;i++) CHECK(observed[i]==expected[i]);
    CHECK(calls==5);
    for (unsigned fail=1;fail<=5;fail++) {
        for (unsigned i=0;i<2048;i++) observed[i]=99;
        calls=0;fail_call=fail;error.reason=0;
        CHECK(!w32_pe_protect(&p,&s) && calls==fail);
        CHECK(!w32_strcmp(error.reason,"image-protect-failed"));
    }
    free(image);
    puts("PASS page oracle shared headers sections gaps tail and every run failure");
}
int host_main(int argc, char **argv) {
    if (argc==2 && !w32_strcmp(argv[1],"oracle")) { protection_oracle(); return 0; }
    CHECK(argc==3);
    original=host.services;
    host.services.protect=protect;host.services.open=open_image;host.services.map=map_image;host.services.invoke=attach;
    struct w32_loader loader;
    w32_ldr_init(&loader,&host.services,&host.peb);
    w32_copy_string(loader.exe_directory,sizeof(loader.exe_directory),argv[2]);
    CHECK(w32_ldr_thread_attach(&loader,&host.teb));
    struct w32_module *m;
    uint64_t start=now();
    CHECK(!w32_ldr_start_process(&loader,argv[1],&m));
    uint64_t total=now()-start;
    /* fx-q3cpu: the process heap's regions (Wine 10.0 heap over the stub
     * transport) come through the same services map; maps counts images. */
    unsigned heap_regions=w32_stub_vm_mapped();
    CHECK(maps>=heap_regions);
    printf("COST total_ns=%llu open_ns=%llu map_ns=%llu protect_ns=%llu attach_ns=%llu protects=%u pages=%u opens=%u maps=%u attaches=%u modules=%u heap_regions=%u\n",
           (unsigned long long)total,(unsigned long long)open_ns,(unsigned long long)map_ns,
           (unsigned long long)protect_ns,(unsigned long long)attach_ns,protects,pages,opens,maps-heap_regions,attaches,loader.module_count,heap_regions);
    printf("PE_COST parse_ns=%llu copy_ns=%llu validate_ns=%llu relocate_ns=%llu\n",
           (unsigned long long)parse_ns,(unsigned long long)copy_ns,
           (unsigned long long)validate_ns,(unsigned long long)relocate_ns);
    w32_ldr_shutdown(&loader);
    /* fx-q3cpu: Wine 10.0's heap never destroys the main process heap; its
     * regions go back at process exit (the stub transport's teardown). */
    if (host.peb.ProcessHeap) CHECK(RtlDestroyHeap(host.peb.ProcessHeap) == host.peb.ProcessHeap);
    w32_stub_vm_teardown();
    CHECK(!host.allocations && !host.mappings);
    return 0;
}
