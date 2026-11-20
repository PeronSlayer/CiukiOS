/* Durable local address book and production widget controller. SPDX-License-Identifier: MIT */
#include "../../../apps/files/people.h"
#include "../../../apps/desktop/profile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

static struct people_book book;
static struct people_contact ann={"Ann Devon","ann@example.test","+1 555 0101","",0};
static struct people_contact bob={"Bob Brown","bob@example.test","555 0102","",0};
static int rename_failure;
int __real_rename(const char *,const char *);
int __wrap_rename(const char *from,const char *to)
{
    if(rename_failure && strstr(to,"/contacts.tsv")) { errno=EIO;return -1; }
    return __real_rename(from,to);
}
static void write_file(const char *path,const void *data,size_t size)
{ FILE *f=fopen(path,"wb");assert(f);assert(fwrite(data,1,size,f)==size);assert(!fclose(f)); }
static void store(const char *directory)
{
    assert(!people_load(directory,&book) && !book.count);
    assert(!people_change(directory,NULL,&ann));assert(!people_change(directory,NULL,&bob));
    assert(!people_load(directory,&book) && book.count==2);
    assert(!strcmp(book.contact[0].email,ann.email) && !strcmp(book.contact[1].phone,bob.phone));
    unsigned hits[PEOPLE_CONTACTS];
    assert(people_search(&book,"dEV",hits)==1 && hits[0]==0);
    assert(people_search(&book,"",hits)==2 && hits[1]==1);
    assert(people_search(&book,"unknown",hits)==0);
    assert(people_search(&book,"example.test",hits)==0); /* name only */
    struct people_contact edited=ann;strcpy(edited.phone,"555 9999");
    assert(!people_change(directory,&ann,&edited));
    assert(people_change(directory,&ann,NULL)<0 && errno==EAGAIN);
    /* A stale window's independent add preserves all existing records. */
    struct people_contact third={"Zoë Example","","","",0};assert(!people_change(directory,NULL,&third));
    assert(!people_load(directory,&book) && book.count==3 && !strcmp(book.contact[0].phone,edited.phone));
    assert(people_search(&book,"Zoë",hits)==1 && hits[0]==2);
    assert(!people_change(directory,&bob,NULL));assert(!people_change(directory,&third,NULL));
    assert(!people_load(directory,&book) && book.count==1);
    struct people_contact invalid=ann;invalid.name[0]=0;
    assert(people_change(directory,NULL,&invalid)<0 && errno==EINVAL);
    invalid=ann;strcpy(invalid.email,"a\nb");assert(people_change(directory,NULL,&invalid)<0 && errno==EINVAL);
    invalid=ann;memset(invalid.phone,'x',sizeof(invalid.phone));assert(people_change(directory,NULL,&invalid)<0 && errno==EINVAL);
    assert(!people_load(directory,&book) && book.count==1);
    char path[300];snprintf(path,sizeof(path),"%s/contacts.tsv",directory);
    struct stat st;assert(!stat(path,&st) && (st.st_mode&0777)==0600);
    assert(!people_change(directory,&edited,NULL));assert(!people_load(directory,&book) && !book.count);
    const char *bad[]={"", "Wrong header\n", "CiukiOS Address Book 1\nAnn\ta\n", "CiukiOS Address Book 1\n\ta\tb\n",
        "CiukiOS Address Book 1\nAnn\ta\tb\tc\n", "CiukiOS Address Book 1\nAnn\ta\tb", "CiukiOS Address Book 1\nAnn\ta\tb\r\n"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        write_file(path,bad[i],strlen(bad[i]));
        assert(people_load(directory,&book)<0 && errno==EINVAL && !book.count);
        assert(people_change(directory,NULL,&ann)<0 && errno==EINVAL); /* never replace corruption */
        assert(!stat(path,&st) && st.st_size==(off_t)strlen(bad[i]));
    }
    /* net7 (NW-9): version 1 files still load; version 2 carries the Windows Address Book fields, kept across edits. */
    write_file(path,"CiukiOS Address Book 1\nAnn\ta\tb\n",sizeof("CiukiOS Address Book 1\nAnn\ta\tb\n")-1);
    assert(!people_load(directory,&book) && book.count==1 && !book.contact[0].extra[0] && !strcmp(book.contact[0].phone,"b"));
    write_file(path,"CiukiOS Address Book 2\nAnn\ta\tb\tfirst=Ann\tnotes=two\\nlines\n",sizeof("CiukiOS Address Book 2\nAnn\ta\tb\tfirst=Ann\tnotes=two\\nlines\n")-1);
    assert(!people_load(directory,&book) && book.count==1 && !strcmp(book.contact[0].extra,"first=Ann\tnotes=two\\nlines"));
    assert(!people_change(directory,NULL,&bob) && !people_load(directory,&book) && book.count==2 && !strcmp(book.contact[0].extra,"first=Ann\tnotes=two\\nlines"));
    { struct people_contact more[3]={bob,ann,ann}; unsigned added,skipped; strcpy(more[2].email,"other@example.test");
      assert(!people_add_many(directory,more,3,&added,&skipped) && added==2 && skipped==1 && !people_load(directory,&book) && book.count==4); }
    const char *bad2[]={"CiukiOS Address Book 2\nAnn\ta\tb\t\n","CiukiOS Address Book 2\nAnn\ta\tb\tx=1\t\ty=2\n","CiukiOS Address Book 2\nAnn\ta\tb\tx=\x01\n"};
    for(unsigned i=0;i<sizeof(bad2)/sizeof(*bad2);i++) { write_file(path,bad2[i],strlen(bad2[i])); assert(people_load(directory,&book)<0 && errno==EINVAL); }
    /* fx-gap61 round 4: version 3 keeps a stable entry id per contact. A version 2 file reads as
     * ids by position; the first write stores them with next=; an edit keeps the id (after.id is
     * ignored); a deleted id is never given again; malformed ids are refused. */
    write_file(path,"CiukiOS Address Book 2\nAnn\ta\tb\nBob\tc\td\n",sizeof("CiukiOS Address Book 2\nAnn\ta\tb\nBob\tc\td\n")-1);
    assert(!people_load(directory,&book) && book.count==2 && book.contact[0].id==1 && book.contact[1].id==2 && book.next_id==3);
    { struct people_contact before=book.contact[0],after=before; strcpy(after.name,"Ann Renamed"); strcpy(after.email,"new@x"); after.id=77;
      assert(!people_change(directory,&before,&after)); }
    assert(!people_load(directory,&book) && book.contact[0].id==1 && !strcmp(book.contact[0].name,"Ann Renamed") && book.next_id==3);
    { struct people_contact stale=book.contact[1]; stale.id=1; assert(people_change(directory,&stale,NULL)<0 && errno==EAGAIN); }   /* same fields, other id */
    assert(!people_change(directory,&book.contact[1],NULL));
    assert(!people_change(directory,NULL,&ann) && !people_load(directory,&book) && book.count==2 && book.contact[1].id==3 && book.next_id==4);
    { FILE *f=fopen(path,"rb");char text[200]={0};assert(f && fread(text,1,sizeof(text)-1,f)>0);fclose(f);
      assert(!strcmp(text,"CiukiOS Address Book 3 next=4\n1\tAnn Renamed\tnew@x\tb\n3\tAnn Devon\tann@example.test\t+1 555 0101\n")); }
    const char *bad3[]={"CiukiOS Address Book 3 next=4\n1\tA\ta\tb\n1\tB\tc\td\n","CiukiOS Address Book 3 next=2\n2\tA\ta\tb\n",
        "CiukiOS Address Book 3 next=4\n01\tA\ta\tb\n","CiukiOS Address Book 3 next=4\nA\ta\tb\n","CiukiOS Address Book 3 next=0\n",
        "CiukiOS Address Book 3 next=4294967297\n","CiukiOS Address Book 3\n"};
    for(unsigned i=0;i<sizeof(bad3)/sizeof(*bad3);i++) { write_file(path,bad3[i],strlen(bad3[i])); assert(people_load(directory,&book)<0 && errno==EINVAL && !book.count); }
    const char nul[]="CiukiOS Address Book 1\nAnn\ta\tb\n\0hidden";
    write_file(path,nul,sizeof(nul)-1);assert(people_load(directory,&book)<0 && errno==EINVAL);
    assert(!unlink(path));
    /* Bounds, including maximum-sized valid fields and full book. */
    struct people_contact maximum;
    memset(&maximum,'x',sizeof(maximum));maximum.name[95]=maximum.email[159]=maximum.phone[63]=maximum.extra[PEOPLE_EXTRA-1]=0;maximum.id=0;  /* any id: an original without one matches by its fields */
    assert(!people_change(directory,NULL,&maximum));
    for(unsigned i=1;i<PEOPLE_CONTACTS;i++) {
        struct people_contact c={0};snprintf(c.name,sizeof(c.name),"Person %u",i);
        assert(!people_change(directory,NULL,&c));
    }
    assert(people_change(directory,NULL,&ann)<0 && errno==ENOSPC);
    assert(!people_load(directory,&book) && book.count==PEOPLE_CONTACTS);
    assert(!strcmp(book.contact[0].email,maximum.email));
    /* A rename failure keeps the target, removes the temporary and lock. */
    rename_failure=1;assert(people_change(directory,&maximum,&ann)<0 && errno==EIO);rename_failure=0;
    assert(!people_load(directory,&book) && book.count==PEOPLE_CONTACTS);
    assert(!unlink(path));
    DIR *d=opendir(directory);assert(d);struct dirent *e;
    while((e=readdir(d)))assert(!strcmp(e->d_name,".") || !strcmp(e->d_name,".."));
    closedir(d);
    /* Separate processes begin from an empty book: both adds must survive. */
    pid_t writers[2];
    for(unsigned i=0;i<2;i++) {
        writers[i]=fork();assert(writers[i]>=0);
        if(!writers[i])_exit(people_change(directory,NULL,i?&ann:&bob)?1:0);
    }
    for(unsigned i=0;i<2;i++) { int status;assert(waitpid(writers[i],&status,0)==writers[i] && WIFEXITED(status) && !WEXITSTATUS(status)); }
    assert(!people_load(directory,&book) && book.count==2);
    assert(!unlink(path));
    puts("PASS Find People store: persistence, fields, name search, stale-window protection, malformed/bounded files, permissions and failure cleanup");
}
static struct du_ui ui;
static struct people_app app;
static uint32_t pixels[600*376];
static void event(int type,int id,int index)
{ struct du_event e={.type=type,.id=id,.index=index};ui.event(&ui,&e,ui.user); }
static void click(int id)
{
    struct du_widget *w=du_get(&ui,id);assert(w);
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=w->box.x+5,.value2=w->box.y+5};du_input(&ui,&e);
    e=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};du_input(&ui,&e);
    e.value=0;du_input(&ui,&e);
}
static void controller(const char *directory)
{
    du_init(&ui,pixels,600,376);people_attach(&app,&ui,directory);
    for(unsigned i=0;i<ui.count;i++)assert(ui.widgets[i].box.x>=0 && ui.widgets[i].box.y>=0 && ui.widgets[i].box.x+ui.widgets[i].box.w<=600 && ui.widgets[i].box.y+ui.widgets[i].box.h<=376);
    assert(app.ready && app.matches==0 && du_get(&ui,PEOPLE_DELETE)->disabled);
    click(PEOPLE_SAVE);assert(strstr(du_get(&ui,PEOPLE_STATUS)->text,"Enter a name"));
    du_set_text(du_get(&ui,PEOPLE_NAME),ann.name);du_set_text(du_get(&ui,PEOPLE_EMAIL),ann.email);du_set_text(du_get(&ui,PEOPLE_PHONE),ann.phone);
    click(PEOPLE_SAVE);assert(app.book.count==1 && app.matches==1);
    du_render(&ui);
    event(DU_EV_SELECT,PEOPLE_LIST,0);assert(app.selected && !strcmp(du_get(&ui,PEOPLE_EMAIL)->text,ann.email));
    du_set_text(du_get(&ui,PEOPLE_PHONE),"123");click(PEOPLE_SAVE);
    assert(!people_load(directory,&book) && !strcmp(book.contact[0].phone,"123"));
    assert(!people_change(directory,NULL,&bob));
    du_set_text(du_get(&ui,PEOPLE_FILTER),"bROW");click(PEOPLE_FIND);
    assert(app.matches==1 && !strcmp(app.items[0].text[0],bob.name));
    event(DU_EV_SELECT,PEOPLE_LIST,0);assert(app.selected);
    assert(!people_change(directory,&bob,NULL));click(PEOPLE_DELETE);
    assert(strstr(du_get(&ui,PEOPLE_STATUS)->text,"another window"));
    click(PEOPLE_FIND);assert(!app.matches && !app.selected);
    du_set_text(du_get(&ui,PEOPLE_FILTER),"");click(PEOPLE_FIND);assert(app.matches==1);
    event(DU_EV_SELECT,PEOPLE_LIST,0);click(PEOPLE_NEW);assert(!app.selected && !du_get(&ui,PEOPLE_NAME)->text[0]);
    event(DU_EV_SELECT,PEOPLE_LIST,0);click(PEOPLE_DELETE);assert(!app.book.count);
    du_init(&ui,pixels,600,376);people_attach(&app,&ui,NULL);assert(!app.ready && du_get(&ui,PEOPLE_SAVE)->disabled);
    assert(strstr(du_get(&ui,PEOPLE_STATUS)->text,"profile"));
    unsetenv("USERPROFILE");char path[256];assert(!profile_data(path,sizeof(path),PEOPLE_DATA,1));
    setenv("USERPROFILE","/Windows/Profiles/../other",1);assert(!profile_data(path,sizeof(path),PEOPLE_DATA,1));unsetenv("USERPROFILE");
    puts("PASS Find People UI: Find Now, results/details, New/Save/Delete, conflict message and missing-profile refusal");
}
int main(int argc,char **argv)
{ setvbuf(stdout,NULL,_IOLBF,0);assert(argc==2);store(argv[1]);controller(argv[1]);return 0; }
