/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: static census of the memory-destination instructions in
 * the NDIS images the production user-host loader accepts (read in place,
 * never copied or committed), and of each one through the production
 * mediated-store emulator (flags.c ndis_flags_page_fault).
 *
 * Usage: store_census <log file> <root>...; every .sys under each root that
 * imports NDIS.SYS (and nvnetbus.sys, the nForce bus driver) is loaded as
 * originals_load_test.c loads it, export drivers first. Each accepted image
 * (export drivers included: their code runs in the same host) is mapped a
 * second time, relocated, and walked by ndis_flags_sweep: the exact
 * instruction boundaries the flag patch walks (relocation operands, import
 * and debug data, switch tables and data islands excluded as it excludes
 * them). Every instruction with a memory destination (Intel SDM Vol. 2,
 * the instruction pages of each opcode) is tallied by form: its prefixes
 * (LOCK, REP/REPNE, operand/address size, segment), opcode and ModR/M
 * extension. A form "definitely" reaches a mediated page when its
 * displacement is a base-relocation operand (an absolute image address)
 * and the page holding the target carries both executable and writable
 * section bytes (user_memory.c seals every executable page read-only; the
 * writable bytes on it are what the emulator mediates).
 *
 * Every ModR/M, moffs and string store instance is then run once through
 * the production emulator in a synthetic host whose page 0 is such a page:
 * the instruction's own bytes (only a displacement rewritten when the
 * address is absolute), registers chosen so that the destination lands on
 * the mediated bytes, the fault reported at the destination. A mediated
 * instance must change nothing outside its destination and retire as the
 * SDM defines; a refused instance must leave memory, registers, virtual IF
 * and the STI shadow unchanged. Stack writes (PUSH, CALL, ENTER, PUSHA,
 * PUSH Sreg, far CALL) are classified by rule: the host's stacks are never
 * image pages. INS is mediated at its flag site (ndis_flags_breakpoint),
 * FS/GS stores reach the per-thread block (round 24), never an image page.
 *
 * The log keeps per-form counts, at most four example sites per form, and
 * the refused forms; its size is bounded by the form table (CENSUS_FORMS)
 * and the per-form example cap. */
#define _XOPEN_SOURCE 700
#include <assert.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>
#include "src/kernel/ndis/userhost.h"
#include "src/kernel/ndis/flags.h"
#include "src/kernel/ndis/scan.h"
#include "src/kernel/ndis/le.h"
#include "src/kernel/ndis/vxd.h"

/* ---- the loader, as originals_load_test.c drives it ---- */
static struct ndis_flag_table flag_table;
static struct ndis_flag_workspace flag_workspace;
static void *grow(void *ctx,uint32_t bytes) { (void)ctx;return malloc(bytes); }
static void shrink(void *ctx,void *p,uint32_t bytes) { (void)ctx;(void)bytes;free(p); }
static uint32_t next_base=0x00400000u;
static void *allocate(void *ctx,uint32_t preferred,uint32_t n,uint32_t *base)
{ (void)ctx;(void)preferred;void *p=calloc(1,n);*base=next_base;return p; }
static void release(void *ctx,void *p,uint32_t n) { (void)ctx;(void)n;free(p); }
static int resident(void *ctx,void *p,uint32_t n,uint32_t base) { (void)ctx;(void)p;(void)n;(void)base;return 1; }
static int user_import(void *ctx,const struct ndis_export *e,uint32_t *address)
{ (void)ctx;*address=0x10000000u+(uint32_t)(e->address&0x0fffffffu);return 1; }
static int seal_code(void *ctx,const struct pe_image *p) { (void)ctx;(void)p;return 1; }
static struct ndis_flag_table module_flags[NDIS_HOST_MODULES];
static struct ndis_flag_workspace module_workspace[NDIS_HOST_MODULES];
static struct { char folder[4096]; uint8_t *file[NDIS_HOST_MODULES]; uint32_t bytes[NDIS_HOST_MODULES];
                char name[NDIS_HOST_MODULES][NDIS_MODULE_NAME]; unsigned count; } fetched;
static int fetch(void *ctx,const char *module,const void **file,uint32_t *bytes)
{
    (void)ctx;
    for(unsigned i=0;i<fetched.count;i++) if(!strcmp(fetched.name[i],module)) { *file=fetched.file[i];*bytes=fetched.bytes[i];return 1; }
    if(fetched.count>=NDIS_HOST_MODULES) return 0;
    DIR *d=opendir(fetched.folder);if(!d) return 0;
    struct dirent *e;char path[4400];int found=0;
    while((e=readdir(d))) if(!strcasecmp(e->d_name,module)) { snprintf(path,sizeof(path),"%s/%s",fetched.folder,e->d_name);found=1;break; }
    closedir(d);
    if(!found) return 0;
    FILE *f=fopen(path,"rb");if(!f) return 0;
    struct stat st;if(fstat(fileno(f),&st) || st.st_size<=0 || st.st_size>(off_t)NDIS_IMAGE_LIMIT) { fclose(f);return 0; }
    uint8_t *b=malloc((size_t)st.st_size);size_t n=b?fread(b,1,(size_t)st.st_size,f):0;fclose(f);
    if(!b || n!=(size_t)st.st_size) { free(b);return 0; }
    unsigned i=fetched.count++;fetched.file[i]=b;fetched.bytes[i]=(uint32_t)n;snprintf(fetched.name[i],NDIS_MODULE_NAME,"%s",module);
    *file=b;*bytes=(uint32_t)n;return 1;
}
static void fetched_free(void) { for(unsigned i=0;i<fetched.count;i++) free(fetched.file[i]);fetched.count=0; }
static int imports_ndis(const uint8_t *bytes,size_t n)
{
    for(size_t i=0;i+8<=n;i++) if(!strncasecmp((const char *)bytes+i,"NDIS.SYS",8)) return 1;
    return 0;
}

