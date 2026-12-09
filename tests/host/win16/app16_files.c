/* Host file transport only. All guest APIs, USER/GDI, INI/version and
 * printing engines above this seam are production implementations.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <w32/kernel32.h>
#include <w32/server.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include "../../../apps/libprint/print.h"
static char root[512];
extern _Thread_local struct w32_teb *w32_model_teb;
static struct w32_teb teb;static struct w32_peb peb;static RTL_CRITICAL_SECTION ini_lock;
/* fx-inst-win16: a task's own native thread (app16_fiber.c) takes the model's thread block, as the first one has it. */
void app16_files_thread(void){w32_model_teb=&teb;}
extern DWORD w32r_exchange(const void *,DWORD,void *,DWORD,DWORD *);
uint32_t w32_server_exchange(const void *r,uint32_t n,void *out,uint32_t cap,uint32_t *used) {return w32r_exchange(r,n,out,cap,used);}
int w32_copy_string(char *out,uint32_t cap,const char *in){size_t n=strlen(in);if(n>=cap)return 0;memcpy(out,in,n+1);return 1;}

static FILE *files[128];
/* fx-is5win16: the guest disk is FAT, names are case-insensitive
 * (app16_fold.c, outside the W32 headers). */
void app16_fold(char *,size_t);
/* fx-inst-win16: the DOS current drive and the current directory of each
 * drive (MS-DOS 5 INT 21h 0Eh/19h/3Bh/47h): a name without a drive is on the
 * current drive, one without a leading backslash in that drive's current
 * directory (no leading or trailing backslash, upper case). */
unsigned app16_drive=2;
char app16_cwd[26][80];
static void absolute(char out[300],const char *in) {
    unsigned drive=app16_drive;
    if(in[0] && in[1]==':'){drive=(unsigned)((in[0]&~32)-'A');in+=2;if(drive>25)drive=2;}
    if(in[0]=='\\')snprintf(out,300,"%c:%s",'A'+drive,in);
    else if(app16_cwd[drive][0])snprintf(out,300,"%c:\\%s\\%s",'A'+drive,app16_cwd[drive],in);
    else snprintf(out,300,"%c:\\%s",'A'+drive,in);
}
static void path(char out[1024],const char *in) {
    char full[300];
    if(in[0]!='/'){absolute(full,in);in=full;}
    if(!strncmp(in,"C:\\WINDOWS\\FONTS\\",17)) {
        /* The system fonts are the tracked Liberation files (read); a font a program installs (AddFontResource of a
         * TrueType file a setup copied there: TipTap, Letris, Pop!) is written to the scratch folder of the build that
         * the GDI font store names (app16_gdi.c), never into the tracked assets/fonts/liberation of the tree. */
        snprintf(out,1024,"assets/fonts/liberation/%s",in+17);
        if(access(out,F_OK))snprintf(out,1024,"build/host/win16/app-production/fonts-installed/%s",in+17);
        return;
    }
    size_t n=(size_t)snprintf(out,1024,"%s/",root),start=n;
    for(;*in && n<1023;in++)if(*in!=':')out[n++]=*in=='\\'?'/':*in;
    out[n]=0;app16_fold(out,start);
}
/* fx-wormsw16: CIUKI_APP16_CDROM names a host directory that is the
 * guest's CD-ROM drive D: (read in place through a symlink, never copied).
 * The drive is read-only as an ISO 9660 volume is: every create, write,
 * delete, rename or directory change on it fails with access denied (5)
 * and nothing reaches the host directory. */
