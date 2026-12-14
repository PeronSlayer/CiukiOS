/* SPDX-License-Identifier: MIT
 * CiukiOS Help window: Contents, Index and Search tabs on the left, the
 * read-only topic text on the right, Back, a status bar. */
#include "help.h"
#include "l10n.h"
#include "../libdeskui/recent.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LIST_W 214
#define TOP 48
static void display_state(struct help_app *);
static void status(struct help_app *a, const char *text) { du_set_text(du_get(a->ui,H_STATUS),text); du_invalidate_widget(a->ui,H_STATUS); }
static void search_clear(struct help_app *a)
{
    a->hit_count=0; struct du_widget *w=du_get(a->ui,H_SEARCH_LIST);
    if (w) { w->count=0; w->items=NULL; w->active=w->scroll=0; du_invalidate_widget(a->ui,H_SEARCH_LIST); }
    display_state(a);
}

static void show(struct du_ui *u, int id, int visible)
{
    struct du_widget *w = du_get(u, id);
    if (w && w->hidden == visible) { w->hidden = !visible; du_invalidate(u, w->box); }
}

static void display_state(struct help_app *a)
{
    struct du_widget *tabs=du_get(a->ui,H_TABS), *button=du_get(a->ui,H_DISPLAY);
    if (!tabs || !button) return;
    struct du_widget *list=du_get(a->ui,tabs->active==HELP_TAB_INDEX ? H_INDEX_LIST : H_SEARCH_LIST);
    button->disabled=!list || !list->count || list->active>=list->count;
    du_invalidate_widget(a->ui,H_DISPLAY);
}

void help_layout(struct help_app *a)
{
    struct du_rect old[DU_WIDGETS]; uint8_t hidden[DU_WIDGETS];
    for (unsigned i=0;i<a->ui->count;i++) { old[i]=a->ui->widgets[i].box; hidden[i]=a->ui->widgets[i].hidden; }
    struct du_canvas *c = &a->ui->canvas;
    int bottom = c->height - 20, ph = bottom - TOP - 2;
    int x = 6, w = LIST_W - 8, y0 = TOP + DU_TAB_H + 4, h = TOP + ph - y0 - 4;
    du_get(a->ui, H_BACK)->box = (struct du_rect){2, 22, 72, 22};
    du_get(a->ui, H_TABS)->box = (struct du_rect){2, TOP, LIST_W, ph};
    du_get(a->ui, H_TREE)->box = (struct du_rect){x, y0, w, h};
    du_get(a->ui, H_INDEX_LABEL)->box = (struct du_rect){x, y0, w, 18};
    du_get(a->ui, H_SEARCH_LABEL)->box = (struct du_rect){x, y0, w, 18};
    du_get(a->ui, H_INDEX_EDIT)->box = (struct du_rect){x, y0 + 20, w, 22};
    du_get(a->ui, H_INDEX_LIST)->box = (struct du_rect){x, y0 + 46, w, h - 76};
    du_get(a->ui, H_SEARCH_EDIT)->box = (struct du_rect){x, y0 + 20, w, 22};
    du_get(a->ui, H_SEARCH_GO)->box = (struct du_rect){x, y0 + 46, w, 23};
    du_get(a->ui, H_SEARCH_LIST)->box = (struct du_rect){x, y0 + 73, w, h - 103};
    du_get(a->ui, H_DISPLAY)->box = (struct du_rect){x, y0 + h - 26, w, 23};
    struct du_widget *t = du_get(a->ui, H_TEXT);
    t->box = (struct du_rect){LIST_W + 6, TOP, c->width - LIST_W - 8, ph};
    t->box.h-=a->wizard ? 62 : 86;
    if (a->pane_hidden) t->box = (struct du_rect){6, TOP, c->width - 8, t->box.h};
    int right=a->pane_hidden ? 6 : LIST_W+6, rw=c->width-right-2, links_y=bottom-82;
    du_get(a->ui,H_LINK_LABEL)->box=(struct du_rect){right,links_y,rw,18};
    du_get(a->ui,H_LINKS)->box=(struct du_rect){right,links_y+18,rw,62};
    du_get(a->ui,H_LINK_LABEL)->hidden=du_get(a->ui,H_LINKS)->hidden=a->wizard!=0;
    du_get(a->ui,H_WIZ_YES)->box=(struct du_rect){right,bottom-58,74,22};
    du_get(a->ui,H_WIZ_NO)->box=(struct du_rect){right+78,bottom-58,74,22};
    du_get(a->ui,H_WIZ_BACK)->box=(struct du_rect){right,bottom-28,68,24};
    du_get(a->ui,H_WIZ_NEXT)->box=(struct du_rect){right+72,bottom-28,68,24};
    du_get(a->ui,H_WIZ_CANCEL)->box=(struct du_rect){right+144,bottom-28,68,24};
    struct du_widget *sb=du_get(a->ui,H_PAGE_SCROLL);
    sb->box=(struct du_rect){t->box.x+t->box.w-16,t->box.y,16,t->box.h};
    if (a->topic==-2) t->box.w-=18;
    if (a->pane_hidden) {
        for (int id=H_TABS; id<=H_SEARCH_LIST; id++) show(a->ui,id,0);
        show(a->ui,H_INDEX_LABEL,0); show(a->ui,H_SEARCH_LABEL,0); show(a->ui,H_DISPLAY,0);
        if ((du_focused(a->ui)>=H_TABS && du_focused(a->ui)<=H_SEARCH_LIST) || du_focused(a->ui)==H_DISPLAY) du_focus(a->ui,H_TEXT);
    }
    du_ta_fit(&a->ta, t->box);
    help_surface_update(a);
    du_get(a->ui, H_STATUS)->box = (struct du_rect){0, bottom, c->width, 20};
    for (unsigned i=0;i<a->ui->count;i++) {
        struct du_widget *w=&a->ui->widgets[i];
        if (memcmp(&old[i],&w->box,sizeof(w->box)) || hidden[i]!=w->hidden) { du_invalidate(a->ui,old[i]); du_invalidate(a->ui,w->box); }
    }
}

