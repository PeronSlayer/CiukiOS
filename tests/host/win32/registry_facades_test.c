/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../../../sdk/win32/services/files.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
extern uint32_t GetFileVersionInfoSizeA(const char *,uint32_t *);
extern int GetFileVersionInfoA(const char *,uint32_t,uint32_t,void *);
extern int VerQueryValueA(const void *,const char *,void **,uint32_t *);
extern int VerQueryValueW(const void *,const WCHAR *,void **,uint32_t *);
extern uint32_t VerFindFileA(uint32_t,const char *,const char *,const char *,char *,uint32_t *,char *,uint32_t *);
extern uint32_t GetFileVersionInfoSizeW(const WCHAR *,uint32_t *);
extern int GetFileVersionInfoW(const WCHAR *,uint32_t,uint32_t,void *);
extern uint32_t last_error_value(void);
extern int w32lz_decode(const uint8_t *,uint32_t,uint8_t **,uint32_t *,char *);
extern int32_t LZOpenFileA(char *,void *,uint32_t);
extern int32_t LZRead(int32_t,char *,int32_t);
extern int32_t LZSeek(int32_t,int32_t,int32_t);
extern int32_t LZCopy(int32_t,int32_t);
extern int32_t LZInit(int32_t);
extern void LZClose(int32_t);
extern int GetExpandedNameA(char *,char *);
/* fx-inst-sysfacts: the loader's builtin table in the host model: VERSION.DLL
 * is a builtin at 4.10.2222 (Windows 98 SE). */