static int cdrom;
int app16_cdrom(void) {return cdrom;}
static int read_only(const char *host) {
    size_t n=strlen(root);
    return cdrom && !strncmp(host,root,n) && host[n]=='/' && host[n+1]=='D' && (host[n+2]=='/' || !host[n+2]);
}
static void parents(char *name) {for(char *p=name+1;*p;p++)if(*p=='/'){*p=0;mkdir(name,0700);*p='/';}}
int host_app_file(unsigned op,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,uintptr_t *out) {
    if(!root[0])return 0;*out=0;
    if(op==1) {
        char name[1024];path(name,(const char *)a);
        const char *mode=(c==1 || c==2 || c==4 || c==5)?"w+b":(b&0x40000000u)?"r+b":"rb";
        if(c==1 && !access(name,F_OK)){SetLastError(80);*out=(uintptr_t)-1;return 1;}
        if(mode[0]!='r' || mode[1]=='+')if(read_only(name)){SetLastError(5);*out=(uintptr_t)-1;return 1;}
        if(mode[0]=='w')parents(name);
        FILE *f=fopen(name,mode);if(!f){SetLastError(2);*out=(uintptr_t)-1;return 1;}
        unsigned i;for(i=0;i<128;i++)if(!files[i])break;assert(i<128);files[i]=f;*out=0x6000+i;return 1;
    }
    if(op==8 || op==9) {
        char from[1024],to[1024];path(from,(const char *)a);
        if(op==8 && read_only(from)){SetLastError(5);return 1;}
        if(op==8){*out=!unlink(from);if(!*out)SetLastError(2);return 1;}
        path(to,(const char *)b);if(read_only(to)){SetLastError(5);return 1;}
        parents(to);FILE *in=fopen(from,"rb"),*dest=in?fopen(to,"wb"):0;
        if(!in || !dest){if(in)fclose(in);SetLastError(2);return 1;}
        char data[4096];size_t n;int ok=1;while((n=fread(data,1,sizeof(data),in)))if(fwrite(data,1,n,dest)!=n){ok=0;break;}
        *out=ok && !ferror(in);fclose(in);fclose(dest);return 1;
    }
    if(a<0x6000 || a>=0x6080 || !files[a-0x6000])return 0;
    FILE *f=files[a-0x6000];
    switch(op) {
    case 2:*(DWORD *)d=(DWORD)fread((void *)b,1,c,f);*out=!ferror(f);break;
    case 3:{long at=ftell(f);fseek(f,0,SEEK_END);*out=(uintptr_t)ftell(f);fseek(f,at,SEEK_SET);if(b)*(DWORD *)b=0;break;}
    case 4:if(d)*(LONG *)d=0;if(fseek(f,(int32_t)b,(int)c))*out=~0u;else *out=(uintptr_t)ftell(f);break;
    case 5:*(DWORD *)d=(DWORD)fwrite((void *)b,1,c,f);*out=*(DWORD *)d==c;break;
    case 6:*out=!fclose(f);files[a-0x6000]=0;break;
    case 7:*out=!fflush(f);break;
    default:assert(0);
    }return 1;
}
DWORD W32API GetFullPathNameA(const char *name,DWORD cap,char *out,char **last) {
    const char *prefix=strchr(name,':')?"":"C:\\";size_t n=strlen(prefix)+strlen(name);
    if(cap>n){strcpy(out,prefix);strcat(out,name);if(last){*last=strrchr(out,'\\');if(*last)(*last)++;}}
    return (DWORD)n;
}
BOOL W32API CreateDirectoryA(const char *name,SECURITY_ATTRIBUTES *security) {(void)security;char p[1024];path(p,name);if(read_only(p)){SetLastError(5);return 0;}parents(p);return !mkdir(p,0700) || errno==EEXIST;}
BOOL W32API MoveFileA(const char *from,const char *to) {char a[1024],b[1024];path(a,from);path(b,to);if(read_only(a) || read_only(b)){SetLastError(5);return 0;}parents(b);return !rename(a,b);}
DWORD W32API GetFileAttributesA(const char *name) {char p[1024];path(p,name);struct stat s;if(stat(p,&s)){SetLastError(2);return ~0u;}return S_ISDIR(s.st_mode)?16:32;}
DWORD W32API GetModuleFileNameA(HANDLE h,char *out,DWORD cap){(void)h;const char *name="C:\\CIUKI\\INSTALL16.EXE";if(cap<=strlen(name))return 0;strcpy(out,name);return (DWORD)strlen(name);}
unsigned W32API GetWindowsDirectoryA(char *out,unsigned cap){if(cap<11)return 11;strcpy(out,"C:\\WINDOWS");return 10;}
unsigned W32API GetSystemDirectoryA(char *out,unsigned cap){if(cap<18)return 18;strcpy(out,"C:\\WINDOWS\\SYSTEM");return 17;}
/* fx-bc-w16c round 4: the temporary-file services of KERNEL32 over the
 * fixture disk (production files.c semantics: TMP/TEMP else
 * C:\WINDOWS\TEMP\; GetTempFileNameA PREuuuu.TMP, unique 0 creates). */