/* ---- contents ---- */
static void contents_rebuild(struct help_app *a)
{
    unsigned n = 0, books = help_book_count(); int last_book = -2;
    if (a->topic==-2 && a->document) {
        if (a->document->toc_count) {
            unsigned closed=UINT32_MAX;
            for (unsigned i=0;i<a->document->toc_count;i++) {
                const struct hf_toc *t=&a->document->toc[i];
                if (closed!=UINT32_MAX) { if (t->depth>closed) continue; closed=UINT32_MAX; }
                int children=i+1<a->document->toc_count && a->document->toc[i+1].depth>t->depth;
                a->rows[n]=(struct help_row){t->page,(int)i};
                a->contents[n++]=(struct du_item){.text={t->title},.depth=(uint16_t)t->depth,.children=children,.expanded=a->open_toc[i],.selected=t->page>=0 && (unsigned)t->page==a->external_page};
                if (children && !a->open_toc[i]) closed=t->depth;
            }
            goto ready;
        }
        for (unsigned i=0;i<a->document->count;i++) {
            a->rows[n]=(struct help_row){(int)i,-1};
            a->contents[n++]=(struct du_item){.text={a->document->pages[i].title},.selected=i==a->external_page};
        }
        goto ready;
    }
    for (unsigned i = 0; i < help_topic_count; i++) {
        int book = help_topic_book(i);
        if (book >= 0 && book != last_book) {
            a->rows[n] = (struct help_row){-1, book};
            a->contents[n] = (struct du_item){.text = {help_book((unsigned)book)}, .children = 1, .expanded = a->open_books[book]};
            n++;
        }
        last_book = book;
        if (book >= 0 && !a->open_books[book]) continue;
        a->rows[n] = (struct help_row){(int)i, book};
        a->contents[n] = (struct du_item){.text = {help_title(i)}, .depth = book >= 0, .selected = (int)i == a->topic};
        n++;
    }
    (void)books;
ready:
    a->row_count = n;
    struct du_widget *w = du_get(a->ui, H_TREE);
    w->items = a->contents; w->count = n;
    for (unsigned i = 0; i < n; i++) if (a->contents[i].selected) { w->active = i; du_list_ensure(w, i); }
    if (w->active >= n) w->active = 0;
    du_invalidate_widget(a->ui, H_TREE);
}
static void book_toggle(struct help_app *a, unsigned row)
{
    if (a->topic==-2 && a->document) {
        if (row>=a->row_count || a->rows[row].book<0 || !a->contents[row].children) return;
        unsigned i=(unsigned)a->rows[row].book; a->open_toc[i]=!a->open_toc[i]; contents_rebuild(a); return;
    }
    if (row >= a->row_count || a->rows[row].topic >= 0) return;
    int book = a->rows[row].book;
    a->open_books[book] = !a->open_books[book];
    contents_rebuild(a);
    struct du_widget *w = du_get(a->ui, H_TREE);
    for (unsigned i = 0; i < a->row_count; i++) if (a->rows[i].topic < 0 && a->rows[i].book == book) { w->active = i; du_list_ensure(w, i); }
}

int help_load_text(struct help_app *a, const char *data, size_t n, const char *title)
{
    if (n > HELP_FILE_MAX) return -EFBIG;
    if (a->ui->dialog.id==H_D_POPUP) du_dialog_close(a->ui);
    for (size_t i = 0; i < n; i++) if (!data[i]) return -EINVAL;    /* binary files are not text */
    /* CR LF and lone CR become LF for the text area. */
    char *copy = malloc(n + 1);
    if (!copy) return -ENOMEM;
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        if (data[i] == '\r') { copy[m++] = '\n'; if (i + 1 < n && data[i + 1] == '\n') i++; }
        else copy[m++] = data[i];
    }
    a->ta.readonly = 0;
    int err = du_ta_set_text(&a->ta, copy, m);
    a->ta.readonly = 1; a->ta.cursor = a->ta.anchor = 0; a->ta.top = a->ta.left = 0;
    a->ta.drag=DU_TA_DRAG_NONE; a->page_select_dragged=0;
    free(copy);
    if (err) return -EFBIG;
    if (title) status(a, title);
    du_invalidate_widget(a->ui,H_TEXT);
    return 0;
}

static void back_state(struct help_app *a)
{
    struct du_widget *b = du_get(a->ui, H_BACK);
    b->disabled = a->back_count == 0; du_invalidate_widget(a->ui, H_BACK);
    a->option_items[0].flags = a->pane_hidden ? 0 : DU_ITEM_CHECKED;
    a->option_items[1].flags = a->back_count ? 0 : DU_ITEM_DISABLED;
    a->option_items[2].flags = a->forward_count ? 0 : DU_ITEM_DISABLED;
    for (unsigned i = 0; i < 5; i++) if (a->file_items[i].id == H_M_BACK) {
        if (a->back_count) a->file_items[i].flags &= ~DU_ITEM_DISABLED; else a->file_items[i].flags |= DU_ITEM_DISABLED;
    }
}
static void index_fill(struct help_app *);
/* A line that starts a numbered step ("1. ", "12) "); a continuation that merely starts with a number ("60 KB.")
 * is joined to its paragraph (upd13 self-test: "Files may be up to" / "60 KB."). */
