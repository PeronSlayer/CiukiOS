/* Bounded PCM recorder/editor. SPDX-License-Identifier: MIT */
#include <unistd.h>
#include "l10n.h"
#include "recorder.h"
#include "../libdeskui/mediaobj.h"
#include "../libdeskui/clipboard.h"
#include "../wordpad/ole.h"
#include "../desktop/profile.h" /* sec-user-04: My Documents is per user */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"   /* CIUKI_SIZEFMT_DECIMAL: the user's decimal separator */
static const unsigned save_rates[]={8000,11025,16000,22050,32000,44100,48000};
static const char *const rate_names[]={N_("8000 Hz"),N_("11025 Hz"),N_("16000 Hz"),N_("22050 Hz"),N_("32000 Hz"),N_("44100 Hz"),N_("48000 Hz")};
static const struct du_item channel_items_en[]={{.text={N_("Mono")}},{.text={N_("Stereo")}}};
static struct du_item channel_items[2];
/* The Windows 98 ACM formats Sound Recorder offers; A-law and u-law are the
 * CCITT G.711 codec's (fx-bc-ax9). Index order: see format_tags. */
static const struct du_item bit_items_en[]={{.text={N_("8-bit PCM")}},{.text={N_("16-bit PCM")}},{.text={N_("IMA ADPCM")}},{.text={N_("MS ADPCM")}},{.text={N_("GSM 6.10")}},
    {.text={N_("CCITT A-Law")}},{.text={N_("CCITT u-Law")}}};
