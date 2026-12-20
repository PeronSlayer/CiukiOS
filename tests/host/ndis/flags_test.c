/* Synthetic executable bytes only. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/userhost.h"
static uint8_t memory[16384];
static struct ndis_flag_table table;
static struct ndis_flag_workspace workspace;
static bool owned(void *c,uint32_t g) { (void)c;return g==7; }
static void notify(void *c) { (void)c; }
static int read_mem(void *c,uint32_t at,void *out,uint32_t n)
{ (void)c;if(at<0x100000 || at-0x100000>sizeof(memory) || n>sizeof(memory)-(at-0x100000)) return 0;
  memcpy(out,memory+(at-0x100000),n);return 1; }
static int write_mem(void *c,uint32_t at,const void *in,uint32_t n)
{ (void)c;if(at<0x102000 || at-0x100000>sizeof(memory) || n>sizeof(memory)-(at-0x100000)) return 0;
  memcpy(memory+(at-0x100000),in,n);return 1; }
static int probe_mem(void *,uint32_t,uint32_t);
static const struct ndis_flag_access access={0,read_mem,write_mem,probe_mem,0,0,0,0};
static struct ntimage image;
static struct ndis_user_host host;
static int probe_mem(void *ctx,uint32_t address,uint32_t bytes)
{ (void)ctx;return ndis_flags_writable(&host,address,bytes); }
static void setup(void)
{
    memset(memory,0x90,sizeof(memory));memset(&table,0,sizeof(table));
    image=(struct ntimage){.loaded=true,.hash={42},.platform={.user_host=true,.flag_table=&table},
        .pe={.image=memory,.base=0x100000,.size=sizeof(memory),.section_count=2,
        .sections={{.rva=0,.span=128,.flags=0x60000000},{.rva=4096,.span=128,.flags=0xc0000000}}}};
    host=(struct ndis_user_host){.image=&image,.generation=7,.state=NDIS_HOST_LIVE,.virtual_if=true,
        .ops={.owned=owned,.notify=notify}};
}
static void patch(void) { if(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash)) { fprintf(stderr,"patch: %s at %u\n",workspace.error_reason,workspace.error_rva);assert(0); } }
static void bp(struct trap_frame *tf,unsigned site)
{ tf->vector=3;tf->eip=0x100001+site;assert(ndis_flags_breakpoint(&host,tf,&access));assert(tf->eflags&0x200); }
static void padding_and_rollback(void)
{
    /* Keep mapped padding, including nonzero flag opcodes, in the sweep. */
    for(unsigned zeros=0;zeros<8;zeros++) {
        setup();image.pe.sections[0].span=2+zeros;
        memory[0]=0x9c;memory[1]=0x9d;memset(memory+2,0,zeros);
        patch();assert(table.count==2 && memory[0]==0xcc && memory[1]==0xcc);
        assert(!workspace.error_reason && !workspace.error_rva);
        for(unsigned i=2;i<2+zeros;i++) assert(!memory[i]);
    }
    setup();image.pe.sections[0].span=1;memory[0]=0;
    patch();assert(!table.count && !memory[0]);
    /* A zero immediate/displacement is part of its instruction; only a lone
     * zero at a completed instruction boundary is the padding exception. */
    const uint8_t truncated[][5]={
        {0x66}, {0x0f}, {0xb8,0,0,0}, {0x66,0}, {0x8b,0x05,0,0,0}, {0x00,0x9c}
    };
    const unsigned sizes[]={1,1,4,2,5,2};
    for(unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);i++) {
        setup();memory[0]=0x9c;memcpy(memory+1,truncated[i],sizes[i]);
        image.pe.sections[0].span=1+sizes[i];
        assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
        assert(!table.sealed && !table.count && memory[0]==0x9c);
        assert(workspace.error_rva==1 && !strcmp(workspace.error_reason,"instruction-truncated"));
    }
    /* A later section refusal must not publish or modify earlier sites. */
    setup();memory[0]=0x9c;image.pe.sections[1].flags|=0x20000000;
    memory[4096]=0xf3;memory[4097]=0x9c;
    assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    assert(!table.sealed && !table.count && memory[0]==0x9c);
    assert(workspace.error_rva==4096 && !strcmp(workspace.error_reason,"flag-instruction-prefix"));
    image.pe.sections[1].flags&=~0x20000000u;patch();
    assert(table.count==1 && !workspace.error_reason);
    assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    assert(table.sealed && table.count==1 && memory[0]==0xcc); /* live table retained */
    setup();memory[0]=0x9c;image.pe.dirs[5]=(struct pe_directory){8192,7};
    table.count=5; /* a failed relocation pass also clears unpublished sites */
    assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    assert(!table.count && memory[0]==0x9c && !table.sealed);
    assert(workspace.error_rva==8192 && !strcmp(workspace.error_reason,"flag-relocation-operands-invalid"));
    setup();image.pe.sections[0].span=NDIS_FLAG_SITES+1;
    memset(memory,0x9c,NDIS_FLAG_SITES+1);
    assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    assert(!table.count && !table.sealed && workspace.error_rva==NDIS_FLAG_SITES);
    assert(!strcmp(workspace.error_reason,"flag-site-capacity"));
    for(unsigned i=0;i<=NDIS_FLAG_SITES;i++) assert(memory[i]==0x9c);
}
static unsigned switch_lookup_operand,switch_jump_operand,switch_entries;
static void switch_relocation(unsigned rva)
{
    unsigned at=12288+image.pe.dirs[5].size;assert(at+12<=sizeof(memory));
    pe_put32(memory+at,rva&~4095u);pe_put32(memory+at+4,12);
    pe_put16(memory+at+8,(uint16_t)(0x3000u|(rva&4095)));pe_put16(memory+at+10,0);
    image.pe.dirs[5].size+=12;
}
static void switch_setup(unsigned index,unsigned dest,unsigned cmp,unsigned near,unsigned count)
{
    setup();image.pe.sections[0].span=8192;image.pe.sections[1].rva=12288;image.pe.sections[1].span=4096;
    image.pe.dirs[5]=(struct pe_directory){12288,0};
    memory[16]=0x9c;memory[17]=0x9d;
    uint8_t *c=memory+64;unsigned n=0;
    if(cmp==0) { c[n++]=0x83;c[n++]=(uint8_t)(0xf8|index);c[n++]=(uint8_t)(count-1); }
    else if(cmp==1) { c[n++]=0x81;c[n++]=(uint8_t)(0xf8|index);pe_put32(c+n,count-1);n+=4; }
    else { assert(!index);c[n++]=0x3d;pe_put32(c+n,count-1);n+=4; }
    if(near) { c[n++]=0x0f;c[n++]=0x87;pe_put32(c+n,(uint32_t)(16-(64+n+4)));n+=4; }
    else { c[n++]=0x77;c[n]=(uint8_t)(16-(64+n+1));n++; }
    c[n++]=0x0f;c[n++]=0xb6;c[n++]=(uint8_t)(0x80|(dest<<3)|index);
    switch_lookup_operand=64+n;pe_put32(c+n,image.pe.base+512);switch_relocation(64+n);n+=4;
    c[n++]=0xff;c[n++]=0x24;c[n++]=(uint8_t)(0x85|(dest<<3));
    switch_jump_operand=64+n;pe_put32(c+n,image.pe.base+6144);switch_relocation(64+n);
    switch_entries=count<256?count:256;
    for(unsigned i=0;i<count;i++) memory[512+i]=(uint8_t)i;
    for(unsigned i=0;i<switch_entries;i++) { pe_put32(memory+6144+4*i,image.pe.base+16);switch_relocation(6144+4*i); }
}
static void switch_good(unsigned count)
{
    uint8_t lookup[4096],targets[1024];assert(count<=sizeof(lookup));
    memcpy(lookup,memory+512,count);memcpy(targets,memory+6144,switch_entries*4);
    patch();assert(table.count==2 && memory[16]==0xcc && memory[17]==0xcc);
    assert(!memcmp(lookup,memory+512,count) && !memcmp(targets,memory+6144,switch_entries*4));
    assert(ndis_flags_valid(&image));
}
static void switch_bad(void)
{
    uint8_t before[sizeof(memory)];memcpy(before,memory,sizeof(memory));
    assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    assert(!table.count && !table.sealed && !memcmp(before,memory,sizeof(memory)));
}
static void switch_tables(void)
{
    for(unsigned src=0;src<8;src++) if(src!=4)
        for(unsigned dst=0;dst<8;dst++) if(dst!=4)
            for(unsigned cmp=0;cmp<3;cmp++) if(cmp!=2 || !src)
                for(unsigned near=0;near<2;near++) {
                    unsigned count=cmp?256:128;
                    switch_setup(src,dst,cmp,near,count);switch_good(count);
                }
    switch_setup(2,1,1,1,4096);switch_good(4096); /* inclusive bound */
    switch_setup(2,1,1,1,1);switch_good(1);
    /* Every absolute operand and target pointer requires existing metadata. */
    for(unsigned missing=0;missing<258;missing++) {
        switch_setup(2,1,1,1,256);pe_put16(memory+12288+missing*12+8,0);switch_bad();
        assert(workspace.error_rva==64 && !strcmp(workspace.error_reason,"flag-switch-table-invalid"));
    }
    /* Imported writes occur between preparation and patching. Even a stale
     * prepared workspace cannot permit malformed relocation metadata to hang
     * or read outside the image. No code byte has been published at this point. */
    for(unsigned corrupt=0;corrupt<6;corrupt++) {
        switch_setup(2,1,1,1,256);assert(ndis_flags_prepare(&image.pe,&workspace));
        if(corrupt==0) pe_put32(memory+12288+4,0);
        if(corrupt==1) pe_put32(memory+12288+4,UINT32_MAX);
        if(corrupt==2) pe_put32(memory+12288,UINT32_MAX);
        if(corrupt==3) pe_put16(memory+12288+8,0x5000);
        if(corrupt==4) { pe_put32(memory+12288+4,10);pe_put16(memory+12288+8,0x4000); }
        if(corrupt==5) pe_put32(memory+12288+4,11);
        switch_bad();assert(workspace.error_rva==64 && !strcmp(workspace.error_reason,"flag-switch-table-invalid"));
    }
    for(unsigned bad=0;bad<11;bad++) {
        switch_setup(2,1,1,1,256);
        switch(bad) {
        case 0: pe_put32(memory+66,4096);break; /* bound overflow */
        case 1: pe_put32(memory+switch_lookup_operand,image.pe.base-1);break;
        case 2: pe_put32(memory+switch_lookup_operand,image.pe.base+8192-255);break;
        case 3: pe_put32(memory+switch_lookup_operand,image.pe.base+64);break;
        case 4: pe_put32(memory+switch_jump_operand,image.pe.base+8192-1023);break;
        case 5: pe_put32(memory+switch_jump_operand,image.pe.base+512);break; /* overlap */
        case 6: pe_put32(memory+6144,image.pe.base+512);break; /* lookup target */
        case 7: pe_put32(memory+6144,image.pe.base+6144);break; /* pointer target */
        case 8: pe_put32(memory+6144,image.pe.base+12288);break; /* non-executable */
        case 9: pe_put32(memory+6144,UINT32_MAX);break;
        case 10: pe_put32(memory+72,(uint32_t)(512-(64+12)));break; /* default into lookup */
        }
        switch_bad();assert(workspace.error_rva==64 && !strcmp(workspace.error_reason,"flag-switch-table-invalid"));
    }
    /* The exact table extent ends before an ordinary, unknown instruction. */
    switch_setup(2,1,1,1,256);memory[768]=0x0f;memory[769]=0x10;memory[770]=0xc0;
    switch_bad();assert(workspace.error_rva==768 && !strcmp(workspace.error_reason,"instruction-outside-i686-policy"));
    /* Inconsistent register/branch/prefix forms cannot declare lookup data. */
    for(unsigned bad=0;bad<4;bad++) {
        switch_setup(2,1,1,1,256);
        if(bad==0) memory[switch_lookup_operand-1]^=1;
        else if(bad==1) memory[switch_jump_operand-1]^=8;
        else if(bad==2) memory[71]=0x86; /* JBE instead of JA */
        else memory[63]=0x66; /* word compare changes the bounds domain */
        switch_bad();
    }
    puts("PASS bounded switch tables: all registers/CMP/JA forms, 4096 bytes, exact extents, 258 metadata cuts, target corruption and atomic refusal");
}
/* fx-ndis round 20: the Visual C++ 6 XOR/MOV-byte form (bcm4sbe5.sys) and
 * the unoptimized frame-local form (ixgb325.sys) of the same switch.
 * form 1: CMP index,bound; JA; XOR dest,dest (opcode xor_op); MOV dest8,[index+lookup]; JMP.
 * form 2/3: CMP dword [EBP+disp8/disp32],bound; JA; MOV index,[EBP+disp]; MOVZX; JMP. */
