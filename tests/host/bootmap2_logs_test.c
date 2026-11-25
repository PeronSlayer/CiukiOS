/* Exercise production early capture, failed promotion and successful promotion. */
#define CIUKI_BOOT_BUFFERS_NO_AUTO
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static int allocation_failure=1;
static unsigned allocations;
static void *capture_calloc(size_t n,size_t bytes)
{
    allocations++;
    return allocation_failure ? NULL : calloc(n,bytes);
}
#define calloc capture_calloc
#define main fixture_main
#if defined(TEST_CONSOLE)
#include "console_latency_test.c"
#elif defined(TEST_BOOTLOG)
#include "bootlog_test.c"
#elif defined(TEST_BLACKBOX)
#include "blackbox_test.c"
#elif defined(TEST_SERIAL)
#include "serial_audio_test.c"
#elif defined(TEST_BANDS)
#include "display_present_test.c"
#endif
#undef main
#undef calloc
int main(void)
{
#if defined(TEST_BANDS)
    struct band_plan plan={.fmt.bytes=4,.x1=1,.stride=4};
    assert(band_fill(&plan,0,1)==-ENOMEM);
    assert(display_bands_reserve()==-ENOMEM && !band_source && !band_native);
    allocation_failure=0;assert(!display_bands_reserve());
    for(unsigned i=0;i<FBDEV_NATIVE_BAND_BYTES;i++) assert(!band_source[i] && !band_native[i]);
    memset(band_native,0xaa,FBDEV_NATIVE_BAND_BYTES);
    assert(!band_fill(&plan,0,1));
    for(unsigned i=0;i<4;i++) assert(!band_native[i]);
    assert(band_native[4]==0xaa);
    unsigned before=allocations;assert(!display_bands_reserve() && allocations==before);
#elif defined(TEST_CONSOLE)
    /* Wrap the early ring; preserve chronological order and the partial line. */
    for (unsigned i=0;i<40;i++) { snprintf(linebuf,sizeof(linebuf),"line %u",i);linelen=strlen(linebuf);commit_line(); }
    memcpy(linebuf,"partial",8);linelen=7;
    assert(console_history_reserve()==-ENOMEM && hist==early_hist && hist_count==32);
    allocation_failure=0;assert(!console_history_reserve());
    for (unsigned i=0;i<32;i++) { char expected[32];snprintf(expected,sizeof(expected),"line %u",i+8);assert(!strcmp(hist[i],expected)); }
    assert(hist_head==32 && hist_count==32 && !strcmp(linebuf,"partial"));
    unsigned before=allocations;assert(!console_history_reserve() && allocations==before);
    linelen=hist_head=hist_count=committed=0;linebuf[0]=0;
    assert(!fixture_main());
#elif defined(TEST_BOOTLOG)
    bootlog_capture("early\n",6);
    char line[BOOTLOG_RECORD_BYTES];memset(line,'P',sizeof(line));
    while (boot_used<sizeof(early_boot)) { unsigned n=sizeof(early_boot)-boot_used;bootlog_capture(line,n<sizeof(line)?n:sizeof(line)); }
    bootlog_capture("queued\n",7);
    assert(bootlog_reserve()==-FS_ENOMEM && boot==early_boot && record_count==1);
    unsigned old_head=head,old_used=used;uint64_t old_ring=ring_captured;
    allocation_failure=0;assert(!bootlog_reserve());
    assert(!memcmp(boot,"early\n",6) && !memcmp(ram[old_head],"queued\n",7));
    assert(head==old_head && used==old_used && ring_captured==old_ring && free_count==BOOTLOG_RECORDS-1);
    unsigned before=allocations;assert(!bootlog_reserve() && allocations==before);
    assert(!fixture_main());
#elif defined(TEST_BLACKBOX)
    char early[5000];for(unsigned i=0;i<sizeof(early);i++) early[i]=(char)('A'+i%26);
    blackbox_capture(early,sizeof(early));
    assert(blackbox_reserve()==-FS_ENOMEM && pending==early_pending && pending_used==sizeof(early_pending));
    allocation_failure=0;assert(!blackbox_reserve());
    assert(!pending_head && pending_used==sizeof(early_pending));
    assert(!memcmp(pending,early+sizeof(early)-sizeof(early_pending),sizeof(early_pending)));
    unsigned before=allocations;assert(!blackbox_reserve() && allocations==before);
    assert(!fixture_main());
#elif defined(TEST_SERIAL)
    /* A wrapped queue with a partly transmitted record must retain its tickets. */
    uart_head=uart_capacity-3;uart_used=6;uart_record_head=4;uart_record_count=2;
    uart_records[4]=2;uart_records[5]=4;uart_accepted=100;uart_sent=94;
    for(unsigned i=0;i<6;i++) uart_log[(uart_head+i)%uart_capacity]="abCD\r\n"[i];
    assert(serial_reserve()==-ENOMEM && uart_log==early_uart_log && uart_head==uart_capacity-3);
    allocation_failure=0;assert(!serial_reserve());
    assert(!uart_head && !memcmp(uart_log,"abCD\r\n",6));
    assert(uart_records[4]==2 && uart_records[5]==4 && uart_record_head==4 && uart_record_count==2);
    assert(uart_accepted==100 && uart_sent==94);
    unsigned before=allocations;assert(!serial_reserve() && allocations==before);
    assert(!fixture_main());
#endif
    puts("PASS bootmap2 early capture, allocation failure, ordered promotion, idempotence and regression fixture");
}
