"""PC Card ATA platform ownership on the production add/remove functions.

Only the kernel service boundary is faked. The function bodies are extracted
verbatim, as in the other host fixtures that cannot execute kernel CPU code.
No image, i386 runtime or leak-detector override.
"""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/pcmcia-platform'

FIXTURE = r'''
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/ata.h>
#include <ciuki/storage.h>
#include "src/kernel/drivers/pcmcia/platform.h"
#include "src/shared/device_text.h"

static struct ata_channel channel;
static unsigned allocated, freed, reserved, detached, removed;
static bool oom, no_slot, busy;
static const struct ata_port_ops pa_ops = {0};
static bool pa_member(unsigned irq, void *cookie) { (void)irq; (void)cookie; return false; }
static void *test_alloc(size_t bytes)
{ if (oom) return 0; allocated++; return calloc(1, bytes); }
static void test_free(void *p, size_t bytes) { assert(p && bytes); freed++; free(p); }
#define kpages_alloc test_alloc
#define kpages_free test_free
static const char model_raw[40]="  A_B=C\001\n  \0HIDDEN_\002       ";
static void observe_token(char *out,size_t cap,const char *in,size_t bound)
{ assert(bound==40 && !memcmp(in,model_raw,40));device_text_token(out,cap,in,bound); }
#define device_text_token observe_token
static char log_line[256];
void klog(const char *fmt, ...)
{ va_list ap;va_start(ap,fmt);vsnprintf(log_line,sizeof(log_line),fmt,ap);va_end(ap); }
int ata_hotplug_start(struct ata_channel *c,const bool keep[2])
{ assert(c==&channel && keep[0] && !keep[1]);return 0; }
int storage_add_removable(struct storage *s,struct blkdev *b)
{ (void)s;(void)b;abort(); }
int storage_activate_removable(struct storage *s,struct blkdev *b)
{ (void)s;(void)b;abort(); }

int ksnprintf(char *p, size_t n, const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); int r = vsnprintf(p, n, fmt, ap); va_end(ap); return r; }
int ata_hotplug_slot(void) { reserved++; return no_slot ? -FS_EBUSY : 2; }
struct ata_channel *ata_hotplug_channel(unsigned i) { assert(i == 2); return &channel; }
int ata_hotplug_init(struct ata_channel *c, unsigned i, const struct ata_port_ops *ops, void *ctx,
                     uint16_t cmd, uint16_t ctl, unsigned irq)
{
    assert(c == &channel && i == 2 && ops == &pa_ops && cmd == 0x300 && ctl == 0x30e && irq == 5);
    memset(c, 0, sizeof(*c)); c->port_ctx = ctx; c->index = i; return 0;
}
int pcp_irq_attach(unsigned irq, pcp_irq_fn fn, void *cookie, const char *owner, bool shared)
{ assert(irq == 5 && fn == pa_member && cookie == channel.port_ctx && !strcmp(owner, "ata2") && shared); return 0; }
void pcp_irq_detach(unsigned irq, void *cookie)
{ assert(irq == 5 && cookie == channel.port_ctx); detached++; }
int ata_hotplug_discover(struct ata_channel *c)
{ assert(c == &channel); c->devices[0].identified = true; return 1; }
void ata_hotplug_remove(struct ata_channel *c, bool surprise)
{ assert(c == &channel && surprise); removed++; c->hotplug_free = !busy; }
struct storage *storage_get(void) { return 0; }
int storage_remove_removable(struct storage *s, struct blkdev *b, bool surprise)
{ (void)s; (void)b; (void)surprise; assert(0); return 0; }
int pcp_ata_prepare_stop(void *const *channels, unsigned count)
{ assert(channels && count); return 0; } /* actual storage boundary tested separately */

#include "kernel_ata.inc"

int main(void)
{
    struct pcp_ata_unit units[2]; int error = 99;
    oom = true;
    assert(!pcp_ata_add(0x300, 0x30e, 5, false, units, &error) && error == -ENOMEM);
    assert(!reserved && !allocated && !freed);
    oom = false; no_slot = true;
    assert(!pcp_ata_add(0x300, 0x30e, 5, false, units, &error) && error == -EBUSY);
    assert(reserved == 1 && allocated == 1 && freed == 1);
    no_slot = false;
    void *ctx = pcp_ata_add(0x300, 0x30e, 5, true, units, &error);
    assert(ctx && !error && allocated == 2 && channel.port_ctx == ctx && units[0].present);
    memcpy(channel.devices[0].model,model_raw,40);
    const bool keep[2]={true,false};assert(!pcp_ata_start(ctx,keep));
    char expected[256];snprintf(expected,sizeof(expected),"[pccard] ata2 unit=0 model=__A_B_C____ removable drive=%d",-ENODEV);
    assert(!strcmp(log_line,expected)&&!memcmp(channel.devices[0].model,model_raw,40));
    busy = true;
    pcp_ata_remove(ctx, true);
    assert(removed == 1 && detached == 1 && freed == 1 && !channel.hotplug_free);
    /* A pending byte-transfer accessor still has its context after remove. */
    assert(((struct pck_ata *)channel.port_ctx)->bits8 && ((struct pck_ata *)channel.port_ctx)->base == 0x300);
    /* Once the held request ends, teardown can release the same context. */
    busy = false;
    pcp_ata_remove(ctx, true);
    assert(removed == 2 && detached == 1 && freed == allocated && channel.hotplug_free);
    puts("PASS PC Card ATA platform: OOM before slot reservation, no-slot cleanup, busy removal retains request context, drained removal frees it");
    return 0;
}
'''


