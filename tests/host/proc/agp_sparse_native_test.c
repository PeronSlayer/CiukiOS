/* fx-i740 round 6: the native sparse AGP image of sdk/mesa/device.c
 * (cm_driver.agp_sparse, the i740's family) on CiukiOS's own address space.
 * device.c is compiled unchanged for the host with its mmap/mprotect/munmap
 * renamed to the shims below, which ask the production proc/uaddr.c
 * (ua_mmap, ua_mprotect, ua_munmap on a fixture address space, proc_test.c)
 * first and return its answer; Linux only backs the bytes. Checked: the heap
 * is one PROT_NONE reservation without backing (execution-abi F2), the backed
 * prefix grows by doubling (granule-rounded), its pages are what the kernel
 * commits for the process (the commit ledger), the extents stay a few (native
 * extents never merge; CIUKI_MAPPING_MAX 256), a kernel -ENOMEM (commit
 * refused by the ledger, or no extent record) reaches the upload as -12 with nothing marked and
 * nothing committed, already backed pages stay usable, and closing the
 * device gives every page and extent back.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main proc_fixture_main
#include "proc_test.c"
#undef main
#include "../../../sdk/mesa/driver.h"

void *agp_host_reserve(size_t bytes);
int agp_host_protect(void *p, size_t bytes, int prot);
int agp_host_release(void *p, size_t bytes);

/* The commit ledger (ciuki/ledger.h, as w32_spare_test.c): a native
 * anonymous area is a memory object whose pages are charged at mprotect
 * (reserve_pages: SLOT_COMMIT) and get frames at their first touch. */
static int64_t charged;
static bool refuse_commit;
bool ledger_commit(enum mm_owner owner, uint32_t pages)
{
    CHECK(owner == MM_USER_PRIVATE);
    if (refuse_commit) return false;
    charged += pages;
    return true;
}
void ledger_promise(enum mm_owner owner, int32_t reserved, int32_t committed)
{
    (void)owner; (void)reserved; charged += committed;
}

/* ---- the system calls of the native process, answered by uaddr.c ---- */
#define LINUX_PROT_MASK 7          /* PROT_READ 1, PROT_WRITE 2, PROT_EXEC 4: CiukiOS's numbers (abi.h) */
#define LINUX_MAP_PRIVATE 0x02
#define LINUX_MAP_ANONYMOUS 0x20
static struct uaddr space;
static struct { unsigned char *host; uint32_t va; size_t bytes; } maps[8];
static unsigned mmaps, mprotects, munmaps, refused;
static int fail_next_mprotect = -1; /* fixture alloc_fail for the next mprotect */
static bool refuse_next_commit;     /* the ledger refuses the next mprotect's charge */
static int sys_error(int e) { (void)e; refused++; return -1; }  /* device.c reads no errno */  /* device.c reads no errno */
static unsigned find(const void *p)
{
    for (unsigned i = 0; i < 8; i++)
        if (maps[i].host && (const unsigned char *)p >= maps[i].host &&
            (const unsigned char *)p < maps[i].host + maps[i].bytes) return i;
    return 8;
}
void *agp_test_mmap(void *addr, size_t bytes, int prot, int flags, int fd, long offset)
{
    mmaps++;
    CHECK(!addr && fd == -1 && !offset && !(prot & ~LINUX_PROT_MASK));
    CHECK(flags == (LINUX_MAP_PRIVATE | LINUX_MAP_ANONYMOUS) && MAP_PRIVATE == LINUX_MAP_PRIVATE &&
          MAP_ANONYMOUS == LINUX_MAP_ANONYMOUS && bytes <= UINT32_MAX);
    struct ciuki_mmap_args a = map_args((uint32_t)bytes, (uint32_t)prot);
    int32_t va = ua_mmap(&space, &a);
    if (va < 0) { sys_error(va); return (void *)-1; }
    unsigned i = 0;
    while (i < 8 && maps[i].host) i++;
    CHECK(i < 8);
    unsigned char *host = agp_host_reserve(bytes);
    CHECK(host);
    if (prot) CHECK(!agp_host_protect(host, bytes, prot));
    maps[i].host = host; maps[i].va = (uint32_t)va; maps[i].bytes = bytes;
    return host;
}
int agp_test_mprotect(void *p, size_t bytes, int prot)
{
    mprotects++;
    unsigned i = find(p);
    CHECK(i < 8 && !(prot & ~LINUX_PROT_MASK));
    uint32_t va = maps[i].va + (uint32_t)((unsigned char *)p - maps[i].host);
    if (fail_next_mprotect >= 0) { alloc_fail = fail_next_mprotect; fail_next_mprotect = -1; }
    refuse_commit = refuse_next_commit; refuse_next_commit = false;
    int e = ua_mprotect(&space, va, (uint32_t)bytes, (uint32_t)prot);
    alloc_fail = -1; refuse_commit = false;
    if (e) return sys_error(e);
    CHECK(!agp_host_protect(p, bytes, prot));
    return 0;
}
int agp_test_munmap(void *p, size_t bytes)
{
    munmaps++;
    unsigned i = find(p);
    CHECK(i < 8 && (unsigned char *)p == maps[i].host && bytes == maps[i].bytes);
    int e = ua_munmap(&space, maps[i].va, (uint32_t)bytes);
    if (e) return sys_error(e);
    CHECK(!agp_host_release(p, bytes));
    maps[i].host = NULL;
    return 0;
}

