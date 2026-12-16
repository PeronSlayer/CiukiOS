/* Native LFN boundary: production IFS/VFS/FAT, synthetic guest structures.
 * Real fork-dispatcher regression is h57/lfn.asm. GPL-2.0-only. */
static int32_t lfn_zone_seconds;
int32_t timezone_offset_at(int64_t utc) { (void)utc; return lfn_zone_seconds; }
int64_t timezone_local_utc(int64_t local) { return local-lfn_zone_seconds; }
static unsigned lfn_unbuffered_commits;
static int lfn_unbuffered_commit(void *arg) {
    (void)arg; const struct vfs_request *r=fs_request_current();
    CHECK(r && r->storage && r->bypass_vm_cache); lfn_unbuffered_commits++; return 0;
}
static int lfn_admission_error(void *arg) { (void)arg; return -FS_EIO; }
static struct dfv2_call lfn_call(struct dfv2_backend *b,uint16_t ax,uint16_t bx,uint16_t cx,uint16_t dx,uint16_t si) {
    struct dfv2_call k={.ax=ax,.bx=bx,.cx=cx,.dx=dx,.si=si,.ds=0x9800,.es=0x9900,.flags=0x203};
    struct dfv2_critical critical={0};
    CHECK(b->request(b->arg,DFV2_ROLE_DIRECT,&k,&critical)==DOS_FILE_DONE);
    CHECK(!critical.raise); return k;
}
static void lfn_close(struct dfv2_backend *b) {
    struct dfv2_call k={.ax=0x1106,.es=0x9500}; struct dfv2_critical c={0};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    guest[0x20018]=255;
}
static void lfn_native_file(const char *name,const char *bytes) {
    int h=vfs_open(&native_table,name,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0);
    CHECK(h>=0); size_t done;
    OK(vfs_write(&native_table,h,bytes,strlen(bytes),&done)); CHECK(done==strlen(bytes)); OK(vfs_close(&native_table,h));
}
static int lfn_ro_root(struct fs_ro_volume *v,struct fs_ro_node *n) {
    (void)v; *n=(struct fs_ro_node){.id=1,.attr=16,.name="root"}; return 0;
}
static int lfn_ro_metadata(struct fs_ro_volume *v,uint64_t id,struct fs_ro_node *n) {
    if (id==1) return lfn_ro_root(v,n);
    if (id!=101 && id!=202) return -FS_ENOENT;
    *n=(struct fs_ro_node){.id=id,.parent=1,.attr=1,.size=3,
        .create_time=125912558440000000ULL,.access_time=125912558470000000ULL,.write_time=125912558461234567ULL};
    strcpy(n->name,id==101 ? "First.txt" : "Second.txt"); return 0;
}
static int lfn_ro_next(struct fs_ro_volume *v,uint64_t id,struct fs_ro_cursor *c,struct fs_ro_node *n) {
    if (id!=1 || c->opaque[0]>=2) return -FS_ENOENT;
    return lfn_ro_metadata(v,++c->opaque[0]*101,n);
}
static uint32_t lfn_ro_generation(struct fs_ro_volume *v) { (void)v; return 1; }
static const struct fs_ro_ops lfn_ro_ops={.name="cdfs",.root=lfn_ro_root,.readdir=lfn_ro_next,
    .metadata=lfn_ro_metadata,.generation=lfn_ro_generation,.unmount=alias_unmount};
