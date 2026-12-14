/* T0 host tests for kernel library code and the ciuki_boot_info validator.
 * Build: scripts/test/host_kernel_tests.sh
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>

/* Kernel string routines collide with libc: rename them. */
#define memcpy k_memcpy
#define memmove k_memmove
#define memset k_memset
#define memcmp k_memcmp
#define strlen k_strlen
#define strncmp k_strncmp
#include "../../src/kernel/lib/string.c"
#undef memcpy
#undef memmove
#undef memset
#undef memcmp
#undef strlen
#undef strncmp

#define __udivdi3 t_udivdi3
#define __umoddi3 t_umoddi3
#define __divdi3 t_divdi3
#define __moddi3 t_moddi3
#include "../../src/kernel/lib/divdi3.c"

#define strlen k_strlen
#include "../../src/kernel/lib/fmt.c"
#undef strlen

#include "../../src/kernel/core/bootinfo.c"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void test_div(void)
{
    uint64_t vals[] = { 0, 1, 7, 10, 0xFFFFFFFFull, 0x100000000ull, 0x123456789ABCDEFull, ~0ull };
    uint64_t divs[] = { 1, 2, 3, 10, 65536, 0xFFFFFFFFull, 0x100000000ull,
        0x100000001ull, 0x300000000ull, 0x4000000080000000ull, 0x8000000000000000ull, ~0ull };
    for (unsigned i = 0; i < sizeof(vals) / 8; i++)
        for (unsigned j = 0; j < sizeof(divs) / 8; j++) {
            CHECK(t_udivdi3(vals[i], divs[j]) == vals[i] / divs[j]);
            CHECK(t_umoddi3(vals[i], divs[j]) == vals[i] % divs[j]);
        }
    CHECK(t_divdi3(-7, 2) == -3);
    CHECK(t_moddi3(-7, 2) == -1);
    CHECK(t_divdi3(7, -2) == -3);
    CHECK(t_divdi3(INT64_MIN, -1) == INT64_MIN);
    CHECK(t_moddi3(INT64_MIN, -1) == 0);
    uint64_t state=0x7e321b6a84f91209ull;
    for (unsigned i=0;i<100000;i++) {
        state^=state<<13; state^=state>>7; state^=state<<17;
        uint64_t n=state;
        state^=state<<13; state^=state>>7; state^=state<<17;
        uint64_t d=state|1;
        /* Exercise every factor-of-two shift and narrow/normalized path. */
        d<<=i%64;
        CHECK(t_udivdi3(n,d)==n/d);
        CHECK(t_umoddi3(n,d)==n%d);
        int64_t sn=(int64_t)n,sd=(int64_t)d;
        if (sn==INT64_MIN && sd==-1) continue;
        CHECK(t_divdi3(sn,sd)==sn/sd);
        CHECK(t_moddi3(sn,sd)==sn%sd);
    }
}

static void test_fmt(void)
{
    char b[64];
    ksnprintf(b, sizeof b, "%08x|%u|%d|%s|%llu", 0xABCu, 42u, -5, "x", 12345678901ull);
    CHECK(strcmp(b, "00000abc|42|-5|x|12345678901") == 0);
    int n = ksnprintf(b, 8, "%s", "0123456789");
    CHECK(n == 10 && strcmp(b, "0123456") == 0);
    ksnprintf(b, sizeof b, "%016llx", 0xFFFFFFFFFFFFF000ull);
    CHECK(strcmp(b, "fffffffffffff000") == 0);
}

static void good_info(struct ciuki_boot_info *bi)
{
    memset(bi, 0, sizeof(*bi));
    bi->magic = CIUKI_BOOT_INFO_MAGIC;
    bi->version = CIUKI_BOOT_INFO_VER;
    bi->display.tag = CBI_DISPLAY_TAG;
    bi->display.size = sizeof(bi->display);
    bi->size = CIUKI_BOOT_INFO_SIZE;
    bi->flags = CBI_A20_INT15 << CBI_F_A20_SHIFT;
    bi->memmap_source = 1;
    bi->loader_start = 0x8000;
    bi->loader_end = 0x20000;
    bi->kernel_start = 0x100000;
    bi->kernel_end = 0x13A000;
    bi->kernel_entry_phys = 0x100000;
    bi->e820_count = 3;
    bi->e820[0] = (struct ciuki_e820){ 0, 0x9F000, 1, 1 };
    bi->e820[1] = (struct ciuki_e820){ 0xF0000, 0x10000, 2, 1 };
    bi->e820[2] = (struct ciuki_e820){ 0x100000, 0x7EF0000, 1, 1 };
    bi->fb_phys = 0xFD000000;
    bi->fb_width = 1024;
    bi->fb_height = 768;
    bi->fb_bpp = 32;
    bi->fb_pitch = 4096;
    bi->fb_red_size = 8; bi->fb_red_pos = 16;
    bi->fb_green_size = 8; bi->fb_green_pos = 8;
    bi->fb_blue_size = 8; bi->fb_blue_pos = 0;
    bi->fb_rsvd_size = 8;
}