/* ---- memory-destination forms (Intel SDM Vol. 2A/2B, per opcode) ---- */
enum kind { K_NONE, K_MODRM, K_MOFFS, K_STRING, K_INS, K_STACK, K_TIB, K_X87, K_SYSTEM, K_SREG };
static const char *const kind_name[]={"none","modrm","moffs","string","ins","stack","tib","x87","system","sreg"};
struct decoded {
    enum kind kind;
    unsigned prefixes,opcode,ext,length,modrm_at,disp_at,disp_bytes,width;
    bool lock,a16,o16,has_modrm;
    uint8_t rep,segment;
    unsigned mod,rm,base,index,scale;bool sib,has_base,has_index;
};
static unsigned x87_width(unsigned op,unsigned ext)
{
    switch(op) {
    case 0xd9:return ext==2 || ext==3?4:ext==6?28:ext==7?2:0;
    case 0xdb:return ext>=1 && ext<=3?4:ext==7?10:0;
    case 0xdd:return ext>=1 && ext<=3?8:ext==6?108:ext==7?2:0;
    case 0xdf:return ext>=1 && ext<=3?2:ext==6?10:ext==7?8:0;
    default:return 0;
    }
}
static int decode(const uint8_t *c,unsigned length,struct decoded *d)
{
    *d=(struct decoded){.length=length};
    unsigned n=0;
    for(;n<length;n++) {
        uint8_t b=c[n];
        if(b==0x66) d->o16=true;else if(b==0x67) d->a16=true;else if(b==0xf0) d->lock=true;
        else if(b==0xf2 || b==0xf3) d->rep=b;
        else if(b==0x26 || b==0x2e || b==0x36 || b==0x3e || b==0x64 || b==0x65) d->segment=b;
        else break;
    }
    if(n>=length) return 0;
    d->prefixes=n;
    unsigned op=c[n++],store=0;bool modrm=false;
    if(op==0x0f) { if(n>=length) return 0;op=0x100+c[n++]; }
    d->opcode=op;
    unsigned width=d->o16?2:4;
    if(op<0x40 && (op&7)<=1 && (op&0x38)!=0x38) { modrm=store=true;if(!(op&1)) width=1; }
    else if(op==0x80 || op==0x81 || op==0x83) { modrm=true;store=2;if(op==0x80) width=1; }
    else if(op==0x86 || op==0x87 || op==0x88 || op==0x89) { modrm=store=true;if(!(op&1)) width=1; }
    else if(op==0x8c) { modrm=true;store=true;width=2;d->kind=K_SREG; }
    else if(op==0x8f) { modrm=store=true; }
    else if(op==0xa2 || op==0xa3) {
        d->kind=d->segment==0x64 || d->segment==0x65?K_TIB:K_MOFFS;d->width=op==0xa2?1:width;
        d->disp_at=n;d->disp_bytes=d->a16?2:4;return 1;
    }
    else if(op==0xa4 || op==0xa5 || op==0xaa || op==0xab) { d->kind=K_STRING;d->width=(op&1)?width:1;return 1; }
    else if(op==0x6c || op==0x6d) { d->kind=K_INS;d->width=op==0x6d?width:1;return 1; }
    else if(op==0xc0 || op==0xc1 || (op>=0xd0 && op<=0xd3)) { modrm=store=true;if(!(op&1)) width=1; }
    else if(op==0xc6 || op==0xc7) { modrm=store=true;if(op==0xc6) width=1; }
    else if(op==0xf6 || op==0xf7) { modrm=true;store=3;if(op==0xf6) width=1; }
    else if(op==0xfe || op==0xff) { modrm=true;store=4;if(op==0xfe) width=1; }
    else if(op>=0xd8 && op<=0xdf) { modrm=true;store=5; }
    else if(op==0x100 || op==0x101) { modrm=true;store=6; }
    else if(op>=0x190 && op<=0x19f) { modrm=store=true;width=1; }
    else if(op==0x1a4 || op==0x1a5 || op==0x1ac || op==0x1ad || op==0x1ab || op==0x1b3 || op==0x1bb ||
            op==0x1b1 || op==0x1c1) { modrm=store=true; }
    else if(op==0x1b0 || op==0x1c0) { modrm=store=true;width=1; }
    else if(op==0x1ba) { modrm=true;store=7; }
    else if(op==0x1c7) { modrm=true;store=8; }
    else if((op>=0x50 && op<=0x57) || op==0x68 || op==0x6a || op==0x60 || op==0x9c || op==0xc8 || op==0xe8 ||
            op==0x9a || op==0x06 || op==0x0e || op==0x16 || op==0x1e || op==0x1a0 || op==0x1a8) {
        d->kind=K_STACK;d->width=op==0x60?8*width:width;return 1;
    }
    if(!modrm) return 0;
    if(n>=length) return 0;
    d->has_modrm=true;d->modrm_at=n;
    unsigned m=c[n++];d->mod=m>>6;d->rm=m&7;d->ext=(m>>3)&7;
    if(d->mod==3) return 0;
    if(store==2 && d->ext==7) return 0;                         /* CMP */
    if(store==3 && d->ext!=2 && d->ext!=3) return 0;            /* TEST/MUL/IMUL/DIV/IDIV */
    if(store==4) {
        if(d->ext==2 || d->ext==3 || d->ext==6) { d->kind=K_STACK;d->width=d->ext==3?(d->o16?4:6):width;goto address; }
        if(d->ext>1) return 0;                                  /* JMP */
    }
    if(store==5) {
        unsigned w=x87_width(op,d->ext);
        if(!w) return 0;                                        /* x87 loads and arithmetic */
        d->kind=K_X87;width=w;
    }
    if(store==6) {
        if(op==0x100 && d->ext>1) return 0;                     /* LLDT/LTR/VERR/VERW */
        if(op==0x101 && d->ext!=0 && d->ext!=1 && d->ext!=4) return 0;
        d->kind=K_SYSTEM;width=op==0x101 && d->ext<2?6:2;
    }
    if(store==7 && d->ext<5) return 0;                          /* BT */
    if(store==8) { if(d->ext!=1) return 0;width=8; }
    if(!d->kind) d->kind=K_MODRM;
    d->width=width;
address:
    if(d->a16) {
        d->disp_bytes=d->mod==1?1:d->mod==2?2:(d->rm==6?2:0);
        d->disp_at=n;
    } else {
        if(d->rm==4) {
            if(n>=length) return 0;
            unsigned s=c[n++];d->sib=true;d->scale=s>>6;d->index=(s>>3)&7;d->base=s&7;
            d->has_index=d->index!=4;d->has_base=!(d->mod==0 && d->base==5);
        } else { d->has_base=!(d->mod==0 && d->rm==5);d->base=d->rm; }
        d->disp_bytes=d->mod==1?1:d->mod==2?4:(d->sib?(d->has_base?0:4):(d->rm==5?4:0));
        d->disp_at=n;
    }
    if(d->segment==0x64 || d->segment==0x65) d->kind=K_TIB;
    return 1;
}
static void form_key(const struct decoded *d,char *key,size_t size)
{
    char prefix[64]="";
    if(d->lock) strcat(prefix,"lock ");
    if(d->rep==0xf3) strcat(prefix,"rep ");
    if(d->rep==0xf2) strcat(prefix,"repne ");
    if(d->o16) strcat(prefix,"o16 ");
    if(d->a16) strcat(prefix,"a16 ");
    if(d->segment) { char s[16];snprintf(s,sizeof(s),"seg%02x ",d->segment);strcat(prefix,s); }
    unsigned op=d->opcode;
    bool group=op==0x80 || op==0x81 || op==0x83 || op==0x8f || op==0xc0 || op==0xc1 || (op>=0xd0 && op<=0xd3) ||
        op==0xc6 || op==0xc7 || op==0xf6 || op==0xf7 || op==0xfe || op==0xff || (op>=0xd8 && op<=0xdf) ||
        op==0x100 || op==0x101 || op==0x1ba || op==0x1c7;
    char ext[8];if(group) snprintf(ext,sizeof(ext),"/%u",d->ext);else snprintf(ext,sizeof(ext),"/r");
    if(d->has_modrm) snprintf(key,size,"%s%s%02x %s m%u",prefix,op>0xff?"0f ":"",op&0xff,ext,d->width*8);
    else snprintf(key,size,"%s%s%02x m%u",prefix,d->opcode>0xff?"0f ":"",d->opcode&0xff,d->width*8);
}