static int numbered_item(const char *s)
{
    if (!(*s >= '0' && *s <= '9')) return 0;
    while (*s >= '0' && *s <= '9') s++;
    return (*s == '.' || *s == ')') && (s[1] == ' ' || s[1] == '\t');
}
static void topic_load(struct help_app *a, int topic)
{
    if (a->topic<0) search_clear(a);
    a->topic = topic;
    int book = help_topic_book((unsigned)topic);
    if (book >= 0) a->open_books[book] = 1;
    contents_rebuild(a);
    /* Topics are hard-wrapped near 68 columns in the source; the view is narrower, so a
     * wrapped paragraph would break twice. Join the continuation lines of a paragraph
     * (same length, '\n' -> ' ', so every offset is unchanged) and let the text area wrap. */
    const char *body = help_text((unsigned)topic);
    size_t tn = strlen(body);
    char *flow = malloc(tn + 1);
    if (flow) {
        memcpy(flow, body, tn + 1);
        size_t table_column=0;
        for (size_t i = 0, start = 0; i < tn; i++) {
            if (flow[i] != '\n') continue;
            size_t len = i - start, next = i + 1;
            /* A menu description continues at the same indented column.
             * Keep offsets intact, including those used by Find/Back. */
            size_t indent=next;
            while (indent<tn && flow[indent]==' ') indent++;
            if(len && flow[start]!=' ' && flow[start]!='\t') {
                table_column=0;
                for(size_t k=start;k+1<i;k++)if(flow[k]==' ' && flow[k+1]==' ') {
                    while(k<i && flow[k]==' ')k++;
                    if(k<i)table_column=k-start;
                    break;
                }
            }
            if (len && table_column && indent-next==table_column && indent<tn && flow[indent]!='\n') {
                flow[i]=' '; start=next; continue;
            }
            table_column=0;
            int wrapped = len >= 50 && next < tn && flow[i - 1] != ':' && flow[next] != '\n' &&
                          flow[next] != ' ' && flow[next] != '-' && flow[next] != '*' && flow[next] != '\t' && flow[next] != '|' &&
                          !numbered_item(flow + next) && flow[start] != ' ' && flow[start] != '\t';
            for (size_t k = start; wrapped && k + 1 < i; k++) if (flow[k] == ' ' && flow[k + 1] == ' ') wrapped = 0;
            if (wrapped) { size_t e = next; while (e < tn && flow[e] != '\n') e++;
                for (size_t k = next; wrapped && k + 1 < e; k++) if (flow[k] == ' ' && flow[k + 1] == ' ') wrapped = 0; }
            if (wrapped) flow[i] = ' ';
            start = next;
        }
    }
    help_load_text(a, flow ? flow : body, tn, help_title((unsigned)topic));
    free(flow);
    help_links(a);
    index_fill(a);
}
static struct help_location location(struct help_app *a)
{
    struct help_location b = {.topic=a->topic, .page=a->external_page, .offset=a->external_offset,
        .cursor=a->ta.cursor, .anchor=a->ta.anchor, .scroll=a->page_scroll, .top=a->ta.top, .left=a->ta.left};
    snprintf(b.path,sizeof(b.path),"%s",a->path); return b;
}
static void history_push(struct help_location *entries,unsigned *count,struct help_location b)
{
    if (*count==HELP_BACK_MAX) { memmove(entries,entries+1,(HELP_BACK_MAX-1)*sizeof(*entries)); (*count)--; }
    entries[(*count)++]=b;
}
void help_remember(struct help_app *a)
{
    if (a->restoring || (a->topic==-1 && !a->path[0])) return;
    a->forward_count=0;
    history_push(a->back,&a->back_count,location(a));
}
static void location_restore(struct help_app *a,const struct help_location *b)
{
    a->page_scroll=b->scroll; du_ta_select(&a->ta,b->anchor,b->cursor);
    a->ta.top=b->top; a->ta.left=b->left; help_surface_update(a);
}
void help_show_topic(struct help_app *a, int topic)
{
    if (topic < 0 || (unsigned)topic >= help_topic_count) return;
    /* fx-aboutui: the About CiukiOS topic is the desktop's About window, not a second About. */
    if (a->about && topic==help_topic_find("about")) { a->about(a->host); return; }
    if (a->topic!=topic) help_remember(a);
    a->wizard=0;
    for (int id=H_WIZ_BACK;id<=H_WIZ_NO;id++) { struct du_widget *w=du_get(a->ui,id); if (!w->hidden) du_invalidate(a->ui,w->box); w->hidden=1; }
    topic_load(a, topic); back_state(a);
    help_layout(a);
}
static void history_go(struct help_app *a,int forward)
{
    unsigned *count=forward ? &a->forward_count : &a->back_count;
    struct help_location *entries=forward ? a->forward : a->back;
    if (!*count) return;
    struct help_location b=entries[*count-1], origin=location(a); int e=0;
    a->history_forward=forward; a->history_origin=origin; a->restoring=1;
    if (b.topic==-1 || (b.topic==-2 && (!a->document || strcmp(b.path,a->path)))) {
        a->restoring=0;
        e=a->reopen_back ? a->reopen_back(a,&b) : -ENOSYS;
        if (!e) return;
    } else if (b.topic==-2) e=help_document_part(a,b.page,b.offset);
    else { topic_load(a,b.topic); help_layout(a); }
    a->restoring=0;
    if (!e) {
        (*count)--;
        history_push(forward ? a->back : a->forward, forward ? &a->back_count : &a->forward_count,origin);
        location_restore(a,&b);
    } else du_message(a->ui,H_D_INFO,_("CiukiOS Help"),_("The help file or topic could not be reopened."),DU_DLG_ICON_WARNING,NULL,0,0,0);
    back_state(a);
}
void help_back(struct help_app *a) { history_go(a,0); }
void help_forward(struct help_app *a) { history_go(a,1); }
static void index_fill(struct help_app *);
int help_document_show(struct help_app *a,unsigned page)
{ return help_document_part(a,page,0); }
int help_document_part(struct help_app *a,unsigned page,size_t offset)
{
    if (!a->document) return -ENOENT;
    int e=hf_page_images(a->document,page); if (e) return e;
    struct hf_page *p=&a->document->pages[page];
    if (offset>p->length) return -EINVAL;
    size_t length=p->length-offset; if (length>HF_TEXT_LIMIT) length=HF_TEXT_LIMIT;
    if (a->topic!=-2 || a->external_page!=page || a->external_offset!=offset) help_remember(a);
    e=help_load_text(a,p->text+offset,length,p->title); if (e) return e;
    if (a->topic!=-2) search_clear(a);
    a->page_scroll=0; a->topic=-2; a->external_page=page;
    a->external_offset=offset;
    a->wizard=0;
    for (int id=H_WIZ_BACK;id<=H_WIZ_NO;id++) { struct du_widget *w=du_get(a->ui,id); if (!w->hidden) du_invalidate(a->ui,w->box); w->hidden=1; }
    contents_rebuild(a); index_fill(a); help_links(a); back_state(a); help_layout(a); return 0;
}
static int document_adopt_part(struct help_app *a,struct hf_document *d,unsigned page,size_t offset,const char *path)
{
    if (d==a->document) return help_document_part(a,page,offset);
    int e=hf_page_images(d,page); if (e) return e;
    struct hf_page *p=&d->pages[page];
    if (offset>p->length) return -EINVAL;
    size_t n=p->length-offset; if (n>HF_TEXT_LIMIT) n=HF_TEXT_LIMIT;
    /* Validate/display before replacing the archive. Record the old file and
     * position while it is still alive. */
    struct help_location saved=location(a);
    e=help_load_text(a,p->text+offset,n,p->title); if (e) return e;
    if (!a->restoring && (saved.topic!=-1 || saved.path[0])) {
        if (a->back_count==HELP_BACK_MAX) { memmove(a->back,a->back+1,(HELP_BACK_MAX-1)*sizeof(*a->back)); a->back_count--; }
        a->back[a->back_count++]=saved; a->forward_count=0;
    }
    hf_close(a->document); a->document=d; a->page_scroll=0; a->topic=-2; a->external_page=page; a->external_offset=offset;
    memset(a->open_toc,1,sizeof(a->open_toc));
    snprintf(a->path,sizeof(a->path),"%s",path);
    a->wizard=0;
    for (int id=H_WIZ_BACK;id<=H_WIZ_NO;id++) { struct du_widget *w=du_get(a->ui,id); if (!w->hidden) du_invalidate(a->ui,w->box); w->hidden=1; }
    search_clear(a);
    contents_rebuild(a); index_fill(a); help_links(a); back_state(a); help_layout(a); du_focus(a->ui,H_TREE); return 0;
}
int help_document_adopt(struct help_app *a,struct hf_document *d,unsigned page,const char *path)
{ return document_adopt_part(a,d,page,0,path); }
int help_back_restore(struct help_app *a,struct hf_document *d,const struct help_location *b)
{
    unsigned *count=a->history_forward ? &a->forward_count : &a->back_count;
    struct help_location *entries=a->history_forward ? a->forward : a->back;
    if (!*count) return -EAGAIN;
    const struct help_location *top=&entries[*count-1];
    if (top->topic!=b->topic || top->page!=b->page || top->offset!=b->offset ||
        top->cursor!=b->cursor || top->scroll!=b->scroll || strcmp(top->path,b->path)) return -EAGAIN;
    int restoring=a->restoring; a->restoring=1;
    int e=document_adopt_part(a,d,b->page,b->offset,b->path);
    a->restoring=restoring;
    if (e) return e;
    location_restore(a,b);
    (*count)--;
    history_push(a->history_forward ? a->back : a->forward,a->history_forward ? &a->back_count : &a->forward_count,a->history_origin);
    back_state(a); return 0;
}
int help_back_text_restore(struct help_app *a,const char *path,const char *text,size_t n,const struct help_location *b)
{
    unsigned *count=a->history_forward ? &a->forward_count : &a->back_count;
    struct help_location *entries=a->history_forward ? a->forward : a->back;
    if (!*count || b->topic!=-1 || strcmp(entries[*count-1].path,b->path) || strcmp(path,b->path)) return -EAGAIN;
    a->restoring=1; int e=help_open_bytes(a,path,text,n); a->restoring=0;
    if (e) return e;
    location_restore(a,b); (*count)--;
    history_push(a->history_forward ? a->back : a->forward,a->history_forward ? &a->back_count : &a->forward_count,a->history_origin);
    back_state(a); return 0;
}
int help_reload_restore(struct help_app *a,struct hf_document *d,const char *path,const char *text,size_t n,const struct help_location *b)
{
    a->restoring=1;
    int e=d ? document_adopt_part(a,d,b->page,b->offset,b->path) : help_open_bytes(a,path,text,n);
    a->restoring=0;
    if (!e) { location_restore(a,b); back_state(a); }
    return e;
}
int help_open_argument(struct help_app *a, const char *argument)
{
    if (a->external_open) {
        int handled=a->external_open(a,argument);
        if (handled) return handled<0 ? handled : 0;
    }
    if (!argument || strncmp(argument, "topic:", 6)) {
        struct hf_document *d=NULL; unsigned page; char path[161];
        int e=help_prepare_document(argument ? argument : "",&d,&page,path);
        if (!e) { e=help_accept_document(a,d,page,path,argument); if (e) hf_close(d); return e; }
        if (argument && (!strncmp(argument,"hlp:",4) || !strncmp(argument,"chm:",4))) return e;
        const char *ext=argument ? strrchr(argument,'.') : NULL;
        if (ext && (!strcasecmp(ext,".hlp") || !strcasecmp(ext,".chm"))) return e;
        return help_open_file(a,argument ? argument : "");
    }
    int topic = help_topic_find(argument + 6);
    if (topic < 0) return -ENOENT;
    help_show_topic(a, topic);
    du_focus(a->ui, H_TREE);
    return 0;
}

