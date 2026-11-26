/* Real ATI modules and microcode parser with a synthetic VIP transport.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "config.h"
#include "generic_bus.h"
#include "theatre_reg.h"
#include "radeon_inventory.h"
/* Include the real module to exercise its private firmware parser and wait. */
#include "third_party/xf86-video-ati-6.14.6/ciuki/gen/theatre200.c"
#include "theatre_detect.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef InitTheatre
#undef RT_SetTint
#undef ShutdownTheatre
#include <assert.h>
void InitTheatre(TheatrePtr);
void RT_SetTint(TheatrePtr, int);
void ShutdownTheatre(TheatrePtr);
static unsigned live, allocations, refuse, bus_reads, bus_writes, closes, opens;
static uint32_t chip, regs[0x4000 / 4];
static Bool bus_fail, dsp_ready, wrong_bus;
static const unsigned char *file_data;
static size_t file_size, file_position, file_chunk;
static void *allocate(void *ctx, size_t bytes)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1,bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(p && live); live--; free(p); }
static void delay(void *ctx, unsigned us) { (void)ctx; assert(us <= 100000); }
static Bool bus_ioctl(GENERIC_BUS_Ptr bus, long cmd, long size, char *out)
{ (void)bus; assert(cmd == GB_IOCTL_GET_TYPE && size >= 12); strcpy(out,wrong_bus ? "wrong bus" : "ATI VIP BUS"); return TRUE; }
static Bool bus_read(GENERIC_BUS_Ptr bus, uint32_t reg, uint32_t bytes, uint8_t *out)
{
    (void)bus; bus_reads++; assert(bytes == 4);
    if (bus_fail) return FALSE;
    uint32_t value = (reg & 0x3fff) == VIP_VIP_VENDOR_DEVICE_ID ? (reg >> 14 == 2 ? chip : 0) : regs[(reg & 0x3fff) / 4];
    if ((reg & 0x3fff) == VIP_INT_CNTL) value = dsp_ready ? VIP_INT_CNTL__FB_INT0 : 0;
    if ((reg & 0x3fff) == VIP_FB_SCRATCH0 && dsp_ready) value = DSP_OK;
    memcpy(out,&value,4); return TRUE;
}
static Bool bus_write(GENERIC_BUS_Ptr bus, uint32_t reg, uint32_t bytes, uint8_t *in)
{ (void)bus; assert(bytes == 4); bus_writes++; if (bus_fail) return FALSE; memcpy(&regs[(reg & 0x3fff)/4],in,4); return TRUE; }
static int file_open(void *ctx, const char *path, void **handle)
{ (void)ctx; assert(!strcmp(path,"microcode")); if (!file_data) return -5; opens++; *handle = &file_position; file_position = 0; return 0; }
static long file_read(void *ctx, void *handle, void *buffer, size_t bytes)
{
    (void)ctx; assert(handle == &file_position);
    if (bytes > file_size - file_position) bytes = file_size - file_position;
    if (bytes > file_chunk) bytes = file_chunk;
    memcpy(buffer,file_data+file_position,bytes); file_position += bytes; return (long)bytes;
}
static int file_close(void *ctx, void *handle) { (void)ctx; assert(handle == &file_position); closes++; return 0; }
static void parser_tests(void)
{
    unsigned before = live;
    /* header, two segment descriptors, two four-byte payloads */
    uint32_t binary[] = {1,2,3,2, 4,0x100,0x111, 4,0x200,0x222, 0x12345678,0x9abcdef0};
    file_data = (const unsigned char *)binary; file_size = sizeof(binary); file_chunk = 2;
    struct rt200_microc_data data = {0}; unsigned start = allocations;
    assert(!microc_load("microcode","BINARY",&data,0));
    unsigned steps = allocations - start;
    assert(data.microc_head.num_seg == 2 && data.microc_seg_list->num_bytes == 4);
    assert(!memcmp(data.microc_seg_list->data,&binary[10],4));
    assert(!memcmp(data.microc_seg_list->next->data,&binary[11],4) && !data.microc_seg_list->next->next);
    microc_clean(&data,0); assert(live == before);
    for (unsigned fail = 1; fail <= steps; fail++) {
        data = (struct rt200_microc_data){0}; refuse = allocations + fail;
        assert(microc_load("microcode","BINARY",&data,0) < 0);
        refuse = 0; assert(!data.microc_seg_list && live == before);
    }
    for (size_t length = 0; length < sizeof(binary); length++) {
        file_size = length; data = (struct rt200_microc_data){0};
        assert(microc_load("microcode","BINARY",&data,0) < 0 && live == before);
    }
    file_size = sizeof(binary); binary[3] = 65;
    assert(microc_load("microcode","BINARY",&data,0) < 0 && live == before); binary[3] = 2;
    binary[4] = 0xffffffffu;
    assert(microc_load("microcode","BINARY",&data,0) < 0 && live == before); binary[4] = 4;
    const char ascii[] = "1\n2\n3\n1\n4\n100\n111\n12345678\n";
    file_data = (const unsigned char *)ascii; file_size = sizeof(ascii)-1; data = (struct rt200_microc_data){0};
    assert(!microc_load("microcode","ASCII",&data,0) && *(uint32_t *)data.microc_seg_list->data == 0x12345678);
    microc_clean(&data,0); assert(live == before);
    for (size_t length = 0; length < sizeof(ascii)-3; length++) {
        file_size = length; data = (struct rt200_microc_data){0};
        if (!microc_load("microcode","ASCII",&data,0)) microc_clean(&data,0);
        assert(live == before);
    }
    const char unaligned[] = "1\n2\n3\n1\n3\n100\n111\n12345678\n";
    file_data = (const unsigned char *)unaligned; file_size = sizeof(unaligned)-1;
    assert(microc_load("microcode","ASCII",&data,0) < 0 && live == before);
    assert(microc_load("microcode","unknown",&data,0) < 0 && live == before);
    file_data = NULL; assert(microc_load("microcode","BINARY",&data,0) < 0 && live == before);
    assert(opens == closes);
}
int main(void)
{
    struct xddx_services sv = {.alloc=allocate,.free=release,.delay_us=delay,.file_open=file_open,.file_read=file_read,.file_close=file_close};
    struct xddx p = {.sv=&sv}; xddx_current = &p;
    static const struct xddx_driver descriptor = {.hooks = &ciuki_radeon_hooks};
    static const struct xddx_driver other = {0};
    p.driver = &descriptor;
    assert(xf86LoadSubModule(NULL, "theatre200") && xf86LoadSubModule(NULL, "fi1236"));
    p.driver = &other; assert(!xf86LoadSubModule(NULL, "theatre200") && !xf86LoadSubModule(NULL, "fi1236"));
    p.driver = &descriptor;
    ScrnInfoRec scrn = {0}; GENERIC_BUS_Rec bus = {.pScrn=&scrn,.ioctl=bus_ioctl,.read=bus_read,.write=bus_write};
    wrong_bus=TRUE; assert(!DetectTheatre(&bus)); wrong_bus=FALSE;
    chip=0; assert(!DetectTheatre(&bus) && !live);
    refuse=allocations+1; assert(!DetectTheatre(&bus)); refuse=0;
    for (unsigned i=0;i<2;i++) {
        chip = i ? RT200_ATI_ID : RT100_ATI_ID;
        TheatrePtr t = DetectTheatre(&bus); assert(t && t->theatre_num==2 && t->theatre_id==chip);
        t->wStandard = DEC_NTSC; dsp_ready=TRUE; RT_SetTint(t,1000);
        if (i) assert(t->iHue==1000 && regs[VIP_FB_SCRATCH0/4] != 0);
        else assert((regs[VIP_CP_HUE_CNTL/4]&255)==128);
        t->mode=MODE_INITIALIZED_FOR_TV_IN; bus_fail=TRUE; unsigned writes=bus_writes;
        RT_SetTint(t,0); assert(p.fault && t->mode==MODE_UNINITIALIZED);
        /* Reads fail before a 100 write; 200 first reads, then refuses writes. */
        assert(bus_writes==writes); p.fault=NULL; bus_fail=FALSE;
        if (i) {
            dsp_ready=FALSE; unsigned start=bus_reads;
            assert(dsp_send_command(t,0,1)==0 && p.fault && bus_reads-start<=10004);
            p.fault=NULL; t->microc_path="microcode"; t->microc_type="BINARY";
            InitTheatre(t); assert(t->mode==MODE_UNINITIALIZED); /* missing file */
        }
        xfree(t);
    }
    parser_tests(); xddx_free_all(); assert(!live && opens==closes); xddx_current=NULL;
    puts("Radeon Theatre: PASS (RT100/RT200 detection/dispatch, hue sequences, VIP failure/refusal, stopped DSP bound, missing firmware, binary/ASCII firmware/OOM/truncation/size/alignment cleanup)");
    return 0;
}
