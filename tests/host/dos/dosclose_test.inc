/* fx-dosclose: DOS close after a failed lazy write (write-behind, fx-vcache).
 * Included by tests/host/dos_file_api_test.c: the production DOS bridge,
 * unified IFS, VFS, FAT and VCACHE over one shared physical volume; only the
 * block transport is a fixture (its first lazy write fails).
 *
 * MS-DOS frees the JFN before DOS_Close and DOS_Close frees the SFT even when
 * its flush fails (MS-DOS 4.0 HANDLE.ASM $CLOSE, CLOSE.ASM); a buffer write
 * failure is reported once through INT 24h and the buffer is then free
 * (BUF.ASM CHECKFLUSH "Leave buffer marked free (lost)"). The error belongs to
 * the file whose change was lost: an unrelated close on the same volume
 * succeeds.
 *
 * Round 2 (Windows 98 model): the fixture runs with the storage service's
 * write-fault policy. One data sector of the owner never takes a write: the
 * cache records the hard error in FAT[1] (Windows 98 Resource Kit ch. 10,
 * wrkc10_1.htm: the error flag runs ScanDisk with a surface scan at the next
 * start), retries, abandons the sector after its last attempt, and
 * the volume stays writable: delete and rename from DOS and native succeed.
 * On the round 1 sources the same steps leave the volume read-only and the
 * delete/rename checks fail.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned dosclose_open_on(const char *name) {
    /* VFS descriptions are what Win32 DeleteFile/MoveFile check for DOS-held
     * files (posixpath.c px_share_locked); count those naming the file. */
    struct fat_entry e; if (vfs_stat(&native_table,name,&e)) return 0;
    unsigned n=0;
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) {
        const struct vfs_description *d=&space.descriptions[i];
        if (d->refs && d->node && d->node->volume==&volume &&
            d->node->entry.parent==e.parent && d->node->entry.index==e.index) n++;
    }
    return n;
}
static void dosclose_fail_lazy_write(const char *owner) {
    /* The owner's first data sector never takes a write: the lazy writer
     * fails on it at every attempt (the transport's retries are inside). */
    struct cache_completion state; OK(cache_completion(&cache,&device,&state));
    CHECK(!state.error && state.accepted>state.durable);
    struct fat_entry e; OK(vfs_stat(&native_table,owner,&e));
    fail_write_lba=volume.data_sector+(uint64_t)(e.first-2)*volume.spc;
    CHECK(cache_writeback_tick(&cache,fs_now_ms()+600000)==-FS_EIO);
    for (unsigned i=2;i<=4;i++) (void)cache_writeback_tick(&cache,fs_now_ms()+600000u*i);
}
static void dosclose_volume_recorded(void) {
    /* No silent loss, and no revocation: the device keeps no sticky error,
     * the abandoned write stays recorded for its owners, FAT[1] carries the
     * in-use mark and the hard-error bit in both copies (ClnShutBitMask and
     * HrdErrBitMask clear, Microsoft FAT specification; Windows 98 Resource
     * Kit ch. 10 "How Win.com Determines Improper Shutdown" and "Hard Sector
     * Error": ScanDisk with Surface Scan at the next start). The changes
     * made after the loss (delete, rename) are flushed first: they reach the
     * disk, the abandoned sector stays recorded. */
    OK(vfs_flush_drive(&native_table,2));
    struct cache_completion state; OK(cache_completion(&cache,&device,&state));
    CHECK(!state.error && !state.incomplete);
#ifdef CACHE_WRITE_ATTEMPTS
    CHECK(state.fault==-FS_EIO);
#endif
    CHECK(!volume.readonly && !(volume.ro_reasons&FAT_RO_WRITE_ERROR));
    CHECK(!(fs_rd16(disk+512+2)&0xc000) && !(fs_rd16(disk+(1+32)*512+2)&0xc000));
}
static void dosclose_teardown(void) {
    /* The failed device cannot be flushed: forget it before the detach. */
    dos_file_cancel(&bridge); CHECK(!pins);
    vfs_table_destroy(&table); vfs_table_destroy(&native_table);
    cache_invalidate(&cache,&device,true);
    volume.readonly=false; volume.ro_reasons=0; volume.readonly_reason=0;
    (void)vfs_detach(&space,2);
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) CHECK(!space.descriptions[i].refs);
    vfs_destroy(&space); cache_destroy(&cache); CHECK(!fs_host_contig_live);
    fail_write=0; fail_write_lba=UINT64_MAX; setup_write_faults=false;
}
/* Round 2: delete (41h) and rename (56h) of a closed file on the volume
 * that survived the write fault succeed: no handle holds it ("in use",
 * error 5/32) and the volume is not revoked (no INT 24h). */