static void test_bootinfo(void)
{
    struct ciuki_boot_info bi;
    const char *why;
    good_info(&bi);
    CHECK(bootinfo_validate(&bi, &why) == 0);
#define NEG(stmt, expect) do { good_info(&bi); stmt; int r = bootinfo_validate(&bi, &why); \
        CHECK(r != 0); CHECK(strcmp(why, expect) == 0); } while (0)
    /* Backward compatibility reads exactly the old allocation, not v2 data. */
    bi.version = 1; bi.size = CIUKI_BOOT_INFO_V1_SIZE;
    uint8_t *v1 = malloc(CIUKI_BOOT_INFO_V1_SIZE);
    CHECK(v1 != 0); memcpy(v1, &bi, CIUKI_BOOT_INFO_V1_SIZE);
    CHECK(bootinfo_validate((const struct ciuki_boot_info *)v1, &why) == 0); free(v1);
    good_info(&bi);bi.version=2;bi.size=CIUKI_BOOT_INFO_V2_SIZE;bi.display.size=596;
    uint8_t *v2=malloc(CIUKI_BOOT_INFO_V2_SIZE);
    CHECK(v2!=0);memcpy(v2,&bi,CIUKI_BOOT_INFO_V2_SIZE);
    CHECK(bootinfo_validate((const struct ciuki_boot_info *)v2,&why)==0);free(v2);
    good_info(&bi);bi.version=3;bi.size=CIUKI_BOOT_INFO_V3_SIZE;
    uint8_t *v3=malloc(CIUKI_BOOT_INFO_V3_SIZE);
    CHECK(v3!=0);memcpy(v3,&bi,CIUKI_BOOT_INFO_V3_SIZE);
    CHECK(bootinfo_validate((const struct ciuki_boot_info *)v3,&why)==0);free(v3);
    _Static_assert(CIUKI_BOOT_INFO_VER==4 && CIUKI_BOOT_INFO_SIZE==0x1964,"boot v4 extent");
    _Static_assert(CBI_DISK_ID_TAG==0x44494243,"boot volume identity tag");
    NEG(bi.display.tag = 0, "display_tag_size");
    NEG(bi.display.size--, "display_tag_size");
    NEG(bi.display.mode_count = CBI_DISPLAY_MAX+1, "display_count");
    NEG(memset(bi.display.oem, 'x', 64), "display_string_nul");
    NEG(bi.display.vendor[0] = 0x7f, "display_string_ascii");
    NEG(bi.display.vbe_version = 0x100, "display_controller_copy");
    NEG(bi.display.vram_bytes = 1, "display_controller_copy");
    good_info(&bi);
    bi.flags |= CBI_F_VBE_CTRL_VALID; bi.vbe_ctrl[5] = 3; bi.vbe_ctrl[19] = 1;
    bi.display.vbe_version = 0x300; bi.display.vram_bytes = 16 * 1024 * 1024;
    bi.display.mode_count = 2;
    bi.display.modes[0] = (struct ciuki_boot_display_mode){0x118,1024,768,32,4096,1,8};
    bi.display.modes[1] = (struct ciuki_boot_display_mode){0x111,640,480,16,1280,1,6};
    CHECK(bootinfo_validate(&bi, &why) == 0);
    /* fx-hlplay round 5: green_size is a mask size (0-8), 0 for indexed modes. */
    bi.display.modes[1].green_size = 9;
    CHECK(bootinfo_validate(&bi, &why) != 0 && !strcmp(why, "display_mode"));
    bi.display.modes[1].green_size = 5;
    CHECK(bootinfo_validate(&bi, &why) == 0);
    bi.display.modes[1].bpp = 8; bi.display.modes[1].pitch = 640;
    CHECK(bootinfo_validate(&bi, &why) != 0 && !strcmp(why, "display_mode"));
    bi.display.modes[1].green_size = 0;
    CHECK(bootinfo_validate(&bi, &why) == 0);
    bi.display.modes[1].bpp = 16; bi.display.modes[1].pitch = 1280; bi.display.modes[1].green_size = 6;
    bi.display.modes[1].id = 0x118;
    CHECK(bootinfo_validate(&bi, &why) != 0 && !strcmp(why, "display_duplicate"));
    bi.display.modes[1].id = 0x111; bi.display.modes[1].pitch = 1279;
    CHECK(bootinfo_validate(&bi, &why) != 0 && !strcmp(why, "display_mode"));
    NEG(bi.version = 5, "version");
    NEG(bi.edid_blocks=CBI_EDID_BLOCKS+1,"monitor_handoff");
    NEG(bi.edid_port=4,"monitor_handoff");
    NEG(bi.panel_width=1024,"monitor_handoff");
    NEG(bi.size = 0x1000, "size");
    /* fx-selftest defined bit 23 (CBI_F_SELF_TEST), the last undefined flag
     * bit: every flag bit is now defined and a self-test boot validates. */
    good_info(&bi); bi.flags |= CBI_F_SELF_TEST;
    CHECK(CBI_F_DEFINED_MASK == 0xFFFFFFFFu && CBI_F_SELF_TEST == 1u << 23 && bootinfo_validate(&bi, &why) == 0);
    NEG(bi.flags &= ~CBI_F_A20_MASK, "a20_method");
    NEG(bi.reserved1[3] = 1, "reserved_nonzero");
    NEG(bi.uart_state = CBI_UART_BUDGET + 1, "uart_state");
    for (unsigned version = 1; version <= CIUKI_BOOT_INFO_VER; version++)
        for (unsigned state = CBI_UART_UNKNOWN; state <= CBI_UART_BUDGET; state++) {
            good_info(&bi); bi.version = version;
            bi.size = version == 1 ? CIUKI_BOOT_INFO_V1_SIZE : version==2 ? CIUKI_BOOT_INFO_V2_SIZE : version==3 ? CIUKI_BOOT_INFO_V3_SIZE : CIUKI_BOOT_INFO_SIZE;
            if (version==2) bi.display.size=596;
            bi.uart_state = state;
            CHECK(bootinfo_validate(&bi, &why) == 0);
        }
    NEG(bi.e820_count = 129, "e820_count");
    NEG(bi.e820[0].length = 0, "e820_zero_length");
    NEG((bi.e820[0].base = 0xFFFFFFFFFFFFF000ull, bi.e820[0].length = 0x2000), "e820_overflow");
    NEG(bi.e820[1].base = 0x10000, "e820_overlap_or_unsorted");
    NEG(bi.e820[2].ext = 0, "e820_ext_disabled");
    NEG(bi.e820[2].length = 0x7EF0001, "e820_ram_not_page_aligned");
    NEG(bi.kernel_entry_phys = 0x200000, "kernel_entry");
    NEG(bi.kernel_end = 0x2000000, "kernel_extent");
    NEG(bi.fb_pitch = 1000, "fb_pitch");
    NEG(bi.fb_bpp = 12, "fb_bpp");
    NEG(bi.flags |= CBI_F_TEXT_MODE, "fb_in_text_mode");
    NEG(bi.test_request_len = 65, "test_request_len");
    NEG(bi.test_request_len = 5, "test_request_flag");
    NEG((bi.flags |= CBI_F_INPUT_FORCED, bi.input_policy = 1), "input_forced_invariants");
    NEG(bi.apm = 0x10102, "apm_high_bits");
    NEG(bi.fb_width = 300, "fb_geometry");
    NEG(bi.fb_green_pos = 12, "fb_mask_overlap");
    NEG(bi.fb_blue_size = 0, "fb_mask_size");
    NEG(bi.fb_red_pos = 25, "fb_mask_position");
    NEG((bi.fb_bpp = 8, bi.fb_pitch = 1024), "fb_palette_masks");
    good_info(&bi);
    bi.fb_bpp = 16; bi.fb_pitch = 2048;
    bi.fb_red_size = 5; bi.fb_red_pos = 11; bi.fb_green_size = 6; bi.fb_green_pos = 5;
    bi.fb_blue_size = 5; bi.fb_blue_pos = 0; bi.fb_rsvd_size = 0;
    CHECK(bootinfo_validate(&bi, &why) == 0);
    good_info(&bi);
    bi.flags |= CBI_F_TEXT_MODE;
    bi.fb_phys = 0;
    CHECK(bootinfo_validate(&bi, &why) == 0);
}

int main(void)
{
    test_div();
    test_fmt();
    test_bootinfo();
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("kernel host tests: PASS\n");
    return 0;
}