/* ---- the kernel's DRM family 19 (i740_3d_drm.c layout), as far as the device needs ---- */
#define AGP_BYTES (32u << 20)      /* Intel's budget scale (i740_agp_texture_budget) */
#define AGP_BUS 0x40000000u
static unsigned uploads;
static unsigned char *agp_copy;    /* what the kernel received, for the bytes check */
static int kernel(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    if (a->kind == CIUKI_DRM_OPEN) {
        struct ciuki_drm_info *i = data;
        *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = 19, .chipset = 0x7800,
            .generation = a->generation, .width = a->width, .height = a->height, .color_bits = 16, .depth_bits = 16,
            .heap_first = 0, .heap_bytes = 1u << 20, .front = 0, .back = 0x10000, .depth = 0x20000,
            .color_pitch = 128, .depth_pitch = 128, .texture = 0, .texture_bytes = 0, .aperture_pitch = 256,
            .agp_texture = AGP_BUS, .agp_texture_bytes = AGP_BYTES};
        a->context = 1;
        return 0;
    }
    if (a->kind == CIUKI_DRM_CLOSE) return 0;
    if (a->kind == CIUKI_DRM_UPLOAD && a->format == CIUKI_DRM_AGP_TEXTURE) {
        CHECK(a->resource <= AGP_BYTES && a->bytes <= AGP_BYTES - a->resource);
        memcpy(agp_copy + a->resource, data, a->bytes);
        uploads++;
        return 0;
    }
    return -22;
}
static const struct cm_driver family = {.id = 19, .transfer_bytes = 65536, .agp_sparse = 1};
const struct cm_driver *const cm_drivers[] = {&family, NULL};