DWORD W32API GetTempPathA(DWORD cap,char *out){const char *t="C:\\WINDOWS\\TEMP\\";DWORD n=(DWORD)strlen(t);if(cap<=n)return n+1;strcpy(out,t);return n;}
DWORD W32API GetCurrentDirectoryA(DWORD cap,char *out){if(cap<4)return 4;strcpy(out,"C:\\");return 3;}
unsigned W32API GetDriveTypeA(const char *root){if(!root)return 3;unsigned d=(unsigned char)root[0]&~32u;return d=='C'?3:d=='A'?2:d=='D' && cdrom?5:1;}
DWORD W32API GetTempFileNameA(const char *dir,const char *prefix,DWORD unique,char *out) {
    if(!dir || !prefix || !out){SetLastError(87);return 0;}
    char base[260];size_t n=strlen(dir);if(n>246){SetLastError(206);return 0;}
    memcpy(base,dir,n);if(n && base[n-1]!='\\')base[n++]='\\';
    for(unsigned i=0;i<3 && prefix[i];i++)base[n++]=prefix[i];
    DWORD start=unique?unique&65535:1;
    for(DWORD tries=0;tries<65535;tries++) {
        DWORD number=((start+tries-1)%65535)+1;
        snprintf(base+n,sizeof(base)-n,"%04X.TMP",(unsigned)number);
        if(unique){strcpy(out,base);return number;}
        char p[1024];path(p,base);parents(p);FILE *f=fopen(p,"wx");
        if(f){fclose(f);strcpy(out,base);return number;}
        if(errno!=EEXIST){SetLastError(3);return 0;}
    }
    SetLastError(80);return 0;
}
/* fx-inst-win16: the MS-DOS 5 full name of a guest name (INT 21h 60h). */
void app16_dos_full(const char *in,char out[300]) {absolute(out,in);for(char *c=out;*c;c++)if(*c>='a' && *c<='z')*c-=32;}
/* INT 21h 56h: rename (MS-DOS errors 2, 3, 5, 11h not same device). */
unsigned app16_dos_rename(const char *from,const char *to) {
    char a[1024],b[1024],x[300],y[300];absolute(x,from);absolute(y,to);
    if((x[0]&~32)!=(y[0]&~32))return 0x11;
    path(a,from);path(b,to);struct stat st;
    if(read_only(a) || read_only(b))return 5;
    if(stat(a,&st))return 2;if(!stat(b,&st))return 5;
    return rename(a,b)?3:0;
}
/* fx-is5win16: 0 absent, 1 file, 2 directory (INT 21h 4300h). */
unsigned app16_dos_kind(const char *name) {
    char p[1024];path(p,name);struct stat st;
    if(stat(p,&st))return 0;return S_ISDIR(st.st_mode)?2:1;
}
/* fx-wormsw16: FindFirst/FindNext (INT 21h 4Eh/4Fh) of the fixture disk;
 * the directory of the guest pattern is resolved as every other name. */