#define FORMAT_ITEMS 7u
static const unsigned format_tags[FORMAT_ITEMS]={1,1,17,2,49,6,7},format_bits[FORMAT_ITEMS]={8,16,4,4,0,8,8};
static struct du_item bit_items[FORMAT_ITEMS];   /* translated copies: the combos keep the pointer */
static int format_index(const struct rec_wav_format *f)
{
    for (unsigned i=0;i<FORMAT_ITEMS;i++) if (format_tags[i]==f->tag && (f->tag!=1 || format_bits[i]==f->bits)) return (int)i;
    return 1;
}
static void select_format(struct recorder_app *a)
{
    unsigned selected=7;
    for (unsigned i=0;i<2;i++) channel_items[i].text[0]=_(channel_items_en[i].text[0]);
    for (unsigned i=0;i<FORMAT_ITEMS;i++) bit_items[i].text[0]=_(bit_items_en[i].text[0]);
    for (unsigned i=0;i<7;i++) {
        a->rate_items[i].text[0]=_(rate_names[i]);
        if (save_rates[i]==a->save_format.rate) selected=i;
    }
    snprintf(a->custom_rate,sizeof(a->custom_rate),"%u Hz",a->save_format.rate);
    a->rate_items[7].text[0]=a->custom_rate;
    du_combo_set(du_get(a->ui,REC_RATE_CHOICE),a->rate_items,selected==7 ? 8 : 7,(int)selected);
    du_combo_set(du_get(a->ui,REC_CHANNELS),channel_items,2,(int)a->save_format.channels-1);
    du_combo_set(du_get(a->ui,REC_BITS),bit_items,FORMAT_ITEMS,format_index(&a->save_format));
    for (int id=REC_RATE_CHOICE;id<=REC_BITS;id++) du_invalidate(a->ui,du_get(a->ui,id)->box);
}
#define REC_REVERT_SLOT 4
static void show(struct recorder_app *a)
{
    for (unsigned i=0;i<7;i++) a->file_menu[i].flags=a->recording || a->playing ? DU_ITEM_DISABLED : 0;
    if (!a->path[0] || !a->dirty) a->file_menu[REC_REVERT_SLOT].flags|=DU_ITEM_DISABLED;   /* Revert needs an edited file */
    for (unsigned i=0;i<8;i++) a->edit_menu[i].flags=a->recording || a->playing ? DU_ITEM_DISABLED : 0;
    for (unsigned i=0;i<6;i++) a->effects_menu[i].flags=a->recording || a->playing || !a->frames ? DU_ITEM_DISABLED : 0;
    struct du_widget *w=du_get(a->ui,REC_STATUS);
    const char *point=CIUKI_SIZEFMT_DECIMAL();   /* the user's decimal separator, as Windows 98's Sound Recorder */
    char text[256]; snprintf(text,sizeof(text),"%s  %u%s%02u / %u%s%02u s%s",a->status,
        a->position/REC_RATE,point,a->position%REC_RATE/480,a->frames/REC_RATE,point,a->frames%REC_RATE/480,
        a->dirty ? _("  (unsaved)") : "");
    if (w && strcmp(w->text,text)) { du_set_text(w,text); du_invalidate(a->ui,w->box); }
    for (unsigned i=0;i<a->ui->count;i++) {
        w=&a->ui->widgets[i]; int disabled=0;
        if (w->id==REC_RECORD) disabled=a->recording || a->playing || a->frames==REC_FRAMES || !a->inputs;
        if (w->id==REC_PLAY) disabled=a->recording || a->playing || !a->frames;
        if (w->id==REC_SOURCE || w->id==REC_GAIN || (w->id>=REC_SAVE && w->id<=REC_POSITION))
            disabled=a->recording || a->playing;
        if (w->id==REC_SOURCE) disabled|=!(a->inputs & (a->inputs-1));
        if (w->id==REC_GAIN) disabled|=!a->inputs;
        if (w->id>=REC_RATE_CHOICE && w->id<=REC_BITS) disabled=a->recording || a->playing;
        if (w->disabled!=disabled) { w->disabled=(uint8_t)disabled; du_invalidate(a->ui,w->box); }
        if (w->id==REC_POSITION && a->ui->capture<0) {
            int value=a->frames ? (int)((uint64_t)a->position*1000/a->frames) : 0;
            if (w->value!=value) { w->value=value; du_invalidate(a->ui,w->box); }
        }
    }
}
int recorder_copy_object(struct recorder_app *a)
{
    if(a->recording || a->playing || !a->frames)return -EBUSY;
    FILE *f=tmpfile();if(!f)return -errno;
    struct rec_wav_format fmt={REC_RATE,2,16,1};unsigned frames=0;
    int e=rec_wav_write(f,a->pcm,a->frames,&fmt,&frames);long size=-1;
    if(!e && (fflush(f) || fseek(f,0,SEEK_END)))e=-EIO;
    if(!e){size=ftell(f);if(size<=0 || size>(long)(DU_MEDIA_MAX-256))e=-EFBIG;}
    uint8_t *wav=e?NULL:malloc((size_t)size);if(!e && !wav)e=-ENOMEM;
    if(!e && (fseek(f,0,SEEK_SET) || fread(wav,1,(size_t)size,f)!=(size_t)size))e=-EIO;
    if(fclose(f) && !e)e=-EIO;
    /* Source is display metadata: a long pathname must not prevent embedding
     * the independent in-memory recording. Prefer its complete basename, and
     * shorten only a basename that cannot fit, at a UTF-8 character boundary. */
    char display[DU_MEDIA_HEADER-32];const char *source=a->path;
    if(strlen(source)>=sizeof(display))source=acc_basename(source);
    size_t length=strlen(source);
    if(length>=sizeof(display)){
        length=sizeof(display)-1;
        while(length && ((unsigned char)source[length]&0xc0)==0x80)length--;
    }
    memcpy(display,source,length);display[length]=0;
    void *object=NULL;uint32_t n=0;
    if(!e)e=du_media_pack(0,0,(uint32_t)((uint64_t)a->frames*1000/REC_RATE),0,display,wav,(uint32_t)size,&object,&n);
    if(!e)e=du_media_copy(object,n);
    free(wav);free(object);return e;
}
void recorder_inputs(struct recorder_app *a,unsigned mask,unsigned preferred)
{
    static const char *const names[]={N_("Microphone"),N_("Line In"),N_("CD Audio"),N_("Stereo Mix")};
    a->inputs=mask&15;
    if (preferred>=4 || !(a->inputs & (1u<<preferred))) {
        preferred=0;
        while (preferred<4 && !(a->inputs & (1u<<preferred))) preferred++;
    }
    a->source=preferred<4 ? preferred : 0;
    /* upd13b: a drop-down list of the inputs the device has (a push button whose caption carried the input broke
     * design-language principle 4; Windows 98 chooses the recording source in a list). */
    unsigned count=0, selected=0;
    for (unsigned i=0;i<4;i++) if (a->inputs & (1u<<i)) {
        if (i==a->source) selected=count;
        a->source_map[count]=i; a->source_items[count++]=(struct du_item){.text={_(names[i])}};
    }
    if (!count) a->source_items[count++]=(struct du_item){.text={_("Unavailable")}};
    struct du_widget *w=du_get(a->ui,REC_SOURCE);
    if (w) { du_combo_set(w,a->source_items,count,(int)selected); du_invalidate(a->ui,w->box); }
    show(a);
}
static void stop(struct recorder_app *a)
{
    int e=a->backend.stop ? a->backend.stop(a->backend.ctx) : 0;
    a->recording=a->playing=0;
    snprintf(a->status,sizeof(a->status),e ? _("Stop failed (error %d)") : _("Stopped"),e);
}
static void fail(struct recorder_app *a, int error)
{
    stop(a);
    const char *reason=error==-ENODEV ? _("no audio device is available") :
        error==-EOPNOTSUPP ? _("this audio driver does not support recording") :
        error==-EBUSY ? _("the audio device is in use") :
        error==-ENOMEM ? _("not enough memory") : _("device error or capture overrun");
    snprintf(a->status,sizeof(a->status),_("Audio failed: %s; captured data retained"),reason);
}
void recorder_pump(struct recorder_app *a)
{
    /* At most 1024 frames per turn; the UI remains responsive to Stop. */
    if (a->recording) for (unsigned i=0;i<8 && a->recording;i++) {
        unsigned n=REC_FRAMES-a->frames; if (n>128) n=128;
        if (!n) { stop(a); break; }
        int r=a->backend.read ? a->backend.read(a->backend.ctx,a->pcm+a->frames*2,n) : -ENODEV;
        if (r==-EAGAIN || r==-EINTR) break;
        if (r<0 || (unsigned)r>n) { fail(a,r<0 ? r : -EIO); break; }
        if (!r) break;
        int codec_error=a->compressed ? rec_gsm_push(a->compressed,a->pcm+a->frames*2,(unsigned)r) : 0;
        a->frames+=(unsigned)r; a->position=a->frames; a->dirty=1;
        if(codec_error){free(a->compressed);a->compressed=NULL;fail(a,codec_error);break;}
    }
    if (a->playing) {
        unsigned n=a->frames-a->position; if (n>1024) n=1024;
        if (!n) {
            int r=a->backend.write ? a->backend.write(a->backend.ctx,NULL,0) : 0;
            if (r<0 && r!=-EAGAIN && r!=-EINTR) fail(a,r);
            else if (!r) stop(a);
        }
        else {
            int r=a->backend.write ? a->backend.write(a->backend.ctx,a->pcm+a->position*2,n) : -ENODEV;
            if (r>=0 && (unsigned)r<=n) a->position+=(unsigned)r;
            else if (r!=-EAGAIN && r!=-EINTR) fail(a,r<0 ? r : -EIO);
        }
    }
    show(a);
}
int recorder_save(struct recorder_app *a,const char *path)
{
    if (a->recording || a->playing || !path || strlen(path)>=sizeof(a->path)) return -EINVAL;
    char temp[288]; snprintf(temp,sizeof(temp),"%s.%ld.rec-tmp",path,(long)getpid());
    FILE *f=fopen(temp,"wbx"); if (!f) return -errno;
    unsigned file_frames=0;
    int error=rec_gsm_matches(a->compressed,a->pcm,a->frames,&a->save_format) ?
        rec_gsm_save(f,a->compressed,&file_frames) : rec_wav_write(f,a->pcm,a->frames,&a->save_format,&file_frames);
    if (!error && (fflush(f) || fsync(fileno(f)))) error=-EIO;
    if (fclose(f)) error=-EIO;
    if (!error) error=acc_publish_file(temp,path);
    if (error) unlink(temp);
    else {
        memmove(a->path,path,strlen(path)+1); a->dirty=0;
        a->file_format=a->save_format; a->file_frames=file_frames;
        select_format(a);
    }
    return error;
}
int recorder_open(struct recorder_app *a,const char *path)
{
    if (!path || strlen(path)>=sizeof(a->path) || a->recording || a->playing) return -EINVAL;
    FILE *f=fopen(path,"rb"); if (!f) return -errno;
    unsigned frames=0,file_frames=0; int16_t *pcm=NULL; struct rec_wav_format format={0};
    int error=rec_wav_read(f,&pcm,&frames,&format,&file_frames);
    if (fclose(f) && !error) error=-EIO;
    if (!error) {
        free(a->compressed);a->compressed=NULL;
        free(a->pcm); a->pcm=pcm; pcm=NULL; a->frames=frames; a->position=0; a->dirty=0;
        a->file_format=a->save_format=format; a->file_frames=file_frames;
        if (format.tag!=1) { a->save_format.tag=1; a->save_format.bits=16; }
        memmove(a->path,path,strlen(path)+1);
        select_format(a); show(a);
    }
    free(pcm); return error;
}
static int splice_pcm(struct recorder_app *a,const int16_t *input,unsigned frames,int mix)
{
    int error=0;
    unsigned total=mix ? a->position+frames : a->frames+frames;
    if (!error && total>REC_FRAMES) error=-EFBIG;
    if (!error && frames && !a->pcm) {
        a->pcm=malloc(REC_FRAMES*4);
        if (!a->pcm) error=-ENOMEM;
    }
    if (!error && frames) {
        if (mix) {
            for (unsigned i=0;i<frames;i++) for (unsigned ch=0;ch<2;ch++) {
                unsigned at=(a->position+i)*2+ch;
                int v=input[i*2+ch]+(a->position+i<a->frames ? a->pcm[at] : 0);
                a->pcm[at]=(int16_t)(v>32767 ? 32767 : v< -32768 ? -32768 : v);
            }
            if (total>a->frames) a->frames=total;
        } else {
            memmove(a->pcm+(a->position+frames)*2,a->pcm+a->position*2,(a->frames-a->position)*4);
            memcpy(a->pcm+a->position*2,input,frames*4); a->frames=total;
        }
        a->dirty=1;
    }
    return error;
}
int recorder_splice(struct recorder_app *a,const char *path,int mix)
{
    if (!path || a->recording || a->playing || a->position>a->frames) return -EINVAL;
    FILE *file=fopen(path,"rb"); if (!file) return -errno;
    int16_t *input=NULL;unsigned frames=0,file_frames=0;struct rec_wav_format format;
    int error=rec_wav_read(file,&input,&frames,&format,&file_frames);
    if (fclose(file) && !error) error=-EIO;
    if (!error) error=splice_pcm(a,input,frames,mix);
    free(input);return error;
}
int recorder_paste(struct recorder_app *a,int mix)
{
    if (a->recording || a->playing || a->position>a->frames) return -EBUSY;
    void *data=NULL;uint32_t bytes=0;int embedded=0;
    int error=du_clip_open();
    if (!error) {
        error=du_clip_get(DESK_CF_RIFF,&data,&bytes);
        if (error==-ENOENT) error=du_clip_get(DESK_CF_WAVE,&data,&bytes);
        if (error==-ENOENT) {
            int format=du_clip_register("Embedded Object"); /* l10n-ignore: clipboard protocol name */
            error=format<=0 ? (format ? format : -EINVAL) : du_clip_get((unsigned)format,&data,&bytes);
            embedded=!error;
        }
        int end=du_clip_close();if (!error) error=end;
    }
    /* Copy Object already stores the complete sound in CFB. Reuse the
     * bounded reader instead of duplicating PCM in another clipboard format:
     * two 60-second stereo copies would exceed the 16 MiB clipboard budget. */
    if (!error && embedded) {
        struct wp_ole storage;uint8_t *stream=NULL;size_t length=0;
        error=wp_ole_open(&storage,data,bytes);
        if (!error) { error=wp_ole_read(&storage,"CiukiMedia",&stream,&length);wp_ole_close(&storage); }
        uint32_t payload=length>=DU_MEDIA_HEADER ? desk_get32(stream+28) : 0;
        struct du_media_view view;
        if (!error && (length<DU_MEDIA_HEADER || payload>length-DU_MEDIA_HEADER)) error=-EINVAL;
        if (!error) error=du_media_parse(stream,DU_MEDIA_HEADER+payload,&view);
        if (!error && view.kind!=0) error=-EINVAL;
        if (!error) { memmove(stream,view.media,view.bytes);free(data);data=stream;stream=NULL;bytes=view.bytes; }
        free(stream);
    }
    FILE *f=NULL;int16_t *input=NULL;unsigned frames=0,file_frames=0;struct rec_wav_format format;
    if (!error && (!data || bytes<12 || bytes>DU_MEDIA_MAX || memcmp(data,"RIFF",4) || memcmp((const char *)data+8,"WAVE",4))) error=-EINVAL;
    if (!error) { f=tmpfile();if (!f) error=-errno; }
    if (!error && (fwrite(data,1,bytes,f)!=bytes || fflush(f) || fseek(f,0,SEEK_SET))) error=-EIO;
    if (!error) error=rec_wav_read(f,&input,&frames,&format,&file_frames);
    if (f && fclose(f) && !error) error=-EIO;
    if (!error) error=splice_pcm(a,input,frames,mix);
    free(input);free(data);return error;
}

