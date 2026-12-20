/* fx-ndis round 33 (agent G): mediated SLDT/STR/SGDT/SIDT/SMSW stores (the
 * forms the store census found refused, tests/host/ndis/store_census_test.c)
 * and a bounded decoder fuzz. Included by flags_test.c; uses its synthetic
 * host (store_setup/store_frame/store). SPDX-License-Identifier: GPL-2.0-only */
static unsigned system_calls;
static bool system_fails;
/* Intel SDM Vol. 2B: SGDT/SIDT store the 16-bit limit then the 32-bit base;
 * SLDT/STR store the selector, SMSW CR0[15:0]. Distinct test values. */
static int system_values(void *c,unsigned which,bool operand16,uint8_t out[6])
{
    (void)c;system_calls++;
    static const uint8_t v[5][6]={{0x28,0x00},{0x30,0x00},{0xff,0x07,0x00,0x10,0x34,0xc0},
                                  {0xff,0x07,0x00,0x20,0x56,0xc0},{0x3b,0x80}};
    if(system_fails || which>4) return 0;
    memcpy(out,v[which],6);
    /* A processor storing a 24-bit base and a zero byte for a 16-bit
     * operand size (pre-current SDM editions): the emulator passes the
     * operand size through and stores what the service returned. */
    if(operand16 && (which==2 || which==3)) out[5]=0;
    return 1;
}
static const struct ndis_flag_access system_access={0,read_mem,write_mem,probe_mem,0,system_values,0,0};
static int system_store(struct trap_frame *tf,uint32_t at) { return ndis_flags_page_fault(&host,tf,at,&system_access); }
static void system_refused(const uint8_t *code,unsigned bytes,const struct ndis_flag_access *a,uint32_t fault,const char *what)
{
    store_setup(code,bytes);struct trap_frame tf=store_frame();tf.ebx=0x100100;
    struct trap_frame before=tf;static uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
    host.virtual_if=false;host.sti_shadow=true;
    if(ndis_flags_page_fault(&host,&tf,fault,a)) { fprintf(stderr,"system store accepted: %s\n",what);assert(0); }
    assert(!memcmp(&before,&tf,sizeof(tf)) && !memcmp(snapshot,memory,sizeof(memory)));
    assert(!host.virtual_if && host.sti_shadow);
    host.virtual_if=true;host.sti_shadow=false;
}
static void system_stores(void)
{
    unsigned checks=0;
    static const uint8_t expect[5][6]={{0x28,0x00},{0x30,0x00},{0xff,0x07,0x00,0x10,0x34,0xc0},
                                       {0xff,0x07,0x00,0x20,0x56,0xc0},{0x3b,0x80}};
    const uint8_t second[5]={0x00,0x00,0x01,0x01,0x01},ext[5]={0,1,0,1,4};
    for(unsigned which=0;which<5;which++) for(unsigned o16=0;o16<2;o16++) for(unsigned form=0;form<3;form++) {
        unsigned width=which==2 || which==3?6:2;
        /* [disp32], [EBX+disp8], [ESP] (SIB) */
        uint8_t code[12];unsigned n=0;
        if(o16) code[n++]=0x66;
        code[n++]=0x0f;code[n++]=second[which];
        uint32_t target=form==2?0x100ffc:0x100100+which*16; /* the [ESP] case crosses into page 1 */
        if(form==0) { code[n++]=(uint8_t)(0x05|(ext[which]<<3));pe_put32(code+n,target);n+=4; }
        else if(form==1) { code[n++]=(uint8_t)(0x43|(ext[which]<<3));code[n++]=0x08; }
        else { code[n++]=(uint8_t)(0x04|(ext[which]<<3));code[n++]=0x24; }
        for(unsigned byte=0;byte<width;byte++) {
            store_setup(code,n);struct trap_frame tf=store_frame();
            tf.ebx=target-8;if(form==2) tf.user_esp=target;
            memset(memory+(target-0x100000)-4,0xee,width+8);
            static uint8_t snapshot[sizeof(memory)];memcpy(snapshot,memory,sizeof(memory));
            struct trap_frame before=tf;host.sti_shadow=true;tf.eflags|=0x100;
            assert(system_store(&tf,target+byte));
            uint8_t want[6];memcpy(want,expect[which],6);
            if(o16 && width==6) want[5]=0;
            assert(!memcmp(memory+(target-0x100000),want,width));
            memcpy(snapshot+(target-0x100000),want,width);
            assert(!memcmp(snapshot,memory,sizeof(memory)));       /* nothing else written */
            assert(tf.eip==before.eip+n && tf.user_esp==before.user_esp && tf.ebx==before.ebx);
            assert((tf.eflags&0x200) && host.virtual_if && !host.sti_shadow); /* retired once */
            checks++;
        }
        /* A fault outside the destination is not this store's. */
        store_setup(code,n);struct trap_frame tf=store_frame();tf.ebx=target-8;if(form==2) tf.user_esp=target;
        struct trap_frame before=tf;
        assert(!system_store(&tf,target+width) && !memcmp(&before,&tf,sizeof(tf)));
        assert(!system_store(&tf,target-1) && !memcmp(&before,&tf,sizeof(tf)));
        checks+=2;
    }
    /* Refusals leave memory, registers, virtual IF and the STI shadow as they were. */
    const struct ndis_flag_access none=access;
    const uint8_t sgdt[]={0x0f,0x01,0x05,0,1,0x10,0};
    system_refused(sgdt,sizeof(sgdt),&none,0x100100,"no system service");
    system_fails=true;system_refused(sgdt,sizeof(sgdt),&system_access,0x100100,"service refuses (CR4.UMIP)");system_fails=false;
    const uint8_t lock[]={0xf0,0x0f,0x01,0x05,0,1,0x10,0},rep[]={0xf3,0x0f,0x00,0x05,0,1,0x10,0},
                  fs[]={0x64,0x0f,0x01,0x05,0,1,0x10,0},site[]={0x0f,0x01,0x05,0,0,0x10,0},
                  reg[]={0x0f,0x00,0xc0},lldt[]={0x0f,0x00,0x15,0,1,0x10,0},ltr[]={0x0f,0x00,0x1d,0,1,0x10,0},
                  verr[]={0x0f,0x00,0x25,0,1,0x10,0},lgdt[]={0x0f,0x01,0x15,0,1,0x10,0},lidt[]={0x0f,0x01,0x1d,0,1,0x10,0},
                  lmsw[]={0x0f,0x01,0x35,0,1,0x10,0},invlpg[]={0x0f,0x01,0x3d,0,1,0x10,0};
    system_refused(lock,sizeof(lock),&system_access,0x100100,"LOCK (#UD)");
    system_refused(rep,sizeof(rep),&system_access,0x100100,"REP (reserved)");
    system_refused(fs,sizeof(fs),&system_access,0x100100,"FS segment");
    system_refused(site,sizeof(site),&system_access,0x100000,"immutable flag site / read-only code");
    system_refused(reg,sizeof(reg),&system_access,0x100100,"register destination");
    system_refused(lldt,sizeof(lldt),&system_access,0x100100,"LLDT");
    system_refused(ltr,sizeof(ltr),&system_access,0x100100,"LTR");
    system_refused(verr,sizeof(verr),&system_access,0x100100,"VERR");
    system_refused(lgdt,sizeof(lgdt),&system_access,0x100100,"LGDT");
    system_refused(lidt,sizeof(lidt),&system_access,0x100100,"LIDT");
    system_refused(lmsw,sizeof(lmsw),&system_access,0x100100,"LMSW");
    system_refused(invlpg,sizeof(invlpg),&system_access,0x100100,"INVLPG");
    checks+=14;
    printf("PASS round 33 mediated SLDT/STR/SGDT/SIDT/SMSW stores: %u cases (layouts, every destination byte, page crossing, retirement, %u service calls) and atomic refusals\n",
           checks,system_calls);
}
/* Bounded fuzz of the store decoder: instructions built from the store
 * opcodes and random prefixes/ModR/M/SIB/displacements, random registers
 * aimed at the mediated bytes and a random fault address. Every refusal
 * leaves memory, registers, virtual IF and the STI shadow unchanged; every
 * acceptance keeps the flag sites intact, writes only writable section
 * bytes (at most 128, ENTER's largest frame), and retires the instruction
 * once (or keeps EIP for a remaining REP element). A fixed seed and a fixed
 * iteration count bound it; only counts are printed. */