static void switch_form(unsigned form,unsigned index,unsigned dest,uint8_t xor_op,unsigned count,uint32_t local)
{
    setup();image.pe.sections[0].span=8192;image.pe.sections[1].rva=12288;image.pe.sections[1].span=4096;
    image.pe.dirs[5]=(struct pe_directory){12288,0};
    memory[16]=0x9c;memory[17]=0x9d;
    uint8_t *c=memory+64;unsigned n=0;
    if(form==1 || form>=4) { c[n++]=0x81;c[n++]=(uint8_t)(0xf8|index);pe_put32(c+n,count-1);n+=4; }
    else if(form==2) { c[n++]=0x81;c[n++]=0x7d;c[n++]=(uint8_t)local;pe_put32(c+n,count-1);n+=4; }
    else { c[n++]=0x81;c[n++]=0xbd;pe_put32(c+n,local);n+=4;pe_put32(c+n,count-1);n+=4; }
    if(form==4) { c[n++]=0x88;c[n++]=0x45;c[n++]=0x2c; }                 /* MOV byte [EBP+2c],AL */
    if(form==5) { c[n++]=0x89;c[n++]=0x84;c[n++]=0x24;pe_put32(c+n,0x100);n+=4; } /* MOV [ESP+100h],EAX */
    if(form==6) { c[n++]=0x88;c[n++]=0xc1; }                              /* MOV CL,AL: a register */
    if(form==7) { c[n++]=0x88;c[n++]=0x45;c[n++]=0x2c;c[n++]=0x89;c[n++]=0x45;c[n++]=0x30; } /* two stores */
    if(form==8) c[n++]=(uint8_t)(0x50|local);                                 /* PUSH r32 (round 21, ar5211.sys) */
    if(form==9) { c[n++]=0x56;c[n++]=0x57; }                                   /* two pushes */
    c[n++]=0x0f;c[n++]=0x87;pe_put32(c+n,(uint32_t)(16-(64+n+4)));n+=4;
    if(form==2) { c[n++]=0x8b;c[n++]=(uint8_t)(0x45|(index<<3));c[n++]=(uint8_t)local; }
    if(form==3) { c[n++]=0x8b;c[n++]=(uint8_t)(0x85|(index<<3));pe_put32(c+n,local);n+=4; }
    if(form==1) { c[n++]=xor_op;c[n++]=(uint8_t)(0xc0|(dest<<3)|dest);c[n++]=0x8a;c[n++]=(uint8_t)(0x80|(dest<<3)|index); }
    else { c[n++]=0x0f;c[n++]=0xb6;c[n++]=(uint8_t)(0x80|(dest<<3)|index); }
    switch_lookup_operand=64+n;pe_put32(c+n,image.pe.base+512);switch_relocation(64+n);n+=4;
    c[n++]=0xff;c[n++]=0x24;c[n++]=(uint8_t)(0x85|(dest<<3));
    switch_jump_operand=64+n;pe_put32(c+n,image.pe.base+6144);switch_relocation(64+n);
    switch_entries=count<256?count:256;
    for(unsigned i=0;i<count;i++) memory[512+i]=(uint8_t)i;
    for(unsigned i=0;i<switch_entries;i++) { pe_put32(memory+6144+4*i,image.pe.base+16);switch_relocation(6144+4*i); }
}
static void switch_compiler_forms(void)
{
    unsigned good=0;
    for(unsigned src=0;src<8;src++) if(src!=4) for(unsigned dst=0;dst<4;dst++) if(dst!=src)
        for(unsigned op=0;op<2;op++) { switch_form(1,src,dst,op?0x31:0x33,200,0);switch_good(200);good++; }
    for(unsigned form=2;form<=3;form++) for(unsigned src=0;src<8;src++) if(src!=4)
        for(unsigned dst=0;dst<8;dst++) if(dst!=4) {
            switch_form(form,src,dst,0,64,form==2?0xa4:0xfffffe00u);switch_good(64);good++;
        }
    for(unsigned form=4;form<=5;form++) for(unsigned src=0;src<8;src++) if(src!=4) {
        switch_form(form,src,src,0,64,0);switch_good(64);good++;             /* MOVZX into the index (BCMWL5 A3) */
    }
    for(unsigned src=0;src<8;src++) if(src!=4) for(unsigned pushed=0;pushed<8;pushed++) if(pushed!=4) {
        switch_form(8,src,src,0,64,pushed);switch_good(64);good++;            /* PUSH r32 between CMP and JA */
    }
    switch_form(8,2,2,0,64,4);switch_bad();switch_form(9,2,2,0,64,0);switch_bad(); /* PUSH ESP; two pushes */
    switch_form(6,2,1,0,64,0);switch_bad();switch_form(7,2,1,0,64,0);switch_bad();
    /* Forms that do not establish the zero-extended byte or the guarded value. */
    for(unsigned bad=0;bad<7;bad++) {
        if(bad==0) switch_form(1,2,6,0x33,200,0);                         /* MOV DH: not the low byte of ESI */
        if(bad==1) switch_form(1,2,2,0x33,200,0);                         /* dest is the index */
        if(bad==2) { switch_form(1,2,1,0x33,200,0);memory[64+6+6+1]=0xc8; } /* XOR ECX,ECX's peer: XOR EAX,ECX */
        if(bad==3) { switch_form(2,2,1,0,64,0xa4);memory[64+7+6+2]=0xa8; } /* MOV loads another local */
        if(bad==4) switch_form(2,4,1,0,64,0xa4);                          /* ESP index */
        if(bad==5) { switch_form(3,2,1,0,64,0xfffffe00u);pe_put32(memory+64+10+6+2,0xfffffe04u); }
        if(bad==6) { switch_form(1,2,1,0x33,200,0);memory[64+6+6]=0x2b; } /* SUB is no zeroing */
        switch_bad();
    }
    /* Recognized forms with invalid tables refuse as the MOVZX form does. */
    switch_form(1,2,1,0x33,200,0);pe_put32(memory+switch_lookup_operand,image.pe.base+64);switch_bad();
    assert(workspace.error_rva==64 && !strcmp(workspace.error_reason,"flag-switch-table-invalid"));
    switch_form(2,2,1,0,64,0xa4);pe_put16(memory+12288+8,0);switch_bad();
    assert(workspace.error_rva==64 && !strcmp(workspace.error_reason,"flag-switch-table-invalid"));
    printf("PASS bounded switch tables, MSVC forms: %u XOR/MOV-byte, frame-local, scheduled-store and scheduled-PUSH cases, eleven non-forms and invalid tables refused\n",good);
}
static void store_setup(const uint8_t *code,unsigned bytes)
{
    setup();image.pe.sections[1].rva=128;image.pe.sections[1].span=8192;
    memory[0]=0x9c;memory[4]=0x66;memory[5]=0x9d;
    patch();memcpy(memory+32,code,bytes); /* decoder-only bytes, no flag sites here */
}
static struct trap_frame store_frame(void)
{ return (struct trap_frame){.cs=0x1b,.vector=14,.err=7,.eflags=0x202,.eip=0x100020,.user_esp=0x103000}; }
static int store(struct trap_frame *tf,uint32_t at)
{ return ndis_flags_page_fault(&host,tf,at,&access); }
static int read_low(void *ctx,uint32_t at,void *out,uint32_t bytes)
{
    if(at>=0x2000 && at<=0x2100 && bytes<=0x2100-at) {
        memcpy(out,memory+at,bytes);return 1;
    }
    return read_mem(ctx,at,out,bytes);
}
static uint32_t enter_bad_read=UINT32_MAX,enter_bad_write=UINT32_MAX,enter_probe_at,enter_probe_bytes;
static unsigned enter_probes;
static int enter_read(void *ctx,uint32_t at,void *out,uint32_t bytes)
{
    if(enter_bad_read>=at && enter_bad_read-at<bytes) return 0;
    return read_mem(ctx,at,out,bytes);
}
static int enter_probe(void *ctx,uint32_t at,uint32_t bytes)
{
    enter_probes++;enter_probe_at=at;enter_probe_bytes=bytes;
    if(enter_bad_write>=at && enter_bad_write-at<bytes) return 0;
    /* Separate ordinary resident stack allocation below the PE image. Only
     * permissions are probed there; ENTER must not write allocation bytes. */
    if(at>=0xf0000 && at<0x100000 && bytes<=0x100000-at) return 1;
    return probe_mem(ctx,at,bytes);
}
static const struct ndis_flag_access enter_access={0,enter_read,write_mem,enter_probe,0,0,0,0};
#if defined(__x86_64__)
/* The host's native word ENTER shares word transfers/partial BP updates with
 * i386. Its stack is 64-bit, so this is an independent comparison of those
 * semantics, not an i386/H1 or Ciuki protection-fault execution claim. */
static void native_word_enter(uintptr_t sp,uintptr_t bp,unsigned nesting,unsigned allocation,uintptr_t *new_sp,uintptr_t *new_bp)
{
    uintptr_t out_sp=0,out_bp=0;
#define WORD_ENTER(level,bytes) __asm__ volatile( \
    "mov %%rsp, %%r10\n\tmov %%rbp, %%r11\n\tmov %[sp], %%rsp\n\tmov %[bp], %%rbp\n\t" \
    ".byte 0x66,0xc8\n\t.word " #bytes "\n\t.byte " #level "\n\t" \
    "mov %%rsp, %[out_sp]\n\tmov %%rbp, %[out_bp]\n\tmov %%r11, %%rbp\n\tmov %%r10, %%rsp" \
    : [out_sp] "=&a" (out_sp),[out_bp] "=&d" (out_bp) : [sp] "r" (sp),[bp] "r" (bp) : "r10","r11","memory")