/* Convert through the same bounded codecs as Save As, then publish once.
 * File Properties must change the sound now, including lossy quantization,
 * without overwriting the source file or losing the editor on an I/O error. */
int recorder_convert(struct recorder_app *a,const struct rec_wav_format *target)
{
    if (!target) return -EINVAL;
    if (a->recording || a->playing) return -EBUSY;
    FILE *f=tmpfile();if (!f) return -errno;
    int16_t *pcm=NULL;unsigned frames=0,file_frames=0;
    struct rec_wav_format format={0};
    int error=rec_wav_write(f,a->pcm,a->frames,target,&file_frames);
    if (!error && (fflush(f) || fseek(f,0,SEEK_SET))) error=-EIO;
    if (!error) error=rec_wav_read(f,&pcm,&frames,&format,&file_frames);
    if (fclose(f) && !error) error=-EIO;
    if (!error) {
        free(a->pcm);a->pcm=pcm;pcm=NULL;
        free(a->compressed);a->compressed=NULL;
        a->frames=frames;if (a->position>frames) a->position=frames;
        a->file_format=a->save_format=format;a->file_frames=file_frames;
        a->dirty=1;select_format(a);
    }
    free(pcm);return error;
}
static void properties_text(struct recorder_app *a,char *text,size_t size)
{
    const struct rec_wav_format *f=a->format_scope ? &a->save_format : &a->file_format;
    if (a->format_scope) {
        snprintf(text,size,_("Recording format: %s\n%u Hz, %s"),
            _(bit_items_en[format_index(f)].text[0]),f->rate,
            f->channels==1 ? _("mono") : _("stereo"));
        return;
    }
    struct rec_wav_format editing_format={REC_RATE,2,16,1};
    if (!f->rate && a->frames) f=&editing_format;
    unsigned count=f->rate ? (unsigned)((uint64_t)a->frames*f->rate/REC_RATE) : 0;
    if (f->rate && f->tag==49) snprintf(text,size,
        _("GSM 6.10, %u Hz, %s\n%u frames, %u%s%03u seconds\nEditing: 48000 Hz, stereo, 16-bit (60 second limit)"),
        f->rate,f->channels==1 ? _("mono") : _("stereo"),count,count/f->rate,CIUKI_SIZEFMT_DECIMAL(),
        (unsigned)((uint64_t)(count%f->rate)*1000/f->rate));
    else if (f->rate) snprintf(text,size,
        _("%s, %u Hz, %s, %u-bit\n%u frames, %u%s%03u seconds\nEditing: 48000 Hz, stereo, 16-bit (60 second limit)"),
        f->tag==1 ? "PCM" /* l10n-ignore: format identifier */ : f->tag==2 ? _("Microsoft ADPCM") : _(bit_items_en[format_index(f)].text[0]),f->rate,f->channels==1 ? _("mono") : _("stereo"),
        f->bits,count,count/f->rate,CIUKI_SIZEFMT_DECIMAL(),
        (unsigned)((uint64_t)(count%f->rate)*1000/f->rate));
    else snprintf(text,size,"%s",_("No file opened or saved.\nEditing: 48000 Hz, stereo, 16-bit (60 second limit)"));
}
static void convert_open(struct recorder_app *a);
static void properties_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct recorder_app *a=ctx;
    if (e->type==DU_EV_SELECT && e->id==REC_FORMAT_SCOPE && e->index>=0 && e->index<2) {
        a->format_scope=e->index;properties_text(a,u->dialog.text,sizeof(u->dialog.text));
        du_invalidate(u,u->dialog.box);
    }
    else if (e->type==DU_EV_ACTIVATE && e->id==REC_CONVERT) convert_open(a);
}
static void properties_open(struct recorder_app *a)
{
    a->format_scope=0;
    char text[512];properties_text(a,text,sizeof(text));
    const char *buttons[]={C_("dialog:recorder-properties","C&lose")};
    struct du_ui *u=a->ui;
    if (du_form_dialog(u,REC_PROPERTIES,_("Recording Properties"),text,456,286,buttons,1,0)) return;
    u->dialog.changed=properties_changed;u->dialog.sheet_ctx=a;
    a->scope_items[0]=(struct du_item){.text={_("Sound format")}};
    a->scope_items[1]=(struct du_item){.text={_("Recording formats")}};
    du_property_control(u,4,DU_LABEL,0,(struct du_rect){16,120,424,20},C_("dialog:recorder-properties","Choose &from:"))->buddy=REC_FORMAT_SCOPE;
    struct du_widget *w=du_property_control(u,5,DU_COMBO,REC_FORMAT_SCOPE,(struct du_rect){16,144,424,24},"");
    du_combo_set(w,a->scope_items,2,0);
    du_property_control(u,6,DU_BUTTON,REC_CONVERT,(struct du_rect){16,184,200,23},C_("dialog:recorder-properties","&Convert Now..."));
    u->dialog.focus=5;
}
static void convert_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct recorder_app *a=ctx;
    if (e->type!=DU_EV_SELECT || e->index<0) return;
    unsigned index=(unsigned)e->index;
    if (e->id==REC_CONVERT_RATE && index<7) a->draft_format.rate=save_rates[index];
    else if (e->id==REC_CONVERT_RATE && index==7 && a->conversion_custom_rate)
        a->draft_format.rate=a->conversion_custom_rate;
    else if (e->id==REC_CONVERT_CHANNELS && index<2) a->draft_format.channels=index+1;
    else if (e->id==REC_CONVERT_CODEC && index<FORMAT_ITEMS) {
        a->draft_format.tag=format_tags[index];a->draft_format.bits=format_bits[index];
    }
    if (a->draft_format.tag==49) {
        a->draft_format.rate=8000;a->draft_format.channels=1;
        du_combo_set(&u->dialog.items[5],a->conversion_rates,a->conversion_custom_rate ? 8 : 7,0);
        du_combo_set(&u->dialog.items[7],channel_items,2,0);
    }
    u->dialog.items[5].disabled=u->dialog.items[7].disabled=a->draft_format.tag==49;
    du_invalidate(u,u->dialog.box);
}
static int convert_accept(struct du_ui *u,int button,void *ctx)
{
    struct recorder_app *a=ctx;
    if (button) return 0;
    int error=0;
    if (a->format_scope) { a->save_format=a->draft_format;select_format(a); }
    else error=recorder_convert(a,&a->draft_format);
    if (error) {
        du_set_text(&u->dialog.items[10],_("Conversion failed. The recording is unchanged."));
        du_invalidate(u,u->dialog.box);return 1;
    }
    snprintf(a->status,sizeof(a->status),"%s",a->format_scope ? _("Recording format selected") : _("Sound converted"));
    return 0;
}
static void convert_open(struct recorder_app *a)
{
    struct du_ui *u=a->ui;
    const char *buttons[]={C_("dialog:recorder-convert","&OK"),C_("dialog:recorder-convert","&Cancel")};
    a->draft_format=a->format_scope || !a->file_format.rate ? a->save_format : a->file_format;
    if (du_form_dialog(u,REC_D_CONVERT,_("Sound Selection"),"",456,298,buttons,2,1)) return;
    u->dialog.changed=convert_changed;u->dialog.sheet_ctx=a;
    u->dialog.accept=convert_accept;u->dialog.accept_ctx=a;
    const char *labels[]={C_("dialog:recorder-convert","Sample &rate:"),C_("dialog:recorder-convert","C&hannels:"),C_("dialog:recorder-convert","&Format:")};
    const int ids[]={REC_CONVERT_RATE,REC_CONVERT_CHANNELS,REC_CONVERT_CODEC};
    for (unsigned i=0;i<3;i++) {
        du_property_control(u,4+i*2,DU_LABEL,0,(struct du_rect){16,8+(int)i*60,424,20},labels[i])->buddy=ids[i];
        du_property_control(u,5+i*2,DU_COMBO,ids[i],(struct du_rect){16,32+(int)i*60,424,24},"");
    }
    int rate=7;
    for (unsigned i=0;i<7;i++) {
        a->conversion_rates[i]=(struct du_item){.text={_(rate_names[i])}};
        if (save_rates[i]==a->draft_format.rate) rate=(int)i;
    }
    a->conversion_custom_rate=rate==7 ? a->draft_format.rate : 0;
    snprintf(a->conversion_rate_text,sizeof(a->conversion_rate_text),"%u Hz",a->draft_format.rate);
    a->conversion_rates[7]=(struct du_item){.text={a->conversion_rate_text}};
    du_combo_set(&u->dialog.items[5],a->conversion_rates,rate==7 ? 8 : 7,rate);
    du_combo_set(&u->dialog.items[7],channel_items,2,(int)a->draft_format.channels-1);
    du_combo_set(&u->dialog.items[9],bit_items,FORMAT_ITEMS,format_index(&a->draft_format));
    du_property_control(u,10,DU_LABEL,0,(struct du_rect){16,196,424,32},_("Lossy formats reduce sound quality."));
    convert_changed(u,&(struct du_event){.type=DU_EV_SELECT,.id=REC_CONVERT_CODEC,.index=format_index(&a->draft_format)},a);
    u->dialog.focus=9;
}

