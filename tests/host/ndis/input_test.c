/* Authored INS sites/port models; no actual I/O or foreign driver execution.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/userhost.h"
static uint8_t memory[0x20000],before[sizeof(memory)];
static struct ndis_flag_table table;
static struct ndis_flag_workspace workspace;
static struct ntimage image;
static struct ndis_user_host host;
static unsigned reads,probes,inputs,writes,checks;
static bool generation=true,readable=true,probe_ok=true,input_ok=true,write_ok=true;
static uint32_t supplied,expected_address;
static unsigned expected_width;
static bool owned(void *c,uint32_t g) { (void)c;return generation && g==7; }
static void notify(void *c) { (void)c; }
static bool span(uint32_t at,uint32_t n) { return at<sizeof(memory) && n && n<=sizeof(memory)-at; }
static int read_mem(void *c,uint32_t at,void *out,uint32_t n)
{ (void)c;reads++;if(!readable || !span(at,n)) return 0;memcpy(out,memory+at,n);return 1; }
static int probe(void *c,uint32_t at,uint32_t n)
{ (void)c;probes++;return probe_ok && at==expected_address && n==expected_width && span(at,n); }
static int write_mem(void *c,uint32_t at,const void *data,uint32_t n)
{
    (void)c;writes++;assert(inputs==1 && probes==1 && at==expected_address && n==expected_width);
    if(!write_ok || !span(at,n)) return 0;
    if(at>=image.pe.base && at-image.pe.base<image.pe.size) return ndis_flags_store(&host,at,data,n);
    memcpy(memory+at,data,n);return 1;
}
static int input(void *c,uint16_t port,unsigned width,uint32_t *out)
{
    (void)c;assert(port==0x320 && width==expected_width && probes==1 && !writes);
    assert(!memcmp(memory,before,sizeof(memory))); /* no memory publication */
    if(!input_ok) return 0;inputs++;*out=supplied;return 1;
}
static const struct ndis_flag_access access={NULL,read_mem,write_mem,probe,input,0,0,0};
static void setup(const uint8_t *code,unsigned n)
{
    memset(memory,0x90,sizeof(memory));memcpy(memory+0x8000,code,n);
    memset(&table,0,sizeof(table));
    image=(struct ntimage){.loaded=true,.hash={42},.platform={.user_host=true,.flag_table=&table},
        .pe={.image=memory+0x8000,.base=0x8000,.size=0x10000,.section_count=2,
        .sections={{.rva=0,.span=4096,.flags=0x60000000},
                   {.rva=4096,.span=0xf000,.flags=0xc0000000}}}};
    generation=readable=probe_ok=input_ok=write_ok=true;
    host=(struct ndis_user_host){.image=&image,.generation=7,.state=NDIS_HOST_LIVE,
        .virtual_if=false,.sti_shadow=true,.ops={.owned=owned,.notify=notify}};
    reads=probes=inputs=writes=0;supplied=0xfedcba98;
}
static struct trap_frame frame(void)
{
    return (struct trap_frame){.vector=3,.cs=0x1b,.eflags=0x457,.eip=0x8001,
        .eax=0x12345678,.ebx=0x98abcdef,.ecx=3,.edx=0xabcd0320,.esi=0x76543210,
        .edi=0xa000,.ebp=0xcafe,.user_esp=0x1f000};
}
static void patch(void)
{
    assert(ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    assert(ndis_flags_valid(&image));memcpy(before,memory,sizeof(memory));
}
static void permutations(uint8_t *code,unsigned n,unsigned index,unsigned *count)
{
    if(index!=n) {
        for(unsigned i=index;i<n;i++) {
            uint8_t b=code[index];code[index]=code[i];code[i]=b;
            permutations(code,n,index+1,count);
            b=code[index];code[index]=code[i];code[i]=b;
        }
        return;
    }
    setup(code,n+1);patch();assert(table.count==1 && table.site[0].prefix==n);
    assert(memory[0x8000]==0xcc && !memcmp(memory+0x8001,code+1,n));
    for(unsigned k=1;k<=n;k++) {
        uint8_t byte=memory[0x8000+k];memory[0x8000+k]^=1;
        assert(!ndis_flags_valid(&image));memory[0x8000+k]=byte;
    }
    assert(ndis_flags_valid(&image));(*count)++;
}
static void prepare(void)
{
    unsigned count=0;
    for(unsigned op=0x6c;op<=0x6d;op++) for(unsigned seg=0;seg<6;seg++) {
        const uint8_t segments[]={0x26,0x2e,0x36,0x3e,0x64,0x65};
        uint8_t code[]={0x66,0x67,0xf3,segments[seg],(uint8_t)op};
        permutations(code,4,0,&count);
    }
    const uint8_t bad[][7]={{0xf0,0x6c},{0xf2,0x6d},{0x66,0x66,0x6d},
        {0x67,0x67,0x6c},{0xf3,0xf3,0x6d},{0x26,0x64,0x6d},
        {0xf3,0x66,0x67,0x26,0x66,0x6d}};
    const unsigned lengths[]={2,2,3,3,3,3,6};
    for(unsigned i=0;i<sizeof(lengths)/sizeof(*lengths);i++) {
        setup(bad[i],lengths[i]);memory[0x8000+lengths[i]]=0x9c;
        assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
        assert(!table.count && !table.sealed && !memcmp(memory+0x8000,bad[i],lengths[i]) &&
               memory[0x8000+lengths[i]]==0x9c);checks++;
    }
    const uint8_t in[]={0x6c};setup(in,1);memset(memory+0x8000,0x6c,2049);
    image.pe.sections[0].span=2049;
    assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash) && !table.count && !table.sealed);
    for(unsigned i=0;i<2049;i++) assert(memory[0x8000+i]==0x6c);
    checks+=count+1;
}
static void transfers(void)
{
    const uint32_t counts[]={0,1,2,65535,65536,UINT32_MAX};
    const uint32_t destinations[]={0xa001,0xafff,0x10000,0xfffd,0xffff,0x1a001,0};
    for(unsigned op=0x6c;op<=0x6d;op++) for(unsigned word=0;word<2;word++)
    for(unsigned small=0;small<2;small++) for(unsigned repeat=0;repeat<2;repeat++)
    for(unsigned df=0;df<2;df++) for(unsigned shadow=0;shadow<2;shadow++)
    for(unsigned c=0;c<sizeof(counts)/sizeof(*counts);c++)
    for(unsigned d=0;d<sizeof(destinations)/sizeof(*destinations);d++) {
        uint8_t code[5];unsigned n=0;
        if(word) code[n++]=0x66;if(small) code[n++]=0x67;if(repeat) code[n++]=0xf3;
        code[n++]=(uint8_t)op;setup(code,n);patch();
        struct trap_frame tf=frame();tf.ecx=counts[c];tf.edi=destinations[d];
        if(small) tf.edi|=0xabcd0000;
        tf.eflags=(tf.eflags&~0x400u)|(df?0x400u:0);host.sti_shadow=!!shadow;
        host.virtual_if=!!(c&1);host.shadow_tf=false;
        struct trap_frame wanted=tf;
        expected_width=op==0x6c?1:word?2:4;expected_address=small?tf.edi&0xffff:tf.edi;
        uint32_t count=small?tf.ecx&0xffff:tf.ecx;
        bool transfer=!repeat || count;
        assert(ndis_flags_breakpoint(&host,&tf,&access));
        assert(reads==1 && inputs==(unsigned)transfer && writes==(unsigned)transfer && probes==(unsigned)transfer);
        if(transfer) {
            uint32_t index=(small?wanted.edi&0xffff:wanted.edi)+(df?0u-expected_width:expected_width);
            wanted.edi=small?(wanted.edi&0xffff0000)|(index&0xffff):index;
            for(unsigned i=0;i<expected_width;i++) before[expected_address+i]=(uint8_t)(supplied>>(i*8));
            if(repeat) { count--;wanted.ecx=small?(wanted.ecx&0xffff0000)|count:count; }
        }
        wanted.eip=0x8000;
        if(!repeat || !count) { wanted.eip+=n;if(shadow) wanted.eflags&=~0x100u; }
        wanted.eflags=(wanted.eflags&~(0x3000u|0x20000u|0x4000u))|0x202;
        assert(!memcmp(&wanted,&tf,sizeof(tf)) && !memcmp(before,memory,sizeof(memory)));
        assert(host.virtual_if==!!(c&1) && host.sti_shadow==(shadow && repeat && count));checks++;
    }
    /* Actual repeated dispatch, with independent values and no duplicated
     * earlier element. A single trap never loops over the remaining count. */
    for(unsigned df=0;df<2;df++) {
        const uint8_t code[]={0xf3,0x6d};setup(code,2);patch();
        struct trap_frame tf=frame();tf.ecx=65;tf.edi=0xc000;
        tf.eflags=(tf.eflags&~0x400u)|(df?0x400u:0);
        for(unsigned i=0;i<65;i++) {
            inputs=probes=writes=0;supplied=i*0x1234567;expected_width=4;expected_address=tf.edi;
            memcpy(before,memory,sizeof(memory));tf.eip=0x8001;
            assert(ndis_flags_breakpoint(&host,&tf,&access));
            assert(inputs==1 && writes==1 && probes==1 && pe_u32(memory+expected_address)==supplied);
            assert(tf.ecx==64-i && tf.eip==(i==64?0x8002:0x8000));checks++;
        }
    }
}
static void refusal(void)
{
    for(unsigned test=0;test<23;test++) {
        const uint8_t code[]={0xf3,0x66,0x67,0x64,0x6d};setup(code,5);patch();
        if(test==19) { const uint8_t wide[]={0xf3,0x66,0x64,0x6d};setup(wide,4);patch(); }
        struct trap_frame tf=frame();tf.edi=0xa000;expected_address=tf.edi;expected_width=2;
        struct ndis_flag_access a=access;
        if(test==0) readable=false;
        if(test==1) probe_ok=false;
        if(test==2) a.input=NULL;
        if(test==3) a.probe_write=NULL;
        if(test==4) a.write=NULL;
        if(test==5) generation=false;
        if(test==6) tf.eflags|=0x20000;
        if(test==7) tf.cs=8;
        if(test==8) tf.vector=14;
        if(test==9) image.pe.sections[1].flags&=~0x80000000u;
        if(test==10) tf.edi=0x8001; /* original prefix */
        if(test==11) { image.pe.sections[0].flags|=0x80000000u;tf.edi=0x8000; }
        if(test==12) memory[0x8002]^=1;
        if(test==13) table.image_hash[0]^=1;
        if(test==14) table.site[0].reserved^=4;
        if(test==15) table.site[0].width=4;
        if(test==16) tf.eip=0x8002; /* unrecorded middle of instruction */
        if(test==17) { tf.edi=0x8004;image.pe.sections[0].flags|=0x80000000u; }
        if(test==18) tf.edi=0x7fff; /* mixed ordinary/image store */
        if(test==19) tf.edi=0x17fff; /* mixed image/ordinary store */
        if(test==20) input_ok=false;
        if(test==21) write_ok=false;
        if(test==22) { table.count=NDIS_FLAG_SITES+1;tf.eip=0x8002; } /* bound before a missing-site lookup */
        expected_address=test==19?tf.edi:tf.edi&0xffff;
        memcpy(before,memory,sizeof(memory));struct trap_frame saved=tf;
        assert(!ndis_flags_breakpoint(&host,&tf,&a));
        assert(!memcmp(&saved,&tf,sizeof(tf)) && !memcmp(before,memory,sizeof(memory)));
        assert(!host.virtual_if && host.sti_shadow);
        assert(inputs==(test==21?1u:0u) && writes==(test==21?1u:0u));checks++;
    }
    /* An unpatched native INS fault never consumes another input value. */
    const uint8_t nop[]={0x90};setup(nop,1);patch();memory[0x8000]=0x6d;
    struct trap_frame tf=frame();tf.vector=14;tf.err=7;tf.eip=0x8000;tf.edi=0xa000;
    assert(!ndis_flags_page_fault(&host,&tf,tf.edi,&access) && !inputs);checks++;
    /* No destination or port permission is needed for zero-count REP. */
    const uint8_t code[]={0xf3,0x6c};setup(code,2);patch();tf=frame();tf.ecx=0;tf.edi=UINT32_MAX;
    probe_ok=input_ok=false;assert(ndis_flags_breakpoint(&host,&tf,&access));
    assert(tf.eip==0x8002 && !probes && !inputs && !writes);checks++;
}
static void control_preflight(void)
{
    for(unsigned offset=0;offset<2;offset++) {
        const uint8_t code[]={0x6c};setup(code,1);patch();table.graph=true;
        struct ndis_flag_site *s=&table.site[table.count++];
        *s=(struct ndis_flag_site){.rva=0x20,.opcode=0xff,.control={0xff,0xd0},.control_bytes=2};
        memory[0x8020]=0xcc;memory[0x8021]=0xd0;image.pe.sections[0].flags|=0x80000000u;
        assert(ndis_flags_valid(&image));struct trap_frame tf=frame(),old;
        tf.edi=0x8020+offset;expected_address=tf.edi;expected_width=1;old=tf;
        memcpy(before,memory,sizeof(memory));assert(!ndis_flags_breakpoint(&host,&tf,&access));
        assert(!inputs && !writes && !memcmp(&tf,&old,sizeof(tf)) && !memcmp(before,memory,sizeof(memory)));checks++;
    }
}
int main(void)
{
    prepare();transfers();refusal();control_preflight();
    printf("PASS %u pre-I/O INS cases: immutable sites, prefix permutations, widths, address sizes, REP/DF, zero count, atomic refusal and single-element restart\n",checks);
    return 0;
}