/* ---- the synthetic host: page 0 executable, writable data from byte 128 ---- */
#define MODEL_BASE 0x8000u
#define MODEL_BYTES 16384u
#define MODEL_CODE 32u
#define MODEL_TARGET (MODEL_BASE+0x400u)   /* page 0: executable page, writable bytes */
static uint8_t memory[MODEL_BYTES],pristine[MODEL_BYTES];
static struct ndis_flag_table model_table;
static struct ndis_flag_workspace model_workspace;
static struct ntimage model_image;
static struct ndis_user_host host;
static bool owned(void *c,uint32_t g) { (void)c;return g==7; }
static void notify(void *c) { (void)c; }
static int read_mem(void *c,uint32_t at,void *out,uint32_t n)
{ (void)c;if(at<MODEL_BASE || at-MODEL_BASE>MODEL_BYTES || n>MODEL_BYTES-(at-MODEL_BASE)) return 0;
  memcpy(out,memory+(at-MODEL_BASE),n);return 1; }
static int write_mem(void *c,uint32_t at,const void *in,uint32_t n)
{ (void)c;if(at<MODEL_BASE || at-MODEL_BASE>MODEL_BYTES || n>MODEL_BYTES-(at-MODEL_BASE)) return 0;
  memcpy(memory+(at-MODEL_BASE),in,n);return 1; }
static int probe_mem(void *c,uint32_t at,uint32_t n) { (void)c;return ndis_flags_writable(&host,at,n); }
/* The values SLDT/STR/SGDT/SIDT/SMSW store (any fixed values: the census
 * checks acceptance, extent and retirement, flags_test.c the layouts). */
static int system_value(void *c,unsigned which,bool operand16,uint8_t out[6])
{ (void)c;(void)operand16;static const uint8_t v[5][6]={{0x28,0},{0x30,0},{0xff,0x07,0,0x10,0,0xc0},{0xff,0x07,0,0x20,0,0xc0},{0x3b,0x80}};
  if(which>4) return 0;memcpy(out,v[which],6);return 1; }
