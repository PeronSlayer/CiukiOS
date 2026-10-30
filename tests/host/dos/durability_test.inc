/* fx-dosc-commit: real DOS file API -> private FAT -> journal, then power
 * loss, without orderly unmount/close barriers. Timer selection is exercised
 * separately by dosvm_persistent_test.inc and dosvm_desktop_c_test.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
static uint8_t durability_guest[1024*1024];
static bool durability_check(void *arg,uint32_t at,size_t n,bool write)
{ (void)arg; (void)write; return at<=sizeof(durability_guest) && n<=sizeof(durability_guest)-at; }
static void durability_read(void *arg,uint32_t at,void *out,size_t n)
{ (void)arg; memcpy(out,durability_guest+at,n); }
static void durability_write(void *arg,uint32_t at,const void *in,size_t n)
{ (void)arg; memcpy(durability_guest+at,in,n); }
static void durability_release(void *arg) { (void)arg; }
static uint64_t durability_wall(void *arg) { (void)arg; return durability_clock; }
static void durability_pause(void *arg) { (void)arg; durability_clock+=1000; }
static struct dos_file_frame durability_call(struct dos_file *d,unsigned ax,unsigned bx,unsigned cx,unsigned dx)
{
    struct dos_file_frame f={.ax=(uint16_t)ax,.bx=(uint16_t)bx,.cx=(uint16_t)cx,.dx=(uint16_t)dx,
        .ds=0x5000,.es=0x5000,.si=0x100,.flags=0x202,.cs=0x1000,.ss=0x6000,.sp=0x8000};
    assert(dos_file_dispatch(d,&f,DOS_FILE_V86,0x21)==DOS_FILE_DONE && !(f.flags&1)); return f;
}
static void durability_bind(struct dos_file *d,struct dos_file_volume *volume)
{
    memset(durability_guest,0,sizeof(durability_guest));
    struct dos_file_ops ops={.check=durability_check,.read=durability_read,.write=durability_write,
        .release=durability_release,.wall=durability_wall,.monitor=durability_wall,.pause=durability_pause};
    dos_file_init(d,1,1,&ops);
    struct dos_file_binding binding={{0,0x8000},{0,0x8100},{0,0x8200},{0,0x8300},0x30,32,
        {0x1050,0xf000},{0,0x8400},{0,0x8500},{0,0x8600},{0x10,0x8600}};
    OK(dos_file_bind(d,&binding)); OK(dos_file_map(d,2,&volume->table,2,false));
    static const char *const names[]={"CON","AUX","PRN"};
    for (unsigned i=0;i<3;i++) {
        uint8_t *header=durability_guest+0x87000+i*32;
        fs_wr16(header+4,0x8000); memcpy(header+10,names[i],strlen(names[i]));
        OK(dos_file_register_device(d,names[i],(struct dos_file_far){(uint16_t)(i*32),0x8700},0x83));
    }
    OK(dos_file_lifecycle(d,DOS_FILE_PSP_CREATE,0x2000,0,(struct dos_file_far){0,0x2100}));
}
static void durability_tests(void)
{
    struct cut_file *f=calloc(1,sizeof(*f));
    struct dos_file_volume *volume=calloc(1,sizeof(*volume));
    struct dos_file *d=calloc(1,sizeof(*d)); assert(f && volume && d);
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    /* Unlike the older store fixture's write-through transport, the actual
     * VM provider advertises a write cache and requires explicit flushes. */
    merged_device.write_cache_state=BLKDEV_CACHE_ENABLED;
    for (unsigned kind=0;kind<6;kind++) {
        format(base_disk,DISK_SECTORS); memset(f,0,sizeof(*f));
        OK(cache_init(&cache,65536)); save=(struct dos_save){0};
        struct dos_save_io io=cut_ops(f); OK(dos_save_open(&save,&io,&id,0));
        OK(dos_file_volume_open(volume,&cache,&merged_device,true)); durability_bind(d,volume);
        strcpy((char *)durability_guest+0x50100,"C:\\CLOSE.DAT");
        memset(durability_guest+0x50800,0x5a,16384);
        if (kind<5) {
            unsigned h;
            if (kind==3) h=durability_call(d,0x6c00,0x4042,0,0x12).ax;
            else h=durability_call(d,0x3c00,0,0,0x100).ax;
            assert(durability_call(d,0x4000,h,16384,0x800).ax==16384);
            if (kind==0) {
                /* A non-final close must commit too. */
                unsigned duplicate=durability_call(d,0x4500,h,0,0).ax;
                (void)durability_call(d,0x3e00,duplicate,0,0);
            } else if (kind==1) (void)durability_call(d,0x0d00,0,0,0);
            else if (kind==2) (void)durability_call(d,0x6800,h,0,0);
            else if (kind==4) OK(dos_file_volume_flush(volume));
        } else {
            uint8_t *b=durability_guest+0x50400; b[0]=3; memcpy(b+1,"CLOSE   DAT",11);
            assert(!(durability_call(d,0x1600,0,0,0x400).ax&255));
            (void)durability_call(d,0x1a00,0,0,0x800);
            assert(!(durability_call(d,0x1500,0,0,0x400).ax&255));
            assert(!(durability_call(d,0x1000,0,0,0x400).ax&255));
        }
        assert(save.quota==DOS_SAVE_DESKTOP_QUOTA && !save.pending && !save.sealed);
        uint32_t frontier=save.committed;
        /* Crash: retire only ownership, discard the private mount without
         * FAT flush, lose every unflushed journal byte, then replay. */
        dos_file_cancel(d); volume->fat.readonly=true;
        vfs_table_destroy(&volume->table); volume->table_ready=false;
        OK(dos_file_volume_discard(volume)); dos_save_release(&save); cache_destroy(&cache);
        memcpy(f->live,f->stable,f->stable_size); f->size=f->stable_size;
        save=(struct dos_save){0}; OK(dos_save_open(&save,&io,&id,f->size));
        assert(save.committed==frontier && !save.sealed);
        OK(cache_init(&cache,65536)); OK(dos_file_volume_open(volume,&cache,&merged_device,true));
        int fd=vfs_open(&volume->table,"C:\\CLOSE.DAT",VFS_READ,VFS_DENY_WRITE,0); assert(fd>=0);
        uint8_t got[16384]; size_t done=0; OK(vfs_read(&volume->table,fd,got,sizeof(got),&done));
        assert(done==(kind==5 ? 128u : sizeof(got)));
        for (unsigned i=0;i<done;i++) assert(got[i]==0x5a);
        OK(vfs_close(&volume->table,fd)); OK(dos_file_volume_close(volume));
        dos_save_release(&save); cache_destroy(&cache);
    }
    /* One data burst, one marker; idle flushes consume no quota. Existing
     * fault cuts and full-volume tests qualify both barriers and seal space. */
    memset(f,0,sizeof(*f)); save=(struct dos_save){0}; struct dos_save_io io=cut_ops(f);
    OK(dos_save_open(&save,&io,&id,0)); uint8_t sector[512]; memset(sector,0x65,512);
    uint32_t initial=save.end;
    for (unsigned i=0;i<256;i++) OK(dos_save_write(&save,4000+i,sector));
    assert(save.committed==initial && save.end==initial+256u*1024u);
    OK(dos_save_commit(&save,false)); assert(save.end==initial+256u*1024u+512u);
    for (unsigned i=0;i<32;i++) OK(dos_save_commit(&save,false));
    assert(save.end==initial+256u*1024u+512u && save.quota==DOS_SAVE_DESKTOP_QUOTA);
    dos_save_release(&save); free(d); free(volume); free(f);
    puts("PASS DOS durability: written/duplicate close, 0Dh, 68h, 6Ch write-through, FAT lazy flush, FCB close survive power loss; burst coalescing and quota unchanged");
}
