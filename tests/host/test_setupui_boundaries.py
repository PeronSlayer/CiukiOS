"""Execute ATA evidence and Win32 fallback callers with adversarial identities.

Extract complete production function bodies verbatim, as the PC Card platform
fixture does. Only hardware/service dependencies are faked; no helper-only test.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def definition(path, start):
    source = (ROOT / path).read_text()
    at = source.index('\n' + start) + 1
    end = source.index('\n}', at) + 2
    return source[at:end] + '\n'


COMMON = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/abi.h>
#include "src/shared/device_text.h"
static const char raw[40]="  A_B=C\001\n  \0HIDDEN_\002       ";

'''


class CallerTests(unittest.TestCase):
    def run_caller(self, source):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='setupui-callers-', dir=parent) as work:
            work = Path(work)
            (work / 'test.c').write_text(COMMON + source)
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'),
                            str(work / 'test.c'), '-o', str(work / 'test')], check=True)
            subprocess.run([work / 'test'], check=True)

    def test_win32_cd_fallback(self):
        # Activate the native branch only for the extracted caller, retaining
        # the host libc headers. Stub names are macros, not libc replacements.
        self.run_caller(r'''
#include <fcntl.h>
#define WR_CD_DRIVES 16u
struct wr_cd_drive { unsigned channel,unit,letter;char vendor[9],product[17],revision[5]; };
static unsigned states,infos,closes;
static int test_open(const char *p,int flags)
{ assert(!strcmp(p,"/dev/media") && flags==(O_RDONLY|O_CLOEXEC));return 7; }
static int test_close(int fd) { assert(fd==7);closes++;return 0; }
static int ciuki_devctl(int fd,uint32_t op,void *v,uint32_t bytes)
{
    assert(fd==7);
    if(op==MEDIA_CD_STATE){
        struct ciuki_media_cd_state *s=v;assert(bytes==sizeof(*s));states++;
        s->present=s->slot==2;s->letter=3;return 0;
    }
    assert(op==MEDIA_CD_INFO);struct ciuki_media_cd_info *s=v;
    assert(bytes==sizeof(*s)&&s->slot==2);memcpy(s->model,raw,40);infos++;return 0;
}
static void hw_field(char *out,const uint8_t *in,unsigned n)
{ (void)out;(void)in;(void)n;assert(0); }
static const int wr_cd_inquiry_at_start=0;
#define open test_open
#define close test_close
#define __CIUKIOS__ 1
#undef __linux__
''' + definition('apps/w32srv/hardware.inc', 'unsigned wr_cd_probe(') + r'''
int main(void)
{
    struct wr_cd_drive out[2];memset(out,0xa5,sizeof(out));
    assert(wr_cd_probe(out,2)==1 && states==16 && infos==1 && closes==1);
    assert(out[0].channel==1 && out[0].unit==0 && out[0].letter==3);
    assert(!strcmp(out[0].product,"  A_B=C         "));
    assert(!strcmp(out[0].vendor,"ATAPI   ")&&!strcmp(out[0].revision,"    "));
    puts("PASS Win32 wr_cd_probe: real native fallback preserves underscores, stops at NUL, blanks controls/padding");
}
''')

    def test_ata_evidence_record(self):
        self.run_caller(r'''
#include <ciuki/ata.h>
#include <ciuki/sha256.h>
/* Tokens intentionally encode spaces and underscores alike. Observe the
 * helper's caller input too, so pre-conversion underscore rewriting fails. */
static inline void observe_token(char *out,size_t cap,const char *in,size_t bound)
{ assert(bound==40 && !memcmp(in,raw,40));device_text_token(out,cap,in,bound); }
#define device_text_token observe_token

static struct ata_device drive;
static struct ata_channel channel;
static char record[256];
static unsigned records;
static struct ata_device *disk(void) { return &drive; }
static int verdict(const char *n,bool ok,const char *r)
{ (void)n;(void)r;return !ok; }
static bool read_fault(struct ata_device *d,uint8_t *data)
{ (void)d;(void)data;assert(0);return false; }
uint64_t ata_command_count(void) { return 0; }
void sha256(const void *p,size_t n,uint8_t out[32])
{ (void)p;(void)n;(void)out;assert(0); }
void sha256_hex(const uint8_t hash[32],char out[65])
{ (void)hash;(void)out;assert(0); }
static void rec_emit(const char *name,const char *event,const char *fmt,...)
{
    assert(!strcmp(name,"ata"));
    if(!strcmp(event,"DATA") && strstr(fmt,"model=")){
        va_list ap;va_start(ap,fmt);vsnprintf(record,sizeof(record),fmt,ap);va_end(ap);records++;
    }
}
static int read_fail(struct blkdev *b,uint64_t lba,uint32_t n,void *data)
{ (void)b;(void)lba;(void)n;(void)data;return -1; }
''' + definition('src/kernel/drivers/ata_probe.c', 'static void ata_probe_model_token(')
             + definition('src/kernel/drivers/ata_probe.c', 'int probe_ata(') + r'''
int main(void)
{
    memcpy(drive.model,raw,40);drive.channel=&channel;drive.identified=true;
    drive.block.read=read_fail;
    assert(probe_ata()==1 && records==1);
    assert(!strcmp(record,"owner=ata0 generation=0 unit=0 model=__A_B_C____ identified=1"));
    assert(!memcmp(drive.model,raw,40));
    puts("PASS probe_ata: real key=value evidence caller bounds and converts identity");
}
''')


if __name__ == '__main__':
    unittest.main()
