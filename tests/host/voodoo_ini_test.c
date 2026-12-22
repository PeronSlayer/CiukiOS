/* SPDX-License-Identifier: MIT. Independent command traces and hostile-file
 * fixtures for the complete original non-Linux INI parser/interpreter. */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "third_party/glide3x/ciuki/ini.h"

struct memory { unsigned calls, fail, live; };
static void *allocate(void *ctx, size_t bytes)
{
    struct memory *m = ctx;
    if (++m->calls == m->fail) return NULL;
    void *p = malloc(bytes); if (p) m->live++;
    return p;
}
static void release(void *ctx, void *p)
{
    struct memory *m = ctx;
    assert(p && m->live); m->live--; free(p);
}
struct model { unsigned calls, reads, writes, fail; uint32_t registers[4], trace[2048]; };
static int read_dac(void *ctx, unsigned address, uint32_t *value)
{
    struct model *m = ctx;
    assert(address < 4 && m->calls < 2048);
    m->trace[m->calls++] = 0x10000u | address; m->reads++;
    if (m->calls == m->fail) return -5;
    *value = m->registers[address]; return 0;
}
static int write_dac(void *ctx, unsigned address, uint32_t value)
{
    struct model *m = ctx;
    assert(address < 4 && m->calls < 2048);
    m->trace[m->calls++] = 0x20000u | address << 8 | (value & 255u); m->writes++;
    if (m->calls == m->fail) return -5;
    m->registers[address] = value & 255u; return 0;
}
static struct cg_ini *parse(struct memory *m, int sst1, const char *text, int expected)
{
    struct cg_ini_memory mem = {m, allocate, release};
    struct cg_ini *c = (void *)(uintptr_t)1;
    int e = cg_ini_parse(&mem, sst1, text, strlen(text), &c);
    assert(e == expected && ((c != NULL) == !expected));
    return c;
}
static const char program[] =
    "# original six-op interpreter, with mixed case and whitespace\r\n"
    "[Voodoo2]\n SSTV2_GAMMA = 1.7\nFX_GLIDE_SWAPINTERVAL=0\n"
    "SSTV2_GAMMA=2.2\n[Ignored]\nX=wrong\n"
    "[DAC]\nmanufacturer=fixture\ndevice=test\ndetect=dacRd(0,0x55)\n"
    "setMemClk=16;dacWr(1,0x40);dacRdWr(1,0xf0,0x3);dacRdPush(1);dacWr(1,0);"
    "dacWrPop(2,0xf0,0x5);dacRd(2);dacRd(2,0x45)\n"
    "setVideo=640;480;60;1;dacWr(3,0xaa)\n"
    "setVideoMode=0;dacWr(3,0xbb)\n"
    "setVideoMode=1;dacRd(3,0x99)\nsetVideoMode=1;dacWr(3,0xcc)";
