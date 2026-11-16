/* fx-layoutfind: INT 21h 4Eh/4Fh's production IFS redirector requests on
 * layout 1, real FAT entries, guest SDB/DTA and retained cursors. */
static unsigned layout_ifs_search(struct dfv2_backend *b,const char *pattern,uint8_t mask,
                                 char names[64][13],uint8_t attrs[64])
{
    fs_wr16(guest+0x92000+DFV2_SDA_DTA,0x300);
    fs_wr16(guest+0x92000+DFV2_SDA_DTA+2,0x9800);
    strcpy((char *)guest+0x92000+DFV2_SDA_FN1,pattern);
    guest[0x92000+DFV2_SDA_ATTR]=mask;
    struct dfv2_call k={.ax=0x111b}; struct dfv2_critical c={0}; unsigned count=0;
    for(;;) {
        CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && !c.raise);
        if(k.flags&1) { CHECK(k.ax==18); break; }
        CHECK(count<64); cp850_dta_leaf(names[count],guest+0x98315); attrs[count]=guest[0x98320];
        for(unsigned i=0;i<count;i++) CHECK(strcmp(names[count],names[i]));
        if(!strcmp(names[count],"SHADOW.EXE")) CHECK(fs_rd32(guest+0x98331)==4);
        count++; k=(struct dfv2_call){.ax=0x111c};
    }
    /* End of enumeration remains exhausted, including after virtual entries. */
    k=(struct dfv2_call){.ax=0x111c};
    CHECK(b->request(b->arg,DFV2_ROLE_LOCAL,&k,&c)==DOS_FILE_DONE && (k.flags&1) && k.ax==18);
    return count;
}
static unsigned layout_listed(char names[64][13],unsigned n,const char *name)
{ unsigned count=0; for(unsigned i=0;i<n;i++) count+=!strcmp(names[i],name); return count; }
/* DELTREE/XCOPY-style consumers of the real 4Eh/4Fh redirector results.
 * They have no link bit: safe recursion depends on enumeration policy. */
