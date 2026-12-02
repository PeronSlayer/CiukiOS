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
extern int32_t RegQueryValueExW(uint32_t,const uint16_t *,void *,uint32_t *,void *,uint32_t *);
static void string_value(const char *name,uint32_t expected_type,const uint8_t *ansi,size_t bytes,const uint8_t *wide,size_t wide_bytes)
{
    uint32_t h,type=0,n=128;uint8_t data[128];uint16_t wname[20];
    for(size_t k=0;k<=strlen(name);k++)wname[k]=(uint8_t)name[k];
    assert(!RegOpenKeyA(0x80000001,"Software\\StockApps",&h));
    assert(!RegQueryValueExA(h,name,NULL,&type,data,&n)&&type==expected_type&&n==bytes&&!memcmp(data,ansi,bytes));
    n=sizeof(data);type=0;
    assert(!RegQueryValueExW(h,wname,NULL,&type,data,&n)&&type==expected_type&&n==wide_bytes&&!memcmp(data,wide,wide_bytes));
    assert(!RegCloseKey(h));
}
static void typed_strings(void)
{
    const uint8_t expand[]={'%',0,'P',0,'A',0,'T',0,'H',0,'%',0,0,0};
    const uint8_t multi[]={'A',0,0,0,0xac,0x20,0,0,0,0};
    string_value("E4",2,(const uint8_t *)"%PATH%",7,expand,sizeof(expand));
    string_value("M4",7,(const uint8_t *)"A\0\x80\0",5,multi,sizeof(multi));
    string_value("E5",2,(const uint8_t *)"%PATH%",7,expand,sizeof(expand));
    string_value("M5",7,(const uint8_t *)"A\0\x80\0",5,multi,sizeof(multi));
}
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
    put("/install.reg","REGEDIT4\n[HKEY_CURRENT_USER\\Software\\StockApps]\n"
        "\"E4\"=hex(2):25,50,41,54,48,25,00\n\"M4\"=hex(7):41,00,80,00,00\n");
    assert(!command(4,import));
    /* Actual version-5 UTF-16LE file, independently authored hex bytes. */
    const char *v5="Windows Registry Editor Version 5.00\r\n[HKEY_CURRENT_USER\\Software\\StockApps]\r\n"
        "\"E5\"=hex(2):25,00,50,00,41,00,54,00,48,00,25,00,00,00\r\n"
        "\"M5\"=hex(7):41,00,00,00,ac,20,00,00,00,00\r\n";
    FILE *f=fopen(input,"wb");assert(f);fputc(0xff,f);fputc(0xfe,f);
    for(const char *c=v5;*c;c++){fputc(*c,f);fputc(0,f);}assert(!fclose(f));
    assert(!command(4,import));typed_strings();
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
    /* Check export against independently authored REGEDIT4 bytes, rather
     * than trusting a round trip through the same importer. */
    assert(!strncmp(text,"REGEDIT4\r\n",10));
    assert(strstr(text,"\"E4\"=hex(2):25,50,41,54,48,25,00\r\n"));
    assert(strstr(text,"\"E5\"=hex(2):25,50,41,54,48,25,00\r\n"));
    assert(strstr(text,"\"M4\"=hex(7):41,00,80,00,00\r\n"));
    assert(strstr(text,"\"M5\"=hex(7):41,00,80,00,00\r\n"));
    char *remove[]={"regedit","--windows","/s","/d","HKEY_CURRENT_USER\\Software\\StockApps"};
    assert(!command(5,remove));assert(query(0x80000001,"User",value)==2);
    import[3]=output;assert(!command(4,import));assert(!query(0x80000001,"User",value)&&!strcmp(value,"first"));typed_strings();
    put("/install.reg","REGEDIT4\n[HKEY_CURRENT_USER\\Software\\StockApps]\n\"User\"=-\n");import[3]=input;
    assert(!command(4,import));assert(query(0x80000001,"User",value)==2);
    reg_remote_close(&api);client=STANDARD;assert(!query(0x80000001,"User",value)&&!strcmp(value,"second"));
    reg_remote_close(&api);rb_destroy(&broker);wr_destroy(&w);
    for(unsigned i=0;i<8;i++)free(mem[i].bytes);
    assert(!failures);
    puts("PASS Windows REGEDIT: production broker import/RegQueryValueExA, HKCU isolation, typed export, recursive deletion and reimport");
    return 0;
}
