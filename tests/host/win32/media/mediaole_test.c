/* SPDX-License-Identifier: MIT. COM/storage/MCI protocol fixtures for production
 * mediaole.c. This deliberately does not model the OleCreateFromData algorithm. */
#include <unistd.h>
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include "../../../../sdk/win32/audio/mediaole.c"
static unsigned heaps,opened,closed,played,removed,sequence;
static uint32_t selected_from,selected_to,selected_format;
static int mci_error;
static unsigned expected_kind,has_video;
HANDLE W32API GetProcessHeap(void){return (void *)1;}
void *W32API HeapAlloc(HANDLE heap,DWORD flags,DWORD bytes){(void)heap;(void)flags;void *p=calloc(1,bytes);if(p)heaps++;return p;}
BOOL W32API HeapFree(HANDLE heap,DWORD flags,void *p){(void)heap;(void)flags;if(p){assert(heaps);heaps--;free(p);}return 1;}
HANDLE W32API GetModuleHandleA(const char *name){(void)name;return (void *)1;}
HANDLE W32API LoadLibraryA(const char *name){(void)name;return (void *)1;}
DWORD W32API GetTempPathA(DWORD cap,char *out){const char *p=getenv("TMPDIR");assert(p);size_t n=strlen(p);if(n+2>cap)return (DWORD)n+2;memcpy(out,p,n);out[n++]='/';out[n]=0;return (DWORD)n;}
DWORD W32API GetTempFileNameA(const char *dir,const char *prefix,DWORD unique,char *out){(void)unique;assert(snprintf(out,260,"%s%s-%u.tmp",dir,prefix,++sequence)<260);FILE *f=fopen(out,"wb");if(!f)return 0;fclose(f);return sequence;}
HANDLE W32API CreateFileA(const char *path,DWORD access,DWORD share,SECURITY_ATTRIBUTES *security,DWORD disposition,DWORD attr,HANDLE tpl){(void)access;(void)share;(void)security;(void)disposition;(void)attr;(void)tpl;FILE *f=fopen(path,"wb");return f?(HANDLE)f:K32_INVALID;}
BOOL W32API WriteFile(HANDLE h,const void *p,DWORD n,DWORD *done,OVERLAPPED *over){(void)over;*done=(DWORD)fwrite(p,1,n,h);return *done==n;}
BOOL W32API FlushFileBuffers(HANDLE h){return !fflush(h);}
BOOL W32API CloseHandle(HANDLE h){return !fclose(h);}
BOOL W32API DeleteFileA(const char *path){removed++;return !unlink(path);}
static uint32_t mci(uint32_t device,uint32_t message,uintptr_t flags,void *param)
{
    (void)device;if(mci_error)return 263;
    if(message==MCI_OPEN){struct mci_open *p=param;assert(flags==(MCI_OPEN_TYPE|MCI_OPEN_ELEMENT));assert(!strcmp((const char *)p->type,expected_kind==2?"avivideo":"waveaudio"));FILE *f=fopen((const char *)p->element,"rb");assert(f);char bytes[4];assert(fread(bytes,1,4,f)==4 && !memcmp(bytes,"WAVE",4));fclose(f);p->device=21;opened++;}
    else if(message==MCI_GETDEVCAPS){struct mci_caps *p=param;assert(p->item==MCI_GETDEVCAPS_HAS_VIDEO);p->value=has_video;}
    else if(message==MCI_SET){selected_format=((struct mci_set *)param)->time_format;}
    else if(message==MCI_PLAY){assert(flags==(MCI_FROM|MCI_TO));selected_from=((struct mci_play *)param)->from;selected_to=((struct mci_play *)param)->to;played++;}
    else if(message==MCI_CLOSE)closed++;else assert(0);
    return 0;
}
static uint32_t reg(const char *name){return !strcmp(name,"Embedded Object")?0xc123:0xc124;}
static void *taskalloc(uint32_t n){return malloc(n);}
void *W32API GetProcAddress(HANDLE handle,const char *name){(void)handle;if(!strcmp(name,"mciSendCommandA"))return mci;if(!strcmp(name,"RegisterClipboardFormatA"))return reg;if(!strcmp(name,"CoTaskMemAlloc"))return taskalloc;return NULL;}
struct stream {const void *const *vt;uint8_t bytes[8192];uint32_t length,pos,refs;int fail;};
struct storage {const void *const *vt;struct stream s;struct mo_guid cls;};
static uint32_t stream_ref(void *self){struct stream *s=self;return ++s->refs;}
static uint32_t stream_release(void *self){struct stream *s=self;assert(s->refs);return --s->refs;}
static HR stream_read(void *self,void *p,uint32_t n,uint32_t *done){struct stream *s=self;if(s->fail)return FAIL;if(n>s->length-s->pos)n=s->length-s->pos;memcpy(p,s->bytes+s->pos,n);s->pos+=n;*done=n;return 0;}
static HR stream_write(void *self,const void *p,uint32_t n,uint32_t *done){struct stream *s=self;if(s->fail)return FAIL;assert(n<=sizeof(s->bytes)-s->pos);memcpy(s->bytes+s->pos,p,n);s->pos+=n;if(s->length<s->pos)s->length=s->pos;*done=n;return 0;}
static const void *const stream_vt[]={0,stream_ref,stream_release,stream_read,stream_write};
static HR create_stream(void *self,const WCHAR *name,uint32_t mode,uint32_t r1,uint32_t r2,void **out){struct storage *s=self;(void)name;(void)mode;(void)r1;(void)r2;s->s.pos=s->s.length=0;s->s.refs=1;s->s.vt=stream_vt;*out=&s->s;return 0;}
static HR open_stream(void *self,const WCHAR *name,void *reserved,uint32_t mode,uint32_t r2,void **out){struct storage *s=self;(void)reserved;(void)mode;(void)r2;if(name[0]!='C')return FAIL;s->s.pos=0;s->s.refs=1;s->s.vt=stream_vt;*out=&s->s;return 0;}
static HR storage_class(void *self,const struct mo_guid *cls){struct storage *s=self;s->cls=*cls;return 0;}
static const void *const storage_vt[]={0,0,0,create_stream,open_stream,0,0,0,0,0,0,0,0,0,0,storage_class};
static void payload(struct storage *s)
{
    memset(s,0,sizeof(*s));s->vt=storage_vt;s->s.length=260;memcpy(s->s.bytes,"CIUKMED1",8);w32_put32(s->s.bytes+8,1);w32_put32(s->s.bytes+16,17);w32_put32(s->s.bytes+20,129);w32_put32(s->s.bytes+28,4);strcpy((char *)s->s.bytes+32,"/removed/original.wav");memcpy(s->s.bytes+256,"WAVE",4);
}
int main(void)
{
    const struct mo_guid iid_factory={1,0,0,{0xc0,0,0,0,0,0,0,0x46}},iid_ole={0x112,0,0,{0xc0,0,0,0,0,0,0,0x46}},iid_persist={0x10a,0,0,{0xc0,0,0,0,0,0,0,0x46}},unknown={0x777,0,0,{0}};
    void *factory=NULL;assert(!DllGetClassObject(&media_clsid,&iid_factory,&factory) && factory);void *bad=(void *)1;assert(DllGetClassObject(&unknown,&iid_factory,&bad)<0 && !bad);
    HR(*create)(void *,void *,const struct mo_guid *,void **)=(void *)(*(void ***)factory)[3];
    assert(create(factory,(void *)1,&iid_ole,&bad)==(HR)0x80040110 && !bad);assert(create(factory,0,&unknown,&bad)==NOIF && !bad && !heaps);
    struct mo_interface *ole=NULL,*persist=NULL;assert(!create(factory,0,&iid_ole,(void **)&ole));assert(!mo_query(ole,&iid_persist,(void **)&persist));
    assert(mo_query(ole,&unknown,&bad)==NOIF && !bad);struct storage source,destination;payload(&source);payload(&destination);
    assert(!mo_load(persist,&source));assert(!mo_save(persist,&destination,0));assert(mo_eq(&destination.cls,&media_clsid) && destination.s.length==260 && !memcmp(source.s.bytes,destination.s.bytes,260));
    /* No original filename exists; DoVerb writes embedded bytes, opens actual MCI type and selection. */
    assert(!mo_verb(ole,0,0,0,0,0,0));assert(opened==1 && played==1 && selected_from==17 && selected_to==129 && selected_format==MCI_FORMAT_MILLISECONDS);
    assert(!mo_close(ole,1) && closed==1 && removed==1);assert(mo_verb(ole,-5,0,0,0,0,0)==(HR)0x80040180);
    source.s.bytes[0]=0;assert(mo_load(persist,&source)<0);assert(!mo_verb(ole,0,0,0,0,0,0));assert(opened==2 && played==2); /* atomic failed Load retains old media */
    assert(!mo_close(ole,1));mci_error=1;assert(mo_verb(ole,0,0,0,0,0,0)<0 && !ole->owner->device && !ole->owner->temp[0]);mci_error=0;
    struct mo_format fmt={0xc123,0,1,-1,8};struct mo_medium med={8,&destination,0};assert(!mo_data_here(&ole->owner->data,&fmt,&med));fmt.index=0;assert(mo_data_here(&ole->owner->data,&fmt,&med)==FORMAT);
    for(unsigned video=0;video<2;video++) {
        payload(&source);w32_put32(source.s.bytes+12,2);expected_kind=2;has_video=video;
        assert(!mo_load(persist,&source));assert(!mo_verb(ole,0,0,0,0,0,0));
        assert(selected_from==17 && selected_to==129 && selected_format==(video?MCI_FORMAT_FRAMES:MCI_FORMAT_MILLISECONDS));
        assert(!mo_close(ole,1));
    }
    struct mo_size size;assert(!mo_extent(ole,1,&size) && size.x==2540 && size.y==1270);WCHAR *type=NULL;assert(!mo_usertype(ole,1,&type) && type[0]=='M');free(type);
    mo_release(persist);mo_release(ole);assert(!heaps);puts("PASS OLE media COM: class factory/QI/aggregation, persistence and atomic Load failures, actual embedded MCI type/selection, close/error tempfile cleanup, IDataObject storage and extent/type");return 0;
}
