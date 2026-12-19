/* fx-gtamenu round 3 (review r2 N1): the lease dump through the production
 * boot log. kernel_test.c (mode lease-bootlog) writes the non-waiting lines
 * of a lease dump, as proc/win32/diagnostics.c prints them, to a file. This
 * replays them through core/output.c's w32_log_nowait into core/bootlog.c
 * the way the kernel does: one burst, with no storage turn, on a queue the
 * storage writer has just emptied, once the 128 KiB boot prefix is full.
 * No slice may be dropped, and protected records logged right after the
 * burst (the display's first-frame record, a DirectInput record) must reach
 * BOOT.LOG with it. The fixture is checked against round 2's 513-line burst
 * first, which it must see overflow (review r2: 770 slices dropped).
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_CPU_H
#include <stdlib.h>
#include <ciuki/kernel.h>
#include <ciuki/cpustat.h>
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { (void)f; }
static void cli(void) { }
static void hlt(void) { abort(); }
static uint32_t read_cr2(void) { return 0; }
struct ciuki_boot_info g_boot;
bool cpu_diagnostic_active(void) { return false; }
void serial_write(const char *s,size_t n) { (void)s; (void)n; }
void console_write(const char *s,size_t n) { (void)s; (void)n; }
void serial_panic(void) { }
void console_reclaim(void) { }
void console_set_color(uint32_t fg,uint32_t bg) { (void)fg; (void)bg; }
#define main previous_bootlog_main
#include "../../bootlog_test.c"
#undef main
#include "../../../../src/kernel/core/output.c"

#define DUMP_BYTES (1024u * 1024u)
#define DUMP_LINES 1024u
static char dump[DUMP_BYTES + 1];
static const char *line_at[DUMP_LINES];
static unsigned line_bytes[DUMP_LINES];   /* with the newline w32_line adds */
static const char first_frame[]="[display] present_lease=first-frame pid=28 token=3 ms=169 path=mesa";
static const char dinput[]="[win32] dinput pid=28 tid=67 api=CreateDevice result=00000000 count=1";

/* The 128 KiB prefix full and the RAM queue just emptied by a storage turn:
 * from here every slice goes to the 256-slot queue (the reviewer's probe). */
static void quiet_queue(void)
{
    reset_model(); memset(disk, 0, sizeof(disk)); disk_size = 0;   /* a first boot */
    CHECK(!bootlog_activate(&fs, true, 1));
    static char prefix[BOOTLOG_PROTECTED];
    memset(prefix, 'B', sizeof(prefix));
    CHECK(boot_capacity == BOOTLOG_PROTECTED && boot_used < boot_capacity);
    bootlog_capture(prefix, boot_capacity - boot_used);
    CHECK(boot_used == boot_capacity);
    drain();
    CHECK(!snapshot().queued && !record_count && free_count == BOOTLOG_RECORDS && !snapshot().dropped);
}
static bool on_disk_after(size_t *at, const char *text, size_t n)
{
    for (size_t i = *at; i + n <= sizeof(disk); i++)
        if (disk[i] == (unsigned char)text[0] && !memcmp(disk + i, text, n)) { *at = i + n; return true; }
    return false;
}
/* Round 2's burst as the reviewer measured it: 513 lines of about 377
 * bytes. The queue must overflow and lose the record after it. */
static void round2_overflows(void)
{
    quiet_queue();
    char line[377]; memset(line, 't', sizeof(line) - 1); line[sizeof(line) - 1] = 0;
    for (unsigned i = 0; i < 513; i++) w32_log_nowait("%s", line);
    klog("%s", first_frame);
    struct bootlog_stats s = snapshot();
    printf("round 2 burst: lines=513 bytes=%u records_dropped_protected=%u bytes_dropped_protected=%u\n",
           513u * 377u, s.records_dropped_protected, s.dropped_protected);
    CHECK(s.records_dropped_protected >= 770);
    drain();
    CHECK(disk_count("present_lease=first-frame") == 0);
    CHECK(!bootlog_shutdown());
    puts("PASS fixture: round 2's 513-line burst overflows the boot log queue and loses the record after it");
}
/* One lease burst on an emptied queue, then the two records that follow it.
 * widest: every line after the ring line is padded to three whole slices,
 * more than any trace line takes (628 bytes at most, the heap ENTER record
 * with every field at its widest; the fixture's clock fields are zero). */