int app16_find(const char *,const char *,unsigned,unsigned,char [13],unsigned *,uint32_t *);
int app16_dos_find(const char *guest,unsigned attributes,unsigned index,char name[13],unsigned *attribute,uint32_t *size) {
    char directory[300];snprintf(directory,sizeof directory,"%s",guest);
    char *cut=strrchr(directory,'\\');const char *pattern;
    if(cut){pattern=guest+(cut-directory)+1;if(cut>directory && cut[-1]==':')cut[1]=0;else *cut=0;}
    else if(directory[0] && directory[1]==':'){pattern=guest+2;directory[2]='\\';directory[3]=0;}
    else {pattern=guest;strcpy(directory,"C:\\");}
    char host[1024];path(host,directory);
    return app16_find(host,pattern,attributes,index,name,attribute,size);
}
unsigned app16_dos_path(unsigned op,const char *name) {
    char p[1024];path(p,name);struct stat st;
    if(read_only(p))return op==0x41 && stat(p,&st)?2:5;
    if(op==0x39){if(!stat(p,&st))return 5;return mkdir(p,0700)?3:0;}
    if(op==0x3a){if(stat(p,&st) || !S_ISDIR(st.st_mode))return 3;return rmdir(p)?5:0;}
    if(stat(p,&st))return 2;if(S_ISDIR(st.st_mode))return 5;return unlink(p)?5:0;
}
void *k32_alloc(DWORD bytes){return HeapAlloc(GetProcessHeap(),0,bytes);}
void k32_free(void *p,DWORD bytes){(void)bytes;HeapFree(GetProcessHeap(),0,p);}
/* fx-d3d89 round 4: the core's critical.c (linked by test_apps.py) takes a
 * section's debug block from the PEB's process heap through ntdll's heap
 * entry points. This model's PEB has no ProcessHeap, so the core gives the
 * sections its shared block; these only stand for ntdll's heap.c. */
