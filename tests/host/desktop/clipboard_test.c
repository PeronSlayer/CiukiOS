/* SPDX-License-Identifier: MIT */
#include "../../../apps/libdeskui/clipstore.h"
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipfile.h"
#include "../../../apps/files/model.h"
#include <assert.h>
#include "legacy_dib_fixtures.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int fm_system_clipboard_save(struct fm_model *);
int fm_system_clipboard_load(struct fm_model *);
int fm_system_clipboard_consume(struct fm_model *);
int fm_system_clipboard_promise(struct fm_model *, uint32_t);
int fm_system_clipboard_publish(struct fm_model *);
int fm_system_clipboard_withdraw(struct fm_model *);
int fm_system_clipboard_finish(struct fm_model *);
static struct clip_store store;
static uint32_t client=1;
static unsigned queries;
static int watch_ack;
static int transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{ if (w->op==DESK_CLIP_QUERY) queries++; int e=clip_request(ctx,client,w,data,r,out); if (!e && w->op==DESK_CLIP_WATCH && watch_ack) r->bytes=1; return e; }
static int raw(unsigned who,unsigned op,unsigned f,unsigned flags,const void *data,unsigned n)
{
    struct desk_clip_wire w={.op=op,.format=f,.flags=flags,.bytes=n},r; void *out=NULL;
    int e=clip_request(&store,who,&w,data,&r,&out); free(out); return e;
}
static void test_protocol(void)
{
    assert(DESK_QUERY_END_SESSION==49 && DESK_END_SESSION==50 && DESK_SESSION_ANSWER==51);
    assert(DESK_CLIPBOARD==92 && DESK_CLIPBOARD_EVENT==93 && DESK_V3_CLIPBOARD==80 && DESK_V3_CLIPBOARD_EVENT==81);
    for (unsigned v=2;v<=3;v++) {
        struct desk_clip_wire w={.serial=123,.op=DESK_CLIP_OPEN,.token=0x3456}; struct ciuki_message m; struct desk_packet p;
        assert(!desk_clip_message(&m,v,1,&w,-1) && desk_parse(&m,1,NULL,&p)); assert(p.clip.token==0x3456);
        m.fd_count=1; m.fds[0]=9; assert(!desk_parse(&m,1,NULL,&p));
        w=(struct desk_clip_wire){.serial=123,.kind=DESK_CLIP_REPLY,.op=DESK_CLIP_GET,.format=13,.bytes=100};
        assert(!desk_clip_message(&m,v,0,&w,9) && desk_parse(&m,0,NULL,&p));
        m.fd_count=0; m.fds[0]=0; assert(!desk_parse(&m,0,NULL,&p));
        w=(struct desk_clip_wire){.serial=1,.op=DESK_CLIP_REGISTER,.count=2}; w.name[0]=(char)0xc0; w.name[1]=(char)0x80;
        assert(desk_clip_message(&m,v,1,&w,-1)==-EINVAL);
    }
    uint32_t width,height; desk_clip_dims(16777216,&width,&height); assert(width==2048 && height==2048);
    desk_clip_dims(9,&width,&height); assert(width*height*4>=9);
}
static void test_text(void)
{
    assert(!du_clip_open()); assert(raw(2,DESK_CLIP_OPEN,0,0,NULL,0)==-EBUSY);
    assert(!du_clip_empty()); assert(raw(2,DESK_CLIP_PUT,1,0,"bad",4)==-EPERM);
    assert(!du_clip_put(1,"caf\xe9\r\n",7)); assert(!du_clip_close());
    struct desk_clip_wire q; assert(!du_clip_query(&q)); assert(q.sequence && q.count==4);
    assert(q.formats[0]==1 && q.formats[1]==7 && q.formats[2]==13 && q.formats[3]==16);
    client=2; assert(!strcmp(du_system_clipboard_text_get(),"caf\xc3\xa9\n"));
    assert(!du_system_clipboard_text_set("Ciuki \xf0\x9f\x90\xb6\n\xc3\xa8",13));
    client=1; assert(!strcmp(du_system_clipboard_text_get(),"Ciuki \xf0\x9f\x90\xb6\n\xc3\xa8"));
    assert(!du_clip_open()); void *data=NULL; uint32_t n;
    assert(!du_clip_get(1,&data,&n)); assert(!strcmp(data,"Ciuki ?\r\n\xe8")); free(data); assert(!du_clip_close());
    assert(!du_clip_open() && !du_clip_empty());
    unsigned char locale[4]; desk_put32(locale,0x410); assert(!du_clip_put(16,locale,4));
    assert(!du_clip_put(7,"\x9b",2)); assert(!du_clip_close()); assert(!strcmp(du_system_clipboard_text_get(),"\xc3\xb8"));
    assert(du_system_clipboard_text_set("\xc0\x80",2)==-EINVAL);
    assert(!du_clip_open() && !du_clip_empty());
    unsigned char malformed[]={0,0xd8,'a',0,0,0};
    assert(!du_clip_put(13,malformed,sizeof(malformed)) && !du_clip_get(1,&data,&n));
    assert(!strcmp(data,"?a")); free(data); assert(!du_clip_close());
}
static void test_international_text(void)
{
    /* Independent literal vectors (Unicode and Windows code page mappings),
     * not values derived from the implementation's generated tables. */
    static const struct {
        unsigned locale, unicode;
        const char *ansi, *oem;
    } cases[]={
        {0x419,0x416,"\xc6","\x86"}, {0x415,0x141,"\xa3","\x9d"},
        {0x408,0x3a9,"\xd9","\x97"}, {0x41f,0x11e,"\xd0","\xa6"},
        {0x411,0x3042,"\x82\xa0","\x82\xa0"},
        {0x804,0x4e2d,"\xd6\xd0","\xd6\xd0"},
        {0x404,0x4e2d,"\xa4\xa4","\xa4\xa4"},
        {0x412,0xac00,"\xb0\xa1","\xb0\xa1"},
        {0x41e,0xe01,"\xa1","\xa1"}, {0x42a,0x110,"\xd0","\xd0"},
        {0x425,0xd5,"\xd5","\xe5"}
    };
    const unsigned formats[]={1,7,13};
    for (unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        unsigned char locale[4],wide[4]={0}; desk_put32(locale,cases[i].locale);
        wide[0]=cases[i].unicode; wide[1]=cases[i].unicode>>8;
        const void *values[]={cases[i].ansi,cases[i].oem,wide};
        unsigned sizes[]={strlen(cases[i].ansi)+1,strlen(cases[i].oem)+1,4};
        for (unsigned source=0;source<3;source++) {
            assert(!du_clip_open() && !du_clip_empty());
            assert(!du_clip_put(16,locale,4) && !du_clip_put(formats[source],values[source],sizes[source]));
            assert(!du_clip_close());
            /* Another client consumes every form, with the original bytes
             * retained and no process-local converter involved. */
            client=client==1 ? 2 : 1; assert(!du_clip_open());
            for (unsigned target=0;target<3;target++) {
                void *data=NULL; uint32_t n=0;
                assert(!du_clip_get(formats[target],&data,&n));
                assert(n==sizes[target] && !memcmp(data,values[target],n)); free(data);
            }
            assert(!du_clip_close());
        }
    }
    client=1;
    puts("PASS fx-bc international clipboard ANSI/OEM/Unicode: 11 locales, all nine format pairs, cross-client");
}
static void test_text_conversion_bounds(void)
{
    unsigned char locale[4]; desk_put32(locale,0x411);
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(16,locale,4));
    /* One unpaired DBCS lead, followed by the terminator: never read past
     * the block or consume that terminator as a second byte. */
    assert(!du_clip_put(1,"\x82",2)); void *data=NULL; uint32_t n=0;
    assert(!du_clip_get(13,&data,&n) && n==4 && ((unsigned char *)data)[0]==0xfd && ((unsigned char *)data)[1]==0xff); free(data);
    const unsigned count=70000;
    unsigned char *wide=calloc(count+1,2); assert(wide);
    for (unsigned i=0;i<count;i++) { wide[2*i]=0x42; wide[2*i+1]=0x30; }
    assert(!du_clip_empty() && !du_clip_put(16,locale,4) && !du_clip_put(13,wide,(count+1)*2));
    free(wide); assert(!du_clip_get(1,&data,&n) && n==count*2+1);
    for (unsigned i=0;i<count;i++) assert(((unsigned char *)data)[i*2]==0x82 && ((unsigned char *)data)[i*2+1]==0xa0);
    assert(!((unsigned char *)data)[n-1]); free(data);
    unsigned char pair[]={0x3d,0xd8,0x36,0xdc,'x',0,0,0};
    assert(!du_clip_empty() && !du_clip_put(16,locale,4) && !du_clip_put(13,pair,sizeof(pair)));
    assert(!du_clip_get(1,&data,&n) && n==3 && !memcmp(data,"?x",3)); free(data);
    desk_put32(locale,0xffff);
    assert(!du_clip_empty() && !du_clip_put(16,locale,4) && !du_clip_put(1,"exact",6));
    assert(!du_clip_get(1,&data,&n) && n==6 && !memcmp(data,"exact",6)); free(data);
    assert(!du_clip_get(13,&data,&n) && n==12 && ((unsigned char *)data)[0]=='e'); free(data);
    unsigned char bestfit[]={0x21,0xff,0x12,0x22,0,0}; /* fullwidth A, minus */
    assert(!du_clip_empty() && !du_clip_put(13,bestfit,sizeof(bestfit)));
    assert(!du_clip_get(1,&data,&n) && n==3 && !memcmp(data,"A-",3)); free(data);
    /* Output quota is checked before allocating or publishing a partial
     * conversion, including the final UTF-16 terminator. */
    unsigned size=DESK_CLIP_ITEM_MAX/2+1;
    char *large=malloc(size); assert(large); memset(large,'x',size-1); large[size-1]=0;
    desk_put32(locale,0x409);
    assert(!du_clip_empty() && !du_clip_put(16,locale,4) && !du_clip_put(1,large,size)); free(large);
    assert(du_clip_get(13,&data,&n)==-ENOMEM && !data);
    assert(!du_clip_empty() && !du_clip_close());
    puts("PASS fx-bc clipboard truncated DBCS, 70000-character expansion, surrogate fallback, unsupported locale and output quota");
}
static void test_delayed_and_limits(void)
{
    assert(!du_clip_open() && !du_clip_empty());
    assert(!raw(1,DESK_CLIP_PUT,13,DESK_CLIP_DELAYED,NULL,0)); assert(!du_clip_close());
    client=2; assert(!du_clip_open()); assert(raw(2,DESK_CLIP_GET,13,0,NULL,0)==-EAGAIN);
    assert(raw(2,DESK_CLIP_PUT,13,DESK_CLIP_RENDERED,"x\0\0",4)==-EPERM);
    assert(!raw(1,DESK_CLIP_PUT,13,DESK_CLIP_RENDERED,"x\0\0",4));
    void *data=NULL; uint32_t n; assert(!du_clip_get(13,&data,&n) && n==4); free(data); assert(!du_clip_close());
    clip_disconnect(&store,1); assert(!strcmp(du_system_clipboard_text_get(),"x"));
    client=1; assert(!du_clip_open() && !du_clip_empty());
    assert(!raw(1,DESK_CLIP_PUT,0x200,DESK_CLIP_DELAYED,NULL,0)); assert(!du_clip_close());
    clip_disconnect(&store,1); assert(!du_clip_query(&(struct desk_clip_wire){0})); assert(!store.count);
    assert(!du_clip_open() && !du_clip_empty());
    unsigned char *large=calloc(1,DESK_CLIP_BYTES_MAX); assert(large);
    assert(!du_clip_put(0x200,large,DESK_CLIP_BYTES_MAX)); uint32_t before=store.sequence;
    struct desk_clip_wire stale={.op=DESK_CLIP_EMPTY,.token=before-1},reply; void *unused=NULL;
    assert(clip_request(&store,1,&stale,NULL,&reply,&unused)==-EAGAIN && store.sequence==before && store.count==1);
    assert(du_clip_put(0x201,"x",1)==-ENOMEM && store.sequence==before && store.count==1);
    free(large); assert(!du_clip_empty());
    for (unsigned i=0;i<32;i++) assert(!du_clip_put(0x200+i,"x",1));
    assert(du_clip_put(0x220,"x",1)==-ENOMEM); assert(!du_clip_close());
    assert(du_clip_register("Preferred DropEffect")==du_clip_register("PREFERRED DROPEFFECT"));
}
static void test_menu_cache(void)
{
    du_clip_bind(transport,&store); watch_ack=1; client=1;
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_close()); unsigned before=queries;
    for (unsigned i=0;i<100;i++) assert(!du_clip_available(13));
    assert(queries==before+1);
    assert(!raw(2,DESK_CLIP_OPEN,0,0,NULL,0) && !raw(2,DESK_CLIP_EMPTY,0,0,NULL,0));
    assert(!raw(2,DESK_CLIP_PUT,13,0,"z\0\0",4) && !raw(2,DESK_CLIP_CLOSE,0,0,NULL,0));
    /* Availability may lag a queued notification; actual Paste is fresh. */
    assert(!du_clip_available(13));
    assert(!strcmp(du_system_clipboard_text_get(),"z"));
    du_clip_observe(store.sequence); assert(du_clip_available(13));
    watch_ack=0; du_clip_bind(transport,&store);
}
static void test_dib(void)
{
    uint32_t rgb[]={0xff0000,0x00ff00,0x0000ff,0x123456,0x765432,0xffffff}; void *dib=NULL; uint32_t n; unsigned w,h; uint32_t *pixels=NULL;
    assert(!clip_dib_encode(rgb,3,3,2,&dib,&n)); assert(n==64);
    assert(!clip_dib_decode(dib,n,&pixels,&w,&h) && w==3 && h==2 && !memcmp(rgb,pixels,sizeof(rgb))); free(pixels);
    assert(clip_dib_decode(dib,n-1,&pixels,&w,&h)==-EINVAL); free(dib);
    unsigned char indexed[52]={0}; desk_put32(indexed,40); desk_put32(indexed+4,2); desk_put32(indexed+8,1); indexed[12]=1; indexed[14]=1; indexed[46]=255; indexed[48]=0x40;
    assert(!clip_dib_decode(indexed,sizeof(indexed),&pixels,&w,&h)); assert(!pixels[0] && pixels[1]==0xff0000); free(pixels);
    unsigned char bitfields[56]={0}; desk_put32(bitfields,40); desk_put32(bitfields+4,1); desk_put32(bitfields+8,1); bitfields[12]=1; bitfields[14]=16; desk_put32(bitfields+16,3);
    desk_put32(bitfields+40,0xf800); desk_put32(bitfields+44,0x7e0); desk_put32(bitfields+48,31); bitfields[53]=0xf8;
    assert(!clip_dib_decode(bitfields,56,&pixels,&w,&h) && pixels[0]==0xff0000); free(pixels);
    desk_put32(bitfields+44,0xf800); assert(clip_dib_decode(bitfields,56,&pixels,&w,&h)==-EINVAL);
}
static void test_legacy_dib(void)
{
    for (unsigned kind=0;kind<8;kind++) {
        struct legacy_fixture f=legacy_fixture(kind);
        uint32_t *pixels=NULL; unsigned w=0,h=0;
        assert(!clip_dib_decode(f.data,f.bytes,&pixels,&w,&h));
        assert(w==f.width && h==f.height && !memcmp(pixels,f.rgb,w*h*4)); free(pixels);
        for (unsigned n=0;n<f.bytes;n++) {
            pixels=(void *)(uintptr_t)1; w=99; h=99;
            assert(clip_dib_decode(f.data,n,&pixels,&w,&h)==-EINVAL);
            assert(pixels==(void *)(uintptr_t)1 && w==99 && h==99);
        }
        /* Shared store preserves compressed bytes between two clients. */
        client=1; assert(!du_clip_open() && !du_clip_empty());
        assert(!du_clip_put(8,f.data,f.bytes) && !du_clip_close());
        client=2; void *packed=NULL; uint32_t n;
        assert(!du_clip_open() && !du_clip_get(8,&packed,&n) && !du_clip_close());
        assert(n==f.bytes && !memcmp(packed,f.data,n));
        assert(!clip_dib_decode(packed,n,&pixels,&w,&h)); free(packed);
        void *encoded=NULL; uint32_t bytes;
        assert(!clip_dib_encode(pixels,w,w,h,&encoded,&bytes)); free(pixels);
        assert(!clip_dib_decode(encoded,bytes,&pixels,&w,&h));
        assert(!memcmp(pixels,f.rgb,w*h*4)); free(pixels); free(encoded);
        if (kind==1 || kind==2 || kind>=6) {
            /* Final EOL before EOB is legal even after the last image row. */
            f.data[f.bytes-1]=0; f.data[f.bytes]=0; f.data[f.bytes+1]=1;
            fixture32(f.data+20,f.bytes-f.offset+2);
            assert(!clip_dib_decode(f.data,f.bytes+2,&pixels,&w,&h));
            assert(!memcmp(pixels,f.rgb,w*h*4)); free(pixels);
            f.data[f.bytes-1]=1; fixture32(f.data+20,f.bytes-f.offset);
            fixture32(f.data+8,(uint32_t)-3); assert(clip_dib_decode(f.data,f.bytes,&pixels,&w,&h)==-EINVAL);
            fixture32(f.data+8,3);
            f.data[f.offset+3]=255; /* invalid palette reference / packed nibbles */
            assert(clip_dib_decode(f.data,f.bytes,&pixels,&w,&h)==-EINVAL);
        }
    }
    struct legacy_fixture f=legacy_fixture(1);
    uint32_t *sentinel=(void *)(uintptr_t)1; unsigned w=99,h=99;
    const unsigned offsets[]={0,4,8,12,14,16,20,32};
    const uint32_t invalid[]={41,0xffffffff,0x80000000,2,4,2,0xffffffff,0xffffffff};
    for (unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++) {
        struct legacy_fixture bad=f; fixture32(bad.data+offsets[i],invalid[i]);
        assert(clip_dib_decode(bad.data,bad.bytes,&sentinel,&w,&h)==-EINVAL);
        assert(sentinel==(void *)(uintptr_t)1 && w==99 && h==99);
    }
    /* A valid prefix must not publish anything when a later run or delta
     * escapes the image. Test both dimensions and both compressed depths. */
    for (unsigned kind=1;kind<=2;kind++) for (unsigned which=0;which<3;which++) {
        f=legacy_fixture(kind); unsigned at=f.offset;
        const uint8_t bad[]={1,kind==1 ? 1 : 0x10,0,2,0,0,0,1};
        memcpy(f.data+at,bad,sizeof(bad)); fixture32(f.data+20,sizeof(bad));
        if (which==0) f.data[at]=8;
        if (which==1) f.data[at+4]=255;
        if (which==2) f.data[at+5]=255;
        assert(clip_dib_decode(f.data,at+sizeof(bad),&sentinel,&w,&h)==-EINVAL);
        assert(sentinel==(void *)(uintptr_t)1 && w==99 && h==99);
    }
    client=1;
    puts("PASS fx-os-dib CORE triples, RLE4/8 encoded/absolute padding EOL/EOB/deltas, all truncations, shared-store round trip");
}
static void test_files_and_clp(void)
{
    static struct fm_model m,other; m.clipboard=calloc(2,sizeof(char *)); assert(m.clipboard);
    m.clipboard[0]=strdup("/Documents/Ciuki.txt"); m.clipboard[1]=strdup("/mnt/d/Caff\xc3\xa8.txt"); m.clipboard_count=2; m.cut=1;
    assert(!fm_system_clipboard_save(&m)); client=2; assert(!fm_system_clipboard_load(&other));
    assert(other.cut && other.clipboard_count==2 && !strcmp(other.clipboard[1],m.clipboard[1]));
    void *file=NULL; uint32_t n; assert(!du_clip_export(&file,&n));
    assert(((unsigned char *)file)[0]==0x50 && ((unsigned char *)file)[1]==0xc3);
    assert(!du_system_clipboard_text_set("replacement",11));
    assert(!fm_system_clipboard_consume(&other)); assert(!strcmp(du_system_clipboard_text_get(),"replacement"));
    assert(!du_clip_import(file,n)); assert(!fm_system_clipboard_load(&other) && other.cut && other.clipboard_count==2);
    uint32_t before=store.sequence; ((unsigned char *)file)[6]=0xff; ((unsigned char *)file)[7]=0xff;
    assert(du_clip_import(file,n)==-EINVAL && before==store.sequence); free(file);
    assert(!fm_system_clipboard_consume(&other)); assert(!fm_system_clipboard_load(&other) && !other.clipboard_count);
    fm_clipboard_clear(&m); fm_clipboard_clear(&other);
}
/* fx-explorerperf round 3: a Copy out of a compressed folder takes the clipboard at once with a promise (CF_HDROP
 * delayed, the CiukiOS pending marker); readers wait instead of seeing the previous files; the files replace the
 * promise when the extraction ends, never a newer copy; a cancel empties the clipboard; the owner's end drops it. */