static struct ndis_flag_access access={0,read_mem,write_mem,probe_mem,0,system_value,0,0};
static void model_setup(void)
{
    memset(memory,0x5a,sizeof(memory));memset(memory,0x90,128);memset(&model_table,0,sizeof(model_table));
    memory[0]=0x9c;memory[4]=0x66;memory[5]=0x9d;
    model_image=(struct ntimage){.loaded=true,.hash={42},.platform={.user_host=true,.flag_table=&model_table},
        .pe={.image=memory,.base=MODEL_BASE,.size=MODEL_BYTES,.section_count=2,
        .sections={{.rva=0,.span=128,.flags=0x60000000},{.rva=128,.span=MODEL_BYTES-128,.flags=0xc0000000}}}};
    host=(struct ndis_user_host){.image=&model_image,.generation=7,.state=NDIS_HOST_LIVE,.virtual_if=true,
        .ops={.owned=owned,.notify=notify}};
    assert(ndis_flags_patch(&model_image.pe,&model_table,&model_workspace,model_image.hash));
    memcpy(pristine,memory,sizeof(memory));
}

/* ---- census tables (bounded) ---- */
#define CENSUS_FORMS 512u
#define CENSUS_EXAMPLES 4u
struct form {
    char key[64];enum kind kind;
    unsigned long count,definite,runs,mediated,refused,unsteered;
    char example[CENSUS_EXAMPLES][120];unsigned examples;
    char refused_example[CENSUS_EXAMPLES][160];unsigned refused_examples;
};
static struct form forms[CENSUS_FORMS];
static unsigned form_count,form_overflow;
static unsigned long instructions,stores,images,definite_total;
static const char *current_file;
static struct form *form_for(const struct decoded *d)
{
    char key[64];form_key(d,key,sizeof(key));
    for(unsigned i=0;i<form_count;i++) if(!strcmp(forms[i].key,key)) return &forms[i];
    if(form_count==CENSUS_FORMS) { form_overflow++;return 0; }
    struct form *f=&forms[form_count++];snprintf(f->key,sizeof(f->key),"%s",key);f->kind=d->kind;return f;
}
static uint32_t page_flags_at(const struct pe_image *p,uint32_t rva) { return pe_page_flags(p,rva&~4095u); }
static void hex(const uint8_t *c,unsigned n,char *out,size_t size)
{
    size_t at=0;out[0]=0;
    for(unsigned i=0;i<n && at+4<size;i++) at+=(size_t)snprintf(out+at,size-at,"%02x%s",c[i],i+1<n?" ":"");
}

/* Registers so that the destination is MODEL_TARGET (+ a small search).
 * Returns 0 when the encoding cannot be steered there (counted, not run). */
static uint32_t reg_of(const struct trap_frame *t,unsigned r)
{
    switch(r&7) { case 0:return t->eax;case 1:return t->ecx;case 2:return t->edx;case 3:return t->ebx;
                  case 4:return t->user_esp;case 5:return t->ebp;case 6:return t->esi;default:return t->edi; }
}
static void reg_put(struct trap_frame *t,unsigned r,uint32_t v)
{
    switch(r&7) { case 0:t->eax=v;break;case 1:t->ecx=v;break;case 2:t->edx=v;break;case 3:t->ebx=v;break;
                  case 4:t->user_esp=v;break;case 5:t->ebp=v;break;case 6:t->esi=v;break;default:t->edi=v;break; }
}
/* Destination of a decoded ModR/M store in this register state, as the SDM
 * defines it (Vol. 2A 2.1.5; BTS/BTR/BTC register bit offsets, Vol. 2A
 * "BT—Bit Test" bit-string addressing; POP r/m after the ESP increment). */