static void lfn_amendment_tests(struct dfv2_backend *b) {
    uint8_t *input=guest+0x98000,*output=guest+0x99000;
    struct dfv2_ifs *ifs=b->arg; struct dfv2_call k; struct fat_entry ent;
    /* #2: parent traversal must not select the same basename at root,
     * in CHILD itself, or in a sibling. Repeat through a SUBST root. */
    OK(vfs_mkdir(&native_table,"C:/PARENT",0));
    OK(vfs_mkdir(&native_table,"C:/PARENT/CHILD",0));
    OK(vfs_mkdir(&native_table,"C:/PARENT/SIBLING",0));
    lfn_native_file("C:/FILE.TXT","ROOT"); lfn_native_file("C:/PARENT/FILE.TXT","PARENT");
    lfn_native_file("C:/PARENT/CHILD/FILE.TXT","CHILD"); lfn_native_file("C:/PARENT/SIBLING/FILE.TXT","SIBLING");
    for (unsigned subst=0;subst<2;subst++) {
        if (subst) {
            strcpy((char *)input,"C:\\PARENT"); k=lfn_call(b,0x71aa,24,0,0,0); CHECK(!(k.flags&1));
        }
        strcpy((char *)input,subst ? "X:\\CHILD" : "C:\\PARENT\\CHILD");
        k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
        for (unsigned sibling=0;sibling<2;sibling++) {
            snprintf((char *)input,100,"%c:..\\%sFILE.TXT",subst ? 'X' : 'C',sibling ? "SIBLING\\" : "");
            k=lfn_call(b,0x716c,0x40,0,1,0); CHECK(!(k.flags&1));
            fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300); fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
            struct dfv2_call io={.ax=0x1108,.es=0x9500,.cx=7}; struct dfv2_critical c={0};
            CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&io,&c)==DOS_FILE_DONE && !(io.flags&1));
            CHECK(io.cx==(sibling ? 7 : 6) && !memcmp(input+0x300,sibling ? "SIBLING" : "PARENT",io.cx));
            lfn_close(b);
        }
        if (subst) { k=lfn_call(b,0x71aa,0x118,0,0,0); CHECK(!(k.flags&1)); }
    }
    strcpy((char *)input,"C:\\"); k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
    /* #4: literal and wildcard SI=1 both enforce required/allowable masks. */
    strcpy((char *)input,"C:\\FILE.TXT"); k=lfn_call(b,0x7141,0,0x0202,0,1); CHECK((k.flags&1) && k.ax==2);
    OK(vfs_stat(&native_table,"C:/FILE.TXT",&ent));
    OK(vfs_attrib(&native_table,"C:/FILE.TXT",2));
    k=lfn_call(b,0x7141,0,0,0,1); CHECK((k.flags&1) && k.ax==2);
    k=lfn_call(b,0x7141,0,0x0202,0,1); CHECK(!(k.flags&1));
    CHECK(vfs_stat(&native_table,"C:/FILE.TXT",&ent)==-FS_ENOENT);
    /* #5: form zero accepts nonexistent final names, absolute and relative. */
    strcpy((char *)input,"C:\\NEWFILE.TXT"); k=lfn_call(b,0x7160,0,0,0,0);
    CHECK(!(k.flags&1) && !strcmp((char *)output,"C:\\NEWFILE.TXT"));
    strcpy((char *)input,"newfile.txt"); k=lfn_call(b,0x7160,0,0,0,0);
    CHECK(!(k.flags&1) && !strcmp((char *)output,"C:\\NEWFILE.TXT"));
    k=lfn_call(b,0x7160,0,1,0,0); CHECK((k.flags&1) && k.ax==2);
    k=lfn_call(b,0x7160,0,2,0,0); CHECK((k.flags&1) && k.ax==2);
    /* #6: use DI=42 once; an occupied hint falls back to ordinary tails. */
    for (unsigned i=0;i<2;i++) {
        strcpy((char *)input,i ? "C:\\Alias Hint Beta.txt" : "C:\\Alias Hint Alpha.txt");
        struct dfv2_call hint={.ax=0x716c,.bx=0x442,.dx=0x10,.di=42,.ds=0x9800,.flags=0x203};
        struct dfv2_critical c={0}; CHECK(b->request(b->arg,DFV2_ROLE_DIRECT,&hint,&c)==DOS_FILE_DONE && !(hint.flags&1));
        lfn_close(b); OK(vfs_stat(&native_table,(char *)input,&ent));
        CHECK(!strcmp(ent.alias,i ? "ALIASH~1.TXT" : "ALIAS~42.TXT"));
    }
    /* #7: existing readonly open-or-create never calls mutation admission. */
    ifs->write_ready=lfn_admission_error;
    strcpy((char *)input,"D:\\Alias Hint Alpha.txt"); k=lfn_call(b,0x716c,0x40,0,0x11,0);
    CHECK(!(k.flags&1) && k.cx==1); lfn_close(b);
    strcpy((char *)input,"D:\\Missing File.txt"); k=lfn_call(b,0x716c,0x40,0,0x11,0); CHECK((k.flags&1) && k.ax==5);
    ifs->write_ready=0;
    /* #8/#9: both replacement actions set attributes, including an already
     * empty file; untouched new files start with the DOS archive bit. */
    strcpy((char *)input,"C:\\Empty Archive.txt"); k=lfn_call(b,0x716c,0x42,0,0x10,0);
    CHECK(!(k.flags&1) && k.cx==2); lfn_close(b);
    OK(vfs_stat(&native_table,(char *)input,&ent)); CHECK(!ent.size && ent.attr==0x20);
    for (unsigned i=0;i<2;i++) {
        lfn_native_file((char *)input,"REPLACE");
        k=lfn_call(b,0x716c,0x42,i ? 4 : 2,i ? 0x12 : 2,0); CHECK(!(k.flags&1) && k.cx==3); lfn_close(b);
        OK(vfs_stat(&native_table,(char *)input,&ent)); CHECK(!ent.size && ent.attr==(i ? 0x24 : 0x22));
        k=lfn_call(b,0x716c,0x42,0,2,0); CHECK(!(k.flags&1) && k.cx==3); lfn_close(b);
        OK(vfs_stat(&native_table,(char *)input,&ent)); CHECK(!ent.size && ent.attr==0x20);
    }
    /* #10: mode 4 preserves an old access date, modes 0/1/2 update it. */
    for (unsigned i=0;i<4;i++) {
        struct fat_times times=ent.times; times.access_date=0x21;
        OK(vfs_times(&native_table,(char *)input,&times));
        static const unsigned access[]={4,0,1,2};
        k=lfn_call(b,0x716c,(uint16_t)(0x40|access[i]),0,1,0); CHECK(!(k.flags&1));
        CHECK((fs_rd16(guest+0x95000+2)&7)==access[i]); lfn_close(b);
        OK(vfs_stat(&native_table,(char *)input,&ent));
        uint16_t date,time; uint8_t tenths; fs_timestamp(&date,&time,&tenths);
        CHECK(ent.times.access_date==(i ? date : 0x21));
    }
    /* #12: allowable volume label bit does not select volume-only search. */
    strcpy((char *)input,"C:\\Alias Hint Alpha.txt"); k=lfn_call(b,0x714e,0,8,0,1); CHECK(!(k.flags&1));
    k=lfn_call(b,0x71a1,k.ax,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x714e,0,0x0808,0,1); CHECK((k.flags&1) && k.ax==18);
    strcpy((char *)input,"C:\\*"); k=lfn_call(b,0x714e,0,0x0808,0,1); CHECK(!(k.flags&1) && fs_rd32(output)==8);
    k=lfn_call(b,0x71a1,k.ax,0,0,0); CHECK(!(k.flags&1));
    /* #13/#12: distinct provider IDs and volume identity survive handle
     * metadata, reopening and LFN CL=08 searches on a readonly provider. */
    struct blkdev ro_device=device;
    struct fs_ro_volume ro={.ops=&lfn_ro_ops,.cache=&cache,.dev=&ro_device,.mounted=true,.mount_generation=1,
        .volume_identity=0x1122334455667788ULL};
    OK(vfs_attach_ro(&space,4,&ro)); struct dfv2_ifs_view saved=ifs->view[3];
    ifs->view[3]=(struct dfv2_ifs_view){.table=&table,.drive=4,.readonly=true,.generation=space.generation[4]};
    strcpy((char *)input,"D:\\"); k=lfn_call(b,0x71a0,0,32,0,0); CHECK(!(k.flags&1) && k.bx==0x4002);
    ro.filesystem_flags=0x80004u;
    k=lfn_call(b,0x71a0,0,32,0,0); CHECK(!(k.flags&1) && k.bx==0x4006);
    for (unsigned i=0;i<3;i++) {
        if(i==2) { ro.volume_serial_valid=true; ro.volume_serial=0; }
        strcpy((char *)input,i==1 ? "D:\\Second.txt" : "D:\\First.txt");
        k=lfn_call(b,0x716c,0x40,0,0x11,0); CHECK(!(k.flags&1) && k.cx==1);
        k=lfn_call(b,0x71a6,0,0,0x100,0); CHECK(!(k.flags&1));
        CHECK(fs_rd32(input+0x11c)==(i==2 ? 0 : 0x55667788u)); /* valid zero, otherwise provider identity */
        CHECK((fs_rd32(input+0x104)|(uint64_t)fs_rd32(input+0x108)<<32)==125912558440000000ULL);
        CHECK((fs_rd32(input+0x10c)|(uint64_t)fs_rd32(input+0x110)<<32)==125912558470000000ULL);
        CHECK((fs_rd32(input+0x114)|(uint64_t)fs_rd32(input+0x118)<<32)==125912558461234567ULL);
        CHECK(!fs_rd32(input+0x12c) && fs_rd32(input+0x130)==(i==1 ? 202u : 101u)); lfn_close(b);
        k=lfn_call(b,0x7143,4,0,0,0); CHECK(!(k.flags&1) && k.di==0x2822 && k.cx==0x1883);
    }
    strcpy((char *)input,"D:\\*"); k=lfn_call(b,0x714e,0,8,0,1); CHECK(!(k.flags&1));
    CHECK(fs_rd32(output+20)==0x28221883);
    uint16_t search=k.ax; k=lfn_call(b,0x714f,search,0,0,1); CHECK(!(k.flags&1));
    k=lfn_call(b,0x714f,search,0,0,1); CHECK((k.flags&1) && k.ax==18);
    k=lfn_call(b,0x71a1,search,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x714e,0,8,0,0); CHECK(!(k.flags&1)); search=k.ax;
    CHECK((fs_rd32(output+20)|(uint64_t)fs_rd32(output+24)<<32)==125912558461234567ULL);
    k=lfn_call(b,0x71a1,search,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x714e,0,0x0808,0,1); CHECK((k.flags&1) && k.ax==18);
    ifs->view[3]=saved; OK(vfs_detach(&space,4));
    /* fx-inst-win16 round 3: Windows 98 names a FAT32 volume "FAT32" in 71A0h (the native dos_file personality
     * answers the same). 71A0h reads only the volume's FAT type, so the mounted test volume stands in with
     * type 32 (the type is a cluster-count result in fat_mount; a real 32 MiB image adds nothing here). */
    static struct fat_volume fat32; fat32=volume; fat32.type=32; fat32.start=volume.start+volume.sectors; fat32.sectors=1; /* a disjoint extent for vfs_attach */
    OK(vfs_attach(&space,5,&fat32));
    ifs->view[3]=(struct dfv2_ifs_view){.table=&table,.drive=5,.generation=space.generation[5]};
    strcpy((char *)input,"D:\\"); k=lfn_call(b,0x71a0,0,6,0,0); CHECK(!(k.flags&1) && k.cx==255 && k.dx==260);
    CHECK(!strcmp((char *)output,"FAT32") && k.bx==0x4006);
    k=lfn_call(b,0x71a0,0,5,0,0); CHECK((k.flags&1) && k.ax==24);               /* "FAT32" needs 6 bytes */
    ifs->view[3]=saved; space.volumes[5]=0; space.generation[5]++;      /* not fat_unmount: the volume object is a copy of C: */
    /* #14: actual CP1252 and CP437 output for U+0192, not Latin-1. */
    fs_wr16(input,0x192); fs_wr16(input+2,0);
    k=lfn_call(b,0x71a8,0,0,0x102,0); CHECK(!(k.flags&1) && output[0]==0x83 && !output[1]);
    k=lfn_call(b,0x71a8,0,0,0x112,0); CHECK(!(k.flags&1) && output[0]==0x9f && !output[1]);
    input[0]=0x83; input[1]=0; k=lfn_call(b,0x71a8,0,0,0x120,0);
    CHECK(!(k.flags&1) && fs_rd16(output)==0x192 && !fs_rd16(output+2));
    puts("fx-lfn Amendment 1: PASS nested parent/SUBST, literal attributes, missing truename, alias hints, readonly open-or-create, replacement/archive/access dates, LFN volume mask, provider identities and CP1252/CP437");
}
static void lfn_failure_tests(struct dfv2_backend *b) {
    struct dfv2_ifs *ifs=b->arg;
    struct dfv2_ifs_failure saved[DFV2_IFS_FAILURES]; memcpy(saved,ifs->failure,sizeof(saved));
    uint32_t failed=ifs->stats.failed; uint64_t next=ifs->failure_log_next;
    ifs->stats.failed=0;
    static const uint16_t functions[]={0x716c,0x7143,0x714e,0x713a,0x713b,0x7141,0x7156,0x7160};
    for (unsigned i=0;i<DFV2_IFS_FAILURES;i++) {
        strcpy((char *)guest+0x98000,"C:\\NOFILE.TXT");
        strcpy((char *)guest+0x98080,"C:\\WRONG.TXT");
        /* DS:SI and DS:DX disagree, to catch extraction from the wrong
         * register. Rename's destination is different as well. */
        bool si=functions[i]==0x716c || functions[i]==0x7160;
        unsigned logs=ifs_failure_logs;
        strcpy((char *)guest+0x99000,"C:\\OTHER.TXT");
        struct dfv2_call k=lfn_call(b,functions[i],functions[i]==0x716c ? 0x40 : 0,
            functions[i]==0x7160 ? 2 : 0,si ? 1 : 0,si || functions[i]==0x7141 ? 0 : functions[i]==0x714e ? 1 : 0x80);
        unsigned expected_error=functions[i]==0x714e ? 18 : functions[i]==0x713a || functions[i]==0x713b ? 3 : 2;
        if (!(k.flags&1) || k.ax!=expected_error)
            fprintf(stderr,"LFN failure fixture fn=%04x flags=%04x error=%u\n",functions[i],k.flags,k.ax);
        CHECK((k.flags&1) && k.ax==expected_error);
        CHECK(fs_rd16(guest+0x92004)==expected_error && guest[0x92007]==8 && guest[0x92006]==3 && guest[0x92003]==2);
        CHECK(ifs->stats.failed==i+1 && ifs->failure[i].fn==functions[i] && ifs->failure[i].error==k.ax);
        CHECK(!strcmp(ifs->failure[i].name,"NOFILE.TXT"));
        char expected[64]; snprintf(expected,sizeof(expected),"[dosvm] ifs-fail fn=%04x ",functions[i]);
        CHECK(ifs_failure_logs==logs+1 && strstr(ifs_failure_log,expected) && strstr(ifs_failure_log,"name=NOFILE.TXT "));
    }
    struct dfv2_ifs_failure full[DFV2_IFS_FAILURES]; memcpy(full,ifs->failure,sizeof(full));
    unsigned logs=ifs_failure_logs;
    /* Beyond eight failures, preserve the table and the log rate limit.
     * Nameless and invalid-pointer errors must not reuse NOFILE.TXT. */
    struct dfv2_call k=lfn_call(b,0x71a7,2,0,0,0); CHECK((k.flags&1));
    CHECK(ifs->stats.failed==9 && ifs_failure_logs==logs && !memcmp(full,ifs->failure,sizeof(full)));
    wall_time+=1000000;
    k=lfn_call(b,0x716c,0x40,0,1,0xffff); CHECK((k.flags&1) && k.ax==87);
    CHECK(ifs->stats.failed==10 && ifs_failure_logs==logs+1 && strstr(ifs_failure_log,"fn=716c ") &&
          strstr(ifs_failure_log,"name= dos=87 ") && !memcmp(full,ifs->failure,sizeof(full)));
    ifs->stats.failed=0;
    strcpy((char *)guest+0x98000,"C:\\A Missing Long Filename.txt");
    k=lfn_call(b,0x7143,0,0,0,0); CHECK((k.flags&1) && k.ax==2);
    CHECK(!strcmp(ifs->failure[0].name,"A Missing Lo"));
    /* Unknown LFN calls have no filename, regardless of stale scratch. */
    k=lfn_call(b,0x71ff,0,0,0,0); CHECK((k.flags&1) && k.ax==0x7100);
    CHECK(ifs->failure[1].fn==0x71ff && !ifs->failure[1].name[0]);
    /* Handle and continuation calls have no pathname register: attribute
     * them through the guest JFT/SFT and the PSP-owned search pattern. */
    strcpy((char *)guest+0x98000,"C:\\EVIDENCE.TXT");
    k=lfn_call(b,0x716c,0x42,0,0x10,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x71a6,k.ax,0,0xffff,0); CHECK((k.flags&1) && k.ax==87);
    CHECK(ifs->failure[2].fn==0x71a6 && !strcmp(ifs->failure[2].name,"EVIDENCE.TXT")); lfn_close(b);
    k=lfn_call(b,0x714e,0,0,0,1); CHECK(!(k.flags&1)); uint16_t search=k.ax;
    k=lfn_call(b,0x714f,search,0,0,1); CHECK((k.flags&1) && k.ax==18);
    CHECK(ifs->failure[3].fn==0x714f && !strcmp(ifs->failure[3].name,"EVIDENCE.TXT"));
    k=lfn_call(b,0x71a1,search,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)guest+0x98000,"D:/No Such Dir");
    k=lfn_call(b,0x7139,0,0,0,0); CHECK((k.flags&1) && k.ax==5);
    CHECK(ifs->failure[4].fn==0x7139 && !strcmp(ifs->failure[4].name,"No Such Dir"));
    k=lfn_call(b,0x71a7,2,0,0,0); CHECK((k.flags&1) && !ifs->failure[5].name[0]);
    strcpy((char *)guest+0x98000,"C:\\EVIDENCE.TXT"); k=lfn_call(b,0x7141,0,0,0,0); CHECK(!(k.flags&1));
    memcpy(ifs->failure,saved,sizeof(saved)); ifs->stats.failed=failed; ifs->failure_log_next=next;
    puts("fx-lfn Amendment 2: PASS original function/error/name, DS:SI/DS:DX, JFT/SFT/search, early readonly rejection, bounded table/log rate, long leaf and unreadable/nameless requests");
}
static unsigned lfn_gate_holds;
static int lfn_gate_check(const struct dos_host_gate *g,struct vfs_table *t,const char *p,unsigned access) {
    (void)g; (void)access; struct fat_entry ent; return vfs_stat(t,p,&ent);
}
static int lfn_gate_retain(const struct dos_host_gate *g,struct vfs_table *t,const char *p,unsigned access,int h,void **object) {
    (void)h; int e=lfn_gate_check(g,t,p,access); if (e) return e;
    *object=malloc(1); CHECK(*object); lfn_gate_holds++; return 0;
}
static int lfn_gate_child(const struct dos_host_gate *g,struct vfs_table *t,void *object,const char *p,unsigned access) {
    (void)g; (void)t; (void)p; (void)access; CHECK(object && lfn_gate_holds); return 0;
}
static int lfn_gate_recheck(const struct dos_host_gate *g,struct vfs_table *t,void *object,unsigned access) {
    return lfn_gate_child(g,t,object,"",access);
}
static void lfn_gate_release(const struct dos_host_gate *g,struct vfs_table *t,void *object) {
    (void)g; (void)t; CHECK(object && lfn_gate_holds); lfn_gate_holds--; free(object);
}
static const struct dos_host_gate lfn_test_gate={lfn_gate_check,lfn_gate_retain,lfn_gate_child,lfn_gate_recheck,lfn_gate_release,0};
static void lfn_round5_tests(struct dfv2_backend *b) {
    struct dfv2_ifs *ifs=b->arg; uint8_t *input=guest+0x98000,*output=guest+0x99000;
    struct dfv2_call k; struct dfv2_critical c={0}; struct fat_entry ent;
    /* #1: both directions of the ordinary OEM boundary, including SFT/DTA. */
    OK(vfs_mkdir(&native_table,"C:/École Folder",0));
    lfn_native_file("C:/École Folder/Café File.txt","OEM");
    strcpy((char *)input,"C:\\\x90" "cole Folder\\Caf\x82 File.txt");
    k=lfn_call(b,0x7160,0,1,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"C:\\\x90" "COLEF~1\\CAF\x90" "FI~1.TXT"));
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,(char *)output);
    fs_wr16(guest+0x95000+2,0x40);
    k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.arg=0x40};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(!memcmp(guest+0x95020,"CAF\x90" "FI~1TXT",11)); lfn_close(b);
    strcpy((char *)input,"C:\\\x90" "cole Folder"); k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
    char *cds=(char *)guest+0x90000+2*88;
    snprintf((char *)guest+0x92000+DFV2_SDA_FN1,128,"%s\\CAF\x90" "FI~1.TXT",cds);
    k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.arg=0x40};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1)); lfn_close(b);
    fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300); fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
    guest[0x92000+DFV2_SDA_ATTR]=0;
    k=(struct dfv2_call){.ax=0x111b};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(!memcmp(input+0x315,"CAF\x90" "FI~1TXT",11));
    strcpy((char *)input,"C:\\"); k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
    /* #2: newly created RO file succeeds; existing RO file stays intact. */
    strcpy((char *)input,"C:\\Read Only Action Twelve.txt");
    k=lfn_call(b,0x716c,0x42,1,0x12,0); CHECK(!(k.flags&1) && k.cx==2); lfn_close(b);
    OK(vfs_stat(&native_table,(char *)input,&ent)); CHECK(ent.attr==0x21 && !ent.size);
    k=lfn_call(b,0x716c,0x42,0,0x12,0); CHECK((k.flags&1) && k.ax==5);
    /* #3/#4: bit 13 suppresses INT 24h; clear permits a single original retry. */
    ifs->write_ready=lfn_admission_error;
    strcpy((char *)input,"C:\\Critical Open.txt");
    k=lfn_call(b,0x716c,0x2042,0,0x12,0); CHECK((k.flags&1) && k.ax==29);
    CHECK(fs_rd16(guest+0x92004)==29 && guest[0x92007]==5 && guest[0x92006]==1 && guest[0x92003]==2);
    struct dfv2_call original={.ax=0x716c,.bx=0x42,.dx=0x12,.ds=0x9800,.flags=0x203}; k=original;
    CHECK(b->request(b->arg,DFV2_ROLE_DIRECT,&k,&c)==DOS_FILE_DONE && c.raise && (c.ax&255)==2);
    ifs->write_ready=0; k=original; k.retry=1; c=(struct dfv2_critical){0};
    CHECK(b->request(b->arg,DFV2_ROLE_DIRECT,&k,&c)==DOS_FILE_DONE && !(k.flags&1) && k.cx==2 && !c.raise); lfn_close(b);
    /* #6: a successful gated ordinary enumeration cannot evict LFN handles. */
    const struct dos_host_gate *saved_gate=ifs->view[3].gate; ifs->view[3].gate=&lfn_test_gate;
    strcpy((char *)input,"D:\\*"); uint16_t handles[DFV2_IFS_SEARCHES];
    /* Retire earlier ordinary searches first. */
    k=(struct dfv2_call){.ax=0x1122,.ds=0x2000}; CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_CHAIN);
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) {
        k=lfn_call(b,0x714e,0,0x16,0,1); CHECK(!(k.flags&1)); handles[i]=k.ax;
    }
    CHECK(lfn_gate_holds==DFV2_IFS_SEARCHES);
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"D:\\*.*"); guest[0x92000+DFV2_SDA_ATTR]=0x16;
    for (unsigned i=0;i<3;i++) {
        k=(struct dfv2_call){.ax=0x111b};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && (k.flags&1) && k.ax==4);
        CHECK(lfn_gate_holds==DFV2_IFS_SEARCHES);
    }
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) { k=lfn_call(b,0x71a1,handles[i],0,0,0); CHECK(!(k.flags&1)); }
    CHECK(!lfn_gate_holds); ifs->view[3].gate=saved_gate;
    puts("fx-lfn Amendment 4: PASS OEM SFN/SFT/DTA, action 12 creation, no-critical flag/retry, SDA extended errors and gated full-search cleanup");
}
static void lfn_copy_tests(struct dfv2_backend *b) {
    uint8_t *input=guest+0x98000,*sft=guest+0x95000;
    const unsigned size=8705;
    for (unsigned replace=0;replace<2;replace++) {
        strcpy((char *)input,"C:\\Copy Preallocated.txt");
        struct dfv2_call k=lfn_call(b,0x716c,0x42,0,0x12,0);
        CHECK(!(k.flags&1) && k.cx==(replace ? 3 : 2));
        CHECK(!fs_rd32(sft+0x11) && !fs_rd32(sft+0x15));
        /* FreeCOM's seek/zero-write/rewind, then ordinary writes/close. */
        fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300);
        fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
        fs_wr32(sft+0x15,size);
        struct dfv2_critical c={0};
        k=(struct dfv2_call){.ax=0x1109,.es=0x9500};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1) && !k.cx);
        CHECK(fs_rd32(sft+0x11)==size && fs_rd32(sft+0x15)==size);
        fs_wr32(sft+0x15,0);
        for (unsigned at=0;at<size;) {
            unsigned chunk=size-at; if (chunk>4096) chunk=4096;
            for (unsigned i=0;i<chunk;i++) input[0x300+i]=(uint8_t)((at+i)^((at+i)>>8)^(replace ? 0x5a : 0xa5));
            k=(struct dfv2_call){.ax=0x1109,.es=0x9500,.cx=chunk};
            CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1) && k.cx==chunk);
            at+=chunk;
        }
        k=(struct dfv2_call){.ax=0x1109,.es=0x9500};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
        lfn_close(b);
        int h=vfs_open(&native_table,"C:\\Copy Preallocated.txt",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
        uint8_t data[4096]; size_t done;
        for (unsigned at=0;at<size;at+=(unsigned)done) {
            memset(data,0xcc,sizeof(data));
            OK(vfs_read(&native_table,h,data,sizeof(data),&done)); CHECK(done && done<=size-at);
            for (unsigned i=0;i<done;i++) CHECK(data[i]==(uint8_t)((at+i)^((at+i)>>8)^(replace ? 0x5a : 0xa5)));
        }
        OK(vfs_read(&native_table,h,data,1,&done)); CHECK(!done); OK(vfs_close(&native_table,h));
    }
    OK(vfs_delete(&native_table,"C:\\Copy Preallocated.txt"));
    puts("fx-lfn Amendment 5: PASS action 12 create/replace, preallocation/rewind, patterned ordinary writes/close");
}
static void cp850_dta_leaf(char out[13],const uint8_t raw[11]) {
    unsigned n=0;
    for (unsigned i=0;i<8 && raw[i]!=' ';i++) out[n++]=(char)raw[i];
    if (raw[8]!=' ') {
        out[n++]='.';
        for (unsigned i=8;i<11 && raw[i]!=' ';i++) out[n++]=(char)raw[i];
    }
    out[n]=0;
}
/* fx-egavideo round 2 (lead decision 2): Duke Nukem 1's files as the
 * owner's archive (RetroRoba Ciuki/Games/DUKE1) names them, written through
 * the native VFS as a copy or an extraction writes them: upper-case 8.3
 * episode files (.DN1-.DN3, 2- to 8-character bases), lower-case 8.3 names
 * (hrp.ini, log.txt, readme.txt), long lower-case names (hq_*.png, which the
 * DOS game ignores) and mixed-case spellings another copy may carry
 * (Font2.Dn1, anim1.dn1, WorldAl1.DN1, MAN0.dn1). DN1.EXE opens its files
 * by their upper-case 8.3 names (DOS INT 21h 3Dh, which reaches the
 * redirector as 1116h with the canonical upper-case name in FN1: Ralf Brown
 * INT 2F/AX=1116h). Each opens and reads its own bytes; FindFirst/Next
 * "*.DN1" lists each .DN1 file once; a name the folder lacks fails with
 * error 2, the boot 90 records (ifs-fail fn=1116 err=-2 dos=2). */