static char **paths_of(const char *a,const char *b)
{ char **v=calloc(2,sizeof(*v)); assert(v); v[0]=strdup(a); if (b) v[1]=strdup(b); return v; }
static void test_files_promise(void)
{
    static struct fm_model a,b,c;
    client=3; b.clipboard=paths_of("/Documents/Old.txt",NULL); b.clipboard_count=1;
    assert(!fm_system_clipboard_save(&b));
    client=2; assert(!fm_system_clipboard_promise(&a,77) && a.clipboard_pending && a.clipboard_promise && !a.clipboard_count);
    client=4; assert(fm_system_clipboard_load(&c)==-EINPROGRESS && c.clipboard_pending && !c.clipboard_count);
    unsigned q=queries; assert(fm_system_clipboard_load(&c)==-EINPROGRESS && queries==q+1);   /* unchanged: one query, no data asked */
    struct desk_clip_wire w={.op=DESK_CLIP_GET,.format=DESK_CF_HDROP},r; void *out=NULL;
    assert(!raw(4,DESK_CLIP_OPEN,0,0,NULL,0) && clip_request(&store,4,&w,NULL,&r,&out)==-EAGAIN && !raw(4,DESK_CLIP_CLOSE,0,0,NULL,0));   /* a render request */
    client=2; a.clipboard=paths_of("/tmp/Temporary Directory 1 for x.zip/A.TXT","/tmp/Temporary Directory 1 for x.zip/B"); a.clipboard_count=2;
    assert(!fm_system_clipboard_publish(&a) && !a.clipboard_pending && !a.clipboard_promise);
    client=4; assert(!fm_system_clipboard_load(&c) && !c.clipboard_pending && c.clipboard_count==2 && !c.cut && !strcmp(c.clipboard[1],a.clipboard[1]));
    /* a newer copy made while the files were extracted is not overwritten */
    client=2; fm_clipboard_clear(&a); assert(!fm_system_clipboard_promise(&a,78));
    client=3; b.clipboard_sequence=0; assert(!fm_system_clipboard_save(&b));
    client=2; a.clipboard=paths_of("/tmp/late.txt",NULL); a.clipboard_count=1; assert(fm_system_clipboard_publish(&a)==-ESTALE);
    client=4; assert(!fm_system_clipboard_load(&c) && c.clipboard_count==1 && !strcmp(c.clipboard[0],"/Documents/Old.txt"));
    /* a cancelled copy empties the clipboard it promised */
    client=2; fm_clipboard_clear(&a); assert(!fm_system_clipboard_promise(&a,79));
    client=4; assert(fm_system_clipboard_load(&c)==-EINPROGRESS);
    client=2; assert(!fm_system_clipboard_withdraw(&a));
    client=4; assert(!fm_system_clipboard_load(&c) && !c.clipboard_count && !c.clipboard_pending);
    /* the owner ends (the desktop drops its delayed formats): nothing is pending any more */
    client=2; assert(!fm_system_clipboard_promise(&a,80)); clip_disconnect(&store,2);
    client=4; assert(!fm_system_clipboard_load(&c) && !c.clipboard_pending && !c.clipboard_count);
    fm_clipboard_clear(&a); fm_clipboard_clear(&b); fm_clipboard_clear(&c); client=1;
    puts("PASS fx-explorerperf round 3 delayed CF_HDROP promise: readers wait, publish, newer copy kept, withdraw, owner end");
}
/* fx-explorerperf round 4 (lead decision 2, follow Windows): a program that asks for the promised CF_HDROP itself
 * (GetClipboardData, the Clipboard Viewer) is answered RENDERING and gets the files when they are ready, rendered into
 * the clipboard it holds open (WM_RENDERFORMAT's SetClipboardData); the promise's marker goes once the clipboard can
 * be opened again; a cancelled copy declines (the waiting GET answers -ENOENT); the owner's end withdraws it. */