int help_open_bytes(struct help_app *a, const char *path, const char *data, size_t n)
{
    struct help_location saved=location(a);
    char title[200]; snprintf(title,sizeof(title),"%.180s (read-only)",path);
    int error=help_load_text(a,data,n,title); if (error) return error;
    if (!a->restoring && (saved.topic!=-1 || saved.path[0])) { history_push(a->back,&a->back_count,saved); a->forward_count=0; }
    snprintf(a->path,sizeof(a->path),"%s",path);
    a->topic=-1; search_clear(a); contents_rebuild(a); index_fill(a); help_links(a);
    a->wizard=0;
    for (int id=H_WIZ_BACK;id<=H_WIZ_NO;id++) { struct du_widget *w=du_get(a->ui,id); if (!w->hidden) du_invalidate(a->ui,w->box); w->hidden=1; }
    help_layout(a); du_recent_add(path); du_focus(a->ui,H_TEXT); return 0;
}
int help_open_file(struct help_app *a, const char *path)
{
    FILE *f = fopen(path, "rb");
    int err = f ? 0 : -errno;
    char *data = err ? NULL : malloc(HELP_FILE_MAX + 2);
    size_t n = 0;
    if (!err && !data) err = -ENOMEM;
    if (!err) { n = fread(data, 1, HELP_FILE_MAX + 1, f); if (ferror(f)) err = -EIO; }
    if (f) fclose(f);
    if (!err) err=help_open_bytes(a,path,data,n);
    free(data);
    if (err) {
        char text[300];
        snprintf(text, sizeof(text), _("The file cannot be shown:\n%.200s\n%s"), path,
                 err == -EFBIG ? _("It is larger than 60 KB.") : err == -EINVAL ? _("It is not a text file.") :
                 err == -ENOENT ? _("The file was not found.") : _("It could not be read."));
        du_message(a->ui, H_D_INFO, _("CiukiOS Help"), text, DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
        return err;
    }
    return 0;
}

/* ---- tabs, index, search ---- */
void help_tab(struct help_app *a, int tab)
{
    struct du_ui *u = a->ui;
    if (tab < 0 || tab > HELP_TAB_SEARCH) return;
    struct du_widget *t = du_get(u, H_TABS);
    if (t->active != (unsigned)tab) { t->active = (unsigned)tab; du_invalidate(u, t->box); }
    show(u, H_TREE, tab == HELP_TAB_CONTENTS);
    show(u, H_INDEX_EDIT, tab == HELP_TAB_INDEX); show(u, H_INDEX_LIST, tab == HELP_TAB_INDEX);
    show(u, H_SEARCH_EDIT, tab == HELP_TAB_SEARCH); show(u, H_SEARCH_GO, tab == HELP_TAB_SEARCH); show(u, H_SEARCH_LIST, tab == HELP_TAB_SEARCH);
    show(u,H_INDEX_LABEL,tab==HELP_TAB_INDEX); show(u,H_SEARCH_LABEL,tab==HELP_TAB_SEARCH);
    show(u,H_DISPLAY,tab!=HELP_TAB_CONTENTS); display_state(a);
    du_focus(u, tab == HELP_TAB_CONTENTS ? H_TREE : tab == HELP_TAB_INDEX ? H_INDEX_EDIT : H_SEARCH_EDIT);
}
static void index_fill(struct help_app *a)
{
    if (a->topic==-2 && a->document) {
        a->index_count=0;
        for (unsigned i=0;i<a->document->keyword_count && a->index_count<HELP_INDEX_MAX;i++) {
            struct hf_keyword *k=&a->document->keywords[i];
            if (k->table!='K') continue;   /* the Index lists K keywords; A and MULTIKEY tables serve links and requests */
            struct help_index_entry *e=&a->index[a->index_count++];
            snprintf(e->keyword,sizeof(e->keyword),"%.47s",k->name); e->topic=k->page;
        }
        for (unsigned i=1;i<a->index_count;i++) {
            struct help_index_entry key=a->index[i]; unsigned j=i;
            while (j && strcasecmp(a->index[j-1].keyword,key.keyword)>0) { a->index[j]=a->index[j-1]; j--; } a->index[j]=key;
        }
    } else
    a->index_count = help_index_build(a->index, HELP_INDEX_MAX);
    for (unsigned i = 0; i < a->index_count; i++) {
        int dup = (i && !strcasecmp(a->index[i].keyword, a->index[i - 1].keyword)) ||
                  (i + 1 < a->index_count && !strcasecmp(a->index[i].keyword, a->index[i + 1].keyword));
        if (dup) snprintf(a->index_labels[i], sizeof(a->index_labels[i]), "%s - %.63s", a->index[i].keyword, a->topic==-2 ? a->document->pages[a->index[i].topic].title : help_title(a->index[i].topic));
        else snprintf(a->index_labels[i], sizeof(a->index_labels[i]), "%s", a->index[i].keyword);
        a->index_rows[i] = (struct du_item){.text = {a->index_labels[i]}};
    }
    struct du_widget *w = du_get(a->ui, H_INDEX_LIST);
    w->items = a->index_rows; w->count = a->index_count;
    if (w->active>=w->count) w->active=0;
    du_invalidate_widget(a->ui,H_INDEX_LIST);
    display_state(a);
}
static void index_seek(struct help_app *a)
{
    struct du_widget *e = du_get(a->ui, H_INDEX_EDIT), *l = du_get(a->ui, H_INDEX_LIST);
    unsigned at = help_index_seek(a->index, a->index_count, e->text);
    if (at < a->index_count) {
        for (unsigned i = 0; i < a->index_count; i++) a->index_rows[i].selected = i == at;
        l->active = at; du_list_ensure(l, at);
    }
    du_invalidate_widget(a->ui, H_INDEX_LIST);
}
void help_search_run(struct help_app *a)
{
    struct du_widget *e = du_get(a->ui, H_SEARCH_EDIT), *l = du_get(a->ui, H_SEARCH_LIST);
    if (a->topic==-2 && a->document) {
        a->hit_count=0;
        for (unsigned i=0;e->text[0] && i<a->document->count && a->hit_count<HELP_HITS_MAX;i++) {
            if (hf_page_matches(a->document,i,e->text)>0) a->hits[a->hit_count++]=(struct help_hit){i,1};
        }
    } else a->hit_count = help_search(e->text, a->hits, HELP_HITS_MAX);
    for (unsigned i = 0; i < a->hit_count; i++) a->hit_rows[i] = (struct du_item){.text = {a->topic==-2 ? a->document->pages[a->hits[i].topic].title : help_title(a->hits[i].topic)}};
    l->items = a->hit_rows; l->count = a->hit_count; l->active = 0; l->scroll = 0;
    if (!e->text[0]) snprintf(a->hit_status, sizeof(a->hit_status), _("Type a word to search for."));
    else if (!a->hit_count) snprintf(a->hit_status, sizeof(a->hit_status), _("No topics found."));
    else snprintf(a->hit_status, sizeof(a->hit_status), P_("%u topic found.", "%u topics found.", a->hit_count), a->hit_count);
    status(a, a->hit_status);
    du_invalidate_widget(a->ui, H_SEARCH_LIST);
    display_state(a);
}

static const struct du_menu_item file_template[] = {
    {NC_("menu:help-file", "&Back"), H_M_BACK, DU_KEY_LEFT, DU_ALT, DU_ITEM_DISABLED}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:help-file", "&Open..."), H_M_OPEN, 0x18, DU_CTRL, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:help-file", "E&xit"), H_M_EXIT, 0, 0, 0} };
