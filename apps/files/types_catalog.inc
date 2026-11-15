/* SPDX-License-Identifier: MIT -- HKCR enumeration on the Files scan worker.
 * The UI owns the published snapshot. Paint and selection never query HKCR. */
struct files_type_name { char extension[64],description[260]; };
struct files_type_catalog { struct files_type_name *names; unsigned count,capacity; int error; };
static void types_free(struct files_type_catalog *t)
{ if (t) { free(t->names); free(t); } }
static int types_order(const void *left,const void *right)
{
    const struct files_type_name *a=left,*b=right;
    int order=strcasecmp(a->description,b->description); return order?order:strcasecmp(a->extension,b->extension);
}
static int types_read(struct files_scan *s)
{
    struct files_type_catalog *t=calloc(1,sizeof(*t)); struct fm_filetype *type=calloc(1,sizeof(*type));
    if (!t || !type) { types_free(t); free(type); return -ENOMEM; }
    s->types=t;
    for (unsigned index=0;!scan_cancelled(s);index++) {
        char name[260]; int e=fm_registry_enum("",index,name,sizeof(name));
        if (e==-ENOENT) break;
        if (e) { t->error=e; break; }
        if (name[0]!='.' || strlen(name)>=sizeof(type->extension)) continue;
        memset(type,0,sizeof(*type)); strcpy(type->extension,name); e=fm_filetype_get(type);
        if (e==-ENOENT) continue;
        if (e) { t->error=e; break; }
        if (t->count==4096) { t->error=-E2BIG; break; }
        if (t->count==t->capacity) {
            unsigned capacity=t->capacity?t->capacity*2:32;
            void *p=realloc(t->names,capacity*sizeof(*t->names));
            if (!p) { t->error=-ENOMEM; break; }
            t->names=p; t->capacity=capacity;
        }
        struct files_type_name *n=&t->names[t->count++];
        snprintf(n->extension,sizeof(n->extension),"%s",name);
        snprintf(n->description,sizeof(n->description),"%s",type->description[0]?type->description:name);
    }
    free(type); if (t->count>1) qsort(t->names,t->count,sizeof(*t->names),types_order);
    return scan_cancelled(s)?-ECANCELED:0;
}
static void types_controls(struct files_app *a)
{
    struct du_dialog *d=&a->ui->dialog;
    struct files_type_catalog *t=a->type_catalog;
    d->items[21].items=a->type_rows; d->items[21].count=t?t->count:0;
    d->items[19].disabled=!t || !t->count;
    if (t && t->error) snprintf(d->items[24].text,sizeof(d->items[24].text),_("Cannot list all registered types: %s"),reason(t->error));
    else du_set_text(&d->items[24],t?_("Select a type to edit its actions and icon."):_("Loading registered file types..."));
    du_invalidate(a->ui,d->box);
}
static void types_publish(struct files_app *a,struct files_scan *s)
{
    struct files_type_catalog *t=s->types; s->types=NULL;
    if (!t) { t=calloc(1,sizeof(*t)); if (t) t->error=s->error; }
    struct du_item *rows=t && t->count?calloc(t->count,sizeof(*rows)):NULL;
    if (t && t->count && !rows) { t->count=0; t->error=-ENOMEM; }
    for (unsigned i=0;t && i<t->count;i++) rows[i].text[0]=t->names[i].description,rows[i].text[1]=t->names[i].extension;
    types_free(a->type_catalog); free(a->type_rows); a->type_catalog=t; a->type_rows=rows;
    if (du_dialog_id(a->ui)==D_INFO && a->property_options) types_controls(a);
    if (du_dialog_id(a->ui)==D_FIND && a->find_page==2) {   /* fx-explorer: Find's Of type list */
        struct du_widget *type=&a->ui->dialog.items[4]; char text[DU_TEXT_MAX]; snprintf(text,sizeof(text),"%s",type->text);
        find_types_build(a); du_combo_set(type,a->find_type_items,a->find_type_count,-1); du_set_text(type,text); du_invalidate(a->ui,type->box);
    }
}

static void types_service(struct files_app *a)
{
    if (!a->types_requested) return;
    struct du_dialog *d=&a->ui->dialog;
    if (du_dialog_id(a->ui)!=D_INFO || !a->property_options || d->items[3].active!=2) { a->types_requested=0; return; }
    if (a->reading || a->loading || a->job_active) return;
    a->types_requested=0;
    int error=scan_submit(a,SCAN_TYPES,NULL,0);
    if (error) {
        snprintf(d->items[24].text,sizeof(d->items[24].text),_("Cannot list all registered types: %s"),reason(error));
        du_invalidate(a->ui,d->box);
    }
}