#define WORD_CASE(n) case n: if(allocation==65535) { WORD_ENTER(n,65535); } else { WORD_ENTER(n,17); } break
    switch(nesting) {
        WORD_CASE(0);WORD_CASE(1);WORD_CASE(2);WORD_CASE(3);WORD_CASE(4);WORD_CASE(5);WORD_CASE(6);WORD_CASE(7);
        WORD_CASE(8);WORD_CASE(9);WORD_CASE(10);WORD_CASE(11);WORD_CASE(12);WORD_CASE(13);WORD_CASE(14);WORD_CASE(15);
        WORD_CASE(16);WORD_CASE(17);WORD_CASE(18);WORD_CASE(19);WORD_CASE(20);WORD_CASE(21);WORD_CASE(22);WORD_CASE(23);
        WORD_CASE(24);WORD_CASE(25);WORD_CASE(26);WORD_CASE(27);WORD_CASE(28);WORD_CASE(29);WORD_CASE(30);WORD_CASE(31);
        default:assert(0);
    }
#undef WORD_CASE
#undef WORD_ENTER
    *new_sp=out_sp;*new_bp=out_bp;
}
static void enter_native_comparisons(void)
{
    uint8_t *backing=aligned_alloc(65536,131072);assert(backing);uint8_t *native=backing+65536;
    unsigned checks=0;
    for(unsigned nesting=0;nesting<32;nesting++) for(int delta=-65;delta<=65;delta++) for(unsigned large=0;large<2;large++) {
        unsigned allocation=large?65535:17;uint8_t code[]={0x66,0xc8,(uint8_t)allocation,(uint8_t)(allocation>>8),(uint8_t)nesting};
        store_setup(code,sizeof(code));
        for(unsigned i=128;i<sizeof(memory);i++) memory[i]=(uint8_t)(i*37+(i>>7));
        memcpy(native,memory,sizeof(memory));struct trap_frame tf=store_frame();tf.user_esp=0x101002;tf.ebp=tf.user_esp+(uint32_t)delta;
        uintptr_t sp,bp;native_word_enter((uintptr_t)native+0x1002,(uintptr_t)native+0x1002+delta,nesting,allocation,&sp,&bp);
        enter_bad_read=enter_bad_write=UINT32_MAX;
        assert(ndis_flags_page_fault(&host,&tf,0x101001,&enter_access));
        assert(sp==(uintptr_t)native+tf.user_esp-0x100000 && bp==(uintptr_t)native+(tf.ebp&0xffffu));
        assert(!memcmp(native,memory,sizeof(memory)));checks++;
    }
    free(backing);
    printf("PASS %u native x86-64 word ENTER comparisons: overlap, nesting, partial BP and full stack allocation\n",checks);
}
#else
static void enter_native_comparisons(void) { }
#endif
/* Independent sequential display construction. Reads see earlier writes to
 * this scratch memory, as actual ENTER does, including bytewise overlap. */
