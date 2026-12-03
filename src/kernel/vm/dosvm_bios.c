/* Synthetic firmware only. Nothing here invokes a physical BIOS or port.
 * BIOS conventions researched against SeaBIOS; independent implementation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/probe.h>
#include <ciuki/timing.h>
#include "dosvm_internal.h"
#include "dosvm_rtc.h"
#include <ciuki/clock.h>
/* G1: the system clock and zone; absent in the VM host harnesses, which
 * keep the synthetic VM calendar below. */
extern int file_clock_now(uint32_t, const struct process *, struct ciuki_timespec *) __attribute__((weak));
extern int32_t timezone_offset_at(int64_t utc) __attribute__((weak));
static bool vm_local(const struct dosvm *v, int64_t *local)
{
    struct ciuki_timespec t;
    if (!file_clock_now || file_clock_now(CLOCK_REALTIME, 0, &t)) return false;
    *local = t.tv_sec + (timezone_offset_at ? timezone_offset_at(t.tv_sec) : 0) + v->time_offset;
    return true;
}
#pragma weak dosvm_lpt_init
void dosvm_netbios_rom_init(struct dosvm *);
#pragma weak dosvm_netbios_rom_init
#pragma weak dosvm_lpt_bios

static void low(uint32_t *reg, uint16_t value) { *reg = (*reg & 0xFFFF0000u) | value; }
static void ah(struct v86_frame *f, uint8_t value) { f->tf.eax = (f->tf.eax & ~0xFF00u) | ((uint32_t)value << 8); }
static uint16_t u16(const uint8_t *p) { return p[0] | ((uint16_t)p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return u16(p) | ((uint32_t)u16(p + 2) << 16); }
static void w16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void w32(uint8_t *p, uint32_t v) { w16(p, v); w16(p + 2, v >> 16); }
static void carry(struct v86_frame *f, bool set)
{ f->tf.eflags = (f->tf.eflags & ~V86_CF) | (set ? V86_CF : 0); }
static uint32_t segptr(uint32_t segment, uint32_t offset)
{ return segment <= 0xFFFF && offset <= 0xFFFF ? (segment << 4) + offset : UINT32_MAX; }
static uint8_t bcd(unsigned value) { return (value / 10) * 16 + value % 10; }
static void vm_date(uint64_t elapsed_days, unsigned *year, unsigned *month, unsigned *day)
{
    /* Synthetic epoch 2026-10-11, advanced only by this VM's elapsed time.
     * Gregorian repeats after 400 years; bound the conversion work. */
    static const uint8_t lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    unsigned y = 2026, m = 10, d = 11;
    unsigned days = elapsed_days % 146097;
    while (days) {
        unsigned n = lengths[m - 1] + (m == 2 && !(y % 4) && (y % 100 || !(y % 400)));
        if (days <= n - d) { d += days; break; }
        days -= n - d + 1; d = 1;
        if (++m == 13) { m = 1; y++; }
    }
    *year = y; *month = m; *day = d;
}
static void bda16(struct dosvm *v, uint32_t address, uint16_t value)
{ dosvm_write(v, address, &value, sizeof(value)); }
void dosvm_putchar(struct dosvm *v, uint8_t c, uint8_t attr)
{
    struct v86_frame f = {0};
    f.tf.eax = 0x0E00 | c; f.tf.ebx = attr;
    dosvm_vga_bios(v, &f);
}

static int disk_result(struct dosvm *v, struct v86_frame *f, uint8_t status)
{
    v->disk_status = status;
    ah(f, status); carry(f, status != 0);
    uint8_t b = status;
    dosvm_write(v, 0x474, &b, 1);
    return 0;
}

static int disk_bios(struct dosvm *v, struct v86_frame *f)
{
    if ((uint8_t)f->tf.edx<0x80) return dosvm_floppy_bios(v,f);
    uint8_t fn = f->tf.eax >> 8, count = f->tf.eax;
    uint8_t packet[26];
    uint32_t lba = 0, buffer = 0, dap = 0;
    unsigned amount = 0;
    bool write = fn == 3 || fn == 0x43, verify = fn == 4 || fn == 0x44;
    bool fixture=(uint8_t)f->tf.edx==0x81 && v->conformance_media.mode;
    unsigned sectors=fixture ? D48_DISK_SECTORS : v->disk_sectors;
    if ((uint8_t)f->tf.edx != 0x80 && !fixture) return disk_result(v, f, 1);
    switch (fn) {
    case 0: return disk_result(v, f, 0);
    case 1: return disk_result(v, f, v->disk_status);
    case 8: {
        unsigned cylinder = (sectors + 1007) / 1008 - 1;
        low(&f->tf.ecx, ((cylinder & 255) << 8) | ((cylinder >> 2) & 0xC0) | 63);
        low(&f->tf.edx, 0x0F00 | (v->conformance_media.mode ? 2 : 1));
        f->es = 0; low(&f->tf.edi, 0);
        return disk_result(v, f, 0);
    }
    case 0x15:
        if (fixture) { carry(f,false);ah(f,2);return 0; } /* removable, change line */
        low(&f->tf.ecx, sectors >> 16); low(&f->tf.edx, (uint16_t)sectors);
        carry(f, false); ah(f, 3); return 0;
    case 0x41:
        if ((uint16_t)f->tf.ebx != 0x55AA) return disk_result(v, f, 1);
        low(&f->tf.ebx, 0xAA55); low(&f->tf.ecx, 5);
        disk_result(v, f, 0); ah(f, 0x30); return 0;
    case 0x48: {
        uint16_t offset = f->tf.esi;
        uint32_t address = segptr(f->ds, offset);
        uint8_t length[2];
        if (dosvm_read(v, address, length, 2) || u16(length) < 26 || offset > 0x10000u - 26 ||
            !dosvm_range(v, address, 26, true) || !dosvm_user_buffer(v, address, 26)) return disk_result(v, f, 1);
        memset(packet, 0, sizeof(packet));
        w16(packet, 26); w16(packet + 2, fixture ? 6 : 2);
        w32(packet + 4, (sectors + 1007) / 1008);
        w32(packet + 8, 16); w32(packet + 12, 63);
        w32(packet + 16, sectors); w16(packet + 24, 512);
        return disk_result(v, f, dosvm_write(v, address, packet, 26) ? 1 : 0);
    }
    case 2: case 3: case 4: {
        unsigned cylinder = ((f->tf.ecx >> 8) & 255) | ((f->tf.ecx & 0xC0) << 2);
        unsigned sector = f->tf.ecx & 63, head = (f->tf.edx >> 8) & 255;
        if (!sector || sector > 63 || head >= 16 || cylinder >= (sectors + 1007) / 1008)
            return disk_result(v, f, 4);
        lba = (cylinder * 16 + head) * 63 + sector - 1;
        amount = count;
        uint16_t off = f->tf.ebx;
        buffer = segptr(f->es, off);
        if (amount * 512u > 0x10000u - off) return disk_result(v, f, 9);
        break;
    }
    case 0x42: case 0x43: case 0x44: {
        uint16_t off = f->tf.esi;
        dap = segptr(f->ds, off);
        if (off > 0xFFF0 || dosvm_read(v, dap, packet, 16) || packet[0] != 16 || packet[1])
            return disk_result(v, f, 1);
        amount = u16(packet + 2);
        if (u32(packet + 12)) return disk_result(v, f, 4);
        lba = u32(packet + 8);
        uint16_t offset = u16(packet + 4);
        buffer = segptr(u16(packet + 6), offset);
        if (amount * 512u > 0x10000u - offset || !dosvm_range(v, dap, 16, true) || !dosvm_user_buffer(v, dap, 16))
            return disk_result(v, f, 9);
        break;
    }
    case 0x16: return disk_result(v,f,fixture ? 0 : 1); /* stable fresh media */
    default: return disk_result(v, f, 1);
    }
    /* Complete preflight before any sector is read/written or any DAP changed. */
    if (!amount || amount > 127 || lba >= sectors || amount > sectors - lba)
        return disk_result(v, f, 4);
    if (!verify && (!dosvm_range(v, buffer, amount * 512u, !write) ||
                    (!write && !dosvm_user_buffer(v, buffer, amount * 512u))))
        return disk_result(v, f, 9);
    unsigned completed = 0;
    int error = 0;
    for (; completed < amount; completed++) {
        if (fixture) {
            error=write ? -FS_EROFS : d48_sector(&v->conformance_media,lba+completed,v->sector,true);
            if (!error && !verify) error=dosvm_write(v,buffer+completed*512,v->sector,512);
        } else if (write) {
            error = dosvm_read(v, buffer + completed * 512, v->sector, 512);
            if (!error) error = dosvm_disk_write(v, lba + completed, v->sector);
        } else {
            error = dosvm_disk_read(v, lba + completed, v->sector);
            if (!error && !verify) error = dosvm_write(v, buffer + completed * 512, v->sector, 512);
        }
        if (error) break;
        dosvm_fullscreen_io_progress(v);
    }
    if (dap) {
        uint16_t done = completed;
        dosvm_write(v, dap + 2, &done, 2);
    } else f->tf.eax = (f->tf.eax & ~255u) | completed;
    return disk_result(v, f, error ? 0x20 : 0);
}

static int memory_bios(struct dosvm *v, struct v86_frame *f)
{
    unsigned ax=(uint16_t)f->tf.eax, fn=ax>>8;
    carry(f,false);
    if (ax>=0x2400 && ax<=0x2403) {
        if (ax==0x2400 || ax==0x2401) {
            if (dosvm_set_a20(v,ax==0x2401)) { ah(f,0x86); carry(f,true); }
            else ah(f,0);
        } else if (ax==0x2402) low(&f->tf.eax,v->a20);
        else { low(&f->tf.ebx,3); ah(f,0); }
        return 0;
    }
    if (fn==0x88 || ax==0xE801) {
        unsigned kb=64+v->memory.quota/1024;
        if (fn==0x88) low(&f->tf.eax,kb);
        else {
            unsigned below=kb>15360 ? 15360 : kb, above=kb>15360 ? (kb-15360)/64 : 0;
            low(&f->tf.eax,below); low(&f->tf.ecx,below); low(&f->tf.ebx,above); low(&f->tf.edx,above);
        }
        return 0;
    }
    if (ax==0xE820) {
        /* Describe only private guest RAM; no host E820 or allocator frames. */
        static const uint32_t starts[]={0,0xA0000,0x100000,0x10FFF0,VM_POOL_BASE};
        uint32_t lengths[]={0xA0000,0x60000,0xFFF0,0x10,v->memory.quota};
        unsigned index=f->tf.ebx, count=v->memory.quota ? 5 : 4;
        if (f->tf.edx!=0x534D4150 || f->tf.ecx<20 || index>=count ||
            !vm_buffer(v,f->es,f->tf.edi,f->tf.ecx>=24 ? 24 : 20,true)) goto unsupported;
        uint8_t map[24]={0};
        vm_w32(map,starts[index]); vm_w32(map+8,lengths[index]);
        vm_w32(map+16,index==1 || index==3 ? 2 : 1); vm_w32(map+20,1);
        unsigned size=f->tf.ecx>=24 ? 24 : 20;
        if (dosvm_write(v,vm_ptr(f->es,f->tf.edi),map,size)) goto unsupported;
        f->tf.eax=0x534D4150; f->tf.ecx=size; f->tf.ebx=++index<count ? index : 0;
        return 0;
    }
    if (fn==0x87) {
        uint8_t table[32]; uint32_t base[2];
        unsigned bytes=(uint16_t)f->tf.ecx*2u;
        if (!vm_buffer(v,f->es,f->tf.esi,sizeof(table),false) ||
            dosvm_read(v,vm_ptr(f->es,f->tf.esi),table,sizeof(table))) goto unsupported;
        for (unsigned i=0;i<2;i++) {
            const uint8_t *d=table+16+i*8;
            uint32_t limit=vm_u16(d)|((uint32_t)(d[6]&15)<<16);
            if (d[6]&0x80) limit=(limit<<12)|0xFFF;
            unsigned access=d[5];
            if ((access&0x90)!=0x90 || (access&8) || (access&4) || (i && !(access&2)) ||
                (bytes && bytes-1>limit)) goto unsupported;
            base[i]=vm_u16(d+2)|((uint32_t)d[4]<<16)|((uint32_t)d[7]<<24);
        }
        bool enabled=v->a20;
        if (dosvm_set_a20(v,true)) goto unsupported;
        int e=dosvm_copy_region(v,base[0],base[1],bytes,false);
        dosvm_set_a20(v,enabled);
        if (e) goto unsupported;
        ah(f,0); return 0;
    }
unsupported:
    ah(f,0x86); carry(f,true); return 0;
}

/* Preserve the guest oscillator's BIOS phase even when wall compensation
 * is needed. Every guest 65536-clock wrap increments BDA; wall correction
 * only adds whole ticks, never moves that phase backwards or replays ISRs.
 * Both clocks use the same oscillator frequency, without 1193/ms rounding. */
void dosvm_bios_clock(struct dosvm *v)
{
    uint32_t flags = irq_save();
    uint64_t now = g_ticks, elapsed = now - v->bios_tick_at;
    v->bios_tick_at = now;
    uint64_t fraction = elapsed % 1000u * DOSVM_PIT_HZ + v->bios_fraction;
    v->bios_wall_clocks += elapsed / 1000u * DOSVM_PIT_HZ + fraction / 1000u;
    v->bios_fraction = fraction % 1000u;
    uint64_t previous = v->bios_elapsed_ticks;
    v->bios_elapsed_ticks += v->bios_guest_pending;
    v->bios_guest_pending = 0;
    uint64_t wall = v->bios_wall_clocks / 65536u;
    if (v->bios_elapsed_ticks < wall) v->bios_elapsed_ticks = wall;
    uint64_t ticks = v->bios_elapsed_ticks - previous + v->bios_ticks;
    v->midnight += (uint8_t)(ticks / 0x1800B0u);
    uint32_t count = ticks % 0x1800B0u;
    if (count != v->bios_ticks) {
        v->bios_ticks = count;
        dosvm_write(v, 0x46C, &v->bios_ticks, 4);
    }
    if (ticks >= 0x1800B0u)
        dosvm_write(v, 0x470, &v->midnight, 1);
    irq_restore(flags);
}

/* fx-fsload: INT 21h AH=2Ch (Get Time) from a DPMI client. Warcraft II polls
 * it about 5000 times a second; each call was reflected to real mode, ran
 * the CiukiDOS kernel's dispatcher, its CLOCK$ driver and INT 1Ah and came
 * back: 24916 pm_int exits and 811 ms of monitor time per 5 s on the T23
 * (trial 712f000a), about 32 us a call. Windows 98's DPMI host reflects the
 * call to the V86 DOS as well (MS-DOS API Extensions for DPMI Hosts: no
 * pointer, plain reflection); here it is answered when that reflection
 * could only reach this monitor's own clock: the real-mode INT 21h vector
 * is still the kernel's (no TSR hook) and INT 1Ah is still the BIOS stub.
 * The value is the one the kernel's driver computes from the same BIOS
 * tick count at 40:6Ch (FreeDOS 2043 sysclk.c, clk_driver C_INPUT, 32-bit
 * arithmetic, CH=hour CL=minute DH=second DL=hundredths, AL unchanged).
 * A pending midnight flag (40:70h) is left to the real-mode path, whose
 * INT 1Ah AH=00h consumes it and advances the kernel's day count
 * (rdpcclk.asm), so the date rolls over exactly as before. */
bool dosvm_dos_time(struct dosvm *v, struct v86_frame *f)
{
    uint32_t i21, i1a;
    if (!dosvm_file_kernel_int21 || dosvm_read(v, 0x21 * 4, &i21, 4) || dosvm_read(v, 0x1A * 4, &i1a, 4) ||
        i1a != (0xF000u << 16 | 0x1A * 16) || !dosvm_file_kernel_int21(v, i21)) return false;
    dosvm_pit_sync(v);
    dosvm_bios_clock(v);
    if (v->midnight) return false;
    uint32_t ticks = 5 * v->bios_ticks;
    ticks = ((ticks / 59659u) << 16) + ((ticks % 59659u) << 16) / 59659u;
    unsigned minutes = ticks / 6000, rest = ticks % 6000;
    low(&f->tf.ecx, (uint16_t)((minutes / 60) << 8 | minutes % 60));
    low(&f->tf.edx, (uint16_t)((rest / 100) << 8 | rest % 100));
    return true;
}
/* fx-claude-dosperf: INT 1Ah AH=00h (Get System Time) from a DPMI client.
 * The default protected-mode handler reflects it to real mode, where the
 * BIOS stub at F000:01A0 runs this monitor's own service (case 0x1A
 * below): answered here, with the same registers (CX:DX from the tick
 * count, AL the consumed midnight flag, CF clear), only while that vector
 * is still the stub (no TSR hook) so the reflection could reach nothing
 * else. Other functions keep the reflection. */
bool dosvm_bios_time(struct dosvm *v, struct v86_frame *f)
{
    uint32_t i1a;
    if (((f->tf.eax >> 8) & 255u) != 0 || dosvm_read(v, 0x1A * 4, &i1a, 4) ||
        i1a != (0xF000u << 16 | 0x1A * 16)) return false;
    return dosvm_bios(v, f, 0x1A) == 0;
}
/* PIF prevent-detection: Microsoft SDK Q75338 (validation/fx-bc-dos.md).
 * Hidden is the pre-existing default and preserves every register. The
 * visible compatibility version is Windows 98 enhanced mode, not a VxD
 * service directory or permission to load another operating system. */
int dosvm_windows_multiplex(struct dosvm *v,struct v86_frame *f)
{
    unsigned ax=(uint16_t)f->tf.eax;
    if ((ax!=0x1600 && ax!=0x160a) || !v->detect_windows) return -ENOSYS;
    low(&f->tf.eax,ax==0x1600 ? 0x0a04 : 0);
    if (ax==0x160a) { low(&f->tf.ebx,0x040a); low(&f->tf.ecx,3); }
    return 0;
}
int dosvm_windows_reflect(struct dosvm *v,struct v86_frame *f,uint16_t image)
{
    struct v86_frame returned=*f;
    int e=dosvm_windows_multiplex(v,&returned);
    if (e) return e;
    returned.tf.cs=0xf000; returned.tf.eip=DPMI_RM_RETURN;
    low(&returned.tf.user_esp,(uint16_t)(returned.tf.user_esp+6));
    returned.tf.eflags=(returned.tf.eflags&~0x0cd5u)|(image&0x0cd5u)|V86_VM|V86_IF|2u;
    v86_set_vif(&v->monitor,(image&V86_IF)!=0); *f=returned;
    return 0;
}
int dosvm_bios(struct dosvm *v, struct v86_frame *f, uint8_t vector)
{
    uint16_t ax = f->tf.eax;
    uint8_t fn = ax >> 8;
    switch (vector) {
    case 8: {
        dosvm_pit_sync(v);
        dosvm_bios_clock(v);
        return 0;
    }
    case 9: return dosvm_kbd_bios(v);
    case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F: {
        /* Default unused master IRQ handlers own their EOI, just as a
         * firmware handler does. A specific EOI preserves any unrelated
         * ISR bit; spurious IRQ7 has no ISR7 and needs no EOI. */
        uint32_t eoi = 0x60u | (vector - 8);
        if (v->monitor.pic[0].isr & (1u << (vector - 8)))
            dosvm_io(v, 0x20, 1, true, &eoi);
        return 0;
    }
    case 0x70: case 0x71: case 0x72: case 0x73:
    case 0x74: case 0x75: case 0x76: case 0x77: {
        /* Slave first, then cascade. A spurious IRQ15 owns only the
         * master's cascade service bit (Intel 8259A). */
        uint32_t eoi = 0x60u | (vector - 0x70);
        if (v->monitor.pic[1].isr & (1u << (vector - 0x70)))
            dosvm_io(v, 0xA0, 1, true, &eoi);
        eoi = 0x62;
        if ((v->monitor.pic[0].isr & 4u) &&
            (!v->monitor.pic[0].sfnm || !v->monitor.pic[1].isr))
            dosvm_io(v, 0x20, 1, true, &eoi);
        return 0;
    }
    case 0x33: return dosvm_mouse_bios(v, f);
    case 0x1C: return 0;
    case 0x10: return dosvm_vga_bios(v, f);
    case 0x11: {
        uint8_t equipment[2];
        int e = dosvm_read(v, 0x410, equipment, sizeof(equipment));
        if (e) return e;
        low(&f->tf.eax, u16(equipment)); return 0;
    }
    case 0x17: return dosvm_lpt_bios ? dosvm_lpt_bios(v,f) : 0;
    case 0x12: low(&f->tf.eax, v->conventional_kb ? v->conventional_kb : 640); return 0; /* fx-pif: PIF conventional total */
    case 0x13: {
        uint64_t begin = dosvm_perf_clock(), tick = g_ticks;
        int e = disk_bios(v, f);
        uint64_t us = g_tsc_per_ms ? (dosvm_perf_clock() - begin) * 1000 / g_tsc_per_ms :
                                   (g_ticks - tick) * 1000;
        unsigned bin = us < 100 ? 0 : us < 1000 ? 1 : us < 10000 ? 2 : us <= 50000 ? 3 : 4;
        uint32_t flags = irq_save();
        v->perf.interval[v->perf.active_interval].disk.latency[bin]++;
        irq_restore(flags);
        return e;
    }
    case 0x14: return dosvm_uart_bios(v,f);
    case 0x15:
        carry(f, false);
        if (fn == 0x84 && dosvm_joystick_bios) return dosvm_joystick_bios(v,f);
        if (fn == 0x86) {
            uint32_t us = ((uint32_t)(uint16_t)f->tf.ecx << 16) | (uint16_t)f->tf.edx;
            if (us > 60000000) { ah(f, 0x86); carry(f, true); return 0; }
            return dosvm_wait(v, false, deadline_after_ms((us + 999) / 1000));
        }
        return memory_bios(v,f);
    case 0x16:
        /* A PC keyboard BIOS permits hardware IRQs during the service,
         * including nonblocking AH=01h/11h checks (DOSBox CB_INT16 starts
         * with STI; SeaBIOS dequeue_key yields before testing the buffer).
         * Without that window an IF-clear BIOS polling loop can strand a
         * pending sound IRQ forever. The original INT frame still owns
         * the caller's IF; its IRET restores it, even when it was clear.
         * Research and independent regression: docs/validation/fx-rottirq.md. */
        v86_set_vif(&v->monitor, true);
        dosvm_input_poll(v);
        if (dosvm_keyboard_refresh(v)) return -EFAULT;
        if (fn == 0 || fn == 0x10 || fn == 1 || fn == 0x11) {
            bool peek = fn == 1 || fn == 0x11;
            if (!peek && !v->key_count) {
                int e = dosvm_kbd_irq_ready(v) ? 0 : dosvm_wait(v, true, 0);
                if (e) return e;
                /* A PC BIOS INT 16h AH=00h/10h enables interrupts and loops
                 * until IRQ1's INT 9 has stored a key (f3-acceptance.md,
                 * vm-window first QEMU run). The monitor
                 * cannot run that INT 9 while it blocks here, so with a key
                 * byte in the virtual 8042 (window input, f3-02) the call
                 * re-executes its own INT FEh at F000:0160 with the guest's
                 * IF set: the IRQ is delivered first, the guest INT 9 (ROM or
                 * DOS/TSR hook) fills the buffer, and the retried read takes
                 * the key. Timer/device/presentation wakes also retry with
                 * IF set so a guest timer handler runs even without input.
                 * Kernel typing fills the BIOS buffer directly. */
                if (!v->key_count) {
                    v86_set_vif(&v->monitor, true);
                    f->tf.eip -= 2;
                    return 0;
                }
            }
            f->tf.eflags = (f->tf.eflags & ~V86_ZF) | (!v->key_count ? V86_ZF : 0);
            if (v->key_count) {
                low(&f->tf.eax, v->keyboard[v->key_head]);
                if (!peek && v->launch_armed && !v->launch_exec && (uint8_t)f->tf.eax == '\r')
                    v->launch_enter_consumed = true;
                if (!peek) {
                    v->key_head = (v->key_head + 1) % 16; v->key_count--;
                    uint16_t head = 0x1E + v->key_head * 2;
                    if (dosvm_write(v, 0x41A, &head, 2)) return -EFAULT;
                }
            }
            return 0;
        }
        if (fn == 2 || fn == 0x12) { low(&f->tf.eax, v->kbd.shift); return 0; }
        if (fn == 5) { low(&f->tf.eax, dosvm_keyboard(v->info.key, f->tf.ecx) ? 0 : 1); return 0; }
        carry(f, true); return 0;
    case 0x19: dosvm_stop(v->info.key, DOSVM_RESET); return 0;
    case 0x1A:
        dosvm_pit_sync(v);
        dosvm_bios_clock(v);
        if (fn == 0) {
            low(&f->tf.ecx, v->bios_ticks >> 16); low(&f->tf.edx, v->bios_ticks);
            f->tf.eax = (f->tf.eax & ~255u) | v->midnight; v->midnight = 0;
            dosvm_write(v, 0x470, &v->midnight, 1); carry(f, false); return 0;
        }
        if (fn == 1) {
            v->bios_ticks = (((uint32_t)(uint16_t)f->tf.ecx << 16) | (uint16_t)f->tf.edx) % 0x1800B0;
            v->bios_fraction = 0;
            v->bios_wall_clocks = v->bios_elapsed_ticks = 0;
            v->bios_guest_pending = 0;
            dosvm_write(v, 0x46C, &v->bios_ticks, 4); carry(f, false); return 0;
        }
        int64_t local, changed;
        bool real = vm_local(v, &local);
        if (fn == 2 && real) {
            uint16_t cx, dx; dosvm_rtc_time(local, &cx, &dx);
            low(&f->tf.ecx, cx); low(&f->tf.edx, dx); carry(f, false); return 0;
        }
        if (fn == 4 && real) {
            uint16_t cx, dx; dosvm_rtc_date(local, &cx, &dx);
            low(&f->tf.ecx, cx); low(&f->tf.edx, dx); carry(f, false); return 0;
        }
        /* G1: DOS TIME/DATE move this VM's clock only (time_offset). */
        if ((fn == 3 || fn == 5) && real) {
            bool ok = fn == 3 ? dosvm_rtc_set_time(local, (uint16_t)f->tf.ecx, (uint16_t)f->tf.edx, &changed)
                              : dosvm_rtc_set_date(local, (uint16_t)f->tf.ecx, (uint16_t)f->tf.edx, &changed);
            if (ok) v->time_offset += changed - local;
            carry(f, !ok); return 0;
        }
        if (fn == 2) {
            uint32_t seconds = (v->clock_ms / 1000) % 86400;
            low(&f->tf.ecx, ((uint16_t)bcd(seconds / 3600) << 8) | bcd(seconds / 60 % 60));
            low(&f->tf.edx, (uint16_t)bcd(seconds % 60) << 8); carry(f, false); return 0;
        }
        if (fn == 4) {
            unsigned year, month, day;
            vm_date(v->clock_ms / 86400000, &year, &month, &day);
            low(&f->tf.ecx, ((uint16_t)bcd(year / 100) << 8) | bcd(year % 100));
            low(&f->tf.edx, ((uint16_t)bcd(month) << 8) | bcd(day)); carry(f, false); return 0;
        }
        ah(f, 0x86); carry(f, true); return 0;
    case 0x28: return 0; /* DOS idle callout: the default handler preserves all registers */
    case 0x2F:
        if (ax==0x1600 || ax==0x160a) {
            (void)dosvm_windows_multiplex(v,f); return 0; /* hidden: unchanged ROM default */
        }
        if (ax == 0x1680) f->tf.eax &= ~255u; /* supported; slice released at INT reflection */
        else if (ax == 0x1687) low(&f->tf.eax, 0xFFFF); /* DPMI not implemented/advertised */
        else if (ax == 0x1686) low(&f->tf.eax, 1);
        else dosvm_xms_multiplex(v, f); /* reflected calls that reach the ROM default */
        return 0;
    case 0x67: return dosvm_ems(v,f);
    default:
        if (vector < 8) return -EFAULT;
        carry(f, true); ah(f, 0x86); return 0;
    }
}

int dosvm_bios_init(struct dosvm *v)
{
    uint8_t *rom = P2V(v->frames[0xF0]);
    for (unsigned i = 0; i < 256; i++) {
        uint16_t entry[2] = {i * 16, 0xF000};
        if (dosvm_write(v, i * 4, entry, sizeof(entry))) return -EFAULT;
        /* All 256 stubs fit the first ROM page, kept supervisor-write-protected. */
        rom[i * 16] = 0xCD; rom[i * 16 + 1] = 0xFE; rom[i * 16 + 2] = 0xCF;
    }
    static const uint8_t timer[] = {0xCD,0xFE,0x50,0xB0,0x20,0xE6,0x20,0x58,0xCD,0x1C,0xCF};
    memcpy(rom + 8 * 16, timer, sizeof(timer));
    bda16(v, 0x410, 0x822); bda16(v, 0x413, v->conventional_kb ? v->conventional_kb : 640);
    bda16(v, 0x41A, 0x1E); bda16(v, 0x41C, 0x1E);
    bda16(v, 0x480, 0x1E); bda16(v, 0x482, 0x3E);
    uint8_t mode = 3, rows = 24, disks = 1;
    dosvm_write(v, 0x449, &mode, 1); bda16(v, 0x44A, 80); bda16(v, 0x44C, 4000);
    dosvm_write(v, 0x484, &rows, 1); dosvm_write(v, 0x475, &disks, 1);
    bda16(v, 0x485, 16);
    /* G1: the tick count starts at the local time of day, as after POST. */
    int64_t local;
    v->bios_tick_at = g_ticks;
    if (vm_local(v, &local)) { v->bios_ticks = dosvm_rtc_ticks(local); dosvm_write(v, 0x46C, &v->bios_ticks, 4); }
    for (unsigned i = 0; i < 2000; i++) v->text[i] = 0x0720;
    /* Text output belongs to the VGA model (dosvm_vga_init); no text buffer flush. */
    static const uint8_t keyboard_irq[] = {0xCD,0xFE,0x50,0xB0,0x20,0xE6,0x20,0x58,0xCF};
    memcpy(rom + 9 * 16, keyboard_irq, sizeof(keyboard_irq));
    uint8_t *callback_rom = (uint8_t *)P2V(v->frames[0xF1]) + (DOSVM_MOUSE_RETURN & 0xFFF);
    callback_rom[0] = 0xCD; callback_rom[1] = 0xFD; callback_rom[2] = 0xF4;
    if (dosvm_lpt_init) { int e=dosvm_lpt_init(v); if (e) return e; }
    if (dosvm_file_rom_init) dosvm_file_rom_init(v);
    if (dosvm_netbios_rom_init) dosvm_netbios_rom_init(v); /* fx-bc-nw3: INT 5Ch poll/post ROM */
    return 0;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static bool ready_record(struct dosvm *v)
{
    /* Fixed positional guest report. Values come from DOS calls, not guesses. */
    if (v->line_length != 26 || memcmp(v->line, "DOSREADY ", 9) ||
        v->line[11] != '.' || memcmp(v->line + 14, " free=", 6) ||
        v->line[24] != ' ' || v->line[25] < 'A' || v->line[25] > 'Z') return false;
    unsigned major = 0, minor = 0, paragraphs = 0;
    for (unsigned i = 9; i < 24; i++) {
        if (i == 11 || i == 14 || (i >= 15 && i < 20)) continue;
        int d = hex_digit(v->line[i]);
        if (d < 0) return false;
        if (i < 11) major = major * 16 + d;
        else if (i < 14) minor = minor * 16 + d;
        else paragraphs = paragraphs * 16 + d;
    }
    if (!major || !paragraphs || paragraphs > 0xA000) return false;
    if (!v->info.dos_ready && dosvm_mouse_install(v)) return false;
    v->info.dos_major = major; v->info.dos_minor = minor;
    v->info.free_paragraphs = paragraphs; v->info.drive = v->line[25] - 'A';
    v->info.dos_ready = true;
    v->info.state = DOSVM_RUNNABLE;
    dosvm_kbd_ahead_open(v);   /* fx-b2acc: what was typed while DOS booted reaches the prompt */
    dosvm_present_notify(v);
    return true;
}
void dosvm_expect(struct dosvm *v, const char *name)
{
    unsigned n = 0;
    while (name && name[n] && n + 1 < sizeof(v->verdict_name)) { v->verdict_name[n] = name[n]; n++; }
    v->verdict_name[n] = 0;
    v->info.verdict_done = v->info.verdict_pass = false;
    memset(v->info.verdict_detail, 0, sizeof(v->info.verdict_detail));
    v->verdict_text_valid = false;
}
/* The verdict line is the payload's own record-port write: the screen is
 * exactly what the payload left (RUNREC: the child's output and its line),
 * whatever the controller's polling cadence. Kernel reads peek (no latch). */
static void verdict_screen(struct dosvm *v)
{
    v->verdict_text_valid = !dosvm_read(v, 0xB8000, v->verdict_text, sizeof(v->verdict_text));
}
const uint16_t *dosvm_verdict_text(const struct dosvm *v)
{
    return v->verdict_text_valid ? v->verdict_text : 0;
}
static void verdict_line(struct dosvm *v)
{
    unsigned n = 0;
    while (v->verdict_name[n]) n++;
    if (!n || v->info.verdict_done || v->line_length < n + 5 || memcmp(v->line, v->verdict_name, n) || v->line[n] != ' ')
        return;
    const char *rest = v->line + n + 1;
    unsigned left = v->line_length - n - 1;
    if (left == 4 && !memcmp(rest, "PASS", 4)) {
        v->info.verdict_done = v->info.verdict_pass = true;
        verdict_screen(v);
        return;
    }
    if (left < 4 || memcmp(rest, "FAIL", 4)) return;
    verdict_screen(v);
    v->info.verdict_done = true;
    v->info.verdict_pass = false;
    unsigned k = 0;
    for (unsigned i = 5; i < left && k + 1 < sizeof(v->info.verdict_detail); i++) {
        char c = rest[i];
        v->info.verdict_detail[k++] = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ? c : '_';
    }
}
int dosvm_record_byte(struct dosvm *v, uint8_t byte)
{
    if (v->info.state >= DOSVM_STOPPING) return -V86_EIO;
    if (byte == 13) return 0;
    if (byte != 10) {
        if (byte < 32 || byte > 126 || v->line_length == 80) v->line_bad = true;
        else if (!v->line_bad) v->line[v->line_length++] = byte;
        return 0;
    }
    if (g_ticks - v->record_window >= 1000) { v->record_window = g_ticks; v->record_lines = 0; }
    if (v->line_bad || !v->line_length || v->record_lines >= 16) v->info.dropped_records++;
    else {
        static const char hex[] = "0123456789abcdef";
        ready_record(v);
        /* A fixture result is data, not an injected CIUKI_TEST envelope.
         * The controller also checks kernel-side dispatch coverage/cleanup. */
        if (v->line_length == 13 && !memcmp(v->line,"VMMEMORY PASS",13)) {
            v->info.memory_done=true; v->info.memory_pass=true;
        } else if (v->line_length >= 13 && !memcmp(v->line,"VMMEMORY FAIL",13)) {
            v->info.memory_done=true; v->info.memory_pass=false;
        }
        /* f3-02 VMVIDEO.COM stage latch: "VMVIDEO s f", s 1-6, f hex flags. */
        if (v->line_length == 11 && !memcmp(v->line, "VMVIDEO ", 8) && v->line[9] == ' ' &&
            v->line[8] >= '1' && v->line[8] <= '6' && hex_digit(v->line[10]) >= 0) {
            v->info.video_flags = (uint32_t)hex_digit(v->line[10]);
            v->info.video_stage = (uint32_t)(v->line[8] - '0');
        }
        verdict_line(v);
        /* AREAIDLE reports guest progress; the kernel independently attests
         * focus/background policy and new empty-INT16 idle blocks. A launch
         * or pre-existing idle shell count is insufficient. */
        if(v->line_length==14 && !memcmp(v->line,"AREAIDLE BEGIN",14))
            dosvm_area_begin(&v->area_runtime,g_ticks);
        if(v->line_length==13 && !memcmp(v->line,"AREAIDLE TICK",13)) {
            struct dosvm_key focus=dosvm_focused_key();
            bool focused=focus.id==v->info.key.id && focus.generation==v->info.key.generation;
            dosvm_area_tick(&v->area_runtime,g_ticks,focused,v->fullscreen_suspended || v->fullscreen_pause);
        }
        if(v->line_length==13 && !memcmp(v->line,"AREAIDLE POLL",13))
            dosvm_area_poll(&v->area_runtime,v->idle.count[DOSVM_IDLE_16]);
        if(v->line_length==13 && !memcmp(v->line,"AREAIDLE PASS",13)) {
            bool pass=dosvm_area_finish(&v->area_runtime,v->idle.count[DOSVM_IDLE_16]);
            klog("[dosarea] vm=%u gen=%u result=%s background_ticks=%u idle16=%u sensitivity=%u",
                v->info.key.id,v->info.key.generation,pass ? "pass":"fail",v->area_runtime.background_ticks,
                v->area_runtime.idle_delta,v->window_idle ? v->window_idle-1u:50u);
        }
        /* Independent acceptance fixtures: expose a short every-boot result
         * without requiring verbose CIUKI_TEST guest envelopes. Guest text
         * remains data; the runner separately pins/stages the executable. */
        static const char *const proof_names[] = {"GWPROOF", "PMWPROOF", "AREAMEM", "AREAIN", "AREALFN", "AREAIDLE",
                                                  "BPAUSE", "BPCHOICE", "BPANSWER"};
        for (unsigned i = 0; i < ARRAY_SIZE(proof_names); i++) {
            unsigned n = (unsigned)strlen(proof_names[i]);
            if (v->line_length == n + 5 && !memcmp(v->line, proof_names[i], n) &&
                (!memcmp(v->line + n, " PASS", 5) || !memcmp(v->line + n, " FAIL", 5)))
                klog("[dosproof] vm=%u gen=%u fixture=%s result=%s", v->info.key.id,
                     v->info.key.generation, proof_names[i], v->line[n+1] == 'P' ? "pass" : "fail");
        }
        if (v->record_observer) v->record_observer(v,v->line,v->line_length,v->record_arg);
        unsigned parts = (v->line_length + 47) / 48;
        for (unsigned part = 0; part < parts; part++) {
            char encoded[97];
            unsigned n = v->line_length - part * 48;
            if (n > 48) n = 48;
            for (unsigned i = 0; i < n; i++) {
                uint8_t b = v->line[part * 48 + i];
                encoded[i * 2] = hex[b >> 4]; encoded[i * 2 + 1] = hex[b & 15];
            }
            encoded[n * 2] = 0;
            if (rec_active()) rec_emit(dosvm_probe(v), "DATA", "group=guest vm=%u generation=%u part=%u parts=%u data=%s",
                     v->info.key.id, v->info.key.generation, part + 1, parts, encoded);
            else rec_diag(dosvm_probe(v), "group=guest vm=%u generation=%u part=%u parts=%u data=%s",
                     v->info.key.id, v->info.key.generation, part + 1, parts, encoded);
        }
        v->info.guest_records++; v->record_lines++;
    }
    v->line_length = 0; v->line_bad = false;
    return 0;
}

/* Shared scalar/hot PIC cycle: retain ICW reset, poll acknowledgement,
 * cascade and statistics even on the lean path. */
static int pic_io(struct dosvm *v, uint16_t port, bool write, uint32_t *value)
{
    uint32_t flags = irq_save();
    if (write && !(port & 1) && (*value & 0x10)) {
        /* ICW1 cancels latched requests, including those held outside
         * IRR until the current handler returns. */
        v->irq.owed &= port >= 0xA0 ? 0x00FFu : 0xFF00u;
        v->irq.owed_pulse &= port >= 0xA0 ? 0x00FFu : 0xFF00u;
        if (port < 0xA0) v->pit.owed = 0;
    }
    uint8_t b = dosvm_pic_register(&v->monitor.pic[port >= 0xA0], port & 1, write, (uint8_t)*value);
    dosvm_pic_cascade(&v->monitor);
    v->monitor.stats.io[V86_PIC]++;
    irq_restore(flags);
    if (!write) *value = b;
    return 0;
}

bool dosvm_io_hot(struct dosvm *v,uint16_t port,unsigned width,bool write,uint32_t *value,int *error)
{
    if (width!=1 || v->monitor.io!=dosvm_io || v->info.state>=DOSVM_STOPPING) return false;
    bool pit=port==0x40 || port==0x43;
    /* fx-exitcost: every OPL alias, reads too (the status polls of 220h,
     * 222h and 388h), through the same registered audio handler. */
    uint16_t sb=v->audio.sb.base;
    bool opl=(port>=0x388 && port<=0x38B) ||
        (sb && ((port>=sb && port<=sb+3) || port==sb+8 || port==sb+9));
    bool pic=port==0x20 || port==0x21 || port==0xA0 || port==0xA1;
    bool joy=port==0x201 && dosvm_joystick_port;
    if (!pit && !opl && !pic && !joy) return false;
    /* Reprogramming a timer retains the trace/validation path. The polling
     * loop's latch command has no programming or IRQ-delivery side effect. */
    if (pit && write && !(port==0x43 && !(*value&0xf0u))) return false;
    unsigned kind=pit ? 0 : 3, hint=v->port_hint[kind];
    dosvm_port_handler handler=pit ? dosvm_pit_port : joy ? dosvm_joystick_port : dosvm_audio_port;
    /* PIC is owned by the monitor itself; registered devices retain their
     * authoritative hint/handler checks, including a replaced game port.
     * fx-exitcost: a stale hint (the 388h and SB OPL3 ranges, DMA and MPU
     * ports share kind 3) is looked up as dosvm_io's registry search would
     * (registrations never overlap), so the next exit is hot again. */
    if (!pic && (hint>=DOSVM_PORTS || v->ports[hint].handler!=handler ||
        port<v->ports[hint].first || port>v->ports[hint].last)) {
        for (hint=0;hint<DOSVM_PORTS;hint++)
            if (v->ports[hint].handler && port>=v->ports[hint].first && port<=v->ports[hint].last) break;
        if (hint==DOSVM_PORTS || v->ports[hint].handler!=handler) return false;
        v->port_hint[kind]=(uint8_t)hint;
    }
    if (v->memory.pool.hold) v->memory.pool.effects++;
    /* fx-exitcost: the exit's first port handler is its handler phase. */
    bool first=v->perf.trap_active && !v->perf.io_valid;
    if (first) { v->perf.io_port=port; v->perf.io_valid=true; dosvm_perf_mark(v,DOSVM_PH_HANDLER); }
    v->perf.cause=(pit || pic) ? DOSVM_COST_PIT_PIC : DOSVM_COST_IO;
    uint32_t flags=irq_save();
    *error=pic ? pic_io(v,port,write,value) : handler(v,port,1,write,value,v->ports[hint].arg);
    irq_restore(flags); v->perf.io_fast_cycles++;
    if (first) dosvm_perf_mark(v,DOSVM_PH_DISPATCH);
    return true;
}
static int io_dispatch(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value);
/* fx-exitcost: the exit's first port access (the one it is attributed
 * to) is its handler phase, registry search included. */
int dosvm_io(void *arg, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    struct dosvm *v = arg;
    v->perf.io_dispatches++;
    if (v->info.state >= DOSVM_STOPPING) return -V86_EIO;
    /* f3-46: a device effect inside the transaction; a page wait after it
     * is counted as late (the prefault rules should keep it at zero). */
    if (v->memory.pool.hold) v->memory.pool.effects++;
    /* Attribute a batched exit to its first port. No extra clock per OUT. */
    if (!v->perf.trap_active || v->perf.io_valid) return io_dispatch(v, port, width, write, value);
    v->perf.io_port = port; v->perf.io_valid = true;
    dosvm_perf_mark(v, DOSVM_PH_HANDLER);
    int result = io_dispatch(v, port, width, write, value);
    dosvm_perf_mark(v, DOSVM_PH_DISPATCH);
    return result;
}
static int io_dispatch(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value)
{
    if (port == 0x20 || port == 0x21 || port == 0xA0 || port == 0xA1) {
        v->perf.cause = DOSVM_COST_PIT_PIC;
        if (width != 1) return -V86_EPERM;
        return pic_io(v, port, write, value);
    }
    /* The default PIT registration is stable across reads/latches. Keep
     * registration/unregistration authoritative (including custom handlers)
     * while avoiding the generic registry search for its cached owner. */
    unsigned pit = v->port_hint[0];
    if (port >= 0x40 && port <= 0x43 && pit < DOSVM_PORTS &&
        v->ports[pit].handler == dosvm_pit_port &&
        port >= v->ports[pit].first && port <= v->ports[pit].last) {
        v->perf.cause = DOSVM_COST_PIT_PIC;
        uint32_t flags = irq_save();
        int result = dosvm_pit_port(v, port, width, write, value, v->ports[pit].arg);
        irq_restore(flags);
        if (!result && write && (port != 0x43 || (((uint8_t)*value >> 6) < 3 && (*value & 0x30))))
            dosvm_trace(v, DOSVM_TRACE_PIT, &v->frame, port, (uint8_t)*value, 0);
        return result;
    }
    unsigned video = v->port_hint[2];
    if (write && width <= 2 &&
        (port == 0x3C4 || port == 0x3C5 || port == 0x3CE || port == 0x3CF) &&
        video < DOSVM_PORTS && v->ports[video].handler == dosvm_vga_port &&
        port >= v->ports[video].first && port <= v->ports[video].last) {
        v->perf.cause = DOSVM_COST_VGA_IO;
        return dosvm_vga_port(v, port, width, write, value, v->ports[video].arg);
    }
    unsigned kind = (port >= 0x40 && port <= 0x43) || port == 0x61 ? 0 :
        port == 0x60 || port == 0x64 ? 1 : port >= 0x3B0 && port <= 0x3DF ? 2 : 3;
    v->perf.cause = kind == 0 ? DOSVM_COST_PIT_PIC : kind == 1 ? DOSVM_COST_KBD :
        kind == 2 ? DOSVM_COST_VGA_IO : DOSVM_COST_IO;
    unsigned hint = v->port_hint[kind];
    if (!v->ports[hint].handler || port < v->ports[hint].first || port > v->ports[hint].last) hint = DOSVM_PORTS;
    for (unsigned n = 0; n < DOSVM_PORTS; n++) {
        unsigned i = hint < DOSVM_PORTS ? hint : n;
        if (v->ports[i].handler && port >= v->ports[i].first && port <= v->ports[i].last)
        {
            v->port_hint[kind] = (uint8_t)i;
            /* Device state shared with the dosvm_tick timer hook. */
            bool shared = v->ports[i].handler == dosvm_pit_port || v->ports[i].handler == dosvm_kbd_port ||
                          v->ports[i].handler == dosvm_audio_port;
            uint32_t flags = shared ? irq_save() : 0;
            int result = v->ports[i].handler(v, port, width, write, value, v->ports[i].arg);
            if (shared) irq_restore(flags);
            if (!result && write && ((port >= 0x40 && port <= 0x42) ||
                (port == 0x43 && ((uint8_t)*value >> 6) < 3 && (*value & 0x30))))
                dosvm_trace(v, DOSVM_TRACE_PIT, &v->frame, port, (uint8_t)*value, 0);
            return result;
        }
    }
    if (port == DOSVM_FAULT_PORT) return -V86_EPERM;
    if (port == DOSVM_RECORD_PORT || port == DOSVM_CONTROL_PORT) {
        if (width != 1 || !write) return -V86_EPERM;
        /* OUT passes the whole EAX (v86_emulate); only the written byte counts. */
        if (port == DOSVM_RECORD_PORT) return dosvm_record_byte(v, (uint8_t)*value);
        if ((uint8_t)*value != 0) return -V86_EPERM;
        return dosvm_stop(v->info.key, DOSVM_EXIT);
    }
    if (port == 0x92) {
        if (width != 1) return -V86_EPERM;
        if (!write) { *value = v->a20 ? 2 : 0; return 0; }
        if (*value & 1) return dosvm_stop(v->info.key, DOSVM_RESET);
        return dosvm_set_a20(v, *value & 2);
    }
    /* G1: the clock registers of the CMOS RTC, read-only, from the VM's
     * local clock; other CMOS bytes stay absent below. */
    if ((port == 0x70 || port == 0x71) && width == 1) {
        int64_t local; uint8_t b;
        if (port == 0x70) { if (write) { v->cmos_index = (uint8_t)*value; return 0; } }
        else if (!write && vm_local(v, &local) && dosvm_rtc_cmos(local, v->cmos_index, &b)) { *value = b; return 0; }
    }
    /* Absent devices: all-one reads, discarded writes, at the CPU width.
     * This includes UART, ATA, DMA, PCI, VGA and CMOS, never real access. */
    if (!write) *value = width == 4 ? UINT32_MAX : width == 2 ? 0xFFFF : 0xFF;
    return 0;
}
