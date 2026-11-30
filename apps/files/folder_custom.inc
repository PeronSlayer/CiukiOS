/* SPDX-License-Identifier: MIT
 * fx-explorer: Windows 98's Customize this Folder (Windows 98 Resource Kit,
 * "Customizing Folders": "the Customize this Folder Wizard lets you display a
 * background image for a folder") and the folder icon of desktop.ini's
 * [.ShellClassInfo] (Microsoft, "Customize Folders with Desktop.ini").
 *
 * The folder's desktop.ini keeps, as Windows 98 with the Windows Desktop
 * Update writes it:
 *   [{BE098140-A513-11D0-A3A4-00C04FD706EC}]  IconArea_Image, IconArea_Text
 *   [.ShellClassInfo]                         IconFile, IconIndex
 * Every other line is kept as it was. As with PathMakeSystemFolder the
 * folder becomes read-only (its desktop.ini is read only for read-only or
 * system folders) and desktop.ini hidden and system. The HTML Web View
 * (Folder.htt) is not implemented. Reading runs on the scan worker. */
#define FC_VIEW "{BE098140-A513-11D0-A3A4-00C04FD706EC}"
#define FC_INI_MAX 65536u
#define FC_IMAGE_BYTES (8u * 1024u * 1024u)
struct files_background {
    uint32_t *pixels; int width, height, text_set; uint32_t text;
    struct du_list_background view;
};
static void background_free(struct files_background *b) { if (b) { free(b->pixels); free(b); } }

/* ---- a minimal INI editor that keeps the lines it does not change ---- */
static int fc_line_section(const char *p, size_t n, const char *section)
{
    while (n && (*p==' ' || *p=='\t')) { p++; n--; }
    while (n && (p[n-1]==' ' || p[n-1]=='\t' || p[n-1]=='\r')) n--;
    size_t want=strlen(section);
    return n==want+2 && p[0]=='[' && p[n-1]==']' && !strncasecmp(p+1,section,want);
}
static int fc_line_key(const char *p, size_t n, const char *key, const char **value, size_t *value_n)
{
    while (n && (*p==' ' || *p=='\t')) { p++; n--; }
    size_t want=strlen(key);
    if (n<=want || strncasecmp(p,key,want)) return 0;
    const char *q=p+want; size_t m=n-want;
    while (m && (*q==' ' || *q=='\t')) { q++; m--; }
    if (!m || *q!='=') return 0;
    q++; m--; while (m && (*q==' ' || *q=='\t')) { q++; m--; }
    while (m && (q[m-1]==' ' || q[m-1]=='\t' || q[m-1]=='\r')) m--;
    *value=q; *value_n=m; return 1;
}
static int fc_ini_get(const char *text, const char *section, const char *key, char *out, size_t cap)
{
    int in=0;
    for (const char *p=text;*p;) {
        const char *e=strchr(p,'\n'); size_t n=e ? (size_t)(e-p) : strlen(p);
        const char *t=p; while (t<p+n && (*t==' ' || *t=='\t')) t++;
        if (t<p+n && *t=='[') in=fc_line_section(p,n,section);
        else if (in) {
            const char *v; size_t m;
            if (fc_line_key(p,n,key,&v,&m)) { if (m>=cap) return -ENAMETOOLONG; memcpy(out,v,m); out[m]=0; return 0; }
        }
        p=e ? e+1 : p+n;
    }
    return -ENOENT;
}
/* The text with key=value in section (value NULL removes it); a missing
 * section is appended. The result is malloc'ed. */