static void dosclose_mutation_ok(unsigned ax,const char *from,const char *to) {
    path_set(from);
    if (to) strcpy((char *)guest+0x50300,to);
    struct dos_file_frame f=frame(ax); f.dx=0x100; f.cx=0; f.es=0x5000; f.di=0x300;
    unsigned before=callbacks;
    enum dos_file_result r=dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21);
    if (r!=DOS_FILE_DONE || (f.flags&1))
        fprintf(stderr,"fx-dosclose round 2: %04x %s %s ax=%u cf=%u volume %s\n",ax,from,r==DOS_FILE_PENDING ? "raised INT 24h" : "failed",
                f.ax,f.flags&1,volume.readonly ? "read-only" : "writable");
    CHECK(r==DOS_FILE_DONE && !(f.flags&1) && callbacks==before);
}
/* Unrelated closes on the failed volume: no error, no INT 24h. */
static void dosclose_unrelated(unsigned b,unsigned r,unsigned w) {
    unsigned before=callbacks;
    struct dos_file_frame f=frame(0x3e00); f.bx=(uint16_t)b;
    enum dos_file_result result=dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21);
    if (result!=DOS_FILE_DONE || (f.flags&1))
        fprintf(stderr,"fx-dosclose: close of the committed (unrelated) file failed: %s ax=%u, handle %s\n",
                result==DOS_FILE_PENDING ? "INT 24h raised" : "error",f.ax,bridge.process[0].handles[b]==255 ? "released" : "kept");
    CHECK(result==DOS_FILE_DONE && !(f.flags&1) && callbacks==before);
    close_file(r); close_file(w); CHECK(callbacks==before);
    f=h50_fcb(0x10,0x900,0);
    if (f.ax&255) fprintf(stderr,"fx-dosclose: FCB close of the clean file failed: al=%u\n",f.ax&255);
    CHECK(!(f.ax&255) && callbacks==before);
    CHECK(!dosclose_open_on("C:/UNREL.DAT") && !dosclose_open_on("C:/OTHER.DAT"));
}
/* The owner's close: the JFN is already free when INT 24h reports the
 * write fault on C:, with Fail allowed and Retry not (AH 09h, DI 0Ah). */
