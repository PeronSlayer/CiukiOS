/* SPDX-License-Identifier: MIT. The production selection publication path. */
#define CIUKI_SYSTEM_CLIPBOARD 1
#include "../../../apps/paint/paint.c"
#include <assert.h>
static struct clip_store shared;
static unsigned messages;
static int transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{ return clip_request(ctx,1,w,data,r,out); }
int du_message(struct du_ui *u,int id,const char *title,const char *text,int icon,const char *const *buttons,unsigned count,int def,int cancel)
{ (void)u;(void)id;(void)title;(void)text;(void)icon;(void)buttons;(void)count;(void)def;(void)cancel; messages++; return 0; }
int main(void)
{
    clip_init(&shared); du_clip_bind(transport,&shared);
    assert(img_alloc(&cv,3,2)); sel_on=1; selx=sely=0; selw=3; selh=2; bg=0xfdfbf9;
    for (int i=0;i<6;i++) cv.pixels[i]=0x0123f1u+i*0x15271u; cv.pixels[5]=MASKED_PIXEL;
    uint32_t expected[6];
    for (int i=0;i<6;i++) expected[i]=i==5 ? bg : cv.pixels[i];
    assert(copy_selection() && !messages);
    cv.pixels[0]=90;
    void *dib=NULL; uint32_t n; assert(!du_clip_open() && !du_clip_get(8,&dib,&n) && !du_clip_close());
    uint32_t *rgb=NULL; unsigned width,height; assert(!clip_dib_decode(dib,n,&rgb,&width,&height) && width==3 && height==2);
    for (unsigned i=0;i<6;i++) assert(rgb[i]==expected[i]);
    free(rgb); free(dib);
    /* Shared DIB paste retains every RGB component. */
    paste(); assert(floating && flt.w==3 && flt.h==2 && !messages);
    for (unsigned i=0;i<6;i++) assert(flt.pixels[i]==expected[i]);
    cv.pixels[0]=90;

    struct desk_clip_wire w={.op=DESK_CLIP_OPEN},r; void *unused=NULL;
    assert(!clip_request(&shared,2,&w,NULL,&r,&unused));
    assert(!copy_selection() && messages==1 && cv.pixels[0]==90);
    w.op=DESK_CLIP_CLOSE; assert(!clip_request(&shared,2,&w,NULL,&r,&unused));
    img_free(&cv); img_free(&clip); img_free(&flt); img_free(&pool); du_clip_bind(NULL,NULL); clip_destroy(&shared);
    puts("PASS G5 Paint selection to shared DIB and shared DIB to floating selection, exact RGB round-trip, masked background, deep copy, failed Cut preserves source"); fflush(stdout);
}
