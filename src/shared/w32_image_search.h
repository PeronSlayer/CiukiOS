/* fx-instacc round 4 (finding 4): the one CreateProcess image resolver of
 * CiukiOS, shared by kernel32's CreateProcessA (the command line's module
 * token, sdk/win32/kernel32/process.c), the kernel's image search
 * (src/kernel/proc/win32/process.c executable()) and the REGISTRY broker's
 * restart journals (apps/registry/restart_work.c), which bind at admission
 * the very file a launch would open and hand it over separately.
 *
 * Header-only, freestanding (no libc): kernel, Win32 DLL and service builds.
 * Sources: Microsoft Learn, CreateProcessA ("the first white space-delimited
 * token of the command line specifies the module name ... the function
 * tries to interpret the string as c:\program.exe, c:\program files\sub.exe,
 * ..."; lpApplicationName set: "the function does not use the search
 * path"); Wine 10.0 dlls/kernelbase/process.c get_file_name (the unquoted
 * word-by-word retry); the search order is the kernel's (process.c,
 * fx-installcompat/fx-inst-engines/fx-dllcache2), unchanged by this move.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_SHARED_W32_IMAGE_SEARCH_H
#define CIUKI_SHARED_W32_IMAGE_SEARCH_H
#include <stdint.h>

#ifndef W32_IMAGE_PATH_BYTES
#define W32_IMAGE_PATH_BYTES 778u   /* the kernel's FS_PATH_BYTES (259 UTF-8 characters) */
#endif
/* The includer's errno numbering (kernel abi.h, libc); CiukiOS uses the
 * Linux numbers, which the fallbacks repeat for errno-less builds. */
#ifdef ENOENT
#define W32_IMAGE_ENOENT ENOENT
#else
#define W32_IMAGE_ENOENT 2
#endif
#ifdef ENAMETOOLONG
#define W32_IMAGE_ENAMETOOLONG ENAMETOOLONG
#else
#define W32_IMAGE_ENAMETOOLONG 36
#endif

static inline unsigned w32_image_strlen(const char *s){unsigned n=0;while(s[n])n++;return n;}
static inline int w32_image_blank(char c){return c==' '||c=='\t';}

/* The module token of a command line when lpApplicationName is NULL
 * (kernel32): leading blanks skipped; a quoted token runs to its closing
 * quote (or the end), an unquoted one to the first blank. start and end bound
 * the token's characters (quotes excluded). 0, or 2 (ERROR_FILE_NOT_FOUND)
 * for an empty token. */
static inline unsigned w32_command_token(const char *command,const char **start,const char **end,int *quoted)
{
    const char *q=command;
    while(w32_image_blank(*q))q++;
    *quoted=*q=='"';
    if(*quoted)q++;
    *start=q;
    while(*q&&(*quoted?*q!='"':!w32_image_blank(*q)))q++;
    *end=q;
    return *end==*start?2u:0u;
}
/* kernel32's retry of an unquoted token that named no file (errors 2/3):
 * the token grows to the end of the next blank-separated word. 1 when it
 * grew, 0 when nothing follows (or the token was quoted). */
static inline int w32_command_extend(const char **end,int quoted)
{
    if(quoted)return 0;
    const char *q=*end;
    while(w32_image_blank(*q))q++;
    if(!*q)return 0;
    while(*q&&!w32_image_blank(*q))q++;
    *end=q;return 1;
}

/* fx-instacc round 5 (D8): the command line kernel32's NULL-application
 * path hands the child once its retry found the module only after a word
 * split: the module quoted, then the rest unchanged ("build a new
 * command-line with quotes", Wine 10.0 dlls/kernelbase/process.c
 * get_file_name: L"\"%s\"%s"). module/n: the module's characters; rest: what
 * follows them. 0, or -ENAMETOOLONG when out (cap bytes) is too small. */
static inline int w32_command_quote(const char *module,unsigned n,const char *rest,char *out,unsigned cap)
{
    unsigned k=w32_image_strlen(rest);
    if(n+k+3>cap)return -W32_IMAGE_ENAMETOOLONG;
    unsigned at=0;out[at++]='"';
    for(unsigned i=0;i<n;i++)out[at++]=module[i];
    out[at++]='"';
    for(unsigned i=0;i<=k;i++)out[at++]=rest[i];
    return 0;
}

/* PATH is part of the ACP environment; image/loader path records are UTF-8.
 * Mapping: Microsoft CP1252 table, Unicode vendor mapping dated 1998-04-15.
 * 0, or -ENAMETOOLONG (negative W32_IMAGE_ENAMETOOLONG) when out is full. */
