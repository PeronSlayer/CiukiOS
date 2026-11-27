/* SPDX-License-Identifier: MIT. Real viewer model and CLP file operations. */
#define du_message viewer_test_message
#define du_file_dialog viewer_test_file_dialog
#define main clipboard_viewer_program_main
#include "../../../apps/accessories/clipbrd_main.c"
#undef main
#undef du_message
#undef du_file_dialog
#include <assert.h>
#include "metafile_fixture.h"
static int last_message=-1,message_count;
void du_window_close(struct du_window *w) { (void)w; }
int viewer_test_file_dialog(struct du_ui *u,int id,int save,const char *t,const char *f,const char *n,du_lister l,void *c)
{ (void)u;(void)id;(void)save;(void)t;(void)f;(void)n;(void)l;(void)c; return 0; }
int viewer_test_message(struct du_ui *u,int id,const char *t,const char *x,int icon,const char *const *b,unsigned n,int d,int c)
{ (void)u;(void)t;(void)x;(void)icon;(void)b;(void)n;(void)d;(void)c; last_message=id; message_count++; return 0; }
static struct clip_store store;
static uint32_t client=2;
static unsigned owner_paints,owner_sizes;
static int transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{
    if (w->op==DESK_CLIP_DISPLAY) {
        const unsigned char *b=data;
        *r=(struct desk_clip_wire){.serial=w->serial,.op=w->op,.kind=DESK_CLIP_REPLY,.sequence=store.sequence};
        if (w->format==0x30c) { r->bytes=10; *out=calloc(1,10); assert(*out); memcpy((char *)*out+4,"Owner",6); }
        else if (w->format==0x30b) { assert(w->bytes==24); owner_sizes++; r->bytes=4; *out=calloc(1,4); assert(*out); }
        else {
            assert(w->format==0x309 && w->bytes==24 && desk_get32(b+16)==620 && desk_get32(b+20)==370);
            uint32_t rgb[4]={0x123456,0xabcdef,0x543210,0xfedcba},bytes; void *dib=NULL;
            assert(!clip_dib_encode(rgb,2,2,2,&dib,&bytes)); r->bytes=bytes+4; *out=calloc(1,r->bytes); assert(*out);
            memcpy((char *)*out+4,dib,bytes); free(dib); owner_paints++;
        }
        return 0;
    }
    return clip_request(ctx,client,w,data,r,out);
}
static void frame(struct viewer *v,const char *name)
{
    const char *folder=getenv("CIUKI_PR_FRAMES");if(!folder)return;
    du_render(&v->ui);char p[1024];snprintf(p,sizeof(p),"%s/%s.xrgb",folder,name);
    FILE *f=fopen(p,"wb");assert(f && fwrite(v->ui.canvas.pixels,4,640*440,f)==640*440 && !fclose(f));
}
int main(void)
{
    struct viewer *v=calloc(1,sizeof(*v)); assert(v);
    uint32_t *pixels=calloc(640*440,4);assert(pixels);du_init(&v->ui,pixels,640,440);
    v->ui.paint=paint;v->ui.user=v;v->ui.menus=v->menus;v->ui.menu_count=3;
    v->menus[0]=(struct du_menu){"&File",v->file,0};v->menus[1]=(struct du_menu){"&Edit",v->edit,0};v->menus[2]=(struct du_menu){"&Display",v->display,0};
    clip_init(&store); du_clip_bind(transport,&store);
    assert(!du_system_clipboard_text_set("Clipboard\nCiuki",15)); client=1;
    refresh(v); assert(v->text && !strcmp(v->text,"Clipboard\nCiuki") && v->menus[2].count==4);
    int sizes=0; for (unsigned i=0;i<v->formats.count;i++) if (strstr(v->labels[i],"bytes")) sizes++;
    assert(sizes==4);frame(v,"clipboard-text");
    const char *path="build/host/g5/viewer-roundtrip.clp";
    assert(!save_clip(path)); client=2; assert(!du_system_clipboard_text_set("other",5)); client=1;
    assert(!read_clip(path)); refresh(v); assert(v->text && !strcmp(v->text,"Clipboard\nCiuki")); assert(!unlink(path));
    uint32_t rgb[]={0xff0000,0x00ff00,0x0000ff,0xffffff}; void *dib=NULL; uint32_t bytes;
    assert(!clip_dib_encode(rgb,2,2,2,&dib,&bytes)); client=2;
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(8,dib,bytes) && !du_clip_close()); free(dib); client=1;
    refresh(v); assert(v->image && v->width==2 && v->height==2 && !memcmp(v->image,rgb,sizeof(rgb)));
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_close()); refresh(v); assert(!v->image && !v->text && !v->formats.count);
    assert(!du_clip_open() && !du_clip_empty());
    struct desk_clip_wire request={.op=DESK_CLIP_PUT,.format=0x80,.flags=DESK_CLIP_DELAYED},reply; void *unused=NULL;
    assert(!du_clip_call(&request,NULL,&reply,&unused) && !du_clip_close());
    v->ui.canvas.width=640; v->ui.canvas.height=440; v->poll=0;
    refresh(v); assert(v->selected==0x80 && owner_paints==1 && owner_sizes==1 && v->image && v->image[0]==0x123456);
    assert(strstr(v->labels[0],"Owner")); free(v->image); v->image=NULL;
    void *callback_file=NULL;uint32_t callback_bytes=0;
    assert(du_clip_export(&callback_file,&callback_bytes)==-ENOTSUP && !callback_file);
    /* AX-10: format listing, greyed-out formats, native metafile playback, confirmed Delete. */
    {
        struct mf_fixture wm=mf_wmf(),em=mf_emf(); unsigned char wmf[4200];
        unsigned count=mf_clip_wmf(wmf,&wm,8,846,635);
        client=2; assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(0x200,"x",1) && !du_clip_put(3,wmf,count)
            && !du_clip_put(14,em.b,em.n) && !du_clip_close()); client=1; v->poll=0; v->selected=0;
        refresh(v);
        assert(v->formats.count==3 && v->selected==3 && v->image && !v->text);
        mf_check(v->image,v->width,v->height);frame(v,"clipboard-metafile");
        for (unsigned i=0;i<3;i++) {
            if (v->formats.formats[i]==0x200) assert(v->display[i].flags&DU_ITEM_DISABLED);
            else assert(!(v->display[i].flags&DU_ITEM_DISABLED));
            assert(!!(v->display[i].flags&DU_ITEM_CHECKED)==(v->formats.formats[i]==v->selected));
        }
        struct du_event ev={.type=DU_EV_ACTIVATE};
        for (unsigned i=0;i<3;i++) if (v->formats.formats[i]==14) { ev.id=FORMAT+(int)i; event(&v->ui,&ev,v); }
        assert(v->selected==14 && v->image && !v->text);
        mf_check(v->image,v->width,v->height);
        assert(!save_clip(path) && !read_clip(path) && !unlink(path));
        assert(!du_clip_open()); void *loaded=NULL; uint32_t loaded_n=0;
        assert(!du_clip_get(3,&loaded,&loaded_n) && loaded_n==count && !memcmp((char *)loaded+12,wmf+12,count-12));free(loaded);
        assert(!du_clip_get(14,&loaded,&loaded_n) && loaded_n==em.n && !memcmp(loaded,em.b,em.n));free(loaded);assert(!du_clip_close());
        for (unsigned i=0;i<3;i++) if (v->formats.formats[i]==0x200) { ev.id=FORMAT+(int)i; event(&v->ui,&ev,v); }
        assert(v->selected==14); /* a greyed-out format cannot be selected */
        ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=DELETE}; event(&v->ui,&ev,v);
        assert(last_message==DELETE_DIALOG && message_count==1); v->poll=0; refresh(v); assert(v->formats.count==3); /* asks first */
        ev=(struct du_event){.type=DU_EV_DIALOG,.id=DELETE_DIALOG,.index=1}; event(&v->ui,&ev,v);
        v->poll=0; refresh(v); assert(v->formats.count==3); /* No keeps the clipboard */
        ev.index=0; event(&v->ui,&ev,v); v->poll=0; refresh(v); assert(!v->formats.count && !v->text);
        puts("PASS AX-10 Clipboard Viewer greyed-out formats, metafile pixels, original CLP bytes and confirmed Delete");
    }
    /* Palette is enabled and shows RGB swatches; malformed and unknown
     * metafiles produce an explicit message and no partial raster. */
    {
        unsigned char pal[16]={0}; mf16(pal,0x300);mf16(pal+2,3);pal[4]=255;pal[9]=255;pal[14]=255;
        client=2;assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(9,pal,sizeof(pal)) && !du_clip_close());client=1;v->poll=0;
        refresh(v);assert(v->selected==9 && v->image && v->width==60 && v->height==20 && !(v->display[0].flags&DU_ITEM_DISABLED));
        frame(v,"clipboard-palette");
        assert(v->image[61]==0xff0000 && v->image[81]==0x00ff00 && v->image[101]==0x0000ff);
        assert(!save_clip(path) && !read_clip(path) && !unlink(path));
        struct mf_fixture bad=mf_emf();mf32(bad.b+88,0x7fffffff);
        client=2;assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(14,bad.b,bad.n) && !du_clip_close());client=1;v->poll=0;
        refresh(v);assert(!v->image && v->text && strstr(v->text,"unsupported"));
        mf32(bad.b+92,0xfffffff0);client=2;
        assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(14,bad.b,bad.n) && !du_clip_close());client=1;v->poll=0;
        refresh(v);assert(!v->image && v->text && strstr(v->text,"damaged"));
    }
    /* Foreign files are encoded independently of du_clip_export: packed
     * Win3.1 records, a raw WMF, a BITMAP descriptor and Unicode CLP names. */
    {
        unsigned char text_file[96]={0};mf16(text_file,0xc350);mf16(text_file+2,1);
        mf16(text_file+4,1);mf32(text_file+6,3);mf32(text_file+10,93);memcpy(text_file+93,"Hi",3);
        assert(!du_clip_import(text_file,sizeof(text_file)));v->poll=0;refresh(v);assert(v->text && !strcmp(v->text,"Hi"));
        struct mf_fixture wm=mf_wmf();unsigned char foreign[8192]={0};
        mf16(foreign,0xc350);mf16(foreign+2,1);mf16(foreign+4,3);mf32(foreign+6,wm.n);mf32(foreign+10,93);memcpy(foreign+93,wm.b,wm.n);
        assert(!du_clip_import(foreign,93+wm.n));v->poll=0;v->selected=3;refresh(v);assert(v->image);mf_check(v->image,v->width,v->height);
        memset(foreign,0,sizeof(foreign));mf16(foreign,0xc350);mf16(foreign+2,1);mf16(foreign+4,2);mf32(foreign+6,28);mf32(foreign+10,93);
        unsigned char *bitmap=foreign+93;mf32(bitmap+4,2);mf32(bitmap+8,2);mf32(bitmap+12,2);mf16(bitmap+16,1);mf16(bitmap+18,1);bitmap[24]=0x80;bitmap[26]=0x40;
        assert(!du_clip_import(foreign,121));v->poll=0;v->selected=8;refresh(v);
        assert(v->image && v->width==2 && v->height==2 && v->image[0]==0 && v->image[1]==0xffffff && v->image[2]==0xffffff && !v->image[3]);
        frame(v,"clipboard-foreign-bitmap");
        unsigned before=store.sequence;mf32(bitmap+12,0xffffffff);assert(du_clip_import(foreign,121)==-EINVAL && store.sequence==before);
        memset(foreign,0,sizeof(foreign));mf16(foreign,0xc351);mf16(foreign+2,1);
        mf32(foreign+4,0xc005);mf32(foreign+8,7);mf32(foreign+12,176);
        const unsigned short name[]={'T','e','s','t',' ',0x3a9,0};for(unsigned i=0;i<7;i++)mf16(foreign+16+2*i,name[i]);memcpy(foreign+176,"opaque",7);
        assert(!du_clip_import(foreign,183));int registered=du_clip_register("Test \xce\xa9");assert(registered>=0xc000);
        assert(!du_clip_open());void *opaque=NULL;uint32_t n=0;assert(!du_clip_get(registered,&opaque,&n) && n==7 && !memcmp(opaque,"opaque",7));free(opaque);assert(!du_clip_close());
        void *exported=NULL;assert(!du_clip_export(&exported,&n) && ((unsigned char *)exported)[0]==0x51);
        assert(!du_clip_import(exported,n));free(exported);
        memset(foreign,0,sizeof(foreign));mf16(foreign,0xc350);mf16(foreign+2,1);
        mf16(foreign+4,0xc006);mf32(foreign+6,7);mf32(foreign+10,93);
        memcpy(foreign+14,"Price \x80\xe9",9);memcpy(foreign+93,"opaque",7);
        assert(!du_clip_import(foreign,100));registered=du_clip_register("Price \xe2\x82\xac\xc3\xa9");
        assert(registered>=0xc000 && !du_clip_open() && !du_clip_get(registered,&exported,&n) && !du_clip_close());
        assert(n==7 && !memcmp(exported,"opaque",7));free(exported);
        puts("PASS independent Windows CLP ANSI text, raw WMF, device bitmap, Unicode names and malformed-file preservation");
    }
    free(v->text);free(v->image);
    free(pixels);free(v); du_clip_bind(NULL,NULL); clip_destroy(&store);
    puts("PASS G5b native Clipboard Viewer owner-display name, size and paint/DIB preview");
    puts("PASS G5 Clipboard Viewer text/image preview, format sizes, CLP Save As/Open round-trip, external replacement and empty clipboard"); fflush(stdout);
    return 0;
}
