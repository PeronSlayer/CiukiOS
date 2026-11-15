/* SPDX-License-Identifier: MIT
 * Production native stores and codecs: save, close, reopen, compare. */
#include <unistd.h>
#include "../../../apps/paint/io.h"
#include "../../../apps/accessories/recorder_wav.h"
#include "../../../apps/accessories/briefcase.h"
#include "../../../apps/ciuknote/doc.h"
#include <ciuki/registry.h>
#include <ciuki/devices.h>
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
int ciuki_devices(struct ciuki_devices_info *info) { (void)info; errno=ENOSYS; return -1; }
int __real_rename(const char *,const char *);
int __wrap_rename(const char *from,const char *to)
{
    struct stat st;
    if(!stat(to,&st)) { errno=EEXIST;return -1; }
    return __real_rename(from,to);
}
static const char text[]="Città: à è é ì ò ù; “Ciuki” e l’amico.\tFine\nSeconda riga\n";
static char root[512];
static void path(char *out,size_t cap,const char *name)
{ int n=snprintf(out,cap,"%s/%s",root,name);assert(n>0 && (size_t)n<cap); }
static void verify(const char *file,const char *data,size_t n)
{
    FILE *f=fopen(file,"rb");assert(f);char *copy=malloc(n+1);assert(copy);
    assert(fread(copy,1,n+1,f)==n && !ferror(f) && !memcmp(copy,data,n));assert(!fclose(f));free(copy);
}
static void paint(void)
{
    struct paint_image original={513,701,NULL};size_t count=(size_t)original.w*original.h;
    original.pixels=malloc(count*4);assert(original.pixels);
    for(size_t i=0;i<count;i++)original.pixels[i]=(uint32_t)((i/513/64)%4)*0x404040;
    for(unsigned fmt=PAINT_BMP8;fmt<=PAINT_JPEG;fmt++)for(unsigned drive=0;drive<2;drive++) {
        char leaf[128],file[768];snprintf(leaf,sizeof(leaf),"%c/Immagine città %u",drive?'E':'C',fmt);path(file,sizeof(file),leaf);
        assert(!paint_write_image(file,(enum paint_format)fmt,&original));
        assert(!paint_write_image(file,(enum paint_format)fmt,&original));
        struct paint_image copy={0};assert(!paint_read_image(file,&copy));assert(copy.w==original.w && copy.h==original.h);
        for(size_t i=0;i<count;i++) {
            if(fmt==PAINT_JPEG) {
                for(unsigned shift=0;shift<24;shift+=8)assert(abs((int)(copy.pixels[i]>>shift&255)-(int)(original.pixels[i]>>shift&255))<=4);
            } else assert(copy.pixels[i]==original.pixels[i]);
        }
        free(copy.pixels);assert(!unlink(file));
    }
    free(original.pixels);
    puts("PASS Paint: BMP8/BMP24/PNG/GIF pixels equal, JPEG bounded error, >1 MiB bitmap and C/E accented paths");
}
static void recorder(void)
{
    unsigned frames=48001;int16_t *pcm=malloc((size_t)frames*4);assert(pcm);
    for(unsigned i=0;i<frames;i++)pcm[2*i]=pcm[2*i+1]=(int16_t)((i/64)%17*512-4096);
    const struct rec_wav_format formats[]={{48000,2,16,1},{8000,1,8,1},{48000,1,4,17},{8000,1,4,2},{8000,1,0,49},{8000,1,8,6},{8000,1,8,7}};
    for(unsigned fmt=0;fmt<sizeof(formats)/sizeof(*formats);fmt++)for(unsigned empty=0;empty<2;empty++) {
        char file[768];path(file,sizeof(file),"E/Registrazione città.wav");FILE *f=fopen(file,"wb");assert(f);unsigned stored=0;
        assert(!rec_wav_write(f,pcm,empty?0:frames,&formats[fmt],&stored));assert(!fclose(f));
        f=fopen(file,"rb");assert(f);int16_t *copy=NULL;unsigned got=0,file_frames=0;struct rec_wav_format actual={0};
        assert(!rec_wav_read(f,&copy,&got,&actual,&file_frames));assert(!fclose(f));
        assert(file_frames==stored && actual.tag==formats[fmt].tag);
        if(!fmt)assert(got==(empty?0:frames) && (!got || !memcmp(copy,pcm,(size_t)got*4)));
        else assert(!empty || !got);
        free(copy);assert(!unlink(file));
    }
    free(pcm);puts("PASS Recorder: WAV PCM/IMA/MS ADPCM/GSM/A-law/mu-law including empty, lossless PCM equality");
}
static void files_briefcase(void)
{
    char source[768],destination[768],copy[768],bcdir[768];
    path(source,sizeof(source),"C/Lettera città.txt");path(destination,sizeof(destination),"E");path(copy,sizeof(copy),"E/Lettera città.txt");
    size_t n=(2u<<20)+19;char *data=malloc(n);assert(data);memset(data,'x',n);memcpy(data,text,strlen(text));
    const struct cn_fs *store=cn_native_fs();assert(!store->save(NULL,source,data,n));
    struct fm_job *job=calloc(1,sizeof(*job));assert(job);char *sources[]={source};
    assert(!fm_job_start(job,fm_native_vfs(),FM_COPY,sources,1,destination));
    unsigned steps=0;while(job->state==FM_RUNNING && ++steps<10000)assert(fm_job_step(job)>=0);
    assert(job->state==FM_DONE);fm_job_destroy(job);free(job);verify(copy,data,n);
    /* A copied document is consumed by the same decoder as its original. */
    char small[512],decoded[512];size_t bytes=cn_encode(text,strlen(text),1,small),length=0;int crlf=0;
    assert(!store->save(NULL,source,small,bytes));
    path(bcdir,sizeof(bcdir),"E/Valigetta città");assert(!mkdir(bcdir,0700));
    struct briefcase *bc=calloc(1,sizeof(*bc));assert(bc);
    assert(!bc_open(bc,fm_native_vfs(),bcdir,1));assert(!bc_add(bc,source));bc_close(bc);
    assert(!bc_open(bc,fm_native_vfs(),bcdir,0) && bc->count==1);assert(!bc_refresh(bc) && bc->entries[0].status==BC_CURRENT);
    char member[1024];int k=snprintf(member,sizeof(member),"%s/Lettera città.txt",bcdir);assert(k>0 && (size_t)k<sizeof(member));
    verify(member,small,bytes);assert(!cn_decode(small,bytes,decoded,sizeof(decoded),&length,&crlf));assert(crlf && length==strlen(text) && !memcmp(decoded,text,length));
    bc_close(bc);free(bc);free(data);puts("PASS Files and Briefcase: 2 MiB copy equality, accented filename, close/reopen catalogue and decode retained document");
}
static void registry(void)
{
    char directory[768],file[768];path(directory,sizeof(directory),"Registry");assert(!mkdir(directory,0700));
    struct reg_root *r=reg_open_root_at("System",directory);assert(r);
    assert(!reg_create_key(r,"System\\Città"));assert(!reg_set_string(r,"System\\Città","Lettera",text));
    uint8_t binary[]={0,255,10,13,34,92};assert(!reg_set_binary(r,"System\\Città","Oggetto",binary,sizeof(binary)));
    path(file,sizeof(file),"E/Esportazione città.reg");assert(!reg_export(r,"System\\Città",file));
    assert(!reg_delete(r,"System\\Città",NULL));assert(!reg_import(r,file));reg_close_root(r);
    r=reg_open_root_at("System",directory);assert(r);char value[512];size_t n=sizeof(value);
    assert(!reg_get_string(r,"System\\Città","Lettera",value,&n) && !strcmp(value,text));uint8_t copy[16];n=sizeof(copy);
    assert(!reg_get_binary(r,"System\\Città","Oggetto",copy,&n) && n==sizeof(binary) && !memcmp(copy,binary,n));
    reg_close_root(r);puts("PASS Registry Editor .reg: accented key/path, Italian string/newlines/quotes, binary export/delete/import/close/reopen equality");
}
int main(int argc,char **argv)
{
    assert(argc==2 && strlen(argv[1])<sizeof(root));strcpy(root,argv[1]);
    char file[768];path(file,sizeof(file),"C");assert(!mkdir(file,0700));path(file,sizeof(file),"E");assert(!mkdir(file,0700));
    paint();recorder();files_briefcase();registry();fflush(stdout);return 0;
}
