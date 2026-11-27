/* fx-accreg: replay acceptance Tab/type/Remove on the real property page. MIT
 * fx-uninst32: every acc-uninstall-* case, with the text it types and the entry its rm-selected step waits for, both
 * read from tests/suites/acc-t23.json by tests/host/test_accreg.py (ACC_CASES), on the list of the failed run
 * f1f8ec03 (image 97a4e40b2c9a5805): "Ciuki Installer Fixture" and "CiukiGram Messaging" share the typed prefix
 * and nothing is selected when the first letter arrives. */
#include "control.h"
#include "acc_test.h"
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char record[256];
static unsigned records;
#if !defined(ACC_CASES) || !defined(ACC_TABS)
#error "built by tests/host/test_accreg.py, which reads ACC_TABS and ACC_CASES from tests/suites/acc-t23.json"
#endif
/* {case id, typed text, kind and name of the awaited selection record}: the suite's stimulus, not a copy of it. */
static const struct acc_case { const char *id,*typed,*kind,*name; } cases[]={ACC_CASES};
/* The list of run f1f8ec03 ([control] program index=0..6) plus the title the DOS cases install, in the order
 * apps/control/programs.c gives them (strcasecmp on the name). */
static const struct { int kind; const char *name,*key; } listed[]={
    {DESK_PROGRAM_WIN32,"Ciuki Installer Fixture","CiukiInstallerFixture"},
    {DESK_PROGRAM_NATIVE,"CiukiGram Messaging","native/ciukigram"},
    {DESK_PROGRAM_DOSC,"CIUKTEST (MS-DOS program)","dos/ciuktest"},
    {DESK_PROGRAM_GAME,"DOOM (shareware)","game/doom"},
    {DESK_PROGRAM_GAME,"Duke Nukem 3D (shareware)","game/duke3d"},
    {DESK_PROGRAM_GAME,"Quake (shareware)","game/quake"},
    {DESK_PROGRAM_GAME,"Warcraft II (demo)","game/war2"},
    {DESK_PROGRAM_GAME,"Wolfenstein 3D (shareware)","game/wolf3d"},
};
#define LISTED (sizeof(listed)/sizeof(*listed))
static int inventory(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;assert(cap>=LISTED);
    for(unsigned i=0;i<LISTED;i++) {
        if(i)assert(strcasecmp(listed[i-1].name,listed[i].name)<0);
        out[i]=(struct desk_uninstall_entry){.kind=listed[i].kind};
        snprintf(out[i].name,sizeof(out[i].name),"%s",listed[i].name);
        snprintf(out[i].key,sizeof(out[i].key),"%s",listed[i].key);
    }
    return (int)LISTED;
}
static void log_line(void *ctx,const char *line) { (void)ctx;snprintf(record,sizeof(record),"%s",line);records++; }
static int remove_program(void *ctx,const struct desk_uninstall_entry *entry)
{ (void)ctx;(void)entry;assert(!"Remove must still require confirmation");return 0; }
/* Set 1 make codes of the US layout, as the runner's QMP send-key gives them. */
static unsigned scancode(char c)
{
    static const char row1[]="qwertyuiop",row2[]="asdfghjkl",row3[]="zxcvbnm";
    const char *at;
    if(c==' ')return DU_KEY_SPACE;
    if(c && (at=strchr(row1,c)))return 0x10u+(unsigned)(at-row1);
    if(c && (at=strchr(row2,c)))return 0x1eu+(unsigned)(at-row2);
    if(c && (at=strchr(row3,c)))return 0x2cu+(unsigned)(at-row3);
    fprintf(stderr,"no key for '%c' in the suite's text\n",c);abort();
}
/* One case on a newly opened page. gap_ns is the time between two keys: the runner types well inside the list's
 * one-second run (five keys in 740 ms of guest time in run f1f8ec03). */
static void replay(const struct acc_case *c,uint64_t gap_ns)
{
    memset(&app,0,sizeof(app));memset(&ui,0,sizeof(ui));record[0]=0;records=0;
    app.host=(struct cp_host){.uninstall_list=inventory,.program_remove=remove_program,.log=log_line};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;ui.now=5000000000ull;
    assert(!cp_attach(&app,&ui,CP_UNINSTALL));
    assert(app.uninstall_count==LISTED);
    /* What the case finds: no entry selected in the list (Windows 98 opens Install/Uninstall the same way). */
    assert(!du_get(&ui,982)->selection_active);
    /* ACC_TABS is read from the suite, not a second copy of its stimulus. */
    for(unsigned i=0;i<ACC_TABS;i++)at_tap(&ui,DU_KEY_TAB);
    assert(du_focused(&ui)==982 && !records);
    for(const char *p=c->typed;*p;p++) { ui.now+=gap_ns;at_tap(&ui,(int)scancode(*p)); }
    unsigned want=0;while(want<LISTED && strcmp(listed[want].name,c->name))want++;
    assert(want<LISTED);
    char expected[256];
    snprintf(expected,sizeof(expected),"[control] programs select index=%u kind=%s removable=1 name=%s\n",want,c->kind,c->name);
    if(app.uninstall_selected!=want || strcmp(record,expected)) {
        fprintf(stderr,"%s: typing \"%s\" selected index %u (%s); last record: %sexpected: %s",c->id,c->typed,
                app.uninstall_selected,app.uninstall[app.uninstall_selected].name,record[0] ? record : "(none)\n",expected);
        abort();
    }
    const struct du_widget *list=du_get(&ui,982);
    assert(list->active==want && list->selection_active);   /* the highlighted row is the entry Remove acts on */
    at_tap(&ui,DU_KEY_TAB);assert(du_focused(&ui)==983 && !du_get(&ui,983)->disabled);
    at_tap(&ui,DU_KEY_ENTER);assert(du_dialog_id(&ui)==987 && strstr(ui.dialog.text,c->name));
    at_tap(&ui,DU_KEY_ESC);assert(!du_dialog_id(&ui));
    cp_detach(&app);du_release(&ui);
}
int main(void)
{
    unsigned win32=0;
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        replay(&cases[i],150000000ull);
        replay(&cases[i],0);   /* the keys of one input burst */
        if(!strcmp(cases[i].id,"acc-uninstall-win32"))win32++;
        printf("PASS %s: typing \"%s\" selects %s\n",cases[i].id,cases[i].typed,cases[i].name);
    }
    assert(win32==1);
    puts("PASS acceptance keyboard selects the intended program and reaches Remove confirmation");
}