static uint32_t destination(const struct decoded *d,const uint8_t *c,const struct trap_frame *t)
{
    uint32_t a=0;
    if(d->a16) {
        uint32_t bx=t->ebx&0xffff,bp=t->ebp&0xffff,si=t->esi&0xffff,di=t->edi&0xffff;
        switch(d->rm) { case 0:a=bx+si;break;case 1:a=bx+di;break;case 2:a=bp+si;break;case 3:a=bp+di;break;
                        case 4:a=si;break;case 5:a=di;break;case 6:a=d->mod?bp:0;break;default:a=bx;break; }
    } else {
        struct trap_frame e=*t;if(d->opcode==0x8f) e.user_esp+=d->width;
        if(d->has_base) a+=reg_of(&e,d->base);
        if(d->has_index) a+=reg_of(&e,d->index)<<d->scale;
    }
    if(d->disp_bytes==1) a+=(uint32_t)(int32_t)(int8_t)c[d->disp_at];
    else if(d->disp_bytes==2) a+=pe_u16(c+d->disp_at);
    else if(d->disp_bytes==4) a+=pe_u32(c+d->disp_at);
    if(d->a16) a&=0xffff;
    if(d->opcode==0x1ab || d->opcode==0x1b3 || d->opcode==0x1bb) {
        int32_t bit=d->o16?(int16_t)reg_of(t,d->ext):(int32_t)reg_of(t,d->ext);int32_t bits=(int32_t)d->width*8;
        int32_t word=bit/bits;if(bit<0 && bit%bits) word--;
        a+=(uint32_t)word*d->width;
    }
    return a;
}
static int steer(const struct decoded *d,uint8_t *c,struct trap_frame *t,uint32_t *dest)
{
    const uint32_t lo=MODEL_TARGET,hi=MODEL_BASE+4096u-16u;
    *t=(struct trap_frame){.cs=0x1b,.vector=14,.err=7,.eflags=0x202,.eip=MODEL_BASE+MODEL_CODE,.user_esp=MODEL_BASE+0x3800u,
                           .ecx=1,.esi=MODEL_BASE+0x3000u,.edi=MODEL_TARGET};
    if(d->kind==K_STRING) { *dest=d->a16?(t->edi&0xffff):t->edi;return 1; }
    if(d->kind==K_MOFFS) {
        unsigned at=d->prefixes+1;
        if(d->a16) pe_put16(c+at,(uint16_t)lo);else pe_put32(c+at,lo);
        *dest=lo;return 1;
    }
    /* Absolute displacement only: rewrite it. */
    bool uses[8]={0};
    if(d->a16) {
        static const uint8_t first[8]={3,3,5,5,6,7,5,3},second[8]={6,7,6,7,8,8,8,8};
        if(!(d->mod==0 && d->rm==6)) { uses[first[d->rm]]=true;if(second[d->rm]<8) uses[second[d->rm]]=true; }
    } else {
        if(d->has_base) uses[d->base]=true;
        if(d->has_index) uses[d->index]=true;
    }
    unsigned users=0,user=8;for(unsigned r=0;r<8;r++) if(uses[r]) { users++;if(user==8) user=r; }
    for(unsigned r=0;r<8;r++) if(uses[r]) reg_put(t,r,0);
    if(!users) {
        if(d->disp_bytes==4) pe_put32(c+d->disp_at,lo);
        else if(d->disp_bytes==2) pe_put16(c+d->disp_at,(uint16_t)lo);
        else return 0;
    }
    /* Linear in the first address register (others 0), except a bit-string
     * offset held in the same register: solve the slope, then search. */
    if(users) {
        uint32_t a0=destination(d,c,t);reg_put(t,user,1);uint32_t slope=destination(d,c,t)-a0;reg_put(t,user,0);
        if(!slope) return 0;
        uint32_t v=(lo-a0)/slope;bool found=false;
        for(uint32_t k=0;k<64 && !found;k++) {
            reg_put(t,user,v+k);uint32_t a=destination(d,c,t);
            found=a>=lo && a<=hi;
        }
        if(!found) return 0;
    }
    *dest=destination(d,c,t);
    return *dest>=lo && *dest<=hi;
}
static int run_model(const struct decoded *d,const uint8_t *code,struct form *f,uint32_t rva)
{
    if(d->kind!=K_MODRM && d->kind!=K_MOFFS && d->kind!=K_STRING && d->kind!=K_X87 &&
       d->kind!=K_SYSTEM && d->kind!=K_SREG) return 0;
    uint8_t c[16];memcpy(c,code,d->length);
    struct trap_frame tf;uint32_t dest;
    if(!steer(d,c,&tf,&dest)) { f->unsteered++;return 0; }
    memcpy(memory,pristine,sizeof(memory));memcpy(memory+MODEL_CODE,c,d->length);
    static uint8_t snap[MODEL_BYTES];memcpy(snap,memory,sizeof(snap));
    host.virtual_if=true;host.sti_shadow=false;
    struct trap_frame before=tf;
    int ok=ndis_flags_page_fault(&host,&tf,dest,&access);
    f->runs++;
    if(ok) {
        f->mediated++;
        /* Nothing outside the destination changed; EIP retired or a REP element remained. */
        unsigned width=d->width?d->width:1;
        for(uint32_t i=0;i<MODEL_BYTES;i++) {
            uint32_t va=MODEL_BASE+i;
            if((va<dest || va>=dest+width) && memory[i]!=snap[i]) {
                fprintf(stderr,"%s RVA 0x%x: mediated store wrote outside its destination at 0x%x\n",current_file,rva,va);
                return -1;
            }
        }
        if(!(tf.eip==before.eip+d->length || (d->rep && tf.eip==before.eip))) {
            fprintf(stderr,"%s RVA 0x%x: mediated store EIP 0x%x\n",current_file,rva,tf.eip);return -1;
        }
        if(!(tf.eflags&0x200) || !host.virtual_if) { fprintf(stderr,"%s RVA 0x%x: IF lost\n",current_file,rva);return -1; }
    } else {
        f->refused++;
        if(memcmp(&before,&tf,sizeof(tf)) || memcmp(snap,memory,sizeof(memory)) || !host.virtual_if || host.sti_shadow) {
            fprintf(stderr,"%s RVA 0x%x: refused store changed state\n",current_file,rva);return -1;
        }
        if(f->refused_examples<CENSUS_EXAMPLES) {
            char h[64];hex(code,d->length,h,sizeof(h));
            snprintf(f->refused_example[f->refused_examples++],sizeof(f->refused_example[0]),"%.70s RVA 0x%x: %s",current_file,rva,h);
        }
    }
    return 1;
}
static int census_failed;
static unsigned census_failed_vxd;
/* CENSUS_TRACE=<file leaf>:<first rva>:<last rva> prints the sweep's
 * instruction boundaries there (at most 256 lines), for diagnosis. */