static void dosclose_owner(unsigned a,unsigned a2) {
    unsigned before=callbacks;
    struct dos_file_frame f=frame(0x3e00); f.bx=(uint16_t)a;
    enum dos_file_result result=dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21);
    if (result!=DOS_FILE_PENDING) fprintf(stderr,"fx-dosclose: owner close returned ax=%u cf=%u\n",f.ax,f.flags&1);
    CHECK(result==DOS_FILE_PENDING && callbacks==before+1);
    if (critical_flags_seen!=0x09 || bridge.process[0].handles[a]!=255)
        fprintf(stderr,"fx-dosclose: owner close INT 24h AH=%02x DI=%02x with the handle %s\n",critical_flags_seen,critical_cause_seen,
                bridge.process[0].handles[a]==255 ? "released" : "still open (file in use)");
    CHECK(critical_flags_seen==0x09 && critical_cause_seen==0x0a && bridge.process[0].handles[a]==255);
    /* A Retry the handler was not offered is Fail: 83, 59h write fault. */
    CHECK(dos_file_complete(&bridge,callback_token,1,&f)==DOS_FILE_DONE && (f.flags&1) && f.ax==83);
    struct dos_file_frame q=frame(0x5900); q.bx=0; q=call(q); CHECK(q.ax==29);
    struct dos_file_far jft=bridge.process[0].jft; CHECK(guest[((uint32_t)jft.seg<<4)+jft.off+a]==255);   /* guest JFT */
    /* The duplicate shares the SFT; the loss was reported once. */
    close_file(a2); CHECK(callbacks==before+1 && !dosclose_open_on("C:/LOST.DAT"));
    /* FCB close of the written FCB file: FCB calls report through AL=FFh and
     * 59h in this bridge (no INT 24h for any FCB error); the same single
     * report, write fault 29, and the FCB's SFT freed. */
    f=h50_fcb(0x10,0x800,0); CHECK((f.ax&255)==255 && callbacks==before+1);
    q=frame(0x5900); q.bx=0; q=call(q); CHECK(q.ax==29);
    f=h50_fcb(0x10,0x800,0); CHECK(!(f.ax&255) && callbacks==before+1);   /* closed: closing again is fine */
}
static void dosclose_bridge_tests(bool owner_first) {
    device.logical=false; setup_write_faults=true; setup(); cache.writer_online=true; critical_close_expected=true;
    struct dos_file_frame f;
    /* Before the failure: OTHER.DAT exists; UNREL.DAT is written and
     * committed (68h), so all of it is durable; both stay open. */
    close_file(create_file("C:/OTHER.DAT"));
    unsigned b=create_file("C:/UNREL.DAT");
    memset(guest+0x50400,0x42,64); f=transfer_file(0x4000,b,64); CHECK(!(f.flags&1) && f.ax==64);
    f=frame(0x6800); f.bx=(uint16_t)b; f=call(f); CHECK(!(f.flags&1));
    f=path_call(0x3d00,"C:/UNREL.DAT"); CHECK(!(f.flags&1)); unsigned r=f.ax;   /* read only */
    f=path_call(0x3d02,"C:/OTHER.DAT"); CHECK(!(f.flags&1)); unsigned w=f.ax;   /* read/write, never written */
    f=frame(0x1a00); f.dx=0x1000; f=call(f); CHECK(!(f.flags&1));
    h50_fcb_name(0x900,"UNREL   DAT",false); f=h50_fcb(0x0f,0x900,0); CHECK(!(f.ax&255));   /* FCB, clean */
    /* After it: LOST.DAT (and its 45h duplicate) and an FCB file written,
     * their bytes still waiting for the lazy writer. */
    unsigned a=create_file("C:/LOST.DAT");
    memset(guest+0x50400,0x41,64); f=transfer_file(0x4000,a,64); CHECK(!(f.flags&1) && f.ax==64);
    f=frame(0x4500); f.bx=(uint16_t)a; f=call(f); CHECK(!(f.flags&1)); unsigned a2=f.ax;
    h50_fcb_name(0x800,"FCBLOST DAT",false); f=h50_fcb(0x16,0x800,0); CHECK(!(f.ax&255));
    memset(guest+0x51000,'F',128); f=h50_fcb(0x15,0x800,0); CHECK(!(f.ax&255));
    dosclose_fail_lazy_write("C:/LOST.DAT");
    if (owner_first) { dosclose_owner(a,a2); dosclose_unrelated(b,r,w); }
    else { dosclose_unrelated(b,r,w); dosclose_owner(a,a2); }
    for (unsigned i=0;i<VFS_HANDLES;i++) CHECK(!table.handles[i]);
    CHECK(!dosclose_open_on("C:/FCBLOST.DAT"));
    /* Nothing holds the files and the volume stays writable: delete and
     * rename of the owner's and of unrelated files, from DOS and native. */
    dosclose_mutation_ok(0x4100,"C:/LOST.DAT",0);
    dosclose_mutation_ok(0x5600,"C:/UNREL.DAT","C:/RENAMED.DAT");
    OK(vfs_rename(&native_table,"C:/OTHER.DAT","C:/OTHER2.DAT"));
    OK(vfs_delete(&native_table,"C:/FCBLOST.DAT"));
    struct fat_entry gone; CHECK(vfs_stat(&native_table,"C:/LOST.DAT",&gone)==-FS_ENOENT);
    OK(vfs_stat(&native_table,"C:/RENAMED.DAT",&gone));
    dosclose_volume_recorded();
    critical_close_expected=false; dosclose_teardown(); device.logical=true;
    printf("PASS fx-dosclose DOS 3Eh/FCB (%s first): owner close retired then reported once (INT 24h write fault, Fail only); ",owner_first ? "owner" : "unrelated");
    puts("unrelated/clean/read-only closes succeed; round 2: volume writable, DOS/native delete and rename succeed, hard error in FAT[1]");
}
/* The unified IFS (2F/1106h close) over the same failed physical volume. */
static struct dfv2_call dosclose_ifs(struct dfv2_backend *back,unsigned ax,unsigned di,unsigned cx,struct dfv2_critical *crit) {
    struct dfv2_call k={.ax=(uint16_t)ax,.es=0x9500,.di=(uint16_t)di,.cx=(uint16_t)cx,.flags=0x202};
    *crit=(struct dfv2_critical){0};
    CHECK(back->request(back->arg,DFV2_ROLE_LOCAL,&k,crit)==DOS_FILE_DONE); return k;
}
static void dosclose_ifs_sft(unsigned di,const char *name) {
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,name);
    uint8_t *sft=guest+0x95000+di; memset(sft,0,59); fs_wr16(sft,1); fs_wr16(sft+2,2); fs_wr16(sft+0x31,0x2000);
}
/* Unrelated IFS closes: the committed file and the clean stamped one. */
static void dosclose_ifs_unrelated(struct dfv2_backend *back,struct dfv2_ifs *ifs) {
    struct dfv2_critical crit;
    struct dfv2_call k=dosclose_ifs(back,0x1106,0x00,0,&crit);
    if (k.flags&1) fprintf(stderr,"fx-dosclose: IFS close of the committed file: ax=%u raise=%u slot %s\n",k.ax,crit.raise,
                           ifs->file[0].used ? "kept" : "released");
    CHECK(!(k.flags&1) && !crit.raise && !ifs->file[0].used && !fs_rd16(guest+0x95000));
    k=dosclose_ifs(back,0x1106,0x80,0,&crit);
    if (k.flags&1) fprintf(stderr,"fx-dosclose: IFS close of the clean stamped file: ax=%u raise=%u\n",k.ax,crit.raise);
    CHECK(!(k.flags&1) && !crit.raise && !ifs->file[2].used && !fs_rd16(guest+0x95080));
}
/* The owner's IFS close: slot and SFT count released, then INT 24h (write
 * fault 29, cause 0Ah, Fail/Abort only; no Retry armed). */