static void enter_reference(uint8_t *data,struct trap_frame *tf,unsigned width,unsigned allocation,unsigned nesting)
{
    unsigned level=nesting%32;uint32_t sp=tf->user_esp-0x100000,bp=tf->ebp-0x100000;
    sp-=width;
    if(width==2) pe_put16(data+sp,(uint16_t)tf->ebp);else pe_put32(data+sp,tf->ebp);
    uint32_t initial=sp+0x100000;
    if(level) {
        for(unsigned i=1;i<level;i++) {
            bp-=width;uint8_t value[4];memcpy(value,data+bp,width);sp-=width;memcpy(data+sp,value,width);
        }
        sp-=width;
        if(width==2) pe_put16(data+sp,(uint16_t)initial);else pe_put32(data+sp,initial);
    }
    tf->ebp=width==2?(tf->ebp&0xffff0000u)|(initial&0xffffu):initial;
    tf->user_esp=0x100000+sp-allocation;
}
static unsigned enter_case(unsigned word,unsigned addr16,unsigned allocation,unsigned nesting,uint32_t sp,int delta,unsigned fault_byte)
{
    uint8_t code[6];unsigned n=0,width=word?2:4;
    if(word) code[n++]=0x66;
    if(addr16) code[n++]=0x67;
    code[n++]=0xc8;pe_put16(code+n,(uint16_t)allocation);n+=2;code[n++]=(uint8_t)nesting;
    store_setup(code,n);
    for(unsigned i=128;i<sizeof(memory);i++) memory[i]=(uint8_t)(i*37+(i>>7));
    struct trap_frame tf=store_frame();tf.user_esp=sp;tf.ebp=sp+(uint32_t)delta;
    tf.eax=0x12345678;tf.ebx=0x87654321;tf.ecx=0x10203040;tf.edx=0x40302010;
    tf.esi=0xabcdef01;tf.edi=0x10fedcba;tf.eflags=0xed7;
    host.virtual_if=!!(nesting&1);host.sti_shadow=!!(nesting&2);
    if(host.sti_shadow) tf.eflags|=0x100;
    uint8_t expected[sizeof(memory)],original[sizeof(memory)];memcpy(expected,memory,sizeof(memory));memcpy(original,memory,sizeof(memory));
    struct trap_frame wanted=tf,before=tf;enter_reference(expected,&wanted,width,allocation,nesting);
    unsigned bytes=(nesting%32?nesting%32+1:1)*width;
    uint32_t fault=fault_byte<bytes?sp-bytes+fault_byte:wanted.user_esp+fault_byte-bytes;
    wanted.eip+=n;if(host.sti_shadow) wanted.eflags&=~0x100u;
    enter_bad_read=enter_bad_write=UINT32_MAX;enter_probes=0;
    int result=ndis_flags_page_fault(&host,&tf,fault,&enter_access);
    int permitted=wanted.user_esp>=0xf0000 &&
        (wanted.user_esp+width<=0x100000 || (wanted.user_esp>=0x100080 && wanted.user_esp+width<=0x102080));
    assert(result==permitted && enter_probes==1 && enter_probe_at==wanted.user_esp && enter_probe_bytes==width);
    if(permitted) {
        assert(!memcmp(&tf,&wanted,sizeof(tf)) && !memcmp(memory,expected,sizeof(memory)));
        assert(host.virtual_if==!!(nesting&1) && !host.sti_shadow && ndis_flags_valid(&image));
    } else {
        assert(!memcmp(&tf,&before,sizeof(tf)) && !memcmp(memory,original,sizeof(memory)));
        assert(host.virtual_if==!!(nesting&1) && host.sti_shadow==!!(nesting&2));
    }
    return 1;
}
static void enter_stores(void)
{
    unsigned checks=0;const unsigned allocation[]={0,1,17,4095,65535};
    for(unsigned word=0;word<2;word++) for(unsigned address16=0;address16<2;address16++)
        for(unsigned nesting=0;nesting<256;nesting++) for(unsigned i=0;i<sizeof(allocation)/sizeof(*allocation);i++)
            checks+=enter_case(word,address16,allocation[i],nesting,0x101002,256,0);
    /* Full/partial overlap with earlier pushes, as well as source bytes not
     * yet written. Every offset within the maximum display is exercised. */
    for(unsigned word=0;word<2;word++) for(unsigned nesting=0;nesting<32;nesting++)
        for(int delta=-129;delta<=129;delta++)
            checks+=enter_case(word,0,17,nesting,0x101002,delta,0);
    const unsigned levels[]={0,1,2,31};
    for(unsigned word=0;word<2;word++) for(unsigned address16=0;address16<2;address16++)
        for(unsigned l=0;l<sizeof(levels)/sizeof(*levels);l++) {
            unsigned level=levels[l],width=word?2:4,bytes=(level?level+1:1)*width;
            for(unsigned byte=0;byte<bytes+width;byte++)
                checks+=enter_case(word,address16,31,level,0x101002,-1,byte);
        }
    /* Probe failure at every final-operand byte and read failure at every
     * preceding-frame byte preserve memory, all registers and shadow state. */
    for(unsigned word=0;word<2;word++) for(unsigned cut=0;cut<125;cut++) {
        unsigned width=word?2:4;uint8_t code[]={0x66,0xc8,31,0,31};
        store_setup(code+!word,5-!word);struct trap_frame tf=store_frame();tf.user_esp=0x101002;tf.ebp=0x101800;
        host.virtual_if=false;host.sti_shadow=true;tf.eflags|=0x100;
        struct trap_frame before=tf;uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
        enter_bad_read=enter_bad_write=UINT32_MAX;enter_probes=0;
        if(cut<width) enter_bad_write=tf.user_esp-32*width-31+cut;
        else if(cut<width+30*width) enter_bad_read=tf.ebp-30*width+cut-width;
        else continue;
        assert(!ndis_flags_page_fault(&host,&tf,0x101001,&enter_access));
        assert(!memcmp(&tf,&before,sizeof(tf)) && !memcmp(memory,snapshot,sizeof(memory)) && !host.virtual_if && host.sti_shadow);checks++;
    }
    enter_bad_read=enter_bad_write=UINT32_MAX;
    for(unsigned bad=0;bad<17;bad++) {
        uint8_t code[]={0xc8,17,0,31};store_setup(code,sizeof(code));struct trap_frame tf=store_frame();tf.user_esp=0x100140;tf.ebp=0x101800;
        uint32_t fault=tf.user_esp-4;struct ndis_flag_access a=enter_access;
        if(bad<5) { const uint8_t prefixes[]={0xf0,0xf2,0xf3,0x64,0x65};memmove(memory+33,memory+32,4);memory[32]=prefixes[bad]; }
        if(bad==5) a.probe_write=NULL;
        if(bad==6) tf.user_esp=1;
        if(bad==7) tf.user_esp=0xc0000001u;
        if(bad==8) tf.ebp=2;
        if(bad==9) tf.ebp=0xc0000004u;
        if(bad==10) tf.ebp=0x200000; /* unavailable frame */
        if(bad==11) fault=tf.user_esp;
        if(bad==12) fault=tf.user_esp-128-18; /* neither pushes nor probe */
        if(bad==13) image.pe.sections[1].flags&=~0x80000000u;
        if(bad==14) { image.pe.sections[0].flags|=0x80000000u;tf.user_esp=0x100080;fault=0x10007f; }
        if(bad==15) { image.pe.sections[1].span=128;fault=tf.user_esp-4; }
        if(bad==16) { memory[5]=0x9d; } /* immutable site already corrupt */
        struct trap_frame before=tf;uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
        host.virtual_if=false;host.sti_shadow=true;
        assert(!ndis_flags_page_fault(&host,&tf,fault,&a));
        assert(!memcmp(&tf,&before,sizeof(tf)) && !memcmp(memory,snapshot,sizeof(memory)) && !host.virtual_if && host.sti_shadow);checks++;
    }
    printf("PASS %u mediated ENTER cases: all nesting bytes, widths/address prefixes, allocation limits, every display/probe fault byte, overlapping reads and atomic refusal\n",checks);
}
static void scalar_stack_stores(void)
{
    unsigned checks=0;
    const struct ndis_flag_access low_access={0,read_low,write_mem,probe_mem,0,0,0,0};
    for(unsigned form=0;form<36;form++) for(unsigned word=0;word<2;word++)
        for(unsigned addr16=0;addr16<2;addr16++) for(unsigned crossing=0;crossing<2;crossing++) {
            /* ESP addressing has no 16-bit ModR/M encoding. Absolute memory
             * operands above exercise successful 16-bit effective addresses. */
            if(addr16 && (form==21 || form==22 || form==34 || form==35)) continue;
            unsigned width=word?2:4;uint8_t code[15]={0};unsigned n=0;
            if(word) code[n++]=0x66;
            if(addr16) code[n++]=0x67;
            uint32_t values[]={0x12345678,0x23456789,0x3456789a,0x456789ab,
                               crossing?0x101002u:0x100140u,0x56789abc,0x6789abcd,0x789abcde};
            uint32_t expected=0,target=0;bool call=false;unsigned memory_at=0;
            if(form<8) { code[n++]=(uint8_t)(0x50+form);expected=values[form]; }
            else if(form<16) { code[n++]=0xff;code[n++]=(uint8_t)(0xf0+form-8);expected=values[form-8]; }
            else if(form==16) {
                code[n++]=0x68;expected=0x89abcdef;
                if(word) pe_put16(code+n,(uint16_t)expected);else pe_put32(code+n,expected);n+=width;
            } else if(form<20) {
                code[n++]=0x6a;code[n++]=form==17?127:form==18?255:128;
                expected=form==17?127:form==18?UINT32_MAX:0xffffff80u;
            } else if(form==20 || form==33) {
                call=form==33;code[n++]=0xff;code[n++]=(uint8_t)((call?0x10:0x30)+(addr16?6:5));
                if(addr16) { pe_put16(code+n,0x2000);n+=2; }
                else { pe_put32(code+n,0x102000);n+=4; }
                memory_at=0x2000;expected=target=0x1234;
            } else if(form==21 || form==22 || form==34 || form==35) {
                call=form>=34;code[n++]=0xff;
                bool overlap=form==22 || form==35;
                code[n++]=(uint8_t)((call?0x10:0x30)+(overlap?0x44:4));code[n++]=0x24;
                if(overlap) code[n++]=(uint8_t)(0u-width);
                memory_at=values[4]-0x100000-(overlap?width:0);expected=target=0x1234;
            } else if(form==23 || form==24) {
                call=true;code[n++]=0xe8;
                if(word) pe_put16(code+n,form==23?8:0xfff8);else pe_put32(code+n,form==23?8:0xfffffff8u);
                n+=width;target=0x100020+n+(form==23?8u:0u-8);
            } else { call=true;code[n++]=0xff;code[n++]=(uint8_t)(0xd0+form-25);target=values[form-25]; }
            if(call) { expected=0x100020+n;if(word) target&=0xffff; }
            else target=0x100020+n;
            for(unsigned byte=0;byte<width;byte++) {
                store_setup(code,n);struct trap_frame tf=store_frame();
                tf.eax=values[0];tf.ecx=values[1];tf.edx=values[2];tf.ebx=values[3];tf.user_esp=values[4];
                tf.ebp=values[5];tf.esi=values[6];tf.edi=values[7];
                tf.eflags=0xed7;
                if(byte&1) { host.sti_shadow=true;host.virtual_if=true;tf.eflags|=0x100; }
                else host.virtual_if=false;
                if(memory_at) { if(word) pe_put16(memory+memory_at,0x1234);else pe_put32(memory+memory_at,0x1234); }
                struct trap_frame before=tf,wanted=before;uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
                uint32_t dest=tf.user_esp-width;assert(ndis_flags_page_fault(&host,&tf,dest+byte,&low_access));
                wanted.user_esp=dest;wanted.eip=target;if(byte&1) wanted.eflags&=~0x100u;
                assert(!memcmp(&wanted,&tf,sizeof(tf)) && host.virtual_if==!!(byte&1) && !host.sti_shadow);
                if(word) pe_put16(snapshot+(dest-0x100000),(uint16_t)expected);else pe_put32(snapshot+(dest-0x100000),expected);
                assert(!memcmp(snapshot,memory,sizeof(memory)) && ndis_flags_valid(&image));checks++;
            }
        }
    const uint8_t bad_code[][8]={
        {0xf0,0x50},{0xf2,0x50},{0xf3,0x50},{0x64,0x50},{0x65,0x50},
        {0xf0,0xe8,0,0,0,0},{0xf3,0xff,0xd0},
        {0xff,0x1d,0,0x20,0x10,0},{0xff,0x2d,0,0x20,0x10,0}, /* far CALL/JMP */
        {0x06},{0x0e},{0x16},{0x1e},{0x0f,0xa0},{0x0f,0xa8}, /* segment PUSH */
        {0x50},{0x50},{0x50},{0x50},{0x50},{0x50},
        {0xff,0x35,0,0,0xf0,0xff},{0xff,0xd0}
    };
    const unsigned lengths[]={2,2,2,2,2,6,3,6,6,1,1,1,1,2,2,1,1,1,1,1,1,6,2};
    for(unsigned bad=0;bad<sizeof(lengths)/sizeof(*lengths);bad++) {
        store_setup(bad_code[bad],lengths[bad]);struct trap_frame tf=store_frame();tf.user_esp=0x100140;
        uint32_t fault=tf.user_esp-4;
        if(bad==15) tf.user_esp=2;
        if(bad==16) { tf.user_esp=0x100002;fault=0x100000; }
        if(bad==17) fault=tf.user_esp;
        if(bad==18) fault=tf.user_esp-5;
        if(bad==19) image.pe.sections[1].flags&=~0x80000000u;
        if(bad==20) { image.pe.sections[0].flags|=0x80000000u;tf.user_esp=0x100004;fault=0x100000; }
        if(bad==22) tf.eax=0xc0000000;
        struct trap_frame before=tf;uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
        host.virtual_if=false;host.sti_shadow=true;
        assert(!store(&tf,fault) && !memcmp(&before,&tf,sizeof(tf)) && !memcmp(snapshot,memory,sizeof(memory)));
        assert(!host.virtual_if && host.sti_shadow);checks++;
    }
    printf("PASS %u mediated scalar stack cases: PUSH register/immediate/memory, near CALL relative/indirect, original ESP, word targets, cross-page and atomic refusal\n",checks);
}
static void push_all_stores(void)
{
    const uint8_t code[][3]={{0x60},{0x66,0x60},{0x67,0x60},{0x67,0x66,0x60}};
    const unsigned length[]={1,2,2,3};
    unsigned checks=0;
    for(unsigned form=0;form<4;form++) for(unsigned crossing=0;crossing<2;crossing++)
        for(unsigned byte=0;byte<(form&1?16u:32u);byte++) {
            unsigned width=form&1?2:4,bytes=width*8;
            store_setup(code[form],length[form]);
            struct trap_frame tf=store_frame();tf.user_esp=crossing?0x101008:0x100140;
            tf.eax=0x12345678;tf.ecx=0x89abcdef;tf.edx=0x11223344;tf.ebx=0x55667788;
            tf.ebp=0x99aabbcc;tf.esi=0xddeeff00;tf.edi=0x13579bdf;
            tf.eflags=0xed7; /* IF, DF and all arithmetic bits */
            if(byte&1) { host.sti_shadow=true;host.virtual_if=true;host.shadow_tf=false;tf.eflags|=0x100; }
            else host.virtual_if=false;
            struct trap_frame before=tf;uint8_t expected[32];
            const uint32_t values[]={0x13579bdf,0xddeeff00,0x99aabbcc,before.user_esp,
                                     0x55667788,0x11223344,0x89abcdef,0x12345678};
            for(unsigned i=0;i<8;i++) {
                if(width==4) pe_put32(expected+i*4,values[i]);
                else pe_put16(expected+i*2,(uint16_t)values[i]);
            }
            unsigned dest=before.user_esp-bytes;uint8_t low=memory[dest-image.pe.base-1],high=memory[before.user_esp-image.pe.base];
            assert(store(&tf,dest+byte));
            assert(!memcmp(memory+(dest-image.pe.base),expected,bytes));
            assert(memory[dest-image.pe.base-1]==low && memory[before.user_esp-image.pe.base]==high);
            struct trap_frame wanted=before;wanted.eip+=length[form];wanted.user_esp=dest;
            if(byte&1) wanted.eflags&=~0x100u;
            assert(!memcmp(&wanted,&tf,sizeof(tf)) && host.virtual_if==!!(byte&1) && !host.sti_shadow);
            assert(memory[0]==0xcc && memory[5]==0xcc && ndis_flags_valid(&image));checks++;
        }
    for(unsigned bad=0;bad<11;bad++) {
        const uint8_t invalid[][2]={{0xf0,0x60},{0xf2,0x60},{0xf3,0x60},{0x64,0x60},{0x65,0x60}};
        store_setup(bad<5?invalid[bad]:code[0],bad<5?2:1);
        struct trap_frame tf=store_frame();tf.user_esp=0x100140;uint32_t fault=0x100120;
        if(bad==5) tf.user_esp=16; /* subtraction underflow */
        if(bad==6) { tf.user_esp=0x100010;fault=0x100000; } /* outside image */
        if(bad==7) { tf.user_esp=0x100020;fault=0x100000; } /* immutable sites */
        if(bad==8) fault=0x10011f; /* outside complete store */
        if(bad==9) fault=tf.user_esp;
        if(bad==10) image.pe.sections[1].flags&=~0x80000000u; /* read-only destination */
        struct trap_frame before=tf;uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
        host.virtual_if=false;host.sti_shadow=true;
        assert(!store(&tf,fault) && !memcmp(&before,&tf,sizeof(tf)) && !memcmp(snapshot,memory,sizeof(memory)));
        assert(!host.virtual_if && host.sti_shadow);checks++;
    }
    printf("PASS %u mediated PUSHA/PUSHAD cases: original SP/ESP, 16/32-bit frames, every fault byte, cross-page, virtual IF/STI retirement and atomic refusal\n",checks);
}
static void mediated_stores(void)
{
    const uint8_t mov[]={0xc7,0x05,0x00,0x01,0x10,0x00,0x78,0x56,0x34,0x12};
    store_setup(mov,sizeof(mov));struct trap_frame tf=store_frame();
    assert(store(&tf,0x100100) && pe_u32(memory+256)==0x12345678 && tf.eip==0x10002a);
    assert(ndis_flags_valid(&image) && memory[0]==0xcc && memory[5]==0xcc && host.virtual_if);
    memcpy(memory+256,"abcdef",6);
    assert(ndis_flags_store(&host,0x100101,memory+256,5) && !memcmp(memory+256,"aabcde",6));
    /* INIT retirement may leave a protected page containing data only. The
     * faulting store can execute in a separate resident dispatcher/code page. */
    image.pe.sections[0].span=0;table.count=0;
    memcpy(memory+0x3000,mov,sizeof(mov));tf=store_frame();tf.eip=0x103000;
    assert(!(pe_page_flags(&image.pe,0)&0x20000000u));
    assert(store(&tf,0x100100) && pe_u32(memory+256)==0x12345678);
    store_setup(mov,sizeof(mov));
    /* Whole-store preflight preserves code, registers and flags on refusal. */
    uint8_t data[4]={0x9c,1,2,3};
    image.pe.sections[0].flags|=0x80000000;
    assert(!ndis_flags_store(&host,0x100000,data,4) && memory[0]==0xcc);
    data[0]=0x9c;assert(!ndis_flags_store(&host,0x100000,data,1));
    data[0]=0x67;assert(!ndis_flags_store(&host,0x100004,data,1));
    data[0]=0x66;assert(ndis_flags_store(&host,0x100004,data,1));
    assert(!ndis_flags_store(&host,0x103fff,data,4));
    memory[5]=0x9d;assert(!ndis_flags_store(&host,0x100100,data,1));memory[5]=0xcc;
    image.pe.sections[0].flags&=~0x80000000u;
    assert(!ndis_flags_store(&host,0x100010,data,1)); /* real read-only section */
    const uint8_t sib[]={0x88,0x64,0x8b,0xf0}; /* MOV [EBX+ECX*4-16],AH */
    store_setup(sib,sizeof(sib));tf=store_frame();tf.ebx=0x100100;tf.ecx=8;tf.eax=0x7200;
    assert(store(&tf,0x100110) && memory[272]==0x72 && tf.eip==0x100024);
    const uint8_t mov16[]={0x66,0xa3,0xff,0x0f,0x10,0};
    store_setup(mov16,sizeof(mov16));tf=store_frame();tf.eax=0x12345678;
    assert(store(&tf,0x100fff) && pe_u16(memory+4095)==0x5678); /* crosses pages */
    const uint8_t xchg[]={0x87,0x05,0,1,0x10,0};
    store_setup(xchg,sizeof(xchg));tf=store_frame();tf.eax=11;pe_put32(memory+256,22);
    assert(store(&tf,0x100100) && tf.eax==22 && pe_u32(memory+256)==11);
    const uint8_t xadd[]={0xf0,0x0f,0xc1,0x0d,0,1,0x10,0};
    store_setup(xadd,sizeof(xadd));tf=store_frame();tf.ecx=UINT32_MAX;pe_put32(memory+256,1);
    assert(store(&tf,0x100100) && tf.ecx==1 && !pe_u32(memory+256) && (tf.eflags&0x41)==0x41);
    const uint8_t cmpxchg[]={0xf0,0x0f,0xb1,0x0d,0,1,0x10,0};
    for(unsigned match=0;match<2;match++) {
        store_setup(cmpxchg,sizeof(cmpxchg));tf=store_frame();tf.eax=match?7:9;tf.ecx=11;pe_put32(memory+256,7);
        assert(store(&tf,0x100100) && tf.eax==7 && !!(tf.eflags&0x40)==!!match);
        assert(pe_u32(memory+256)==(match?11:7));
    }
    const uint8_t pop[]={0x8f,0x44,0x24,0xfc}; /* POP [ESP-4] uses incremented ESP */
    store_setup(pop,sizeof(pop));tf=store_frame();tf.user_esp=0x100100;pe_put32(memory+256,42);
    assert(store(&tf,0x100100) && tf.user_esp==0x100104 && pe_u32(memory+256)==42);
    const uint8_t rep[]={0xf3,0xab};
    store_setup(rep,sizeof(rep));tf=store_frame();tf.eax=0x01020304;tf.edi=0x100100;tf.ecx=3;
    host.sti_shadow=true;tf.eflags|=0x100;
    for(unsigned i=0;i<3;i++) {
        assert(store(&tf,0x100100+4*i) && pe_u32(memory+256+4*i)==0x01020304);
        assert(tf.ecx==2-i && tf.edi==0x100104+4*i);
        assert(tf.eip==(i==2?0x100022:0x100020) && host.sti_shadow==(i!=2));
    }
    const uint8_t movs[]={0xf3,0xa4};
    store_setup(movs,sizeof(movs));tf=store_frame();tf.edi=0x100102;tf.esi=0x103002;tf.ecx=3;tf.eflags|=0x400;
    memcpy(memory+0x3000,"abc",3);
    for(unsigned i=0;i<3;i++) assert(store(&tf,0x100102-i));
    assert(!memcmp(memory+256,"abc",3) && tf.edi==0x1000ff && tf.esi==0x102fff && !tf.ecx);
    /* Unknown encodings, invalid prefixes, unrelated faults, stale ownership,
     * unmapped sources and immutable sites cannot advance or mutate state. */
    const uint8_t bad[][10]={{0xf0,0x89,0x05,0,1,0x10,0},{0x64,0x89,0x05,0,1,0x10,0},
        {0x0f,0x11,0x05,0,1,0x10,0},{0xc7,0x0d,0,1,0x10,0,1,0,0,0},
        {0x39,0x05,0,1,0x10,0},{0xf2,0xab},{0xd9,0x1d,0,1,0x10,0}};
    const unsigned sizes[]={7,7,7,10,6,2,6};
    for(unsigned i=0;i<7;i++) {
        store_setup(bad[i],sizes[i]);tf=store_frame();tf.edi=0x100100;tf.ecx=1;
        struct trap_frame before=tf;uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
        assert(!store(&tf,0x100100) && !memcmp(&tf,&before,sizeof(tf)) && !memcmp(snapshot,memory,sizeof(memory)));
    }
    store_setup(mov,sizeof(mov));tf=store_frame();
    for(unsigned err=0;err<32;err++) if(err!=7) { tf.err=err;assert(!store(&tf,0x100100)); }
    tf.err=7;assert(!store(&tf,0x101000) && !store(&tf,0xc0000000));
    host.generation=8;assert(!store(&tf,0x100100));host.generation=7;
    uint8_t attack[sizeof(mov)];memcpy(attack,mov,sizeof(mov));pe_put32(attack+2,0x100004);
    store_setup(attack,sizeof(attack));image.pe.sections[0].flags|=0x80000000;tf=store_frame();
    struct trap_frame before=tf;assert(!store(&tf,0x100004) && !memcmp(&before,&tf,sizeof(tf)));
}
static void arithmetic_stores(void)
{
    const uint32_t values[]={0,1,15,16,127,128,255,256,32767,32768,65535,0x7fffffff,0x80000000,UINT32_MAX};
    for(unsigned width=1;width<=4;width*=2) for(unsigned op=0;op<7;op++)
    for(unsigned carry=0;carry<2;carry++) for(unsigned i=0;i<14;i++) for(unsigned j=0;j<14;j++) {
        uint8_t code[8]={0x66,0x81,0x05,0,1,0x10,0};unsigned n=width==2?1:0;
        code[n]=width==1?0x80:0x81;code[n+1]=(uint8_t)(0x05|(op<<3));
        pe_put32(code+n+2,0x100100);
        uint8_t full[16];memcpy(full,code,n+6);pe_put32(full+n+6,values[j]);
        store_setup(full,n+6+width);
        struct trap_frame tf=store_frame();tf.eflags|=carry;pe_put32(memory+256,values[i]);
        assert(store(&tf,0x100100));
        uint64_t modulus=1ull<<(width*8),mask=modulus-1;uint32_t x=values[i]&mask,y=values[j]&mask;
        uint32_t cin=(op==2 || op==3)?carry:0,z;bool cf=false,of=false,af=false;
        int64_t sx=(x&(modulus>>1))?(int64_t)x-(int64_t)modulus:x;
        int64_t sy=(y&(modulus>>1))?(int64_t)y-(int64_t)modulus:y,result=0;
        if(op==0 || op==2) {
            z=(x+y+cin)&mask;cf=(uint64_t)x+y+cin>mask;
            af=(x&15)+(y&15)+cin>15;result=sx+sy+cin;
        } else if(op==3 || op==5) {
            z=(x-y-cin)&mask;cf=x<(uint64_t)y+cin;af=(x&15)<(y&15)+cin;result=sx-sy-cin;
        } else z=op==1?x|y:op==4?x&y:x^y;
        if(op==0 || op==2 || op==3 || op==5) of=result<-(int64_t)(modulus>>1) || result>=(int64_t)(modulus>>1);
        unsigned bits=0;for(unsigned k=0;k<8;k++) bits+=(z>>k)&1;
        uint32_t expected=cf|(of?0x800:0)|(af?16:0)|(!z?0x40:0)|((z&(modulus>>1))?0x80:0)|(!(bits&1)?4:0);
        assert((pe_u32(memory+256)&mask)==z && (tf.eflags&0x8d5)==expected && (tf.eflags&0x200));
    }
}
static void bit_and_conditional_stores(void)
{
    for(unsigned flags=0;flags<32;flags++) for(unsigned cc=0;cc<16;cc++) {
        uint8_t code[]={0x0f,(uint8_t)(0x90+cc),0x05,0,1,0x10,0};store_setup(code,sizeof(code));
        struct trap_frame tf=store_frame();
        bool c=flags&1,z=flags&2,s=flags&4,o=flags&8,p=flags&16;
        tf.eflags|=c|(z?0x40:0)|(s?0x80:0)|(o?0x800:0)|(p?4:0);
        const bool expected[]={o,!o,c,!c,z,!z,c||z,!c&&!z,s,!s,p,!p,s!=o,s==o,z||(s!=o),!z&&(s==o)};
        uint32_t before=tf.eflags;
        assert(store(&tf,0x100100) && memory[256]==expected[cc] && tf.eflags==before);
    }
    for(unsigned kind=0;kind<3;kind++) for(unsigned negative=0;negative<2;negative++) {
        uint8_t code[]={0xf0,0x0f,kind==0?0xab:kind==1?0xb3:0xbb,0x0d,0,1,0x10,0};
        store_setup(code,sizeof(code));struct trap_frame tf=store_frame();tf.ecx=negative?UINT32_MAX:33;
        unsigned offset=negative?252:260;uint32_t bit=negative?0x80000000u:2u;
        pe_put32(memory+offset,kind==0?0:bit);
        assert(store(&tf,0x100000+offset));
        assert(pe_u32(memory+offset)==(kind==0?bit:0) && !!(tf.eflags&1)==(kind!=0));
    }
    const uint8_t immediate[]={0xf0,0x0f,0xba,0x2d,0,1,0x10,0,31};
    store_setup(immediate,sizeof(immediate));struct trap_frame tf=store_frame();pe_put32(memory+256,0);
    assert(store(&tf,0x100100) && pe_u32(memory+256)==0x80000000);
    const uint8_t cmp8[]={0xf0,0x0f,0xc7,0x0d,0,1,0x10,0};
    for(unsigned match=0;match<2;match++) {
        store_setup(cmp8,sizeof(cmp8));tf=store_frame();tf.eflags|=0x895;tf.eax=7;tf.edx=match?9:11;tf.ebx=13;tf.ecx=17;
        pe_put32(memory+256,7);pe_put32(memory+260,9);uint32_t before=tf.eflags;
        assert(store(&tf,0x100104) && tf.eax==7 && tf.edx==9);
        assert(pe_u32(memory+256)==(match?13:7) && pe_u32(memory+260)==(match?17:9));
        assert(tf.eflags==((before&~0x40u)|(match?0x40u:0)));
    }
}
#if defined(__x86_64__)
static uint32_t actual_shift(unsigned op,unsigned width,unsigned count,unsigned carry,uint32_t value,uint32_t *eflags)
{
    unsigned long flags,initial=0x202|carry;
#define SHIFT_ASM(name) do { \
    if(width==1) __asm__ volatile("pushq %3; popfq; " name "b %%cl, %b0; pushfq; popq %1":"+a"(value),"=r"(flags):"c"(count),"r"(initial):"cc"); \
    else if(width==2) __asm__ volatile("pushq %3; popfq; " name "w %%cl, %w0; pushfq; popq %1":"+a"(value),"=r"(flags):"c"(count),"r"(initial):"cc"); \
    else __asm__ volatile("pushq %3; popfq; " name "l %%cl, %0; pushfq; popq %1":"+a"(value),"=r"(flags):"c"(count),"r"(initial):"cc"); \
} while(0)
    switch(op) {
    case 0:SHIFT_ASM("rol");break;case 1:SHIFT_ASM("ror");break;
    case 2:SHIFT_ASM("rcl");break;case 3:SHIFT_ASM("rcr");break;
    case 4:case 6:SHIFT_ASM("shl");break;case 5:SHIFT_ASM("shr");break;default:SHIFT_ASM("sar");break;
    }
