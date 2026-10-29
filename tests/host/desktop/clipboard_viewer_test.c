/* SPDX-License-Identifier: MIT. Real viewer model and CLP file operations. */
#define main clipboard_viewer_program_main
#include "../../../apps/accessories/clipbrd_main.c"
#undef main
#include <assert.h>
static int last_message=-1,message_count;
void du_window_close(struct du_window *w) { (void)w; }
int du_file_dialog(struct du_ui *u,int id,int save,const char *t,const char *f,const char *n,du_lister l,void *c)
{ (void)u;(void)id;(void)save;(void)t;(void)f;(void)n;(void)l;(void)c; return 0; }
void du_message(struct du_ui *u,int id,const char *t,const char *x,int icon,const char *const *b,unsigned n,int d,int c)
{ (void)u;(void)t;(void)x;(void)icon;(void)b;(void)n;(void)d;(void)c; last_message=id; message_count++; }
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
int main(void)
{
    struct viewer *v=calloc(1,sizeof(*v)); assert(v);
    clip_init(&store); du_clip_bind(transport,&store);
    assert(!du_system_clipboard_text_set("Clipboard\nCiuki",15)); client=1;
    refresh(v); assert(v->text && !strcmp(v->text,"Clipboard\nCiuki") && v->menus[2].count==4);
    int sizes=0; for (unsigned i=0;i<v->formats.count;i++) if (strstr(v->labels[i],"bytes")) sizes++;
    assert(sizes==4);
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
    /* AX-10: format listing, greyed-out formats, metafile summaries, confirmed Delete. */
    {
        unsigned char wmf[12+18]={0}, emf[88]={0}; desk_put32(wmf,8); desk_put32(wmf+4,100); desk_put32(wmf+8,50);
        desk_put32(emf,1); desk_put32(emf+8,1); desk_put32(emf+16,99); desk_put32(emf+20,49); desk_put32(emf+40,0x464d4520u);
        client=2; assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(0x200,"x",1) && !du_clip_put(3,wmf,sizeof(wmf))
            && !du_clip_put(14,emf,sizeof(emf)) && !du_clip_close()); client=1; v->poll=0; v->selected=0;
        refresh(v);
        assert(v->formats.count==3 && v->selected==3 && v->text && strstr(v->text,"mapping mode 8") && strstr(v->text,"100 x 50"));
        for (unsigned i=0;i<3;i++) {
            if (v->formats.formats[i]==0x200) assert(v->display[i].flags&DU_ITEM_DISABLED);
            else assert(!(v->display[i].flags&DU_ITEM_DISABLED));
            assert(!!(v->display[i].flags&DU_ITEM_CHECKED)==(v->formats.formats[i]==v->selected));
        }
        struct du_event ev={.type=DU_EV_ACTIVATE};
        for (unsigned i=0;i<3;i++) if (v->formats.formats[i]==14) { ev.id=FORMAT+(int)i; event(&v->ui,&ev,v); }
        assert(v->selected==14 && v->text && strstr(v->text,"bounds 1,0 - 99,49"));
        for (unsigned i=0;i<3;i++) if (v->formats.formats[i]==0x200) { ev.id=FORMAT+(int)i; event(&v->ui,&ev,v); }
        assert(v->selected==14); /* a greyed-out format cannot be selected */
        ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=DELETE}; event(&v->ui,&ev,v);
        assert(last_message==DELETE_DIALOG && message_count==1); v->poll=0; refresh(v); assert(v->formats.count==3); /* asks first */
        ev=(struct du_event){.type=DU_EV_DIALOG,.id=DELETE_DIALOG,.index=1}; event(&v->ui,&ev,v);
        v->poll=0; refresh(v); assert(v->formats.count==3); /* No keeps the clipboard */
        ev.index=0; event(&v->ui,&ev,v); v->poll=0; refresh(v); assert(!v->formats.count && !v->text);
        puts("PASS AX-10 Clipboard Viewer greyed-out formats, metafile summaries and confirmed Delete");
    }
    free(v); du_clip_bind(NULL,NULL); clip_destroy(&store);
    puts("PASS G5b native Clipboard Viewer owner-display name, size and paint/DIB preview");
    puts("PASS G5 Clipboard Viewer text/image preview, format sizes, CLP Save As/Open round-trip, external replacement and empty clipboard"); fflush(stdout);
    return 0;
}