static char *fc_ini_set(const char *text, const char *section, const char *key, const char *value)
{
    size_t cap=strlen(text)+strlen(section)+strlen(key)+(value ? strlen(value) : 0)+16;
    char *out=malloc(cap); if (!out) return NULL;
    size_t at=0; int in=0, done=!value, seen=0;
    for (const char *p=text;*p;) {
        const char *e=strchr(p,'\n'); size_t n=e ? (size_t)(e-p) : strlen(p);
        const char *t=p; while (t<p+n && (*t==' ' || *t=='\t')) t++;
        int header=t<p+n && *t=='[';
        if (header && in && !done) { at+=(size_t)snprintf(out+at,cap-at,"%s=%s\r\n",key,value); done=1; }
        if (header) { in=fc_line_section(p,n,section); seen|=in; }
        const char *v; size_t m;
        if (in && !header && fc_line_key(p,n,key,&v,&m)) {
            if (!done) { at+=(size_t)snprintf(out+at,cap-at,"%s=%s\r\n",key,value); done=1; }
        } else {
            memcpy(out+at,p,n); at+=n;
            if (e) out[at++]='\n'; else if (n) { out[at++]='\r'; out[at++]='\n'; }
        }
        p=e ? e+1 : p+n;
    }
    if (!done) {
        if (!seen) at+=(size_t)snprintf(out+at,cap-at,"[%s]\r\n",section);
        at+=(size_t)snprintf(out+at,cap-at,"%s=%s\r\n",key,value);
    }
    out[at]=0; return out;
}
/* Drop section headers left without a key line. */
static void fc_ini_prune(char *text)
{
    char *out=text;
    for (char *p=text;*p;) {
        char *e=strchr(p,'\n'); size_t n=e ? (size_t)(e-p)+1 : strlen(p);
        const char *t=p; while (*t==' ' || *t=='\t') t++;
        int keep=1;
        if (*t=='[') {
            keep=0;
            for (char *q=p+n;*q;) {
                char *f=strchr(q,'\n'); size_t m=f ? (size_t)(f-q)+1 : strlen(q);
                const char *u=q; while (*u==' ' || *u=='\t') u++;
                if (*u=='[') break;
                if (*u && *u!='\r' && *u!='\n' && *u!=';') { keep=1; break; }
                q+=m;
            }
        }
        if (keep) { memmove(out,p,n); out+=n; }
        p+=n;
    }
    *out=0;
}
static int fc_file_read(const struct fm_vfs *fs, const char *path, uint8_t **out, unsigned limit, unsigned *used)
{
    *out=NULL; *used=0; struct fm_meta meta; int e=fs->stat_path(fs->ctx,path,&meta);
    if (e) return e;
    if (meta.type!=FM_FILE) return -EISDIR;
    if (meta.size>limit) return -EFBIG;
    int fd=fs->open(fs->ctx,path,0); if (fd<0) return fd;
    uint8_t *data=malloc(meta.size ? (size_t)meta.size : 1); if (!data) { fs->close(fs->ctx,fd); return -ENOMEM; }
    unsigned at=0;
    while (!e && at<meta.size) { int got=fs->read(fs->ctx,fd,data+at,(unsigned)meta.size-at); if (got<0) e=got; else if (!got) break; else at+=(unsigned)got; }
    int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
    if (e) { free(data); return e; }
    *out=data; *used=at; return 0;
}
/* Replace a small file: a complete temporary copy renamed over it. */
static int fc_publish(const struct fm_vfs *fs, const char *path, const char *text)
{
    char temp[FM_PATH+16]; int fd=-EEXIST;
    for (unsigned i=0;i<100 && fd==-EEXIST;i++) { snprintf(temp,sizeof(temp),"%s.%u.new",path,i); fd=fs->open(fs->ctx,temp,1); }
    if (fd<0) return fd;
    unsigned n=(unsigned)strlen(text),at=0; int e=0;
    while (!e && at<n) { int put=fs->write(fs->ctx,fd,text+at,n-at); if (put<=0) e=put ? put : -EIO; else at+=(unsigned)put; }
    if (!e) e=fs->sync(fs->ctx,fd);
    int closed=fs->close(fs->ctx,fd); if (!e) e=closed;
    if (!e) e=fs->rename(fs->ctx,temp,path);
    if (e) (void)fs->unlink(fs->ctx,temp);
    return e;
}
static int fc_read(const struct fm_vfs *fs, const char *folder, char **text)
{
    char path[FM_PATH]; int e=fm_join(path,folder,"desktop.ini"); *text=NULL;  /* l10n-ignore */
    if (e) return e;
    uint8_t *data=NULL; unsigned n=0; e=fc_file_read(fs,path,&data,FC_INI_MAX,&n);
    if (e) return e;
    char *t=malloc(n+1); if (!t) { free(data); return -ENOMEM; }
    memcpy(t,data,n); t[n]=0; free(data);
    for (unsigned i=0;i<n;i++) if (!t[i]) t[i]=' ';
    *text=t; return 0;
}
/* A Windows or relative image path names a file beside the folder. */
static int fc_image_path(const char *folder, const char *value, char out[FM_PATH])
{
    if (!value[0]) return -ENOENT;
    if (value[0]=='/' || (value[1]==':' && value[0])) return fm_posix_path(out,value);
    char relative[FM_PATH]; snprintf(relative,sizeof(relative),"%s",value);
    for (char *p=relative;*p;p++) if (*p=='\\') *p='/';
    return fm_join(out,folder,relative);
}
/* The folder's background on the worker, or NULL. */
static struct files_background *fc_background(const struct fm_vfs *fs, const char *folder)
{
    if (!folder[0] || folder[0]!='/' || fm_is_namespace(folder) || fm_is_recycle(folder)) return NULL;
    struct fm_meta meta;
    if (fs->stat_path(fs->ctx,folder,&meta) || !(meta.attributes&(CIUKI_ATTR_READONLY|CIUKI_ATTR_SYSTEM))) return NULL;
    char *ini=NULL; if (fc_read(fs,folder,&ini)) return NULL;
    char value[FM_PATH], path[FM_PATH], color[32]; struct files_background *b=NULL;
    if (!fc_ini_get(ini,FC_VIEW,"IconArea_Image",value,sizeof(value)) && !fc_image_path(folder,value,path)) {
        uint8_t *data=NULL; unsigned n=0;
        if (!fc_file_read(fs,path,&data,FC_IMAGE_BYTES,&n)) {
            int w=0,h=0,c=0;
            if (n && stbi_info_from_memory(data,(int)n,&w,&h,&c) && w>0 && h>0 && w<=2048 && h<=2048 && (uint64_t)w*(uint64_t)h<=FT_PIXELS) {
                unsigned char *rgba=stbi_load_from_memory(data,(int)n,&w,&h,&c,4);
                if (rgba && (b=calloc(1,sizeof(*b))) && (b->pixels=malloc((size_t)w*(size_t)h*4))) {
                    for (size_t i=0;i<(size_t)w*(size_t)h;i++) b->pixels[i]=(uint32_t)rgba[i*4]<<16 | (uint32_t)rgba[i*4+1]<<8 | rgba[i*4+2];
                    b->width=w; b->height=h;
                } else if (b) { free(b); b=NULL; }
                if (rgba) stbi_image_free(rgba);
            }
            free(data);
        }
    }
    if (!fc_ini_get(ini,FC_VIEW,"IconArea_Text",color,sizeof(color))) {
        char *end; unsigned long ref=strtoul(color,&end,0);   /* COLORREF 0x00BBGGRR */
        if (end!=color && !*end && ref<=0xffffffu) {
            if (!b) b=calloc(1,sizeof(*b));
            if (b) { b->text_set=1; b->text=(uint32_t)((ref&0xffu)<<16 | (ref&0xff00u) | (ref>>16&0xffu)); }
        }
    }
    free(ini);
    if (b) b->view=(struct du_list_background){b->pixels,b->width,b->height,b->text_set,b->text};
    return b;
}
/* Publication: the list draws the published folder's background. */
/* fx-explorerperf round 3: every listing publishes the folder's background (desktop.ini), also an unchanged one; the
 * list is repainted only when it changed (a revalidated 4,000-row folder repainted its whole list for nothing). */