#undef SHIFT_ASM
    *eflags=(uint32_t)flags;return value;
}
static void shift_stores(void)
{
    const uint32_t values[]={0,1,0x15,0x80,0x8000,0x80000000,0x7fffffff,UINT32_MAX};
    for(unsigned width=1;width<=4;width*=2) for(unsigned op=0;op<8;op++)
    for(unsigned count=0;count<=32;count++) for(unsigned carry=0;carry<2;carry++) for(unsigned i=0;i<8;i++) {
        uint8_t code[8];unsigned n=width==2?1:0;code[0]=0x66;code[n]=width==1?0xc0:0xc1;
        code[n+1]=(uint8_t)(0x05|(op<<3));pe_put32(code+n+2,0x100100);code[n+6]=(uint8_t)count;
        store_setup(code,n+7);struct trap_frame tf=store_frame();tf.eflags|=carry;
        pe_put32(memory+256,values[i]);assert(store(&tf,0x100100));
        uint32_t flags,expected=actual_shift(op,width,count,carry,values[i],&flags);
        uint32_t mask=width==4?UINT32_MAX:(1u<<(width*8))-1;
        uint32_t defined=(count&31)?1:0x8d5;
        if((count&31)==1) defined|=0x800;
        if(op>=4 && (count&31)) {
            defined|=0xc4;
            if((count&31)>=width*8 && op!=7) defined&=~1u; /* architectural CF undefined */
        }
        if((pe_u32(memory+256)&mask)!=(expected&mask) || (tf.eflags&defined)!=(flags&defined))
            fprintf(stderr,"shift width=%u op=%u count=%u carry=%u input=%x value=%x/%x flags=%x/%x mask=%x\n",width,op,count,carry,values[i],pe_u32(memory+256)&mask,expected&mask,tf.eflags,flags,defined);
        assert((pe_u32(memory+256)&mask)==(expected&mask) && (tf.eflags&defined)==(flags&defined));
    }
}
static uint32_t actual_double_shift(bool right,unsigned width,unsigned count,uint32_t value,
                                    uint32_t source,uint32_t initial,uint32_t *eflags)
{
    unsigned long flags,start=initial;
#define DOUBLE_SHIFT_ASM(name) do { \
    if(width==2) __asm__ volatile("pushq %3; popfq; " name "w %%cl, %w4, %w0; pushfq; popq %1" \
        :"+a"(value),"=r"(flags):"c"(count),"r"(start),"d"(source):"cc"); \
    else __asm__ volatile("pushq %3; popfq; " name "l %%cl, %4, %0; pushfq; popq %1" \
        :"+a"(value),"=r"(flags):"c"(count),"r"(start),"d"(source):"cc"); \
} while(0)
    if(right) DOUBLE_SHIFT_ASM("shrd");else DOUBLE_SHIFT_ASM("shld");
