/* fx-dosquakeL: real FAT/VFS, guest driver chain, both search ABIs.
 * INT 21h dispatcher/FCB/EXEC coverage lives in h57/devices.asm. GPL-2.0-only. */
static int device_gate_error;
static int device_gate_check(const struct dos_host_gate *g,struct vfs_table *t,const char *p,unsigned rights)
{ (void)g; (void)t; (void)p; CHECK(rights==POLICY_READ); return device_gate_error; }
static struct dfv2_call device_classic(struct dfv2_backend *b,uint16_t ax,const char *name) {
    if (name) strcpy((char *)guest+0x92000+DFV2_SDA_FN1,name);
    fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300); fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
    guest[0x92000+DFV2_SDA_ATTR]=0;
    struct dfv2_call k={.ax=ax}; struct dfv2_critical critical={0};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE && !critical.raise);
    return k;
}
static void device_paths_tests(struct dfv2_backend *b,struct dos_unified *u) {
    struct dfv2_ifs *ifs=b->arg; unsigned country=ifs->ops.country;
    struct dos_file_far saved_nul=u->layout.nul;
    uint8_t saved_headers[90]; memcpy(saved_headers,guest+0x9b000,sizeof(saved_headers));
    static const char *const devices[]={"NUL","CON","CIUKDEV",("\x90\x90\x90\x90" "DEVX"),"BLOCK"};
    for (unsigned i=0;i<5;i++) {
        uint8_t *h=guest+0x9b000+18*i; memset(h,0,18); memset(h+10,' ',8);
        fs_wr16(h,i==4?0xffff:18*(i+1)); fs_wr16(h+2,i==4?0xffff:0x9b00);
        fs_wr16(h+4,i==4?0:0x8004); memcpy(h+10,devices[i],strlen(devices[i]));
    }
    u->layout.nul=(struct dos_file_far){0,0x9b00};
    static const char *const dirs[]={"C:/DIR","C:/CiukiOS","C:/CiukiOS/System","C:/CiukiOS/System/Compat",
        "C:/CiukiOS/System/Compat/Windows"};
    for (unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=vfs_mkdir(&native_table,dirs[i],0); CHECK(!e || e==-FS_EEXIST); }
    for (unsigned layout=0;layout<2;layout++) {
        struct nl_namespace views; nl_namespace_init(&views,1);
        if (layout) { OK(nl_namespace_defaults(&views)); OK(native_layout_bind(&space,2,&views)); }
        for (unsigned page=0;page<2;page++) for (unsigned d=0;d<4;d++) {
            ifs->ops.country=page?39:1;
            char name[96]; snprintf(name,sizeof(name),"C:\\%s\\%s.txt",layout?"Windows":"DIR",devices[d]);
            struct dfv2_call k=device_classic(b,0x111b,name);
            CHECK(!(k.flags&1) && guest[0x98320]==0x40 && fs_rd16(guest+0x9832d)!=0);
            CHECK(!memcmp(guest+0x98315,devices[d],strlen(devices[d])) && !fs_rd32(guest+0x98331));
            uint8_t copied[53]; memcpy(copied,guest+0x98300,sizeof(copied));
            k=device_classic(b,0x111c,0); CHECK((k.flags&1) && k.ax==18);
            memcpy(guest+0x98300,copied,sizeof(copied)); k=device_classic(b,0x111c,0);
            CHECK((k.flags&1) && k.ax==18);
            strcpy((char *)guest+0x98000,name);
            k=lfn_call(b,0x714e,0,0,0,1); CHECK(!(k.flags&1)); unsigned handle=k.ax;
            CHECK(fs_rd32(guest+0x99000)==0x40 && !strcmp((char *)guest+0x9902c,devices[d]));
            CHECK(!fs_rd32(guest+0x99020) && fs_rd32(guest+0x99014)!=0);
            /* Interleaved classic find must not retire an LFN device handle. */
            CHECK(!(device_classic(b,0x111b,name).flags&1));
            for (unsigned n=0;n<2;n++) { k=lfn_call(b,0x714f,(uint16_t)handle,0,0,1); CHECK((k.flags&1) && k.ax==18); }
            k=lfn_call(b,0x71a1,(uint16_t)handle,0,0,0); CHECK(!(k.flags&1));
            k=lfn_call(b,0x714f,(uint16_t)handle,0,0,1); CHECK((k.flags&1) && k.ax==6);
            strcpy((char *)guest+0x98000,name); k=lfn_call(b,0x716c,0x42,0,0x12,0);
            CHECK(!(k.flags&1) && k.cx==1 && (fs_rd16(guest+0x95005)&0x80));
            /* Ordinary guest device close owns this SFT, not the IFS. */
            fs_wr16(guest+0x95000,0); guest[0x20018+k.ax]=255;
            char native[96]; snprintf(native,sizeof(native),"C:\\%s\\%s.txt",layout?"Windows":"DIR",d==3?"ÉÉÉÉDEVX":devices[d]);
            struct fat_entry absent; CHECK(vfs_stat(&native_table,native,&absent)==-FS_ENOENT);
        }
        static const char *const bad[]={"C:\\MISSING\\NUL","C:\\DIR\\NUL*","C:\\DIR\\NULMOREXX",
            "C:\\DIR\\COM4","C:\\DIR\\BLOCK"};
        for (unsigned i=0;i<5;i++) {
            struct dfv2_call k=device_classic(b,0x111b,bad[i]); CHECK((k.flags&1) && k.ax==(i?18:3));
            strcpy((char *)guest+0x98000,bad[i]); k=lfn_call(b,0x714e,0,0,0,1);
            CHECK((k.flags&1) && k.ax==(i?18:3));
        }
        strcpy((char *)guest+0x98000,"C:\\MISSING\\NUL");
        struct dfv2_call k=lfn_call(b,0x716c,0x42,0,1,0); CHECK(!(k.flags&1));
        fs_wr16(guest+0x95000,0); guest[0x20018+k.ax]=255;
        const struct dos_host_gate *saved_gate=ifs->view[2].gate;
        struct dos_host_gate gate={.check=device_gate_check}; ifs->view[2].gate=&gate; device_gate_error=-FS_EACCES;
        k=device_classic(b,0x111b,"C:\\DIR\\NUL"); CHECK((k.flags&1) && k.ax==5);
        strcpy((char *)guest+0x98000,"C:\\DIR\\NUL");
        k=lfn_call(b,0x714e,0,0,0,1); CHECK((k.flags&1) && k.ax==5);
        k=lfn_call(b,0x716c,0x42,0,1,0); CHECK((k.flags&1) && k.ax==5);
        ifs->view[2].gate=saved_gate;
        if (layout) native_layout_unbind(&space);
        nl_namespace_free(&views);
    }
    u->layout.nul=saved_nul; ifs->ops.country=country;
    memcpy(guest+0x9b000,saved_headers,sizeof(saved_headers));
    puts("PASS fx-dosquakeL devices: layout 0/1 CP437/850, classic/LFN find/next/close, timestamps, installed/custom/block names, wildcards, missing/denied parents, LFN open, no FAT device objects");
}
