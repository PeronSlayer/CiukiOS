/* Amendment 1: identical observable packets through both production adapters.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct dfv2_call control_call(struct dfv2_backend *back,struct dfv2_call k,bool chain) {
    if (back) {
        struct dfv2_critical crit={0};
        CHECK(back->request(back->arg,DFV2_ROLE_DIRECT,&k,&crit)==(chain ? DOS_FILE_CHAIN : DOS_FILE_DONE));
        CHECK(!crit.raise);
    } else {
        struct dos_file_frame f=frame(k.ax);
        f.bx=k.bx; f.cx=k.cx; f.dx=k.dx; f.ds=k.ds; f.es=k.es; f.di=k.di; f.flags=k.flags;
        CHECK(dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21)==(chain ? DOS_FILE_CHAIN : DOS_FILE_DONE));
        k.ax=f.ax; k.bx=f.bx; k.cx=f.cx; k.dx=f.dx; k.ds=f.ds; k.es=f.es; k.di=f.di; k.flags=f.flags;
        CHECK(!pins);
    }
    return k;
}
static void drive_control_tests(struct dfv2_backend *back) {
    uint8_t *packet=guest+0x50400;
    static const uint16_t minors[]={0x60,0x66,0x67,0x46,0x48,0x68,0x4a,0x4b,0x6a,0x6b,0x41,0x61};
    for (unsigned drive=3;drive<=4;drive++) {
        uint8_t id[25];
        for (unsigned i=0;i<sizeof(minors)/sizeof(minors[0]);i++) {
            unsigned minor=minors[i]; memset(packet,0xa5,96); packet[0]=packet[1]=0;
            struct dfv2_call k={.ax=0x440d,.bx=(uint16_t)drive,.cx=(uint16_t)(0x800|minor),
                .ds=0x5000,.dx=0x400,.flags=0x203};
            if (minor==0x4b || minor==0x6b) k.bx=(uint16_t)(drive<<8);
            unsigned before=writes;
            k=control_call(back,k,false); CHECK(writes==before);
            if (minor==0x60) {
                CHECK(!(k.flags&1) && packet[1]==5 && fs_rd16(packet+2)==1);
                CHECK(!memcmp(packet+7,disk+11,25) && packet[32]==0xa5);
                CHECK(fs_rd16(packet+7)==512 && packet[9]==volume.spc && packet[17]==0xf8);
                CHECK(packet[6]==0); /* ordinary fixed media */
            } else if (minor==0x66) {
                CHECK(!(k.flags&1) && fs_rd16(packet)==0 && fs_rd32(packet+2)==volume.volume_serial);
                CHECK(!memcmp(packet+17,"FAT16   ",8) && packet[25]==0xa5);
                CHECK(!memcmp(packet+6,disk+43,11)); memcpy(id,packet,25);
            } else if (minor==0x67) CHECK(!(k.flags&1) && packet[0]==0 && packet[1]==1 && packet[2]==0xa5);
            else {
                CHECK((k.flags&1) && k.ax==((minor==0x48 || minor==0x68) ? 1 : 5));
                CHECK(packet[0]==0 && packet[1]==0 && packet[2]==0xa5 && packet[95]==0xa5);
            }
        }
        /* AH=69h takes info level zero in BH. The DS:DX destination is
         * output-only, including its first word (Descent II call shape). */
        memset(packet,0xa5,26);
        struct dfv2_call k={.ax=0x440d,.bx=(uint16_t)drive,.cx=0x866,.ds=0x5000,.dx=0x400,.flags=0x203};
        k=control_call(back,k,false);
        CHECK((k.flags&1) && k.ax==87 && packet[0]==0xa5 && packet[25]==0xa5);
        k.ax=0x6900; k.cx=0xbeef;
        k=control_call(back,k,false);
        CHECK(!(k.flags&1) && k.cx==0xbeef && !memcmp(packet,id,25) && packet[25]==0xa5);
        unsigned before=writes; packet[2]^=1; uint8_t saved[25]; memcpy(saved,packet,25);
        k.ax=0x6901; k.flags=0x202; k=control_call(back,k,false);
        CHECK((k.flags&1) && k.ax==5 && writes==before && !memcmp(saved,packet,25));
        k.ax=0x6900; k.bx|=0x100; k=control_call(back,k,false); CHECK((k.flags&1) && k.ax==1);
        k.bx=(uint16_t)drive; k.ax=0x6902; k=control_call(back,k,false); CHECK((k.flags&1) && k.ax==1);
        for (unsigned i=0;i<3;i++) {
            k=(struct dfv2_call){.ax=0x4411,.bx=(uint16_t)drive,.cx=(uint16_t)(0x860+ (i==1 ? 6 : i==2 ? 7 : 0)),.flags=0x203};
            k=control_call(back,k,false); CHECK(!(k.flags&1));
        }
        /* Segment wrapping and read-only guest storage fail before any I/O. */
        unsigned before_read=reads;
        k=(struct dfv2_call){.ax=0x440d,.bx=(uint16_t)drive,.cx=0x860,.ds=0x5000,.dx=0xfff0,.flags=0x202};
        k=control_call(back,k,false); CHECK((k.flags&1) && reads==before_read && writes==before);
        k=(struct dfv2_call){.ax=0x6900,.bx=(uint16_t)drive,.ds=0xf000,.flags=0x202};
        k=control_call(back,k,false); CHECK((k.flags&1) && reads==before_read);
        memset(packet,0,96); packet[0]=2;
        k=(struct dfv2_call){.ax=0x440d,.bx=(uint16_t)drive,.cx=0x860,.ds=0x5000,.dx=0x400,.flags=0x202};
        k=control_call(back,k,false); CHECK((k.flags&1) && k.ax==87 && reads==before_read && packet[0]==2);
        k.cx=0x4860; packet[0]=0; k.ax=0x440d; k=control_call(back,k,false); CHECK((k.flags&1) && k.ax==1);
    }
    /* Default drive (BL=0) and explicit C: identify the same volume. */
    memset(packet,0xa5,26);
    struct dfv2_call k={.ax=0x6900,.ds=0x5000,.dx=0x400}; k=control_call(back,k,false);
    CHECK(!(k.flags&1) && fs_rd16(packet)==0 && fs_rd32(packet+2)==volume.volume_serial && packet[25]==0xa5);
    uint8_t default_id[26]; memcpy(default_id,packet,sizeof(default_id));
    unsigned before=writes;
    k.ax=0x6901; k=control_call(back,k,false);
    CHECK((k.flags&1) && k.ax==5 && writes==before && !memcmp(packet,default_id,sizeof(default_id)));
    /* Every new family on A: passes unchanged to the real guest driver. */
    for (unsigned i=0;i<sizeof(minors)/sizeof(minors[0])+3;i++) {
        unsigned minor=i<sizeof(minors)/sizeof(minors[0]) ? minors[i] : 0;
        k=(struct dfv2_call){.ax=i<sizeof(minors)/sizeof(minors[0]) ? 0x440d : i==12 ? 0x6900 : i==13 ? 0x6901 : 0x4411,
            .bx=1,.cx=(uint16_t)(0x800|minor),.ds=0x5000,.dx=0x400,.flags=0x203};
        if (minor==0x4b || minor==0x6b) k.bx=0x100;
        memset(packet,0xa5,26); uint8_t saved[26]; memcpy(saved,packet,sizeof(saved));
        struct dfv2_call original=k; k=control_call(back,k,true);
        CHECK(!memcmp(&k,&original,sizeof(k)) && !memcmp(packet,saved,sizeof(saved)));
    }
    /* Only the live unified IFS claims LFN; the retired v1 bridge chains. */
    strcpy((char *)packet,"C:\\");
    k=(struct dfv2_call){.ax=0x71a0,.ds=0x5000,.dx=0x400,.es=0x5000,.di=0x500,.cx=32,.flags=0x203};
    struct dfv2_call original=k; k=control_call(back,k,!back);
    if (back) CHECK(!(k.flags&1) && k.cx==255 && k.dx==260 && !strcmp((char *)guest+0x50500,"FAT"));
    else CHECK(!memcmp(&k,&original,sizeof(k)));
    /* A privileged native label change is visible through both aliases and
     * both media-ID APIs. Removing the label returns the DOS placeholder. */
    for (unsigned empty=0;empty<2;empty++) {
        uint32_t turn=0; vfs_lock(&space,1u<<2);
        OK(vfs_turn_take_locked(&space,1u<<2,&turn));
        OK(vfs_fat_transaction_locked(&space,&volume,(struct fat_transaction_args){
            .op=FAT_TX_SET_LABEL,.name=empty ? "           " : "NEW LABEL  "}));
        vfs_turn_drop_locked(&space,turn); vfs_unlock(&space);
        for (unsigned drive=3;drive<=4;drive++) for (unsigned ioctl=0;ioctl<2;ioctl++) {
            memset(packet,0,25);
            k=(struct dfv2_call){.ax=ioctl ? 0x440d : 0x6900,.bx=(uint16_t)drive,.cx=0x866,.ds=0x5000,.dx=0x400};
            k=control_call(back,k,false);
            CHECK(!(k.flags&1) && !memcmp(packet+6,empty ? "NO NAME    " : "NEW LABEL  ",11));
        }
    }
    /* AH=69h returns errors directly and must never enter INT 24h. */
    unsigned before_callbacks=callbacks;
    if (back) ((struct dfv2_ifs *)back->arg)->view[2].generation^=1;
    else bridge.view[2].generation^=1;
    memset(packet,0,25);
    k=(struct dfv2_call){.ax=0x6900,.bx=3,.ds=0x5000,.dx=0x400}; k=control_call(back,k,false);
    CHECK((k.flags&1) && k.ax==21 && callbacks==before_callbacks && !packet[2]);
    if (back) ((struct dfv2_ifs *)back->arg)->view[2].generation^=1;
    else bridge.view[2].generation^=1;
    puts(back ? "fx-dosdrive amendment 1: PASS unified IFS packets, controls, floppy/LFN chaining" :
                "fx-dosdrive amendment 1: PASS file API packets, controls, floppy/LFN chaining");
}
