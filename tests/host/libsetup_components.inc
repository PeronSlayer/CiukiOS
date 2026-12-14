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