class KernelAtaTests(unittest.TestCase):
    def test_storage_refusal(self):
        self.storage_case('refusal')

    def test_storage_reservation(self):
        self.storage_case('reservation')

    def test_storage_mutation(self):
        self.storage_case('mutation')

    def test_irreversible_replacement(self):
        self.storage_case('replacement')

    def test_storage_flush_refusal(self):
        self.storage_case('flush')

    def test_storage_surprise_cleanup(self):
        self.storage_case('surprise')

    def test_storage_stop_race_cleanup(self):
        self.storage_case('stop-race')

    def storage_case(self, case):
        OUT.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/drivers/pcmcia/kernel_platform.c').read_text()
        def definition(start):
            at = source.index('\n' + start) + 1
            end = source.index('\n}', at) + 2
            return source[at:source.index('\n', end) + 1]
        record = next(line for line in source.splitlines() if line.startswith('struct pck_ata {'))
        (OUT / 'kernel_ata_stop.inc').write_text(record + '\n' + '\n'.join(definition(s) for s in (
            'int pcp_ata_prepare_stop(', 'void pcp_ata_remove(')))
        recipe = __import__('runpy').run_path(str(ROOT / 'tests/host/fs/storage_transitions.py'))
        binary = OUT / 'kernel_ata_storage_test'
        detach = OUT / 'kernel_ata_detach.o'
        subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-ffreestanding', '-fno-builtin', '-ffunction-sections', '-fdata-sections',
                        '-Isrc/kernel/drivers/pcmcia/compat', '-Ithird_party/linux-pcmcia-6.12/include',
                        '-c', 'tests/host/pcmcia/kernel_ata_detach_test.c', '-o', str(detach)],
                       cwd=ROOT, check=True)
        subprocess.run(['clang', *recipe['COMMON'], '-fno-sanitize-recover=all',
                        '-Wl,--wrap=cache_fault_mark,--wrap=cache_media_lost,--wrap=fs_page_free',
                        '-I', str(OUT), *recipe['FS'], *recipe['EXTRA'],
                        'tests/host/pcmcia/kernel_ata_storage_test.c', str(detach), '-o', str(binary)],
                       cwd=ROOT, check=True)
        fixtures = OUT / 'fixtures'
        subprocess.run(['python3', '-B', 'tests/host/fs/fixtures.py', '--out', str(fixtures)],
                       cwd=ROOT, check=True, capture_output=True)
        try:
            result = subprocess.run([binary, *(fixtures / f'fat{n}.img' for n in (32, 16, 12)), case],
                                    cwd=ROOT, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS PC Card ATA storage:', result.stdout)
            print(result.stdout, end='')
        finally:
            __import__('shutil').rmtree(fixtures)

    def test_platform_lifetime(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/drivers/pcmcia/kernel_platform.c').read_text()
        def definition(start):
            at = source.index('\n' + start) + 1
            end = source.index('\n}', at) + 2
            return source[at:source.index('\n', end) + 1]
        record = next(line for line in source.splitlines() if line.startswith('struct pck_ata {'))
        (OUT / 'kernel_ata.inc').write_text(record + '\n' + '\n'.join(definition(s) for s in (
            'static void ata_string(', 'void *pcp_ata_add(', 'int pcp_ata_start(', 'void pcp_ata_remove(')))
        fixture = OUT / 'kernel_ata_test.c'
        fixture.write_text(FIXTURE)
        binary = OUT / 'kernel_ata_test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'),
                        str(fixture), '-o', str(binary)], check=True)
        result = subprocess.run([binary], check=True, capture_output=True, text=True, timeout=30)
        self.assertIn('PASS PC Card ATA platform:', result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