static void dosclose_ifs_owner(struct dfv2_backend *back,struct dfv2_ifs *ifs) {
    struct dfv2_critical crit;
    struct dfv2_call k=dosclose_ifs(back,0x1106,0x40,0,&crit);
    if (!(k.ax==29 && (crit.ax>>8)==0x09 && !ifs->file[1].used))
        fprintf(stderr,"fx-dosclose: IFS owner close ax=%u cf=%u raise=%u AH=%02x DI=%02x slot %s, SFT count %u, retry %s\n",
                k.ax,k.flags&1,crit.raise,crit.ax>>8,crit.di,ifs->file[1].used ? "kept (file in use)" : "released",
                fs_rd16(guest+0x95040),ifs->retry.armed ? "armed" : "not armed");
    CHECK((k.flags&1) && k.ax==29 && crit.raise && (crit.ax>>8)==0x09 && (crit.ax&255)==2 && crit.di==0x0a);
    CHECK(!ifs->file[1].used && !fs_rd16(guest+0x95040) && !ifs->retry.armed);
}
/* The unified IFS bound to drive C: of the fixture volume (u outlives ifs). */
static void dosclose_ifs_bind(struct dos_unified *pu,struct dfv2_ifs *pifs,struct dfv2_backend *pback) {
    memset(pu,0,sizeof(*pu));
    struct dos_unified *up=pu; struct dfv2_layout *l=&up->layout;
    l->cds=(struct dos_file_far){0,0x9000}; l->cds_count=26; l->cds_stride=88;
    l->sda=(struct dos_file_far){0,0x9200}; l->sda_bytes=0x78c;
    l->sft_count=3;
    for (unsigned i=0;i<3;i++) l->slot[i]=(struct dos_file_far){(uint16_t)(0x40*i),0x9500};
    l->field[DFV2_DRIVE]=(struct dos_file_far){0x16,0x9200};
    l->drive_dpb=(struct dos_file_far){0,0x9300}; l->lol=(struct dos_file_far){0,0x9400};
    memset(guest+0x90000,0,88*26); memset(guest+0x92000,0,0x78c); memset(guest+0x93000,0,26*61); guest[0x92016]=2;
    for (unsigned g=0;g<3;g+=2) {
        uint8_t *c=guest+0x90000+88*g;
        c[0]=(uint8_t)('A'+g); c[1]=':'; c[2]='\\'; fs_wr16(c+0x43,0x4000); fs_wr16(c+0x4f,2);
        fs_wr16(c+0x47,g ? 0x8800 : 0x9700);
    }
    memset(guest+0x97000,0,61); guest[0x97017]=0xf0;
    struct dfv2_ifs_host host={.mount=query_mount};
    dfv2_ifs_init(pifs,up,&ops,&host,1,fixture_generation); dfv2_ifs_backend(pifs,pback);
    up->staged=l; CHECK(!pback->prepare(pback->arg,DFV2_EVENT_BIND,0x2000,0));
    pback->commit(pback->arg,DFV2_EVENT_BIND,0x2000); up->staged=0; CHECK(pifs->active);
    uint8_t *dta=guest+0x92000+DFV2_SDA_DTA; fs_wr16(dta,0x400); fs_wr16(dta+2,0x5000);
}
static void dosclose_ifs_tests(bool owner_first) {
    device.logical=false; setup_write_faults=true; setup(); cache.writer_online=true;
    struct dos_unified u; struct dfv2_ifs ifs; struct dfv2_backend back;
    dosclose_ifs_bind(&u,&ifs,&back);
    struct dfv2_critical crit; struct dfv2_call k;
    /* Slot 0: IUNREL.DAT created, written and committed (1107h): durable. */
    dosclose_ifs_sft(0x00,"C:\\IUNREL.DAT");
    k=dosclose_ifs(&back,0x1117,0x00,0,&crit); CHECK(!(k.flags&1));
    memset(guest+0x50400,0x55,64); k=dosclose_ifs(&back,0x1109,0x00,64,&crit); CHECK(!(k.flags&1) && k.cx==64);
    k=dosclose_ifs(&back,0x1107,0x00,0,&crit); CHECK(!(k.flags&1));
    /* Slot 2: the same file opened again, clean; FreeDOS FcbClose stamps its
     * SFT with the entry's own date and time (SFT_FDATE) before closing. */
    dosclose_ifs_sft(0x80,"C:\\IUNREL.DAT");
    k=dosclose_ifs(&back,0x1116,0x80,0,&crit); CHECK(!(k.flags&1));
    fs_wr16(guest+0x95080+5,fs_rd16(guest+0x95080+5)|0x4000);
    /* Slot 1: ILOST.DAT created and written after the commit. */
    dosclose_ifs_sft(0x40,"C:\\ILOST.DAT");
    k=dosclose_ifs(&back,0x1117,0x40,0,&crit); CHECK(!(k.flags&1));
    memset(guest+0x50400,0x4c,64); k=dosclose_ifs(&back,0x1109,0x40,64,&crit); CHECK(!(k.flags&1) && k.cx==64);
    dosclose_fail_lazy_write("C:/ILOST.DAT");
    if (owner_first) { dosclose_ifs_owner(&back,&ifs); dosclose_ifs_unrelated(&back,&ifs); }
    else { dosclose_ifs_unrelated(&back,&ifs); dosclose_ifs_owner(&back,&ifs); }
    for (unsigned i=0;i<VFS_HANDLES;i++) CHECK(!table.handles[i]);
    CHECK(!dosclose_open_on("C:/ILOST.DAT") && !dosclose_open_on("C:/IUNREL.DAT"));
    /* Round 2: delete through the redirector succeeds (volume writable). */
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\ILOST.DAT");
    k=(struct dfv2_call){.ax=0x1113}; CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE);
    if ((k.flags&1) || crit.raise) fprintf(stderr,"fx-dosclose round 2: IFS 1113h delete ax=%u cf=%u raise=%u volume %s\n",
                                           k.ax,k.flags&1,crit.raise,volume.readonly ? "read-only" : "writable");
    CHECK(!(k.flags&1) && !crit.raise);
    OK(vfs_rename(&native_table,"C:/IUNREL.DAT","C:/IREN.DAT"));
    dosclose_volume_recorded();
    back.destroy(back.arg); dosclose_teardown(); device.logical=true;
    printf("PASS fx-dosclose unified IFS 1106h (%s first): owner close releases slot and SFT then reports once (Fail only); ",
           owner_first ? "owner" : "unrelated");
    puts("committed and clean stamped closes succeed; round 2: volume writable, IFS delete and native rename succeed");
}
/* fx-dosclose4: the fx-dosclose QEMU case (run e530d946) through the
 * unified IFS. E: there is a USB stick: removable write-behind is off by
 * default (Windows 98 Resource Kit ch. 26, wrkc26_4.htm: an option to
 * select; fat.c lazy_allowed), so every change publishes durably before the
 * call returns. FreeCOM's TYPE CON >> F00000.TXT (cmd/type.c) appends the
 * line and then "\r\n" with two writes (1109h), then an empty one, to a
 * 104-byte file whose only data sector never takes a write. Each write's
 * durable publication spends the sector's attempts at once and gives it up
 * (design rule 5); the write itself succeeds (the frontier is finished) and
 * COMMAND's close of the redirection (1106h) reports the write fault once:
 * error 29, INT 24h AH=09h (write, Fail only), DI=0Ah (rule 6). Before
 * fx-dosclose4 that close was silent: the description counted the durable
 * change as settled though its publication gave the sector up. */