static char trace_leaf[64];static uint32_t trace_first,trace_last;static unsigned trace_lines;
static const char *census_visit(void *ctx,const struct pe_image *p,uint32_t at,uint32_t length,uint32_t next_operand)
{
    (void)ctx;instructions++;
    if(trace_leaf[0] && at>=trace_first && at<=trace_last && trace_lines<256 && strstr(current_file,trace_leaf)) {
        char h[64];hex(p->image+at,length,h,sizeof(h));trace_lines++;
        fprintf(stderr,"trace %s 0x%x: %s (next relocation operand 0x%x)\n",current_file,at,h,next_operand);
    }
    struct decoded d;
    if(!decode(p->image+at,length,&d) || d.kind==K_NONE) return 0;
    stores++;
    struct form *f=form_for(&d);if(!f) return 0;
    f->count++;
    if(d.kind!=K_STACK && d.disp_bytes==4 && !d.has_base && !d.has_index && (d.has_modrm || d.kind==K_MOFFS || d.kind==K_TIB) && next_operand==at+d.disp_at) {
        uint32_t target=pe_u32(p->image+at+d.disp_at)-p->base;
        uint32_t flags=target<p->size?page_flags_at(p,target):0;
        if((flags&0x20000000u) && (flags&0x80000000u)) { f->definite++;definite_total++; }
    }
    if(f->examples<CENSUS_EXAMPLES) {
        char h[64];hex(p->image+at,length,h,sizeof(h));
        snprintf(f->example[f->examples++],sizeof(f->example[0]),"%.60s RVA 0x%x: %s",current_file,at,h);
    }
    if(run_model(&d,p->image+at,f,at)<0) census_failed=1;
    return 0;
}
/* Map an accepted image again (relocated, before import binding: the state
 * the patch sweeps) and walk it. */
static struct ndis_flag_workspace census_workspace;
static int census_image(const uint8_t *bytes,uint32_t n,const char *name)
{
    struct pe_image p;struct pe_error e;
    struct pe_ops ops={.allocate=allocate,.release=release};
    current_file=name;
    if(!pe_parse(&p,bytes,n,&e,&ops) || !pe_allocate_image(&p)) {
        fprintf(stderr,"%s: census map failed: %s\n",name,e.reason?e.reason:"?");return 0;
    }
    census_workspace.allocate=grow;census_workspace.release=shrink;census_workspace.prepared_image=0;
    int ok=ndis_flags_sweep(&p,&census_workspace,census_visit,0);
    if(!ok) fprintf(stderr,"%s: census sweep refused: %s at 0x%x\n",name,census_workspace.error_reason?census_workspace.error_reason:"?",census_workspace.error_rva);
    else ndis_flags_workspace_release(&census_workspace);
    release(0,p.image,p.size);
    images++;(void)n;
    return ok;
}

/* Round 33 (agent F's LE loader, vxd.h): a Windows 9x network VxD runs in
 * the same host once vxd_convert turns it into a PE32 image, so its code
 * meets the same emulator. A VxD is a network one when it has an INT 20h
 * dynamic link to the NDIS device (CD 20, service word, 0028h). */