static struct cm_display recorded_display;
static struct task controller;
static unsigned char texels[3u << 20];
int main(void)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    agp_copy = calloc(1, AGP_BYTES); CHECK(agp_copy);
    controller.state = T_RUNNING; g_current = &controller;
    CHECK(!ua_init(&space, 0));
    for (unsigned i = 0; i < sizeof(texels); i++) texels[i] = (unsigned char)(i * 7u + 3u);
    uint32_t extents0 = space.arena_extents;
    int64_t charged0 = charged;

    struct ciuki_w32_render3d_args r = {.token = 5, .generation = 9, .width = 64, .height = 64, .format = 16, .levels = 16};
    struct cm_device *d = cm_device_open(kernel, NULL, &r);
    CHECK(d);
    /* opened: the 32 MiB heap is one PROT_NONE extent, nothing committed */
    CHECK(mmaps == 1 && mprotects == 0 && charged == charged0 && space.arena_extents == extents0 + 1);
    CHECK(cm_device_agp_backed(d) == 0);
    /* the display the device hands its contexts (cm_device_context ->
     * cm_create, recorded below): the renderer's upload hook and AGP image */
    CHECK(!cm_device_context(d, NULL, 1, 0, 0));
    struct cm_display copy = recorded_display;
    int (*upload)(void *, uint32_t, const void *, uint32_t) = copy.upload;
    CHECK(upload && copy.agp && copy.agp_texture == AGP_BUS && copy.agp_texture_bytes == AGP_BYTES);

    /* first texture: 4 KiB at the heap start -> the first 64 KiB granule */
    CHECK(!upload(copy.opaque, AGP_BUS, texels, 4096));
    CHECK(mprotects == 1 && charged == charged0 + 16 && cm_device_agp_backed(d) == 65536);
    CHECK(!memcmp(copy.agp, texels, 4096) && !memcmp(agp_copy, texels, 4096));
    /* inside the backed prefix: no system call */
    CHECK(!upload(copy.opaque, AGP_BUS + 8192, texels + 8192, 4096) && mprotects == 1);
    /* 100 KiB at 200 KiB: granules 3..4 -> prefix 320 KiB (want 5 granules > 2 x 64 KiB) */
    CHECK(!upload(copy.opaque, AGP_BUS + 200u * 1024u, texels, 100u * 1024u));
    CHECK(mprotects == 2 && charged == charged0 + 320 / 4);
    CHECK(cm_device_agp_backed(d) == 3u * 65536u);     /* granules 0, 3, 4 */
    /* a texture just past the prefix: doubling to 640 KiB */
    CHECK(!upload(copy.opaque, AGP_BUS + 330u * 1024u, texels, 4096));
    CHECK(mprotects == 3 && charged == charged0 + 640 / 4);

    /* the kernel refuses the next growth (the ledger has no commit left for
     * the new pages; then the split's extent record): -12, nothing marked
     * or committed */
    uint64_t backed = cm_device_agp_backed(d);
    unsigned extents = space.arena_extents, sent = uploads;
    for (int failure = 0; failure < 2; failure++) {
        if (failure == 0) refuse_next_commit = true; else fail_next_mprotect = 0;
        CHECK(upload(copy.opaque, AGP_BUS + 2u * 1024u * 1024u, texels, 65536) == -12);
        CHECK(charged == charged0 + 640 / 4 && space.arena_extents == extents);
        CHECK(cm_device_agp_backed(d) == backed && uploads == sent);
    }
    CHECK(refused == 2);
    /* already backed pages still take uploads */
    CHECK(!upload(copy.opaque, AGP_BUS + 64u * 1024u, texels, 65536) && uploads == sent + 1);
    /* the refused texture goes through once memory is back: prefix 2112 KiB (granule 33) */
    CHECK(!upload(copy.opaque, AGP_BUS + 2u * 1024u * 1024u, texels, 65536));
    CHECK(charged == charged0 + (2 * 1024 + 64) / 4);

    /* a heap written high and low: the extents stay a handful (log2 of the
     * heap in granules), far below CIUKI_MAPPING_MAX */
    for (uint32_t at = 3u << 20; at < AGP_BYTES; at += 3u << 20)
        CHECK(!upload(copy.opaque, AGP_BUS + at, texels, (uint32_t)(AGP_BYTES - at < sizeof(texels) ? AGP_BYTES - at : sizeof(texels))));
    CHECK(charged == charged0 + AGP_BYTES / PAGE_SIZE);
    unsigned growths = mprotects - refused;        /* successful mprotect calls */
    CHECK(growths == 8 && space.arena_extents == extents0 + growths && space.arena_extents < CIUKI_MAPPING_MAX / 16);
    CHECK(!memcmp(copy.agp + (30u << 20), texels, 2u << 20) && !memcmp(agp_copy + (30u << 20), texels, 2u << 20));
    printf("agp sparse native: 32 MiB heap reserved PROT_NONE, %u mprotect growths, %u extents, "
           "%u pages committed when full; ENOMEM (commit, extent) refused with nothing committed\n",
           growths, space.arena_extents - extents0, (unsigned)(charged - charged0));

    cm_device_close(d);
    CHECK(munmaps == 1 && charged == charged0 && space.arena_extents == extents0);
    ua_destroy(&space);
    free(agp_copy);
    free(ram);
    printf("agp sparse native on proc/uaddr.c: %u checks passed\n", checks);
    return 0;
}

/* cm_device_context's cm_create: records the display the device hands over
 * (the renderer is not part of this test) */
struct cm_context *cm_create(const struct cm_display *d, struct cm_context *share)
{
    (void)share;
    recorded_display = *d;
    return NULL;
}
