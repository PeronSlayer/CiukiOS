/* Execute the fork's actual mapper, CONFIG callback, FAT walker and search
 * continuation on a small directory fixture. This is not a DOS CPU boot.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FAR
#define ASM
#define REG
#define STATIC static
#define VOID void
#define BOOL int
#define UWORD uint16_t
#define COUNT int
#define BYTE char
#define UBYTE unsigned char
#define TRUE 1
#define FALSE 0
#define CIUKI_VIEW_PATH 128
#define CIUKI_VIEW_LIMIT 320
#define CIUKI_VIEW_BYTES 16384
#define DE_NFILES (-18)
#define DE_PATHNOTFND (-3)
#define SUCCESS 0
#define D_DIR 16
#define D_LFN 15
#define D_SYSTEM 4
#define D_HIDDEN 2
#define D_VOLID 8
#define D_RDONLY 1
#define D_ARCHIVE 32
#define D_DEVICE 64
#define FNAME_SIZE 8
#define FEXT_SIZE 3
#define DELETED ((char)0xe5)
#define fstrncmp strncmp
#define fstrcmp strcmp
#define fstrlen strlen
#define fmemcpy memcpy
#define fstrcpy strcpy
/* K2043's REPE CMPSB stops at the first unequal byte. Unlike the libc
 * interceptor's bulk span check, that also models a short path literal
 * differing at its NUL before a longer configured view's source_bytes. */
static int fmemcmp(const void *left,const void *right,size_t n)
{
    const unsigned char *a=left,*b=right;
    for (size_t i=0;i<n;i++) if (a[i]!=b[i]) return (int)a[i]-(int)b[i];
    return 0;
}
struct ciuki_view { struct ciuki_view *next; UWORD source_bytes; char data[1]; };
UBYTE CiukiRealMode;
struct dirent { char dir_name[11]; UBYTE dir_attrib; uint32_t cluster; };
struct dmatch { char dm_name_pat[11]; UWORD dm_drive,dm_entry,dm_attr_srch; uint32_t dm_dircluster; };
typedef struct dmatch dmatch;
static struct dmatch sda_tmp_dm,sda_tmp_dm_ren;
static struct dirent SearchDir;
struct dpb { uint32_t dpb_xrootclst; };
static struct dpb dpb={2};
#define ISFAT32(d) ((d)->dpb_xrootclst!=0)
struct f_node { struct dpb *f_dpb; struct dmatch *f_dmp; struct dirent f_dir; };
typedef struct f_node *f_node_ptr;
static struct f_node fnode[2];
static struct dpb *get_dpb(unsigned drive) { return drive<26?&dpb:NULL; }
static int media_check(struct dpb *d) { return d?0:-1; }
static int fcmp_wild(const char *a,const char *b,unsigned n)
{ for(unsigned i=0;i<n;i++)if(a[i]!='?' && a[i]!=b[i])return 0;return 1; }
static int fcbmatch(const char *a,const char *b) { return !memcmp(a,b,11); }
static const char *ConvertNameSZToName83(char *out,const char *in)
{
    unsigned base=0,ext=8;int dot=0;memset(out,' ',11);
    while(*in && *in!='\\') {
        char c=*in++;
        if(c=='.')dot=1;
        else if(dot) { if(ext<11)out[ext++]=c; }
        else if(base<8)out[base++]=c;
    }
    return in;
}
static void dir_init_fnode(f_node_ptr f,uint32_t cluster)
{ f->f_dmp=f==&fnode[1]?&sda_tmp_dm_ren:&sda_tmp_dm;f->f_dmp->dm_dircluster=cluster?cluster:2; }
static uint32_t getdstart(struct dpb *d,const struct dirent *e) { (void)d;return e->cluster; }
struct fixture { uint32_t parent; const char *name; uint32_t cluster; };
static const struct fixture tree[]={
    {2,"CIUKIOS",3},{2,"SYSTEM",20},{2,"PROGRAMS",8},
    {3,"SYSTEM",4},{3,"USERS",11},{4,"COMPAT",5},{4,"TEMP",10},
    {5,"WINDOWS",6},{6,"SYSTEM",7},{7,"KERNEL.DLL",0},
    {8,"TOOL",9},{9,"TOOL.EXE",0},{11,"ALICE",12},{12,"APPDATA",13},
    {13,"LOCAL",14},{14,"TEMP",15},{20,"DOS",21}};
static int dir_read(f_node_ptr f)
{
    unsigned seen=0;
    for(unsigned i=0;i<sizeof(tree)/sizeof(*tree);i++)if(tree[i].parent==f->f_dmp->dm_dircluster) {
        if(seen++!=f->f_dmp->dm_entry)continue;
        ConvertNameSZToName83(f->f_dir.dir_name,tree[i].name);
        f->f_dir.dir_attrib=tree[i].cluster?D_DIR:D_ARCHIVE;f->f_dir.cluster=tree[i].cluster;return 1;
    }
    return 0;
}
/* The CONFIG allocator fixture records every allocation and checks that the
 * production callback refuses its exhausted arena before calling it. */
