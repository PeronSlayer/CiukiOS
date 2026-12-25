/* KERNEL operations that use flat shared services rather than native handles.
 * Heap, selector and task identities remain in runtime_kernel.c.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
static int eq(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return !*a && !*b;}
static void w16_copy_text(char *out,const char *in){while((*out++=*in++)!=0){}}
/* KERNEL.92 GetTempDrive and KERNEL.97 GetTempFileName, Wine 10.0
 * dlls/krnl386.exe16/file.c: GetTempDrive returns AL = the upper-case drive
 * letter of the temporary path, AH = ':' and DX = 1. GetTempFileName takes
 * drive 0 as the current drive; with TF_FORCEDRIVE (80h) and a valid drive
 * the file goes to that drive's root, otherwise to the temporary path. The
 * name is ~PREuuuu.TMP: '~', the first three prefix characters and four hex
 * digits (Windows 3.1 SDK, GetTempFileName: "drive:\path\~preuuuu.tmp";
 * Wine passes '~'+prefix to the Win32 call, which keeps only three
 * characters). unique 0 creates a new empty file; the result is the
 * number used. The 16-bit buffer is 144 bytes (Windows 3.1 SDK). */
static int temp_file(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    uintptr_t path_address=c->ops.resolve(c->opaque,"kernel32.dll","GetTempPathA");
    if(!path_address)return w16ui_fail(c,127,"win16-native-export-missing");
    typedef uint32_t (W32API *path_fn)(uint32_t,char *);
    char path[260];uint32_t n=((path_fn)path_address)(sizeof(path),path);
    if(!n || n>=sizeof(path))w16_copy_text(path,"C:\\");
    if(path[0]>='a' && path[0]<='z')path[0]-=32;
    if(e->ordinal==92){*out=(uint32_t)(uint8_t)path[0]|(uint32_t)':'<<8|1u<<16;return 1;}
    unsigned drive=a[0]&255;
    if(!(drive&0x7f)) {
        uintptr_t current=c->ops.resolve(c->opaque,"kernel32.dll","GetCurrentDirectoryA");
        char directory[260]="C:\\";
        if(current){typedef uint32_t (W32API *cd_fn)(uint32_t,char *);uint32_t m=((cd_fn)current)(sizeof(directory),directory);if(!m || m>=sizeof(directory))directory[0]='C';}
        drive|=(uint8_t)directory[0];
    }
    if(drive&0x80) {
        char root[]="A:\\";root[0]=(char)(drive&0x7f);
        if(root[0]>='a' && root[0]<='z')root[0]-=32;
        uintptr_t type=c->ops.resolve(c->opaque,"kernel32.dll","GetDriveTypeA");
        if(type && ((unsigned (W32API *)(const char *))type)(root)>1)w16_copy_text(path,root);
    }
    unsigned len=0;while(path[len])len++;
    const char *prefix=a[1]?w16ui_scope_string(c,s,a[1],0):"";
    if(a[1] && !prefix)return 0;
    unsigned prefix_len=0;while(prefix_len<3 && prefix[prefix_len])prefix_len++;
    unsigned separator=len && path[len-1]!='\\';
    /* Include '~', the four hex digits, extension and terminating NUL.
     * Refuse before touching path or creating an otherwise orphaned file. */
    if(len+separator+1+prefix_len+9>144)return w16ui_fail(c,206,"win16-tempfile-name-length");
    if(separator)path[len++]='\\';
    path[len++]='~';
    for(unsigned i=0;i<3 && prefix[i];i++)path[len++]=prefix[i];
    uintptr_t create=c->ops.resolve(c->opaque,"kernel32.dll","CreateFileA"),close=c->ops.resolve(c->opaque,"kernel32.dll","CloseHandle"),
        ticks=c->ops.resolve(c->opaque,"kernel32.dll","GetTickCount");
    if(!create || !close || !ticks)return w16ui_fail(c,127,"win16-native-export-missing");
    uint16_t unique=(uint16_t)a[2],start=unique?unique:(uint16_t)((uint32_t (W32API *)(void))ticks)();
    if(!start)start=1;
    for(uint32_t tries=0;tries<65535;tries++) {
        uint16_t number=(uint16_t)(((uint32_t)start+tries-1)%65535+1);
        for(unsigned i=0;i<4;i++)path[len+i]="0123456789ABCDEF"[(number>>(12-i*4))&15];
        w16_copy_text(path+len+4,".TMP");
        if(!unique) {
            typedef HANDLE (W32API *create_fn)(const char *,uint32_t,uint32_t,void *,uint32_t,uint32_t,HANDLE);
            HANDLE h=((create_fn)create)(path,0x40000000u,0,0,1,128,0);
            if(h==(HANDLE)(intptr_t)-1 || !h) {
                uintptr_t last=c->ops.resolve(c->opaque,"kernel32.dll","GetLastError");
                uint32_t error=last?((uint32_t (W32API *)(void))last)():80;
                if(error==80 || error==183)continue;
                *out=0;return 1;
            }
            ((int (W32API *)(HANDLE))close)(h);
        }
        unsigned total=len+9;
        if(!w16ui_write(c,a[3],path,total))return 0;
        *out=number;return 1;
    }
    *out=0;return 1;
}
int w16ui_kernel_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                         struct w16ui_scope *s,uintptr_t *out) {
    const char *name=e->name;
    if(e->ordinal>=216 && e->ordinal<=227)return w16ui_registry16(c,e,a,s,out);   /* fx-win16beta: shell.c */
    if(eq(name,"lstrcpy") || eq(name,"lstrcat") || eq(name,"lstrcpyn")) {
        int bounded=eq(name,"lstrcpyn");
        /* fx-inst-win16: a null (selector 0) destination or source: Wine 10.0 dlls/krnl386.exe16/kernel.c
         * lstrcpy16/lstrcat16/lstrcpyn16 call KERNEL32 lstrcpyA/lstrcatA/lstrcpynA, which catch the access
         * violation and return NULL, so the Win16 call answers 0 (ACME's SETUP passes a NULL source here
         * when a PowerPoint profile string is absent). */
        if(!(a[0]>>16) || !(a[1]>>16)){*out=0;return 1;}
        uint32_t n=0,offset=0,capacity=bounded?a[2]:65536u-(a[0]&65535);
        if(!capacity){*out=a[0];return 1;}
        const char *input=0;
        if(bounded) {
            char *copy=w16ui_scope_block(c,s,capacity);if(!copy)return 0;
            unsigned limit=65536u-(a[1]&65535),i=0;
            for(;i+1<capacity;i++) {
                if(i==limit || !w16ui_read(c,a[1]+i,copy+i,1))return w16ui_fail(c,487,"win16-string-input-range");
                if(!copy[i])break;
            }
            copy[i]=0;input=copy;
        } else input=w16ui_scope_string(c,s,a[1],0);
        if(!input)return 0;
        if(eq(name,"lstrcat")) {
            const char *prefix=w16ui_scope_string(c,s,a[0],0);if(!prefix)return 0;
            while(prefix[offset])offset++;
        }
        while(input[n])n++;
        if(bounded && n>=capacity)n=capacity-1;
        if(offset>65535u-(a[0]&65535) || n+1>65536u-(a[0]&65535)-offset)
            return w16ui_fail(c,487,"win16-string-output-range");
        if(!w16ui_write(c,a[0]+offset,input,n))return 0;
        const char zero=0;
        if(!w16ui_write(c,a[0]+offset+n,&zero,1))return 0;
        *out=a[0];return 1;
    }
    if(eq(name,"GetDriveType")) {
        char root[]="A:\\";
        if(a[0]>25){*out=0;return 1;}root[0]+=(char)a[0];
        uintptr_t address=c->ops.resolve(c->opaque,"kernel32.dll","GetDriveTypeA");
        if(!address)return w16ui_fail(c,127,"win16-native-export-missing");
        typedef unsigned (W32API *fn)(const char *);
        unsigned type=((fn)address)(root);*out=type<2?0:type==5?3:type;return 1;
    }
    if(eq(name,"GetTempDrive") || eq(name,"GetTempFileName"))return temp_file(c,e,a,s,out);
    uint32_t result;
    if(!c->ops.kernel)return w16ui_fail(c,50,"win16-kernel-runtime-unbound");
    if(!c->ops.kernel(c->opaque,e->ordinal,a,&result))return 0;
    *out=result;return 1;
}
