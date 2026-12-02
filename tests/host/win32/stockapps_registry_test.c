/* Exercise the native REGEDIT command against the production SYSTEM broker
 * and query it with production ADVAPI32. Only kernel identity/I/O are fakes.
 * SPDX-License-Identifier: MIT */
#define main checker_unused_main
#define reg_registry_rpc checker_unused_rpc
#include "../security/registry_checker_test.c"
#undef main
#undef reg_registry_rpc
#include "../../../apps/regedit/regedit.h"
#include <assert.h>
static struct reg_remote api={.fd=-1};
int reg_registry_rpc(struct reg_remote *r,unsigned op,const void *in,size_t n,void *out,size_t cap,size_t *used)
{
    if(r->fd<0){unsigned fd;int e=rb_connect(&broker,(uintptr_t)client+1,&fd);if(e)return reg_fail(-e);r->fd=(int)fd;checker_connections++;}
    int e=rb_exchange(&broker,(unsigned)r->fd,op,in,n,out,cap,used);
    return e?reg_fail(-e):0;
}
uint32_t w32r_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ size_t got=0;int e=reg_remote_win32(&api,in,n,out,cap,&got);*used=(uint32_t)got;return e?31:0; }
int w32_exit_takeover(void){return 0;}
void w32r_pause(void){}
void w32_registry_forget(uint32_t key){(void)key;}
extern int32_t RegOpenKeyA(uint32_t,const char *,uint32_t *);
extern int32_t RegQueryValueExA(uint32_t,const char *,void *,uint32_t *,void *,uint32_t *);
extern int32_t RegCloseKey(uint32_t);
static int command(int argc,char **argv)
{ struct re_cmd c;assert(!re_cmd_parse(argc,argv,&c)&&c.windows_mode);return re_cmd_run(&c,NULL); }
static int query(uint32_t root_key,const char *name,char *value)
{
    uint32_t h,type=0,n=128;int e=RegOpenKeyA(root_key,"Software\\StockApps",&h);
    if(e)return e;
    e=RegQueryValueExA(h,name,NULL,&type,value,&n);assert(!RegCloseKey(h));
    if(!e)assert(type==1&&n&&value[n-1]==0);return e;
}
int main(int argc,char **argv)
{
    assert(argc==2);root=argv[1];tree();
    for(int i=0;i<PEERS;i++) {
        peers[i]=(struct rb_identity){.uid=1000u+(unsigned)i,.session=(unsigned)i+1,.group_count=1,
            .groups={i==ADMIN?544u:545u},.process_generation=1,.machine_sid={1,2,3},.volume=42,.account_generation=1};
        snprintf(peers[i].profile,sizeof(peers[i].profile),"/Windows/Profiles/u%08x",peers[i].uid);
    }
    struct wr_server w;struct wr_io io={NULL,mem_read,mem_write,mem_patch,mem_sync,mem_log};
    assert(wr_init_secure(&w,&io,0));
    struct rb_authority authority={NULL,role,retain,release,inspect,NULL,NULL,NULL,NULL};
    struct rb_storage storage={.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&authority,&storage,&w));
    char input[600],output[600],value[128];path_of(input,"/install.reg");path_of(output,"/export.reg");
    put("/install.reg","REGEDIT4\n[HKEY_LOCAL_MACHINE\\Software\\StockApps]\n\"Machine\"=\"shared\"\n"
        "[HKEY_CURRENT_USER\\Software\\StockApps]\n\"User\"=\"first\"\n\"Number\"=dword:12345678\n"
        "\"Bytes\"=hex:01,00,fe\n[HKEY_CURRENT_USER\\Software\\StockApps\\Child]\n@=\"nested\"\n");
    char *import[]={"regedit","--windows","/s",input};assert(!command(4,import));
    assert(!query(0x80000002,"Machine",value)&&!strcmp(value,"shared"));
    assert(!query(0x80000001,"User",value)&&!strcmp(value,"first"));
    {
        uint32_t h,type=0,n=4,value32=0;assert(!RegOpenKeyA(0x80000001,"Software\\StockApps",&h));
        assert(!RegQueryValueExA(h,"Number",NULL,&type,&value32,&n)&&type==4&&n==4&&value32==0x12345678);
        uint8_t bytes[4];n=sizeof(bytes);assert(!RegQueryValueExA(h,"Bytes",NULL,&type,bytes,&n)&&type==3&&n==3&&bytes[0]==1&&bytes[1]==0&&bytes[2]==0xfe);
        assert(!RegCloseKey(h));
    }
    /* A second authenticated user sees machine values and its own HKCU. */
    reg_remote_close(&api);client=STANDARD;
    assert(query(0x80000001,"User",value)==2);
    assert(!query(0x80000002,"Machine",value)&&!strcmp(value,"shared"));
    put("/install.reg","REGEDIT4\n[HKEY_CURRENT_USER\\Software\\StockApps]\n\"User\"=\"second\"\n");
    assert(!command(4,import));assert(!query(0x80000001,"User",value)&&!strcmp(value,"second"));
    put("/install.reg","REGEDIT4\n[HKEY_LOCAL_MACHINE\\Software\\StockApps]\n\"Machine\"=\"forbidden\"\n");
    assert(command(4,import)==1);
    assert(!query(0x80000002,"Machine",value)&&!strcmp(value,"shared"));
    reg_remote_close(&api);client=ADMIN;
    assert(!query(0x80000001,"User",value)&&!strcmp(value,"first"));
    char *export[]={"regedit","--windows","/s","/e",output,"HKEY_CURRENT_USER\\Software\\StockApps"};
    assert(!command(6,export));
    char *text=get("/export.reg");assert(text&&strstr(text,"HKEY_CURRENT_USER\\Software\\StockApps")&&strstr(text,"first")&&strstr(text,"12345678")&&strstr(text,"01,00,fe")&&strstr(text,"nested"));
    char *remove[]={"regedit","--windows","/s","/d","HKEY_CURRENT_USER\\Software\\StockApps"};
    assert(!command(5,remove));assert(query(0x80000001,"User",value)==2);
    import[3]=output;assert(!command(4,import));assert(!query(0x80000001,"User",value)&&!strcmp(value,"first"));
    put("/install.reg","REGEDIT4\n[HKEY_CURRENT_USER\\Software\\StockApps]\n\"User\"=-\n");import[3]=input;
    assert(!command(4,import));assert(query(0x80000001,"User",value)==2);
    reg_remote_close(&api);client=STANDARD;assert(!query(0x80000001,"User",value)&&!strcmp(value,"second"));
    reg_remote_close(&api);rb_destroy(&broker);wr_destroy(&w);
    for(unsigned i=0;i<8;i++)free(mem[i].bytes);
    assert(!failures);
    puts("PASS Windows REGEDIT: production broker import/RegQueryValueExA, HKCU isolation, typed export, recursive deletion and reimport");
    return 0;
}