void *W32API RtlAllocateHeap(void *h,ULONG flags,uint32_t n){return HeapAlloc(h,flags,n);}
BOOLEAN W32API RtlFreeHeap(void *h,ULONG flags,void *p){return (BOOLEAN)HeapFree(h,flags,p);}
int k32_profile_begin(void){return 1;}
void k32_profile_end(void){}
/* System atom transport used by real PROGMAN, shared with Win16 USER. */
static uint16_t atom(unsigned op,const char *name,uint16_t id) {
    char packet[sizeof(struct w32r_request)+256+2]={0};struct w32r_request *r=(void *)packet;
    *r=(struct w32r_request){.version=1,.op=op,.path_bytes=1,.name_bytes=1,.key=id};
    if(name){r->name_bytes=(uint32_t)strlen(name)+1;strcpy(packet+sizeof(*r)+1,name);}
    uint8_t *out=calloc(1,W32R_MAX);assert(out);DWORD used;
    DWORD e=w32_server_exchange(packet,sizeof(*r)+r->path_bytes+r->name_bytes,out,W32R_MAX,&used);
    struct w32r_reply reply;memcpy(&reply,out,sizeof(reply));free(out);
    return !e && !reply.error?(uint16_t)reply.key:0;
}
DWORD W32API GlobalGetAtomNameA(uint16_t id,char *out,int cap) {
    if(!id || cap<=0)return 0;
    if(id<0xc000){char text[8];int n=snprintf(text,sizeof(text),"#%u",id);if(n>=cap)n=cap-1;memcpy(out,text,(size_t)n);out[n]=0;return (DWORD)n;}
    char packet[sizeof(struct w32r_request)+2]={0};struct w32r_request *r=(void *)packet;
    *r=(struct w32r_request){.version=1,.op=W32R_ATOM_NAME,.path_bytes=1,.name_bytes=1,.key=id};
    uint8_t *reply_bytes=calloc(1,W32R_MAX);assert(reply_bytes);DWORD used=0;
    DWORD e=w32_server_exchange(packet,sizeof(*r)+2,reply_bytes,W32R_MAX,&used);
    struct w32r_reply reply;memcpy(&reply,reply_bytes,sizeof(reply));DWORD n=0;
    if(!e && !reply.error && reply.data_bytes && used>=sizeof(reply)+reply.data_bytes) {
        const char *name=(const char *)reply_bytes+sizeof(reply);n=(DWORD)strnlen(name,reply.data_bytes);
        if(n>=(DWORD)cap)n=(DWORD)cap-1;   /* truncated as Windows does */
        memcpy(out,name,n);out[n]=0;
    }
    free(reply_bytes);return n;
}
uint16_t W32API GlobalFindAtomA(const char *name){if((uintptr_t)name<=65535)return (uint16_t)(uintptr_t)name;return atom(W32R_ATOM_FIND,name,0);}
uint16_t W32API GlobalAddAtomA(const char *name){if((uintptr_t)name<=65535)return (uint16_t)(uintptr_t)name;return atom(W32R_ATOM_ADD,name,0);}
uint16_t W32API GlobalDeleteAtom(uint16_t id){atom(W32R_ATOM_DELETE,0,id);return 0;}
int W32API lstrcmpiA(const char *a,const char *b){return w32_stricmp(a,b);}
int W32API lstrcmpA(const char *a,const char *b){return strcmp(a,b);}   /* fixture strings are ASCII */
/* Test transport for version.dll; handles and file bytes use the same seam. */
#include "../../../sdk/win32/services/files.h"
int w32v_open(const void *name,int wide,struct w32v_file *f){assert(!wide);HANDLE h=CreateFileA(name,0x80000000,3,0,3,0,0);if(h==K32_INVALID)return 0;f->handle=(uintptr_t)h;f->size=GetFileSize(h,0);return 1;}
int w32v_read(struct w32v_file *f,uint32_t at,void *out,uint32_t bytes){DWORD got;if(SetFilePointer((HANDLE)f->handle,(LONG)at,0,0)!=at)return 0;return ReadFile((HANDLE)f->handle,out,bytes,&got,0) && got==bytes;}
void w32v_close(struct w32v_file *f){CloseHandle((HANDLE)f->handle);}
void w32r_last_error(uint32_t e){SetLastError(e);}
static void put_file(const char *name,const void *bytes,size_t size){char p[1024];path(p,name);if(read_only(p))return;parents(p);FILE *f=fopen(p,"wb");assert(f);assert(fwrite(bytes,1,size,f)==size);assert(!fclose(f));}
void host_app_shell_init(const char *),host_app_shell_done(void);
void app16_files_init(void) {
    peb.FastPebLock=&ini_lock;teb.ProcessEnvironmentBlock=&peb;w32_model_teb=&teb;RtlInitializeCriticalSection(&ini_lock);
    strcpy(root,"build/host/win16/app-production/fs-XXXXXX");assert(mkdtemp(root));
    /* The owner of the run finds (and removes) the disk even when the guest faults before APP16_FILES. */
    printf("APP16_FILES_ROOT %s\n",root);fflush(stdout);
    const char *disc=getenv("CIUKI_APP16_CDROM");cdrom=0;
    if(disc && *disc) {
        char link[1024],target[1024];snprintf(link,sizeof link,"%s/D",root);
        assert(realpath(disc,target));assert(!symlink(target,link));cdrom=1;
    }
    put_file("CIUKI.TXT","woof",4);
    /* A Windows 98 base-system file Program Manager's AddItem resolves a command against (the
     * Microsoft Setup Toolkit adds its help item as "winhelp <file>.hlp"): a stand-in image. */
    put_file("C:\\WINDOWS\\WINHELP.EXE","MZ winhelp stand-in",19);
    /* fx-inst-win16: the profile files every Windows 98 installation has. An InstallShield 3 engine renames SYSTEM.INI
     * to its backup before it adds a device driver and treats a missing file as a failed install (and rolls the
     * whole installation back). */
    {static const char system_ini[]="[boot]\r\nshell=Explorer.exe\r\n[386Enh]\r\nmouse=*vmouse\r\n[drivers]\r\nwave=mmsystem.dll\r\n";
     static const char win_ini[]="[windows]\r\nload=\r\nrun=\r\n[Desktop]\r\nWallpaper=(None)\r\n";
     put_file("C:\\WINDOWS\\SYSTEM.INI",system_ini,sizeof(system_ini)-1);put_file("C:\\WINDOWS\\WIN.INI",win_ini,sizeof(win_ini)-1);}
put_file("A:\\README.TXT","Classic computing, one woof at a time.\r\n",sizeof("Classic computing, one woof at a time.\r\n")-1);
    const uint8_t szdd[]={0x53,0x5a,0x44,0x44,0x88,0xf0,0x27,0x33,'A','E',4,0,0,0,15,'w','o','o','f'};
    put_file("A:\\NOTEPAD.EX_",szdd,sizeof(szdd));const char *dll=getenv("CIUKI_APP16_DLL");assert(dll);FILE *input=fopen(dll,"rb");assert(input);
    uint8_t compressed[65536];size_t dll_bytes=fread(compressed,1,sizeof(compressed),input);assert(feof(input));fclose(input);
    put_file("A:\\CIUKIDLL.DL_",compressed,dll_bytes);
    /* fx-bc-w16c round 4: CIUKI_APP16_MEDIA names a directory whose files
     * are the setup media in A:\ (SETUP.LST and LZ-compressed files). */
    const char *media=getenv("CIUKI_APP16_MEDIA"),*list=getenv("CIUKI_APP16_MEDIA_FILES");
    if(media && list) {
        char names[1024];snprintf(names,sizeof names,"%s",list);
        for(char *name=strtok(names,";");name;name=strtok(0,";")) {
            char from[1024],guest[300];snprintf(from,sizeof from,"%s/%s",media,name);snprintf(guest,sizeof guest,"A:\\%s",name);
            FILE *f=fopen(from,"rb");assert(f);static uint8_t bytes[8<<20];size_t n=fread(bytes,1,sizeof bytes,f);assert(feof(f));fclose(f);
            put_file(guest,bytes,n);
        }
    }
    /* CIUKI_APP16_WININI: the text of C:\\WINDOWS\\WIN.INI before the run (what the user of Windows 98 edits, e.g. the
     * [Compatibility] section of the Resource Kit, ch. 25); the behaviour under test stays in the host. */
    const char *winini=getenv("CIUKI_APP16_WININI");if(winini && *winini)put_file("C:\\WINDOWS\\WIN.INI",winini,strlen(winini));
    /* fx-hlacc3: CIUKI_APP16_SEED "guest|host;..." places host files on the fixture disk before the run (the
     * InstallShield deleter's response file C:\WINDOWS\_delis43.ini, without its 16-bit setup stub). */
    const char *seed=getenv("CIUKI_APP16_SEED");
    if(seed && *seed) {
        static char pairs[4096];snprintf(pairs,sizeof pairs,"%s",seed);
        for(char *pair=strtok(pairs,";");pair;pair=strtok(0,";")) {
            char *bar=strchr(pair,'|');assert(bar);*bar=0;
            FILE *f=fopen(bar+1,"rb");assert(f);static uint8_t bytes[1<<20];size_t n=fread(bytes,1,sizeof bytes,f);
            assert(feof(f));fclose(f);put_file(pair,bytes,n);
        }
    }
    struct cp_config config={.magic=CP_CONFIG_MAGIC,.version=1};struct cp_printer *p=&config.printers[0];
    p->present=1;p->driver=CP_POSTSCRIPT;strcpy(p->name,"Fixture printer");strcpy(p->port,"C:\\PRINT.PS");
    p->page=(struct cp_page){.width=612,.height=792,.left=18,.top=18,.right=18,.bottom=18,.copies=1};
    put_file("/WINDOWS/SPOOL/printers",&config,sizeof(config));
    CreateDirectoryA("C:\\WINDOWS\\Start Menu\\Programs",0);CreateDirectoryA("C:\\WINDOWS\\TEMP",0);
    CreateDirectoryA("C:\\WINDOWS\\SYSTEM",0);host_app_shell_init(root);
}
/* Places a fixture image on the guest disk, so that a program reading its
 * own module file (the Win386 supervisor reads the bound 32-bit image after
 * its NE header) finds it at its guest path. */
