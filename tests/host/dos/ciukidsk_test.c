/* fx-gap61 DOS-9: the assembled CIUKIDSK.SYS block device driver executed by
 * libx86emu as the FreeDOS kernel calls it (strategy, then interrupt, with
 * the hdr/device.h request layout), over an emulated BIOS with EDD packet
 * reads/writes on two fixed disks. The header and runs follow
 * src/kernel/vm/dosvm_saves.c exactly. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <x86emu.h>

#define MEMORY (0x100000u+0x10000u)
#define DISK_SECTORS 40000u
#define HEADER 8u
#define VSTART 63u
#define VTOTAL 2400u
#define FILE_SECTORS (HEADER+VSTART+VTOTAL)
#define RUNS 40u
#define DRIVER_SEG 0x2000u
#define REQUEST 0x7000u
#define COMMAND 0x8000u
static uint8_t memory[MEMORY];
static uint8_t *disks[2];
static unsigned fail_next, edd_calls, resets;
static uint32_t run_lba[RUNS], run_count[RUNS];

static unsigned memio(x86emu_t *e,u32 at,u32 *value,unsigned type)
{
    (void)e; unsigned size=(type&255)==X86EMU_MEMIO_16 ? 2 : (type&255)==X86EMU_MEMIO_32 ? 4 : 1;
    unsigned kind=type&~255u;
    assert(kind!=X86EMU_MEMIO_I && kind!=X86EMU_MEMIO_O);
    assert(at<MEMORY && size<=MEMORY-at);
    if (kind==X86EMU_MEMIO_W) memcpy(memory+at,value,size); else { *value=0; memcpy(value,memory+at,size); }
    return 0;
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0]|p[1]<<8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p)|(uint32_t)rd16(p+2)<<16; }
static void wr16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void wr32(uint8_t *p,uint32_t v) { wr16(p,(uint16_t)v); wr16(p+2,(uint16_t)(v>>16)); }
static int interrupt(x86emu_t *e,u8 vector,unsigned type)
{
    (void)type;
    if (vector==0xff) { x86emu_stop(e); return 1; }
    assert(vector==0x13);
    unsigned ah=e->x86.R_AH, dl=e->x86.R_DL;
    e->x86.R_EFLG|=1u;
    if (dl<0x80 || dl>0x81) { e->x86.R_AH=1; return 1; }
    uint8_t *disk=disks[dl-0x80];
    if (ah==0x41) {
        assert(e->x86.R_BX==0x55aa);
        e->x86.R_BX=0xaa55; e->x86.R_AH=0x30; e->x86.R_CX=1; e->x86.R_EFLG&=~1u; return 1;
    }
    if (ah==0) { resets++; e->x86.R_AH=0; e->x86.R_EFLG&=~1u; return 1; }
    if (ah==0x42 || ah==0x43) {
        uint8_t *dap=memory+e->x86.R_DS_BASE+e->x86.R_SI;
        assert(dap[0]==16 && !dap[1]);
        unsigned count=rd16(dap+2), off=rd16(dap+4), seg=rd16(dap+6);
        uint32_t lba=rd32(dap+8); assert(!rd32(dap+12));
        assert(count && count<=127);
        assert(off<16 || seg==DRIVER_SEG);  /* data transfers are normalized */
        edd_calls++;
        if (fail_next) { fail_next--; wr16(dap+2,0); e->x86.R_AH=0x20; return 1; }
        assert(lba+count<=DISK_SECTORS);
        uint32_t at=seg*16u+off; assert(at+count*512u<=MEMORY);
        if (ah==0x42) memcpy(memory+at,disk+(size_t)lba*512,count*512u);
        else memcpy(disk+(size_t)lba*512,memory+at,count*512u);
        e->x86.R_AH=0; e->x86.R_EFLG&=~1u; return 1;
    }
    e->x86.R_AH=1; return 1;
}
/* A far call into the driver segment that returns to INT 0FFh. */
static void call_driver(uint16_t entry)
{
    x86emu_t *e=x86emu_new(X86EMU_PERM_RWX,0); assert(e);
    for (unsigned i=0;i<6;i++) { e->x86.seg[i].sel=0; e->x86.seg[i].base=0; e->x86.seg[i].limit=0xffff; e->x86.seg[i].acc=i==R_CS_INDEX ? 0x9b : 0x93; }
    e->x86.seg[R_CS_INDEX].sel=DRIVER_SEG; e->x86.seg[R_CS_INDEX].base=DRIVER_SEG*16u;
    e->x86.seg[R_ES_INDEX].sel=REQUEST>>4; e->x86.seg[R_ES_INDEX].base=REQUEST;
    e->x86.seg[R_SS_INDEX].sel=0x9000; e->x86.seg[R_SS_INDEX].base=0x90000;
    e->x86.R_EBX=0; e->x86.R_SP=0xfff0-4; e->x86.R_EIP=entry; e->x86.R_EFLG=0x202; e->max_instr=5000000;
    memory[0x600]=0xcd; memory[0x601]=0xff;
    wr16(memory+0x90000+0xfff0-4,0x600); wr16(memory+0x90000+0xfff0-2,0);   /* far return to 0000:0600 */
    x86emu_set_memio_handler(e,memio); x86emu_set_intr_handler(e,interrupt);
    x86emu_run(e,X86EMU_RUN_MAX_INSTR);
    assert(e->x86.R_CS==0 && e->x86.R_IP==0x602);   /* returned (INT 0FFh executed) */
    assert(e->x86.R_SP==0xfff0);                     /* balanced stack */
    x86emu_done(e);
}
static uint8_t *driver;
static void request(uint8_t command,unsigned length)
{
    memset(memory+REQUEST,0,32); memory[REQUEST]=(uint8_t)length; memory[REQUEST+2]=command;
}
static void execute(void)
{
    call_driver(rd16(driver+6));    /* strategy */
    call_driver(rd16(driver+8));    /* interrupt */
}
static uint8_t image_byte(uint32_t file_sector,unsigned i) { return (uint8_t)(file_sector*7u+i*13u+1u); }
static uint32_t physical(uint32_t file_sector)
{
    for (unsigned r=0;r<RUNS;r++) { if (file_sector<run_count[r]) return run_lba[r]+file_sector; file_sector-=run_count[r]; }
    assert(0); return 0;
}
static void build_disk(const uint8_t nonce[8])
{
    memset(disks[1],0,(size_t)DISK_SECTORS*512);
    memset(disks[0],0xee,(size_t)DISK_SECTORS*512);   /* a decoy fixed disk */
    for (unsigned r=0;r<RUNS;r++) { run_lba[r]=1000u+r*700u; run_count[r]=r+1<RUNS ? 51u : FILE_SECTORS-51u*(RUNS-1u); }
    for (uint32_t s=HEADER;s<FILE_SECTORS;s++) for (unsigned i=0;i<512;i++) disks[1][(size_t)physical(s)*512+i]=image_byte(s,i);
    uint8_t boot[512]; memset(boot,0,sizeof(boot));
    wr16(boot+11,512); boot[13]=4; wr16(boot+14,1); boot[16]=2; wr16(boot+17,512); wr16(boot+19,VTOTAL);
    boot[21]=0xf8; wr16(boot+22,8); wr16(boot+24,63); wr16(boot+26,16); wr32(boot+28,VSTART); boot[510]=0x55; boot[511]=0xaa;
    memcpy(disks[1]+(size_t)physical(HEADER+VSTART)*512,boot,512);
    uint8_t h[HEADER*512]; memset(h,0,sizeof(h));
    memcpy(h,"CDOSDRV1",8); memcpy(h+8,nonce,8);
    wr32(h+16,HEADER); wr32(h+20,VSTART+VTOTAL); wr32(h+24,VSTART); wr32(h+28,VTOTAL); wr32(h+32,RUNS); wr32(h+36,0);
    for (unsigned r=0;r<RUNS;r++) {
        uint8_t *slot=r<32 ? h+128+r*12 : h+512*(1+(r-32)/42)+((r-32)%42)*12;
        wr32(slot,run_lba[r]); wr32(slot+4,0); wr32(slot+8,run_count[r]);
    }
    uint32_t sum=0; for (unsigned i=0;i<sizeof(h);i+=4) if (i!=112) sum+=rd32(h+i);
    wr32(h+112,sum);
    for (unsigned s=0;s<HEADER;s++) memcpy(disks[1]+(size_t)physical(s)*512,h+s*512,512);
}
static void load_driver(const uint8_t *bytes,size_t n) { memset(memory,0,sizeof(memory)); memcpy(memory+DRIVER_SEG*16u,bytes,n); driver=memory+DRIVER_SEG*16u; }
static int init(const char *line,uint8_t first_unit)
{
    strcpy((char *)memory+COMMAND,line);
    request(0,23); memory[REQUEST+22]=first_unit;
    wr16(memory+REQUEST+18,0); wr16(memory+REQUEST+20,COMMAND>>4);   /* r_bpbptr = command line */
    wr16(memory+REQUEST+14,0); wr16(memory+REQUEST+16,0xa000);       /* r_endaddr: top of memory */
    execute();
    assert(rd16(memory+REQUEST+3)==0x0100);
    assert(rd16(memory+REQUEST+16)==DRIVER_SEG);
    return memory[REQUEST+13];
}
static uint16_t rw(uint8_t command,uint32_t start,unsigned count,uint16_t seg,uint16_t off,int huge)
{
    request(command,30); memory[REQUEST+13]=0xf8;
    wr16(memory+REQUEST+14,off); wr16(memory+REQUEST+16,seg); wr16(memory+REQUEST+18,(uint16_t)count);
    if (huge) { wr16(memory+REQUEST+20,0xffff); wr32(memory+REQUEST+26,start); } else wr16(memory+REQUEST+20,(uint16_t)start);
    execute();
    return rd16(memory+REQUEST+3);
}
int main(int argc,char **argv)
{
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb"); assert(f);
    static uint8_t bytes[65536]; size_t n=fread(bytes,1,sizeof(bytes),f); assert(n>0 && n<sizeof(bytes) && !ferror(f)); fclose(f);
    disks[0]=malloc((size_t)DISK_SECTORS*512); disks[1]=malloc((size_t)DISK_SECTORS*512); assert(disks[0] && disks[1]);
    static const uint8_t nonce[8]={0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77};
    build_disk(nonce);
    load_driver(bytes,n);
    assert(!memcmp(driver+11,"CIUKDSK",7) && rd16(driver+4)==0x0002 && driver[18]==0xff);
    /* INIT: the header is found on the second disk by LBA and nonce. */
    assert(init("C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E8 0011223344556677 \r\n",3)==1);
    uint16_t end=rd16(memory+REQUEST+14);
    uint16_t runs_offset=(uint16_t)(end-RUNS*8u);
    assert(rd32(driver+runs_offset)==run_lba[0] && rd32(driver+runs_offset+4)==run_count[0]);
    assert(rd32(driver+runs_offset+39*8)==run_lba[39] && rd32(driver+runs_offset+39*8+4)==run_count[39]);
    assert(driver[18]==3);                                   /* drive D: for REALDOS.COM */
    uint16_t array=rd16(memory+REQUEST+18); assert(rd16(memory+REQUEST+20)==DRIVER_SEG);
    uint16_t bpb=rd16(driver+array);
    uint8_t boot[512]; memcpy(boot,disks[1]+(size_t)physical(HEADER+VSTART)*512,512);
    assert(!memcmp(driver+bpb,boot+11,25));
    /* MEDIA CHECK: fixed. BUILD BPB: the same BPB. */
    request(1,15); execute(); assert(rd16(memory+REQUEST+3)==0x0100 && memory[REQUEST+14]==1);
    request(2,22); execute(); assert(rd16(memory+REQUEST+3)==0x0100 && rd16(memory+REQUEST+18)==bpb && rd16(memory+REQUEST+20)==DRIVER_SEG);
    /* INPUT across seven runs, to an unnormalized
     * address, 32-bit start (DOS 4) and 16-bit start. */
    unsigned calls;
    for (int huge=0;huge<2;huge++) {
        memset(memory+0x30000,0,0x40000);
        calls=edd_calls;
        assert(rw(4,100,300,0x2f00,0xf020,huge)==0x0100);
        assert(rd16(memory+REQUEST+18)==300 && edd_calls-calls==7);   /* 33+5x51+12 sectors in runs 3-9 */
        uint32_t at=0x2f00*16u+0xf020;
        for (unsigned s=0;s<300;s++) for (unsigned i=0;i<512;i++)
            assert(memory[at+s*512+i]==image_byte(HEADER+VSTART+100+s,i));
    }
    /* One long run: three calls of at most 127 sectors. */
    calls=edd_calls;
    assert(rw(4,2000,300,0x3000,0,1)==0x0100 && rd16(memory+REQUEST+18)==300 && edd_calls-calls==3);
    for (unsigned s=0;s<300;s++) assert(memory[0x30000+s*512+77]==image_byte(HEADER+VSTART+2000+s,77));
    /* OUTPUT into the last two runs, then read back on the disk itself. */
    for (unsigned i=0;i<10*512;i++) memory[0x50000+i]=(uint8_t)(i*3+5);
    assert(rw(8,1910,10,0x5000,0,1)==0x0100 && rd16(memory+REQUEST+18)==10);
    for (unsigned s=0;s<10;s++) assert(!memcmp(disks[1]+(size_t)physical(HEADER+VSTART+1910+s)*512,memory+0x50000+s*512,512));
    assert(rw(9,0,1,0x5000,0,0)==0x0100);
    /* Past the volume: sector not found, nothing moved. */
    calls=edd_calls;
    assert(rw(4,VTOTAL-5,10,0x5000,0,1)==0x8108 && edd_calls==calls && !rd16(memory+REQUEST+18));
    assert(rw(4,0xfffffff0u,0x20,0x5000,0,1)==0x8108);
    /* Retries: two failures recover after a reset, three are a fault. */
    resets=0; fail_next=2; assert(rw(4,0,1,0x5000,0,0)==0x0100 && resets==2);
    fail_next=3; assert(rw(4,0,1,0x5000,0,0)==0x810b && !rd16(memory+REQUEST+18));
    fail_next=3; assert(rw(8,0,1,0x5000,0,0)==0x810a);
    /* Unknown command. */
    request(3,13); execute(); assert(rd16(memory+REQUEST+3)==0x8103);
    /* INIT refusals leave nothing resident: wrong nonce, wrong LBA, bad
     * arguments, a broken checksum. */
    static const char *const bad[]={"C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E8 0011223344556678 \r\n",
        "C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E9 0011223344556677 \r\n","C:\\SYSTEM\\DOS\\CIUKIDSK.SYS \r\n",
        "C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E8 00112233445566 \r\n","C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3G8 0011223344556677 \r\n",
        "C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E8 0011223344556677X\r\n","C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 1000003E8 0011223344556677\r\n"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        load_driver(bytes,n);
        assert(!init(bad[i],3) && !rd16(memory+REQUEST+14) && driver[18]==0xff);
    }
    disks[1][(size_t)physical(1)*512+100]^=1;
    load_driver(bytes,n); assert(!init("C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E8 0011223344556677 \r\n",3));
    build_disk(nonce);
    disks[1][(size_t)physical(HEADER+VSTART)*512+510]=0;   /* no boot signature */
    load_driver(bytes,n); assert(!init("C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 3E8 0011223344556677 \r\n",3));
    build_disk(nonce);
    load_driver(bytes,n); assert(init("C:\\SYSTEM\\DOS\\CIUKIDSK.SYS 000003E8 0011223344556677\r\n",4)==1 && driver[18]==4);
    printf("PASS CIUKIDSK.SYS: INIT finds the header by LBA and nonce on the second disk, %u runs, BPB/MEDIA, reads/writes across runs (16/32-bit start, normalized address, 127-sector calls), range, retry/reset and faults, refused INIT unloads\n",RUNS);
    free(disks[0]); free(disks[1]); return 0;
}