static void replay(unsigned lines, bool widest)
{
    static char padded[DUMP_LINES][3 * BOOTLOG_RECORD_BYTES];
    const char *text[DUMP_LINES]; unsigned size[DUMP_LINES];
    unsigned slices = 0, bytes = 0, longest = 0;
    for (unsigned i = 0; i < lines; i++) {
        text[i] = line_at[i]; size[i] = line_bytes[i];
        if (widest && i >= 2) {
            CHECK(size[i] <= sizeof(padded[i]));
            memset(padded[i], 'w', sizeof(padded[i]) - 1); padded[i][sizeof(padded[i]) - 1] = 0;
            memcpy(padded[i], line_at[i], size[i] - 1);
            text[i] = padded[i]; size[i] = sizeof(padded[i]);   /* 767 characters and the newline */
        }
        bytes += size[i]; if (size[i] > longest) longest = size[i];
        slices += (size[i] + BOOTLOG_RECORD_BYTES - 1) / BOOTLOG_RECORD_BYTES;
    }
    printf("lease dump%s: lines=%u bytes=%u slices=%u longest=%u queue_slices=%u\n",
           widest ? " (widest)" : "", lines, bytes, slices, longest, BOOTLOG_RECORDS);
    /* The burst leaves at least a quarter of the queue to the records that
     * follow it until the next storage turn. */
    CHECK(slices <= BOOTLOG_RECORDS * 3u / 4u);
    quiet_queue();
    struct bootlog_stats before = snapshot();
    unsigned net = netlog_calls;
    for (unsigned i = 0; i < lines; i++) w32_log_nowait("%s", text[i]);
    unsigned left = free_count;
    klog("%s", first_frame);
    w32_log("%s", dinput);
    struct bootlog_stats after = snapshot();
    printf("lease dump replay%s: records_dropped_protected=%u dropped=%u free_slots_after_dump=%u\n",
           widest ? " (widest)" : "", after.records_dropped_protected - before.records_dropped_protected,
           after.dropped - before.dropped, left);
    CHECK(left == BOOTLOG_RECORDS - slices);
    CHECK(after.records_dropped_protected == before.records_dropped_protected &&
          after.dropped_protected == before.dropped_protected && after.dropped == before.dropped);
    CHECK(netlog_calls == net + lines + 2);   /* the network copy takes every line */
    drain();
    /* BOOT.LOG: every line of the dump whole and in order, then the two
     * records that followed it. */
    size_t at = BOOTLOG_PROTECTED;
    for (unsigned i = 0; i < lines; i++) {
        char line[3 * BOOTLOG_RECORD_BYTES + 1];
        CHECK(size[i] < sizeof(line));
        memcpy(line, text[i], size[i] - 1); line[size[i] - 1] = '\n';
        CHECK(on_disk_after(&at, line, size[i]));
    }
    CHECK(on_disk_after(&at, first_frame, sizeof(first_frame) - 1));
    CHECK(on_disk_after(&at, dinput, sizeof(dinput) - 1));
    CHECK(!bootlog_shutdown());
}
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(argc == 2);
    round2_overflows();
    FILE *f = fopen(argv[1], "rb"); CHECK(f);
    size_t size = fread(dump, 1, DUMP_BYTES + 1, f);
    CHECK(!ferror(f) && size <= DUMP_BYTES && !fclose(f));
    dump[size] = 0;
    unsigned lines = 0;
    for (char *q = dump; *q; lines++) {
        char *e = strchr(q, '\n'); CHECK(e && lines < DUMP_LINES);
        *e = 0; line_at[lines] = q; line_bytes[lines] = (unsigned)(e - q) + 1;
        CHECK(line_bytes[lines] <= 1535);   /* w32_line's bound */
        q = e + 1;
    }
    CHECK(lines >= 2 && strstr(line_at[0], " event=lease") && strstr(line_at[1], " event=ring ") &&
          strstr(line_at[1], " reason=lease "));
    replay(lines, false);
    replay(lines, true);
    printf("PASS fx-gtamenu round 3 lease dump in BOOT.LOG: %u lines whole and in order, no slice dropped, "
           "the first-frame and dinput records after it kept, also at three slices a line\n", lines);
    return 0;
}
