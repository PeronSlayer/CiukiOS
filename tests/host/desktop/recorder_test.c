/* G22 production recorder model, UI and WAV round trip. SPDX-License-Identifier: MIT */
#include <unistd.h>
#include "recorder.h"
#include "acc_test.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned starts, stops, source, gain, writes, reads;
static int input_error, read_once, output_error;
static unsigned closes, close_replies;
/* Real I/O except for one explicitly armed failure inside atomic Save As. */
enum { IO_HEADER=1, IO_DATA, IO_FLUSH, IO_SYNC, IO_CLOSE, IO_RENAME };
static int io_fault;
static unsigned write_call;
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
int __real_fflush(FILE *);
int __real_fsync(int);
int __real_fclose(FILE *);
int __real_rename(const char *,const char *);
size_t __wrap_fwrite(const void *p,size_t size,size_t count,FILE *f)
{
    write_call++;
    if ((io_fault==IO_HEADER && write_call==1) || (io_fault==IO_DATA && write_call==2))
        return __real_fwrite(p,size,count ? count-1 : 0,f);
    return __real_fwrite(p,size,count,f);
}
int __wrap_fflush(FILE *f)
{ if (io_fault==IO_FLUSH) { errno=EIO; return EOF; } return __real_fflush(f); }
int __wrap_fsync(int fd)
{ if (io_fault==IO_SYNC) { errno=EIO; return -1; } return __real_fsync(fd); }
int __wrap_fclose(FILE *f)
{ int r=__real_fclose(f); if (io_fault==IO_CLOSE) { errno=EIO; return EOF; } return r; }
int __wrap_rename(const char *a,const char *b)
{ if (io_fault==IO_RENAME) { errno=EACCES; return -1; } return __real_rename(a,b); }
static int start(void *c,unsigned s,unsigned g)
{ (void)c; starts++; source=s; gain=g; return input_error; }
static int capture(void *c,int16_t *pcm,unsigned frames)
{
    (void)c; assert(frames<=128); reads++;
    if (input_error) return input_error;
    if (read_once) return -EAGAIN;
    read_once=1;
    for (unsigned i=0;i<frames;i++) { pcm[i*2]=(int16_t)i; pcm[i*2+1]=(int16_t)-(int)i; }
    return (int)frames;
}
static int output(void *c,const int16_t *pcm,unsigned frames)
{
    (void)c; if (!frames) { assert(!pcm); return 0; }
    if (output_error) return output_error;
    unsigned n=frames>3 ? 3 : frames; writes+=n; return (int)n;
}
static int stop(void *c) { (void)c; stops++; return 0; }
void du_window_close(struct du_window *w) { (void)w; closes++; }
void du_window_close_reply(struct du_window *w,int later) { (void)w; assert(!later); close_replies++; }
static void event(struct recorder_app *a,enum du_event_type type,int id,int index,const char *text)
{ struct du_event e={.type=type,.id=id,.index=index,.text=text}; recorder_event(a->ui,&e,a); }
static void click(struct recorder_app *a,int id) { event(a,DU_EV_ACTIVATE,id,0,NULL); }
static int expected_sample(unsigned i,unsigned ch,unsigned bits)
{ return bits==8 ? ((int)((i*17+ch*71)%256)-128)*256 : (int)((i*997+ch*12345)%65536)-32768; }
static void check_import(const struct recorder_app *a,unsigned rate,unsigned channels,unsigned bits,unsigned count)
{
    assert(a->frames==((uint64_t)count*REC_RATE+rate-1)/rate);
    assert(a->file_frames==count && a->file_format.rate==rate);
    assert(a->file_format.channels==channels && a->file_format.bits==bits);
    assert(!memcmp(&a->file_format,&a->save_format,sizeof(a->file_format)));
    assert(!a->dirty && !a->position);
    for (unsigned i=0;i<a->frames;i++) for (unsigned ch=0;ch<2;ch++)
        assert(a->pcm[i*2+ch]==expected_sample((unsigned)((uint64_t)i*rate/REC_RATE),channels==1 ? 0 : ch,bits));
}
static void corpus_tests(struct recorder_app *a,const char *folder)
{
    const unsigned rates[]={8000,11025,22050,44100,48000};
    char path[512],saved[512];
    for (unsigned ri=0;ri<5;ri++) for (unsigned channels=1;channels<=2;channels++) for (unsigned bits=8;bits<=16;bits+=8) {
        unsigned rate=rates[ri];
        snprintf(path,sizeof(path),"%s/pcm-%u-%u-%u.wav",folder,rate,channels,bits);
        assert(!recorder_open(a,path)); check_import(a,rate,channels,bits,rate+3);
        assert(du_get(a->ui,REC_RATE_CHOICE)->value==(int)(ri<2 ? ri : ri==2 ? 3 : ri==3 ? 5 : 6));
        assert(du_get(a->ui,REC_CHANNELS)->value==(int)channels-1);
        assert(du_get(a->ui,REC_BITS)->value==(bits==16));
        snprintf(saved,sizeof(saved),"%s/out-%u-%u-%u.wav",folder,rate,channels,bits);
        assert(!recorder_save(a,saved) && a->file_frames==rate+3);
    }
    snprintf(path,sizeof(path),"%s/chunks.wav",folder);
    assert(!recorder_open(a,path)); check_import(a,11025,1,8,11029);
    click(a,REC_PROPERTIES);
    assert(strstr(a->ui->dialog.text,"PCM, 11025 Hz, mono, 8-bit") &&
        strstr(a->ui->dialog.text,"11029 frames") && strstr(a->ui->dialog.text,"Editing: 48000 Hz"));
    du_dialog_close(a->ui);
    snprintf(saved,sizeof(saved),"%s/out-chunks.wav",folder); assert(!recorder_save(a,saved));
    snprintf(path,sizeof(path),"%s/custom.wav",folder);
    assert(!recorder_open(a,path)); check_import(a,12345,1,16,12348);
    assert(du_get(a->ui,REC_RATE_CHOICE)->count==8 && du_get(a->ui,REC_RATE_CHOICE)->value==7);
    event(a,DU_EV_SELECT,REC_RATE_CHOICE,0,NULL); assert(a->save_format.rate==8000);
    event(a,DU_EV_SELECT,REC_RATE_CHOICE,7,NULL); assert(a->save_format.rate==12345);

    /* Import errors must leave the entire current document intact. */
    const char *bad[]={"align","average","tag","channels","bits","rate-zero","rate-low","rate-high",
        "rate-overflow","riff-small","riff-large","chunk-large","truncated","missing-pad","riff-tail",
        "partial-frame","fmt-short","no-fmt","no-data","duplicate-fmt","duplicate-data"};
    a->dirty=1; a->position=17;
    int16_t *pcm=a->pcm; unsigned frames=a->frames;
    char original_path[256]; strcpy(original_path,a->path);
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        snprintf(path,sizeof(path),"%s/bad-%s.wav",folder,bad[i]);
        assert(recorder_open(a,path)==-EINVAL);
        assert(a->pcm==pcm && a->frames==frames && a->position==17 && a->dirty);
        assert(!strcmp(a->path,original_path) && a->file_format.rate==12345 && a->save_format.rate==12345);
    }
    snprintf(path,sizeof(path),"%s/oversize.wav",folder);
    assert(recorder_open(a,path)==-EFBIG && a->pcm==pcm && a->dirty);
    event(a,DU_EV_DIALOG,REC_D_OPEN,0,path);
    assert(strstr(a->status,"60 second") && a->pcm==pcm && a->position==17);
    a->dirty=0; snprintf(path,sizeof(path),"%s/limit.wav",folder);
    assert(!recorder_open(a,path) && a->frames==REC_FRAMES);
    for (unsigned i=0;i<a->frames*2;i++) assert(!a->pcm[i]);
    click(a,REC_RECORD); assert(!a->recording); /* no capture beyond admission limit */
    snprintf(path,sizeof(path),"%s/empty.wav",folder);
    assert(!recorder_open(a,path) && !a->frames && !a->pcm && a->file_format.bits==8);

    /* Select all required output combinations through the production event route. */
    snprintf(path,sizeof(path),"%s/pcm-48000-2-16.wav",folder); assert(!recorder_open(a,path));
    for (unsigned ri=0;ri<5;ri++) for (unsigned channels=1;channels<=2;channels++) for (unsigned bits=8;bits<=16;bits+=8) {
        int index=ri<2 ? (int)ri : ri==2 ? 3 : ri==3 ? 5 : 6;
        event(a,DU_EV_SELECT,REC_RATE_CHOICE,index,NULL);
        event(a,DU_EV_SELECT,REC_CHANNELS,(int)channels-1,NULL);
        event(a,DU_EV_SELECT,REC_BITS,bits==16,NULL);
        snprintf(saved,sizeof(saved),"%s/convert-%u-%u-%u.wav",folder,rates[ri],channels,bits);
        assert(!recorder_save(a,saved));
        assert(a->file_format.rate==rates[ri] && a->file_format.channels==channels && a->file_format.bits==bits);
        assert(a->file_frames==(uint64_t)a->frames*rates[ri]/REC_RATE);
    }
    /* Real combo pointer/keyboard input changes the Save As preference only. */
    struct rec_wav_format actual=a->file_format;
    struct du_widget *rate=du_get(a->ui,REC_RATE_CHOICE);
    at_click_widget(a->ui,REC_RATE_CHOICE); assert(a->ui->combo_open==rate);
    at_tap(a->ui,CIUKI_KEY_HOME); at_tap(a->ui,CIUKI_KEY_ENTER);
    assert(a->save_format.rate==8000 && !a->dirty && !memcmp(&actual,&a->file_format,sizeof(actual)));
    click(a,REC_PROPERTIES);
    assert(strstr(a->ui->dialog.text,"PCM, 48000 Hz, stereo, 16-bit") && strstr(a->ui->dialog.text,"48003 frames"));
    du_dialog_close(a->ui);
    event(a,DU_EV_SELECT,REC_RATE_CHOICE,6,NULL);
    event(a,DU_EV_SELECT,REC_CHANNELS,1,NULL); event(a,DU_EV_SELECT,REC_BITS,1,NULL);

    /* Cancellation, failed writes/flush/sync/close/rename preserve the target,
     * dirty state, source properties and editing buffer, and remove the temp. */
    a->dirty=1; a->position=11; strcpy(original_path,a->path); pcm=a->pcm;
    actual=a->file_format;
    click(a,REC_SAVE); assert(a->ui->dialog.id==REC_D_SAVE);
    du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_SAVE,1,NULL);
    assert(a->dirty && !strcmp(a->path,original_path) && a->position==11);
    click(a,REC_OPEN); assert(a->ui->dialog.kind==DU_DLG_NONE); /* dirty gate retained */
    snprintf(saved,sizeof(saved),"%s/atomic.wav",folder);
    FILE *f=fopen(saved,"wb"); assert(f); assert(fwrite("original",1,8,f)==8); assert(!fclose(f));
    char temp[560]; snprintf(temp,sizeof(temp),"%s.%ld.rec-tmp",saved,(long)getpid());
    for (int fault=IO_HEADER;fault<=IO_RENAME;fault++) {
        io_fault=fault; write_call=0;
        int error=recorder_save(a,saved); io_fault=0;
        assert(error<0 && access(temp,F_OK)<0);
        assert(a->dirty && a->position==11 && a->pcm==pcm && !strcmp(a->path,original_path));
        assert(!memcmp(&a->file_format,&actual,sizeof(actual)));
        char content[9]={0}; f=fopen(saved,"rb"); assert(f && fread(content,1,9,f)==8); fclose(f);
        assert(!strcmp(content,"original"));
    }
    /* An existing exclusive temporary file is never overwritten or removed. */
    f=fopen(temp,"wb"); assert(f); fputs("foreign",f); fclose(f);
    assert(recorder_save(a,saved)==-EEXIST && !access(temp,F_OK) && a->dirty); unlink(temp);
    assert(!recorder_close(a) && a->closing);
    du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_CLOSE,0,NULL);
    assert(a->ui->dialog.id==REC_D_SAVE);
    du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_SAVE,1,NULL);
    assert(!a->closing && a->dirty && !closes && close_replies==1);
    assert(!recorder_close(a)); du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_CLOSE,0,NULL);
    du_dialog_close(a->ui); io_fault=IO_SYNC;
    event(a,DU_EV_DIALOG,REC_D_SAVE,0,saved); io_fault=0;
    assert(!a->closing && a->dirty && !closes && close_replies==2);
    assert(!recorder_close(a)); du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_CLOSE,0,NULL);
    du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_SAVE,0,saved);
    assert(!a->closing && !a->dirty && closes==1);
    /* Open cancellation also preserves a clean document. */
    click(a,REC_OPEN); assert(a->ui->dialog.id==REC_D_OPEN);
    du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_OPEN,1,NULL);
    assert(a->pcm==pcm && a->position==11 && !a->dirty && !strcmp(a->path,saved));
}
int main(int argc,char **argv)
{
    assert(argc==3); static struct du_ui ui; static uint32_t pixels[REC_W*REC_H];
    struct recorder_app a={0}; struct recorder_backend backend={start,capture,output,stop,NULL};
    du_init(&ui,pixels,REC_W,REC_H); recorder_attach(&a,&ui,NULL,&backend);
    du_render(&ui);
    assert(du_get(&ui,REC_PLAY)->disabled);
    click(&a,REC_TRIM_BEFORE); /* empty editor is safe */
    input_error=-19; click(&a,REC_RECORD); assert(!a.recording && !a.frames && strstr(a.status,"failed"));
    recorder_sources(&a,12,3);assert(a.source==3&&!strcmp(du_get(&ui,REC_SOURCE)->text,"Source: Stereo Mix"));
    click(&a,REC_SOURCE);assert(a.source==2);click(&a,REC_SOURCE);assert(a.source==3);
    recorder_sources(&a,4,0);assert(a.source==2);click(&a,REC_SOURCE);assert(a.source==2);
    recorder_sources(&a,3,0);
    input_error=0; click(&a,REC_SOURCE); event(&a,DU_EV_CHANGE,REC_GAIN,50,NULL);
    click(&a,REC_RECORD); assert(a.recording && source==1 && gain==50 && starts==2);
    recorder_pump(&a); assert(a.frames==128 && a.dirty && a.position==128 && reads==2);
    du_render(&ui);
    at_save(argv[1],"recorder-recording",&ui);
    assert(a.pcm[2]==1 && a.pcm[3]==-1);
    click(&a,REC_REVERSE); assert(a.pcm[0]==0); /* editing locked while recording */
    event(&a,DU_EV_SELECT,REC_RATE_CHOICE,0,NULL); assert(a.save_format.rate==REC_RATE);
    assert(du_get(&ui,REC_RATE_CHOICE)->disabled);
    input_error=-EIO; recorder_pump(&a); assert(!a.recording && a.frames==128 && strstr(a.status,"retained"));
    input_error=0;
    click(&a,REC_REVERSE); assert(a.pcm[0]==127 && a.pcm[1]==-127);
    a.pcm[0]=32767; a.pcm[1]=-32768; click(&a,REC_LOUDER);
    assert(a.pcm[0]==32767 && a.pcm[1]==-32768);
    click(&a,REC_QUIETER); assert(a.pcm[0]==26213 && a.pcm[1]==-26214);
    event(&a,DU_EV_CHANGE,REC_POSITION,500,NULL); assert(a.position==64);
    click(&a,REC_TRIM_BEFORE); assert(a.frames==64 && !a.position);
    event(&a,DU_EV_CHANGE,REC_POSITION,500,NULL); click(&a,REC_TRIM_AFTER); assert(a.frames==32 && a.position==32);
    {   /* the position and input-level controls are trackbars driven by the pointer */
        struct du_widget *pos=du_get(&ui,REC_POSITION), *gn=du_get(&ui,REC_GAIN);
        assert(pos->kind==DU_TRACKBAR && gn->kind==DU_TRACKBAR && pos->box.w>pos->box.h);
        unsigned before=a.position;   /* the position sits at the end after the trims */
        at_click(&ui,pos->box.x+8,pos->box.y+pos->box.h/2); du_render(&ui);
        assert(a.position<before);    /* a page click before the thumb moves back */
        before=a.position;
        at_click(&ui,pos->box.x+pos->box.w-8,pos->box.y+pos->box.h/2); du_render(&ui);
        assert(a.position>before && a.position<=a.frames);
        at_click(&ui,gn->box.x+8,gn->box.y+gn->box.h/2); du_render(&ui); assert(a.gain<100);
    }
    char path[512]; snprintf(path,sizeof(path),"%s/recording.wav",argv[1]);
    assert(!recorder_save(&a,path) && !a.dirty);
    int16_t sample=a.pcm[0];
    du_init(&ui,pixels,REC_W,REC_H);
    struct recorder_app loaded={0}; recorder_attach(&loaded,&ui,NULL,&backend);
    assert(!recorder_open(&loaded,path) && loaded.frames==32 && loaded.pcm[0]==sample);
    assert(recorder_open(&loaded,"/not-present.wav")==-ENOENT && loaded.frames==32);
    loaded.dirty=1; assert(recorder_save(&loaded,"/no-such-folder/record.wav")<0 && loaded.dirty);
    assert(!recorder_close(&loaded) && loaded.closing && ui.dialog.id==REC_D_CLOSE);
    du_dialog_close(&ui); event(&loaded,DU_EV_DIALOG,REC_D_CLOSE,2,NULL); assert(!loaded.closing && loaded.dirty);
    click(&loaded,REC_NEW); assert(loaded.frames==32);
    loaded.dirty=0; loaded.position=0; click(&loaded,REC_PLAY);
    output_error=-EINTR; recorder_pump(&loaded); assert(!loaded.position && loaded.playing);
    output_error=0;
    for (unsigned i=0;i<20 && loaded.playing;i++) recorder_pump(&loaded);
    assert(!loaded.playing && writes==32 && loaded.position==32);
    click(&loaded,REC_PLAY); output_error=-EIO; recorder_pump(&loaded); assert(!loaded.playing && strstr(loaded.status,"failed"));
    assert(stops>2);
    loaded.frames=loaded.position=0; loaded.dirty=1;
    assert(!recorder_save(&loaded,path) && !loaded.dirty);
    assert(!recorder_open(&loaded,path) && !loaded.frames);
    FILE *bad=fopen(path,"wb"); assert(bad); fputs("not a WAV",bad); fclose(bad);
    assert(recorder_open(&loaded,path)==-EINVAL && !loaded.frames);
    struct du_window window={0}; loaded.window=&window;
    corpus_tests(&loaded,argv[2]);
    recorder_destroy(&a); recorder_destroy(&loaded); du_dialog_close(&ui); unlink(path);
    puts("recorder: PASS PCM corpus/sample oracle, format selection/properties, RIFF chunks/padding/errors, 60s admission, atomic I/O failures/cancel/unsaved close, capture backpressure, effects/trim, partial writes/drain");
}
