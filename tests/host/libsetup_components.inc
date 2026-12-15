/* fx-isofix1: production streaming parser with a bounded read-only source.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct { char text[2048]; size_t at; unsigned visits; uint32_t expected; } component_source;
static int component_open(void *ctx,char drive,const char *path,bool write)
{
    (void)ctx; CHECK(drive=='D' && !strcmp(path,ST_MANIFEST) && !write); return 1;
}
static int component_read(void *ctx,int fd,void *out,unsigned cap)
{
    (void)ctx; CHECK(fd==1);
    size_t n=strlen(component_source.text)-component_source.at;
    /* Force fields and boolean literals to cross reader boundaries. */
    if(n>7)n=7; if(n>cap)n=cap;
    memcpy(out,component_source.text+component_source.at,n);component_source.at+=n;return (int)n;
}
static int component_seek(void *ctx,int fd,uint64_t at)
{
    (void)ctx; CHECK(fd==1 && at<=strlen(component_source.text));component_source.at=(size_t)at;return 0;
}
static int component_close(void *ctx,int fd){(void)ctx;CHECK(fd==1);return 0;}
static int component_visit(void *ctx,const struct st_record *f)
{
    (void)ctx;CHECK(f->component==component_source.expected);
    CHECK(f->size==1 && !strcmp(f->path,"/payload"));component_source.visits++;return 0;
}
static void test_component_metadata(void)
{
    static const struct st_platform p={.open=component_open,.read=component_read,.seek=component_seek,.close=component_close};
    static const struct { const char *id,*flag; uint32_t expected; } cases[]={
        {"jitterentropy","true",SETUP_COMP_SYSTEM}, {"lwip","true",SETUP_COMP_SYSTEM},
        {"radeon-firmware","true",SETUP_COMP_SYSTEM}, {"future-system","true",SETUP_COMP_SYSTEM},
        {"dos-reference","false",SETUP_COMP_DOS}, {"system","false",SETUP_COMP_SYSTEM},
        {"future-system","false",0}, {"future-system",NULL,0}, {"system",NULL,SETUP_COMP_SYSTEM},
        {"system","1",0}, {"system","\"true\"",0}, {"system","null",0},
        {"system","true,\"system_component\":false",0},
        {"","true",0},
    };
    for(unsigned layout=0;layout<2;layout++)for(unsigned order=0;order<2;order++)
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++){
        char flag[128]="",fields[256];
        if(cases[i].flag)snprintf(flag,sizeof(flag),",\"system_component\":%s",cases[i].flag);
        if(order)snprintf(fields,sizeof(fields),"\"component\":\"%s\"%s",cases[i].id,flag);
        else if(flag[0])snprintf(fields,sizeof(fields),"%s,\"component\":\"%s\"",flag+1,cases[i].id);
        else snprintf(fields,sizeof(fields),"\"component\":\"%s\"",cases[i].id);
        snprintf(component_source.text,sizeof(component_source.text),
            "{\"schema_version\":1,\"build\":{\"disk_image_sha256\":\"%064u\",\"loader_sha256\":\"%064u\"},"
            "\"boot_image\":{\"iso_path\":\"CIUKBOOT.IMG\",\"bytes\":512,\"boot_options\":\"version=1 setup=1\\n\","
            "\"boot_cfg_template\":\"version=1\\n\",\"boot_cfg_sha256\":\"%064u\",\"image_layout\":%u,\"files\":[{"
            "\"path\":\"/payload\",\"size\":1,\"sha256\":\"%064u\",%s%s}]}}",
            0,0,0,layout,0,fields,layout ? ",\"physical_path\":\"/CiukiOS/System/payload\"" : "");
        component_source.visits=0;component_source.expected=cases[i].expected;
        struct st_manifest m;int e=st_manifest_read(&p,&m,component_visit,NULL,NULL);
        if(cases[i].expected){OK(e);CHECK(component_source.visits==1 && m.image_layout==layout);}
        else CHECK(e==-EINVAL && !component_source.visits);
    }
    puts("PASS libsetup system-component metadata: three dependencies, future id, ordinary DOS, both layouts/orders, malformed/duplicate flags");
    static const char *const indices[]={"0","16383","16384","18446744073709551615","-1","true","\"0\"","0,\"catalogue_index\":0"};
    for(unsigned i=0;i<sizeof(indices)/sizeof(indices[0]);i++) {
        snprintf(component_source.text,sizeof(component_source.text),
            "{\"schema_version\":1,\"build\":{\"disk_image_sha256\":\"%064u\",\"loader_sha256\":\"%064u\"},"
            "\"boot_image\":{\"iso_path\":\"CIUKBOOT.IMG\",\"bytes\":512,\"boot_options\":\"version=1 setup=1\\n\","
            "\"boot_cfg_template\":\"version=1\\n\",\"boot_cfg_sha256\":\"%064u\",\"files\":[]},\"iso_tree\":[{"
            "\"path\":\"COMPONEN/F0000000.BIN\",\"component\":\"soundfont\",\"size\":1,\"sha256\":\"%064u\","
            "\"physical_path\":\"/system/SoundFonts/bank.sf3\",\"catalogue_index\":%s}]}",0,0,0,0,indices[i]);
        struct st_manifest m;int e=st_manifest_read(&p,&m,NULL,NULL,NULL);
        if(i<2){OK(e);CHECK(m.files==1);}else CHECK(e<0);
    }
    puts("PASS libsetup CD-only catalogue indices: bounds, types, overflow and duplicate fields");
}
static void check_system_dependencies(void)
{
    static const char *const paths[]={"system/licenses/jitterentropy-LICENSE.txt","system/licenses/lwip-LICENSE.txt","System/firmware/R100_cp.bin"};
    for(unsigned i=0;i<sizeof(paths)/sizeof(paths[0]);i++){
        char expected[128],data[128];snprintf(expected,sizeof(expected),"/%s",paths[i]);
        const char *path=native_fixture ? st_install_path(1,paths[i]) : paths[i];
        int n=b_read_file(NULL,'E',path,data,sizeof(data));
        CHECK(n==(int)strlen(expected) && !memcmp(data,expected,(size_t)n));
    }
}