int w32_builtin_version(const char *path,uint16_t out[4])
{
    const char *base=path;for(const char *p=path;*p;p++)if(*p=='\\'||*p=='/')base=p+1;
    if(strcasecmp(base,"version.dll"))return 0;
    out[0]=4;out[1]=10;out[2]=0;out[3]=2222;return 1;
}
static void builtin_paths(void)
{
    uint8_t b[256];void *out;uint32_t n,h;
    static const char *const system[]={"version.dll","C:\\WINDOWS\\SYSTEM\\VERSION.DLL","c:/windows/system32/version.dll",
                                       "C:\\System\\Win32\\version.dll","C:\\CiukiOS\\System\\Win32\\version.dll"};
    for(unsigned i=0;i<sizeof(system)/sizeof(*system);i++){
        assert(GetFileVersionInfoSizeA(system[i],&h)==192);
        assert(GetFileVersionInfoA(system[i],0,sizeof(b),b)&&VerQueryValueA(b,"\\",&out,&n)&&n==52);
        assert(w32_u32((uint8_t *)out+8)==(4u<<16|10u)&&w32_u32((uint8_t *)out+12)==2222u);
    }
    /* A bundled copy elsewhere is the file itself (absent here: not found). */
    assert(!GetFileVersionInfoSizeA("Z:\\REDIST\\VERSION.DLL",&h));
    assert(!GetFileVersionInfoSizeA("C:\\WINDOWS\\SYSTEMX\\VERSION.DLL",&h));
}
void version_tests(const char *image)
{
    builtin_paths();
    uint32_t ignored=99,size=GetFileVersionInfoSizeA(image,&ignored);assert(size>100&&ignored==0);
    uint8_t *bytes=malloc(size);assert(bytes);
    /* fx-installers: Microsoft Learn GetFileVersionInfo truncates to a short buffer. */
    memset(bytes,0xcc,size);assert(GetFileVersionInfoA(image,0,4,bytes)&&bytes[4]==0xcc);assert(GetFileVersionInfoA(image,0,size,bytes));
    void *out=NULL;uint32_t n=0;assert(VerQueryValueA(bytes,"\\",&out,&n));assert(n==52&&w32_u32(out)==0xfeef04bd);
    assert(VerQueryValueA(bytes,"\\StringFileInfo\\040904E4\\ProductName",&out,&n));assert(!strcmp(out,"CiukiOS"));assert(n==8);
    assert(VerQueryValueA(bytes,"\\VarFileInfo\\Translation",&out,&n));assert(n==4&&w32_u16(out)==0x409&&w32_u16((uint8_t *)out+2)==1252);
    assert(!VerQueryValueA(bytes,"\\Missing",&out,&n));assert(!VerQueryValueA(NULL,"\\",&out,&n));
    /* fx-installers: a missing key leaves the outputs (Wine test_VerQueryValueA, 1813). */
    void *kept=(void *)bytes;uint32_t kept_n=77;assert(!VerQueryValueA(bytes,"\\StringFileInfo\\040904E4\\Nothing",&kept,&kept_n)&&last_error_value()==1813&&kept==(void *)bytes&&kept_n==77);
    /* A copied block (not filled by GetFileVersionInfo) still answers its
     * strings, as Windows 98 converts in place; repeated queries share one conversion. */
    uint16_t whole=w32_u16(bytes);uint8_t *copy=malloc(whole);assert(copy);memcpy(copy,bytes,whole);
    void *first=NULL,*second=NULL;
    assert(VerQueryValueA(copy,"\\StringFileInfo\\040904E4\\ProductName",&first,&n)&&n==8&&!strcmp(first,"CiukiOS"));
    assert(VerQueryValueA(copy,"\\StringFileInfo\\040904e4\\productname",&second,&n)&&second==first);
    /* An empty text value is an empty string for A and W (key's NUL). */
    {
        uint32_t at=0;struct {uint32_t start,value;} found={0,0};
        for(at=0;at+8<whole;at+=2){ /* the ProductName leaf: "ProductName\0" in UTF-16 */
            static const char key[]="ProductName";unsigned k=0;for(;key[k]&&w32_u16(copy+at+6+k*2)==(uint8_t)key[k];k++){}
            if(!key[k]&&!w32_u16(copy+at+6+k*2)&&w32_u16(copy+at+4)==1){found.start=at;found.value=(at+6+k*2+2+3)&~3u;break;}
        }
        assert(found.start);w32_put16(copy+found.start+2,0);
        WCHAR wide_key[]={'\\','S','t','r','i','n','g','F','i','l','e','I','n','f','o','\\','0','4','0','9','0','4','E','4','\\','P','r','o','d','u','c','t','N','a','m','e',0};
        void *empty=NULL;assert(VerQueryValueW(copy,wide_key,&empty,&n)&&n==0&&!w32_u16(empty)&&(uint8_t *)empty<copy+found.value);
        assert(VerQueryValueA(copy,"\\StringFileInfo\\040904E4\\ProductName",&empty,&n)&&n==0&&!*(char *)empty);
    }
    free(copy);
    WCHAR root[]={'\\',0};assert(VerQueryValueW(bytes,root,&out,&n)&&n==52);
    uint16_t old=w32_u16(bytes);w32_put16(bytes,6);assert(!VerQueryValueW(bytes,root,&out,&n));w32_put16(bytes,old);
    char cur[260],dest[260];uint32_t cl=sizeof(cur),dl=sizeof(dest);
    assert(!VerFindFileA(0,"absent.dll","C:\\WINDOWS","C:\\Game",cur,&cl,dest,&dl));assert(!cur[0]&&cl==1);assert(!strcmp(dest,"C:\\Game"));
    cl=dl=1;assert(VerFindFileA(1,"absent.dll","C:\\WINDOWS","C:\\Game",cur,&cl,dest,&dl)&4);
    /* f5-20A: the Unicode entry points the reused Wine DLLs import open the
     * file through the ANSI path (ACP 1252) and answer like the ANSI ones. */
    WCHAR wide[1024];unsigned i=0;for(;image[i];i++)wide[i]=(uint8_t)image[i];wide[i]=0;
    assert(GetFileVersionInfoSizeW(wide,&ignored)==size);
    uint8_t *again=malloc(size),*fresh=malloc(size);
    assert(again&&fresh&&GetFileVersionInfoA(image,0,size,fresh)&&GetFileVersionInfoW(wide,0,size,again)&&!memcmp(again,fresh,size));free(fresh);
    assert(GetFileVersionInfoW(wide,0,4,again)&&!memcmp(again,bytes,4));
    WCHAR beyond[]={'C',':','\\',0x4e00,'.','d','l','l',0};
    assert(!GetFileVersionInfoSizeW(beyond,&ignored)&&last_error_value()==123);
    WCHAR euro[]={'C',':','\\',0x20ac,'.','d','l','l',0};
    w32r_last_error(0);assert(!GetFileVersionInfoSizeW(euro,&ignored)&&last_error_value()!=123);
    free(again);
    free(bytes);
}
static uint8_t *load(const char *path,uint32_t *n)
{
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long size=ftell(f);assert(size>=0&&size<1000000);*n=(uint32_t)size;rewind(f);
    uint8_t *b=malloc(*n?*n:1);assert(b);assert(fread(b,1,*n,f)==*n);fclose(f);return b;
}
void lz_tests(const char *dir)
{
    char path[1024];uint8_t *data,*out;uint32_t size,expanded;
    const char *names[]={"szdd.bin","kwaj0.bin","kwaj1.bin","kwaj2.bin","kwaj3.bin","kwaj4.bin"};
    for(unsigned i=0;i<6;i++){
        snprintf(path,sizeof(path),"%s/%s",dir,names[i]);data=load(path,&size);
        int result=w32lz_decode(data,size,&out,&expanded,NULL);if(result)fprintf(stderr,"decode %s: %d\n",names[i],result);
        assert(!result);assert(expanded==5&&!memcmp(out,"hello",5));free(out);
        for(uint32_t cut=0;cut<size;cut++){
            int e=w32lz_decode(data,cut,&out,&expanded,NULL);if(e>=0)fprintf(stderr,"truncate %s at %u/%u\n",names[i],cut,size);assert(e<0);free(out);
        }
        free(data);
    }
    snprintf(path,sizeof(path),"%s/szdd.bin",dir);uint8_t ofs[136];int32_t h=LZOpenFileA(path,ofs,0);assert(h>=0x400);
    char bytes[16];assert(LZRead(h,bytes,2)==2&&!memcmp(bytes,"he",2));assert(LZSeek(h,-1,1)==1);assert(LZRead(h,bytes,4)==4&&!memcmp(bytes,"ello",4));
    assert(LZRead(h,bytes,1)==0);assert(LZSeek(h,-6,2)==-7);assert(LZRead(h,bytes,-1)==-7);assert(LZSeek(h,0,0)==0);
    char output[1024];snprintf(output,sizeof(output),"%s/expanded.txt",dir);int fd=open(output,O_RDWR|O_CREAT|O_TRUNC,0600);assert(fd>=0);assert(LZCopy(h,fd)==5);assert(lseek(fd,0,SEEK_SET)==0);assert(read(fd,bytes,5)==5&&!memcmp(bytes,"hello",5));close(fd);LZClose(h);assert(LZRead(h,bytes,1)==-1);
    fd=open(output,O_RDONLY);assert(fd>=0&&LZInit(fd)==fd);LZClose(fd);
    snprintf(path,sizeof(path),"%s/file.tx_",dir);assert(GetExpandedNameA(path,output)>0);assert(strstr(output,"file.txt"));
    /* fx-installers: Microsoft Learn LZOpenFile retries the compressed
     * name (last extension character '_') when the expanded one is absent. */
    snprintf(path,sizeof(path),"%s/file.txt",dir);unlink(path);
    h=LZOpenFileA(path,ofs,0);assert(h>=0x400);assert(LZRead(h,bytes,5)==5&&!memcmp(bytes,"hello",5));LZClose(h);
    snprintf(path,sizeof(path),"%s/absent.dll",dir);assert(LZOpenFileA(path,ofs,0)<0);
    /* An uncompressed name keeps its form; a compressed name without an extension too. */
    snprintf(path,sizeof(path),"%s/szdd.bin",dir);assert(GetExpandedNameA(path,output)>0&&!strcmp(output,path));
}
/* fx-installers: a 16-bit NE image with a Windows 3.1 version resource
 * (RT_VERSION 0x8010 in the NE resource table). */