int recorder_close(struct recorder_app *a)
{
    stop(a);
    if (!a->dirty) return 1;
    a->closing=1;
    const char *buttons[]={_("Save As..."),_("Discard"),_("Cancel")};
    du_message(a->ui,REC_D_CLOSE,_("Sound Recorder"),_("Save changes to the recording?"),DU_DLG_ICON_QUESTION,buttons,3,0,2);
    return 0;
}
/* New and Open on an edited recording ask "Save changes?" as Windows 98's Sound Recorder (Save / Discard / Cancel);
 * Save on an unnamed recording goes through Save As and the action follows its success. */
static void run_pending(struct recorder_app *a,int action)
{
    if (action==REC_NEW) {
        a->frames=a->position=a->file_frames=0; a->path[0]=0; a->dirty=0;
        a->file_format=(struct rec_wav_format){0};
        a->save_format=(struct rec_wav_format){REC_RATE,2,16,1}; select_format(a);
    } else if (action==REC_OPEN)
        du_file_dialog(a->ui,REC_D_OPEN,0,_("Open WAV (PCM or ADPCM, up to 60 seconds)"),profile_home(),"",NULL,NULL);
}
static void ask_save(struct recorder_app *a,int action)
{
    const char *buttons[]={_("Save"),_("Discard"),_("Cancel")};
    a->pending_action=action;
    du_message(a->ui,REC_D_PROMPT,_("Sound Recorder"),_("Save changes to the recording?"),DU_DLG_ICON_QUESTION,buttons,3,0,2);
}
static void finish_close(struct recorder_app *a,int accept)
{
    a->closing=0;
    if (a->window) { if (accept) du_window_close(a->window); else du_window_close_reply(a->window,0); }
}
void recorder_event(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct recorder_app *a=ctx;
    if (e->type==DU_EV_TICK) { recorder_pump(a); return; }
    if (e->type==DU_EV_SELECT && !a->recording && !a->playing && e->index>=0) {
        unsigned index=(unsigned)e->index;
        if (e->id==REC_RATE_CHOICE && index<7) a->save_format.rate=save_rates[index];
        else if (e->id==REC_RATE_CHOICE && index==7 && du_get(u,REC_RATE_CHOICE)->count==8)
            a->save_format.rate=a->file_format.rate;
        if (e->id==REC_CHANNELS && index<2) a->save_format.channels=index+1;
        if (e->id==REC_SOURCE && a->inputs && index<4 && (a->inputs & (1u<<a->source_map[index]))) a->source=a->source_map[index];
        if (e->id==REC_BITS && index<FORMAT_ITEMS) {
            a->save_format.bits=format_bits[index];
            a->save_format.tag=format_tags[index];
            if(index==4) {
                a->save_format.rate=8000;
                struct du_widget *rate=du_get(u,REC_RATE_CHOICE);du_combo_set(rate,a->rate_items,rate->count,0);
            }
        }
    }
    if(a->save_format.tag==49) a->save_format.channels=1;
    if(e->type==DU_EV_SELECT && a->save_format.tag==49)
        du_combo_set(du_get(u,REC_CHANNELS),channel_items,2,0);
    if (e->type==DU_EV_CHANGE && !a->recording && !a->playing) {
        unsigned v=e->index<0 ? 0 : (unsigned)e->index;
        if (e->id==REC_POSITION && v<=1000) a->position=(unsigned)((uint64_t)a->frames*v/1000);
        if (e->id==REC_GAIN && v<=100) a->gain=v;
    }
    if (e->type==DU_EV_DIALOG) {
        if (e->id==REC_D_CONVERT && u->dialog.id==REC_PROPERTIES) {
            properties_text(a,u->dialog.text,sizeof(u->dialog.text));
            du_invalidate(u,u->dialog.box);
        }
        if (e->id==REC_D_PROMPT) {
            int action=a->pending_action; a->pending_action=0;
            if (e->index==1) { a->dirty=0; run_pending(a,action); }
            else if (e->index==0) {
                if (a->path[0]) {
                    int error=recorder_save(a,a->path);
                    snprintf(a->status,sizeof(a->status),error ? _("File operation failed (error %d)") : _("Ready"),error);
                    if (!error) run_pending(a,action);
                } else { a->after_save=action; du_file_dialog(u,REC_D_SAVE,1,_("Save WAV"),profile_home(),"Recording.wav",NULL,NULL); }
            }
        } else if (e->id==REC_D_CLOSE) {
            if (e->index==1) { a->dirty=0; finish_close(a,1); }
            else if (e->index==0) du_file_dialog(u,REC_D_SAVE,1,_("Save WAV"),profile_home(),"Recording.wav",NULL,NULL);
            else finish_close(a,0);
        } else if (e->id==REC_D_SAVE || e->id==REC_D_OPEN || e->id==REC_D_INSERT || e->id==REC_D_MIX) {
            int error=0;
            if (!e->index && e->text) error=e->id==REC_D_SAVE ? recorder_save(a,e->text) :
                e->id==REC_D_OPEN ? recorder_open(a,e->text) : recorder_splice(a,e->text,e->id==REC_D_MIX);
            if (error==-EFBIG) strcpy(a->status,_("Cannot open: recording exceeds the 60 second limit or file is too large."));
            else snprintf(a->status,sizeof(a->status),error ? _("File operation failed (error %d)") : _("Ready"),error);
            if (e->id==REC_D_SAVE && a->after_save) { int action=a->after_save; a->after_save=0; if (!error && !e->index && e->text) run_pending(a,action); }
            if (a->closing) finish_close(a,!error && !e->index && e->text);
        }
    }
    if (e->type==DU_EV_ACTIVATE) {
        if (e->id==REC_STOP) stop(a);
        else if ((!a->recording && !a->playing) || e->id==REC_HELP || e->id==REC_ABOUT) switch (e->id) {
        case REC_RECORD: {
            if (!a->inputs) { fail(a,-EOPNOTSUPP); break; }
            if (!a->pcm) a->pcm=malloc(REC_FRAMES*4);
            free(a->compressed);a->compressed=NULL;
            int codec_error=0;
            if(a->save_format.tag==49) {
                a->compressed=rec_gsm_begin(a->save_format.rate);
                codec_error=!a->compressed ? -ENOMEM : rec_gsm_push(a->compressed,a->pcm,a->frames);
            }
            int error=codec_error ? codec_error : !a->pcm ? -ENOMEM : a->frames==REC_FRAMES ? -ENOSPC :
                a->backend.start ? a->backend.start(a->backend.ctx,a->source,a->gain) : -ENODEV;
            if (error) fail(a,error);
            else { a->recording=1; snprintf(a->status,sizeof(a->status),a->compressed ? _("Recording GSM 6.10 (60 second limit)") : _("Recording (60 second limit)")); }
            break;
        }
        case REC_PLAY:
            if (a->frames) { if (a->position==a->frames) a->position=0; a->playing=1; strcpy(a->status,_("Playing")); }
            break;
        case REC_EXIT:
            if (recorder_close(a) && a->window) du_window_close(a->window);
            break;
        case REC_INSERT: case REC_MIX:
            du_file_dialog(u,e->id==REC_INSERT ? REC_D_INSERT : REC_D_MIX,0,
                e->id==REC_INSERT ? _("Insert WAV at current position") : _("Mix WAV at current position"),
                profile_home(),"",NULL,NULL);
            break;
        case REC_PASTE_INSERT: case REC_PASTE_MIX: {
            int error=recorder_paste(a,e->id==REC_PASTE_MIX);
            snprintf(a->status,sizeof(a->status),error ? _("Paste failed (error %d); recording unchanged") : _("Sound pasted"),error);break;
        }
        case REC_AUDIO_PROPERTIES: {
            int error=a->audio_properties ? a->audio_properties(a->properties_ctx) : -ENOSYS;
            if (error) snprintf(a->status,sizeof(a->status),_("Audio Properties could not be opened (error %d)"),error);
            break;
        }
        case REC_HELP:
            if (du_help(u,"recorder")) du_message(u,REC_HELP,_("Sound Recorder Help"),
                _("Record captures the selected input. Stop ends recording or playback.\nCopy Object copies the sound. Paste Insert shifts the sound after the current position; Paste Mix combines sounds.\nAudio Properties opens the system playback and recording settings."),DU_DLG_ICON_INFO,NULL,0,0,0);
            break;
        case REC_ABOUT:
            if (du_about(u,_("Sound Recorder"),_("Record, edit and save WAV sounds.\nCode: MIT.")))
                du_message(u,REC_ABOUT,_("About Sound Recorder"),_("CiukiOS Sound Recorder\nClassic computing, one woof at a time.\nCode: MIT."),DU_DLG_ICON_INFO,NULL,0,0,0);
            break;
        case REC_COPY_OBJECT: {
            int err=recorder_copy_object(a);snprintf(a->status,sizeof(a->status),err?_("Copy Object failed (error %d)"):_("Sound object copied"),err);break;
        }
        case REC_SAVE: du_file_dialog(u,REC_D_SAVE,1,_("Save WAV"),profile_home(),"Recording.wav",NULL,NULL); break;
        case REC_SAVE_FILE:   /* File > Save: back into the open file; an unnamed recording asks for a name */
            if (!a->path[0]) { du_file_dialog(u,REC_D_SAVE,1,_("Save WAV"),profile_home(),"Recording.wav",NULL,NULL); break; }
            { int error=recorder_save(a,a->path); snprintf(a->status,sizeof(a->status),error ? _("File operation failed (error %d)") : _("Ready"),error); }
            break;
        case REC_REVERT:      /* File > Revert: reload the saved version of the file */
            if (a->path[0] && a->dirty) {
                char path[sizeof(a->path)]; memcpy(path,a->path,sizeof(path));
                int error=recorder_open(a,path); snprintf(a->status,sizeof(a->status),error ? _("File operation failed (error %d)") : _("Reverted to the saved file"),error);
            }
            break;
        case REC_OPEN: if (a->dirty) ask_save(a,REC_OPEN); else run_pending(a,REC_OPEN); break;
        case REC_NEW: if (a->dirty) ask_save(a,REC_NEW); else run_pending(a,REC_NEW); break;
        case REC_PROPERTIES: properties_open(a);break;
        case REC_REVERSE:
            for (unsigned i=0;i<a->frames/2;i++) for (unsigned ch=0;ch<2;ch++) {
                int16_t t=a->pcm[i*2+ch]; a->pcm[i*2+ch]=a->pcm[(a->frames-1-i)*2+ch]; a->pcm[(a->frames-1-i)*2+ch]=t;
            }
            a->dirty|=a->frames!=0; break;
        case REC_FASTER:
            if (!a->frames) break;
            for (unsigned i=0;i<(a->frames+1)/2;i++) for (unsigned ch=0;ch<2;ch++)
                a->pcm[i*2+ch]=a->pcm[i*4+ch];
            a->frames=(a->frames+1)/2; a->position=(a->position+1)/2; a->dirty=1;
            strcpy(a->status,_("Speed doubled")); break;
        case REC_SLOWER:
            if (!a->frames) break;
            if (a->frames>REC_FRAMES/2) { strcpy(a->status,_("Cannot slow down: result exceeds the 60 second limit.")); break; }
            for (unsigned i=a->frames;i>0;i--) for (unsigned ch=0;ch<2;ch++) {
                int16_t v=a->pcm[(i-1)*2+ch];
                a->pcm[(i-1)*4+ch]=a->pcm[(i-1)*4+2+ch]=v;
            }
            a->frames*=2; a->position*=2; a->dirty=1;
            strcpy(a->status,_("Speed halved")); break;
        case REC_ECHO: {
            const unsigned delay=REC_RATE/10;
            if (!a->frames) break;
            if (a->frames>REC_FRAMES-delay) { strcpy(a->status,_("Cannot add echo: result exceeds the 60 second limit.")); break; }
            for (unsigned i=a->frames+delay;i>0;i--) for (unsigned ch=0;ch<2;ch++) {
                unsigned at=i-1;
                int v=at<a->frames ? a->pcm[at*2+ch] : 0;
                if (at>=delay) v+=a->pcm[(at-delay)*2+ch]/2;
                a->pcm[at*2+ch]=(int16_t)(v>32767 ? 32767 : v< -32768 ? -32768 : v);
            }
            a->frames+=delay; a->dirty=1;
            strcpy(a->status,_("Echo added (100 ms, 50%)")); break;
        }
        case REC_LOUDER: case REC_QUIETER:
            for (unsigned i=0;i<a->frames*2;i++) {
                int v=(int)a->pcm[i]*(e->id==REC_LOUDER ? 125 : 80)/100;
                a->pcm[i]=(int16_t)(v>32767 ? 32767 : v< -32768 ? -32768 : v);
            }
            a->dirty|=a->frames!=0; break;
        case REC_TRIM_BEFORE:
            if (!a->frames || !a->position) break;
            memmove(a->pcm,a->pcm+a->position*2,(a->frames-a->position)*4);
            a->frames-=a->position; a->position=0; a->dirty=1; break;
        case REC_TRIM_AFTER:
            if (a->position<a->frames) { a->frames=a->position; a->dirty=1; }
            break;
        }
    }
    show(a);
}
void recorder_attach(struct recorder_app *a,struct du_ui *u,struct du_window *w,const struct recorder_backend *backend)
{
    a->ui=u; a->window=w; a->backend=*backend; a->gain=100;
    u->event=recorder_event; u->user=a;
    const struct du_menu_item file[]={
        {C_("menu:recorder-file", "&New"),REC_NEW,CIUKI_KEY_N,DU_CTRL,0},{C_("menu:recorder-file", "&Open..."),REC_OPEN,CIUKI_KEY_O,DU_CTRL,0},
        {C_("menu:recorder-file", "&Save"),REC_SAVE_FILE,CIUKI_KEY_S,DU_CTRL,0},{C_("menu:recorder-file", "Save &As..."),REC_SAVE,0,0,0},
        {C_("menu:recorder-file", "&Revert"),REC_REVERT,0,0,DU_ITEM_DISABLED},{C_("menu:recorder-file", "&Properties"),REC_PROPERTIES,0,0,0},{C_("menu:recorder-file", "E&xit"),REC_EXIT,0,0,0}};
    const struct du_menu_item edit[]={
        {C_("menu:recorder-edit", "Delete &before current position"),REC_TRIM_BEFORE,0,0,0},{C_("menu:recorder-edit", "Delete &after current position"),REC_TRIM_AFTER,0,0,0},
        {C_("menu:recorder-edit", "&Insert File..."),REC_INSERT,0,0,0},{C_("menu:recorder-edit", "&Mix with File..."),REC_MIX,0,0,0},
        {C_("menu:recorder-edit", "&Copy Object"),REC_COPY_OBJECT,CIUKI_KEY_C,DU_CTRL,0},
        {C_("menu:recorder-edit", "&Paste Insert"),REC_PASTE_INSERT,CIUKI_KEY_V,DU_CTRL,0},
        {C_("menu:recorder-edit", "Paste Mi&x"),REC_PASTE_MIX,0,0,0},
        {C_("menu:recorder-edit", "A&udio Properties..."),REC_AUDIO_PROPERTIES,0,0,0}};
    const struct du_menu_item effects[]={
        {C_("menu:recorder-effects", "Increase &volume"),REC_LOUDER,0,0,0},{C_("menu:recorder-effects", "Decrease v&olume"),REC_QUIETER,0,0,0},
        {C_("menu:recorder-effects", "Increase &speed (100%)"),REC_FASTER,0,0,0},{C_("menu:recorder-effects", "&Decrease speed (100%)"),REC_SLOWER,0,0,0},
        {C_("menu:recorder-effects", "Add &echo"),REC_ECHO,0,0,0},{C_("menu:recorder-effects", "&Reverse"),REC_REVERSE,0,0,0}};
    memcpy(a->file_menu,file,sizeof(file)); memcpy(a->edit_menu,edit,sizeof(edit)); memcpy(a->effects_menu,effects,sizeof(effects));
    const struct du_menu_item help[]={
        {C_("menu:recorder-help","&Help Topics"),REC_HELP,DU_KEY_F1,0,0},
        {C_("menu:recorder-help","&About Sound Recorder"),REC_ABOUT,0,0,0}};
    memcpy(a->help_menu,help,sizeof(help));du_help_topic(u,"recorder");
    a->menus[0]=(struct du_menu){C_("menu:recorder-bar","&File"),a->file_menu,7};
    a->menus[1]=(struct du_menu){C_("menu:recorder-bar","&Edit"),a->edit_menu,8};
    a->menus[2]=(struct du_menu){C_("menu:recorder-bar","Effe&cts"),a->effects_menu,6};
    a->menus[3]=(struct du_menu){C_("menu:recorder-bar","&Help"),a->help_menu,2};
    u->menus=a->menus; u->menu_count=4;
    const char *labels[]={_("Record"),_("Play"),_("Stop"),_("Save As..."),_("Open..."),_("New"),
        _("Reverse"),_("Volume +25%"),_("Volume -20%"),_("Delete before"),_("Delete after")};
    for (unsigned i=0;i<11;i++) du_add(u,DU_BUTTON,REC_RECORD+(int)i,
        (struct du_rect){12+(int)(i%4)*116,12+(int)(i/4)*32,110,26},labels[i]);
    du_add(u,DU_BUTTON,REC_PROPERTIES,(struct du_rect){360,76,110,26},_("Properties"));
    du_add(u,DU_LABEL,1696,(struct du_rect){12,120,64,20},_("&Source:"))->buddy=REC_SOURCE;
    du_add(u,DU_COMBO,REC_SOURCE,(struct du_rect){78,116,150,26},"");
    du_add(u,DU_LABEL,1699,(struct du_rect){244,116,112,20},_("Input level:"));
    struct du_widget *v=du_add(u,DU_TRACKBAR,REC_GAIN,(struct du_rect){350,114,110,24},"");
    du_trackbar_set(v,0,100,100,5,20,0);
    du_add(u,DU_LABEL,1698,(struct du_rect){12,152,448,20},_("Position (editing and playback):"));
    v=du_add(u,DU_TRACKBAR,REC_POSITION,(struct du_rect){12,176,448,24},"");
    du_trackbar_set(v,0,1000,0,10,100,0);
    du_add(u,DU_LABEL,1697,(struct du_rect){12,210,448,20},_("Save As format (PCM, ADPCM or GSM):"));
    du_add(u,DU_COMBO,REC_RATE_CHOICE,(struct du_rect){12,236,144,26},"");
    du_add(u,DU_COMBO,REC_CHANNELS,(struct du_rect){168,236,144,26},"");
    du_add(u,DU_COMBO,REC_BITS,(struct du_rect){324,236,144,26},"");
    a->save_format=(struct rec_wav_format){REC_RATE,2,16,1}; select_format(a);
    for (unsigned i=0;i<u->count;i++) u->widgets[i].box.y+=24;
    du_add(u,DU_STATUS,REC_STATUS,(struct du_rect){0,REC_H-24,REC_W,24},"");
    strcpy(a->status,_("Ready")); recorder_inputs(a,3,0);
}
void recorder_destroy(struct recorder_app *a)
{ stop(a); free(a->pcm); a->pcm=NULL; free(a->compressed);a->compressed=NULL; }