void app16_files_put(const char *guest,const void *bytes,size_t size) {
    char name[1024];path(name,guest);if(read_only(name))return;parents(name);
    FILE *f=fopen(name,"wb");assert(f);assert(fwrite(bytes,1,size,f)==size);assert(!fclose(f));
}
/* A file of the fixture disk, for the loader (WinExec of an expanded
 * engine). Returns a malloc'd copy or NULL. */
uint8_t *app16_files_get(const char *guest,size_t *size) {
    char name[1024];path(name,guest);FILE *f=fopen(name,"rb");if(!f)return 0;
    uint8_t *image=malloc(1<<20);size_t n=image?fread(image,1,1<<20,f):0;fclose(f);
    if(!n){free(image);return 0;}*size=n;return image;
}
/* The host path of a guest path and the root of the fixture disk (app16_snapshot.c). */
const char *app16_files_native(const char *guest,char out[1024]) {path(out,guest);return root;}
void app16_files_done(void) {
    for(unsigned i=0;i<128;i++)if(files[i]){fclose(files[i]);files[i]=0;}
    /* The Python owner removes this bounded temporary directory after assertions. */
    host_app_shell_done();printf("APP16_FILES %s\n",root);root[0]=0;
}
/* Root the production shell's native absolute paths in the fixture disk. */
#include "../../../apps/w32srv/shell.h"
static struct ws_fs shell_fs;
static const char *shell_path(const char *in,char out[1024]) {
    if(in[0]!='/')return in;
    snprintf(out,1024,"%s/C%s",root,in);app16_fold(out,strlen(root)+1);return out;   /* FAT names are case-insensitive */
}
static int shell_stat(void *o,const char *p,int *d,uint64_t *n){(void)o;char x[1024];return shell_fs.stat(shell_fs.opaque,shell_path(p,x),d,n);}
static int shell_mkdir(void *o,const char *p){(void)o;char x[1024];return shell_fs.mkdir(shell_fs.opaque,shell_path(p,x));}
static int shell_rmdir(void *o,const char *p){(void)o;char x[1024];return shell_fs.rmdir(shell_fs.opaque,shell_path(p,x));}
static int shell_unlink(void *o,const char *p){(void)o;char x[1024];return shell_fs.unlink(shell_fs.opaque,shell_path(p,x));}
static int shell_rename(void *o,const char *p,const char *q){(void)o;char x[1024],y[1024];return shell_fs.rename(shell_fs.opaque,shell_path(p,x),shell_path(q,y));}
static int shell_read(void *o,const char *p,uint8_t **d,size_t *n,size_t cap){(void)o;char x[1024];return shell_fs.read(shell_fs.opaque,shell_path(p,x),d,n,cap);}
static int shell_write(void *o,const char *p,const void *d,size_t n){(void)o;char x[1024];return shell_fs.write(shell_fs.opaque,shell_path(p,x),d,n);}
static int shell_list(void *o,const char *p,int(*cb)(void *,const char *,int),void *arg){(void)o;char x[1024];return shell_fs.list(shell_fs.opaque,shell_path(p,x),cb,arg);}
void app16_shell_fs(struct ws_fs *fs) {
    ws_posix_fs(&shell_fs);*fs=shell_fs;
    fs->stat=shell_stat;fs->mkdir=shell_mkdir;fs->rmdir=shell_rmdir;fs->unlink=shell_unlink;
    fs->rename=shell_rename;fs->read=shell_read;fs->write=shell_write;fs->list=shell_list;
}