#undef DOUBLE_SHIFT_ASM
    *eflags=(uint32_t)flags;return value;
}
static void double_shift_stores(void)
{
    const uint32_t values[]={0,1,0x15,0x80,0x8000,0x80000000,0x7fffffff,UINT32_MAX};
    const uint8_t counts[]={0,1,2,7,15,16,17,31,32,33,63,127,128,255};
    unsigned checks=0;
    for(unsigned width=2;width<=4;width*=2) for(unsigned right=0;right<2;right++)
    for(unsigned cl=0;cl<2;cl++) for(unsigned k=0;k<sizeof(counts);k++)
    for(unsigned flags=0;flags<2;flags++) for(unsigned i=0;i<8;i++) for(unsigned j=0;j<8;j++) {
        uint8_t code[10]={0x66};unsigned n=width==2?1:0,count=counts[k];
        code[n]=0x0f;code[n+1]=(uint8_t)((right?0xac:0xa4)+cl);code[n+2]=0x15; /* EDX */
        pe_put32(code+n+3,0x100100);code[n+7]=(uint8_t)count;
        unsigned bytes=n+7+!cl;store_setup(code,bytes);
        struct trap_frame tf=store_frame();tf.eflags|=flags?0x8d5:0;
        tf.ecx=0x12340000|count;tf.edx=values[j];pe_put32(memory+256,values[i]);
        uint32_t initial=tf.eflags,actual,expected=actual_double_shift(right,width,count,values[i],values[j],initial,&actual);
        assert(store(&tf,0x100100) && tf.eip==0x100020+bytes && tf.edx==values[j] && tf.ecx==(0x12340000|count));
        uint32_t mask=width==4?UINT32_MAX:0xffffu,nshift=count&31;
        if(nshift<=width*8) {
            uint32_t defined=nshift?0xc5u:0x8d5u;if(nshift==1) defined|=0x800;
            assert((pe_u32(memory+256)&mask)==(expected&mask));
            assert((tf.eflags&defined)==(actual&defined));
        } /* Larger 16-bit counts have architecturally undefined results/flags. */
        if(width==2) assert((pe_u32(memory+256)&0xffff0000u)==(values[i]&0xffff0000u));
        assert((tf.eflags&~0x8c5u)==(initial&~0x8c5u) && host.virtual_if && ndis_flags_valid(&image));
        checks++;
    }
    /* Every source register, including ECX (also the count) and ESP. */
    for(unsigned reg=0;reg<8;reg++) for(unsigned cl=0;cl<2;cl++) {
        uint8_t code[]={0x0f,(uint8_t)(0xa4+cl),(uint8_t)(0x05|(reg<<3)),0,1,0x10,0,3};
        store_setup(code,8-cl);struct trap_frame tf=store_frame();tf.ecx=3;
        tf.eax=0x92345678;tf.edx=0x87654321;tf.ebx=0x23456789;tf.ebp=0x456789ab;tf.esi=0x56789abc;tf.edi=0x6789abcd;
        uint32_t sources[]={tf.eax,tf.ecx,tf.edx,tf.ebx,tf.user_esp,tf.ebp,tf.esi,tf.edi};
        struct trap_frame before=tf;pe_put32(memory+256,0x81234567);
        uint32_t actual,expected=actual_double_shift(false,4,3,0x81234567,sources[reg],tf.eflags,&actual);
        assert(store(&tf,0x100100) && pe_u32(memory+256)==expected);
        before.eip+=8-cl;before.eflags=tf.eflags;assert(!memcmp(&before,&tf,sizeof(tf)));
    }
    /* Unaligned cross-page destination with SIB addressing, fault in last byte. */
    const uint8_t cross[]={0x0f,0xad,0x54,0x73,0xf0}; /* SHRD [EBX+ESI*2-16],EDX,CL */
    store_setup(cross,sizeof(cross));struct trap_frame tf=store_frame();tf.ebx=0x100fff;tf.esi=8;tf.ecx=1;tf.edx=1;
    pe_put32(memory+4095,3);assert(store(&tf,0x101002) && pe_u32(memory+4095)==0x80000001);
    /* Invalid LOCK/REP/FS, register destination, unmapped or immutable target. */
    const uint8_t bad[][10]={{0xf0,0x0f,0xa4,0x15,0,1,0x10,0,1},
        {0xf3,0x0f,0xad,0x15,0,1,0x10,0}, {0x64,0x0f,0xad,0x15,0,1,0x10,0},
        {0x0f,0xa4,0xd0,1}, {0x0f,0xac,0x15,0xfe,0x3f,0x10,0,1},
        {0x0f,0xa4,0x15,4,0,0x10,0,1}};
    const unsigned sizes[]={9,8,8,4,8,8};
    for(unsigned i=0;i<6;i++) {
        store_setup(bad[i],sizes[i]);image.pe.sections[0].flags|=0x80000000;
        tf=store_frame();tf.edx=UINT32_MAX;tf.ecx=1;tf.eflags|=0x100;host.sti_shadow=true;
        uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));struct trap_frame before=tf;
        assert(!store(&tf,i==4?0x103ffe:i==5?0x100004:0x100100));
        assert(!memcmp(&tf,&before,sizeof(tf)) && !memcmp(memory,snapshot,sizeof(memory)) && host.sti_shadow && host.virtual_if);
    }
    printf("PASS %u SHLD/SHRD mediated cases and native defined-result comparisons\n",checks);
}
#else
static void shift_stores(void) { }
static void double_shift_stores(void) { }
#endif
/* fx-ndis round 20: a relocation table beyond the initial operand array
 * (Intel PRO/Wireless w29n5x/w70n5x) grows through the allocator. */
static unsigned grow_allocations,grow_releases;static bool grow_refuse;
static void *grow_allocate(void *ctx,uint32_t bytes)
{ (void)ctx;if(grow_refuse) return NULL;grow_allocations++;return malloc(bytes); }
static void grow_release(void *ctx,void *p,uint32_t bytes) { (void)ctx;(void)bytes;grow_releases++;free(p); }
static uint8_t *grow_image(unsigned operands,uint32_t *size,uint32_t first_rva)
{
    *size=0x40000;uint8_t *m=malloc(*size);assert(m);memset(m,0x90,*size);
    m[0]=0x9c;                                                   /* one flag site in the code */
    if(first_rva==1) m[0]=0x66,m[1]=0x9c;                       /* 66 9c with an operand inside it */
    uint32_t dir=0x30000,at=dir,rva=first_rva;
    for(unsigned done=0;done<operands;) {
        uint32_t page=rva&~4095u,block=at;unsigned n=0;at+=8;
        while(done<operands && (rva&~4095u)==page) { pe_put16(m+at,(uint16_t)(0x3000|(rva&4095)));at+=2;rva+=4;n++;done++; }
        if(n&1) { pe_put16(m+at,0);at+=2;n++; }                  /* ABSOLUTE padding keeps blocks 4-aligned */
        pe_put32(m+block,page);pe_put32(m+block+4,8+n*2);
    }
    image=(struct ntimage){.loaded=true,.hash={42},.platform={.user_host=true,.flag_table=&table},
        .pe={.image=m,.base=0x400000,.size=*size,.section_count=2,
        .sections={{.rva=0,.span=4096,.flags=0x60000000},{.rva=4096,.span=0x2c000,.flags=0xc0000000}}}};
    image.pe.dirs[5]=(struct pe_directory){dir,at-dir};
    return m;
}
static void relocation_growth(void)
{
    uint32_t size;
    for(unsigned c=0;c<5;c++) {
        memset(&table,0,sizeof(table));
        struct ndis_flag_workspace *w=calloc(1,sizeof(*w));assert(w);
        uint8_t *m=grow_image(c==3?NDIS_RELOC_OPERANDS:20000,&size,c==4?1:4096);
        grow_allocations=grow_releases=0;grow_refuse=c==2;
        if(c) { w->allocate=grow_allocate;w->release=grow_release; }
        int ok=ndis_flags_patch(&image.pe,&table,w,image.hash);
        if(c==0) assert(!ok && !strcmp(w->error_reason,"flag-relocation-operands-invalid")); /* no allocator: the initial array */
        if(c==1) assert(ok && table.count==1 && m[0]==0xcc && grow_allocations==1 && grow_releases==1 && w->operand==w->initial && !w->grown);
        if(c==2) assert(!ok && !strcmp(w->error_reason,"flag-relocation-memory") && !table.count && m[0]==0x9c);
        if(c==3) assert(ok && !grow_allocations && !grow_releases);                         /* fits: no allocation */
        if(c==4) assert(!ok && !strcmp(w->error_reason,"flag-relocation-boundary") && grow_allocations==grow_releases);
        free(m);free(w);
    }
    puts("PASS flag sweep relocation operands: 20,000 HIGHLOW records grow through the allocator and are released; "
         "no allocator or no memory refuses; a relocation over a flag site still refuses");
}
#define NDIS_TEST_STRING_LIMIT 4096u /* flags.c NDIS_CODE_STRING */
/* fx-ndis round 21 (lead decision 3): data inside executable sections.
 * Image: code section [0,0x2000), data section [0x2000,0x3000), relocation
 * blocks from 0x3000; base 0x400000; the workspace grows through malloc. */