static void dosclose_ifs_write_through(void) {
    device.logical=false; setup_write_faults=true; setup(); cache.writer_online=true;
    volume.removable_trusted=true;                       /* a removable volume: write-through */
    struct dos_unified u; struct dfv2_ifs ifs; struct dfv2_backend back;
    dosclose_ifs_bind(&u,&ifs,&back);
    struct dfv2_critical crit; struct dfv2_call k;
    /* Slot 0: an unrelated file written and closed before the fault. */
    dosclose_ifs_sft(0x00,"C:\\F00001.TXT");
    k=dosclose_ifs(&back,0x1117,0x00,0,&crit); CHECK(!(k.flags&1));
    memset(guest+0x50400,0x31,104); k=dosclose_ifs(&back,0x1109,0x00,104,&crit); CHECK(!(k.flags&1) && k.cx==104);
    /* Slot 1: F00000.TXT, 104 bytes, closed, then opened again for the append. */
    dosclose_ifs_sft(0x40,"C:\\F00000.TXT");
    k=dosclose_ifs(&back,0x1117,0x40,0,&crit); CHECK(!(k.flags&1));
    memset(guest+0x50400,'C',104); k=dosclose_ifs(&back,0x1109,0x40,104,&crit); CHECK(!(k.flags&1) && k.cx==104);
    k=dosclose_ifs(&back,0x1106,0x40,0,&crit); CHECK(!(k.flags&1) && !crit.raise && !ifs.file[1].used);
    struct cache_completion state; OK(cache_completion(&cache,&device,&state));
    CHECK(!state.error && state.accepted==state.durable && !cache_dirty_bytes(&cache,&device));   /* nothing waits */
    /* COMMAND opens the redirection for writing (1116h, the open mode is
     * the call's stack argument) and seeks to the end. */
    dosclose_ifs_sft(0x40,"C:\\F00000.TXT");
    k=(struct dfv2_call){.ax=0x1116,.es=0x9500,.di=0x40,.arg=0x01,.flags=0x202}; crit=(struct dfv2_critical){0};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE && !(k.flags&1));
    fs_wr32(guest+0x95040+0x15,104);
    struct fat_entry e; OK(vfs_stat(&native_table,"C:/F00000.TXT",&e)); CHECK(e.size==104);
    fail_write_lba=volume.data_sector+(uint64_t)(e.first-2)*volume.spc;
    uint8_t old[512]; memcpy(old,disk+fail_write_lba*512,512);
    struct cache_fault_state st;
    memcpy(guest+0x50400,"lost by the lazy writer",23);
    k=dosclose_ifs(&back,0x1109,0x40,23,&crit);
    if ((k.flags&1) || k.cx!=23 || crit.raise) fprintf(stderr,"fx-dosclose4: 1109h line write ax=%u cf=%u cx=%u raise=%u AH=%02x DI=%02x\n",k.ax,k.flags&1,k.cx,crit.raise,crit.ax>>8,crit.di);
    CHECK(!(k.flags&1) && k.cx==23 && !crit.raise);
    OK(cache_fault_state(&cache,&device,&st));
    if (!(st.faults==CACHE_WRITE_ATTEMPTS && st.lost==1)) fprintf(stderr,"fx-dosclose4: after the line faults=%u lost=%u\n",st.faults,st.lost);
    CHECK(st.faults==CACHE_WRITE_ATTEMPTS && st.lost==1 && st.marked && !st.retrying);
    memcpy(guest+0x50400,"\r\n",2);
    k=dosclose_ifs(&back,0x1109,0x40,2,&crit); CHECK(!(k.flags&1) && k.cx==2 && !crit.raise);
    k=dosclose_ifs(&back,0x1109,0x40,0,&crit); CHECK(!(k.flags&1) && !crit.raise);
    OK(cache_fault_state(&cache,&device,&st));
    CHECK(st.faults==2*CACHE_WRITE_ATTEMPTS && st.lost==2 && !st.retrying && !cache_dirty_bytes(&cache,&device));
    /* No writer pass ran: every attempt was the writes' own; a later pass
     * has nothing left to retry. */
    OK(cache_writeback_tick(&cache,fs_now_ms()+600000));
    OK(cache_fault_state(&cache,&device,&st)); CHECK(st.faults==2*CACHE_WRITE_ATTEMPTS && st.lost==2);
    CHECK(!memcmp(old,disk+fail_write_lba*512,512));     /* the disk kept the old bytes */
    /* The unrelated close stays silent; the owner's reports the loss once. */
    k=dosclose_ifs(&back,0x1106,0x00,0,&crit);
    CHECK(!(k.flags&1) && !crit.raise && !ifs.file[0].used);
    k=dosclose_ifs(&back,0x1106,0x40,0,&crit);
    if (!(k.flags&1)) fprintf(stderr,"fx-dosclose4: IFS owner close after two lost write-through writes: ax=%u cf=0 raise=%u (silent loss)\n",k.ax,crit.raise);
    CHECK((k.flags&1) && k.ax==29 && crit.raise && (crit.ax>>8)==0x09 && (crit.ax&255)==2 && crit.di==0x0a);
    CHECK(!ifs.file[1].used && !fs_rd16(guest+0x95040) && !ifs.retry.armed);
    for (unsigned i=0;i<VFS_HANDLES;i++) CHECK(!table.handles[i]);
    fail_write_lba=UINT64_MAX;
    /* The case's mutate step: delete, rename and a new file on the same stick. */
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,"C:\\F00000.TXT");
    k=(struct dfv2_call){.ax=0x1113}; crit=(struct dfv2_critical){0};
    CHECK(back.request(back.arg,DFV2_ROLE_LOCAL,&k,&crit)==DOS_FILE_DONE);
    if ((k.flags&1) || crit.raise) fprintf(stderr,"fx-dosclose4: 1113h delete after the fault ax=%u cf=%u raise=%u\n",k.ax,k.flags&1,crit.raise);
    CHECK(!(k.flags&1) && !crit.raise);
    OK(vfs_rename(&native_table,"C:/F00001.TXT","C:/KEPT.TXT"));
    dosclose_ifs_sft(0x80,"C:\\AFTER.TXT");
    k=dosclose_ifs(&back,0x1117,0x80,0,&crit); CHECK(!(k.flags&1));
    memcpy(guest+0x50400,"written after the fault\r\n",25);
    k=dosclose_ifs(&back,0x1109,0x80,25,&crit); CHECK(!(k.flags&1) && k.cx==25);
    k=dosclose_ifs(&back,0x1106,0x80,0,&crit);
    if ((k.flags&1) || crit.raise) fprintf(stderr,"fx-dosclose4: close of a file written after the fault ax=%u cf=%u raise=%u\n",k.ax,k.flags&1,crit.raise);
    CHECK(!(k.flags&1) && !crit.raise);
    dosclose_volume_recorded();
    back.destroy(back.arg); dosclose_teardown(); device.logical=true;
    printf("PASS fx-dosclose4 unified IFS write-through removable: FreeCOM's two writes lose the sector twice at once (faults=%u lost=2, writes succeed), ",
           2*CACHE_WRITE_ATTEMPTS);
    puts("owner 1106h close reports write fault 29 once (Fail only), unrelated close silent, delete/rename/new file succeed");
}
static void dosclose_tests(void) {
    dosclose_bridge_tests(false); dosclose_bridge_tests(true); dosclose_ifs_tests(false); dosclose_ifs_tests(true);
    dosclose_ifs_write_through();
}
