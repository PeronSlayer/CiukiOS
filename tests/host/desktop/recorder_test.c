/* G22 production recorder model, UI and WAV round trip. SPDX-License-Identifier: MIT */
#include <unistd.h>
#include "recorder.h"
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipstore.h"
#include "../../../apps/libdeskui/mediaobj.h"
#include "../../../apps/wordpad/ole.h"
#include "acc_test.h"
#include "l10n.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int media_transport(void *ctx,struct desk_clip_wire *q,const void *p,struct desk_clip_wire *r,void **out){return clip_request(ctx,1,q,p,r,out);}
static void embedded_recording(unsigned format,void **owned,struct du_media_view *view)
{
    void *cfb=NULL;uint32_t bytes=0;struct wp_ole storage;uint8_t *stream=NULL;size_t n=0;
    assert(!du_clip_open() && !du_clip_get(format,&cfb,&bytes) && !du_clip_close());
    assert(!wp_ole_open(&storage,cfb,bytes) && !wp_ole_read(&storage,"CiukiMedia",&stream,&n));
    wp_ole_close(&storage);free(cfb);assert(n>=DU_MEDIA_HEADER);
    uint32_t payload=desk_get32(stream+28);assert(payload<=n-DU_MEDIA_HEADER);
    assert(!du_media_parse(stream,DU_MEDIA_HEADER+payload,view));*owned=stream;
}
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
    click(a,REC_OPEN); assert(a->ui->dialog.id==REC_D_PROMPT);   /* Windows 98: Save changes? (Save / Discard / Cancel) */
    du_dialog_close(a->ui); event(a,DU_EV_DIALOG,REC_D_PROMPT,2,NULL); assert(a->ui->dialog.kind==DU_DLG_NONE && a->dirty && a->position==11);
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
static void compressed_tests(struct recorder_app *a,const char *folder)
{
    const unsigned rates[]={8000,44100,48000};
    char path[512];
    for (unsigned tag=2;tag<=17;tag+=15) for (unsigned ch=1;ch<=2;ch++)
        for (unsigned r=0;r<3;r++) for (unsigned tail=0;tail<=3;tail+=3) {
            snprintf(path,sizeof(path),"%s/adpcm-%u-%u-%u-%u.wav",folder,tag,ch,rates[r],tail);
            assert(!recorder_open(a,path));
            assert(a->file_format.tag==tag && a->file_format.bits==4 && a->file_format.channels==ch);
            assert(a->save_format.tag==1 && a->save_format.bits==16 && a->save_format.rate==rates[r]);
            snprintf(path,sizeof(path),"%s/adpcm-%u-%u-%u-%u.oracle",folder,tag,ch,rates[r],tail);
            FILE *f=fopen(path,"rb"); assert(f);
            unsigned header[2]; assert(fread(header,4,2,f)==2 && a->file_frames==header[0] && a->frames==header[1]);
            for (unsigned i=0;i<a->frames*2;i++) { int16_t v; assert(fread(&v,2,1,f)==1 && a->pcm[i]==v); }
            assert(fgetc(f)==EOF); fclose(f);
            click(a,REC_PROPERTIES);
            assert(strstr(a->ui->dialog.text,tag==17 ? "IMA ADPCM" : "Microsoft ADPCM"));
            du_dialog_close(a->ui);
        }
    const char *bad[]={"no-fact","fact-short","fact-long","fact-drops-block","duplicate-fact",
        "extension-short","extension-size","samples","index","reserved","header"};
    int16_t *pcm=a->pcm; unsigned frames=a->frames;
    a->dirty=1; a->position=7;
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        snprintf(path,sizeof(path),"%s/bad-adpcm-%s.wav",folder,bad[i]);
        assert(recorder_open(a,path)==-EINVAL && a->pcm==pcm && a->frames==frames && a->dirty && a->position==7);
    }
    snprintf(path,sizeof(path),"%s/oversize-adpcm.wav",folder);
    assert(recorder_open(a,path)==-EFBIG && a->pcm==pcm && a->dirty);
    for (unsigned ch=1;ch<=2;ch++) for (unsigned r=0;r<3;r++) {
        snprintf(path,sizeof(path),"%s/pcm-48000-2-16.wav",folder); assert(!recorder_open(a,path));
        a->save_format=(struct rec_wav_format){rates[r],ch,4,17};
        snprintf(path,sizeof(path),"%s/compress-%u-%u.wav",folder,rates[r],ch);
        assert(!recorder_save(a,path) && !a->dirty && a->file_format.tag==17 && a->file_format.bits==4);
        assert(!recorder_open(a,path));
        snprintf(path,sizeof(path),"%s/compress-%u-%u.decoded",folder,rates[r],ch);
        FILE *f=fopen(path,"wb"); assert(f && fwrite(a->pcm,4,a->frames,f)==a->frames); assert(!fclose(f));
    }
    a->frames=a->position=0; a->save_format=(struct rec_wav_format){8000,1,4,17};
    snprintf(path,sizeof(path),"%s/compress-empty.wav",folder);
    assert(!recorder_save(a,path) && !recorder_open(a,path) && !a->frames);
}
static void editing_tests(struct recorder_app *a,const char *folder,const char *renders)
{
    if (!a->pcm) { a->pcm=malloc(REC_FRAMES*4); assert(a->pcm); }
    a->frames=3; a->position=3; a->dirty=0;
    for (unsigned i=0;i<3;i++) { a->pcm[i*2]=(int16_t)(1000+i); a->pcm[i*2+1]=(int16_t)(-1000-(int)i); }
    click(a,REC_SLOWER);
    assert(a->frames==6 && a->position==6 && a->dirty);
    for (unsigned i=0;i<6;i++) assert(a->pcm[i*2]==1000+(int)i/2 && a->pcm[i*2+1]==-1000-(int)i/2);
    click(a,REC_FASTER); assert(a->frames==3 && a->position==3);
    click(a,REC_ECHO); assert(a->frames==3+REC_RATE/10 && a->dirty);
    assert(a->pcm[0]==1000 && a->pcm[REC_RATE/10*2]==500 && a->pcm[REC_RATE/10*2+1]==-500);
    for (unsigned i=3;i<REC_RATE/10;i++) assert(!a->pcm[i*2] && !a->pcm[i*2+1]);
    a->frames=REC_FRAMES; a->position=17; a->dirty=0;
    click(a,REC_SLOWER); assert(a->frames==REC_FRAMES && a->position==17 && !a->dirty);
    click(a,REC_ECHO); assert(a->frames==REC_FRAMES && !a->dirty && strstr(a->status,"60 second"));
    char path[512]; snprintf(path,sizeof(path),"%s/pcm-8000-1-8.wav",folder);
    int16_t old=a->pcm[0];
    assert(recorder_splice(a,path,0)==-EFBIG && a->frames==REC_FRAMES && !a->dirty && a->pcm[0]==old);
    a->frames=4; a->position=2;
    a->pcm[0]=10; a->pcm[1]=20; a->pcm[4]=30; a->pcm[5]=40;
    assert(!recorder_splice(a,path,0) && a->dirty && a->pcm[0]==10 && a->pcm[1]==20);
    unsigned inserted=(8003u*REC_RATE+7999)/8000;
    assert(a->frames==4+inserted && a->position==2 && a->pcm[4]==-32768 && a->pcm[5]==-32768);
    assert(a->pcm[(inserted+2)*2]==30 && a->pcm[(inserted+2)*2+1]==40);
    a->frames=1; a->position=0; a->pcm[0]=-100; a->pcm[1]=32767;
    assert(!recorder_splice(a,path,1) && a->frames==inserted && a->pcm[0]==-32768 && a->pcm[1]==-1);
    a->playing=1; assert(recorder_splice(a,path,0)==-EINVAL); a->playing=0;
    click(a,REC_STOP); du_menu_open(a->ui,2,1); du_render(a->ui); at_save(renders,"recorder-effects",a->ui);
    du_menu_close(a->ui);
    /* Actual toolkit menu keyboard dispatch, with a focused trackbar. */
    unsigned before=a->frames; a->ui->focus=(int)(du_get(a->ui,REC_POSITION)-a->ui->widgets);
    at_chord(a->ui,DU_KEY_LALT,CIUKI_KEY_C); assert(a->ui->menu==2);
    at_tap(a->ui,CIUKI_KEY_S); assert(a->frames==(before+1)/2);
    recorder_inputs(a,(1u<<1)|(1u<<3),3);
    assert(a->source==3 && !strcmp(du_combo_text(du_get(a->ui,REC_SOURCE)),"Stereo Mix"));
    event(a,DU_EV_SELECT,REC_SOURCE,0,NULL); assert(a->source==1);
    read_once=0; click(a,REC_RECORD); assert(a->recording && source==1); click(a,REC_STOP);
    recorder_inputs(a,1,3); assert(a->source==0 && du_get(a->ui,REC_SOURCE)->disabled);
    recorder_inputs(a,0,0); assert(du_get(a->ui,REC_RECORD)->disabled && du_get(a->ui,REC_SOURCE)->disabled && du_get(a->ui,REC_GAIN)->disabled);
    unsigned calls=starts; click(a,REC_RECORD); assert(!a->recording && starts==calls);
    du_render(a->ui); at_save(renders,"recorder-no-inputs",a->ui);
}
static void round2_formats(struct recorder_app *a,const char *folder)
{
    char source[512],path[512];snprintf(source,sizeof(source),"%s/pcm-48000-2-16.wav",folder);
    /* fx-bc-ax9 adds CCITT A-law (6) and u-law (7), mono and stereo. */
    const struct rec_wav_format formats[]={{8000,1,4,2},{44100,2,4,2},{8000,1,0,49},{48000,1,0,49},{8000,1,8,6},{22050,2,8,7}};
    for(unsigned f=0;f<6;f++) {
        assert(!recorder_open(a,source));a->save_format=formats[f];
        unsigned count=(unsigned)((uint64_t)a->frames*formats[f].rate/REC_RATE);
        snprintf(path,sizeof(path),"%s/round2-%u-%u.wav",folder,formats[f].tag,formats[f].rate);
        assert(!recorder_save(a,path));assert(!recorder_open(a,path));
        assert(a->file_frames==count && a->file_format.tag==formats[f].tag);
    }
    /* G.711 imports without fact; decoded samples reach the 48 kHz editing
     * buffer through the repeat/drop converter, frame for frame. */
    for(unsigned tag=6;tag<=7;tag++) {
        snprintf(path,sizeof(path),"%s/g711-%u.wav",folder,tag);
        assert(!recorder_open(a,path) && a->file_format.tag==tag && a->file_format.bits==8 &&
               a->file_format.channels==2 && a->file_frames==3001 && a->save_format.tag==1);
        snprintf(path,sizeof(path),"%s/g711-%u.oracle",folder,tag);
        FILE *o=fopen(path,"rb");assert(o);int16_t want[2*3001];assert(fread(want,2,2*3001,o)==2*3001);fclose(o);
        for(unsigned i=0;i<a->frames;i++){unsigned at=(unsigned)((uint64_t)i*11025/48000);
            assert(a->pcm[2*i]==want[2*at] && a->pcm[2*i+1]==want[2*at+1]);}
        du_render(a->ui);
        click(a,REC_PROPERTIES);assert(strstr(a->ui->dialog.text,tag==6 ? "CCITT A-Law" : "CCITT u-Law"));du_dialog_close(a->ui);
    }
    snprintf(path,sizeof(path),"%s/g711-odd.wav",folder);assert(recorder_open(a,path)==-EINVAL);
    /* The format list selects the G.711 tags. */
    assert(!recorder_open(a,source));
    event(a,DU_EV_SELECT,REC_BITS,5,NULL);assert(a->save_format.tag==6 && a->save_format.bits==8);
    event(a,DU_EV_SELECT,REC_BITS,6,NULL);assert(a->save_format.tag==7 && a->save_format.bits==8);
    assert(du_get(a->ui,REC_BITS)->count==7);
    event(a,DU_EV_SELECT,REC_BITS,1,NULL);assert(a->save_format.tag==1 && a->save_format.bits==16);
    assert(!recorder_open(a,source));
    for(unsigned n=1919;n<=1921;n++) {
        struct rec_gsm *g=rec_gsm_begin(8000);assert(g);
        for(unsigned at=0;at<n;) {unsigned take=n-at;if(take>127)take=127;assert(!rec_gsm_push(g,a->pcm+at*2,take));at+=take;}
        struct rec_wav_format fmt={8000,1,0,49};assert(rec_gsm_matches(g,a->pcm,n,&fmt));
        a->pcm[0]^=1;assert(!rec_gsm_matches(g,a->pcm,n,&fmt));a->pcm[0]^=1;
        FILE *file=tmpfile();unsigned count=0;assert(file && !rec_gsm_save(file,g,&count) && count==n/6);rewind(file);
        int16_t *decoded=NULL;unsigned frames=0,file_frames=0;
        assert(!rec_wav_read(file,&decoded,&frames,&fmt,&file_frames) && file_frames==n/6);
        free(decoded);fclose(file);free(g);
    }
    /* The live filter is active while capture is running and kept for Save. */
    a->frames=a->position=0;a->dirty=0;a->save_format=(struct rec_wav_format){8000,1,0,49};
    recorder_inputs(a,3,0);read_once=0;click(a,REC_RECORD);assert(a->recording && a->compressed);
    recorder_pump(a);assert(a->frames==128 && rec_gsm_matches(a->compressed,a->pcm,a->frames,&a->save_format));
    click(a,REC_STOP);snprintf(path,sizeof(path),"%s/round2-live.wav",folder);assert(!recorder_save(a,path));
    assert(!recorder_open(a,path) && a->file_format.tag==49 && a->file_frames==21);
}
static unsigned properties_calls;
static int properties(void *ctx) { assert(ctx==&properties_calls);properties_calls++;return 0; }
static void clipboard_tests(struct recorder_app *a,const char *folder)
{
    struct clip_store clip;clip_init(&clip);du_clip_bind(media_transport,&clip);
    a->recording=a->playing=0;a->frames=3;a->position=1;a->dirty=0;
    const int16_t original[]={30000,-30000,10000,-10000,-30000,30000};
    memcpy(a->pcm,original,sizeof(original));assert(!recorder_copy_object(a));
    click(a,REC_PASTE_INSERT);assert(a->frames==6 && a->position==1 && a->dirty);
    const int16_t inserted[]={30000,-30000,30000,-30000,10000,-10000,-30000,30000,10000,-10000,-30000,30000};
    assert(!memcmp(a->pcm,inserted,sizeof(inserted)));
    /* External standard RIFF data follows the same independent PCM oracle. */
    void *owned=NULL;struct du_media_view wave;int object=du_clip_register("Embedded Object");
    embedded_recording((unsigned)object,&owned,&wave);
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(DESK_CF_RIFF,wave.media,wave.bytes) && !du_clip_close());free(owned);
    a->frames=3;a->position=0;a->dirty=0;memcpy(a->pcm,original,sizeof(original));
    click(a,REC_PASTE_MIX);assert(a->frames==3 && !a->position && a->dirty);
    const int16_t mixed[]={32767,-32768,20000,-20000,-32768,32767};
    assert(!memcmp(a->pcm,mixed,sizeof(mixed)));
    a->position=2;assert(!recorder_paste(a,1) && a->frames==5);
    a->frames=REC_FRAMES;a->position=0;a->dirty=0;
    int16_t first=a->pcm[0];assert(recorder_paste(a,0)==-EFBIG && a->frames==REC_FRAMES && !a->dirty && a->pcm[0]==first);
    a->recording=1;assert(recorder_paste(a,1)==-EBUSY && a->pcm[0]==first);a->recording=0;
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(DESK_CF_RIFF,"broken",6) && !du_clip_close());
    assert(recorder_paste(a,1)==-EINVAL && a->frames==REC_FRAMES && !a->dirty && a->pcm[0]==first);
    /* A full editor buffer fits the existing clipboard budget once, and its
     * self-contained OLE sound can be pasted without any source file. */
    a->frames=REC_FRAMES;a->position=0;memset(a->pcm,0,REC_FRAMES*4);a->pcm[REC_FRAMES*2-1]=12345;
    assert(!recorder_copy_object(a) && clip.bytes<=DESK_CLIP_BYTES_MAX);
    a->frames=0;assert(!recorder_paste(a,0) && a->frames==REC_FRAMES && a->pcm[REC_FRAMES*2-1]==12345);
    a->frames=3;a->position=1;a->audio_properties=properties;a->properties_ctx=&properties_calls;
    click(a,REC_AUDIO_PROPERTIES);assert(properties_calls==1);
    for(unsigned language=0;language<2;language++) {
        assert(!ciuki_intl_set_language(language ? "it" : "en"));
        static struct du_ui review;static struct recorder_app model;static uint32_t pixels[REC_W*REC_H];
        memset(&model,0,sizeof(model));du_init(&review,pixels,REC_W,REC_H);assert(!du_theme_use(&review,"Ciuki Blue"));recorder_attach(&model,&review,NULL,&a->backend);
        du_menu_open(&review,1,1);du_render(&review);at_save(folder,language ? "recorder-edit-it" : "recorder-edit-en",&review);du_menu_close(&review);
        du_menu_open(&review,3,1);du_render(&review);at_save(folder,language ? "recorder-help-menu-it" : "recorder-help-menu-en",&review);du_menu_close(&review);
        click(&model,REC_HELP);assert(review.dialog.id==REC_HELP);du_render(&review);at_save(folder,language ? "recorder-help-it" : "recorder-help-en",&review);du_dialog_close(&review);
        recorder_destroy(&model);
    }
    assert(!ciuki_intl_set_language("en"));du_clip_bind(NULL,NULL);clip_destroy(&clip);
    puts("PASS fx-mmfm Recorder: clipboard insert suffix, saturated mix/extension, malformed/limit/busy atomicity, Audio Properties and EN/IT Help");
}
static void dialog_combo(struct du_ui *u,unsigned slot,unsigned value)
{
    struct du_widget *w=&u->dialog.items[slot];
    at_click(u,w->box.x+w->box.w/2,w->box.y+w->box.h/2);
    at_tap(u,CIUKI_KEY_HOME);
    for (unsigned i=0;i<value;i++) at_tap(u,CIUKI_KEY_DOWN);
    at_tap(u,CIUKI_KEY_ENTER);
}
static void dialog_button(struct du_ui *u,unsigned slot)
{
    struct du_rect b=u->dialog.items[slot].box;at_click(u,b.x+b.w/2,b.y+b.h/2);
}
static void conversion_layout(struct du_ui *u)
{
    unsigned used[128]={0};
    for (unsigned i=0;i<u->dialog.count;i++) {
        const struct du_widget *w=&u->dialog.items[i];if (w->hidden || w->disabled) continue;
        assert(w->box.x>=0 && w->box.y>=0 && w->box.x+w->box.w<=u->canvas.width && w->box.y+w->box.h<=u->canvas.height);
        if (w->kind==DU_BUTTON || w->kind==DU_LABEL) assert(du_label_width(w->text)+(w->kind==DU_BUTTON ? 8 : 0)<=w->box.w);
        char plain[DU_TEXT_MAX];unsigned mark=0;ciuki_intl_accel(w->text,plain,sizeof(plain),&mark);
        if (!mark) continue;
        unsigned c=(unsigned char)plain[mark-1];if (c>='A' && c<='Z') c+='a'-'A';
        assert(c<128 && !used[c]);used[c]=1;
    }
}
static void conversion_tests(struct recorder_app *a,const char *folder,const char *renders)
{
    char path[512];snprintf(path,sizeof(path),"%s/pcm-48000-2-16.wav",folder);
    assert(!recorder_open(a,path));
    int16_t *original=a->pcm;unsigned count=a->frames;a->position=11;
    struct rec_wav_format before=a->save_format;
    const int faults[]={IO_HEADER,IO_DATA,IO_FLUSH,IO_CLOSE};
    for (unsigned i=0;i<sizeof(faults)/sizeof(faults[0]);i++) {
        io_fault=faults[i];write_call=0;
        assert(recorder_convert(a,&(struct rec_wav_format){8000,1,8,1})==-EIO);
        assert(a->pcm==original && a->frames==count && a->position==11 && !a->dirty);
        assert(!memcmp(&before,&a->save_format,sizeof(before)));
    }
    io_fault=0;
    assert(recorder_convert(a,&(struct rec_wav_format){8000,3,8,1})==-EINVAL && a->pcm==original);
    a->playing=1;assert(recorder_convert(a,&before)==-EBUSY && a->pcm==original);a->playing=0;
    /* Independent PCM oracle: stereo -> mono averages channels, then drops
     * the low byte. Resampling picks every sixth original input frame. */
    int16_t expected[8];
    for (unsigned i=0;i<8;i++) {
        int v=(expected_sample(i*6,0,16)+expected_sample(i*6,1,16))/2;
        expected[i]=(int16_t)((v>>8)*256);
    }
    assert(!recorder_convert(a,&(struct rec_wav_format){8000,1,8,1}));
    assert(a->dirty && a->position==11 && a->save_format.rate==8000 && a->file_format.channels==1);
    assert(!strcmp(a->path,path));
    for (unsigned i=0;i<8;i++) assert(a->pcm[i*12]==expected[i] && a->pcm[i*12+1]==expected[i]);
    assert(!recorder_open(a,path));check_import(a,48000,2,16,48003); /* source unchanged */
    for (unsigned tag=0;tag<7;tag++) {
        static const unsigned tags[]={1,1,17,2,49,6,7},bits[]={8,16,4,4,0,8,8};
        assert(!recorder_open(a,path));
        assert(!recorder_convert(a,&(struct rec_wav_format){8000,1,bits[tag],tags[tag]}));
        assert(a->file_format.tag==tags[tag] && a->save_format.tag==tags[tag] && a->dirty);
    }
    /* Sound format and recording-format choosers own independent custom
     * rates: changing one must not relabel the other's retained source rate. */
    snprintf(path,sizeof(path),"%s/custom.wav",folder);assert(!recorder_open(a,path));
    click(a,REC_PROPERTIES);dialog_combo(a->ui,5,1);dialog_button(a->ui,6);
    dialog_combo(a->ui,5,0);dialog_button(a->ui,0);du_dialog_close(a->ui);
    assert(a->save_format.rate==8000 && a->file_format.rate==12345);
    click(a,REC_PROPERTIES);dialog_button(a->ui,6);
    assert(a->ui->dialog.items[5].value==7 && !strcmp(a->ui->dialog.items[5].items[7].text[0],"12345 Hz"));
    dialog_combo(a->ui,9,4);dialog_combo(a->ui,9,1);dialog_combo(a->ui,5,7);
    assert(a->draft_format.rate==12345);at_tap(a->ui,DU_KEY_ESC);du_dialog_close(a->ui);
    assert(a->save_format.rate==8000 && a->file_format.rate==12345 && !a->dirty);
    snprintf(path,sizeof(path),"%s/pcm-48000-2-16.wav",folder);
    for (unsigned language=0;language<2;language++) {
        assert(!ciuki_intl_set_language(language ? "it" : "en"));
        static struct du_ui review;static struct recorder_app model;static uint32_t pixels[REC_W*REC_H];
        memset(&model,0,sizeof(model));du_init(&review,pixels,REC_W,REC_H);
        assert(!du_theme_use(&review,"Ciuki Blue"));recorder_attach(&model,&review,NULL,&a->backend);
        struct recorder_app *r=&model;
        assert(!recorder_open(r,path));
        click(r,REC_PROPERTIES);assert(r->ui->dialog.id==REC_PROPERTIES && !r->format_scope);
        assert(strstr(r->ui->dialog.text,"48000 Hz"));conversion_layout(r->ui);
        du_render(r->ui);at_save(renders,language ? "recorder-properties-it" : "recorder-properties-en",r->ui);
        dialog_button(r->ui,6);assert(r->ui->dialog.id==REC_D_CONVERT && du_dialog_depth(r->ui)==1);
        dialog_combo(r->ui,9,0);dialog_combo(r->ui,5,0);dialog_combo(r->ui,7,0);
        conversion_layout(r->ui);
        du_render(r->ui);at_save(renders,language ? "recorder-convert-it" : "recorder-convert-en",r->ui);
        original=r->pcm;at_tap(r->ui,DU_KEY_ESC);
        assert(r->ui->dialog.id==REC_PROPERTIES && r->pcm==original && !r->dirty && r->save_format.rate==48000);
        dialog_button(r->ui,6);dialog_combo(r->ui,9,0);dialog_combo(r->ui,5,0);dialog_combo(r->ui,7,0);
        original=r->pcm;io_fault=IO_FLUSH;dialog_button(r->ui,0);
        assert(r->ui->dialog.id==REC_D_CONVERT && r->pcm==original && !r->dirty);
        io_fault=0;dialog_button(r->ui,0);
        assert(strstr(r->ui->dialog.text,"8000 Hz"));
        assert(r->ui->dialog.id==REC_PROPERTIES && r->dirty && r->save_format.rate==8000 && r->save_format.bits==8);
        du_dialog_close(r->ui);
        assert(!recorder_open(r,path));click(r,REC_PROPERTIES);dialog_combo(r->ui,5,1);dialog_button(r->ui,6);
        dialog_combo(r->ui,9,4);
        assert(r->ui->dialog.items[5].disabled && r->ui->dialog.items[7].disabled);
        conversion_layout(r->ui);
        du_render(r->ui);at_save(renders,language ? "recorder-gsm-selection-it" : "recorder-gsm-selection-en",r->ui);
        original=r->pcm;dialog_button(r->ui,0);
        assert(r->pcm==original && !r->dirty && r->save_format.tag==49 && r->save_format.rate==8000 && r->save_format.channels==1);
        du_dialog_close(r->ui);recorder_destroy(r);
    }
    assert(!ciuki_intl_set_language("en"));
    puts("PASS fx-cxmmgaps: atomic conversion faults, PCM quantization/resampling oracle, seven ACM formats, nested Convert Now/Cancel and GSM recording format");fflush(stdout);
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
    recorder_inputs(&a,12,3);assert(a.source==3&&!strcmp(du_combo_text(du_get(&ui,REC_SOURCE)),"Stereo Mix"));
    event(&a,DU_EV_SELECT,REC_SOURCE,0,NULL);assert(a.source==2);event(&a,DU_EV_SELECT,REC_SOURCE,1,NULL);assert(a.source==3);
    recorder_inputs(&a,4,0);assert(a.source==2);event(&a,DU_EV_SELECT,REC_SOURCE,0,NULL);assert(a.source==2);
    recorder_inputs(&a,3,0);
    input_error=0; event(&a,DU_EV_SELECT,REC_SOURCE,1,NULL); assert(a.source==1); event(&a,DU_EV_CHANGE,REC_GAIN,50,NULL);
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
    {struct clip_store clip;clip_init(&clip);du_clip_bind(media_transport,&clip);assert(a.dirty && a.frames==32);
        click(&a,REC_COPY_OBJECT);assert(!strcmp(a.status,"Sound object copied"));int object=du_clip_register("Embedded Object");void *data=NULL;uint32_t bytes=0;
        assert(!du_clip_open() && !du_clip_get((unsigned)object,&data,&bytes) && !du_clip_close());
        assert(bytes>512 && !memcmp((uint8_t *)data+512,"CIUKMED1",8) && !memcmp((uint8_t *)data+512+256,"RIFF",4));
        assert(a.frames==32 && a.dirty && a.edit_menu[4].id==REC_COPY_OBJECT);free(data);
        void *original=NULL;
        struct du_media_view baseline,view;
        embedded_recording((unsigned)object,&original,&baseline);
        char saved_path[sizeof(a.path)];memcpy(saved_path,a.path,sizeof(saved_path));
        const unsigned lengths[]={224,240,255};
        for(unsigned i=0;i<sizeof(lengths)/sizeof(lengths[0]);i++){
            /* Valid absolute native paths: both components fit FAT long names.
             * They intentionally need not exist; live PCM is the embedded data. */
            const char name[]="recording.wav";size_t tail=sizeof(name)-1,length=lengths[i];
            memset(a.path,'d',length);a.path[0]='/';a.path[length-tail-1]='/';
            memcpy(a.path+length-tail,name,sizeof(name));
            assert(strlen(a.path)==length && !recorder_copy_object(&a));
            embedded_recording((unsigned)object,&data,&view);assert(!strcmp(view.source,name));
            assert(view.bytes==baseline.bytes && !memcmp(view.media,baseline.media,view.bytes));
            assert(strlen(a.path)==length && a.frames==32 && a.position==32 && a.dirty);free(data);
        }
        /* A legal 254-byte basename whose euro sign crosses the 223-byte
         * metadata boundary must be shortened before the whole UTF-8 sequence. */
        a.path[0]='/';memset(a.path+1,'n',221);memcpy(a.path+222,"\xe2\x82\xac",3);
        memset(a.path+225,'t',30);a.path[255]=0;
        assert(!recorder_copy_object(&a));
        embedded_recording((unsigned)object,&data,&view);assert(strlen(view.source)==221);
        for(unsigned i=0;i<221;i++)assert(view.source[i]=='n');
        assert(view.bytes==baseline.bytes && !memcmp(view.media,baseline.media,view.bytes));
        assert(strlen(a.path)==255 && !memcmp(a.path+222,"\xe2\x82\xac",3));
        assert(a.frames==32 && a.position==32 && a.dirty);
        memcpy(a.path,saved_path,sizeof(a.path));free(data);free(original);
        du_clip_bind(NULL,NULL);clip_destroy(&clip);}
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
    click(&loaded,REC_NEW); assert(ui.dialog.id==REC_D_PROMPT); du_dialog_close(&ui); event(&loaded,DU_EV_DIALOG,REC_D_PROMPT,2,NULL);
    assert(loaded.frames==32 && loaded.dirty);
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
    {   /* fx-area-accessories: File > Save, File > Revert and the Save changes? prompt of New and Open. */
        char own[512]; snprintf(own,sizeof(own),"%s/save-revert.wav",argv[1]);
        assert(a.frames==32 && !recorder_save(&a,own) && !a.dirty);
        int16_t was=a.pcm[0];
        click(&a,REC_STOP); assert(a.file_menu[4].flags&DU_ITEM_DISABLED);          /* clean: nothing to revert */
        a.pcm[0]=(int16_t)(was+7); a.dirty=1; click(&a,REC_STOP); assert(!(a.file_menu[4].flags&DU_ITEM_DISABLED));
        click(&a,REC_REVERT); assert(a.pcm[0]==was && !a.dirty && !strcmp(a.path,own) && strstr(a.status,"Reverted"));
        a.pcm[0]=(int16_t)(was+9); a.dirty=1; click(&a,REC_SAVE_FILE);              /* Save writes back to the open file */
        assert(!a.dirty && ui.dialog.kind==DU_DLG_NONE);
        assert(!recorder_open(&loaded,own) && loaded.pcm[0]==(int16_t)(was+9));
        char keep[256]; strcpy(keep,a.path); a.path[0]=0; a.dirty=1; click(&a,REC_SAVE_FILE);   /* an unnamed recording asks for a name */
        assert(ui.dialog.id==REC_D_SAVE); du_dialog_close(&ui); strcpy(a.path,keep);
        click(&a,REC_NEW); assert(ui.dialog.id==REC_D_PROMPT);                       /* Cancel keeps the edit */
        du_dialog_close(&ui); event(&a,DU_EV_DIALOG,REC_D_PROMPT,2,NULL); assert(a.frames==32 && a.dirty);
        click(&a,REC_NEW); du_dialog_close(&ui); event(&a,DU_EV_DIALOG,REC_D_PROMPT,1,NULL);   /* Discard */
        assert(!a.frames && !a.dirty && !a.path[0]);
        assert(!recorder_open(&a,own)); a.pcm[0]=(int16_t)(was+11); a.dirty=1;
        click(&a,REC_OPEN); assert(ui.dialog.id==REC_D_PROMPT);                      /* Save, then the Open dialog */
        du_dialog_close(&ui); event(&a,DU_EV_DIALOG,REC_D_PROMPT,0,NULL);
        assert(!a.dirty && ui.dialog.id==REC_D_OPEN); du_dialog_close(&ui);
        assert(!recorder_open(&loaded,own) && loaded.pcm[0]==(int16_t)(was+11));
        a.path[0]=0; a.dirty=1; click(&a,REC_NEW); du_dialog_close(&ui);              /* unnamed: Save goes through Save As, New follows */
        event(&a,DU_EV_DIALOG,REC_D_PROMPT,0,NULL); assert(ui.dialog.id==REC_D_SAVE);
        du_dialog_close(&ui); event(&a,DU_EV_DIALOG,REC_D_SAVE,0,own);
        assert(!a.dirty && !a.frames && !a.path[0]);
        unlink(own);
    }
    struct du_window window={0}; loaded.window=&window;
    corpus_tests(&loaded,argv[2]);
    compressed_tests(&loaded,argv[2]); round2_formats(&loaded,argv[2]); editing_tests(&loaded,argv[2],argv[1]);
    clipboard_tests(&loaded,argv[1]);
    conversion_tests(&loaded,argv[2],argv[1]);
    recorder_destroy(&a); recorder_destroy(&loaded); du_dialog_close(&ui); unlink(path);
    puts("recorder: PASS PCM corpus/sample oracle, format selection/properties, RIFF chunks/padding/errors, 60s admission, atomic I/O failures/cancel/unsaved close, capture backpressure, effects/trim, partial writes/drain");fflush(stdout);
}