static int background_same(const struct files_background *x, const struct files_background *y)
{
    if (!x || !y) return x == y;
    return x->width == y->width && x->height == y->height && x->text_set == y->text_set && x->text == y->text &&
           (!x->pixels) == (!y->pixels) && (!x->pixels || !memcmp(x->pixels, y->pixels, (size_t)x->width * (size_t)x->height * 4u));
}
static void background_publish(struct files_app *a, struct files_background *b)
{
    /* the same picture: the one shown stays (the list widget keeps its data pointer: nothing to repaint) */
    if (background_same(a->background, b)) { background_free(b); return; }
    background_free(a->background); a->background=b;
    W(a,W_LIST)->data=b ? &b->view : NULL;
    du_invalidate(a->ui,W(a,W_LIST)->box);
}

/* ---- Customize this Folder ---- */
enum { CF_IMAGE=3, CF_BROWSE=4, CF_COLOR=5, CF_ICON=6, CF_INDEX=7, CF_LABEL=8 };
static int customize_write(struct files_app *a, const char *folder, const char *image, const char *color, const char *icon, const char *index)
{
    const struct fm_vfs *fs=&a->model.fs; char *text=NULL; int e=fc_read(fs,folder,&text);
    if (e==-ENOENT) { text=strdup(""); e=text ? 0 : -ENOMEM; }
    if (e) return e;
    struct { const char *section, *key, *value; } changes[]={
        {FC_VIEW,"IconArea_Image",image[0] ? image : NULL}, {FC_VIEW,"IconArea_Text",color[0] ? color : NULL},
        {".ShellClassInfo","IconFile",icon[0] ? icon : NULL}, {".ShellClassInfo","IconIndex",icon[0] ? (index[0] ? index : "0") : NULL},
        {"ExtShellFolderViews",FC_VIEW,image[0] || color[0] ? FC_VIEW : NULL}, {FC_VIEW,"Attributes",image[0] || color[0] ? "1" : NULL}};
    for (unsigned i=0;i<sizeof(changes)/sizeof(*changes) && text;i++) {
        char *next=fc_ini_set(text,changes[i].section,changes[i].key,changes[i].value); free(text); text=next;
    }
    if (!text) return -ENOMEM;
    fc_ini_prune(text);
    int empty=1; for (const char *p=text;*p;p++) if (*p!=' ' && *p!='\r' && *p!='\n' && *p!='\t') { empty=0; break; }
    /* A section left without keys is dropped. */
    char path[FM_PATH]; e=fm_join(path,folder,"desktop.ini");  /* l10n-ignore */
    struct fm_meta meta; int exists=!e && !fs->stat_path(fs->ctx,path,&meta);
    if (!e && exists && a->set_attributes) (void)a->set_attributes(path,0);   /* hidden/system/read-only must not block the update */
    if (!e) {
        if (empty) e=exists ? fs->unlink(fs->ctx,path) : 0;
        else e=fc_publish(fs,path,text);
    }
    free(text);
    if (!e && !empty && a->set_attributes) e=a->set_attributes(path,CIUKI_ATTR_HIDDEN|CIUKI_ATTR_SYSTEM);
    if (!e && a->set_attributes && !fs->stat_path(fs->ctx,folder,&meta)) {
        uint32_t keep=meta.attributes&(CIUKI_ATTR_HIDDEN|CIUKI_ATTR_ARCHIVE);
        e=a->set_attributes(folder,keep|(empty ? 0u : CIUKI_ATTR_READONLY));
    }
    if (!e) du_file_icons_invalidate_path(folder);   /* fx-explorerperf round 2: this folder's icon only (SHCNE_UPDATEITEM) */
    return e;
}
static int customize_accept(struct du_ui *u, int button, void *ctx)
{
    struct files_app *a=ctx; struct du_dialog *d=&u->dialog;
    if (button==1) return 0;
    const char *image=button==2 ? "" : d->items[CF_IMAGE].text, *color=button==2 ? "" : d->items[CF_COLOR].text;
    const char *icon=button==2 ? "" : d->items[CF_ICON].text, *index=button==2 ? "" : d->items[CF_INDEX].text;
    char *end; unsigned long v;
    /* fx-nestdlg: errors in a message box owned by Customize this Folder. */
    if (color[0] && ((v=strtoul(color,&end,0)), end==color || *end || v>0xffffffu)) { d->focus=CF_COLOR; return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Type the text colour as 0x00BBGGRR, or leave it empty.")); }
    if (index[0] && (strtol(index,&end,10), *end)) { d->focus=CF_INDEX; return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The icon index is a number.")); }
    for (const char *s[]={image,icon,NULL},**p=s;*p;p++) for (const unsigned char *c=(const unsigned char *)*p;*c;c++) if (*c<32)
        return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The path contains a character that is not allowed."));
    int e=customize_write(a,a->model.path,image,color,icon,index);
    if (e) return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot customize this folder: %s"),reason(e));
    a->tree_dirty=1; scan_submit(a,SCAN_REFRESH,NULL,0);
    return 0;
}
static int customize_event(struct du_ui *u, const struct du_event *e)
{
    struct files_app *a=u->dialog.accept_ctx;
    if (e->type==DU_EV_ACTIVATE && e->id==u->dialog.items[CF_BROWSE].id) {
        du_file_dialog(a->ui,D_CUSTOMIZE_BROWSE,0,_("Choose a background picture"),a->model.path,"",operation_list,a);
        return 1;
    }
    return 0;
}
static void customize_folder(struct files_app *a, const char *image)
{
    if (a->loading || shell_view(a->model.path) || fm_is_recycle(a->model.path) || a->model.searching) return;
    char *ini=NULL; char current[FM_PATH]="", color[32]="", icon[FM_PATH]="", index[16]="";
    if (!fc_read(&a->model.fs,a->model.path,&ini)) {
        (void)fc_ini_get(ini,FC_VIEW,"IconArea_Image",current,sizeof(current)); (void)fc_ini_get(ini,FC_VIEW,"IconArea_Text",color,sizeof(color));
        (void)fc_ini_get(ini,".ShellClassInfo","IconFile",icon,sizeof(icon)); (void)fc_ini_get(ini,".ShellClassInfo","IconIndex",index,sizeof(index));
        free(ini);
    }
    if (image) snprintf(current,sizeof(current),"%s",image);
    const char *buttons[]={_("OK"),_("Cancel"),_("&Remove Customization")};
    du_message(a->ui,D_CUSTOMIZE,_("Customize this Folder"),"",0,buttons,3,0,1);
    struct du_dialog *d=&a->ui->dialog; int w=a->width-16<540 ? a->width-16 : 540, h=272;
    du_dialog_place(a->ui,w,h);
    int bw=(w-24)/3; for (unsigned i=0;i<3;i++) d->items[i].box=(struct du_rect){d->box.x+12+(int)i*bw,d->box.y+h-34,bw-6,24};
    bin_control(a,CF_LABEL,DU_LABEL,_("&Background picture:"),16,36,w-32,20);
    bin_control(a,CF_IMAGE,DU_EDIT,current,16,56,w-32-104,24);
    bin_control(a,CF_BROWSE,DU_BUTTON,_("Bro&wse..."),w-16-96,56,96,24);
    bin_control(a,CF_LABEL+1,DU_LABEL,_("Icon caption &colour (0x00BBGGRR, empty for the default):"),16,88,w-32,20);
    bin_control(a,CF_COLOR,DU_EDIT,color,16,108,140,24);
    bin_control(a,CF_LABEL+2,DU_LABEL,_("Folder &icon (an .ico, .exe or .dll file) and its index:"),16,140,w-32,20);
    bin_control(a,CF_ICON,DU_EDIT,icon,16,160,w-32-84,24);
    bin_control(a,CF_INDEX,DU_EDIT,index[0] ? index : "0",w-16-76,160,76,24);
    d->focus=CF_IMAGE; d->accept=customize_accept; d->accept_ctx=a; d->on_event=customize_event;
    du_invalidate(a->ui,(struct du_rect){d->box.x-4,d->box.y-4,d->box.w+12,d->box.h+12});
}
