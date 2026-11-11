/* SPDX-License-Identifier: MIT */
/* profile_lock.h pulls in <signal.h>; it must precede people.h (abi.h defines ILL_* macros that clash with it). */
#include "../control/profile_lock.h"
#include "people.h"
#include "l10n.h"

#define PEOPLE_HEADER "CiukiOS Address Book 2\n"  /* l10n-ignore */
#define PEOPLE_HEADER_V1 "CiukiOS Address Book 1\n"  /* l10n-ignore */
#define PEOPLE_BYTES (sizeof(PEOPLE_HEADER) + PEOPLE_CONTACTS * (324 + PEOPLE_EXTRA))
static int contact_field(const char *s,size_t capacity,int required)
{
    if(!memchr(s,0,capacity) || (required && !*s))return 0;
    for(const unsigned char *p=(const void *)s;*p;p++)if(*p<32 || *p==127)return 0;
    return 1;
}
/* The WAB fields: "key=value" pairs separated by single tabs, no other controls. */
static int contact_extra(const char *s)
{
    if(!memchr(s,0,PEOPLE_EXTRA))return 0;
    for(const unsigned char *p=(const void *)s;*p;p++) {
        if(*p=='\t') { if(p==(const void *)s || !p[1] || p[1]=='\t')return 0;continue; }
        if(*p<32 || *p==127)return 0;
    }
    return 1;
}
static int contact_valid(const struct people_contact *c)
{ return contact_field(c->name,sizeof(c->name),1) && contact_field(c->email,sizeof(c->email),0) && contact_field(c->phone,sizeof(c->phone),0) && contact_extra(c->extra); }
static int contact_equal(const struct people_contact *a,const struct people_contact *b)
{ return !strcmp(a->name,b->name) && !strcmp(a->email,b->email) && !strcmp(a->phone,b->phone) && !strcmp(a->extra,b->extra); }
static int people_path(char *out,size_t capacity,const char *directory,const char *leaf)
{
    int n=directory && *directory ? snprintf(out,capacity,"%s/%s",directory,leaf) : -1;
    if(n<0 || (size_t)n>=capacity) { errno=n<0?EINVAL:ENAMETOOLONG;return -1; }return 0;
}
int people_load(const char *directory,struct people_book *book)
{
    book->count=0;
    char path[300];if(people_path(path,sizeof(path),directory,"contacts.tsv"))return -1;
    FILE *f=fopen(path,"rb");if(!f)return errno==ENOENT?0:-1;
    char *data=malloc(PEOPLE_BYTES+1);
    if(!data) { fclose(f);errno=ENOMEM;return -1; }
    size_t n=fread(data,1,PEOPLE_BYTES,f);int error=ferror(f)?EIO:0;
    if(n==PEOPLE_BYTES)error=EFBIG;
    if(fclose(f) && !error)error=errno;
    int version=0;
    if(!error && n>=sizeof(PEOPLE_HEADER)-1 && !memchr(data,0,n))
        version=!memcmp(data,PEOPLE_HEADER,sizeof(PEOPLE_HEADER)-1)?2:!memcmp(data,PEOPLE_HEADER_V1,sizeof(PEOPLE_HEADER_V1)-1)?1:0;
    if(!error && !version)error=EINVAL;
    data[n]=0;
    for(char *p=data+sizeof(PEOPLE_HEADER)-1;!error && p<data+n;) {
        char *end=strchr(p,'\n');
        if(!end || book->count==PEOPLE_CONTACTS) { error=end?EFBIG:EINVAL;break; }
        *end=0;char *email=strchr(p,'\t'),*phone=email?strchr(email+1,'\t'):NULL,*extra=NULL;
        if(!email || !phone) { error=EINVAL;break; }
        *email++=0;*phone++=0;
        if(version==2 && (extra=strchr(phone,'\t'))) { *extra++=0;if(!*extra) { error=EINVAL;break; } }
        struct people_contact *c=&book->contact[book->count];
        if(strlen(p)>=sizeof(c->name) || strlen(email)>=sizeof(c->email) || strlen(phone)>=sizeof(c->phone) || (extra && strlen(extra)>=sizeof(c->extra))) { error=EINVAL;break; }
        strcpy(c->name,p);strcpy(c->email,email);strcpy(c->phone,phone);strcpy(c->extra,extra?extra:"");
        if(!contact_valid(c)) { error=EINVAL;break; }
        book->count++;p=end+1;
    }
    free(data);
    if(error) { book->count=0;errno=error;return -1; }return 0;
}
static int people_write(int fd,const char *data,size_t n)
{
    while(n) {
        ssize_t wrote=write(fd,data,n);
        if(wrote<0 && errno==EINTR)continue;
        if(wrote<=0) { if(!wrote)errno=EIO;return -1; }data+=wrote;n-=(size_t)wrote;
    }
    return 0;
}
static int people_save(const char *directory,const struct people_book *book)
{
    char path[300],temporary[320];
    if(people_path(path,sizeof(path),directory,"contacts.tsv") || people_path(temporary,sizeof(temporary),directory,"contacts-XXXXXX"))return -1;
    int fd=mkstemp(temporary);if(fd<0)return -1;
    int error=people_write(fd,PEOPLE_HEADER,sizeof(PEOPLE_HEADER)-1)?errno:0;
    for(unsigned i=0;!error && i<book->count;i++) {
        const struct people_contact *c=&book->contact[i];char line[324+PEOPLE_EXTRA];
        int n=snprintf(line,sizeof(line),c->extra[0]?"%s\t%s\t%s\t%s\n":"%s\t%s\t%s\n",c->name,c->email,c->phone,c->extra);
        if(n<0 || (size_t)n>=sizeof(line))error=EFBIG;
        else if(people_write(fd,line,(size_t)n))error=errno;
    }
    if(!error && fsync(fd))error=errno;
    if(close(fd) && !error)error=errno;
    if(!error && rename(temporary,path))error=errno;
    if(error) { unlink(temporary);errno=error;return -1; }return 0;
}
int people_change(const char *directory,const struct people_contact *before,const struct people_contact *after)
{
    if(!directory || !*directory || (!before && !after) || (before && !contact_valid(before)) || (after && !contact_valid(after))) { errno=EINVAL;return -1; }
    struct people_book *book=malloc(sizeof(*book));if(!book)return -1;
    struct internet_profile_lock lock;
    if(internet_profile_lock(directory,&lock)) { free(book);return -1; }
    int error=people_load(directory,book)?errno:0;
    unsigned at=book->count;
    if(!error && before) {
        unsigned found=0;
        for(unsigned i=0;i<book->count;i++)if(contact_equal(before,&book->contact[i])) { at=i;found++; }
        if(found!=1)error=EAGAIN;
    }
    if(!error && after && !before && book->count==PEOPLE_CONTACTS)error=ENOSPC;
    if(!error) {
        if(after) { book->contact[at]=*after;if(!before)book->count++; }
        else { memmove(book->contact+at,book->contact+at+1,(book->count-at-1)*sizeof(book->contact[0]));book->count--; }
        if(people_save(directory,book))error=errno;
    }
    internet_profile_unlock(&lock);free(book);
    if(error) { errno=error;return -1; }return 0;
}
int people_add_many(const char *directory,const struct people_contact *list,unsigned count,unsigned *added,unsigned *skipped)
{
    *added=*skipped=0;
    if(!directory || !*directory) { errno=EINVAL;return -1; }
    struct people_book *book=malloc(sizeof(*book));if(!book)return -1;
    struct internet_profile_lock lock;
    if(internet_profile_lock(directory,&lock)) { free(book);return -1; }
    int error=people_load(directory,book)?errno:0;
    for(unsigned i=0;!error && i<count;i++) {
        int duplicate=!contact_valid(&list[i]);
        for(unsigned j=0;!duplicate && j<book->count;j++)
            duplicate=!strcmp(book->contact[j].name,list[i].name) && !strcmp(book->contact[j].email,list[i].email);
        if(duplicate || book->count==PEOPLE_CONTACTS) { ++*skipped;continue; }
        book->contact[book->count++]=list[i];++*added;
    }
    if(!error && *added && people_save(directory,book))error=errno;
    if(error)*added=0;
    internet_profile_unlock(&lock);free(book);
    if(error) { errno=error;return -1; }return 0;
}
static unsigned people_lower(unsigned c) { return c>='A' && c<='Z'?c+32:c; }
static int people_match(const char *name,const char *query)
{
    if(!*query)return 1;
    for(;*name;name++) {
        const unsigned char *p=(const void *)name,*q=(const void *)query;
        while(*p && *q && people_lower(*p)==people_lower(*q)) { p++;q++; }
        if(!*q)return 1;
    }
    return 0;
}
unsigned people_search(const struct people_book *book,const char *query,unsigned indices[PEOPLE_CONTACTS])
{
    unsigned n=0;
    for(unsigned i=0;i<book->count && i<PEOPLE_CONTACTS;i++)if(people_match(book->contact[i].name,query))indices[n++]=i;
    return n;
}
static void people_status(struct people_app *a,const char *text)
{ du_set_text(du_get(a->ui,PEOPLE_STATUS),text);a->ui->dirty=1; }
static void people_new(struct people_app *a)
{
    a->selected=0;
    du_set_text(du_get(a->ui,PEOPLE_NAME),"");du_set_text(du_get(a->ui,PEOPLE_EMAIL),"");du_set_text(du_get(a->ui,PEOPLE_PHONE),"");
    du_get(a->ui,PEOPLE_DELETE)->disabled=1;
}
static void people_results(struct people_app *a)
{
    a->matches=people_search(&a->book,du_get(a->ui,PEOPLE_FILTER)->text,a->indices);
    for(unsigned i=0;i<a->matches;i++) {
        struct people_contact *c=&a->book.contact[a->indices[i]];
        a->items[i]=(struct du_item){.text={c->name,c->email,c->phone}};
    }
    struct du_widget *list=du_get(a->ui,PEOPLE_LIST);list->items=a->items;list->count=a->matches;list->active=0;list->scroll=0;
    char status[96];snprintf(status,sizeof(status),P_("%u contact found.","%u contacts found.",a->matches),a->matches);
    people_new(a);people_status(a,status);
}
static void people_reload(struct people_app *a)
{
    a->ready=a->directory[0] && !people_load(a->directory,&a->book);
    people_results(a);
    du_get(a->ui,PEOPLE_SAVE)->disabled=!a->ready;du_get(a->ui,PEOPLE_NEW)->disabled=!a->ready;
    if(!a->ready)people_status(a,a->directory[0]?_("Address book could not be read. Check the file and try Find Now again."):_("A signed-in user profile is required for the address book."));
}
static void people_event(struct du_ui *ui,const struct du_event *e,void *ctx)
{
    (void)ui;struct people_app *a=ctx;
    if(e->type==DU_EV_SELECT && e->id==PEOPLE_LIST && (unsigned)e->index<a->matches) {
        a->original=a->book.contact[a->indices[e->index]];a->selected=1;
        du_set_text(du_get(a->ui,PEOPLE_NAME),a->original.name);
        du_set_text(du_get(a->ui,PEOPLE_EMAIL),a->original.email);
        du_set_text(du_get(a->ui,PEOPLE_PHONE),a->original.phone);
        du_get(a->ui,PEOPLE_DELETE)->disabled=!a->ready;a->ui->dirty=1;return;
    }
    if(e->type!=DU_EV_ACTIVATE)return;
    if(e->id==PEOPLE_FIND) { people_reload(a);return; }
    if(!a->ready)return;
    if(e->id==PEOPLE_NEW) { people_new(a);du_focus(a->ui,PEOPLE_NAME);a->ui->dirty=1;return; }
    if(e->id!=PEOPLE_SAVE && e->id!=PEOPLE_DELETE)return;
    if(e->id==PEOPLE_DELETE && !a->selected)return;
    struct people_contact c={0};
    const char *name=du_get(a->ui,PEOPLE_NAME)->text,*email=du_get(a->ui,PEOPLE_EMAIL)->text,*phone=du_get(a->ui,PEOPLE_PHONE)->text;
    if(e->id==PEOPLE_SAVE && (strlen(name)>=sizeof(c.name) || strlen(email)>=sizeof(c.email) || strlen(phone)>=sizeof(c.phone))) {
        people_status(a,_("Contact is too long (name 95, e-mail 159, phone 63 bytes)."));return;
    }
    if(e->id==PEOPLE_SAVE) { if(a->selected)c=a->original; /* keep the WAB fields of an edited contact */
        strcpy(c.name,name);strcpy(c.email,email);strcpy(c.phone,phone); }
    if(people_change(a->directory,a->selected?&a->original:NULL,e->id==PEOPLE_SAVE?&c:NULL)) {
        people_status(a,errno==EAGAIN?_("Contact changed in another window. Click Find Now and select it again."):errno==EINVAL?_("Enter a name and single-line contact details."):errno==ENOSPC?_("The address book is full (1024 contacts)."):_("Contact could not be saved. Your stored contacts have been kept."));return;
    }
    people_reload(a);
    du_focus(ui,PEOPLE_FILTER);
}
void people_attach(struct people_app *a,struct du_ui *ui,const char *directory)
{
    memset(a,0,sizeof(*a));a->ui=ui;
    if(directory && strlen(directory)<sizeof(a->directory))strcpy(a->directory,directory);
    ui->event=people_event;ui->user=a;
    du_add(ui,DU_LABEL,1800,(struct du_rect){16,12,400,18},_("Find people in your local address book by name:"));
    du_add(ui,DU_EDIT,PEOPLE_FILTER,(struct du_rect){16,36,430,24},"");
    du_add(ui,DU_BUTTON,PEOPLE_FIND,(struct du_rect){460,36,124,24},_("Find Now"))->def=1;
    struct du_widget *list=du_add(ui,DU_LISTVIEW,PEOPLE_LIST,(struct du_rect){16,72,568,112},"");
    list->view=DU_DETAILS;list->column_count=3;
    list->columns[0]=(struct du_column){_("Name"),170,0};list->columns[1]=(struct du_column){"E-mail",240,0};list->columns[2]=(struct du_column){_("Phone"),140,0};
    const char *labels[]={_("Name"),"E-mail",_("Phone")};
    for(unsigned i=0;i<3;i++) {
        du_add(ui,DU_LABEL,1801+(int)i,(struct du_rect){16,198+(int)i*32,64,20},labels[i]);
        du_add(ui,DU_EDIT,PEOPLE_NAME+(int)i,(struct du_rect){84,194+(int)i*32,500,24},"");
    }
    du_add(ui,DU_BUTTON,PEOPLE_NEW,(struct du_rect){16,294,100,26},_("New"));
    du_add(ui,DU_BUTTON,PEOPLE_SAVE,(struct du_rect){128,294,100,26},_("Save"));
    du_add(ui,DU_BUTTON,PEOPLE_DELETE,(struct du_rect){240,294,100,26},_("Delete"));
    du_add(ui,DU_LABEL,PEOPLE_STATUS,(struct du_rect){16,332,568,40},"");
    people_reload(a);
    du_focus(ui,PEOPLE_FILTER);
}
