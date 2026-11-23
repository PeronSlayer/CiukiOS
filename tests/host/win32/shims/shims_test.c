/* Production parser, matching, versions, heaps, typed failures. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <w32/shims.h>
#include <w32/kernel32.h>
_Thread_local struct w32_teb *w32_model_teb;
static unsigned stub_records;
static const char *db,*overrides;
static struct ciuki_w32_compat configured;
DWORD W32API GetLastError(void){return w32_model_teb->LastErrorValue;}
void W32API SetLastError(DWORD n){w32_model_teb->LastErrorValue=n;}
int k32_status(int32_t status){return !status;}
int32_t w32_ciuki_call(void *record,uint32_t bytes){
    (void)bytes;struct ciuki_w32_header *h=record;
    if(h->operation==W32_IDENTITY){struct ciuki_w32_identity *a=record;a->major=4;a->minor=10;a->build=2222;a->platform=1;a->get_version=0xc0000a04;return 0;}
    if(h->operation==W32_SYSTEM){struct ciuki_w32_system_args *a=record;a->low=131072;a->high=65536;a->extra=100;return 0;}
    return -1;
}
extern DWORD W32API GetVersion(void);
extern BOOL W32API GetVersionExA(OSVERSIONINFOA *);
extern BOOL W32API VerifyVersionInfoA(OSVERSIONINFOEXA *,DWORD,uint64_t);
extern uint64_t W32API VerSetConditionMask(uint64_t,DWORD,uint8_t);
extern void W32API GlobalMemoryStatus(MEMORYSTATUS *);
extern BOOL W32API GlobalMemoryStatusEx(MEMORYSTATUSEX *);
extern unsigned W32API RegOpenKeyExW(unsigned,unsigned,unsigned,unsigned,unsigned);
extern unsigned W32API VerQueryValueW(unsigned,unsigned,unsigned,unsigned);
extern unsigned W32API LZOpenFileW(unsigned,unsigned,unsigned);
extern unsigned W32API GetMessageW(unsigned,unsigned,unsigned,unsigned);
extern unsigned W32API TextOutW(unsigned,unsigned,unsigned,unsigned,unsigned);
extern unsigned wide_real_calls;
static void *allocate(void *o,uint32_t n){(void)o;return calloc(1,n);}
static void release(void *o,void *p,uint32_t n){(void)o;(void)n;free(p);}
static uint32_t tid(void *o){(void)o;return 1;}
static void diagnostic(void *o,const char *event,const char *module,const char *detail){(void)o;(void)module;(void)detail;if(!strcmp(event,"stub"))stub_records++;}
static int open_db(void *o,const char *path,struct w32_file *f){(void)o;
    if(strcmp(path,"C:\\System\\Win32\\SHIMS.INI"))return 0;
    *f=(struct w32_file){(const void *)db,(uint32_t)strlen(db),0,0};return 1;
}
static void close_db(void *o,struct w32_file *f){(void)o;(void)f;}
static int fingerprint(void *o,struct w32_shim_identity *id){(void)o;id->file_size=1024;id->timestamp=7;id->image_size=8192;memset(id->sha256,'a',64);id->sha256[64]=0;return 1;}
static int read_override(void *o,void *text,uint32_t cap,uint32_t *bytes){(void)o;*bytes=(uint32_t)strlen(overrides);if(*bytes>cap)return -1;memcpy(text,overrides,*bytes);return 1;}
static int configure(void *o,const struct ciuki_w32_compat *c,const struct w32_shim_identity *id){(void)o;(void)id;configured=*c;return 1;}
void W32API RtlRaiseStatus(NTSTATUS status){(void)status;abort();}
/* fx-hlplay-gl: a model of advapi32 over one in-memory HKCU (keys are
 * case-insensitive paths; RegCreateKeyExA creates or opens). */
