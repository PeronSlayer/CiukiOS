#include "boot_buffers_fixture.h"
/* Serial/USB/PS2 pointer merge through the production queue.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "usb/input_queue.c"
static bool firmware_policy;
bool drivers_input_firmware(void) { return firmware_policy; }
bool drivers_input_native(void) { return !firmware_policy; }
void klog(const char *format, ...) { (void)format; }
uint64_t g_tsc_per_ms;
volatile uint64_t g_ticks;
struct ciuki_boot_info g_boot;
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks+ms; }
static struct input_event event(void)
{
    struct input_event e; assert(native_storage->queue.stats.pending);
    struct input_queue *q=&native_storage->queue; e=q->ring[q->head];
    q->head=(q->head+1)%INPUT_CAPACITY; q->stats.pending--; return e;
}
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    assert(!i8042_buffers_reserve()); /* fx-bootmap3: kmain's reservation of the native controller */
    firmware_policy=true;
    input_serial_event(INPUT_BTN,INPUT_LEFT,1,11,10);
    struct input_event e=event(); assert(e.type==INPUT_BTN && e.value==1 && e.generation==11);
    firmware_policy=false;
    /* fx-rclick: each device's own transitions; a press while another
     * device holds the button is a release and a fresh press, the first
     * release ends the merged button and a later release adds nothing. */
    input_usb_event(INPUT_BTN,INPUT_LEFT,1,12,11);
    e=event(); assert(e.type==INPUT_BTN && !e.value); e=event(); assert(e.type==INPUT_BTN && e.value==1 && e.generation==12);
    input_serial_event(INPUT_BTN,INPUT_LEFT,0,11,12); e=event(); assert(e.type==INPUT_BTN && !e.value && !native_storage->queue.stats.buttons);
    input_usb_event(INPUT_BTN,INPUT_LEFT,0,12,13); assert(!native_storage->queue.stats.pending && !native_storage->queue.stats.buttons);
    mouse_byte(native_storage,9,14); mouse_byte(native_storage,0,14); mouse_byte(native_storage,0,14);
    e=event(); assert(e.type==INPUT_BTN && e.value==1);
    input_serial_event(INPUT_BTN,INPUT_LEFT,1,13,15); e=event(); assert(e.type==INPUT_BTN && !e.value); e=event(); assert(e.type==INPUT_BTN && e.value==1);
    input_serial_event(INPUT_BTN,INPUT_LEFT,0,13,16); e=event(); assert(e.type==INPUT_BTN && !e.value && !native_storage->queue.stats.buttons);
    mouse_byte(native_storage,8,17); mouse_byte(native_storage,0,17); mouse_byte(native_storage,0,17);
    assert(!native_storage->queue.stats.pending);
    input_serial_event(INPUT_REL,INPUT_X,-255,14,18); e=event(); assert(e.value==-255 && e.code==INPUT_X);
    input_serial_event(INPUT_REL,INPUT_WHEEL,1,14,19); e=event(); assert(e.value==1 && e.code==INPUT_WHEEL);
    assert(!native_storage->queue.stats.pending && !native_storage->queue.stats.buttons);
    puts("Serial pointer merge: firmware policy, per-device button transitions across USB/PS2/serial, release and wheel PASS");
    return 0;
}