static void basic(void)
{
    struct memory mem = {0};
    struct cg_ini *c = parse(&mem, 0, program, 0);
    assert(!strcmp(cg_ini_get(c, "SSTV2_GAMMA"), "1.7")); /* original first match */
    assert(!strcmp(cg_ini_get(c, "FX_GLIDE_SWAPINTERVAL"), "0"));
    assert(!cg_ini_get(c, "X") && cg_ini_has_dac(c));
    struct model m = {.registers = {0x55}};
    struct cg_ini_dac dac = {&m, read_dac, write_dac};
    assert(cg_ini_run(c, &dac, CG_INI_MEMCLOCK, 16,0,0,0) == -19 && !m.calls);
    assert(!cg_ini_detect(c, &dac) && m.calls == 1);
    assert(!strcmp(cg_ini_manufacturer(c), "FIXTURE") && !strcmp(cg_ini_device(c), "TEST"));
    m.calls = m.reads = m.writes = 0;
    assert(!cg_ini_run(c, &dac, CG_INI_MEMCLOCK, 16,0,0,0));
    const uint32_t expected[] = {0x20140,0x10001,0x20143,0x10001,0x20100,0x20245,0x10002,0x10002};
    assert(m.calls == sizeof(expected)/sizeof(*expected) && !memcmp(m.trace, expected, sizeof expected));
    assert(!cg_ini_run(c, &dac, CG_INI_VIDEO, 640,480,60,1) && m.registers[3] == 0xaa);
    assert(!cg_ini_run(c, &dac, CG_INI_VIDEOMODE, 0,0,0,0) && m.registers[3] == 0xbb);
    assert(!cg_ini_run(c, &dac, CG_INI_VIDEOMODE, 1,0,0,0) && m.registers[3] == 0xcc); /* retry duplicate key */
    assert(cg_ini_run(c, &dac, CG_INI_VIDEO, 640,480,61,1) == -19);
    assert(cg_ini_run(c, &dac, (enum cg_ini_program)99, 0,0,0,0) == -19);
    for (unsigned fail = 1; fail <= 8; fail++) {
        m = (struct model){.fail = fail};
        assert(cg_ini_run(c, &dac, CG_INI_MEMCLOCK, 16,0,0,0) == -5 && m.calls == fail);
    }
    m = (struct model){.registers = {0x44}};
    assert(cg_ini_detect(c, &dac) == -19 && m.calls == 100 && !cg_ini_manufacturer(c));
    m = (struct model){.fail = 1};
    assert(cg_ini_detect(c, &dac) == -5 && m.calls == 1 && !cg_ini_device(c));
    cg_ini_destroy(c); assert(!mem.live);
    c = parse(&mem, 1, "[cfg]\nSST_GAMMA=1.5\n", 0);
    assert(!strcmp(cg_ini_get(c, "sst_gamma"), "1.5"));
    cg_ini_destroy(c); assert(!mem.live);
}
static void malformed(void)
{
    struct memory input_memory={0};
    struct cg_ini_memory input_callbacks={&input_memory,allocate,release};
    struct cg_ini *invalid_parser=(void *)(uintptr_t)1;
    assert(cg_ini_parse(&input_callbacks,0,"",CG_INI_MAX_TEXT+1u,&invalid_parser)==-22 && !invalid_parser);
    const char embedded_nul[]={'x',0,'y'};
    assert(cg_ini_parse(&input_callbacks,0,embedded_nul,sizeof embedded_nul,&invalid_parser)==-22 && !invalid_parser);
    assert(!input_memory.calls && !input_memory.live);
    static const char *const invalid[] = {
        "DEVICE=X", "DETECT=dacrd(0)", "SETVIDEO=1", "SETMEMCLK=1", "SETVIDEOMODE=1",
        "MANUFACTURER=X\nDETECT=x", "MANUFACTURER=X\nDETECT=dacwr(0,)",
        "MANUFACTURER=X\nDETECT=dacwr(4,1)", "MANUFACTURER=X\nDETECT=dacrd(-1)",
        "MANUFACTURER=X\nDETECT=dacwr(256,1)", "MANUFACTURER=X\nDETECT=dacrd(0,4294967296)",
        "MANUFACTURER=X\nDETECT=dacrd(0,1junk)", "MANUFACTURER=X\nDETECT=dacrd(0,0x)",
        "MANUFACTURER=X\nSETVIDEO=1;2;3;1", "MANUFACTURER=X\nSETMEMCLK=16",
        "MANUFACTURER=X\nSETVIDEOMODE=1", "MANUFACTURER=X\nBAD=x"
        ,"MANUFACTURER=X\n[DAC]\nDEVICE=missing manufacturer"
    };
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(*invalid); i++) {
        char text[1024]; snprintf(text, sizeof text, "[DAC]\n%s", invalid[i]);
        struct memory m = {0}; (void)parse(&m, 0, text, -22); assert(!m.live);
    }
    char text[4096];
    for (unsigned field = 0; field < 4; field++) {
        snprintf(text, sizeof text, "%s%s", field < 2 ? "[Voodoo2]\n" : "[DAC]\n",
            field == 0 ? "X=" : field == 1 ? "" : field == 2 ? "MANUFACTURER=" : "MANUFACTURER=X\nDEVICE=");
        size_t at = strlen(text);
        memset(text + at, 'a', 1000); text[at + 1000] = 0;
        if (field == 1) strcat(text, "=x");
        struct memory m = {0}; (void)parse(&m,0,text,-22); assert(!m.live);
    }
    /* Every possible allocation failure, including nested command lists. */
    struct memory count = {0}; struct cg_ini *c = parse(&count,0,program,0);
    unsigned calls = count.calls; cg_ini_destroy(c);
    for (unsigned fail = 1; fail <= calls; fail++) {
        struct memory m = {.fail=fail}; (void)parse(&m,0,program,-12); assert(!m.live);
    }
    uint32_t seed = 0x565341;
    for (unsigned iteration = 0; iteration < 2000; iteration++) {
        char fuzz[257]; unsigned n = iteration % 256;
        for (unsigned i=0;i<n;i++) { seed=seed*1664525u+1013904223u; fuzz[i]=(char)(1+seed%126); }
        fuzz[n]=0;
        struct memory m={0}; struct cg_ini_memory memory={&m,allocate,release}; c=NULL;
        (void)cg_ini_parse(&memory,0,fuzz,n,&c); cg_ini_destroy(c); assert(!m.live);
    }
}
static void stacks_and_large(void)
{
    /* A detect sequence may intentionally save a DAC value for a later
     * programming sequence. Retain the original successful cross-call stack. */
    struct memory saved_memory={0};
    struct cg_ini *saved=parse(&saved_memory,0,
        "[DAC]\nMANUFACTURER=X\nDETECT=dacrdpush(0);dacrd(0,85)\n"
        "SETMEMCLK=16;dacwrpop(1,255,2)",0);
    struct model saved_model={.registers={0x44}};
    struct cg_ini_dac saved_dac={&saved_model,read_dac,write_dac};
    assert(cg_ini_detect(saved,&saved_dac)==-19 && saved_model.calls==200);
    saved_model.registers[0]=0x55;
    assert(!cg_ini_detect(saved,&saved_dac));
    assert(!cg_ini_run(saved,&saved_dac,CG_INI_MEMCLOCK,16,0,0,0) && saved_model.registers[1]==0x57);
    unsigned before=saved_model.calls;
    assert(cg_ini_run(saved,&saved_dac,CG_INI_MEMCLOCK,16,0,0,0)==-19 && saved_model.calls==before);
    cg_ini_destroy(saved); assert(!saved_memory.live);
    for (unsigned pushes = 0; pushes <= 17; pushes++) {
        char text[16384]="[DAC]\nMANUFACTURER=X\nDETECT=dacrd(0,0)\nSETMEMCLK=16;";
        if (!pushes) strcat(text,"dacwrpop(1,255,1)");
        for (unsigned i=0;i<pushes;i++) strcat(text,"dacrdpush(0);");
        for (unsigned i=0;i<pushes;i++) strcat(text,"dacwrpop(1,255,1);");
        struct memory memory={0}; struct cg_ini *c=parse(&memory,0,text,0);
        struct model m={0}; struct cg_ini_dac dac={&m,read_dac,write_dac};
        assert(!cg_ini_detect(c,&dac));
        int expected=pushes && pushes<=16 ? 0 : -19;
        assert(cg_ini_run(c,&dac,CG_INI_MEMCLOCK,16,0,0,0)==expected);
        if (!pushes) assert(m.calls==1); /* underflow before DAC access */
        if (pushes==17) assert(m.calls==17); /* seventeenth push never reads */
        cg_ini_destroy(c); assert(!memory.live);
    }
    char text[16384]="[DAC]\nMANUFACTURER=X\nDETECT=dacrd(0,0)\nSETVIDEO=640;480;60;1;";
    for (unsigned i=0;i<256;i++) strcat(text,"dacwr(1,0xab);");
    struct memory memory={0}; struct cg_ini *c=parse(&memory,0,text,0);
    struct model m={0}; struct cg_ini_dac dac={&m,read_dac,write_dac};
    assert(!cg_ini_detect(c,&dac)); m.calls=0;
    assert(!cg_ini_run(c,&dac,CG_INI_VIDEO,640,480,60,1) && m.calls==256 && m.registers[1]==0xab);
    cg_ini_destroy(c); assert(!memory.live);
}
static void *thread(void *ctx) { (void)ctx; for(unsigned i=0;i<20;i++) basic(); return NULL; }
int main(int argc, char **argv)
{
    basic(); malformed(); stacks_and_large();
    pthread_t workers[4];
    for(unsigned i=0;i<4;i++) assert(!pthread_create(&workers[i],NULL,thread,NULL));
    for(unsigned i=0;i<4;i++) assert(!pthread_join(workers[i],NULL));
    for(int i=1;i<argc;i++) {
        FILE *f=fopen(argv[i],"rb"); assert(f); char *text=malloc(CG_INI_MAX_TEXT); assert(text);
        size_t n=fread(text,1,CG_INI_MAX_TEXT-1,f); assert(!ferror(f)); fclose(f); text[n]=0;
        struct memory m={0}; struct cg_ini *c=parse(&m,strstr(argv[i],"voodoo2.ini")==NULL,text,0);
        assert(cg_ini_has_dac(c)); cg_ini_destroy(c); assert(!m.live); free(text);
    }
    puts("original INI: six-op trace, duplicate keys, 100 retries, callback faults, allocation failures, 16 stack entries, 256 commands, fuzz and four concurrent instances PASS");
    return 0;
}
