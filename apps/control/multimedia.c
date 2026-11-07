/* Actual installed PE driver modules, not a hardcoded promise of codecs.
 * Original installers own installation; Configure calls the selected module's
 * DriverProc in the Win32 personality. SPDX-License-Identifier: MIT */
#include "multimedia.h"
#include "../../sdk/pe/pe.h"
#include <dirent.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
static const void *span(const struct pe_image *pe,uint32_t rva,uint32_t n)
{
    if(rva<pe->headers && n<=pe->headers-rva && rva<=pe->file_size && n<=pe->file_size-rva)return pe->file+rva;
    for(unsigned i=0;i<pe->section_count;i++) {const struct pe_section *s=&pe->sections[i];if(rva<s->rva)continue;uint32_t at=rva-s->rva;
        if(at<=s->raw && n<=s->raw-at && s->offset<=pe->file_size && at<=pe->file_size-s->offset && n<=pe->file_size-s->offset-at)return pe->file+s->offset+at;}
    return NULL;
}
static int driver(const char *path,struct cp_mm_codec *out)
{
    FILE *f=fopen(path,"rb");if(!f)return -errno;int e=0;
    if(fseek(f,0,SEEK_END))e=-EIO;long n=e ? -1 : ftell(f);
    if(n<128 || n>8*1024*1024)e=-EINVAL;
    uint8_t *data=e ? NULL : malloc((size_t)n);struct pe_image *pe=calloc(1,sizeof(*pe));
    if(!e && (!data || !pe))e=-ENOMEM;
    if(!e && (fseek(f,0,SEEK_SET) || fread(data,1,(size_t)n,f)!=(size_t)n))e=-EIO;
    if(fclose(f) && !e)e=-EIO;struct pe_error *error=calloc(1,sizeof(*error));if(!error && !e)e=-ENOMEM;
    if(!e && !pe_parse(pe,data,(uint32_t)n,error,NULL))e=-EINVAL;
    bool found=false;
    if(!e) {
        const uint8_t *export=span(pe,pe->dirs[0].rva,40);
        if(export && pe->dirs[0].rva && pe->dirs[0].size>=40) {
            uint32_t count=pe_u32(export+24),rva=pe_u32(export+32),functions=pe_u32(export+20);
            const uint8_t *addresses=functions<=4096 ? span(pe,pe_u32(export+28),functions*4) : NULL;
            const uint8_t *ordinals=count<=4096 ? span(pe,pe_u32(export+36),count*2) : NULL;
            if(count>4096 || !functions || !addresses || !ordinals || rva>UINT32_MAX-count*4)e=-EINVAL;
            for(unsigned i=0;!e && i<count;i++) {
                const uint8_t *entry=span(pe,rva+4*i,4);if(!entry) {e=-EINVAL;break;}
                const char *name=span(pe,pe_u32(entry),11);
                if(name && !memcmp(name,"DriverProc",11)) {
                    unsigned ordinal=pe_u16(ordinals+2*i);if(ordinal>=functions) {e=-EINVAL;break;}
                    uint32_t function=pe_u32(addresses+4*ordinal);
                    if(function && span(pe,function,1))for(unsigned k=0;k<pe->section_count;k++) {
                        const struct pe_section *section=&pe->sections[k];
                        if(function>=section->rva && function-section->rva<section->span && (section->flags&0x20000000u))found=true;
                    }
                    break;
                }
            }
        }
        if(!e && !found)e=-ENOENT;
        if(!e) {out->bytes=(uint32_t)n;out->image_bytes=pe->size;}
    }
    free(error);free(pe);free(data);return e;
}
static int compare(const void *a,const void *b) {return strcasecmp(((const struct cp_mm_codec *)a)->name,((const struct cp_mm_codec *)b)->name);}
int cp_mm_catalog(const char *root,struct cp_mm_view *out)
{
    memset(out,0,sizeof(*out));const char *dirs[]={"/System/Win32","/WINDOWS/SYSTEM","/WINDOWS/SYSTEM32"};
    for(unsigned d=0;d<3;d++) {
        char path[600];if(snprintf(path,sizeof(path),"%s%s",root ? root : "",dirs[d])>=(int)sizeof(path))return out->error=-ENAMETOOLONG;
        DIR *dir=opendir(path);if(!dir) {if(errno==ENOENT)continue;return out->error=-errno;}
        struct dirent *entry;
        while((entry=readdir(dir))) {
            const char *ext=strrchr(entry->d_name,'.');if(!ext || (strcasecmp(ext,".dll") && strcasecmp(ext,".acm") && strcasecmp(ext,".drv")))continue;
            if(strlen(entry->d_name)>=64 || strchr(entry->d_name,'/') || strchr(entry->d_name,'\\') || strchr(entry->d_name,'"'))continue;
            char file[900];if(snprintf(file,sizeof(file),"%s/%s",path,entry->d_name)>=(int)sizeof(file))continue;
            struct cp_mm_codec item={0};int e=driver(file,&item);if(e) {if(e==-ENOMEM) {closedir(dir);return out->error=e;}continue;}
            if(out->count==CP_MM_CODECS) {closedir(dir);return out->error=-EOVERFLOW;}
            snprintf(item.name,sizeof(item.name),"%s",entry->d_name);snprintf(item.path,sizeof(item.path),"%s/%s",dirs[d],entry->d_name);item.builtin=d==0;
            out->codecs[out->count++]=item;
        }
        closedir(dir);
    }
    qsort(out->codecs,out->count,sizeof(out->codecs[0]),compare);return 0;
}