static struct {char key[128],name[80];uint32_t type,bytes;uint8_t data[80];} reg_values[32];
static unsigned reg_count,reg_fail_set,reg_sets;
static char reg_keys[8][128];static unsigned reg_open;
static LONG W32API reg_create(uint32_t root,const char *path,uint32_t r,char *c,uint32_t o,uint32_t a,void *sec,uint32_t *out,uint32_t *disp){
    (void)r;(void)c;(void)o;(void)a;(void)sec;if(root!=0x80000001u||!path||!out||strlen(path)>=128)return 87;
    unsigned slot=reg_open++%8;strcpy(reg_keys[slot],path);*out=0x1000+slot;if(disp)*disp=1;return 0;
}
static int reg_find(uint32_t key,const char *name){
    for(unsigned i=0;i<reg_count;i++)if(!strcasecmp(reg_values[i].key,reg_keys[key-0x1000])&&!strcasecmp(reg_values[i].name,name))return (int)i;
    return -1;
}
static LONG W32API reg_query(uint32_t key,const char *name,void *r,uint32_t *type,uint8_t *data,uint32_t *size){
    (void)r;int i=reg_find(key,name);if(i<0)return 2;
    if(type)*type=reg_values[i].type;
    if(data){if(!size||*size<reg_values[i].bytes)return 234;memcpy(data,reg_values[i].data,reg_values[i].bytes);}
    if(size)*size=reg_values[i].bytes;return 0;
}
static LONG W32API reg_set(uint32_t key,const char *name,uint32_t r,uint32_t type,const uint8_t *data,uint32_t bytes){
    (void)r;if(reg_fail_set&&!--reg_fail_set)return 5;
    if(bytes>sizeof(reg_values[0].data))return 87;
    int i=reg_find(key,name);if(i<0){i=(int)reg_count++;strcpy(reg_values[i].key,reg_keys[key-0x1000]);strcpy(reg_values[i].name,name);}
    reg_values[i].type=type;reg_values[i].bytes=bytes;memcpy(reg_values[i].data,data,bytes);reg_sets++;return 0;
}
static LONG W32API reg_close(uint32_t key){(void)key;return 0;}
static int reg_dword(const char *key,const char *name,uint32_t *v){
    for(unsigned i=0;i<reg_count;i++)if(!strcasecmp(reg_values[i].key,key)&&!strcasecmp(reg_values[i].name,name)){
        if(reg_values[i].type!=4||reg_values[i].bytes!=4)return 0;memcpy(v,reg_values[i].data,4);return 1;}
    return 0;
}
static const char *reg_sz(const char *key,const char *name){
    for(unsigned i=0;i<reg_count;i++)if(!strcasecmp(reg_values[i].key,key)&&!strcasecmp(reg_values[i].name,name))
        return reg_values[i].type==1?(const char *)reg_values[i].data:0;
    return 0;
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"shim line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(int argc,char **argv){
    struct w32_teb teb={0};w32_model_teb=&teb;
    const struct w32_services services={.alloc=allocate,.free=release,.thread_id=tid,.diagnostic=diagnostic};w32_set_services(&services);
    const char *expected[]={"version","ddraw-555","ddraw-scale","ddraw-windowed","heap-zero","heap-pad","memstatus-cap","io-pit","io-gameport","dll-native","fpu-cw","w-stubs","ddraw-wined3d"};
    CHECK(W32_SHIM_COUNT==13);
    for(unsigned i=0;i<W32_SHIM_COUNT;i++){CHECK(!strcmp(expected[i],w32_shim_names[i]));CHECK(w32_shim_versions[i]==1);}
    const char *all="version@1(xp),ddraw-555@1,ddraw-scale@1(3),ddraw-windowed@1,heap-zero@1,heap-pad@1(16),memstatus-cap@1(64),io-pit@1,io-gameport@1,dll-native@1(game.dll|sound.dll),fpu-cw@1(0x027f),w-stubs@1(GetVersionExW|CreateFileW),ddraw-wined3d@1";
    CHECK(w32_shim_list(all,&w32_shims)&&w32_shims.mask==8191);
    CHECK(w32_shim_native("GAME.DLL")&&!w32_shim_native("kernel32.dll")&&!w32_shim_native("game.dll.extra"));
    CHECK(w32_shim_w_stub("CreateFileW")&&!w32_shim_w_stub("CreateFileA"));
    char rendered[1024];CHECK(w32_shim_format(&w32_shims,rendered,sizeof(rendered)));struct ciuki_w32_compat roundtrip;CHECK(w32_shim_list(rendered,&roundtrip)&&!memcmp(&roundtrip,&w32_shims,sizeof(roundtrip)));
    CHECK(!w32_shim_format(&w32_shims,rendered,4));
    const char *bad[]={"version@2(xp)","version@0(xp)","heap-zero@1,heap-zero@1","heap-pad@1(65537)","heap-pad@1(4294967296)","memstatus-cap@1(0)","memstatus-cap@1(4097)","fpu-cw@1(0x017f)","fpu-cw@1(0xffff)","dll-native@1(kernel32.dll)","dll-native@1(../game.dll)","w-stubs@1(GetVersionExA)","unknown@1","ddraw-scale@1(0)","ddraw-scale@1(mode:9999x480)","heap-zero@1(x)","heap-zero@1,","ddraw-wined3d@2","ddraw-wined3d@1(x)","ddraw-wined3d@1(kernel32.dll)","ddraw-wined3d@1(hw.dll|)"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)CHECK(!w32_shim_list(bad[i],&roundtrip));
    CHECK(w32_shim_list("ddraw-scale@1(mode:640x480)",&roundtrip)&&roundtrip.width==640&&roundtrip.height==480);
    CHECK(w32_shim_list("version@1(95)",&roundtrip));
    /* fx-d3dinteg: the importer-scoped form round-trips; the bare form is the whole process. */
    CHECK(w32_shim_list("ddraw-wined3d@1(hw.dll|engine.dll)",&roundtrip)&&!strcmp(roundtrip.ddraw_importers,"hw.dll|engine.dll"));
    CHECK(w32_shim_format(&roundtrip,rendered,sizeof(rendered))&&!strcmp(rendered,"ddraw-wined3d@1(hw.dll|engine.dll)"));
    CHECK(w32_shim_list("ddraw-wined3d@1",&roundtrip)&&!roundtrip.ddraw_importers[0]);
    struct w32_shim_identity id={.exe="C:\\Games\\Game.EXE",.timestamp=7,.image_size=8192,.file_size=1024};memset(id.sha256,'a',64);id.sha256[64]=0;
    const char *database="[game.exe]\nfile-size=1024\nshims=heap-zero@1\n[game.exe]\nTimeDateStamp=7\nSizeOfImage=8192\nshims=version@1(me)\n[game.exe]\nsha256=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\nshims=heap-pad@1(32)\n";
    struct w32_shim_match m;CHECK(w32_shim_parse(database,(uint32_t)strlen(database),&id,&m)&&m.rank==4&&m.conflicts==2&&m.settings.heap_pad==32);
    id.sha256[0]='b';CHECK(w32_shim_parse(database,(uint32_t)strlen(database),&id,&m)&&m.rank==3&&m.settings.version==2);
    id.timestamp=8;CHECK(w32_shim_parse(database,(uint32_t)strlen(database),&id,&m)&&m.rank==1&&m.settings.mask==W32_SHIM_BIT(W32_SH_HEAP_ZERO));
    const char *override="[game.exe]\nfile-size=1024\nshims=\n";struct w32_shim_match over;CHECK(w32_shim_parse(override,(uint32_t)strlen(override),&id,&over)&&over.rank&&!over.settings.mask);
    struct w32_services boot=services;boot.open=open_db;boot.close=close_db;boot.fingerprint=fingerprint;boot.compat_database=read_override;boot.configure=configure;
    struct w32_loader loader={.services=&boot};db=database;overrides=override;
    CHECK(w32_shim_start(&loader,"C:\\Games\\Game.EXE")&&!configured.mask);
    overrides="";CHECK(w32_shim_start(&loader,"Game.EXE")&&configured.heap_pad==32);
    const char *invalid[]={"[x]\nshims=heap-zero@1\n","[x]\nfile-size=1\nfile-size=1\nshims=\n","[x]\nfile-size=1\nshims=bad@1\n","[../x]\nfile-size=1\nshims=\n","[x]\nfile-size=-1\nshims=\n","[x]\nunknown=1\nshims=\n"};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++)CHECK(!w32_shim_parse(invalid[i],(uint32_t)strlen(invalid[i]),&id,&m));
    CHECK(!w32_shim_parse("",65537,&id,&m));
    /* fx-hlplay-gl: registry-once values: syntax, precedence, conflicts. */
    {
        struct w32_shim_identity rid=id;rid.timestamp=7;rid.image_size=8192;rid.file_size=1024;memset(rid.sha256,'a',64);
        const char *good[]={"HKCU\\A\\B=dword:1","HKCU\\Software\\Valve\\Half-Life\\Settings\\EngineType=dword:0x2",
            "HKCU\\A\\B=sz:","HKCU\\A b.c\\D_e-f=sz:Some text 1.0","HKCU\\A\\B=dword:4294967295"};
        for(unsigned i=0;i<sizeof(good)/sizeof(*good);i++)CHECK(w32_shim_registry_valid(good[i],(uint32_t)strlen(good[i])));
        const char *badreg[]={"","HKLM\\A\\B=dword:1","HKCU\\B=dword:1","HKCU\\A\\=dword:1","HKCU\\\\A\\B=dword:1",
            "HKCU\\A\\B","HKCU\\A\\B=dword:","HKCU\\A\\B=dword:4294967296","HKCU\\A\\B=dword:x","HKCU\\A\\B=qword:1",
            "HKCU\\A\\B=sz:a;b","HKCU\\A\\B=dword:1;","HKCU\\A/C\\B=dword:1","HKCU\\A\\B=dword:1;HKCU\\A\\C=dword:1;HKCU\\A\\D=dword:1;HKCU\\A\\E=dword:1;HKCU\\A\\F=dword:1;HKCU\\A\\G=dword:1;HKCU\\A\\H=dword:1;HKCU\\A\\I=dword:1;HKCU\\A\\J=dword:1"};
        for(unsigned i=0;i<sizeof(badreg)/sizeof(*badreg);i++)CHECK(!w32_shim_registry_valid(badreg[i],(uint32_t)strlen(badreg[i])));
        char longsz[300]="HKCU\\A\\B=sz:";for(unsigned i=12;i<12+65;i++)longsz[i]='x';longsz[77]=0;
        CHECK(!w32_shim_registry_valid(longsz,(uint32_t)strlen(longsz)));
        const char *with="[game.exe]\nTimeDateStamp=7\nSizeOfImage=8192\nshims=\nregistry-once=HKCU\\Game\\Settings\\Mode=dword:3\n";
        CHECK(w32_shim_parse(with,(uint32_t)strlen(with),&rid,&m)&&m.rank==3&&!strcmp(m.registry,"HKCU\\Game\\Settings\\Mode=dword:3"));
        const char *twice="[game.exe]\nfile-size=1024\nshims=\nregistry-once=HKCU\\A\\B=dword:1\nregistry-once=HKCU\\A\\B=dword:2\n";
        CHECK(!w32_shim_parse(twice,(uint32_t)strlen(twice),&rid,&m)&&!m.rank&&!m.registry[0]);
        const char *invalidreg="[game.exe]\nfile-size=1024\nshims=\nregistry-once=HKLM\\A\\B=dword:1\n";
        CHECK(!w32_shim_parse(invalidreg,(uint32_t)strlen(invalidreg),&rid,&m));
        /* A better-ranked entry's value wins; differing values are a conflict. */
        const char *ranked="[game.exe]\nfile-size=1024\nshims=\nregistry-once=HKCU\\A\\B=dword:1\n[game.exe]\nTimeDateStamp=7\nSizeOfImage=8192\nshims=\nregistry-once=HKCU\\A\\B=dword:2\n";
        CHECK(w32_shim_parse(ranked,(uint32_t)strlen(ranked),&rid,&m)&&m.rank==3&&m.conflicts==1&&!strcmp(m.registry,"HKCU\\A\\B=dword:2"));
        const char *same="[game.exe]\nfile-size=1024\nshims=\nregistry-once=HKCU\\A\\B=dword:1\n[game.exe]\nTimeDateStamp=7\nshims=\nregistry-once=HKCU\\A\\B=dword:1\n";
        CHECK(w32_shim_parse(same,(uint32_t)strlen(same),&rid,&m)&&m.rank==2&&!m.conflicts);
        /* w32_shim_start keeps the chosen value and its marker. */
        struct w32_services rs=services;rs.open=open_db;rs.close=close_db;rs.fingerprint=fingerprint;rs.configure=configure;
        struct w32_loader rl={.services=&rs};const char *saved=db;db=with;
        CHECK(w32_shim_start(&rl,"C:\\Games\\Game.EXE")&&!strcmp(w32_shim_registry,"HKCU\\Game\\Settings\\Mode=dword:3"));
        CHECK(!strncmp(w32_shim_registry_marker,"game.exe:00000007:",18));
        db=database;CHECK(w32_shim_start(&rl,"C:\\Games\\Game.EXE")&&!w32_shim_registry[0]&&!w32_shim_registry_marker[0]);
        db=saved;
        puts("PASS fx-hlplay-gl registry-once syntax, ranking, conflicts and process-start selection");
    }
    char longline[1025];memset(longline,'x',sizeof(longline));CHECK(!w32_shim_parse(longline,sizeof(longline),&id,&m));
    w32_shims.mask|=W32_SHIM_BIT(W32_SH_VERSION);
    for(unsigned v=1;v<=5;v++){w32_shims.version=v;struct ciuki_w32_identity a={0};w32_shim_version(&a);CHECK(a.major>=4&&a.major<=5&&a.platform==(v<=2?1u:2u));}
    w32_shims.version=5;OSVERSIONINFOEXA ver={.base.size=sizeof(ver)};
    CHECK(GetVersion()==((2600u<<16)|0x105));CHECK(GetVersionExA(&ver.base)&&ver.base.major==5&&ver.base.minor==1&&ver.product==1);
    uint64_t condition=VerSetConditionMask(VerSetConditionMask(0,2,3),1,3);
    ver.base.major=4;ver.base.minor=90;CHECK(VerifyVersionInfoA(&ver,3,condition));
    ver.base.major=6;ver.base.minor=0;CHECK(!VerifyVersionInfoA(&ver,3,condition)&&GetLastError()==1150);
    ver.base.major=5;ver.base.minor=0;condition=VerSetConditionMask(VerSetConditionMask(0,2,2),1,2);CHECK(VerifyVersionInfoA(&ver,3,condition));
    ver.base.minor=1;CHECK(!VerifyVersionInfoA(&ver,3,condition));
    CHECK(w32_shim_list("memstatus-cap@1(64)",&w32_shims));MEMORYSTATUS mem={0};GlobalMemoryStatus(&mem);
    CHECK(mem.total_phys==64*1048576&&mem.avail_phys<=mem.total_phys&&mem.total_pagefile==mem.total_phys);
    MEMORYSTATUSEX mx={.length=sizeof(mx)};CHECK(GlobalMemoryStatusEx(&mx)&&mx.total_phys==mem.total_phys&&mx.avail_phys<=mx.total_phys);
    CHECK(w32_shim_list("heap-zero@1,heap-pad@1(16)",&w32_shims));
    /* fx-q3cpu: Wine 10.0's heap keeps the first heap as the main process heap (never destroyed); the loader makes it first. */
    CHECK(RtlCreateHeap(HEAP_GROWABLE,0,0x100000,0x10000,0,0));
    void *heap=RtlCreateHeap(HEAP_GROWABLE|HEAP_TAIL_CHECKING_ENABLED,0,0,0,0,0);CHECK(heap);
    unsigned char *p=RtlAllocateHeap(heap,0,8);CHECK(p&&RtlSizeHeap(heap,0,p)==8);for(unsigned i=0;i<8;i++)CHECK(!p[i]);
    memset(p,0x5a,24);CHECK(RtlValidateHeap(heap,0,p));CHECK(RtlFreeHeap(heap,0,p));
    p=RtlAllocateHeap(heap,0,8);for(unsigned i=0;i<8;i++)CHECK(!p[i]);
    p[0]=0x33;p=RtlReAllocateHeap(heap,0,p,32);CHECK(p&&p[0]==0x33);for(unsigned i=8;i<32;i++)CHECK(!p[i]);CHECK(RtlFreeHeap(heap,0,p));CHECK(!RtlDestroyHeap(heap));
    volatile uint32_t once[10]={0};const uint32_t values[]={0,0x80004001,8,120,UINT32_MAX,0,0x7fffffff,0,0,0};
    /* fx-winpos: 7 keeps the last error, 8 E_PROP_ID_UNSUPPORTED, 9 E_HANDLE */
    const uint32_t errors[]={120,120,120,120,120,5,120,0x1234,0x80070490u,0x80070006u};
    for(unsigned i=0;i<10;i++)for(unsigned j=0;j<2;j++){teb.LastErrorValue=0x1234;CHECK(w32_shim_stub(once+i,"fixture.dll","Missing",i)==values[i]);CHECK(teb.LastErrorValue==errors[i]);}
    CHECK(stub_records==10);
    CHECK(w32_shim_list("w-stubs@1(RegOpenKeyExW|VerQueryValueW|LZOpenFileW)",&w32_shims));
    for(unsigned i=0;i<2;i++){
        CHECK(RegOpenKeyExW(UINT32_MAX,UINT32_MAX,0,0,UINT32_MAX)==120&&GetLastError()==120);
        CHECK(!VerQueryValueW(UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX)&&GetLastError()==120);
        CHECK(LZOpenFileW(UINT32_MAX,UINT32_MAX,0)==UINT32_MAX&&GetLastError()==120);
    }
    CHECK(stub_records==13&&!wide_real_calls);
    CHECK(w32_shim_list("w-stubs@1(GetMessageW|TextOutW)",&w32_shims));
    for(unsigned i=0;i<2;i++){
        CHECK(GetMessageW(UINT32_MAX,0,0,0)==UINT32_MAX&&GetLastError()==120);
        CHECK(!TextOutW(UINT32_MAX,0,0,UINT32_MAX,5)&&GetLastError()==120);
    }
    CHECK(stub_records==15&&!wide_real_calls&&RegOpenKeyExW(0,0,0,0,0)==17&&wide_real_calls==1);
    CHECK(w32_shim_list("",&w32_shims));wide_real_calls=0;
    CHECK(RegOpenKeyExW(0,0,0,0,0)==17&&VerQueryValueW(0,0,0,0)==17&&LZOpenFileW(0,0,0)==17&&wide_real_calls==3);
    CHECK(GetMessageW(0,0,0,0)==17&&TextOutW(0,0,0,0,0)==17&&wide_real_calls==5);
    /* fx-d3dinteg: the image's own database selects Wine's DirectDraw for
     * the retail Half-Life hl.exe only (trial identity 36580dc5:00127000). */
    if(argc>1){
        FILE *f=fopen(argv[1],"rb");CHECK(f);static char text[65536];size_t n=fread(text,1,sizeof(text),f);fclose(f);
        struct w32_shim_identity hl={.exe="E:\\SIERRA\\Half-Life\\hl.exe",.timestamp=0x36580dc5u,.image_size=0x127000u,.file_size=1};
        memset(hl.sha256,'c',64);hl.sha256[64]=0;
        struct w32_shim_match hm;CHECK(w32_shim_parse(text,(uint32_t)n,&hl,&hm)&&hm.rank==3&&!hm.conflicts);
        CHECK(hm.settings.mask==W32_SHIM_BIT(W32_SH_DDRAW_WINED3D)&&!strcmp(hm.settings.ddraw_importers,"hw.dll"));
        w32_shims=hm.settings;
        CHECK(w32_shim_ddraw_importer("HW.DLL")&&!w32_shim_ddraw_importer("hl.exe")&&!w32_shim_ddraw_importer("sw.dll"));
        /* fx-hlplay-gl: the same entry makes the hardware OpenGL renderer the
         * default once per profile (EngineType 2, standard GL driver). */
        static const char hl_registry[]="HKCU\\Software\\Valve\\Half-Life\\Settings\\EngineType=dword:2;"
            "HKCU\\Software\\Valve\\Half-Life\\Settings\\EngineGLDriver=sz:Default;"
            "HKCU\\Software\\Valve\\Half-Life\\Settings\\EngineD3DDevice=sz:Default";
        CHECK(!strcmp(hm.registry,hl_registry));
        /* fx-hlnew: a profile marked by the upd12o value (the trial owner's,
         * EngineGLDriver "3dfxgl.dll" written later) is not marked for this one. */
        {
            static const char upd12o[]="HKCU\\Software\\Valve\\Half-Life\\Settings\\EngineType=dword:2;"
                "HKCU\\Software\\Valve\\Half-Life\\Settings\\EngineGLDriver=sz:Default";
            char before[160],now[160];
            CHECK(w32_shim_registry_marker_name(before,sizeof(before),hl.exe,hl.timestamp,upd12o));
            CHECK(w32_shim_registry_marker_name(now,sizeof(now),hl.exe,hl.timestamp,hm.registry)&&strcmp(before,now));
        }
        {
            static const char settings[]="Software\\Valve\\Half-Life\\Settings";
            const struct w32_shim_registry_api api={reg_create,reg_query,reg_set,reg_close};
            char marker[160];CHECK(w32_shim_registry_marker_name(marker,sizeof(marker),hl.exe,hl.timestamp,hm.registry));
            CHECK(!strncmp(marker,"hl.exe:36580dc5:",16)&&strlen(marker)==24);
            /* The owner's install: the launcher already wrote software (1). */
            reg_count=reg_open=reg_sets=0;
            uint8_t one[4]={1,0,0,0};uint32_t k,d;CHECK(!reg_create(0x80000001u,settings,0,0,0,0,0,&k,&d));
            CHECK(!reg_set(k,"EngineType",0,4,one,4)&&!reg_set(k,"EngineGLDriver",0,1,(const uint8_t *)"3dfxgl.dll",11));
            CHECK(w32_shim_registry_apply(hm.registry,marker,&api)==W32_SHIM_REGISTRY_APPLIED);
            uint32_t type=0;CHECK(reg_dword(settings,"EngineType",&type)&&type==2);
            CHECK(reg_sz(settings,"EngineGLDriver")&&!strcmp(reg_sz(settings,"EngineGLDriver"),"Default"));
            CHECK(reg_sz(settings,"EngineD3DDevice")&&!strcmp(reg_sz(settings,"EngineD3DDevice"),"Default"));
            CHECK(reg_dword(W32_SHIM_REGISTRY_MARKER,marker,&type)&&type==1);
            /* A later choice in the game's dialog (Direct3D) is kept. */
            uint8_t three[4]={3,0,0,0};CHECK(!reg_create(0x80000001u,settings,0,0,0,0,0,&k,&d)&&!reg_set(k,"EngineType",0,4,three,4));
            unsigned sets=reg_sets;
            CHECK(w32_shim_registry_apply(hm.registry,marker,&api)==W32_SHIM_REGISTRY_PRESENT&&reg_sets==sets);
            CHECK(reg_dword(settings,"EngineType",&type)&&type==3);
            /* A fresh profile (no Settings key): the first start already reads OpenGL. */
            reg_count=reg_open=0;
            CHECK(w32_shim_registry_apply(hm.registry,marker,&api)==W32_SHIM_REGISTRY_APPLIED);
            CHECK(reg_dword(settings,"EngineType",&type)&&type==2);
            /* A failed write leaves no marker: the next start retries. */
            reg_count=reg_open=0;reg_fail_set=2;
            CHECK(w32_shim_registry_apply(hm.registry,marker,&api)==W32_SHIM_REGISTRY_FAILED);
            CHECK(!reg_dword(W32_SHIM_REGISTRY_MARKER,marker,&type));
            CHECK(w32_shim_registry_apply(hm.registry,marker,&api)==W32_SHIM_REGISTRY_APPLIED);
            /* A changed entry is another marker, applied once more. */
            char other[160];CHECK(w32_shim_registry_marker_name(other,sizeof(other),"C:\\X\\HL.EXE",hl.timestamp,"HKCU\\A\\B=dword:1")&&strcmp(other,marker));
            /* An incomplete advapi32 is a failure, nothing written. */
            const struct w32_shim_registry_api missing={reg_create,reg_query,0,reg_close};
            CHECK(w32_shim_registry_apply(hm.registry,"m",&missing)==W32_SHIM_REGISTRY_FAILED);
            CHECK(w32_shim_registry_apply("",marker,&api)==W32_SHIM_REGISTRY_NONE);
        }
        /* The process start keeps the chosen entry's value and marker. */
        {
            struct w32_services hs=services;hs.open=open_db;hs.close=close_db;hs.fingerprint=fingerprint;hs.configure=configure;
            struct w32_loader hl_loader={.services=&hs};
            static char copy[65536];memcpy(copy,text,n);copy[n]=0;db=copy;
            /* fingerprint() reports stamp 7: no hl.exe identity, nothing kept. */
            CHECK(w32_shim_start(&hl_loader,"C:\\SIERRA\\Half-Life\\hl.exe")&&!w32_shim_registry[0]&&!w32_shim_registry_marker[0]);
        }
        puts("PASS fx-hlplay-gl SHIMS.INI: retail hl.exe defaults once to OpenGL (EngineType 2, EngineGLDriver Default), user choices kept");
        hl.timestamp=0x36580dc6u;CHECK(w32_shim_parse(text,(uint32_t)n,&hl,&hm)&&!hm.rank&&!hm.settings.mask&&!hm.registry[0]);
        hl.timestamp=0x36580dc5u;hl.exe="C:\\Games\\other.exe";CHECK(w32_shim_parse(text,(uint32_t)n,&hl,&hm)&&!hm.rank);
        puts("PASS fx-d3dinteg SHIMS.INI: retail hl.exe selects ddraw-wined3d@1, other identities none");
    }
    puts("PASS all 13 shim versions, bounds, matching, precedence, conflict, hash, heap behavior and typed failures");return 0;
}
