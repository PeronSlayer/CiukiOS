/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/files/backup.h"
#include "../../../apps/files/cleanup.h"
#include "../../../apps/files/qic_codec.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static char root[FM_PATH];
static unsigned checks;
#define CHECK(x) do { checks++; assert(x); } while(0)
static void path(char out[FM_PATH],const char *name)
{ int n=snprintf(out,FM_PATH,"%s/%s",root,name); CHECK(n>0 && n<FM_PATH); }
static void put(const char *p,const char *s)
{ FILE *f=fopen(p,"wb"); CHECK(f); CHECK(fwrite(s,1,strlen(s),f)==strlen(s)); CHECK(!fclose(f)); }
static void expect(const char *p,const char *s)
{ char text[100]={0}; FILE *f=fopen(p,"rb"); CHECK(f); CHECK(fread(text,1,sizeof(text),f)==strlen(s)); CHECK(!strcmp(text,s)); CHECK(!fclose(f)); }
static int cancel(void *ctx) { return *(int *)ctx; }
static int fail_write(void *ctx,int fd,const void *data,unsigned bytes)
{ (void)ctx; (void)fd; (void)data; (void)bytes; return -EIO; }
static int no(void *ctx,const char *p) { (void)ctx; (void)p; return 0; }
struct view_emit { fm_emit emit; void *arg; };
static int mark_view(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct view_emit *v=ctx; struct fm_meta m=*meta;
    if(!strcmp(name,"namespace-view"))m.attributes|=FM_ATTR_VIEW;
    return v->emit(name,&m,v->arg);
}
static int list_views(void *ctx,const char *p,unsigned flags,fm_emit emit,void *arg)
{
    struct view_emit v={emit,arg}; return fm_native_backup_vfs()->list(ctx,p,flags,mark_view,&v);
}
int main(int argc,char **argv)
{
    CHECK(argc==2); snprintf(root,sizeof(root),"%s",argv[1]);
    static char source[FM_PATH],file[FM_PATH],empty[FM_PATH],full[FM_PATH],diff[FM_PATH],dest[FM_PATH],target[FM_PATH];
    path(source,"source"); CHECK(!mkdir(source,0700)); path(file,"source/Long name.txt"); put(file,"original bytes");
    path(empty,"source/empty"); CHECK(!mkdir(empty,0700)); path(full,"full.cbk"); path(diff,"diff.cbk"); path(dest,"restore"); CHECK(!mkdir(dest,0700));
    const struct fm_vfs *fs=fm_native_backup_vfs(); struct bk_result result; const char *sources[]={source,file};
    CHECK(!bk_create(fs,full,sources,2,NULL,NULL,&result)); CHECK(result.files==1 && result.folders==2);
    CHECK(!bk_verify(fs,full,NULL,&result) && result.files==1);
    static char view[FM_PATH],sentinel[FM_PATH],view_archive[FM_PATH];
    path(view,"source/namespace-view"); CHECK(!mkdir(view,0700));
    path(sentinel,"source/namespace-view/keep.txt"); put(sentinel,"shared data");
    path(view_archive,"views.cbk"); struct fm_vfs guarded=*fs; guarded.list=list_views;
    CHECK(!bk_create(&guarded,view_archive,sources,2,NULL,NULL,&result) && result.files==1 && result.folders==2);
    CHECK(!bk_verify(&guarded,view_archive,NULL,&result) && result.files==1);
    CHECK(!unlink(sentinel) && !rmdir(view));

    struct fm_vfs faulty=*fs; faulty.write=fail_write;
    CHECK(bk_create(&faulty,full,sources,2,NULL,NULL,&result)==-EIO);
    CHECK(!bk_verify(fs,full,NULL,&result) && result.files==1);
    CHECK(bk_restore(&faulty,full,NULL,BK_ALWAYS,NULL,&result)==-EIO); expect(file,"original bytes");
    CHECK(bk_create(fs,full,NULL,0,full,NULL,&result)==-EINVAL);
    CHECK(!bk_restore(fs,full,NULL,BK_NEVER,NULL,&result) && result.skipped==1); expect(file,"original bytes");
    put(file,"changed bytes");
    static char added[FM_PATH]; path(added,"source/new.txt"); put(added,"not in the fixed catalogue");
    CHECK(!bk_create(fs,diff,NULL,0,full,NULL,&result) && result.files==1);
    static char chained[FM_PATH]; path(chained,"chained.cbk"); CHECK(bk_create(fs,chained,NULL,0,diff,NULL,&result)==-EINVAL);
    CHECK(!bk_restore(fs,full,NULL,BK_ALWAYS,NULL,&result)); expect(file,"original bytes");
    CHECK(!bk_restore(fs,diff,NULL,BK_ALWAYS,NULL,&result)); expect(file,"changed bytes");
    CHECK(!bk_restore(fs,full,dest,BK_ALWAYS,NULL,&result));
    int n=snprintf(target,sizeof(target),"%s%s",dest,file); CHECK(n>0 && n<FM_PATH); expect(target,"original bytes");
    struct bk_callbacks cb={.replace=no};
    CHECK(!bk_restore(fs,full,NULL,BK_ASK,&cb,&result) && result.skipped==1); expect(file,"changed bytes");
    CHECK(!bk_restore(fs,full,NULL,BK_OLDER,NULL,&result) && result.skipped==1);
    int cancelled=1; cb=(struct bk_callbacks){.ctx=&cancelled,.cancel=cancel};
    CHECK(bk_create(fs,full,sources,2,NULL,&cb,&result)==-ECANCELED); CHECK(!bk_verify(fs,full,NULL,&result));
    static char link[FM_PATH]; path(link,"link"); CHECK(!symlink(source,link)); const char *unsafe[]={link};
    CHECK(bk_create(fs,full,unsafe,1,NULL,NULL,&result)<0);
    unsafe[0]="/dev/null"; CHECK(bk_create(fs,full,unsafe,1,NULL,NULL,&result)==-EINVAL);
    CHECK(bk_restore(fs,full,"/dev",BK_ALWAYS,NULL,&result)==-EINVAL);
    CHECK(bk_restore(fs,full,"/tmp/../dev",BK_ALWAYS,NULL,&result)==-EINVAL);
    /* Corrupt data: Verify and Restore reject before replacing any file. */
    FILE *f=fopen(full,"r+b"); CHECK(f); CHECK(!fseek(f,-1,SEEK_END)); int c=fgetc(f); CHECK(c!=EOF);
    CHECK(!fseek(f,-1,SEEK_END)); CHECK(fputc(c^0x80,f)!=EOF); CHECK(!fclose(f));
    CHECK(bk_verify(fs,full,NULL,&result)<0); CHECK(bk_restore(fs,full,NULL,BK_ALWAYS,NULL,&result)<0); expect(file,"changed bytes");
    CHECK(!bk_create(fs,full,sources,2,NULL,NULL,&result));
    CHECK(!unlink(file)); CHECK(!bk_restore(fs,full,NULL,BK_NEVER,NULL,&result)); expect(file,"changed bytes");
    const uint8_t example[]={0x20,0x90,0x88,0x38,0x1c,0x21,0xe2,0x5c,0x15,0x80};
    uint8_t decoded[64],bad[]={255,255};size_t decoded_bytes=0;
    CHECK(!qic_expand(decoded,sizeof(decoded),(uint8_t *)example,sizeof(example),&decoded_bytes));
    CHECK(decoded_bytes==16 && !memcmp(decoded,"ABAAAAAACABABABA",16));
    CHECK(qic_expand(decoded,2,(uint8_t *)example,sizeof(example),&decoded_bytes)==-EOVERFLOW);
    CHECK(qic_expand(decoded,sizeof(decoded),bad,sizeof(bad),&decoded_bytes)==-EILSEQ);
    uint8_t packed[64];int32_t previous[64],*heads=malloc(65536*sizeof(*heads));CHECK(heads);
    size_t used;size_t bytes=qic_pack((const uint8_t *)"AAAAAAAAAAAAAAAA",16,packed,sizeof(packed),&used,previous,heads);CHECK(used==16);
    CHECK(!qic_expand(decoded,sizeof(decoded),packed,bytes,&decoded_bytes) && decoded_bytes==16);free(heads);
    static char large[FM_PATH];path(large,"source/Repeat.bin");FILE *big=fopen(large,"wb");CHECK(big);
    for(unsigned i=0;i<200000;i++)CHECK(fputc('A',big)!=EOF);CHECK(!fclose(big));
    static char qic[FM_PATH];path(qic,"roundtrip.qic");
    CHECK(!bk_create(fs,qic,sources,2,NULL,NULL,&result));
    CHECK(!bk_verify(fs,qic,NULL,&result));
    put(file,"after QIC backup");int qe=bk_restore(fs,qic,NULL,BK_ALWAYS,NULL,&result);if(qe)fprintf(stderr,"QIC restore %d\n",qe);CHECK(!qe);expect(file,"changed bytes");
    struct stat compressed,raw;CHECK(!stat(qic,&compressed));
    path(qic,"raw.QIC");struct bk_callbacks raw_options={.options=BK_QIC_RAW};
    CHECK(!bk_create(fs,qic,sources,2,NULL,&raw_options,&result));CHECK(!stat(qic,&raw));CHECK(compressed.st_size<raw.st_size);
    CHECK(!bk_verify(fs,qic,NULL,&result) && result.files==3);
    static const char *const variants[]={"95-raw","95-packed","98-raw","98-packed"};
    for(unsigned i=0;i<4;i++) {
        char name[80];snprintf(name,sizeof(name),"reference-%s.qic",variants[i]);path(qic,name);
        CHECK(!bk_verify(fs,qic,NULL,&result) && result.files==7);
        snprintf(name,sizeof(name),"recovered-%s",variants[i]);path(dest,name);CHECK(!mkdir(dest,0700));
        CHECK(!bk_restore(fs,qic,dest,BK_ALWAYS,NULL,&result));
        snprintf(name,sizeof(name),"recovered-%s/README.TXT",variants[i]);path(target,name);expect(target,"recovered from a synthetic archive\r\n");
        snprintf(name,sizeof(name),"recovered-%s/SRC/BIG.BIN",variants[i]);path(target,name);struct stat st;CHECK(!stat(target,&st) && st.st_size==96000);
    }
    /* fx-bc-st2: Compare job, compare after backup and the job report. */
    path(full,"compare.cbk"); put(file,"compare me");
    CHECK(!bk_create(fs,full,sources,2,NULL,NULL,&result));
    CHECK(!bk_compare(fs,full,NULL,NULL,&result) && !result.different && result.files==3 && result.folders==2);
    put(file,"compare mE");                                       /* same size, one byte */
    CHECK(!bk_compare(fs,full,NULL,NULL,&result) && result.different==1);
    put(file,"compare me, longer");                               /* size */
    CHECK(!bk_compare(fs,full,NULL,NULL,&result) && result.different==1);
    CHECK(!unlink(file)); CHECK(!rmdir(empty));                   /* missing file and folder */
    CHECK(!bk_compare(fs,full,NULL,NULL,&result) && result.different==2);
    CHECK(!mkdir(empty,0700)); put(file,"compare me");
    path(dest,"compare-alt"); CHECK(!mkdir(dest,0700)); CHECK(!bk_restore(fs,full,dest,BK_ALWAYS,NULL,&result));
    put(file,"changed after the restore");
    CHECK(!bk_compare(fs,full,dest,NULL,&result) && !result.different);    /* alternate location */
    CHECK(!bk_compare(fs,full,NULL,NULL,&result) && result.different==1);
    put(file,"compare me");
    path(qic,"compare.qic"); CHECK(!bk_create(fs,qic,sources,2,NULL,NULL,&result));
    CHECK(!bk_compare(fs,qic,NULL,NULL,&result) && !result.different && result.files==3);
    put(file,"compare mE"); CHECK(!bk_compare(fs,qic,NULL,NULL,&result) && result.different==1);
    put(file,"compare me");
    struct bk_callbacks after={.options=BK_COMPARE_AFTER};
    CHECK(!bk_create(fs,full,sources,2,NULL,&after,&result) && !result.different && result.files==3);
    cancelled=1; cb=(struct bk_callbacks){.ctx=&cancelled,.cancel=cancel};
    CHECK(bk_compare(fs,full,NULL,&cb,&result)==-ECANCELED);
    FILE *g=fopen(full,"r+b"); CHECK(g); CHECK(!fseek(g,-1,SEEK_END)); c=fgetc(g); CHECK(!fseek(g,-1,SEEK_END));
    CHECK(fputc(c^1,g)!=EOF); CHECK(!fclose(g));
    CHECK(bk_compare(fs,full,NULL,NULL,&result)<0);             /* verified before the disk is read */
    static char report[FM_PATH]; path(report,"Reports/Report.txt");
    struct bk_result done={.files=1,.bytes=180736};
    CHECK(!bk_report(fs,report,"Restore","Restore",&done,0,0,2));
    done.different=2; CHECK(!bk_report(fs,report,"Weekly","Compare",&done,-EIO,0,2));
    char text[2048]={0}; FILE *rf=fopen(report,"rb"); CHECK(rf); size_t got=fread(text,1,sizeof(text)-1,rf); CHECK(!fclose(rf)); CHECK(got>0);
    static const char head[]="Start Job Report\r\n Job Name: Restore\r\n Restore Job Started - ";
    CHECK(!strncmp(text,head,strlen(head)));
    CHECK(strstr(text," Processed File Count: 1\r\n Total Bytes Before Compression: 180736\r\n"));
    CHECK(strstr(text," Operation Completed - Yes\r\n Restore Job Ended - "));
    CHECK(strstr(text,"End Job Report\r\n\r\nStart Job Report\r\n Job Name: Weekly\r\n"));
    CHECK(strstr(text,"Files Different: 2\r\n Operation Completed - No\r\n Error: "));
    for(unsigned i=0;i<400;i++)CHECK(!bk_report(fs,report,"Bulk","Backup",&done,0,0,2));
    struct stat rs; CHECK(!stat(report,&rs) && rs.st_size<=(off_t)BK_REPORT_MAX && rs.st_size>(off_t)BK_REPORT_MAX-400);
    rf=fopen(report,"rb"); CHECK(rf); CHECK(!fseek(rf,-18,SEEK_END)); char tail[19]={0}; CHECK(fread(tail,1,18,rf)==18); CHECK(!fclose(rf));
    CHECK(!strcmp(tail,"End Job Report\r\n\r\n"));
    CHECK(bk_report(fs,"relative/Report.txt","J","Backup",&done,0,0,0)==-EINVAL);
    puts("PASS Backup Compare/Report: byte, size, missing file/folder differences, alternate location, QIC compare, compare after backup, cancel, damaged archive refused, Windows 98 report format and bounded history");
    puts("PASS QIC: independent Windows 95/98 raw/compressed archives, multisegment data, empty files, deep directories and native compressed roundtrip");
    printf("PASS Backup: full/differential fixed selection, catalogue/checksums, verify, original/alternate restore, overwrite policies, cancellation and corruption/path/symlink refusals (%u checks)\n",checks);
    return 0;
}
