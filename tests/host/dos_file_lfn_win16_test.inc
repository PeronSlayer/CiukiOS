/* fx-inst-win16 lane B round 2: Windows 95/98 INT 21h 714Eh/714Fh/71A1h/71A0h
 * as a Win16 program sees them through win16_dos.c (DOS_FILE_HOST origin) on
 * the production dos_file + VFS + FAT, real directory bytes, fake guest
 * memory. Oracles are independent of the implementation: RBIL 714Eh record
 * offsets, a timegm()-based FILETIME, the name set created through the native
 * VFS. Included by dos_file_api_test.c after dos_file_lfn_test.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct dos_file_frame w16lfn_call(struct dos_file_frame f) {
    CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_HOST,0x21)==DOS_FILE_DONE); CHECK(!pins); return f;
}
/* DS=ES=5000h: the path at 0100h, the FindData record at 0400h. */
#define W16LFN_PATH 0x50100u
#define W16LFN_REC 0x50400u
static struct dos_file_frame w16lfn(unsigned ax,unsigned bx,unsigned cx,unsigned si) {
    struct dos_file_frame f=frame(ax); f.bx=(uint16_t)bx; f.cx=(uint16_t)cx; f.dx=0x100; f.si=(uint16_t)si; f.di=0x400;
    f.flags|=1; /* RBIL: carry set on entry so a DOS without the function leaves it set */
    return w16lfn_call(f);
}
static struct dos_file_frame w16lfn_first(const char *pattern,unsigned cx,unsigned si) {
    strcpy((char *)guest+W16LFN_PATH,pattern); memset(guest+W16LFN_REC,0xa7,318);
    return w16lfn(0x714e,0,cx,si);
}
static const char *w16lfn_name(void) { return (const char *)guest+W16LFN_REC+0x2c; }
static const char *w16lfn_short(void) { return (const char *)guest+W16LFN_REC+0x130; }
/* FILETIME of a packed DOS date/time (UTC: this fixture has no zone), by
 * the days-from-civil algorithm (H. Hinnant), not the implementation's loop. */
static uint64_t w16lfn_filetime(uint16_t date,uint16_t time) {
    int64_t y=1980+(date>>9),m=(date>>5)&15,d=date&31;
    y-=m<=2; int64_t era=y/400,yoe=y-era*400,doy=(153*(m+(m>2?-3:9))+2)/5+d-1,doe=yoe*365+yoe/4-yoe/100+doy;
    int64_t days=era*146097+doe-719468;
    int64_t seconds=days*86400+(time>>11)*3600+((time>>5)&63)*60+(time&31)*2;
    return ((uint64_t)seconds+11644473600ULL)*10000000ULL;
}
static uint64_t w16lfn_rd64(const uint8_t *p) { return (uint64_t)fs_rd32(p)|(uint64_t)fs_rd32(p+4)<<32; }
static unsigned w16lfn_collect(const char *pattern,unsigned cx,char names[][32],char shorts[][16],uint32_t *attrs) {
    struct dos_file_frame f=w16lfn_first(pattern,cx,1); CHECK(!(f.flags&1));
    uint16_t handle=f.ax; CHECK(handle && handle!=0xffff);
    unsigned count=0;
    for (;;) {
        CHECK(count<16);
        snprintf(names[count],32,"%s",w16lfn_name()); snprintf(shorts[count],16,"%s",w16lfn_short());
        attrs[count++]=fs_rd32(guest+W16LFN_REC);
        f=w16lfn(0x714f,handle,0,1);
        if (f.flags&1) { CHECK(f.ax==18); break; }
        CHECK(f.ax==(0x4f00|(handle&255)));
    }
    f=w16lfn(0x71a1,handle,0,0); CHECK(!(f.flags&1));
    return count;
}
static bool w16lfn_has(char names[][32],unsigned n,const char *want) {
    for (unsigned i=0;i<n;i++) if (!strcmp(names[i],want)) return true;
    return false;
}
static int w16lfn_ro_metadata(struct fs_ro_volume *v,uint64_t id,struct fs_ro_node *n) {
    int e=lfn_ro_metadata(v,id,n); if (!e && id==202) strcpy(n->name,"\xe2\x82\xac euro.txt"); /* U+20AC */
    return e;
}
static int w16lfn_ro_next(struct fs_ro_volume *v,uint64_t id,struct fs_ro_cursor *c,struct fs_ro_node *n) {
    if (id!=1 || c->opaque[0]>=2) return -FS_ENOENT;
    return w16lfn_ro_metadata(v,++c->opaque[0]*101,n);
}
static const struct fs_ro_ops w16lfn_ro_ops={.name="cdfs",.root=lfn_ro_root,.readdir=w16lfn_ro_next,
    .metadata=w16lfn_ro_metadata,.generation=lfn_ro_generation,.unmount=alias_unmount};