static int ndis_link(const uint8_t *b,size_t n)
{
    for(size_t i=0;i+6<=n;i++) if(b[i]==0xcd && b[i+1]==0x20 && b[i+4]==0x28 && b[i+5]==0x00) return 1;
    return 0;
}
static int served_all(void *ctx,const char *module,const char *name) { (void)ctx;(void)module;(void)name;return 1; }
static unsigned vxd_seen,vxd_loaded,vxd_walked;
static void census_vxd(const uint8_t *bytes,uint32_t n,const char *label,bool required)
{
    const struct vxd_allocator a={0,grow,shrink};
    uint8_t *pe=0;uint32_t pe_bytes=0;struct vxd_census vc;const char *why=0;
    if(!vxd_convert(bytes,n,served_all,0,&a,&pe,&pe_bytes,&vc,&why)) {
        fprintf(stderr,"%s: VxD not converted: %s\n",label,why?why:"?");
        if(required) census_failed=1;
        return;
    }
    if(census_image(pe,pe_bytes,label)) vxd_walked++;
    else { census_failed_vxd++;if(required) census_failed=1; }
    vxd_release(&a,pe,pe_bytes);
}
static unsigned seen,loaded,refused_images,skipped,refused_walked;
static unsigned long refused_stores;
static int census_all;
static FILE *log_file;
#define REFUSALS 32u
static struct { char reason[160]; unsigned count; } refusals[REFUSALS];
static void note_refusal(const char *reason)
{
    unsigned i=0;
    while(i<REFUSALS && refusals[i].count && strcmp(refusals[i].reason,reason)) i++;
    if(i==REFUSALS) i=REFUSALS-1;
    if(!refusals[i].count) snprintf(refusals[i].reason,sizeof(refusals[i].reason),"%s",reason);
    refusals[i].count++;
}
static char refused_import[160];
static void record(void *ctx,const char *file,const char *module,const char *name,uint16_t ordinal,const char *reason)
{
    (void)ctx;(void)file;(void)ordinal;
    if(module && name && !refused_import[0]) snprintf(refused_import,sizeof(refused_import),"%s!%s (%s)",module,name,reason);
}
static const char *module_ok_reason(int modules_ok,const struct ntimage *d)
{
    static char why[200];
    if(!modules_ok) return "export driver refused";
    snprintf(why,sizeof(why),"%s%s%s",d->error.reason?d->error.reason:"load-refused",refused_import[0]?": ":"",refused_import);
    return why;
}
static int visit(const char *path,const struct stat *st,int type,struct FTW *ftw)
{
    (void)ftw;
    if(type!=FTW_F) return 0;
    size_t len=strlen(path);
    if(len<4 || (strcasecmp(path+len-4,".sys") && strcasecmp(path+len-4,".vxd") && strcasecmp(path+len-4,".386"))) return 0;
    if(st->st_size<=0 || st->st_size>(off_t)NDIS_IMAGE_LIMIT) { skipped++;return 0; }
    if(strcasecmp(path+len-4,".sys")) {
        FILE *vf=fopen(path,"rb");if(!vf) { skipped++;return 0; }
        uint8_t *vb=malloc((size_t)st->st_size);size_t vn=vb?fread(vb,1,(size_t)st->st_size,vf):0;fclose(vf);
        if(!vb || vn!=(size_t)st->st_size || !le_is(vb,(uint32_t)vn) || !ndis_link(vb,vn)) { free(vb);return 0; }
        vxd_seen++;
        char vrel[400];const char *vr=strstr(path,"third_party/");vr=vr?vr:path;const char *vp=strchr(vr,')');
        snprintf(vrel,sizeof(vrel),"%.399s",vp?vp+2:vr);
        struct ntimage vd={0};
        struct ntimage_platform vpl={.memory={.allocate=allocate,.release=release},.resident=resident,
            .image_budget=NDIS_IMAGE_LIMIT,.user_host=true,.user_import=user_import,.flag_table=&flag_table,
            .flag_workspace=&flag_workspace,.seal_code=seal_code,.record=record};
        refused_import[0]=0;next_base=0x00400000u;
        if(ntimage_load(&vd,vb,(uint32_t)vn,strrchr(path,'/')?strrchr(path,'/')+1:path,&vpl)) {
            vxd_loaded++;assert(ntimage_unload(&vd));
            census_vxd(vb,(uint32_t)vn,vrel,true);
        } else {
            note_refusal(module_ok_reason(1,&vd));
            if(census_all) { char arel[480];snprintf(arel,sizeof(arel),"%.400s (VxD refused by the loader)",vrel);census_vxd(vb,(uint32_t)vn,arel,false); }
        }
        free(vb);return 0;
    }
    FILE *f=fopen(path,"rb");if(!f) { skipped++;return 0; }
    uint8_t *bytes=malloc((size_t)st->st_size);
    size_t n=bytes?fread(bytes,1,(size_t)st->st_size,f):0;fclose(f);
    const char *leaf=strrchr(path,'/');leaf=leaf?leaf+1:path;
    int bus=!strcasecmp(leaf,"nvnetbus.sys");
    if(!bytes || n!=(size_t)st->st_size || (!bus && !imports_ndis(bytes,n))) { free(bytes);return 0; }
    seen++;
    struct ntimage d={0};
    struct ntimage_platform pl={.memory={.allocate=allocate,.release=release},.resident=resident,
        .image_budget=NDIS_IMAGE_LIMIT,.user_host=true,.user_import=user_import,.flag_table=&flag_table,
        .flag_workspace=&flag_workspace,.seal_code=seal_code,.record=record};
    refused_import[0]=0;
    struct ndis_module_plan plan;struct ndis_module_set set={0};static struct ntimage module_image[NDIS_HOST_MODULES];
    const char *why=0;int modules_ok=1;
    snprintf(fetched.folder,sizeof(fetched.folder),"%.*s",(int)(leaf-path>0?leaf-path-1:1),leaf-path>0?path:".");
    char root_name[NDIS_MODULE_NAME]="";(void)ndis_module_name(leaf,root_name);
    if(!ndis_module_plan(leaf,bytes,(uint32_t)n,fetch,0,&plan,&why) && strcmp(plan.failed,root_name)) modules_ok=0;
    next_base=0x00400000u;
    for(unsigned i=0;modules_ok && i<plan.count;i++) {
        const void *mf=0;uint32_t mn=0;assert(fetch(0,plan.name[i],&mf,&mn));
        module_image[i]=(struct ntimage){0};
        struct ntimage_platform mp=pl;mp.flag_table=&module_flags[i];mp.flag_workspace=&module_workspace[i];mp.modules=&set;
        module_flags[i]=(struct ndis_flag_table){0};
        if(!ntimage_load(&module_image[i],mf,mn,plan.name[i],&mp) || !ndis_module_add(&set,&module_image[i],plan.name[i])) { modules_ok=0;break; }
        next_base+=(module_image[i].pe.size+0xffffu)&~0xffffu;
    }
    pl.modules=&set;
    char rel[400];const char *r=strstr(path,"third_party/");r=r?r:path;const char *pr=strchr(r,')');
    snprintf(rel,sizeof(rel),"%.399s",pr?pr+2:r);
    if(modules_ok && ntimage_load(&d,bytes,(uint32_t)n,leaf,&pl)) {
        loaded++;assert(ntimage_unload(&d));
        uint32_t saved=next_base;next_base=0x00400000u;
        if(!census_image(bytes,(uint32_t)n,rel)) census_failed=1;
        for(unsigned i=0;i<set.count;i++) {
            const void *mf=0;uint32_t mn=0;
            if(fetch(0,plan.name[i],&mf,&mn)) {
                char mrel[480];snprintf(mrel,sizeof(mrel),"%.300s (export driver %s)",rel,plan.name[i]);
                if(!census_image(mf,mn,mrel)) census_failed=1;
            }
        }
        next_base=saved;
    } else {
        refused_images++;
        note_refusal(module_ok_reason(modules_ok,&d));
        /* CENSUS_ALL: also walk images the loader refuses (sweep permitting),
         * kept apart in the totals: forms the loader would meet once they load. */
        if(census_all) {
            uint32_t saved=next_base;next_base=0x00400000u;
            char arel[480];snprintf(arel,sizeof(arel),"%.400s (refused by the loader)",rel);
            unsigned long before=stores;
            if(census_image(bytes,(uint32_t)n,arel)) refused_walked++;
            refused_stores+=stores-before;
            next_base=saved;
        }
    }
    for(unsigned i=set.count;i-->0;) assert(ntimage_unload(&module_image[i]));
    fetched_free();free(bytes);
    return 0;
}
/* Forms deliberately refused, each with its reason (round 33 report). */
/* Forms deliberately refused (round 33 report): REP/REPNE on an instruction
 * other than a string store is reserved (Intel SDM Vol. 2A 2.1.1, "Use of
 * repeat prefixes ... with other ... instructions is reserved"); the
 * census's sites of that form are data the sweep decodes. Any other refused
 * run fails the census. */
