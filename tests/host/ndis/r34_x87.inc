/* Host-CPU checks of the mediated x87 store, including refused-write
 * atomicity. The native ELF64 assembly uses the same opcodes as ELF32. */
#include "src/kernel/ndis/x87.h"
static uint8_t x87_state[108];
static unsigned x87_commits;
static int x87_prepare(void *ctx,unsigned op,unsigned modrm,bool small,const struct trap_frame *tf,
                        uint32_t address,uint8_t state[108],uint8_t data[108])
{
    (void)ctx;memcpy(state,x87_state,108);
    return ndis_x87_store(op,modrm,small,true,tf->eip,(uint16_t)tf->cs,address,(uint16_t)tf->ds,state,data);
}
static void x87_commit(void *ctx,const uint8_t state[108]) { (void)ctx;memcpy(x87_state,state,108);x87_commits++; }
static void x87_value(unsigned rc,bool negative)
{
    memset(x87_state,0,108);pe_put16(x87_state,(uint16_t)(0x37f|(rc<<10)));pe_put16(x87_state+8,0xfffc);
    pe_put32(x87_state+12,0x12345678);pe_put16(x87_state+16,0x1b);pe_put16(x87_state+18,0x623);
    pe_put32(x87_state+20,0x87654321);pe_put16(x87_state+24,0x23);
    x87_state[35]=0xc0;pe_put16(x87_state+36,(uint16_t)(negative?0xbfff:0x3fff)); /* +/-1.5 */
}
static void x87_stores(void)
{
    const struct ndis_flag_access a={0,read_mem,write_mem,probe_mem,0,0,x87_prepare,x87_commit};
    for(unsigned rc=0;rc<4;rc++) for(unsigned neg=0;neg<2;neg++) {
        uint8_t code[]={0xdf,0x1d,0,1,0x10,0};store_setup(code,sizeof(code));x87_value(rc,neg!=0);
        struct trap_frame tf=store_frame();uint32_t flags=tf.eflags;x87_commits=0;
        assert(ndis_flags_page_fault(&host,&tf,0x100100,&a)==1 && x87_commits==1 && tf.eip==0x100026 && tf.eflags==flags);
        static const int16_t positive[]={2,1,2,1},negative[]={-2,-2,-1,-1};
        assert((int16_t)pe_u16(memory+256)==(neg?negative[rc]:positive[rc]));
        assert((pe_u16(x87_state+4)&0x3800)==0x800 && (pe_u16(x87_state+8)&3)==3);
        assert(pe_u32(x87_state+12)==0x100020 && pe_u16(x87_state+16)==tf.cs && pe_u16(x87_state+18)==0x71d &&
               pe_u32(x87_state+20)==0x100100 && pe_u16(x87_state+24)==tf.ds);
    }
    static const uint8_t forms[][2]={{0xd9,0x15},{0xd9,0x1d},{0xdd,0x15},{0xdd,0x1d},{0xdb,0x3d},
        {0xdf,0x15},{0xdf,0x1d},{0xdb,0x15},{0xdb,0x1d},{0xdf,0x3d},{0xdf,0x35},
        {0xd9,0x3d},{0xdd,0x3d},{0xd9,0x35},{0xdd,0x35}};
    for(unsigned i=0;i<sizeof(forms)/sizeof(forms[0]);i++) for(unsigned small=0;small<2;small++) {
        uint8_t code[7];unsigned n=0;if(small) code[n++]=0x66;
        code[n++]=forms[i][0];code[n++]=forms[i][1];pe_put32(code+n,0x100100);n+=4;
        store_setup(code,n);x87_value(0,false);uint8_t before[108];memcpy(before,x87_state,108);
        struct trap_frame tf=store_frame();x87_commits=0;
        assert(ndis_flags_page_fault(&host,&tf,0x100100,&a)==1 && x87_commits==1 && tf.eip==0x100020+n);
        if(i==11) assert(pe_u16(memory+256)==0x37f && !memcmp(before,x87_state,108));
        if(i==12) assert(!pe_u16(memory+256) && !memcmp(before,x87_state,108));
        if(i==13 || i==14) {
            if(!small) {
                for(unsigned k=0;k<3;k++) assert(pe_u16(memory+256+k*4)==pe_u16(before+k*4));
                assert(!memcmp(memory+268,before+12,14));
                if(i==14) assert(!memcmp(memory+284,before+28,80));
            }
            else for(unsigned k=0;k<7;k++) assert(pe_u16(memory+256+k*2)==pe_u16(before+k*4));
            if(i==13) assert((pe_u16(x87_state)&0x3f)==0x3f);
            else assert(pe_u16(x87_state)==0x37f && !pe_u16(x87_state+4) && pe_u16(x87_state+8)==0xffff);
        }
    }
    /* A prior pending exception raises #MF before a waiting numeric store.
     * FNSTCW is nonwaiting and must still work with that same pending state. */
    uint8_t code[]={0xd9,0x1d,0,1,0x10,0};store_setup(code,sizeof(code));x87_value(0,false);
    pe_put16(x87_state,(uint16_t)(pe_u16(x87_state)&~1));pe_put16(x87_state+4,0x8081);
    uint8_t before[108],target[108];memcpy(before,x87_state,108);memcpy(target,memory+256,108);
    struct trap_frame tf=store_frame(),saved=tf;x87_commits=0;
    assert(ndis_flags_page_fault(&host,&tf,0x100100,&a)==3 && !x87_commits && !memcmp(&tf,&saved,sizeof(tf)) &&
           !memcmp(before,x87_state,108) && !memcmp(target,memory+256,108));
    memory[33]=0x3d;assert(ndis_flags_page_fault(&host,&tf,0x100100,&a)==1 && x87_commits==1);
    /* Empty ST0 and unmasked invalid operation: no destination write or
     * pop; exception status and the foreign FIP/FDP are retained. */
    store_setup(code,sizeof(code));x87_value(0,false);pe_put16(x87_state,0x37e);pe_put16(x87_state+8,0xffff);
    memcpy(target,memory+256,108);tf=store_frame();assert(ndis_flags_page_fault(&host,&tf,0x100100,&a)==1);
    assert(!memcmp(target,memory+256,4) && (pe_u16(x87_state+4)&0x8081)==0x8081 && !(pe_u16(x87_state+4)&0x3800));
    /* A write that would change a patched flag is refused atomically,
     * including the FPU pop and status. */
    store_setup(code,sizeof(code));x87_value(0,false);image.pe.sections[0].flags|=0x80000000;
    memory[256]=0xcc;table.count=1;table.site[0]=(struct ndis_flag_site){.rva=256,.opcode=0x9c,.width=4};
    memcpy(before,x87_state,108);memcpy(target,memory+256,108);tf=store_frame();saved=tf;x87_commits=0;
    assert(!ndis_flags_page_fault(&host,&tf,0x100100,&a) && !x87_commits && !memcmp(before,x87_state,108) &&
           !memcmp(target,memory+256,108) && !memcmp(&saved,&tf,sizeof(tf)));
    puts("PASS round 34 x87 stores: rounding, pop, pointers, control/environment, exceptions and refused-write atomicity");
}
