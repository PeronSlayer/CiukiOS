/* Production reset entry points and the clocked UART, without port/CPU I/O. */
#define _POSIX_C_SOURCE 200809L
#include <setjmp.h>
#include <ciuki/abi.h>
#define main serial_fixture_main
#include "serial_audio_test.c"
#undef main
static jmp_buf reset_return;
static bool hard_available;
static unsigned pulse_count, triple_count, reset_after_pulse;
static const char reset_record[] = "[power] stage=reset fallback=8042-triple-fault\n";
static const char reset_wire[] = "[power] stage=reset fallback=8042-triple-fault\r\n";
static void drained(void)
{
    CHECK(!(flags & 0x200) && !uart_panic_mode);
    CHECK(!uart_used && !uart_record_count && !shifting && !holding_used && !overflows);
    CHECK(emitted_count == sizeof(reset_wire)-1 && !memcmp(emitted, reset_wire, sizeof(reset_wire)-1));
}
static void disable(void *ctx) { (void)ctx; drained(); }
static uint8_t status(void *ctx) { (void)ctx; drained(); return 0; }
static void pulse(void *ctx)
{ (void)ctx; drained(); if (++pulse_count == reset_after_pulse) longjmp(reset_return, 1); }
static void delay(void *ctx) { (void)ctx; drained(); }
static void triple(void *ctx) { (void)ctx; drained(); triple_count++; }
static bool hard(void *ctx) { (void)ctx; drained(); return hard_available; }
static void firmware(void *ctx) { (void)ctx; drained(); }
static bool acpi(void *ctx) { (void)ctx; drained(); return false; }
static void record(void *ctx, const char *method, const char *result)
{ (void)ctx; (void)method; (void)result; drained(); }
#define REBOOT_HOST
#define REBOOT_HOST_RUNTIME
#include "../../src/kernel/core/reboot.c"
/* fx-hangdiag2: the watchdogs stop with interrupts off before any reset
 * write; a PCI-only reset that returns arms them again (core/hangdiag.c;
 * declared weak by reboot.c above, defined here). */
static char hd_seq[8];
static void hd_note(char c) { size_t n=strlen(hd_seq); CHECK(n+1<sizeof(hd_seq)); hd_seq[n]=c; hd_seq[n+1]=0; }
void hangdiag_stop(const char *why) { CHECK(!(flags & 0x200) && why && !strcmp(why,"reboot")); hd_note('S'); }
void hangdiag_reboot_returned(void) { CHECK(!(flags & 0x200)); hd_note('R'); }
int main(void)
{
    for (unsigned fifo_kind = 0; fifo_kind < 2; fifo_kind++) {
        for (unsigned mode = 0; mode < 4; mode++) {
            reset_uart(fifo_kind); timed = poll_clock = true;
            serial_write(reset_record, sizeof(reset_record)-1);
            CHECK(uart_used && !tx_writes); /* old TEMT-only path lost it */
            flushing = true;
            pulse_count = triple_count = 0; hd_seq[0] = 0;
            reset_after_pulse = mode == 3 ? 21 : 1;
            if (!mode || mode == 3) {
                if (!setjmp(reset_return)) kernel_reboot();
                drained();
                CHECK(pulse_count == reset_after_pulse && triple_count == (mode == 3));
                CHECK(!strcmp(hd_seq, "S"));
                irq_restore(0x200); /* fake CPU reset returned to this host */
            } else {
                hard_available = mode == 1;
                CHECK(kernel_reboot_pci_only() == (hard_available ? -EIO : -ENOTSUP));
                CHECK(flags == 0x200 && !strcmp(hd_seq, "SR"));
            }
            flushing = false;
            CHECK(!uart_panic_mode && !uart_used);
        }
    }
    puts("PASS reset entry points: queue/CRLF drained, PCI-only IF preserved, returned triple fault retries the chain, no panic; watchdogs stopped before the reset, re-armed when a PCI-only reset returns");
    return 0;
}