static uint8_t *cd;static struct ndis_flag_workspace *cw;static uint32_t cd_reloc;
static void cd_setup(void)
{
    free(cd);free(cw);cd=malloc(0x40000);cw=calloc(1,sizeof(*cw));assert(cd && cw);
    memset(cd,0x90,0x2000);memset(cd+0x2000,0,0x3e000);memset(&table,0,sizeof(table));
    cw->allocate=grow_allocate;cw->release=grow_release;grow_refuse=false;
    image=(struct ntimage){.loaded=true,.hash={42},.platform={.user_host=true,.flag_table=&table},
        .pe={.image=cd,.base=0x400000,.size=0x40000,.entry=0x1f00,.section_count=2,
        .sections={{.rva=0,.span=0x2000,.flags=0x60000000},{.rva=0x2000,.span=0x2c000,.flags=0xc0000000}}}};
    cd[0x1f00]=0xc3;cd_reloc=0x30000;image.pe.dirs[5]=(struct pe_directory){0x30000,0};
}
static void cd_relocate(uint32_t rva)            /* one HIGHLOW record, own block */
{
    pe_put32(cd+cd_reloc,rva&~4095u);pe_put32(cd+cd_reloc+4,12);
    pe_put16(cd+cd_reloc+8,(uint16_t)(0x3000u|(rva&4095)));pe_put16(cd+cd_reloc+10,0);
    cd_reloc+=12;image.pe.dirs[5].size+=12;assert(cd_reloc<=0x40000);
}
static void cd_fill(uint32_t first_page,unsigned pages)    /* 1,024 HIGHLOW records per data page */
{
    for(unsigned p=0;p<pages;p++) {
        uint32_t page=first_page+p*4096u;pe_put32(cd+cd_reloc,page);pe_put32(cd+cd_reloc+4,8+2048);
        for(unsigned i=0;i<1024;i++) pe_put16(cd+cd_reloc+8+2*i,(uint16_t)(0x3000u|(i*4)));
        cd_reloc+=8+2048;image.pe.dirs[5].size+=8+2048;assert(cd_reloc<=0x40000);
    }
}
static void cd_pointer(uint32_t at,uint32_t target) { pe_put32(cd+at,0x400000+target);cd_relocate(at); }
static int cd_patch(void) { return ndis_flags_patch(&image.pe,&table,cw,image.hash); }
static int cd_site(uint32_t rva)
{ for(unsigned i=0;i<table.count;i++) if(table.site[i].rva==rva) return 1;return 0; }
static void code_strings_rule(void)
{
    static const char ascii[]="Ollm %s";           /* 4f 6c 6c 6d: DEC EDI, INSB, INSB, INSD as code */
    /* Without a relocation the text is swept as code: its 'l' becomes an INS site (the corruption round 21 fixes). */
    cd_setup();memcpy(cd+0x100,ascii,sizeof(ascii));
    assert(cd_patch() && cd[0x101]==0xcc && !cw->strings);
    /* Referenced: the run, its NUL and the zero padding are data. */
    cd_setup();cd[0]=0x9c;memcpy(cd+0x100,ascii,sizeof(ascii));cd[0x108]=0x6c;cd_pointer(0x2000,0x100);
    static const uint8_t wide[]={'l',0,'m',0,0,0};memcpy(cd+0x200,wide,sizeof(wide));cd[0x206]=0x9c;cd_pointer(0x2004,0x200);
    memcpy(cd+0x300,"ab",3);cd[0x303]=0;cd[0x304]=0x9c;cd_pointer(0x2008,0x300);      /* zero padding to 0x304 */
    memcpy(cd+0x400,"ab",3);cd[0x403]=0x9c;cd_pointer(0x200c,0x400);                  /* code right after the NUL */
    memcpy(cd+0x500,"abcdefgh",9);cd_pointer(0x2010,0x500);cd_relocate(0x502);         /* relocation inside: not a string */
    cd[0x600]=0x55;cd[0x601]=0x8b;cd[0x602]=0xec;cd[0x603]=0x9c;cd[0x604]=0xc3;cd_pointer(0x2014,0x600); /* code target */
    cd[0x700]='x';cd_pointer(0x2018,0x700);                                            /* no NUL: code */
    assert(cd_patch());
    assert(cw->strings==4 && !memcmp(cd+0x100,ascii,sizeof(ascii)) && !memcmp(cd+0x200,wide,sizeof(wide)));
    assert(cd_site(0) && cd_site(0x108) && cd_site(0x206) && cd_site(0x304) && cd_site(0x403) && cd_site(0x603));
    assert(cd[0x108]==0xcc && cd[0x206]==0xcc && cd[0x304]==0xcc && cd[0x403]==0xcc && cd[0x603]==0xcc);
    assert(!memcmp(cd+0x300,"ab",3) && !memcmp(cd+0x400,"ab",3));
    /* Section end: an unterminated run is no string; a run longer than the bound is none either. */
    cd_setup();memset(cd+0x800,'A',NDIS_TEST_STRING_LIMIT+1);cd[0x800+NDIS_TEST_STRING_LIMIT+1]=0;
    cd_pointer(0x2000,0x800);assert(cd_patch() && !cw->strings);
    cd_setup();memset(cd+0x800,'A',NDIS_TEST_STRING_LIMIT);cd[0x800+NDIS_TEST_STRING_LIMIT]=0;
    cd_pointer(0x2000,0x800);assert(cd_patch() && cw->strings==1);
    /* Round 34: a relocated one-character "m" is still an INSD instruction;
     * the following NUL byte starts ADD. No instruction site is hidden. */
    cd_setup();cd[0x100]=0x6d;cd[0x101]=0;cd_pointer(0x2000,0x100);
    assert(cd_patch() && !cw->strings && cd_site(0x100) && cd[0x100]==0xcc);
    /* No memory for the exclusion list: a clean refusal, no byte changed. */
    cd_setup();cd[0]=0x9c;memcpy(cd+0x100,ascii,sizeof(ascii));cd_pointer(0x2000,0x100);
    cd_fill(0x3000,NDIS_RELOC_OPERANDS/1024);cw->allocate=NULL;  /* the initial array full */
    assert(!cd_patch() && cd[0]==0x9c && !table.count);
    cd_setup();cd[0]=0x9c;memcpy(cd+0x100,ascii,sizeof(ascii));cd_pointer(0x2000,0x100);
    cd_fill(0x3000,NDIS_RELOC_OPERANDS/1024);grow_refuse=true;  /* growth refused */
    assert(!cd_patch() && cd[0]==0x9c && !table.count);
    printf("PASS round 21 strings in code: ASCII and UTF-16 runs a relocation targets are data (padding, adjacent code, "
           "relocation inside, code targets, section end, length bound, memory refusal)\n");
}
/* Debug directory at `dir` (one entry) whose record maps [rva,rva+bytes). */
static void cd_debug(uint32_t dir,uint32_t rva,uint32_t bytes)
{
    memset(cd+dir,0,28);pe_put32(cd+dir+12,2);pe_put32(cd+dir+16,bytes);pe_put32(cd+dir+20,rva);
    image.pe.dirs[6]=(struct pe_directory){dir,28};
}
static void code_debug_and_block(void)
{
    /* Debug directory and record inside code are data (exact PE structures). */
    cd_setup();cd_debug(0x100,0x120,0x40);memset(cd+0x120,0xff,0x40);cd[0x160]=0x9c;
    assert(cd_patch() && cw->records==1 && cd[0x160]==0xcc && cd[0x120]==0xff && !cw->block_end);
    cd_setup();cd_debug(0x100,0x120,0x40);image.pe.dirs[6].size=27;
    assert(!cd_patch() && !strcmp(cw->error_reason,"flag-debug-data-invalid"));
    /* (b) with the record: IAT at 0, directory at 0x20, constants (undecodable, a 9c byte among them), record
     * 0x40-0x6c, zero padding to 0x70, code (ar5211.sys: record to 0xcfbe, code at 0xcfc0). */
    for(unsigned c=0;c<5;c++) {
        cd_setup();image.pe.dirs[12]=(struct pe_directory){0,0x20};cd_debug(0x20,0x40,0x2d);
        memset(cd+0x3c,0xff,4);memset(cd+0x40,0xff,0x2d);cd[0x50]=0x9c;memset(cd+0x6d,0,3);cd[0x70]=0x9c;cd[0x71]=0xc3;
        if(c==1) { cd[0x90]=0xe8;pe_put32(cd+0x91,(uint32_t)(0x50-0x95)); }           /* CALL into the block */
        if(c==2) image.pe.entry=0x50;                                                  /* entry inside */
        if(c==3) image.pe.dirs[12]=(struct pe_directory){0x10,0x10};                   /* IAT not at the start */
        if(c==4) { cd[0x90]=0x0f;cd[0x91]=0x84;pe_put32(cd+0x92,(uint32_t)(0x6f-0x96)); } /* Jcc into the padding */
        uint8_t before[0x2000];memcpy(before,cd,sizeof(before));
        int ok=cd_patch();
        if(!c) assert(ok && cw->block_start==0 && cw->block_end==0x70 && cd[0x50]==0x9c && cd[0x70]==0xcc && table.count==1);
        if(c==1 || c==4) assert(!ok && !strcmp(cw->error_reason,"flag-data-block-branch") && cw->error_rva==0x90);
        if(c==2 || c==3) assert(!ok && !strncmp(cw->error_reason,"instruction-",12));
        if(c) assert(!memcmp(before,cd,sizeof(before)) && !table.count && !table.sealed);
    }
    /* (b) without a mapped record: the block ends at the lowest instruction reached from the entry point
     * (0x200) and the code pointers reached code hands on; F at 0x180 is reached only through them. */
    for(unsigned c=0;c<6;c++) {
        cd_setup();image.pe.dirs[12]=(struct pe_directory){0,0x20};cd_debug(0x20,0,0x30);
        memset(cd+0x3c,0xff,0x144);cd[0x180]=0x9c;cd[0x181]=0x9d;cd[0x182]=0xc3;image.pe.entry=0x200;
        uint8_t *e=cd+0x200;
        if(c==0) { e[0]=0x68;cd_pointer(0x201,0x180);e[5]=0xc3; }                      /* PUSH F */
        if(c==1) { e[0]=0xc7;e[1]=0x06;cd_pointer(0x202,0x180);e[6]=0xc3; }             /* MOV [ESI],F */
        if(c==2) { e[0]=0xb8;cd_pointer(0x201,0x180);e[5]=0x89;e[6]=0x06;e[7]=0xc3; }    /* MOV EAX,F; MOV [ESI],EAX */
        if(c==3) { e[0]=0xbe;cd_pointer(0x201,0x100);e[5]=0xc3;cd[0x180]=0xff;cd[0x181]=0xff; } /* MOV ESI,table: data */
        if(c==4) { e[0]=0x68;cd_pointer(0x201,0x100);e[5]=0xc3; }                      /* PUSH table: a smaller block */
        if(c==5) { e[0]=0x68;cd_pointer(0x201,0x180);e[5]=0xc3;cw->allocate=NULL; }    /* no allocator: no block */
        int ok=cd_patch();
        if(c<=2) assert(ok && cw->block_end==0x180 && cd[0x180]==0xcc && cd[0x181]==0xcc && table.count==2);
        if(c==3) assert(ok && cw->block_end==0x200 && !table.count);
        if(c>=4) assert(!ok && !strncmp(cw->error_reason,"instruction-",12) && cd[0x180]!=0xcc);
    }
    free(cd);free(cw);cd=0;cw=0;
    printf("PASS round 21 linker data block: debug directory and record, merged block ended by the record "
           "(branch into it, entry inside, IAT elsewhere refused) or by reachability (PUSH/MOV-store/MOV-then-store roots, "
           "table bases no roots, data roots shrink the block, no allocator no block)\n");
}
/* fx-ndis round 24: a host holding its driver and an export driver
 * (module set): sites, stores and validity follow the image an address is in. */