/* fx-isofix2 Round 3: execute the real transaction against the production
 * CD writer's inventory, then measure the destination FAT chains. The UI
 * accounting comes from the independently linked Setup size reader. */
static struct {
    uint32_t selected;
    uint64_t bytes, allocated, files, marker_bytes, markers;
} component_copy;
static int installed_component(void *ctx,const struct st_record *f)
{
    (void)ctx;
    if(f->directory || !strcasecmp(f->path,"/system/BOOT.CFG"))return 0;
    const char *path=f->physical_path[0]?f->physical_path:f->path;
    if(*path=='/')path++;
    struct st_info info;
    if(f->catalogue_index!=UINT32_MAX) {
        uint8_t state[2080];
        CHECK(b_read_file(NULL,'E',st_install_path(native_fixture,"System/SFC.CMP"),state,sizeof(state))==sizeof(state));
        CHECK(!!(state[32+f->catalogue_index/8]&(1u<<(f->catalogue_index%8)))==!(component_copy.selected&f->component));
    }
    if(!(component_copy.selected&f->component)) {
        CHECK(s_info(NULL,'E',path,&info)==-ENOENT);return 0;
    }
    OK(s_info(NULL,'E',path,&info));CHECK(info.size==f->size);
    component_copy.bytes+=info.size;component_copy.files++;
    for(uint32_t index=0;;index++) {
        uint64_t lba;int e=s_cluster(NULL,'E',path,index,&lba);
        if(e==-ENOENT)break;
        OK(e);component_copy.allocated+=4096;
    }
    if(!strcasecmp(f->path,"/System/Update/NATIVE.LAY")) {
        component_copy.marker_bytes=f->size;component_copy.markers++;
    }
    return 0;
}
static void test_component_install(void)
{
    char name[1024];snprintf(name,sizeof(name),"%s/component-expect.txt",work);
    FILE *f=fopen(name,"rb");CHECK(f);
    uint64_t bytes[8],allocated[8],files[8];
    for(unsigned i=0;i<8;i++) {
        unsigned long long b,a,n;CHECK(fscanf(f,"%llu %llu %llu",&b,&a,&n)==3);
        bytes[i]=b;allocated[i]=a;files[i]=n;
    }
    unsigned long long default_required,all_required;
    CHECK(fscanf(f,"%llu %llu",&default_required,&all_required)==2);CHECK(!fclose(f));
    for(unsigned run=0;run<10;run++) {
        uint32_t mask=run<8 ? SETUP_COMP_SYSTEM|(1u<<run) : run==8 ? 0x5f : 0xff;
        if(mask&SETUP_COMP_GAMES)mask|=SETUP_COMP_DOS;
        uint64_t expected_bytes=0,expected_alloc=0,expected_files=0;
        for(unsigned i=0;i<8;i++)if(mask&(1u<<i)) {
            expected_bytes+=bytes[i];expected_alloc+=allocated[i];expected_files+=files[i];
        }
        if(run>=8)CHECK(expected_alloc==(run==8?default_required:all_required));
        begin(2097152);
        struct setup_answers a=answers();a.components=mask;
        struct setup_plan plan;OK(setup_txn_prepare(&a,&plan));
        CHECK(!S.m.head.writes && !S.m.vol.writes);
        int e=setup_txn_execute(&plan,&callbacks,NULL);
        if(e){struct setup_error err;setup_txn_last_error(&err);fprintf(stderr,"component mask=%x phase=%u errno=%d path=%s\n",mask,err.phase,err.err,err.path);}
        OK(e);
        memset(&component_copy,0,sizeof(component_copy));component_copy.selected=mask;
        struct st_manifest m;OK(st_manifest_read(&platform,&m,installed_component,NULL,NULL));
        CHECK(component_copy.bytes==expected_bytes && component_copy.files==expected_files);
        CHECK(component_copy.allocated==expected_alloc);
        CHECK(S.completed_bytes+component_copy.marker_bytes==expected_bytes);
        CHECK(S.completed_files+component_copy.markers==expected_files);
        end();
    }
    free(H.log_data);
    puts("PASS component sizes/Space required equal transaction copy bytes, file counts and actual FAT allocation: every component, defaults 0x5f and all 0xff");
}