static void duke1_name_tests(struct dfv2_backend *b) {
    static const char *const native[]={"DROP10.DN3","WORLDALA.DN1","DN.DN2","DN1.EXE","DUKE1.BAT","KEYS.DN1",
        "SPEED.DN1","SAVEDT.DN1","ANIM0.DN1","hrp.ini","log.txt","readme.txt","hq_border.png","hq_sprites.png",
        "Font2.Dn1","anim1.dn1","WorldAl1.DN1","MAN0.dn1"};
    static const char *const dos[]={"DROP10.DN3","WORLDALA.DN1","DN.DN2","DN1.EXE","DUKE1.BAT","KEYS.DN1",
        "SPEED.DN1","SAVEDT.DN1","ANIM0.DN1","HRP.INI","LOG.TXT","README.TXT","HQ_BOR~1.PNG","HQ_SPR~1.PNG",
        "FONT2.DN1","ANIM1.DN1","WORLDAL1.DN1","MAN0.DN1"};
    struct dfv2_critical c={0}; struct dfv2_call k;
    char *fn=(char *)guest+0x92000+DFV2_SDA_FN1;
    OK(vfs_mkdir(&native_table,"C:/DUKE1",0));
    for (unsigned i=0;i<(sizeof(native)/sizeof(native[0]));i++) {
        char path[64]; snprintf(path,sizeof(path),"C:/DUKE1/%s",native[i]); lfn_native_file(path,native[i]);
    }
    fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300); fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
    unsigned opened=0;
    for (unsigned i=0;i<(sizeof(dos)/sizeof(dos[0]));i++) {
        snprintf(fn,128,"C:\\DUKE1\\%s",dos[i]); fs_wr16(guest+0x95002,0x40);
        k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.arg=0x40};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE);
        if (k.flags&1) { printf("fx-egavideo duke1: open %s failed ax=%u\n",dos[i],k.ax); continue; }
        size_t n=strlen(native[i]); memset(guest+0x98300,0xcc,32);
        k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=(uint16_t)(n+4)};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
        CHECK(k.cx==n && !memcmp(guest+0x98300,native[i],n)); lfn_close(b);
        opened++;
    }
    printf("fx-egavideo duke1: opened=%u/%u by 8.3 name\n",opened,(unsigned)(sizeof(dos)/sizeof(dos[0])));
    CHECK(opened==(sizeof(dos)/sizeof(dos[0])));
    char found[16][13]; unsigned count=0;
    strcpy(fn,"C:\\DUKE1\\*.DN1"); guest[0x92000+DFV2_SDA_ATTR]=0;
    k=(struct dfv2_call){.ax=0x111b};
    while (true) {
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE);
        if (k.flags&1) { CHECK(k.ax==18); break; }
        CHECK(count<16); cp850_dta_leaf(found[count],guest+0x98315);
        for (unsigned i=0;i<count;i++) CHECK(strcmp(found[count],found[i]));
        count++; k=(struct dfv2_call){.ax=0x111c};
    }
    unsigned listed=0;
    for (unsigned i=0;i<(sizeof(dos)/sizeof(dos[0]));i++) {
        size_t n=strlen(dos[i]);
        if (n<4 || strcmp(dos[i]+n-4,".DN1")) continue;
        bool seen=false; for (unsigned j=0;j<count;j++) seen|=!strcmp(found[j],dos[i]);
        CHECK(seen); listed++;
    }
    printf("fx-egavideo duke1: find *.DN1 count=%u expected=%u\n",count,listed);
    CHECK(count==listed && listed==9);
    /* Missing from the archive's folder, as boot 90 found them. */
    static const char *const missing[]={"FONT2.DN2","NUMBERS.DN1","DROP3.DN1","HIGHS.DN1"};
    for (unsigned i=0;i<(sizeof(missing)/sizeof(missing[0]));i++) {
        snprintf(fn,128,"C:\\DUKE1\\%s",missing[i]); fs_wr16(guest+0x95002,0x40);
        k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.arg=0x40};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && (k.flags&1) && k.ax==2);
    }
    puts("fx-egavideo duke1: PASS the archive's Duke Nukem 1 names (8.3 .DN1-.DN3, lower-case 8.3, long hq_*.png, mixed-case spellings) open by their upper-case 8.3 names and read back, *.DN1 lists each once, absent names fail with error 2");
}
static void cp850_legacy_alias_tests(struct dfv2_backend *b) {
    struct dfv2_ifs *ifs=b->arg; unsigned country=ifs->ops.country; ifs->ops.country=39;
    OK(vfs_mkdir(&native_table,"C:/OEMOLD",0));
    lfn_native_file("C:/OEMOLD/α.TXT","ALPHA");
    lfn_native_file("C:/OEMOLD/_.TXT","UNDER");
    lfn_native_file("C:/OEMOLD/Γ.TXT","GAMMA");
    lfn_native_file("C:/OEMOLD/ÿ.TXT","YFILE");
    lfn_native_file("C:/OEMOLD/C.TXT","CFILE");
    /* Reserve the first generated spelling to force a real-name collision. */
    struct fat_entry ent; OK(vfs_stat(&native_table,"C:/OEMOLD/α.TXT",&ent));
    char blocker[80]; snprintf(blocker,sizeof(blocker),"C:/OEMOLD/_~%06u.TXT",ent.index+1);
    lfn_native_file(blocker,"BLOCK");
    char names[6][13]; unsigned sizes[6],count=0;
    fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300); fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\OEMOLD\\*.TXT");
    guest[0x92000+DFV2_SDA_ATTR]=0;
    struct dfv2_call k={.ax=0x111b}; struct dfv2_critical c={0};
    while (true) {
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE);
        if (k.flags&1) { CHECK(k.ax==18); break; }
        CHECK(count<6); cp850_dta_leaf(names[count],guest+0x98315);
        sizes[count]=fs_rd32(guest+0x98331);
        for (unsigned i=0;i<count;i++) CHECK(strcmp(names[count],names[i]));
        count++; k=(struct dfv2_call){.ax=0x111c};
    }
    CHECK(count==6);
    /* LFN enumeration reports a usable short name even when the long OEM
     * name carries the documented replacement flag. Canonicalise and open
     * that same name through the direct 71xx route. */
    char *input=(char *)guest+0x98000,*output=(char *)guest+0x99000;
    strcpy(input,"C:\\OEMOLD\\*");
    k=lfn_call(b,0x714e,0,0,0,1); CHECK(!(k.flags&1)); unsigned search=k.ax;
    CHECK((k.cx&1) && !(k.cx&2) && !strcmp(output+0x130,names[0]));
    k=lfn_call(b,0x71a1,search,0,0,0); CHECK(!(k.flags&1));
    snprintf(input,128,"C:\\OEMOLD\\%s",names[0]);
    k=lfn_call(b,0x7160,0,1,0,0); CHECK(!(k.flags&1) && !strcmp(input,output));
    k=lfn_call(b,0x716c,0x40,0,1,0); CHECK(!(k.flags&1)); lfn_close(b);
    for (unsigned i=0;i<count;i++) {
        char *fn=(char *)guest+0x92000+DFV2_SDA_FN1;
        snprintf(fn,128,"C:\\OEMOLD\\%s",names[i]); fs_wr16(guest+0x95002,0x40);
        guest[0x92000+DFV2_SDA_ATTR]=0; k=(struct dfv2_call){.ax=0x111b};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
        char literal[13]; cp850_dta_leaf(literal,guest+0x98315); CHECK(!strcmp(literal,names[i]));
        k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.arg=0x40};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
        k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=5};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
        const char *expected=i==0 ? "ALPHA" : i==1 ? "UNDER" : i==2 ? "GAMMA" : i==3 ? "YFILE" : i==4 ? "CFILE" : "BLOCK";
        CHECK(sizes[i]==5 && k.cx==5 && !memcmp(guest+0x98300,expected,5)); lfn_close(b);
    }
    /* A returned spelling must delete that entry, leaving colliding native
     * spellings and another generated alias usable after the deletion. */
    for (unsigned i=0;i<3;i+=2) {
        snprintf((char *)guest+0x92000+DFV2_SDA_FN1,128,"C:\\OEMOLD\\%s",names[i]);
        k=(struct dfv2_call){.ax=0x1113};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    }
    CHECK(vfs_stat(&native_table,"C:/OEMOLD/α.TXT",&ent)==-FS_ENOENT);
    CHECK(vfs_stat(&native_table,"C:/OEMOLD/Γ.TXT",&ent)==-FS_ENOENT);
    OK(vfs_stat(&native_table,"C:/OEMOLD/_.TXT",&ent)); OK(vfs_stat(&native_table,blocker,&ent));
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\OEMOLD\\\x98.TXT");
    k=(struct dfv2_call){.ax=0x1113};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(vfs_stat(&native_table,"C:/OEMOLD/ÿ.TXT",&ent)==-FS_ENOENT);
    OK(vfs_stat(&native_table,"C:/OEMOLD/C.TXT",&ent));
    /* Generated directory components use the same resolution, without
     * confusing the ordinary underscore directory or its children. */
    OK(vfs_mkdir(&native_table,"C:/OEMOLD/α",0));
    OK(vfs_mkdir(&native_table,"C:/OEMOLD/_",0));
    lfn_native_file("C:/OEMOLD/α/KID.TXT","NEST");
    lfn_native_file("C:/OEMOLD/_/KID.TXT","SAFE");
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\OEMOLD\\*");
    guest[0x92000+DFV2_SDA_ATTR]=16; k=(struct dfv2_call){.ax=0x111b};
    char directory[13]={0};
    for (;;) {
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
        char name[13]; cp850_dta_leaf(name,guest+0x98315);
        if ((guest[0x98320]&16) && name[0]!='.' && strcmp(name,"_")) { strcpy(directory,name); break; }
        k=(struct dfv2_call){.ax=0x111c};
    }
    snprintf((char *)guest+0x92000+DFV2_SDA_FN1,128,"C:\\OEMOLD\\%s\\KID.TXT",directory);
    fs_wr16(guest+0x95002,0x40); k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.arg=0x40};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=4};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(k.cx==4 && !memcmp(guest+0x98300,"NEST",4)); lfn_close(b);
    k=(struct dfv2_call){.ax=0x1113};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(vfs_stat(&native_table,"C:/OEMOLD/α/KID.TXT",&ent)==-FS_ENOENT);
    OK(vfs_stat(&native_table,"C:/OEMOLD/_/KID.TXT",&ent));
    OK(vfs_mkdir(&native_table,"C:/OEMWILD",0));
    lfn_native_file("C:/OEMWILD/α.TXT","A"); lfn_native_file("C:/OEMWILD/Γ.TXT","G");
    lfn_native_file("C:/OEMWILD/_.TXT","SAFE");
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\OEMWILD\\_~*.TXT");
    k=(struct dfv2_call){.ax=0x1113};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(vfs_stat(&native_table,"C:/OEMWILD/α.TXT",&ent)==-FS_ENOENT);
    CHECK(vfs_stat(&native_table,"C:/OEMWILD/Γ.TXT",&ent)==-FS_ENOENT);
    OK(vfs_stat(&native_table,"C:/OEMWILD/_.TXT",&ent));
    ifs->ops.country=country;
    puts("fx-rfix-dos OEM identity: unique legacy aliases, collision, enumerate/open/delete and ÿ/C isolation PASS");
}
static void lfn_cp850_tests(struct dfv2_backend *b) {
    struct dfv2_ifs *ifs=b->arg; unsigned country=ifs->ops.country;
    uint8_t *input=guest+0x98000,*output=guest+0x99000;
    struct dfv2_call k; struct dfv2_critical critical={0}; struct fat_entry ent;
    ifs->ops.country=39;
    OK(vfs_mkdir(&native_table,"C:/CP850",0));
    lfn_native_file("C:/CP850/àèìòù.txt","NATIVE");
    lfn_native_file("C:/CP850/Caffè più lungo.txt","LONG");
    strcpy((char *)input,"C:\\CP850\\\x85\x8a\x8d\x95\x97.txt");
    k=lfn_call(b,0x7160,0,1,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"C:\\CP850\\\xb7\xd4\xde\xe3\xeb.TXT"));
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,(char *)output);
    fs_wr16(guest+0x95002,0x40);
    k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.arg=0x40};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(!memcmp(guest+0x95020,"\xb7\xd4\xde\xe3\xeb   TXT",11));
    fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300); fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
    k=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=6};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(k.cx==6 && !memcmp(input+0x300,"NATIVE",6)); lfn_close(b);
    /* DOS creates an accented 8.3 name; Files and Win32 see its UTF-8 name. */
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\CP850\\DOS\xb7.TXT");
    fs_wr16(guest+0x95002,0x42);
    k=(struct dfv2_call){.ax=0x1117,.es=0x9500,.arg=0};
    int result=b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical);
    if (result!=DOS_FILE_DONE || (k.flags&1)) fprintf(stderr,"CP850 create: result=%d ax=%u critical=%u\n",result,k.ax,critical.raise);
    CHECK(result==DOS_FILE_DONE && !(k.flags&1));
    memcpy(input+0x300,"DOS",3); k=(struct dfv2_call){.ax=0x1109,.es=0x9500,.cx=3};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    lfn_close(b); OK(vfs_stat(&native_table,"C:/CP850/DOSÀ.TXT",&ent)); CHECK(ent.size==3);
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\CP850\\DOS\xb7.TXT");
    guest[0x92000+DFV2_SDA_ATTR]=0; k=(struct dfv2_call){.ax=0x111b};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(!memcmp(input+0x315,"DOS\xb7    TXT",11));
    lfn_native_file("C:/CP850/DOSÀ2.TXT","SECOND");
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\CP850\\DOS\xb7*.TXT");
    k=(struct dfv2_call){.ax=0x111b};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(!memcmp(input+0x315,"DOS\xb7    TXT",11));
    k=(struct dfv2_call){.ax=0x111c};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(!memcmp(input+0x315,"DOS\xb7" "2   TXT",11));
    k=(struct dfv2_call){.ax=0x111c};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && (k.flags&1) && k.ax==18);
    k=(struct dfv2_call){.ax=0x1113};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(vfs_stat(&native_table,"C:/CP850/DOSÀ.TXT",&ent)==-FS_ENOENT);
    CHECK(vfs_stat(&native_table,"C:/CP850/DOSÀ2.TXT",&ent)==-FS_ENOENT);
    strcpy((char *)input,"C:\\CP850\\Caff\x8a pi\x97 lungo.txt");
    k=lfn_call(b,0x7160,0,1,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"C:\\CP850\\CAFF\xd4" "P~1.TXT"));
    k=lfn_call(b,0x714e,0,0,0,1); CHECK(!(k.flags&1)); unsigned search=k.ax;
    CHECK(!strcmp((char *)output+0x2c,"Caff\x8a pi\x97 lungo.txt") && !(k.cx&1));
    CHECK(!strcmp((char *)output+0x130,"CAFF\xd4" "P~1.TXT"));
    k=lfn_call(b,0x71a1,search,0,0,0); CHECK(!(k.flags&1));
    /* DIR's classic DTA carries the same uppercase CP850 SFN. */
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\CP850\\\xb7\xd4\xde\xe3\xeb.TXT");
    guest[0x92000+DFV2_SDA_ATTR]=0; k=(struct dfv2_call){.ax=0x111b};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !(k.flags&1));
    CHECK(!memcmp(input+0x315,"\xb7\xd4\xde\xe3\xeb   TXT",11));
    strcpy((char *)input,"\xb7.TXT"); k=lfn_call(b,0x71a8,0,0,0x111,0);
    CHECK(!(k.flags&1) && !strcmp((char *)output,"\xb7.TXT"));
    strcpy((char *)input,"\xb7.b.c"); k=lfn_call(b,0x71a8,0,0,0x111,0);
    CHECK(!(k.flags&1) && !strcmp((char *)output,"\xb7" "B.C"));
    /* Opening another locale leaves the native disk names unchanged. */
    ifs->ops.country=country; OK(vfs_stat(&native_table,"C:/CP850/àèìòù.txt",&ent));
    cp850_legacy_alias_tests(b);
    puts("fx-doscp850 IFS: PASS native/DOS accented 8.3 round trip, SFT/DTA, literal/wildcard find/next/delete, LFN and 71A8 OEM basis");
}
static void unified_lfn_tests(struct dfv2_backend *b,struct dos_unified *u) {
    uint8_t *input=guest+0x98000,*output=guest+0x99000,*psp=guest+0x20000;
    u->layout.field[DFV2_PSP]=(struct dos_file_far){DFV2_SDA_PSP,0x9200};
    fs_wr16(guest+0x92000+DFV2_SDA_PSP,0x2000);
    fs_wr16(psp+0x32,20); fs_wr16(psp+0x34,0x18); fs_wr16(psp+0x36,0x2000); memset(psp+0x18,255,20);
    lfn_failure_tests(b);
    struct dfv2_call k;
    /* fx-fatalias R2: the Win98 LFN DOS rename path on both the private
     * logical provider and physical FAT transactions, with a warmed cache. */
    strcpy((char *)input,"C:\\LFGROW"); k=lfn_call(b,0x7139,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"C:\\LFGROW\\README.TXT"); k=lfn_call(b,0x716c,0x42,0x20,0x10,0); CHECK(!(k.flags&1));
    lfn_close(b);
    struct fat_entry growth; OK(vfs_stat(&native_table,"C:/LFGROW/README.TXT",&growth)); CHECK(growth.index==2 && !growth.lfn_count);
    strcpy((char *)output,"C:\\LFGROW\\Readme.txt"); k=lfn_call(b,0x7156,0,0,0,0); CHECK(!(k.flags&1));
    OK(vfs_stat(&native_table,"C:/LFGROW/Readme.txt",&growth));
    CHECK(growth.index!=2 && growth.lfn_count==1 && !strcmp(growth.name,"Readme.txt") && !strcmp(growth.alias,"README.TXT"));
    strcpy((char *)input,"C:\\LFGROW\\Readme.txt"); k=lfn_call(b,0x7141,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"C:\\LFGROW"); k=lfn_call(b,0x713a,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"C:\\Mixed Case Directory"); k=lfn_call(b,0x7139,0,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x7147,0,0,3,0x100); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)input+0x100,"Mixed Case Directory"));
    CHECK(!strcmp((char *)guest+0x90000+2*88,"C:\\MIXEDC~1"));
    for (unsigned i=0;i<2;i++) {
        strcpy((char *)input,i ? "Mixed File Beta.txt" : "Mixed File Alpha.txt");
        k=lfn_call(b,0x716c,0x42,0x20,0x10,0); CHECK(!(k.flags&1) && k.cx==2 && k.ax==0);
        CHECK(psp[0x18]==0 && fs_rd16(guest+0x95000)==1);
        k=lfn_call(b,0x71a6,0,0,0x100,0); CHECK(!(k.flags&1));
        CHECK(fs_rd32(input+0x100+0x28)==1);
        CHECK(fs_rd32(input+0x100+0x2c) || fs_rd32(input+0x100+0x30));
        /* The ordinary redirector owns writes/closes of the LFN SFT. */
        memcpy(input+0x300,"LFN",3);
        fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300); fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
        struct dfv2_call io={.ax=0x1109,.es=0x9500,.ds=0x9800,.si=0x300,.cx=3}; struct dfv2_critical c={0};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&io,&c)==DOS_FILE_DONE && !(io.flags&1) && io.cx==3);
        io=(struct dfv2_call){.ax=0x1106,.es=0x9500};
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&io,&c)==DOS_FILE_DONE && !(io.flags&1)); psp[0x18]=255;
        int verify=vfs_open(&native_table,i ? "C:\\Mixed Case Directory\\Mixed File Beta.txt" :
            "C:\\Mixed Case Directory\\Mixed File Alpha.txt",VFS_READ,VFS_DENY_NONE,0);
        CHECK(verify>=0); char bytes[4]={0}; size_t done;
        OK(vfs_read(&native_table,verify,bytes,3,&done)); CHECK(done==3 && !memcmp(bytes,"LFN",3)); OK(vfs_close(&native_table,verify));
    }
    strcpy((char *)input,"Mixed File Alpha.txt"); k=lfn_call(b,0x7160,0,1,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"C:\\MIXEDC~1\\MIXEDF~1.TXT"));
    strcpy((char *)input,"Mixed File Beta.txt"); k=lfn_call(b,0x7160,0,1,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"C:\\MIXEDC~1\\MIXEDF~2.TXT"));
    strcpy((char *)input,(char *)output); k=lfn_call(b,0x7160,0,2,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"C:\\Mixed Case Directory\\Mixed File Beta.txt"));
    strcpy((char *)input,"C:\\Mixed Case Directory"); k=lfn_call(b,0x71aa,24,0,0,0); CHECK(!(k.flags&1));
    CHECK(fs_rd16(guest+0x90000+23*88+0x43)==0x5000 && guest[0x90000+23*88+0x51]==2);
    k=lfn_call(b,0x71aa,0x218,0,0,0); CHECK(!(k.flags&1) && !strcmp((char *)input,"C:\\Mixed Case Directory"));
    strcpy((char *)input,"X:\\..\\Mixed File Beta.txt"); k=lfn_call(b,0x7160,0,0x8002,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"X:\\Mixed File Beta.txt"));
    k=lfn_call(b,0x7160,0,2,0,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"C:\\Mixed Case Directory\\Mixed File Beta.txt"));
    strcpy((char *)input,"X:\\Sub Folder"); k=lfn_call(b,0x7139,0,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x7147,0,0,24,0x100); CHECK(!(k.flags&1) && !strcmp((char *)input+0x100,"Sub Folder"));
    strcpy((char *)input,"X:\\"); k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"X:\\Sub Folder"); k=lfn_call(b,0x713a,0,0,0,0); CHECK(!(k.flags&1));
    guest[0x92016]=23; k=lfn_call(b,0x71aa,0x118,0,0,0); CHECK((k.flags&1) && k.ax==15);
    guest[0x92016]=2; k=lfn_call(b,0x71aa,0x118,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x71aa,0x218,0,0,0); CHECK((k.flags&1) && k.ax==15);
    strcpy((char *)input,"D:\\"); k=lfn_call(b,0x71aa,25,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"Y:\\Denied Directory"); k=lfn_call(b,0x7139,0,0,0,0); CHECK((k.flags&1) && k.ax==5);
    k=lfn_call(b,0x71aa,0x119,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"Mixed File *"); k=lfn_call(b,0x714e,0,0,0,1); CHECK(!(k.flags&1));
    unsigned handle=k.ax; CHECK(fs_rd32(output+0x20)==3);
    CHECK(!strcmp((char *)output+0x2c,"Mixed File Alpha.txt") && !strcmp((char *)output+0x130,"MIXEDF~1.TXT"));
    k=lfn_call(b,0x714f,(uint16_t)handle,0,0,1); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output+0x2c,"Mixed File Beta.txt"));
    k=lfn_call(b,0x714f,(uint16_t)handle,0,0,1); CHECK((k.flags&1) && k.ax==18);
    k=lfn_call(b,0x71a1,(uint16_t)handle,0,0,0); CHECK(!(k.flags&1));
    k=lfn_call(b,0x71a1,(uint16_t)handle,0,0,0); CHECK((k.flags&1) && k.ax==6);
    strcpy((char *)input,"Sector File.dat"); k=lfn_call(b,0x716c,0x142,0x20,0x10,0); CHECK(!(k.flags&1));
    struct dfv2_call sector={.ax=0x1109,.es=0x9500,.cx=3}; struct dfv2_critical sector_critical={0};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&sector,&sector_critical)==DOS_FILE_DONE && (sector.flags&1) && sector.ax==87);
    CHECK(!fs_rd32(guest+0x95000+0x15));
    if (device.logical) { volume.logical_commit=lfn_unbuffered_commit; lfn_unbuffered_commits=0; }
    memset(input+0x300,0x5a,512); sector=(struct dfv2_call){.ax=0x1109,.es=0x9500,.cx=512};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&sector,&sector_critical)==DOS_FILE_DONE && !(sector.flags&1) && sector.cx==512);
    CHECK(fs_rd32(guest+0x95000+0x15)==512);
    if (device.logical) CHECK(lfn_unbuffered_commits==1);
    CHECK(((struct dfv2_ifs *)b->arg)->request.bypass_vm_cache);
    fs_wr32(guest+0x95000+0x15,0); memset(input+0x300,0,512);
    sector=(struct dfv2_call){.ax=0x1108,.es=0x9500,.cx=512};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&sector,&sector_critical)==DOS_FILE_DONE && !(sector.flags&1) && sector.cx==512);
    CHECK(((struct dfv2_ifs *)b->arg)->request.bypass_vm_cache && input[0x300]==0x5a && input[0x4ff]==0x5a);
    sector=(struct dfv2_call){.ax=0x1106,.es=0x9500};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&sector,&sector_critical)==DOS_FILE_DONE && !(sector.flags&1)); psp[0x18]=255;
    if (device.logical) volume.logical_commit=0;
    strcpy((char *)input,"Sector File.dat"); k=lfn_call(b,0x7141,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"Mixed File *");
    /* Search handles are independent, PSP-owned, and retained until close;
     * exhausting the bank must never invalidate an earlier live handle. */
    uint16_t handles[DFV2_IFS_SEARCHES];
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) {
        k=lfn_call(b,0x714e,0,0,0,0); CHECK(!(k.flags&1)); handles[i]=k.ax;
    }
    k=lfn_call(b,0x714e,0,0,0,0); CHECK((k.flags&1) && k.ax==4);
    fs_wr16(guest+0x92000+DFV2_SDA_PSP,0x2100);
    k=lfn_call(b,0x714f,handles[0],0,0,1); CHECK((k.flags&1) && k.ax==6);
    k=lfn_call(b,0x71a1,handles[0],0,0,0); CHECK((k.flags&1) && k.ax==6);
    fs_wr16(guest+0x92000+DFV2_SDA_PSP,0x2000);
    k=lfn_call(b,0x714f,handles[0],0,0,1); CHECK(!(k.flags&1));
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) { k=lfn_call(b,0x71a1,handles[i],0,0,0); CHECK(!(k.flags&1)); }
    k=lfn_call(b,0x714e,0,0,0,0); CHECK(!(k.flags&1)); handle=k.ax;
    struct dfv2_call ending={.ax=0x1122,.ds=0x2000}; struct dfv2_critical cleanup={0};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&ending,&cleanup)==DOS_FILE_CHAIN);
    k=lfn_call(b,0x71a1,(uint16_t)handle,0,0,0); CHECK((k.flags&1) && k.ax==6);
    strcpy((char *)input,"Mixed File Alpha.txt"); strcpy((char *)output,"Renamed Mixed.txt");
    k=lfn_call(b,0x7156,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"Renamed Mixed.txt");
    struct dfv2_call stamp={.ax=0x7143,.bx=7,.cx=0x645c,.di=0x5d5e,.si=123,.ds=0x9800}; struct dfv2_critical c={0};
    CHECK(b->request(b->arg,DFV2_ROLE_DIRECT,&stamp,&c)==DOS_FILE_DONE && !(stamp.flags&1));
    k=lfn_call(b,0x7143,8,0,0,0); CHECK(!(k.flags&1) && k.cx==0x645c && k.di==0x5d5e && k.si==123);
    k=lfn_call(b,0x7143,0,0,0,0); CHECK(!(k.flags&1) && (k.cx&0x20));
    k=lfn_call(b,0x7141,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"Mixed File Beta.txt"); k=lfn_call(b,0x7141,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"C:\\"); k=lfn_call(b,0x713b,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"C:\\Mixed Case Directory"); k=lfn_call(b,0x713a,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"D:\\Forbidden Long Directory"); k=lfn_call(b,0x7139,0,0,0,0); CHECK((k.flags&1) && k.ax==5);
    k=lfn_call(b,0x716c,0x42,0x20,0x10,0); CHECK((k.flags&1) && k.ax==5);
    struct dfv2_ifs *ifs=b->arg; ifs->write_ready=lfn_admission_error;
    strcpy((char *)input,"C:\\Admission Directory");
    struct dfv2_call admit={.ax=0x7139,.ds=0x9800,.flags=0x203},retry=admit; struct dfv2_critical admission={0};
    CHECK(b->request(b->arg,DFV2_ROLE_DIRECT,&admit,&admission)==DOS_FILE_DONE && (admit.flags&1));
    CHECK(admission.raise && (admission.ax&255)==2); /* preceding request was D: */
    ifs->write_ready=0; retry.retry=1; admission=(struct dfv2_critical){0};
    CHECK(b->request(b->arg,DFV2_ROLE_DIRECT,&retry,&admission)==DOS_FILE_DONE && !(retry.flags&1) && !admission.raise);
    k=lfn_call(b,0x713a,0,0,0,0); CHECK(!(k.flags&1));
    strcpy((char *)input,"C:\\"); k=lfn_call(b,0x71a0,0,4,0,0); CHECK(!(k.flags&1) && k.cx==255 && k.dx==260);
    CHECK(!strcmp((char *)output,"FAT"));
    strcpy((char *)input,"Mixed File Alpha.txt"); k=lfn_call(b,0x71a8,0,0,0x111,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"MIXEDFIL.TXT"));
    /* fx-isoalias: 71A8 returns the same Win98 basis as FAT creation,
     * with embedded dots removed instead of terminating the stem. */
    strcpy((char *)input,"lua-5.4.8-tests"); k=lfn_call(b,0x71a8,0,0,0x111,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"LUA-54.8-T"));
    strcpy((char *)input,"...hidden"); k=lfn_call(b,0x71a8,0,0,0x111,0); CHECK(!(k.flags&1));
    CHECK(!strcmp((char *)output,"HIDDEN"));
    const uint16_t unicode_name[]={'L','o','n','g',' ','R',0xe9,'s','u','m',0xe9,'.','t','x','t',0};
    for (unsigned i=0;i<sizeof(unicode_name)/sizeof(unicode_name[0]);i++) fs_wr16(input+i*2,unicode_name[i]);
    k=lfn_call(b,0x71a8,0,0,0x22,0); CHECK(!(k.flags&1));
    CHECK(fs_rd16(output)=='L' && fs_rd16(output+10)==0xc9 && fs_rd16(output+20)=='T' && !fs_rd16(output+22));
    k=lfn_call(b,0x71a7,0x7b01,0x645c,0x5d5e,0); CHECK(!(k.flags&1));
    memcpy(input,output,8); k=lfn_call(b,0x71a7,0,0,0,0); CHECK(!(k.flags&1) && k.dx==0x5d5e && k.cx==0x645c && k.bx==0x7b00);
    lfn_zone_seconds=3600; k=lfn_call(b,0x71a7,0x6401,0,0x21,0); CHECK(!(k.flags&1));
    CHECK((fs_rd32(output)|(uint64_t)fs_rd32(output+4)<<32)==119600028010000000ULL);
    memcpy(input,output,8); k=lfn_call(b,0x71a7,0,0,0,0); CHECK(!(k.flags&1) && k.dx==0x21 && !k.cx && k.bx==0x6400);
    lfn_zone_seconds=0;
    k=lfn_call(b,0x71a7,1,0,0xf05d,0); CHECK((k.flags&1)); /* 2100 is not a leap year */
    k=lfn_call(b,0x71a7,1,0,0x285d,0); CHECK(!(k.flags&1)); /* 2000 is a leap year */
    memset(input,0,8); k=lfn_call(b,0x71a7,0,0,0,0); CHECK((k.flags&1));
    memset(output,0xcc,318); strcpy((char *)input,"C:\\missing\\file"); k=lfn_call(b,0x7160,0,2,0,0);
    CHECK((k.flags&1) && k.ax==3 && output[0]==0xcc);
    /* A device is a guest SFT, even through a read-only drive spelling.
     * It must never create a native FAT file named NUL.TXT. */
    struct dos_file_far nul=u->layout.nul; u->layout.nul=(struct dos_file_far){0,0x9b00};
    uint8_t *dh=guest+0x9b000; memset(dh,0,18); memset(dh,0xff,4); fs_wr16(dh+4,0x8004); memcpy(dh+10,"NUL     ",8);
    strcpy((char *)input,"D:\\NUL.TXT"); k=lfn_call(b,0x716c,0x42,0,0x10,0); CHECK(!(k.flags&1) && k.cx==1 && k.ax==0);
    CHECK(psp[0x18]==0 && fs_rd16(guest+0x95000+5)==0xc4 && fs_rd16(guest+0x95000+9)==0x9b00);
    struct dfv2_call device_write={.ax=0x1109,.es=0x9500,.cx=3}; struct dfv2_critical device_critical={0};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&device_write,&device_critical)==DOS_FILE_CHAIN);
    fs_wr16(guest+0x95000,0); psp[0x18]=255; /* the guest's ordinary device close */
    struct fat_entry absent; CHECK(vfs_stat(&native_table,"C:\\NUL.TXT",&absent)==-FS_ENOENT);
    fs_wr16(dh+4,0x8804); k=lfn_call(b,0x716c,0x42,0,0x10,0); CHECK((k.flags&1) && k.ax==0x7100 && psp[0x18]==255);
    u->layout.nul=nul;
    lfn_amendment_tests(b);
    lfn_round5_tests(b);
    lfn_copy_tests(b);
    lfn_cp850_tests(b);
    duke1_name_tests(b); /* fx-egavideo round 2 */
    puts("fx-lfn native: PASS create/ordinary I/O/alias collision/find/rename/truename/delete, CDS, metadata, FILETIME, D: and pointers");
}