static uint8_t module_memory[8192];
static struct ndis_flag_table module_table;
static struct ntimage module_image;
static struct ndis_module_set module_set;
static int read_both(void *c,uint32_t at,void *out,uint32_t n)
{
    if(at>=0x200000 && at-0x200000<=sizeof(module_memory) && n<=sizeof(module_memory)-(at-0x200000)) {
        memcpy(out,module_memory+(at-0x200000),n);return 1;
    }
    return read_mem(c,at,out,n);
}
static void module_images(void)
{
    setup();memory[0]=0x9c;patch();
    memset(module_memory,0x90,sizeof(module_memory));memset(&module_table,0,sizeof(module_table));
    module_image=(struct ntimage){.loaded=true,.hash={43},.platform={.user_host=true,.flag_table=&module_table},
        .pe={.image=module_memory,.base=0x200000,.size=sizeof(module_memory),.section_count=2,
        .sections={{.rva=0,.span=128,.flags=0x60000000},{.rva=4096,.span=128,.flags=0xc0000000}}}};
    module_memory[0]=0x9c;module_memory[8]=0x9d;
    assert(ndis_flags_patch(&module_image.pe,&module_table,&workspace,module_image.hash) && module_table.count==2);
    module_set=(struct ndis_module_set){0};assert(ndis_module_add(&module_set,&module_image,"NVNRM.SYS"));
    image.platform.modules=&module_set;
    assert(ndis_host_image_at(&host,0x100010)==&image && ndis_host_image_at(&host,0x200010)==&module_image &&
           !ndis_host_image_at(&host,0x180000) && !ndis_host_image_at(&host,0x202000));
    assert(ndis_host_flags_valid(&host));
    /* The export driver's PUSHFD/POPFD sites, found in its own table. */
    const struct ndis_flag_access both={0,read_both,write_mem,probe_mem,0,0,0,0};
    struct trap_frame tf={.cs=0x1b,.eflags=0x246,.user_esp=0x104000,.vector=3,.eip=0x200001};
    assert(ndis_flags_breakpoint(&host,&tf,&both) && tf.user_esp==0x103ffc && pe_u32(memory+0x3ffc)==0x246);
    tf.vector=3;tf.eip=0x200009;assert(ndis_flags_breakpoint(&host,&tf,&both) && tf.user_esp==0x104000);
    tf.vector=3;tf.eip=0x200011;assert(!ndis_flags_breakpoint(&host,&tf,&both));   /* no site there */
    /* Stores into its writable section; its sites protected; outside every image refused. */
    uint8_t data[4]={1,2,3,4};
    assert(ndis_flags_store(&host,0x201000,data,4) && !memcmp(module_memory+4096,data,4));
    assert(!ndis_flags_store(&host,0x200010,data,1));                              /* read-only code */
    module_image.pe.sections[0].flags|=0x80000000u;
    data[0]=0x9c;assert(!ndis_flags_store(&host,0x200000,data,1) && module_memory[0]==0xcc); /* its own site */
    data[0]=0x90;assert(ndis_flags_store(&host,0x200001,data,1));
    module_image.pe.sections[0].flags&=~0x80000000u;
    assert(!ndis_flags_writable(&host,0x180000,4));
    /* A changed site in either image invalidates the host. */
    module_memory[8]=0x9d;assert(!ndis_host_flags_valid(&host));module_memory[8]=0xcc;assert(ndis_host_flags_valid(&host));
    memory[0]=0x9c;assert(!ndis_host_flags_valid(&host));memory[0]=0xcc;
    image.platform.modules=0;
    puts("PASS round 24 multi-image host: sites, stores and validity by image (driver and export driver flag tables)");
}
#include "src/kernel/ndis/scan.h"
#include "r33g_stores.inc"
#include "r34_x87.inc"
int main(void)
{
    padding_and_rollback();
    module_images();
    relocation_growth();
    code_strings_rule();
    code_debug_and_block();
    switch_tables();
    switch_compiler_forms();
    push_all_stores();
    scalar_stack_stores();enter_stores();enter_native_comparisons();mediated_stores();arithmetic_stores();bit_and_conditional_stores();shift_stores();double_shift_stores();
    system_stores();store_fuzz(); /* fx-ndis round 33 */
    x87_stores();
    setup();memory[0]=0x9c;memory[1]=0xfa;memory[2]=0x9c;memory[3]=0x9d;memory[4]=0x9d;
    memory[16]=0x9c; /* a separately called function saves the current virtual IF */
    memory[32]=0xcf;memory[40]=0x66;memory[41]=0x9c;memory[42]=0x66;memory[43]=0x9d;
    memory[50]=0xb8;memory[51]=0x9c;memory[52]=0x9d;memory[53]=0xcf;memory[54]=0;
    memory[4096]=0x9c;memory[4097]=0x9d;
    patch();assert(table.count==8 && memory[51]==0x9c && memory[52]==0x9d && memory[53]==0xcf && memory[4096]==0x9c);
    struct trap_frame tf={.cs=0x1b,.eflags=0x246,.user_esp=0x104000};
    bp(&tf,0);assert(pe_u32(memory+0x3ffc)==0x246);
    tf.vector=13;tf.eip=0x100001;assert(ndis_host_gp(&host,&tf,0xfa));
    bp(&tf,16);assert(!(pe_u32(memory+0x3ff8)&0x200)); /* callee */
    bp(&tf,3);assert(!host.virtual_if);bp(&tf,4);assert(host.virtual_if && tf.user_esp==0x104000);
    bp(&tf,40+1);assert(tf.user_esp==0x103ffe);bp(&tf,42+1);assert(tf.user_esp==0x104000);
    tf.user_esp-=12;pe_put32(memory+0x3ff4,0x100010);pe_put32(memory+0x3ff8,tf.cs);pe_put32(memory+0x3ffc,0x42);
    bp(&tf,32);assert(tf.eip==0x100010 && !host.virtual_if && tf.user_esp==0x104000);
    tf.vector=3;tf.eip=0x100061;assert(!ndis_flags_breakpoint(&host,&tf,&access)); /* unrecorded INT3 */
    memory[16]=0x9c;tf.eip=0x100011;assert(!ndis_flags_breakpoint(&host,&tf,&access));memory[16]=0xcc;
    table.image_hash[0]++;assert(!ndis_flags_breakpoint(&host,&tf,&access));table.image_hash[0]--;
    tf.user_esp=0x100004;assert(!ndis_flags_breakpoint(&host,&tf,&access));
    tf.user_esp=0x103ff4;pe_put32(memory+0x3ff8,8);tf.eip=0x100021;
    assert(!ndis_flags_breakpoint(&host,&tf,&access)); /* privilege-changing IRET */
    setup();image.pe.dirs[5]=(struct pe_directory){8192,12};pe_put32(memory+8192,0);pe_put32(memory+8196,12);
    pe_put16(memory+8200,0x3020);pe_put16(memory+8202,0);memory[32]=0x9c;memory[33]=0x9d;memory[34]=0xcf;memory[35]=0;
    memory[36]=0x9c;patch();assert(table.count==1 && memory[32]==0x9c && memory[36]==0xcc);
    setup();memory[0]=0xf3;memory[1]=0x9c;assert(!ndis_flags_patch(&image.pe,&table,&workspace,image.hash));
    setup();memory[0]=0x9c;image.pe.sections[0].flags|=0x80000000;
    patch();assert(memory[0]==0xcc);
    /* A pending ISR cannot pass STI until exactly one following instruction
     * retires, including a trapped HLT and an INT3-patched PUSHFD. */
    setup();host.dirql=5;memory[2]=0x9c;patch();
    tf=(struct trap_frame){.cs=0x1b,.vector=13,.eflags=0x202,.eip=0x100000,.user_esp=0x104000};
    host.virtual_if=false;
    assert(ndis_host_gp(&host,&tf,0xfb) && host.sti_shadow && (tf.eflags&0x100));
    uint32_t token;struct ndis_host_event event;
    assert(ndis_host_enqueue(&host,NDIS_HOST_ISR,0x100010,0,0,&token));
    assert(!ndis_host_take(&host,0,&event));
    assert(ndis_host_gp(&host,&tf,0xf4)==2 && !host.sti_shadow && !(tf.eflags&0x100));
    assert(ndis_host_take(&host,0,&event) && ndis_host_complete(&host,7,token,0));
    host.virtual_if=false;tf.vector=13;assert(ndis_host_gp(&host,&tf,0xfb));
    bp(&tf,2);assert(!host.sti_shadow && !(pe_u32(memory+0x3ffc)&0x100));
    host.virtual_if=false;tf.vector=13;assert(ndis_host_gp(&host,&tf,0xfb));
    /* Native RET retires on #DB at its target. */
    tf.eip=0x100040;tf.vector=1;assert(ndis_host_debug(&host,&tf) && !host.sti_shadow && !(tf.eflags&0x100));
    tf.vector=13;assert(ndis_host_gp(&host,&tf,0xfb) && !host.sti_shadow); /* already IF=1 */
    puts("PASS binary flag sites, zero padding, atomic refusal/RVA, nesting, callee, operand16, IRET, operands and tamper");fflush(stdout);return 0;
}
