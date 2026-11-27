/* SPDX-License-Identifier: MIT. Real Win32 SetClipboardData -> native playback,
 * WordPad picture adapter/RTF retention and native CLP save/reload. */
#include "../../desktop/metafile_fixture.h"
#include "../../../../apps/libdeskui/metafile.h"
#include "../../../../apps/libdeskui/clipboard.h"
#include "../../../../apps/libdeskui/clipfile.h"
#include "../../../../apps/wordpad/rich.h"
static int metaview_transport(void *ctx,struct desk_clip_wire *q,const void *data,struct desk_clip_wire *r,void **out)
{ return clip_request(ctx,0x123456,q,data,r,out); }
static void test_metaview_bridge(void)
{
    DWORD (*create_wmf)(DWORD,const void *)=host_gdi_proc("SetMetaFileBitsEx");
    DWORD (*create_emf)(DWORD,const void *)=host_gdi_proc("SetEnhMetaFileBits");
    for (unsigned delayed=0;delayed<2;delayed++) for (unsigned format=3;format<=14;format+=11) {
        struct mf_fixture source=format==3?mf_wmf():mf_emf();
        HANDLE h;
        if (format==3) {
            struct { LONG mode,x,y; HANDLE metafile; } pic={8,846,635,(HANDLE)(uintptr_t)create_wmf(source.n,source.b)};
            CHECK(pic.metafile);h=GlobalAlloc(2,sizeof(pic));CHECK(h);memcpy(GlobalLock(h),&pic,sizeof(pic));GlobalUnlock(h);
        } else h=(HANDLE)(uintptr_t)create_emf(source.n,source.b);
        CHECK(h && OpenClipboard(windows[0]) && EmptyClipboard());
        unsigned renders=g5b_metafile_renders;
        if (delayed) {
            g5b_metafile=h;g5b_metafile_format=format;
            SetLastError(0);CHECK(!SetClipboardData(format,0) && !GetLastError());
        } else CHECK(SetClipboardData(format,h)==h);
        CHECK(CloseClipboard());
        unsigned other=format==3 ? 14 : 3;
        CHECK(IsClipboardFormatAvailable(other) && CountClipboardFormats()==2);
        CHECK(OpenClipboard(windows[1]));
        CHECK(EnumClipboardFormats(0)==format && EnumClipboardFormats(format)==other && !EnumClipboardFormats(other));
        HANDLE converted=GetClipboardData(other); CHECK(converted && GetClipboardData(other)==converted);
        CHECK(g5b_metafile_renders==renders+delayed);
        DWORD converted_n=0;void *converted_data=u32_clip_handle_pack(other,converted,&converted_n);CHECK(converted_data);
        uint32_t *converted_px=NULL;unsigned converted_w=0,converted_h=0;
        int conversion_error=du_metafile_render(other,converted_data,converted_n,0,0,0,&converted_px,&converted_w,&converted_h);
        if (conversion_error) fprintf(stderr,"metafile %u -> %u native playback error %d bytes %u\n",format,other,conversion_error,converted_n);
        CHECK(!conversion_error);
        CHECK(converted_w==32 && converted_h==24);
        for(unsigned y=0;y<converted_h;y++) for(unsigned x=0;x<converted_w;x++)
          if(converted_px[y*converted_w+x]!=mf_expected(x,y)) {
            fprintf(stderr,"metafile %u -> %u pixel %u,%u: %06x expected %06x\n",format,other,x,y,converted_px[y*converted_w+x],mf_expected(x,y));CHECK(0);
          }
        free(converted_px);
        HeapFree(GetProcessHeap(),0,converted_data);
        CHECK(CloseClipboard());
        u32_clip_render_all(windows[0],0);g5b_metafile=0;g5b_metafile_format=0;
        du_clip_bind(metaview_transport,&fixture_clip_store);
        void *data=NULL;uint32_t n=0;CHECK(!du_clip_open() && !du_clip_get(format,&data,&n) && !du_clip_close());
        uint32_t *px;unsigned w,hgt;
        CHECK(!du_metafile_render(format,data,n,0,0,0,&px,&w,&hgt));mf_check(px,w,hgt);free(px);
        struct wp_pic *picture=wp_pic_from_metafile(format,data,n);CHECK(picture);
        struct wp_doc doc,copy;CHECK(!wp_init(&doc) && !wp_init(&copy) && !wp_insert_pic(&doc,0,picture,NULL));
        char *rtf=NULL;size_t size=0;CHECK(!wp_rtf_write(&doc,&rtf,&size) && !wp_rtf_read(&copy,rtf,size,NULL));free(rtf);
        struct wp_pic *restored=wp_pic_at(&copy,0);
        CHECK(restored && restored->len==source.n && !memcmp(restored->data,source.b,source.n));
        wp_free(&doc);wp_free(&copy);
        void *clp=NULL;uint32_t clp_n=0;CHECK(!du_clip_export(&clp,&clp_n));
        CHECK(!du_clip_import(clp,clp_n));free(clp);
        void *loaded=NULL;uint32_t loaded_n=0;CHECK(!du_clip_open() && !du_clip_get(format,&loaded,&loaded_n) && !du_clip_close());
        CHECK(loaded_n==n && !memcmp(loaded,data,n));free(loaded);free(data);du_clip_bind(NULL,NULL);
        CHECK(OpenClipboard(windows[0]) && EmptyClipboard() && CloseClipboard());
    }
    puts("TRACE fx-bc WMF/EMF synthesis in both directions: brush, clipping, text and bitmap expected pixels, delayed rendering, owner exit, cached handles, enumeration and exact-format retention");
    puts("TRACE fx-os-metaview Win32 WMF/EMF publish, native expected pixels, WordPad adapter/RTF and CLP byte retention");
}