static int hdrop_has(const void *data,uint32_t n,const char *wanted)
{
    char *text=NULL; const unsigned char *b=data; if (n<22 || desk_get32(b)!=20) return 0;
    if (clip_text_decode(b+20,(n-20)&~1u,&text)) return 0;
    int found=strstr(text,wanted)!=NULL; free(text); return found;
}
static void test_files_render(void)
{
    static struct fm_model a,c;
    struct desk_clip_wire w={.op=DESK_CLIP_GET,.format=DESK_CF_HDROP},r; void *out=NULL;
    struct desk_clip_wire render={.kind=DESK_CLIP_RENDER,.format=DESK_CF_HDROP};
    client=2; assert(!fm_system_clipboard_promise(&a,81));
    assert(!raw(5,DESK_CLIP_OPEN,0,0,NULL,0));
    assert(clip_request(&store,5,&w,NULL,&r,&out)==-EAGAIN && r.format==DESK_CF_HDROP && !(r.flags&DESK_CLIP_RENDERING));
    du_clip_event(&render); assert(a.clipboard_render_asked);   /* the owner's answer: it renders asynchronously */
    assert(clip_request(&store,5,&w,NULL,&r,&out)==-EAGAIN && (r.flags&DESK_CLIP_RENDERING));
    assert(raw(5,DESK_CLIP_PUT,DESK_CF_HDROP,DESK_CLIP_RENDERING,NULL,0)==-EPERM);   /* the owner's answer only */
    a.clipboard=paths_of("/tmp/Temporary Directory 1 for x.zip/A.TXT","/tmp/Temporary Directory 1 for x.zip/B"); a.clipboard_count=2;
    assert(!fm_system_clipboard_publish(&a) && a.clipboard_finish && !a.clipboard_promise);   /* into the held clipboard */
    assert(!clip_request(&store,5,&w,NULL,&r,&out) && hdrop_has(out,r.bytes,"C:\\tmp\\Temporary Directory 1 for x.zip\\A.TXT")); free(out); out=NULL;
    client=4; assert(fm_system_clipboard_load(&c)==-EINPROGRESS);   /* Files readers until the marker goes */
    client=2; assert(fm_system_clipboard_finish(&a)==-EBUSY && a.clipboard_finish);   /* still held open */
    assert(!raw(5,DESK_CLIP_CLOSE,0,0,NULL,0));
    client=2; assert(!fm_system_clipboard_finish(&a) && !a.clipboard_finish);
    client=4; assert(!fm_system_clipboard_load(&c) && !c.clipboard_pending && c.clipboard_count==2);
    struct desk_clip_wire q; assert(!du_clip_query(&q)); int marker=du_clip_register(FM_CLIP_PENDING);
    for (unsigned i=0;i<q.count;i++) assert(q.formats[i]!=(unsigned)marker);
    /* a cancel while a reader waits: declined (the GET answers -ENOENT; round 6: the format stays listed until Files
     * empties the clipboard of its promise), the marker after */
    client=2; fm_clipboard_clear(&a); assert(!fm_system_clipboard_promise(&a,82));
    assert(!raw(5,DESK_CLIP_OPEN,0,0,NULL,0) && clip_request(&store,5,&w,NULL,&r,&out)==-EAGAIN);
    du_clip_event(&render); assert(a.clipboard_render_asked);
    assert(!fm_system_clipboard_withdraw(&a) && a.clipboard_finish && a.clipboard_finish_withdraw);
    assert(clip_request(&store,5,&w,NULL,&r,&out)==-ENOENT && !raw(5,DESK_CLIP_CLOSE,0,0,NULL,0));
    client=2; assert(!fm_system_clipboard_finish(&a) && !a.clipboard_finish);
    client=4; assert(!fm_system_clipboard_load(&c) && !c.clipboard_count && !c.clipboard_pending);
    /* the owner ends while a reader waits: the desktop drops its promise, the GET answers -ENOENT */
    client=2; assert(!fm_system_clipboard_promise(&a,83));
    assert(!raw(5,DESK_CLIP_OPEN,0,0,NULL,0) && clip_request(&store,5,&w,NULL,&r,&out)==-EAGAIN);
    du_clip_event(&render); clip_disconnect(&store,2);
    assert(clip_request(&store,5,&w,NULL,&r,&out)==-ENOENT && !raw(5,DESK_CLIP_CLOSE,0,0,NULL,0));
    a.clipboard_promise=0; fm_clipboard_clear(&a); fm_clipboard_clear(&c); client=1;
    puts("PASS fx-explorerperf round 4 a program reading the promised CF_HDROP: RENDERING, files rendered into its open clipboard, marker after, decline, owner end");
}
static unsigned native_render,native_destroy,native_all,native_locale;
static void native_producer(void *ctx,unsigned event,unsigned format)
{
    assert(ctx==&store);
    if (event==DESK_CLIP_RENDER) {
        if (format==16) { unsigned char locale[]={9,4,0,0}; assert(!du_clip_put(16,locale,4)); native_locale++; }
        else { native_render++; assert(!du_clip_put(format,"native delayed",15)); }
    }
    else if (event==DESK_CLIP_DESTROY) native_destroy++;
    else if (event==DESK_CLIP_RELEASE) { native_all++; assert(!du_clip_open()); assert(!du_clip_put(7,"exit",5)); assert(!du_clip_close()); }
}
static void test_g5b(void)
{
    du_clip_bind(transport,&store); client=71;
    int first=du_clip_register("\xc3\x89" "cole \xce\xa3 \xd0\x94 \xf0\x90\x90\x80");
    /* fx-regcase: registered names are atoms and compare as the registry's names (Windows XP uppercase, one UTF-16
     * unit at a time): a supplementary letter (two units) and a ligature-like ß have no case partner. */
    assert(first>0 && du_clip_register("\xc3\xa9" "COLE \xcf\x83 \xd0\xb4 \xf0\x90\x90\x80")==first);
    assert(du_clip_register("\xc3\xa9" "COLE \xcf\x83 \xd0\xb4 \xf0\x90\x90\xa8")!=first);
    assert(du_clip_register("Stra\xc3\x9f" "e")==du_clip_register("STRA\xc3\x9f" "E"));
    assert(du_clip_register("Stra\xc3\x9f" "e")!=du_clip_register("STRASSE"));
    du_clip_producer_bind(native_producer,&store);
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_delay(7) && !du_clip_delay(16) && !du_clip_close());
    void *data=NULL; uint32_t bytes=0; char *decoded=NULL;
    assert(!du_clip_open() && !du_clip_get(13,&data,&bytes));
    assert(native_render==1 && native_locale==1 && bytes==30 && !clip_text_decode(data,bytes,&decoded) && !strcmp(decoded,"native delayed"));
    free(decoded); free(data); assert(!du_clip_close());
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_delay(7) && !du_clip_close());
    du_clip_release(); assert(native_all==1 && !store.owner);
    client=72; assert(!du_clip_open() && !du_clip_get(7,&data,&bytes) && !strcmp(data,"exit")); free(data); assert(!du_clip_close());
    struct desk_clip_wire event={.kind=DESK_CLIP_DESTROY}; du_clip_event(&event); assert(native_destroy==1);
    assert(!du_clip_open() && !du_clip_empty());
    unsigned char dib[44]={0}; desk_put32(dib,40); desk_put32(dib+4,1); desk_put32(dib+8,1); dib[12]=1; dib[14]=24;
    assert(!raw(72,DESK_CLIP_PUT,2,DESK_CLIP_DELAYED,NULL,0));
    struct desk_clip_wire w={.op=DESK_CLIP_GET,.format=8},r; void *out=NULL;
    assert(clip_request(&store,72,&w,NULL,&r,&out)==-EAGAIN && r.format==2);
    assert(!raw(72,DESK_CLIP_PUT,2,DESK_CLIP_RENDERED,dib,sizeof(dib)));
    assert(!clip_request(&store,72,&w,NULL,&r,&out) && r.bytes==sizeof(dib)); free(out);
    assert(!raw(72,DESK_CLIP_PUT,0x80,DESK_CLIP_DELAYED,NULL,0));
    assert(!du_clip_put(9,"palette",8) && !du_clip_put(3,"metafile",9) && !du_clip_put(14,"enhanced",9));
    assert(!du_clip_close()); clip_disconnect(&store,72);
    client=73; assert(!du_clip_query(&r)); int ownerdisplay=0,palette=0;
    for (unsigned i=0;i<r.count;i++) { if (r.formats[i]==0x80) ownerdisplay++; if (r.formats[i]==9) palette++; }
    assert(!ownerdisplay && palette);
    assert(!du_clip_open() && !du_clip_get(9,&data,&bytes) && !strcmp(data,"palette")); free(data);
    assert(!du_clip_empty() && !du_clip_close());
    du_clip_bind(NULL,NULL);
    puts("PASS G5b Unicode registered names, native delayed/self rendering and render-all, delayed bitmap alias, owner-display exit and rendered handle payload lifetime");
}
int main(void)
{
    clip_init(&store); test_g5b(); clip_destroy(&store);

    client=1; clip_init(&store); du_clip_bind(transport,&store);
    test_protocol(); test_text(); test_international_text(); test_text_conversion_bounds(); test_delayed_and_limits(); test_menu_cache(); test_dib(); test_legacy_dib(); test_files_and_clp();
    test_files_promise(); test_files_render();
    du_clip_bind(NULL,NULL); clip_destroy(&store);
    puts("PASS G5 protocol IDs, descriptors, cross-client native/ANSI/Unicode/OEM+locale, exclusive access, owner death, delayed rendering, quotas, DIB, CF_HDROP move sequence, CLP round-trip and malformed files"); fflush(stdout);
    return 0;
}