static unsigned layout_walk(struct dfv2_backend *b,const char *source,const char *dest,unsigned depth)
{
    CHECK(depth<8);
    char pattern[256],names[64][13]; uint8_t attrs[64];
    CHECK(snprintf(pattern,sizeof(pattern),"%s\\*.*",source)<(int)sizeof(pattern));
    unsigned n=layout_ifs_search(b,pattern,FAT_ATTR_DIR,names,attrs),files=0;
    for(unsigned i=0;i<n;i++) {
        if(!strcmp(names[i],".") || !strcmp(names[i],"..")) continue;
        char from[256],to[256];
        CHECK(snprintf(from,sizeof(from),"%s\\%s",source,names[i])<(int)sizeof(from));
        if(dest) CHECK(snprintf(to,sizeof(to),"%s\\%s",dest,names[i])<(int)sizeof(to));
        if(attrs[i]&FAT_ATTR_DIR) {
            if(dest) OK(vfs_mkdir(&native_table,to,0));
            files+=layout_walk(b,from,dest?to:0,depth+1);
            if(!dest) OK(vfs_rmdir(&native_table,from));
        } else {
            if(dest) {
                int in=vfs_open(&native_table,from,VFS_READ,VFS_DENY_NONE,0); CHECK(in>=0);
                int out=vfs_open(&native_table,to,VFS_CREATE|VFS_WRITE,VFS_DENY_NONE,0); CHECK(out>=0);
                char data[64]; size_t got,written;
                do {
                    OK(vfs_read(&native_table,in,data,sizeof(data),&got));
                    OK(vfs_write(&native_table,out,data,got,&written)); CHECK(written==got);
                } while(got);
                OK(vfs_close(&native_table,in)); OK(vfs_close(&native_table,out));
            } else OK(vfs_delete(&native_table,from));
            files++;
        }
    }
    return files;
}
static void layout_ifs_tests(struct dfv2_backend *b)
{
    static const char *const dirs[]={"C:/Programs","C:/Programs/Physical","C:/CiukiOS","C:/CiukiOS/System",
        "C:/CiukiOS/System/Applications","C:/CiukiOS/System/Applications/terminal","C:/CiukiOS/System/Compat",
        "C:/CiukiOS/System/Compat/Windows","C:/CiukiOS/Shared","C:/CiukiOS/Shared/Desktop",
        "C:/CiukiOS/Shared/Start Menu","C:/CiukiOS/Shared/Start Menu/Programs","C:/CiukiOS/Shared/Documents",
        "C:/CiukiOS/System/Compat/Windows/TEMP","C:/System","C:/System/Update"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) {
        int e=vfs_mkdir(&native_table,dirs[i],0); CHECK(!e || e==-FS_EEXIST);
    }
    lfn_native_file("C:/CiukiOS/System/Applications/tool.exe","tool");
    lfn_native_file("C:/CiukiOS/System/Applications/shadow.exe","view");
    lfn_native_file("C:/Programs/shadow.exe","physical bytes");
    lfn_native_file("C:/CiukiOS/System/Applications/Long apple.exe","first alias");
    lfn_native_file("C:/CiukiOS/System/Applications/Long app.exe","second alias");
    lfn_native_file("C:/CiukiOS/System/Applications/hidden.exe","hidden");
    OK(vfs_attrib(&native_table,"C:/CiukiOS/System/Applications/hidden.exe",FAT_ATTR_HIDDEN|FAT_ATTR_ARCHIVE));
    lfn_native_file("C:/CiukiOS/Shared/Start Menu/Programs/launch.lnk","shortcut");
    struct fat_entry long_entry; OK(vfs_stat(&native_table,"C:/CiukiOS/System/Applications/Long app.exe",&long_entry));
    CHECK(!strcmp(long_entry.alias,"LONGAP~2.EXE"));
    struct nl_namespace views; nl_namespace_init(&views,1); OK(nl_namespace_defaults(&views));
    static const char *const sources[]={"/PROGRA~1","/Programs/tool.exe","/Programs/terminal","/Programs/shadow.exe",
        "/Programs/Long app.exe","/Program Files/Long app.exe","/Programs/gone.exe","/Programs/broken.exe","/Programs/hidden.exe",
        "/Programs/Command Link.exe","/Programs/shared"};
    static const char *const targets[]={"/Programs","/CiukiOS/System/Applications/tool.exe","/CiukiOS/System/Applications/terminal",
        "/CiukiOS/System/Applications/shadow.exe","/CiukiOS/System/Applications/Long app.exe",
        "/CiukiOS/System/Applications/Long app.exe","/CiukiOS/System/Applications/gone.exe",
        "/CiukiOS/System/Applications/tool.exe/child","/CiukiOS/System/Applications/hidden.exe",
        "/CiukiOS/System/Applications/tool.exe","/CiukiOS/Shared/Desktop"};
    for(unsigned i=0;i<sizeof(sources)/sizeof(*sources);i++)
        OK(nl_namespace_add(&views,sources[i],targets[i],NL_NS_MACHINE,0,0,false));
    OK(native_layout_bind(&space,2,&views));
    char names[64][13]; uint8_t attrs[64];
    const char *patterns[]={"C:\\Program Files\\*.*","C:\\PROGRA~1\\*.*","C:\\Programs\\*.*"};
    for(unsigned page=0;page<2;page++) {
        struct dfv2_ifs *ifs=b->arg; unsigned country=ifs->ops.country; ifs->ops.country=page?39:1;
        for(unsigned i=0;i<3;i++) {
            unsigned n=layout_ifs_search(b,patterns[i],FAT_ATTR_DIR,names,attrs);
            CHECK(layout_listed(names,n,"PHYSICAL")==1 && layout_listed(names,n,"TERMINAL")==1);
            CHECK(layout_listed(names,n,"TOOL.EXE")==1 && layout_listed(names,n,"SHADOW.EXE")==1);
            CHECK(layout_listed(names,n,"LONGAP~2.EXE")==1 && !layout_listed(names,n,"LONGAP~1.EXE"));
            CHECK(!layout_listed(names,n,"HIDDEN.EXE") && !layout_listed(names,n,"GONE.EXE") && !layout_listed(names,n,"BROKEN.EXE"));
            CHECK(!layout_listed(names,n,"SHARED")); /* a program-tree spelling cannot reclassify data */
            for(unsigned j=0;j<n;j++) if(!strcmp(names[j],"TERMINAL")) CHECK(attrs[j]&FAT_ATTR_DIR);
        }
        unsigned n=layout_ifs_search(b,"C:\\Programs\\*.EXE",0,names,attrs);
        CHECK(n==4 && layout_listed(names,n,"COMMAN~1.EXE")==1 && !layout_listed(names,n,"TERMINAL"));
        n=layout_ifs_search(b,"C:\\Programs\\LONGAP~2.EXE",0,names,attrs);
        CHECK(n==1 && !strcmp(names[0],long_entry.alias));
        n=layout_ifs_search(b,"C:\\Programs\\HIDDEN.EXE",FAT_ATTR_HIDDEN,names,attrs);
        CHECK(n==1 && (attrs[0]&FAT_ATTR_HIDDEN));
        CHECK(!layout_ifs_search(b,"C:\\Programs\\*.*",FAT_ATTR_VOLUME,names,attrs));
        n=layout_ifs_search(b,"C:\\Windows\\*.*",FAT_ATTR_DIR,names,attrs);
        CHECK(!layout_listed(names,n,"DESKTOP") && !layout_listed(names,n,"STARTM~1") && !layout_listed(names,n,"TEMP"));
        n=layout_ifs_search(b,"C:\\Windows\\DESKTOP",FAT_ATTR_DIR,names,attrs);
        CHECK(n==1 && !strcmp(names[0],"DESKTOP"));
        n=layout_ifs_search(b,"C:\\Windows\\TEMP",FAT_ATTR_DIR,names,attrs);
        CHECK(n==1 && !strcmp(names[0],"TEMP"));
        n=layout_ifs_search(b,"C:\\Windows\\Start Menu\\Programs\\*.LNK",0,names,attrs);
        CHECK(n==1 && !strcmp(names[0],"LAUNCH.LNK"));
        n=layout_ifs_search(b,"C:\\System\\*.*",FAT_ATTR_DIR,names,attrs);
        CHECK(layout_listed(names,n,"UPDATE")==1);
        n=layout_ifs_search(b,"C:\\*.*",FAT_ATTR_DIR,names,attrs);
        CHECK(layout_listed(names,n,"WINDOWS")==1 && layout_listed(names,n,"PROGRA~1")==1 && !layout_listed(names,n,"SYSTEM"));
        CHECK(!layout_listed(names,n,"DOCUME~1"));
        n=layout_ifs_search(b,"C:\\DOCUME~1",FAT_ATTR_DIR,names,attrs);
        CHECK(n==1 && !strcmp(names[0],"DOCUME~1"));
        ifs->ops.country=country;
    }
    OK(vfs_mkdir(&native_table,"C:\\Documents\\Inner",0));
    OK(vfs_mkdir(&native_table,"C:\\CopiedDocs",0));
    lfn_native_file("C:\\Documents\\ordinary.txt","ordinary document");
    lfn_native_file("C:\\Documents\\Inner\\nested.txt","nested document");
    lfn_native_file("C:/CiukiOS/Shared/Desktop/keep.txt","shared desktop sentinel");
    CHECK(layout_walk(b,"C:\\Documents","C:\\CopiedDocs",0)==2);
    struct fat_entry check;
    OK(vfs_stat(&native_table,"C:\\CopiedDocs\\Inner\\nested.txt",&check)); CHECK(check.size==15);
    CHECK(vfs_stat(&native_table,"C:\\CopiedDocs\\Desktop",&check)==-FS_ENOENT);
    CHECK(layout_walk(b,"C:\\Documents",0,0)==2);
    CHECK(vfs_stat(&native_table,"C:\\Documents\\ordinary.txt",&check)==-FS_ENOENT);
    CHECK(vfs_stat(&native_table,"C:\\Documents\\Inner",&check)==-FS_ENOENT);
    OK(vfs_stat(&native_table,"C:/CiukiOS/Shared/Desktop/keep.txt",&check)); CHECK(check.size==23);
    unsigned n=layout_ifs_search(b,"C:\\Documents\\Desktop",FAT_ATTR_DIR,names,attrs);
    CHECK(n==1 && !strcmp(names[0],"DESKTOP"));
    native_layout_unbind(&space); nl_namespace_free(&views);
    puts("PASS layout-1 DOS view policy: machine folders listed; recursive copy/delete of Documents preserve shared Desktop");
    puts("PASS layout-1 DOS IFS FindFirst/Next: CP437/850, nested files/directories, actual ~2 aliases, shadow metadata, missing targets, masks, root/pinned deduplication");
}