struct { UWORD first_mcb; } lol={1};
#define LoL (&lol)
static struct { UWORD m_size; } mcb={4096};
static unsigned base_seg=1,allocation_count,refusals;
#define para2far(s) ((void)(s),&mcb)
static void *allocations[CIUKI_VIEW_LIMIT];
static void *KernelAlloc(unsigned n,char type,int mode)
{ assert(type=='V' && mode==0);assert(allocation_count<CIUKI_VIEW_LIMIT);void *p=calloc(1,n);assert(p);allocations[allocation_count++]=p;return p; }
static void CfgFailure(char *s) { (void)s;refusals++; }
#include "native_views.inc"
static void configure(const char *line)
{ char text[256];assert(strlen(line)<sizeof(text));strcpy(text,line);CiukiView(text); }
static void clear(void)
{ for(unsigned i=0;i<allocation_count;i++)free(allocations[i]);allocation_count=0;CiukiViews=NULL;CiukiViewCount=CiukiViewBytes=0;CiukiViewBad=CiukiViewSearch=0; }
int main(void)
{
    char out[128];
    configure("C:\\WINDOWS|C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS");assert(!CiukiViews);
    CiukiRealMode=0xc7;
    configure("C:\\WINDOWS|C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS");
    configure("C:\\WINDOWS\\TEMP|C:\\CIUKIOS\\USERS\\ALICE\\APPDATA\\LOCAL\\TEMP");
    configure("C:\\PROGRA~1|C:\\PROGRAMS");
    configure("C:\\SYSTEM|C:\\CIUKIOS\\SYSTEM");
    configure("C:\\SYSTEM\\DOS|C:\\SYSTEM\\DOS");
    assert(CiukiViewCount==5 && CiukiViewBytes<1024);
    assert(ciuki_view_map("C:\\WINDOWS\\SYSTEM\\KERNEL.DLL",out)==1 && !strcmp(out,"C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS\\SYSTEM\\KERNEL.DLL"));
    assert(!ciuki_view_map("C:\\WINDOWSOLD\\FILE",out));
    assert(!ciuki_view_map("D:\\WINDOWS\\FILE",out));
    assert(ciuki_view_map("C:\\SYSTEM\\DOS\\COMMAND.COM",out)==1 && !strcmp(out,"C:\\SYSTEM\\DOS\\COMMAND.COM"));
    CiukiViewSearch=TRUE;
    assert(!ciuki_view_map("C:\\PROGRA~1",out));
    assert(ciuki_view_map("C:\\WINDOWS\\TEMP",out)==1 && !strcmp(out,"C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS\\TEMP"));
    CiukiViewSearch=FALSE;
    assert(ciuki_view_anchor("C:\\WINDOWS") && !ciuki_view_anchor("C:\\WINDOWS\\FILE"));
    assert(ciuki_view_anchor("C:\\CIUKIOS") && ciuki_view_anchor("C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS"));
    assert(dir_open("C:\\WINDOWS\\SYSTEM",FALSE,&fnode[0]) && sda_tmp_dm.dm_dircluster==7);
    assert(dir_open("C:\\WINDOWS\\TEMP",FALSE,&fnode[0]) && sda_tmp_dm.dm_dircluster==15);
    assert(dir_open("C:\\SYSTEM\\DOS",FALSE,&fnode[0]) && sda_tmp_dm.dm_dircluster==21);
    assert(dir_open("C:\\PROGRA~1\\TOOL\\TOOL.EXE",TRUE,&fnode[0]) && sda_tmp_dm.dm_dircluster==9);
    assert(!memcmp(sda_tmp_dm.dm_name_pat,"TOOL    EXE",11));
    /* The production search leaves its final pattern untouched. */
    memset(&sda_tmp_dm,0,sizeof(sda_tmp_dm));
    dir_init_fnode(&fnode[0],0);memset(sda_tmp_dm.dm_name_pat,'?',11);sda_tmp_dm.dm_drive=2;sda_tmp_dm.dm_attr_srch=D_DIR;
    unsigned windows=0,programs=0,system=0,total=0;
    for(int e=dos_findnext();!e;e=dos_findnext()) {
        assert(++total<8);windows+=!memcmp(SearchDir.dir_name,"WINDOWS    ",11);
        programs+=!memcmp(SearchDir.dir_name,"PROGRA~1   ",11);system+=!memcmp(SearchDir.dir_name,"SYSTEM     ",11);
        if(!memcmp(SearchDir.dir_name,"WINDOWS    ",11))assert(SearchDir.cluster==6);
        if(!memcmp(SearchDir.dir_name,"PROGRA~1   ",11))assert(SearchDir.cluster==8);
    }
    assert(windows==1 && programs==1 && !system && total==4);
    memset(&sda_tmp_dm,0,sizeof(sda_tmp_dm));dir_init_fnode(&fnode[0],0);
    ConvertNameSZToName83(sda_tmp_dm.dm_name_pat,"WINDOWS");sda_tmp_dm.dm_drive=2;sda_tmp_dm.dm_attr_srch=D_DIR;
    assert(!dos_findnext() && !memcmp(SearchDir.dir_name,"WINDOWS    ",11));assert(dos_findnext()==DE_NFILES);
    unsigned before=allocation_count;mcb.m_size=1;
    configure("C:\\TEST|C:\\CIUKIOS");assert(CiukiViewBad && allocation_count==before && refusals==1);
    assert(ciuki_view_map("C:\\WINDOWS",out)<0);
    clear();mcb.m_size=4096;
    configure("C:\\WINDOWS\\..|C:\\CIUKIOS");assert(CiukiViewBad && !allocation_count && refusals==2);
    clear();
    puts("PASS native DOS views: actual fork CONFIG/mapper/FAT walker/search; longest prefixes, private TEMP, pins, root aliases, exhausted arena and malformed records");
    return 0;
}