static const struct du_menu_item option_template[] = {
    {NC_("menu:help-options", "&Topics pane"),H_M_PANE,0,0,DU_ITEM_CHECKED},
    {NC_("menu:help-options", "&Back"),H_M_BACK,DU_KEY_LEFT,DU_ALT,DU_ITEM_DISABLED},
    {NC_("menu:help-options", "&Forward"),H_M_FORWARD,DU_KEY_RIGHT,DU_ALT,DU_ITEM_DISABLED},
    {NC_("menu:help-options", "&Print..."),H_M_PRINT,0x19,DU_CTRL,0},
    {NC_("menu:help-options", "&Refresh"),H_M_REFRESH,DU_KEY_F5,0,0},
    {NC_("menu:help-options", "&Locate in Contents"),H_M_LOCATE,0,0,0}
};
static const struct du_menu_item edit_template[] = {
    {NC_("menu:help-edit", "&Copy"), H_M_COPY, 0x2e, DU_CTRL, 0}, {NC_("menu:help-edit", "Select &All"), H_M_SELALL, 0x1e, DU_CTRL, 0} };
static const struct du_menu_item help_template[] = {
    {NC_("menu:help-help", "&Using Help"), H_M_HELP, DU_KEY_F1, 0, 0},
    {NC_("menu:help-help", "&Collect logs for CiukiOS..."), H_M_COLLECT, 0, 0, 0},   /* fx-testerlogs */
    {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:help-help", "&About CiukiOS"), H_M_ABOUT, 0, 0, 0} };

static void translate_items(struct du_menu_item *items, unsigned count, const char *context)
{
    for (unsigned i = 0; i < count; i++) if (items[i].label && items[i].label[0]) items[i].label = C_(context, items[i].label);
}

static void resize_layout(struct du_ui *u, void *user)
{ (void)u; help_layout(user); }

int help_attach(struct help_app *a, struct du_ui *u)
{
    memset(a, 0, sizeof(*a));
    a->ui = u; u->event = help_event; u->user = a; u->layout = resize_layout; u->paint=help_surface_paint;
    a->topic = -1;
    a->contents = calloc(HF_TOC + HELP_BOOKS_MAX, sizeof(*a->contents));
    a->rows = calloc(HF_TOC + HELP_BOOKS_MAX, sizeof(*a->rows));
    a->index = calloc(HELP_INDEX_MAX, sizeof(*a->index));
    a->index_rows = calloc(HELP_INDEX_MAX, sizeof(*a->index_rows));
    a->index_labels = calloc(HELP_INDEX_MAX, sizeof(*a->index_labels));
    if (!a->contents || !a->rows || !a->index || !a->index_rows || !a->index_labels || help_topic_count > HELP_TOPICS_MAX ||
        help_book_count() > HELP_BOOKS_MAX || du_ta_init(&a->ta, HELP_FILE_MAX)) { help_detach(a); return -ENOMEM; }
    a->ta.wrap = 1; a->ta.readonly = 1;
    memcpy(a->file_items, file_template, sizeof(file_template));
    memcpy(a->option_items, option_template, sizeof(option_template));
    memcpy(a->edit_items, edit_template, sizeof(edit_template));
    memcpy(a->help_items, help_template, sizeof(help_template));
    translate_items(a->file_items, sizeof(file_template) / sizeof(*file_template), "menu:help-file");
    translate_items(a->edit_items, sizeof(edit_template) / sizeof(*edit_template), "menu:help-edit");
    translate_items(a->help_items, sizeof(help_template) / sizeof(*help_template), "menu:help-help");
    translate_items(a->option_items, sizeof(option_template) / sizeof(*option_template), "menu:help-options");
    a->menus[0] = (struct du_menu){C_("menu:help-bar", "&File"), a->file_items, 5};
    a->menus[1] = (struct du_menu){C_("menu:help-bar", "&Edit"), a->edit_items, 2};
    a->menus[2] = (struct du_menu){C_("menu:help-bar", "&Help"), a->help_items, 4};
    a->menus[3] = (struct du_menu){C_("menu:help-bar", "&Options"),a->option_items,6};
    u->menus = a->menus; u->menu_count = 4;
    du_help_topic(u, "help");
    struct du_rect zero = {0, 0, 0, 0};
    struct du_widget *w = du_add(u, DU_BUTTON, H_BACK, zero, _("&Back"));
    du_set_tip(w, _("Back to the previous topic")); w->help = _("Returns to the topic you read before this one."); w->disabled = 1;
    w = du_add(u, DU_TABS, H_TABS, zero, "");
    a->tabs[0].text[0] = _("Contents"); a->tabs[1].text[0] = _("Index"); a->tabs[2].text[0] = _("Search");
    w->items = a->tabs; w->count = 3;
    w = du_add(u, DU_TREE, H_TREE, zero, "");
    w->inactive_selection = 1; w->help = _("Books hold the topics. Click a topic to read it; press Enter or double-click a book to open it.");
    du_add(u,DU_LABEL,H_INDEX_LABEL,zero,_("Type a &keyword:"));
    w = du_add(u, DU_EDIT, H_INDEX_EDIT, zero, "");
    w->help = _("Type the first letters of a word to find it in the index list.");
    w = du_add(u, DU_LISTVIEW, H_INDEX_LIST, zero, "");
    w->view = DU_DETAILS; w->inactive_selection = 1; w->columns[0] = (struct du_column){_("Index"), LIST_W - 28, 0}; w->column_count = 1;
    w->help = _("Select an entry, then click Display to read its topic.");
    du_add(u,DU_LABEL,H_SEARCH_LABEL,zero,_("Type the &words to find:"));
    w = du_add(u, DU_EDIT, H_SEARCH_EDIT, zero, "");
    w->help = _("Type the words to look for. A topic is listed when it contains every word.");
    w = du_add(u, DU_BUTTON, H_SEARCH_GO, zero, _("List &Topics"));
    du_set_tip(w, _("Search all topics")); w->help = _("Lists the topics that contain every word you typed.");
    w = du_add(u, DU_LISTVIEW, H_SEARCH_LIST, zero, "");
    w->view = DU_DETAILS; w->inactive_selection = 1; w->columns[0] = (struct du_column){_("Topics found"), LIST_W - 28, 0}; w->column_count = 1;
    w->help = _("Select a topic, then click Display to read it.");
    du_add(u,DU_BUTTON,H_DISPLAY,zero,_("&Display"));
    w = du_add(u, DU_TEXTAREA, H_TEXT, zero, "");
    w->data = &a->ta;
    w=du_add(u,DU_SCROLLBAR,H_PAGE_SCROLL,zero,""); w->vertical=1; w->hidden=1;
    du_add(u, DU_STATUS, H_STATUS, zero, "");
    du_add(u,DU_LABEL,H_LINK_LABEL,zero,_("Related topics"));
    w=du_add(u,DU_LISTVIEW,H_LINKS,zero,""); w->view=DU_DETAILS; w->columns[0]=(struct du_column){_("Links"),380,0}; w->column_count=1;
    du_set_tip(w, _("Open a related topic")); w->help=_("Select a link and press Enter or double-click to open it. Back returns to the previous topic.");
    const int ids[]={H_WIZ_BACK,H_WIZ_NEXT,H_WIZ_CANCEL,H_WIZ_YES,H_WIZ_NO};
    const char *labels[]={_("< &Back"),_("&Next >"),_("Cancel"),_("&Yes"),_("&No")};
    for (unsigned i=0;i<5;i++) { w=du_add(u,i>=3 ? DU_RADIO : DU_BUTTON,ids[i],zero,labels[i]); w->hidden=1; if (i>=3) w->total=1; }
    index_fill(a);
    help_layout(a);
    contents_rebuild(a);
    help_tab(a, HELP_TAB_CONTENTS);
    help_show_topic(a, 0);
    du_focus(u, H_TREE);
    return 0;
}
void help_detach(struct help_app *a)
{
    a->popup_only=0;
    if (a->ui && a->ui->dialog.id==H_D_POPUP) du_dialog_close(a->ui);
    hf_close(a->document); a->document=NULL;
    du_ta_free(&a->ta);
    free(a->contents); free(a->rows); free(a->index); free(a->index_rows); free(a->index_labels);
    a->contents = NULL; a->rows = NULL; a->index = NULL; a->index_rows = NULL; a->index_labels = NULL;
}

static void copy_selection(struct help_app *a)
{
    size_t lo, hi; du_ta_selection(&a->ta, &lo, &hi);
    if (hi > lo) {
        char *copy = malloc(hi - lo + 1);
        if (copy) { memcpy(copy, a->ta.text + lo, hi - lo); copy[hi - lo] = 0; du_clipboard_set(copy); free(copy); }
    }
}

void help_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct help_app *a = user;
    if (a->topic==-2 && (((e->type==DU_EV_POINTER || e->type==DU_EV_KEY) && e->id==H_TEXT) || (e->type==DU_EV_CHANGE && e->id==H_PAGE_SCROLL))) {
        help_surface_event(a,e); return;
    }
    switch (e->type) {
    case DU_EV_FOCUS:
        if (!e->index && u->dialog.id==H_D_POPUP) du_dialog_close(u);
        break;
    case DU_EV_HELP:
        /* F1 inside Help opens "Using Help" here, not a second window. */
        if (e->index == DU_HELP_F1) { help_show_topic(a, help_topic_find("help")); u->help_consumed = 1; }
        break;
    case DU_EV_SELECT:
        if (e->id == H_TABS) help_tab(a, e->index);
        else if (e->id == H_TREE && e->index >= 0 && (unsigned)e->index < a->row_count) {
            if (a->rows[e->index].topic >= 0) { if (a->topic==-2) (void)help_document_show(a,(unsigned)a->rows[e->index].topic); else help_show_topic(a, a->rows[e->index].topic); }
        } else if (e->id==H_INDEX_LIST || e->id==H_SEARCH_LIST) display_state(a);
        break;
    case DU_EV_OPEN:
        if (e->id==H_INDEX_LIST && e->index>=0 && (unsigned)e->index<a->index_count) {
            if (a->topic==-2) (void)help_document_show(a,a->index[e->index].topic); else help_show_topic(a,(int)a->index[e->index].topic);
        } else if (e->id==H_SEARCH_LIST && e->index>=0 && (unsigned)e->index<a->hit_count) {
            unsigned hit=a->hits[e->index].topic;
            if (a->topic==-2) (void)help_document_show(a,hit); else help_show_topic(a,(int)hit);
            status(a,a->hit_status);
        } else if (e->id==H_LINKS && e->index>=0 && (unsigned)e->index<a->link_count) {
            int error=help_follow(a,a->link_targets[e->index]);
            if (error) du_message(u,H_D_INFO,_("CiukiOS Help"),error==-ENOSYS ? _("This help command or link is not supported.") : _("The requested help topic was not found."),DU_DLG_ICON_WARNING,NULL,0,0,0);
        } else if (e->id == H_TREE && e->index >= 0 && (unsigned)e->index < a->row_count) {
            if (a->rows[e->index].topic < 0 || a->contents[e->index].children) book_toggle(a, (unsigned)e->index);
            else if (a->topic==-2) (void)help_document_show(a,(unsigned)a->rows[e->index].topic);
            else help_show_topic(a, a->rows[e->index].topic);
        }
        break;
    case DU_EV_CHANGE:
        if (e->id==H_WIZ_YES || e->id==H_WIZ_NO) help_wizard_action(a,e->id);
        else if (e->id == H_TREE && e->index >= 0) book_toggle(a, (unsigned)e->index);
        else if (e->id == H_INDEX_EDIT) index_seek(a);
        break;
    case DU_EV_COMMIT:
        if (e->id == H_INDEX_EDIT) {
            struct du_widget *l = du_get(u, H_INDEX_LIST);
            if (l->count && l->active < a->index_count) { if (a->topic==-2) (void)help_document_show(a,a->index[l->active].topic); else help_show_topic(a, (int)a->index[l->active].topic); }
        } else if (e->id == H_SEARCH_EDIT) help_search_run(a);
        break;
    case DU_EV_DIALOG:
        if (e->id == H_D_OPEN && !e->index && e->text && e->text[0]) {
            int error=help_open_argument(a,e->text);
            if (error) du_message(u,H_D_INFO,_("CiukiOS Help"),_("The help file could not be opened."),DU_DLG_ICON_WARNING,NULL,0,0,0);
        }
        break;
    case DU_EV_ACTIVATE:
        if (e->id==H_DISPLAY) {
            int id=du_get(u,H_TABS)->active==HELP_TAB_INDEX ? H_INDEX_LIST : H_SEARCH_LIST;
            struct du_widget *list=du_get(u,id);
            if (list && list->active<list->count) {
                struct du_event open={.type=DU_EV_OPEN,.id=id,.index=(int)list->active};
                help_event(u,&open,a);
            }
        }
        else if (e->id>=H_WIZ_BACK && e->id<=H_WIZ_NO) help_wizard_action(a,e->id);
        else if (e->id == H_M_OPEN) du_file_dialog(u, H_D_OPEN, 0, _("Open"), "/", "", du_posix_lister, NULL);
        else if (e->id == H_M_EXIT) { if (a->quit) a->quit(a->host); }
        else if (e->id == H_M_COPY) copy_selection(a);
        else if (e->id == H_M_SELALL) { du_ta_select_all(&a->ta); du_focus(u, H_TEXT); du_invalidate_widget(u,H_TEXT); }
        else if (e->id == H_M_BACK || e->id == H_BACK) help_back(a);
        else if (e->id == H_M_FORWARD) help_forward(a);
        else if (e->id == H_M_PRINT) {
            const char *title=a->topic>=0 ? help_title((unsigned)a->topic) : a->topic==-2 && a->document ? a->document->pages[a->external_page].title : a->path;
            if (a->printing) a->printing(a->host,title,a->ta.text,a->ta.len);
            else status(a,_("The printing service is unavailable."));
        }
        else if (e->id == H_M_PANE) {
            a->pane_hidden=!a->pane_hidden;
            if (!a->pane_hidden) help_tab(a,(int)du_get(u,H_TABS)->active);
            help_layout(a); back_state(a);
        }
        else if (e->id == H_M_LOCATE) {
            a->pane_hidden=0; help_tab(a,HELP_TAB_CONTENTS); contents_rebuild(a); help_layout(a); du_focus(u,H_TREE); back_state(a);
        }
        else if (e->id == H_M_REFRESH) {
            struct help_location saved=location(a);
            if (a->topic<0 && a->reload_current) {
                int r=a->reload_current(a,&saved);
                if (r) status(a,ciuki_strerror(-r));
                return;
            }
            a->restoring=1;
            if (a->topic>=0) topic_load(a,a->topic);
            else if (a->topic==-2) (void)help_document_part(a,a->external_page,a->external_offset);
            a->restoring=0; location_restore(a,&saved); help_layout(a);
        }
        else if (e->id == H_M_HELP) help_show_topic(a, help_topic_find("help"));
        else if (e->id == H_SEARCH_GO) help_search_run(a);
        else if (e->id == H_M_ABOUT) help_show_topic(a, help_topic_find("about"));   /* fx-aboutui: the shared About window */
        else if (e->id == H_M_COLLECT) { if (a->collect) a->collect(a->host); else help_show_topic(a, help_topic_find("reportproblem")); }
        break;
    default: return;
    }
    du_invalidate_widget(u,H_TEXT);
}