static uint32_t fuzz_state=0x9e3779b9u;
static uint32_t fuzz_next(void) { fuzz_state^=fuzz_state<<13;fuzz_state^=fuzz_state>>17;fuzz_state^=fuzz_state<<5;return fuzz_state; }
/* A 32-bit ModR/M destination with these registers (SDM Vol. 2A 2.1.5),
 * independent of flags.c: a candidate fault address for the fuzz. */
static uint32_t fuzz_destination(const uint8_t *c,unsigned n,const struct trap_frame *t)
{
    const uint32_t r[8]={t->eax,t->ecx,t->edx,t->ebx,t->user_esp,t->ebp,t->esi,t->edi};
    unsigned m=c[n++],mod=m>>6,rm=m&7;uint32_t a=0;
    if(rm==4) {
        unsigned sib=c[n++],index=(sib>>3)&7,base=sib&7;
        if(index!=4) a+=r[index]<<(sib>>6);
        if(mod==0 && base==5) { a+=pe_u32(c+n);return a; }
        a+=r[base];
    } else if(mod==0 && rm==5) return pe_u32(c+n);
    else a+=r[rm];
    if(mod==1) a+=(uint32_t)(int32_t)(int8_t)c[n];
    if(mod==2) a+=pe_u32(c+n);
    return a;
}
static void store_fuzz(void)
{
    static const uint16_t ops[]={0x00,0x01,0x08,0x09,0x10,0x11,0x18,0x19,0x20,0x21,0x28,0x29,0x30,0x31,0x38,0x39,
        0x80,0x81,0x83,0x86,0x87,0x88,0x89,0x8c,0x8f,0xa2,0xa3,0xa4,0xa5,0xaa,0xab,0xc0,0xc1,0xc6,0xc7,
        0xd0,0xd1,0xd2,0xd3,0xd8,0xd9,0xdb,0xdd,0xdf,0xf6,0xf7,0xfe,0xff,0x50,0x60,0x68,0x6a,0xc8,0xe8,0x06,0x9c,
        0x100,0x101,0x190,0x195,0x19f,0x1a4,0x1a5,0x1ab,0x1ac,0x1ad,0x1b0,0x1b1,0x1b3,0x1ba,0x1bb,0x1c0,0x1c1,0x1c7,
        0x111,0x129,0x17e,0x17f,0x1e7,0x1ae};
    static const uint8_t prefixes[]={0x66,0x67,0xf0,0xf2,0xf3,0x26,0x2e,0x36,0x3e,0x64,0x65};
    static uint8_t snapshot[sizeof(memory)];
    unsigned long runs=0,accepted=0,refused=0,undecodable=0,tries=0;
    for(unsigned i=0;i<100000;i++) {
        uint8_t code[15];unsigned n=0;
        for(unsigned k=0;k<15;k++) code[k]=(uint8_t)fuzz_next();
        unsigned np=fuzz_next()%4;
        for(unsigned k=0;k<np && k<3;k++) code[n++]=prefixes[fuzz_next()%sizeof(prefixes)];
        uint16_t op=ops[fuzz_next()%(sizeof(ops)/sizeof(ops[0]))];
        if(op>0xff) code[n++]=0x0f;
        code[n++]=(uint8_t)op;
        /* Bias ModR/M toward memory forms; small 8-bit displacements. */
        uint8_t modrm=(uint8_t)fuzz_next();if((modrm>>6)==3 && (fuzz_next()&3)) modrm&=0x3f;
        code[n]=modrm;
        if((modrm&7)==4) code[n+1]=(uint8_t)(code[n+1]&0x3f);   /* scale 1 keeps the sums near the data */
        if((modrm&0xc7)==0x05 || ((modrm&7)==4 && !(modrm>>6) && (code[n+1]&7)==5))
            pe_put32(code+n+((modrm&7)==4?2:1),0x100100u+(fuzz_next()%64)*4);
        uint32_t length=0;const char *why;
        if(!ndis_instruction_length(code,15,&length,&why)) { undecodable++;continue; }
        store_setup(code,length);
        struct trap_frame tf=store_frame();
        const uint32_t near_data=0x100100u+(fuzz_next()%32)*4;
        tf.eax=tf.edx=tf.ebx=tf.ebp=tf.esi=tf.edi=near_data;
        if(fuzz_next()&1) tf.esi=0x103000;
        if(fuzz_next()&1) tf.eax=fuzz_next();
        tf.ecx=fuzz_next()%4;
        tf.user_esp=0x102000u+(fuzz_next()%64)*4;tf.eflags|=fuzz_next()&0xcd5u;
        uint32_t candidates[12];unsigned count=0;
        unsigned at=0;while(at<length && (code[at]==0x66 || code[at]==0x67 || code[at]==0xf0 || code[at]==0xf2 || code[at]==0xf3 ||
                                          code[at]==0x26 || code[at]==0x2e || code[at]==0x36 || code[at]==0x3e ||
                                          code[at]==0x64 || code[at]==0x65)) at++;
        at+=code[at]==0x0f?2:1;
        if(at<length) { uint32_t d=fuzz_destination(code,at,&tf);candidates[count++]=d;candidates[count++]=d+1;candidates[count++]=d+5; }
        candidates[count++]=tf.edi;candidates[count++]=tf.user_esp-1;candidates[count++]=tf.user_esp-4;
        candidates[count++]=tf.user_esp-32;candidates[count++]=0x100000u+fuzz_next()%0x4000u;
        memcpy(snapshot,memory,sizeof(memory));
        struct trap_frame before=tf;bool vif=fuzz_next()&1;host.virtual_if=vif;host.sti_shadow=false;
        const struct ndis_flag_access *a=(fuzz_next()&1)?&system_access:&access;
        int ok=0;
        for(unsigned k=0;k<count && !ok;k++) {
            tries++;ok=ndis_flags_page_fault(&host,&tf,candidates[k],a);
            if(!ok) assert(!memcmp(&before,&tf,sizeof(tf)) && host.virtual_if==vif && !host.sti_shadow);
        }
        runs++;
        if(!ok) {
            refused++;
            assert(!memcmp(snapshot,memory,sizeof(memory)));
            continue;
        }
        accepted++;
        assert(ndis_flags_valid(&image));
        unsigned changed=0;
        for(uint32_t y=0;y<sizeof(memory);y++) if(memory[y]!=snapshot[y]) {
            changed++;
            assert(y>=image.pe.sections[1].rva); /* only the writable section's bytes */
        }
        assert(changed<=128);
        assert(tf.eip==before.eip+length || tf.eip==before.eip || op==0xe8 || op==0xff);
        assert(host.virtual_if==vif && (tf.eflags&0x200));
    }
    printf("PASS round 33 bounded store fuzz: %lu instructions, %lu fault reports (%lu mediated, %lu refused at every fault without a state change), %lu undecodable skipped\n",
           runs,tries,accepted,refused,undecodable);
}