void version16_tests(const char *dir)
{
    uint8_t f[1024];memset(f,0,sizeof(f));f[0]='M';f[1]='Z';w32_put32(f+60,64);
    uint8_t *ne=f+64;ne[0]='N';ne[1]='E';w32_put16(ne+0x24,64);w32_put16(ne+0x26,64+2+8+12+2);
    uint8_t *rt=ne+64;w32_put16(rt,4);                /* alignment shift 4: 16-byte units */
    w32_put16(rt+2,0x8010);w32_put16(rt+4,1);          /* RT_VERSION, one resource */
    /* the block at file offset 512 = 32 units */
    uint8_t *v=f+512;uint32_t at=0;
    #define PUT_BLOCK(start,key,vlen) do{w32_put16(v+(start)+2,(uint16_t)(vlen));memcpy(v+(start)+4,key,strlen(key)+1);}while(0)
    PUT_BLOCK(0,"VS_VERSION_INFO",52);at=(4+16+3)&~3u;      /* value at 20 */
    w32_put32(v+at,0xfeef04bdu);w32_put32(v+at+4,0x10000);w32_put32(v+at+8,0x00030000);w32_put32(v+at+12,0x00000005);
    uint32_t sfi=(at+52+3)&~3u;PUT_BLOCK(sfi,"StringFileInfo",0);uint32_t table=(sfi+4+15+3)&~3u;
    PUT_BLOCK(table,"040904E4",0);uint32_t leaf=(table+4+9+3)&~3u;
    PUT_BLOCK(leaf,"FileVersion",4);uint32_t value=(leaf+4+12+3)&~3u;memcpy(v+value,"3.0",4);uint32_t leaf_end=value+4;
    w32_put16(v+leaf,(uint16_t)(leaf_end-leaf));w32_put16(v+table,(uint16_t)(leaf_end-table));w32_put16(v+sfi,(uint16_t)(leaf_end-sfi));
    uint32_t vfi=(leaf_end+3)&~3u;PUT_BLOCK(vfi,"VarFileInfo",0);uint32_t tr=(vfi+4+12+3)&~3u;
    PUT_BLOCK(tr,"Translation",4);uint32_t trv=(tr+4+12+3)&~3u;w32_put16(v+trv,0x409);w32_put16(v+trv+2,1252);
    w32_put16(v+tr,(uint16_t)(trv+4-tr));w32_put16(v+vfi,(uint16_t)(trv+4-vfi));w32_put16(v,(uint16_t)(trv+4));
    #undef PUT_BLOCK
    uint32_t total=trv+4;w32_put16(rt+10,32);w32_put16(rt+12,(uint16_t)((total+15)/16));w32_put16(rt+16,0x8001);
    char path[1024];snprintf(path,sizeof(path),"%s/_SETUP16.DLL",dir);
    FILE *out=fopen(path,"wb");assert(out&&fwrite(f,1,sizeof(f),out)==sizeof(f));fclose(out);
    uint32_t handle=9,size=GetFileVersionInfoSizeA(path,&handle);assert(size>=total&&!handle);
    uint8_t *b=malloc(size);assert(b&&GetFileVersionInfoA(path,0,size,b));
    void *p=NULL;uint32_t n=0;
    assert(VerQueryValueA(b,"\\",&p,&n)&&n==52&&w32_u32(p)==0xfeef04bdu&&w32_u32((uint8_t *)p+8)==0x30000);
    assert(VerQueryValueA(b,"\\StringFileInfo\\040904e4\\FileVersion",&p,&n)&&n==4&&!strcmp(p,"3.0"));
    assert(VerQueryValueA(b,"\\VarFileInfo\\Translation",&p,&n)&&n==4&&w32_u16(p)==0x409);
    WCHAR wkey[]={'\\','S','t','r','i','n','g','F','i','l','e','I','n','f','o','\\','0','4','0','9','0','4','E','4','\\','F','i','l','e','V','e','r','s','i','o','n',0};
    assert(VerQueryValueW(b,wkey,&p,&n)&&n==4&&w32_u16(p)=='3'&&w32_u16((uint8_t *)p+2)=='.'&&!w32_u16((uint8_t *)p+6));
    assert(!VerQueryValueA(b,"\\StringFileInfo\\040904E4\\Missing",&p,&n)&&last_error_value()==1813);
    free(b);
    puts("PASS fx-installers version resources: NE RT_VERSION, truncation, copied block, empty value, LZOpenFile '_' retry");
}