static const char *refused_reason(const struct form *f)
{
    if(f->kind==K_MODRM && (!strncmp(f->key,"rep ",4) || !strncmp(f->key,"repne ",6)))
        return "REP/REPNE on a non-string instruction is reserved (SDM Vol. 2A 2.1.1)";
    return 0;
}
int main(int argc,char **argv)
{
    assert(argc>=3);
    flag_workspace.allocate=grow;flag_workspace.release=shrink;
    for(unsigned i=0;i<NDIS_HOST_MODULES;i++) { module_workspace[i].allocate=grow;module_workspace[i].release=shrink; }
    model_setup();
    census_all=getenv("CENSUS_ALL") && *getenv("CENSUS_ALL")=='1';
    if(getenv("CENSUS_TRACE")) {
        const char *t=getenv("CENSUS_TRACE");const char *c1=strchr(t,':');
        if(c1 && (size_t)(c1-t)<sizeof(trace_leaf)) {
            memcpy(trace_leaf,t,(size_t)(c1-t));trace_leaf[c1-t]=0;
            char *end;trace_first=(uint32_t)strtoul(c1+1,&end,0);trace_last=*end==':'?(uint32_t)strtoul(end+1,0,0):trace_first;
        }
    }
    log_file=fopen(argv[1],"w");assert(log_file);
    clock_t start=clock();
    for(int i=2;i<argc;i++) assert(!nftw(argv[i],visit,16,FTW_PHYS));
    double seconds=(double)(clock()-start)/CLOCKS_PER_SEC;
    fprintf(log_file,"store census: %u NDIS images seen, %u accepted by the loader, %u refused, %u unreadable; "
            "%lu images walked (export drivers included), %lu instructions, %lu with a memory destination, "
            "%u forms (%u past the table), %lu sites with an absolute target on a mediated page; %.1f s\n",
            seen,loaded,refused_images,skipped,images,instructions,stores,form_count,form_overflow,definite_total,seconds);
    fprintf(log_file,"Windows 9x network VxDs (LE with an NDIS 0028h link): %u seen, %u accepted by the loader, %u walked as PE32 (%u conversion walks refused)\n",
            vxd_seen,vxd_loaded,vxd_walked,census_failed_vxd);
    if(census_all) fprintf(log_file,"loader-refused images walked as well: %u (%lu memory destinations, included in the forms below)\n",
                           refused_walked,refused_stores);
    for(unsigned i=0;i<REFUSALS && refusals[i].count;i++) fprintf(log_file,"loader refusal %4u  %s\n",refusals[i].count,refusals[i].reason);
    unsigned long refused_runs=0,mediated_runs=0;unsigned refused_forms=0,unexplained=0;
    for(unsigned i=0;i<form_count;i++) {
        const struct form *f=&forms[i];
        const char *status=f->kind==K_STACK?"stack (rule)":f->kind==K_INS?"INS flag site":f->kind==K_TIB?"TIB (rule)":
            !f->runs?"not run":!f->refused?"mediated":!f->mediated?"refused":"mixed";
        fprintf(log_file,"%-30s %-7s %8lu sites  %6lu definite  runs %lu mediated %lu refused %lu unsteered %lu  [%s]\n",
                f->key,kind_name[f->kind],f->count,f->definite,f->runs,f->mediated,f->refused,f->unsteered,status);
        for(unsigned k=0;k<f->examples;k++) fprintf(log_file,"        %s\n",f->example[k]);
        for(unsigned k=0;k<f->refused_examples;k++) fprintf(log_file,"        refused: %s\n",f->refused_example[k]);
        refused_runs+=f->refused;mediated_runs+=f->mediated;
        if(f->refused) { refused_forms++;
            const char *reason=refused_reason(f);
            printf("refused form: %s (%lu of %lu runs)%s%s\n",f->key,f->refused,f->runs,reason?": ":"",reason?reason:"");
            if(!reason) unexplained++; }
    }
    assert(!fclose(log_file));
    printf("network VxDs: %u seen, %u accepted, %u walked\n",vxd_seen,vxd_loaded,vxd_walked);
    printf("store census: %u images accepted (%lu walked with export drivers), %lu instructions, %lu memory destinations in %u forms, "
           "%lu absolute targets on mediated pages; emulator runs: %lu mediated, %lu refused (%u forms); %.1f s\n",
           loaded,images,instructions,stores,form_count,definite_total,mediated_runs,refused_runs,refused_forms,seconds);
    assert(!census_failed && !form_overflow);
    if(unexplained) { printf("FAIL: %u refused store form(s) without a recorded reason\n",unexplained);return 1; }
    printf("PASS store census\n");
    return 0;
}