static inline int w32_acp_utf8(const char *text,unsigned n,char *out,unsigned cap)
{
    static const uint16_t specials[32]={
        0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
        0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,
        0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
        0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
    unsigned at=0;
    for(unsigned i=0;i<n;i++){
        unsigned c=(uint8_t)text[i];if(c>=128&&c<160)c=specials[c-128];
        unsigned take=c<128?1:c<2048?2:3;
        if(at+take>=cap)return -W32_IMAGE_ENAMETOOLONG;
        if(take==3)out[at++]=(char)(0xe0|(c>>12));
        if(take>=2)out[at++]=(char)((take==2?0xc0:0x80)|((c>>6)&(take==2?31:63)));
        out[at++]=(char)(take==1?c:0x80|(c&63));
    }
    if(at>=cap)return -W32_IMAGE_ENAMETOOLONG;
    out[at]=0;return 0;
}

/* The candidates of one image name, in the kernel's order:
 *  1. an extension-less builtin native name ("/Programs/ciuknote": one
 *     leading slash) as given;
 *  2. ".exe" appended when the name has no extension;
 *  3. a name with a drive, a colon or a separator: that name only;
 *  4. otherwise the parent's application directory, the current directory
 *     (the bare name), C:\WINDOWS\SYSTEM, C:\WINDOWS, then each PATH entry
 *     (ACP, converted to UTF-8).
 * The caller opens each candidate; an open that fails with anything but
 * ENOENT/ENOTDIR ends the search with that error, as does a candidate this
 * iterator cannot build (-ENAMETOOLONG). */
struct w32_image_search {
    char name[W32_IMAGE_PATH_BYTES];
    const char *app_dir; unsigned app_dir_len;  /* the parent image path up to its last separator (included), or 0 */
    const char *path_env;                       /* the PATH value (ACP), NULL for none */
    const char *path_at;
    unsigned step, length;
    int explicit_name, extension, native;
    int exact;   /* fx-instacc round 5 (D9): lpApplicationName mode, one candidate */
};
/* 0, -ENOENT (empty or too long: the kernel's answer) or -ENAMETOOLONG. */
static inline int w32_image_begin(struct w32_image_search *s,const char *image,const char *parent_image,const char *path_env)
{
    unsigned n=w32_image_strlen(image);
    s->step=0;s->path_env=path_env;s->path_at=0;s->app_dir=0;s->app_dir_len=0;
    if(!n||n>=sizeof(s->name))return -W32_IMAGE_ENOENT;
    for(unsigned i=0;i<=n;i++)s->name[i]=image[i];
    s->explicit_name=0;s->extension=0;
    for(unsigned i=0;i<n;i++){
        if(image[i]=='/'||image[i]=='\\'||image[i]==':'){s->explicit_name=1;s->extension=0;}
        if(image[i]=='.')s->extension=1;
    }
    s->native=!s->extension&&image[0]=='/'&&image[1]!='/'&&image[1]!='\\';
    s->length=n;s->exact=0;
    if(parent_image){
        unsigned last=0;
        for(unsigned i=0;parent_image[i];i++)if(parent_image[i]=='/'||parent_image[i]=='\\')last=i+1;
        if(last){s->app_dir=parent_image;s->app_dir_len=last;}
    }
    return 0;
}
/* fx-instacc round 5 (D9): CreateProcess with lpApplicationName: "In the
 * case of a partial name, the function uses the current drive and current
 * directory to complete the specification. The function will not use the
 * search path. This parameter must include the file name extension; no
 * default extension is assumed." (Microsoft Learn, CreateProcessA). The one
 * candidate is the name as given; the kernel opens a relative name in the
 * caller's current directory. */
static inline int w32_image_begin_exact(struct w32_image_search *s,const char *image)
{
    int e=w32_image_begin(s,image,0,0);
    if(!e)s->exact=1;
    return e;
}
static inline int w32_image_join(const char *dir,unsigned n,const char *name,char *out,unsigned cap)
{
    unsigned k=w32_image_strlen(name);
    if(n+k+2>=cap)return -W32_IMAGE_ENAMETOOLONG;
    for(unsigned i=0;i<n;i++)out[i]=dir[i];
    if(n&&out[n-1]!='/'&&out[n-1]!='\\')out[n++]='\\';
    for(unsigned i=0;i<=k;i++)out[n+i]=name[i];
    return 1;
}
/* 1 with the next candidate in out, 0 when none is left, or a negative
 * error that ends the search (-ENAMETOOLONG). cap is at least
 * W32_IMAGE_PATH_BYTES. */
static inline int w32_image_next(struct w32_image_search *s,char *out,unsigned cap)
{
    if(cap<W32_IMAGE_PATH_BYTES)return -W32_IMAGE_ENAMETOOLONG;
    if(s->exact){
        if(s->step++)return 0;
        for(unsigned i=0;i<=s->length;i++)out[i]=s->name[i];
        return 1;
    }
    for(;;){
        unsigned step=s->step++;
        if(step==0){
            if(s->native){for(unsigned i=0;i<=s->length;i++)out[i]=s->name[i];return 1;}
            continue;
        }
        if(step==1){
            if(!s->extension){
                if(s->length+4>=sizeof(s->name))return -W32_IMAGE_ENAMETOOLONG;
                s->name[s->length]='.';s->name[s->length+1]='e';s->name[s->length+2]='x';s->name[s->length+3]='e';
                s->name[s->length+4]=0;s->length+=4;
            }
            if(s->explicit_name){for(unsigned i=0;i<=s->length;i++)out[i]=s->name[i];s->step=100;return 1;}
            continue;
        }
        if(step==2){if(!s->app_dir)continue;return w32_image_join(s->app_dir,s->app_dir_len,s->name,out,cap);}
        if(step==3)return w32_image_join("",0,s->name,out,cap);
        if(step==4)return w32_image_join("C:\\WINDOWS\\SYSTEM",17,s->name,out,cap);
        if(step==5)return w32_image_join("C:\\WINDOWS",10,s->name,out,cap);
        if(step==6){s->path_at=s->path_env;s->step=7;}
        if(s->step==7||step==7){
            s->step=7;
            if(!s->path_at||!*s->path_at){s->step=100;return 0;}
            const char *start=s->path_at,*q=start;
            while(*q&&*q!=';')q++;
            s->path_at=*q?q+1:q;
            char directory[W32_IMAGE_PATH_BYTES];
            int e=w32_acp_utf8(start,(unsigned)(q-start),directory,sizeof(directory));
            if(e)return e;
            return w32_image_join(directory,w32_image_strlen(directory),s->name,out,cap);
        }
        return 0;
    }
}
#endif