static void w16lfn_file(const char *name,const char *bytes) {
    int h=vfs_open(&native_table,name,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0);
    if (h<0) fprintf(stderr,"create %s: %d\n",name,h);
    CHECK(h>=0); size_t done;
    OK(vfs_write(&native_table,h,bytes,strlen(bytes),&done)); CHECK(done==strlen(bytes)); OK(vfs_close(&native_table,h));
}
static void win16_lfn_tests(void) {
    setup();
    w16lfn_file("C:/Long File Name.txt","hello");
    w16lfn_file("C:/SHORT.TXT","abcdefghij");
    w16lfn_file("C:/Mixed Case.DOC","x");
    OK(vfs_mkdir(&native_table,"C:/Sub Directory",0));
    w16lfn_file("C:/Sub Directory/Inner File.txt","inner");
    char names[16][32],shorts[16][16]; uint32_t attrs[16]; unsigned n;

    /* A V86/DPMI guest reaches these functions through the IFS: not served here. */
    { struct dos_file_frame f=frame(0x714e); f.dx=0x100; f.di=0x400; f.si=1;
      strcpy((char *)guest+W16LFN_PATH,"C:\\*");
      CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==DOS_FILE_CHAIN); }

    /* Full enumeration: long names, real aliases, attribute and size fields. */
    n=w16lfn_collect("C:\\*",0x16,names,shorts,attrs);
    CHECK(n==4 && w16lfn_has(names,n,"Long File Name.txt") && w16lfn_has(names,n,"SHORT.TXT") &&
          w16lfn_has(names,n,"Mixed Case.DOC") && w16lfn_has(names,n,"Sub Directory"));
    for (unsigned i=0;i<n;i++) {
        if (!strcmp(names[i],"Long File Name.txt")) {
            CHECK(!strcmp(shorts[i],"LONGFI~1.TXT"));
            CHECK(attrs[i]&FAT_ATTR_ARCHIVE);
        }
        /* The FAT driver always writes a long-name entry for a created file, so the 8.3 spelling is
         * reported as the alias (RBIL: empty only for an entry without one; see the CDFS node below). */
        if (!strcmp(names[i],"SHORT.TXT")) CHECK(!shorts[i][0] || !strcmp(shorts[i],"SHORT.TXT"));
        if (!strcmp(names[i],"Sub Directory")) CHECK(attrs[i]&FAT_ATTR_DIR);
        if (!strcmp(names[i],"Mixed Case.DOC")) CHECK(shorts[i][0] && strlen(shorts[i])<=12);
    }

    /* One entry in detail, DOS times (SI=1) and FILETIMEs (SI=0). */
    struct fat_entry ent; OK(vfs_stat(&native_table,"C:/Long File Name.txt",&ent));
    struct dos_file_frame f=w16lfn_first("C:\\Long File Name.txt",0x16,1); CHECK(!(f.flags&1));
    uint16_t handle=f.ax;
    CHECK(f.cx==0 && !strcmp(w16lfn_name(),"Long File Name.txt") && fs_rd32(guest+W16LFN_REC+0x20)==5 &&
          fs_rd32(guest+W16LFN_REC+0x1c)==0 && fs_rd32(guest+W16LFN_REC)==ent.attr);
    CHECK(fs_rd16(guest+W16LFN_REC+0x14)==ent.times.write_time && fs_rd16(guest+W16LFN_REC+0x16)==ent.times.write_date);
    CHECK(fs_rd16(guest+W16LFN_REC+4)==ent.times.create_time && fs_rd16(guest+W16LFN_REC+6)==ent.times.create_date);
    CHECK(fs_rd16(guest+W16LFN_REC+0xc+2)==ent.times.access_date);
    f=w16lfn(0x71a1,handle,0,0); CHECK(!(f.flags&1));
    f=w16lfn_first("C:\\Long File Name.txt",0x16,0); CHECK(!(f.flags&1)); handle=f.ax;
    CHECK(w16lfn_rd64(guest+W16LFN_REC+0x14)==w16lfn_filetime(ent.times.write_date,ent.times.write_time));
    CHECK(w16lfn_rd64(guest+W16LFN_REC+4)==w16lfn_filetime(ent.times.create_date,ent.times.create_time)+
          (uint64_t)ent.times.create_tenths*100000ULL);
    CHECK(w16lfn_rd64(guest+W16LFN_REC+0xc)==w16lfn_filetime(ent.times.access_date,0));
    f=w16lfn(0x71a1,handle,0,0); CHECK(!(f.flags&1));

    /* Long-name pattern matching (a DTA search cannot match a long pattern),
     * the required-attribute mask, the allowable mask. */
    n=w16lfn_collect("C:\\Long*.txt",0x16,names,shorts,attrs); CHECK(n==1 && !strcmp(names[0],"Long File Name.txt"));
    n=w16lfn_collect("C:\\*",0x1016,names,shorts,attrs);       /* required: directory */
    CHECK(n==1 && !strcmp(names[0],"Sub Directory"));
    n=w16lfn_collect("C:\\*.*",0x0000,names,shorts,attrs);     /* allowable none: files only */
    CHECK(n==3 && !w16lfn_has(names,n,"Sub Directory"));
    n=w16lfn_collect("C:\\Sub Directory\\*",0x16,names,shorts,attrs);
    CHECK(n>=1 && w16lfn_has(names,n,"Inner File.txt"));

    /* Errors: no match 18, missing parent 3, bad date format 87, bad handle 6. */
    f=w16lfn_first("C:\\NOMATCH*.zzz",0x16,1); CHECK((f.flags&1) && f.ax==18);
    f=w16lfn_first("C:\\NODIR\\*",0x16,1); CHECK((f.flags&1) && f.ax==3);
    f=w16lfn_first("C:\\*",0x16,2); CHECK((f.flags&1) && f.ax==87);
    f=w16lfn(0x714f,0x1234,0,1); CHECK((f.flags&1) && f.ax==6);
    f=w16lfn(0x71a1,0x1234,0,0); CHECK((f.flags&1) && f.ax==6);

    /* FindClose retires the handle exactly once; the old handle stays invalid. */
    f=w16lfn_first("C:\\*",0x16,1); CHECK(!(f.flags&1)); handle=f.ax;
    f=w16lfn(0x71a1,handle,0,0); CHECK(!(f.flags&1));
    f=w16lfn(0x71a1,handle,0,0); CHECK((f.flags&1) && f.ax==6);
    f=w16lfn(0x714f,handle,0,1); CHECK((f.flags&1) && f.ax==6);

    /* An LFN handle is not a DTA cursor: an ordinary 4Eh on the same
     * directory neither steals nor advances it, and the converse. */
    f=w16lfn_first("C:\\*",0x16,1); CHECK(!(f.flags&1)); handle=f.ax;
    struct dos_file_frame g=frame(0x1a00); g.dx=0x600; g=call(g); CHECK(!(g.flags&1));
    strcpy((char *)guest+W16LFN_PATH,"C:\\*.*"); g=frame(0x4e00); g.dx=0x100; g.cx=0x16; g=call(g); CHECK(!(g.flags&1));
    unsigned dta_count=1; for (;;) { g=call(frame(0x4f00)); if (g.flags&1) { CHECK(g.ax==18); break; } dta_count++; }
    CHECK(dta_count==4);
    unsigned lfn_count=1; for (;;) { f=w16lfn(0x714f,handle,0,1); if (f.flags&1) { CHECK(f.ax==18); break; } lfn_count++; }
    CHECK(lfn_count==4);
    /* End of directory is sticky: the handle stays open and answers 18 again. */
    f=w16lfn(0x714f,handle,0,1); CHECK((f.flags&1) && f.ax==18);
    f=w16lfn(0x71a1,handle,0,0); CHECK(!(f.flags&1));

    /* Bank exhaustion: a live handle is never evicted (DOS 4, too many open
     * files). The exhausted 4Eh cursor above still occupies its slot. */
    unsigned room=0; for (unsigned i=0;i<DOS_FILE_SEARCHES;i++) room+=!bridge.cursor[i].used;
    CHECK(room>=30 && room<DOS_FILE_SEARCHES);
    uint16_t handles[DOS_FILE_SEARCHES];
    for (unsigned i=0;i<room;i++) {
        f=w16lfn_first("C:\\*",0x16,1); CHECK(!(f.flags&1)); handles[i]=f.ax;
        for (unsigned j=0;j<i;j++) CHECK(handles[j]!=handles[i]);
    }
    f=w16lfn_first("C:\\*",0x16,1); CHECK((f.flags&1) && f.ax==4);
    f=w16lfn(0x714f,handles[0],0,1); CHECK(!(f.flags&1));
    for (unsigned i=0;i<room;i++) { f=w16lfn(0x71a1,handles[i],0,0); CHECK(!(f.flags&1)); }

    /* A child process owns its handles: another PSP cannot use them, and its
     * exit reclaims them (and only them). */
    f=w16lfn_first("C:\\*",0x16,1); CHECK(!(f.flags&1)); uint16_t parent_handle=f.ax;
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_BEGIN,0x3000,0x2000,expanded(0x3000)));
    OK(dos_file_lifecycle(&bridge,DOS_FILE_EXEC_COMMIT,0x3000,0,expanded(0x3000)));
    CHECK(bridge.selected==0x3000);
    f=w16lfn(0x714f,parent_handle,0,1); CHECK((f.flags&1) && f.ax==6);
    f=w16lfn_first("C:\\*",0x16,1); CHECK(!(f.flags&1)); handle=f.ax; CHECK(handle!=parent_handle);
    OK(dos_file_lifecycle(&bridge,DOS_FILE_PROCESS_EXIT,0x3000,0,expanded(0x3000)));
    for (unsigned i=0;i<DOS_FILE_SEARCHES;i++) CHECK(!(bridge.cursor[i].used && bridge.cursor[i].lfn && bridge.cursor[i].psp==0x3000));
    CHECK(bridge.selected==0x2000);
    f=w16lfn(0x714f,handle,0,1); CHECK((f.flags&1) && f.ax==6);
    f=w16lfn(0x714f,parent_handle,0,1); CHECK(!(f.flags&1));
    f=w16lfn(0x71a1,parent_handle,0,0); CHECK(!(f.flags&1));

    /* 71A0h volume information (RBIL #01783 flags 4006h, 255/260). */
    strcpy((char *)guest+W16LFN_PATH,"C:\\"); memset(guest+W16LFN_REC,0xa7,32);
    f=w16lfn(0x71a0,0,32,0); CHECK(!(f.flags&1) && f.ax==0 && f.bx==0x4006 && f.cx==255 && f.dx==260);
    CHECK(!strcmp((const char *)guest+W16LFN_REC,"FAT") && guest[W16LFN_REC+4]==0xa7);
    f=w16lfn(0x71a0,0,3,0); CHECK((f.flags&1) && f.ax==24);                 /* "FAT" needs 4 bytes */
    f=w16lfn(0x71a0,0,4,0); CHECK(!(f.flags&1));
    strcpy((char *)guest+W16LFN_PATH,"Q:\\"); f=w16lfn(0x71a0,0,32,0); CHECK((f.flags&1) && f.ax==15);
    strcpy((char *)guest+W16LFN_PATH,"D:\\"); f=w16lfn(0x71a0,0,32,0); CHECK(!(f.flags&1) && f.bx==0x4006);
    f=w16lfn(0x71a0,0,32,0); CHECK(!(f.flags&1));

    /* A read-only provider (CDFS here): UTC FILETIMEs exactly as the provider
     * gives them (no packed-DOS round trip), '_' + Unicode conversion flag 0
     * for a name with no CP437 character, "CDFS" from 71A0h. */
    struct blkdev ro_device=device;
    struct fs_ro_volume ro={.ops=&w16lfn_ro_ops,.cache=&cache,.dev=&ro_device,.mounted=true,.mount_generation=1,
        .volume_identity=0x1122334455667788ULL};
    OK(vfs_attach_ro(&space,4,&ro));
    OK(dos_file_map(&bridge,4,&table,4,true));
    f=w16lfn_first("E:\\*",0x16,0); CHECK(!(f.flags&1) && f.cx==0 && !strcmp(w16lfn_name(),"First.txt") && !w16lfn_short()[0]); handle=f.ax;
    /* RBIL 714Eh (Windows 95B): no long-name entry and an 8.3-valid name: the alias is the empty string. */
    CHECK(w16lfn_rd64(guest+W16LFN_REC+4)==125912558440000000ULL && w16lfn_rd64(guest+W16LFN_REC+0xc)==125912558470000000ULL &&
          w16lfn_rd64(guest+W16LFN_REC+0x14)==125912558461234567ULL && fs_rd32(guest+W16LFN_REC+0x20)==3);
    f=w16lfn(0x714f,handle,0,0); CHECK(!(f.flags&1) && (f.cx&1) && !strcmp(w16lfn_name(),"_ euro.txt"));
    f=w16lfn(0x714f,handle,0,0); CHECK((f.flags&1) && f.ax==18);
    f=w16lfn(0x71a1,handle,0,0); CHECK(!(f.flags&1));
    strcpy((char *)guest+W16LFN_PATH,"E:\\"); f=w16lfn(0x71a0,0,32,0); CHECK(!(f.flags&1) && f.bx==0x4002);
    ro.filesystem_flags=0x80004u; /* same CD drive, mounted Joliet capability */
    f=w16lfn(0x71a0,0,32,0); CHECK(!(f.flags&1) && f.bx==0x4006);
    CHECK(!strcmp((const char *)guest+W16LFN_REC,"CDFS"));
    bridge.view[4]=(struct dos_file_view){0}; OK(vfs_detach(&space,4));
    /* Windows 98 names a FAT32 volume "FAT32" (the V86 IFS answers the same since round 3). 71A0h reads only the
     * FAT type, so the mounted test volume stands in with type 32 (fat_mount derives it from the cluster count). */
    static struct fat_volume fat32; fat32=volume; fat32.type=32; fat32.start=volume.start+volume.sectors; fat32.sectors=1; /* a disjoint extent for vfs_attach */
    OK(vfs_attach(&space,5,&fat32)); OK(dos_file_map(&bridge,5,&table,5,true));
    strcpy((char *)guest+W16LFN_PATH,"F:\\"); memset(guest+W16LFN_REC,0xa7,32);
    f=w16lfn(0x71a0,0,32,0); CHECK(!(f.flags&1) && f.bx==0x4006 && f.cx==255 && f.dx==260);
    CHECK(!strcmp((const char *)guest+W16LFN_REC,"FAT32") && guest[W16LFN_REC+6]==0xa7);
    f=w16lfn(0x71a0,0,5,0); CHECK((f.flags&1) && f.ax==24);                 /* "FAT32" needs 6 bytes */
    bridge.view[5]=(struct dos_file_view){0}; space.volumes[5]=0; space.generation[5]++;      /* not fat_unmount: the volume object is a copy of C: */
    teardown();

    /* The Win16 frontend addresses guest memory by protected selector: the
     * record is bounds- and rights-checked like every other DOS transfer. */
    setup(); bridge.protected_address=protected_address; bridge.protected_check=protected_check;
    w16lfn_file("C:/Protected Name.txt","12345678");
    strcpy((char *)guest+0x50020,"C:\\Protected*");
    f=frame(0x714e); f.ds=0x87; f.es=0x87; f.dx=0x20; f.di=0x40; f.cx=0x16; f.si=1; f.flags|=1;
    protected_readonly=true; f=w16lfn_call(f); CHECK((f.flags&1) && f.ax==87);
    f=frame(0x714e); f.ds=0x87; f.es=0x87; f.dx=0x20; f.di=0x40; f.cx=0x16; f.si=1;
    protected_readonly=false; f=w16lfn_call(f); CHECK(!(f.flags&1));
    handle=f.ax; CHECK(!strcmp((const char *)guest+0x50040+0x2c,"Protected Name.txt") && fs_rd32(guest+0x50040+0x20)==8);
    f=frame(0x714f); f.es=0x87; f.di=0x40; f.bx=handle; f.si=1; f=w16lfn_call(f); CHECK((f.flags&1) && f.ax==18);
    f=frame(0x714e); f.ds=0x87; f.es=0x87; f.dx=0x20; f.di=0x1f0; f.cx=0x16; f.si=1;  /* record would pass the segment limit */
    f=w16lfn_call(f); CHECK((f.flags&1) && f.ax==87);
    f=frame(0x71a1); f.bx=handle; f=w16lfn_call(f); CHECK(!(f.flags&1));
    teardown();
    puts("PASS Win16 LFN 714Eh/714Fh/71A1h/71A0h on dos_file: long names, aliases, times, attribute masks, handle lifecycle, bank exhaustion, PSP reclaim, volume info, protected-selector limits");
}
