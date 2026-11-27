/* Common-dialog records and synchronous hook lifetime.
 * All UI is supplied by the existing comdlg32. SPDX-License-Identifier: MIT */
#include "gdi_types.h"
struct file_dialog {
    uint32_t size;
    HWND owner;
    HINSTANCE instance;
    const char *filter;
    char *custom_filter;
    uint32_t custom_capacity,filter_index;
    char *file;
    uint32_t file_capacity;
    char *file_title;
    uint32_t title_capacity;
    const char *initial_directory,*title;
    uint32_t flags;
    uint16_t file_offset,extension_offset;
    const char *default_extension;
    LPARAM custom_data;
    uintptr_t hook;
    const char *template_name;
    void *reserved;
    uint32_t reserved_word,flags_ex;
};
struct color_dialog {
    uint32_t size;
    HWND owner;
    HINSTANCE instance;
    uint32_t color;
    uint32_t *custom_colors;
    uint32_t flags;
    LPARAM custom_data;
    uintptr_t hook;
    const char *template_name;
};
struct font_dialog {
    uint32_t size;
    HWND owner;
    HDC dc;
    struct ui_logfont *font;
    int point_size;
    uint32_t flags,color;
    LPARAM custom_data;
    uintptr_t hook;
    const char *template_name;
    HINSTANCE instance;
    char *style;
    uint16_t font_type;
    int minimum_size,maximum_size;
};
struct dialog_state {
    struct w16ui_dialog_state base;
    unsigned kind;
    union {struct w16_openfilename file;struct w16_choosecolor color;struct w16_choosefont font;} guest;
    union {struct file_dialog file;struct color_dialog color;struct font_dialog font;} native;
    struct ui_logfont font;
};
static int buffer(struct w16ui *c,struct w16ui_scope *s,uint32_t p,uint32_t n,char **out) {
    *out=0;
    if(!n)return 1;
    if(!p || n>65536u-(p&65535))return w16ui_fail(c,487,"win16-dialog-buffer");
    *out=w16ui_scope_block(c,s,n);
    return *out && w16ui_read(c,p,*out,n);
}
static int filter(struct w16ui *c,struct w16ui_scope *s,uint32_t p,const char **out) {
    *out=0;if(!p)return 1;
    uint8_t last=1,b=1;uint32_t n=0,limit=65536u-(p&65535);
    while(n<limit) {
        if(!w16ui_read(c,p+n,&b,1))return 0;
        n++;if(!b && !last)break;last=b;
    }
    if(b || last)return w16ui_fail(c,487,"win16-dialog-filter-termination");
    char *copy=w16ui_scope_block(c,s,n);
    if(!copy || !w16ui_read(c,p,copy,n))return 0;
    *out=copy;return 1;
}
static int sync(struct w16ui *c,struct w16ui_dialog_state *base,int from_guest) {
    struct dialog_state *s=(struct dialog_state *)base;
    if(s->kind<=2) {
        struct w16_openfilename *g=&s->guest.file;struct file_dialog *n=&s->native.file;
        struct w16_openfilename changed;
        if(from_guest) {
            if(!w16ui_read(c,base->guest,&changed,sizeof(changed)))return 0;
            n->flags=(changed.flags&~0xc0u)|(n->flags&0xc0);n->filter_index=changed.filter_index;n->custom_data=(int32_t)changed.custom_data;
        } else {g->flags=(n->flags&~0xc0u)|(g->flags&0xc0);g->filter_index=n->filter_index;g->file_offset=n->file_offset;g->extension_offset=n->extension_offset;}
        uint32_t pointers[]={g->file,g->file_title,g->custom_filter};
        uint32_t sizes[]={g->file_capacity,g->title_capacity,g->custom_capacity};
        char *buffers[]={n->file,n->file_title,n->custom_filter};
        for(unsigned i=0;i<3;i++)if(sizes[i] && !(from_guest?
            w16ui_read(c,pointers[i],buffers[i],sizes[i]):w16ui_write(c,pointers[i],buffers[i],sizes[i])))return 0;
        return from_guest || w16ui_write(c,base->guest,g,sizeof(*g));
    }
    if(s->kind==5) {
        struct w16_choosecolor *g=&s->guest.color;struct color_dialog *n=&s->native.color;
        struct w16_choosecolor changed;
        if(from_guest) {
            if(!w16ui_read(c,base->guest,&changed,sizeof(changed)))return 0;
            n->color=changed.color;n->flags=(changed.flags&~0x60u)|(n->flags&0x60);
            return w16ui_read(c,g->custom_colors,n->custom_colors,64);
        }
        g->color=n->color;g->flags=(n->flags&~0x60u)|(g->flags&0x60);
        return w16ui_write(c,g->custom_colors,n->custom_colors,64) && w16ui_write(c,base->guest,g,sizeof(*g));
    }
    struct w16_choosefont *g=&s->guest.font;struct font_dialog *n=&s->native.font;
    struct w16_logfont font;
    if(from_guest) {
        struct w16_choosefont changed;
        if(!w16ui_read(c,base->guest,&changed,sizeof(changed)) || !w16ui_read(c,g->font,&font,sizeof(font)))return 0;
        w16ui_font32(&font,n->font);n->flags=(changed.flags&~0x30u)|(n->flags&0x30);n->color=changed.color;n->point_size=changed.point_size;
        return !g->style || w16ui_read(c,g->style,n->style,32);
    }
    w16ui_font16(n->font,&font);g->flags=(n->flags&~0x30u)|(g->flags&0x30);g->color=n->color;g->point_size=n->point_size;g->font_type=n->font_type;
    return w16ui_write(c,g->font,&font,sizeof(font)) && (!g->style || w16ui_write(c,g->style,n->style,32)) &&
        w16ui_write(c,base->guest,g,sizeof(*g));
}
static int identities(struct w16ui *c,uint16_t owner,uint16_t instance,HWND *hwnd,HINSTANCE *module) {
    uintptr_t h,i;
    if(!w16ui_handle32(c,W16UI_WINDOW,owner,&h) || !w16ui_handle32(c,W16UI_INSTANCE,instance,&i))return 0;
    *hwnd=(HWND)h;*module=(HINSTANCE)i;return 1;
}
int w16ui_dialog_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                        struct w16ui_scope *scope,uintptr_t *out) {
    if(e->ordinal==20)return w16ui_print_export(c,a[0],scope,out);
    if(e->ordinal==11 || e->ordinal==12)return w16ui_find_dialog(c,e->ordinal,a[0],out);
    struct dialog_state state={.base={.previous=c->dialog,.guest=a[0],.sync=sync},.kind=e->ordinal};
    const char *symbol=0;
    if(e->ordinal==1 || e->ordinal==2) {
        struct w16_openfilename *g=&state.guest.file;struct file_dialog *n=&state.native.file;
        if(!w16ui_read(c,a[0],g,sizeof(*g)))return 0;
        if(g->size!=sizeof(*g))return w16ui_fail(c,87,"win16-openfilename-size");
        n->size=sizeof(*n);n->custom_capacity=g->custom_capacity;n->filter_index=g->filter_index;
        n->file_capacity=g->file_capacity;n->title_capacity=g->title_capacity;n->flags=g->flags;
        n->file_offset=g->file_offset;n->extension_offset=g->extension_offset;n->custom_data=(int32_t)g->custom_data;
        if(!identities(c,g->owner,(g->flags&0x80)?0:g->instance,&n->owner,&n->instance) ||
           !filter(c,scope,g->filter,&n->filter) ||
           !buffer(c,scope,g->custom_filter,g->custom_capacity,&n->custom_filter) ||
           !buffer(c,scope,g->file,g->file_capacity,&n->file) ||
           !buffer(c,scope,g->file_title,g->title_capacity,&n->file_title))return 0;
        n->initial_directory=w16ui_scope_string(c,scope,g->initial_directory,0);
        n->title=w16ui_scope_string(c,scope,g->title,0);
        n->default_extension=w16ui_scope_string(c,scope,g->default_extension,0);
        n->template_name=w16ui_scope_string(c,scope,g->template_name,1);
        if((g->initial_directory && !n->initial_directory) || (g->title && !n->title) ||
           (g->default_extension && !n->default_extension) || (g->template_name && !n->template_name))return 0;
        if(g->flags&0xc0) {
            uintptr_t h;
            if(!w16ui_template_handle(c,scope,g->instance,g->template_name,(g->flags&0x80)!=0,&h))return 0;
            n->instance=(HINSTANCE)h;n->flags=(n->flags&~0x40u)|0x80;
        }
        if((g->flags&0x20) && !w16ui_callback32_as(c,g->hook,g->instance,W16UI_PROC_DIALOG,&n->hook))return 0;
        state.base.native=n;symbol=e->ordinal==1?"GetOpenFileNameA":"GetSaveFileNameA";
    } else if(e->ordinal==5) {
        struct w16_choosecolor *g=&state.guest.color;struct color_dialog *n=&state.native.color;
        if(!w16ui_read(c,a[0],g,sizeof(*g)))return 0;
        if(g->size!=sizeof(*g))return w16ui_fail(c,87,"win16-choosecolor-size");
        n->size=sizeof(*n);n->color=g->color;n->flags=g->flags;n->custom_data=(int32_t)g->custom_data;
        if(!identities(c,g->owner,(g->flags&0x40)?0:g->instance,&n->owner,&n->instance) ||
           !buffer(c,scope,g->custom_colors,64,(char **)&n->custom_colors))return 0;
        if(g->flags&0x60) {
            uintptr_t h;
            if(!w16ui_template_handle(c,scope,g->instance,g->template_name,(g->flags&0x40)!=0,&h))return 0;
            n->instance=(HINSTANCE)h;n->flags=(n->flags&~0x20u)|0x40;
        }
        if((g->flags&0x10) && !w16ui_callback32_as(c,g->hook,g->instance,W16UI_PROC_DIALOG,&n->hook))return 0;
        state.base.native=n;symbol="ChooseColorA";
    } else if(e->ordinal==15) {
        struct w16_choosefont *g=&state.guest.font;struct font_dialog *n=&state.native.font;
        struct w16_logfont font;
        if(!w16ui_read(c,a[0],g,sizeof(*g)))return 0;
        if(g->size!=sizeof(*g))return w16ui_fail(c,87,"win16-choosefont-size");
        if(!w16ui_read(c,g->font,&font,sizeof(font)))return 0;
        w16ui_font32(&font,&state.font);n->font=&state.font;n->size=sizeof(*n);
        n->point_size=g->point_size;n->flags=g->flags;n->color=g->color;n->custom_data=(int32_t)g->custom_data;
        n->font_type=g->font_type;n->minimum_size=g->minimum_size;n->maximum_size=g->maximum_size;
        uintptr_t dc;
        if(!identities(c,g->owner,(g->flags&0x20)?0:g->instance,&n->owner,&n->instance) || !w16ui_handle32(c,W16UI_DC,g->dc,&dc))return 0;
        n->dc=(HDC)dc;
        if(g->style && !buffer(c,scope,g->style,32,&n->style))return 0;
        if(g->flags&0x30) {
            uintptr_t h;
            if(!w16ui_template_handle(c,scope,g->instance,g->template_name,(g->flags&0x20)!=0,&h))return 0;
            n->instance=(HINSTANCE)h;n->flags=(n->flags&~0x10u)|0x20;
        }
        if((g->flags&8) && !w16ui_callback32_as(c,g->hook,g->instance,W16UI_PROC_DIALOG,&n->hook))return 0;
        state.base.native=n;symbol="ChooseFontA";
    } else return w16ui_fail(c,50,"win16-common-dialog-export");
    uintptr_t address=c->ops.resolve(c->opaque,"comdlg32.dll",symbol);
    if(!address)return w16ui_fail(c,127,"win16-common-dialog-native-export-missing");
    c->dialog=&state.base;
    struct w16ui_resource_scope lease={.previous=c->resource_scope};
    if(scope->native_global_count) {
        lease.bytes=scope->native_globals[0].bytes;lease.size=scope->native_globals[0].size;c->resource_scope=&lease;
    }
    typedef int (W32API *function)(void *);
    *out=((function)address)(state.base.native);
    c->resource_scope=lease.previous;
    c->dialog=state.base.previous;
    /* Also copy documented error outputs, including required file capacity. */
    return !c->dying && sync(c,&state.base,0);
}