/* The flat LZ32 provider uses the same file transport as native INI/version. */
int32_t W32API _lopen(const char *name,int32_t flags) {uintptr_t out;host_app_file(1,(uintptr_t)name,flags?0xc0000000u:0x80000000u,3,0,&out);return (int32_t)out;}
int32_t W32API _lcreat(const char *name,int32_t flags) {(void)flags;uintptr_t out;host_app_file(1,(uintptr_t)name,0x40000000,2,0,&out);return (int32_t)out;}
int32_t W32API _lclose(int32_t fd){uintptr_t out;return host_app_file(6,(uint32_t)fd,0,0,0,&out) && out?0:-1;}
int32_t W32API _llseek(int32_t fd,int32_t offset,int32_t origin){uintptr_t out;return host_app_file(4,(uint32_t)fd,(uint32_t)offset,(uint32_t)origin,0,&out)?(int32_t)out:-1;}
int32_t W32API _lread(int32_t fd,void *bytes,uint32_t n){uintptr_t out;DWORD got;return host_app_file(2,(uint32_t)fd,(uintptr_t)bytes,n,(uintptr_t)&got,&out) && out?(int32_t)got:-1;}
int32_t W32API _lwrite(int32_t fd,const void *bytes,uint32_t n){uintptr_t out;DWORD got;return host_app_file(5,(uint32_t)fd,(uintptr_t)bytes,n,(uintptr_t)&got,&out) && out?(int32_t)got:-1;}
int32_t W32API OpenFile(const char *name,void *of,uint32_t flags){(void)of;return flags&0x1000?_lcreat(name,0):_lopen(name,flags&3);}
void *w32lz_alloc(uint32_t n){return malloc(n?n:1);}
void w32lz_free(void *p){free(p);}
