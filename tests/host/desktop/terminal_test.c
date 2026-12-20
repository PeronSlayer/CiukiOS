/* SPDX-License-Identifier: MIT */
#include "../../../apps/terminal/terminal.h"
#include "fake_vfs.h"
#include "acc_test.h"
#include "../../../apps/libdeskui/keymap.h"
#include <errno.h>
static struct terminal app;
static struct du_ui ui;
static uint32_t pixels[TERM_WIDTH*TERM_HEIGHT], resized[800*600];
static void selection_frame(const char *name)
{
    const char *prefix=getenv("CIUKI_TERMINAL_SELECTION"); if(!prefix)return;
    char path[1200]; snprintf(path,sizeof(path),"%s-%s.xrgb",prefix,name); du_render(&ui);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(pixels,4,TERM_WIDTH*TERM_HEIGHT,f)==TERM_WIDTH*TERM_HEIGHT && !fclose(f));
}
static unsigned disktool_calls;
static int disktool(void *ctx,int n,char **a)
{ (void)ctx; assert(n>=1 && (fm_same_path(a[0],"BACKUP") || fm_same_path(a[0],"RESTORE") || fm_same_path(a[0],"FDISK"))); disktool_calls++; return 0; }
static int device_error, cancel_after, pumps, launches, kills, powers, exits;
static char launched[64], argument[FM_PATH];
static uint32_t killed, powered;
static struct ciuki_mixer_master master={.version=1,.size=32,.left=65,.right=60};
static int net(void *ctx,struct ciuki_net_state *s)
{ (void)ctx; if(device_error)return device_error; s->present=1; strcpy(s->driver,"rtl8139"); s->mac[0]=0x52; s->mac[5]=0xab; s->link=CIUKI_NET_LINK_UP; s->state=CIUKI_NET_RUNNING; strcpy(s->reason,"carrier"); return 0; }
static int mixer(void *ctx,struct ciuki_mixer_master *s) { (void)ctx; if(device_error)return device_error; *s=master; return 0; }
static int volume(void *ctx,uint32_t l,uint32_t r,uint32_t mute) { (void)ctx; master.left=l; master.right=r; master.mute=mute; return 0; }
static int processes(void *ctx,void *buffer,unsigned size)
{
    (void)ctx; assert(size>=144); if(device_error)return device_error;
    struct ciuki_proc_system s={.version=1,.size=64,.records=1,.processes=1,.usable_pages=32768,.free_pages=22000,.kheap_pages=12,.kheap_bytes=23000};
    struct ciuki_proc_record r={.version=1,.size=80,.pid=42,.ppid=2,.state=CIUKI_PROC_LIVE,.resident_pages=77}; strcpy(r.name,"ciuknote");
    memcpy(buffer,&s,sizeof(s)); memcpy((char *)buffer+sizeof(s),&r,sizeof(r)); return 1;
}
static int display(void *ctx,struct ciuki_display_info *s)
{ (void)ctx; if(device_error)return device_error; s->width=1024; s->height=768; s->bpp=32; s->mode_count=1;
  s->modes[0]=(struct ciuki_display_mode){.id=0x118,.width=1024,.height=768,.bpp=32,.current=1}; return 0; }
static int launch(void *ctx,const char *p,const char *a) { (void)ctx; launches++; snprintf(launched,sizeof(launched),"%s",p); snprintf(argument,sizeof(argument),"%s",a ? a : ""); return 0; }
static int native_run(struct terminal *t,int n,char **a)
{ assert(n==2 && !strcmp(a[0],"sample") && !strcmp(a[1],"two words"));term_write(t,"native child output\n");return 7; }
static int native_registry(struct terminal *t,int n,char **a)
{ assert(n==6 && !strcmp(a[1],"ADD") && !strcmp(a[4],"STRING") && !strcmp(a[5],"hello world"));term_write(t,"registry request\n");return 0; }
static int network_command(struct terminal *t,int n,char **a)
{ assert(n==2);if(!strcmp(a[0],"PING")) { assert(!strcmp(a[1],"127.0.0.1"));term_write(t,"raw ICMP provider\n"); }
  else { assert((!strcmp(a[0],"POP3")||!strcmp(a[0],"SMTP")||!strcmp(a[0],"NEWS"))&&!strcmp(a[1],"peer"));term_write(t,"mail/news provider\n"); }return 0; }
static int kill(void *ctx,uint32_t pid) { (void)ctx; kills++; killed=pid; return pid==1 ? -EPERM : 0; }
static int power(void *ctx,unsigned action) { (void)ctx; powers++; powered=action; return 0; }
static time_t now(void *ctx) { (void)ctx; return 1791892800; }
static void quit(void *ctx) { (void)ctx; exits++; }
static unsigned pause_turns, pause_action, pause_check;
static unsigned pause_resume_key=DU_KEY_F2, pause_resume_modifier, help_calls;
static int help_open(struct du_ui *u,const char *topic,void *ctx)
{ (void)u; (void)ctx; assert(!strcmp(topic,"terminal")); help_calls++; return 0; }
static int output_has(const char *s);
static void pump(void *ctx)
{
    (void)ctx;
    if(cancel_after && ++pumps==cancel_after)at_chord(&ui,DU_KEY_LCTRL,0x2e);
    if(app.foreground==TERM_FOREGROUND_PAUSE) {
        if(pause_check) {
            assert(fake_lookup("/Documents/s_after.txt")<0);
            assert(app.capture ? strstr(app.capture,"Press any key to continue")!=NULL : output_has("Press any key to continue"));
        }
        assert(app.busy);
        if(pause_turns++<3) {
            at_key(&ui,DU_KEY_LSHIFT,1); at_key(&ui,DU_KEY_LSHIFT,0);
            at_chord(&ui,DU_KEY_LCTRL,DU_KEY_LALT);
            at_key(&ui,DU_KEY_CAPS,1); at_key(&ui,DU_KEY_CAPS,0);
            at_tap(&ui,DU_KEY_CAPS); /* Leave the initial lock state intact. */
            at_tap(&ui,CIUKI_KEY_NUMLOCK); at_tap(&ui,CIUKI_KEY_SCROLLLOCK);
            at_tap(&ui,0x15b); at_tap(&ui,0x15c);
            at_key(&ui,DU_KEY_F2,0); /* A key release is not a resume key. */
            du_window_focus(&ui,0); du_window_focus(&ui,1);
            du_resize(&ui,resized,800,600); du_render(&ui);
            du_resize(&ui,pixels,TERM_WIDTH,TERM_HEIGHT);
            assert(!app.pause_key);
        } else if(pause_action==1)at_chord(&ui,DU_KEY_LCTRL,0x2e);
        else if(pause_action==2)app.quit=1;
        else {
            if(pause_resume_modifier)at_chord(&ui,pause_resume_modifier,pause_resume_key);
            else at_tap(&ui,pause_resume_key);
            assert(app.pause_key); /* Fail promptly if the toolkit consumed the key. */
        }
    }
}
/* G27 fakes: attribute bits on the fake nodes, volume labels and drive space. */
static char labels[26][TERM_LABEL]={"","","CIUKI"}; static int label_sets;
static int attributes(void *ctx,const char *path,uint32_t value)
{ (void)ctx; int n=fake_lookup(path); if(n<0)return -ENOENT; fake_nodes[n].meta.attributes=value; return 0; }
/* fx-ntfswrite round 3: COMPACT's compression call on the fake nodes (a
 * compressed file stores a quarter of its bytes; "locked" refuses). */
static int compressions;
static int compression(void *ctx,const char *path,int on,int force)
{
    (void)ctx; (void)force; int n=fake_lookup(path); if(n<0)return -ENOENT;
    if(strstr(path,"locked"))return -EOPNOTSUPP;
    struct fm_meta *m=&fake_nodes[n].meta; compressions++;
    m->attributes=on ? m->attributes|CIUKI_ATTR_COMPRESSED : m->attributes&~CIUKI_ATTR_COMPRESSED;
    m->allocated=on ? m->size/4 : m->size; m->allocated_known=1; return 0;
}
static int label_get(void *ctx,unsigned drive,char out[TERM_LABEL]) { (void)ctx; if(drive>=26)return -EINVAL; strcpy(out,labels[drive]); return 0; }
static int label_set(void *ctx,unsigned drive,const char *label) { (void)ctx; if(drive>=26)return -EINVAL; strcpy(labels[drive],label); label_sets++; return 0; }
static int space(void *ctx,unsigned drive,uint64_t *total,uint64_t *free_bytes) { (void)ctx; if(drive>=26)return -EINVAL; *total=1000000; *free_bytes=400000; return 0; }
static void file(const char *path,const char *s)
{ int n=fake_file(path,(unsigned)strlen(s),0); memcpy(fake_nodes[n].data,s,strlen(s)); }
static void command(const char *s,int expected,const char *part)
{
    int error; char *out=term_capture(&app,s,&error);
    if(error!=expected || !out || (part && !strstr(out,part))) { fprintf(stderr,"command [%s]: error=%d expected=%d output=[%s]\n",s,error,expected,out ? out : "NULL"); abort(); }
    free(out); fake_assert_clean();
}
static void submit(const char *s) { assert(strlen(s)<sizeof(app.input)); strcpy(app.input,s); app.cursor=strlen(s); at_tap(&ui,DU_KEY_ENTER); }
static int output_has(const char *s)
{ for(unsigned i=0;i<app.count;i++)if(strstr(app.lines[(app.first+i)%TERM_SCROLLBACK],s))return 1; return strstr(app.pending,s)!=NULL; }
/* The output of one command line exactly as the grid receives it. */
static char *run(const char *line,int expected)
{
    int error; char *out=term_capture(&app,line,&error);
    if(error!=expected || !out) { fprintf(stderr,"run [%s]: error=%d expected=%d output=[%s]\n",line,error,expected,out ? out : "NULL"); abort(); }
    fake_assert_clean(); return out;
}
static void exact(const char *line,int expected,const char *want)
{
    char *out=run(line,expected);
    if(strcmp(out,want)) { fprintf(stderr,"exact [%s]: got [%s] want [%s]\n",line,out,want); abort(); }
    free(out);
}
static void contains(const char *line,int expected,const char *part,int present)
{
    char *out=run(line,expected);
    if((strstr(out,part)!=NULL)!=present) { fprintf(stderr,"contains [%s]: [%s] %s [%s]\n",line,part,present ? "missing from" : "found in",out); abort(); }
    free(out);
}
static const char *contents(const char *path)
{ static char buffer[4096]; int n=fake_lookup(path); assert(n>=0); size_t size=(size_t)fake_nodes[n].meta.size; assert(size<sizeof(buffer)); memcpy(buffer,fake_nodes[n].data,size); buffer[size]=0; return buffer; }
static void scripting(void)
{
    command("CD /Documents",0,NULL);
    /* Environment: SET, %VAR%, unknown names, deletion. */
    exact("SET GREETING=hello world",0,""); exact("ECHO %GREETING%",0,"hello world\n"); exact("echo %greeting%!",0,"hello world!\n");
    contains("SET",0,"GREETING=hello world",1); exact("SET GREETING",0,"GREETING=hello world\n");
    exact("ECHO %NOPE%",0,"%NOPE%\n"); command("SET NOPE",-ENOENT,"not defined");
    exact("SET GREETING=",0,""); exact("ECHO %GREETING%",0,"%GREETING%\n"); exact("ECHO 100%",0,"100%\n");
    exact("SET A=1",0,""); exact("SET B=%A%2",0,""); exact("ECHO %B% %ERRORLEVEL%",0,"12 0\n");
    /* Redirection. */
    exact("ECHO one > s_out.txt",0,""); assert(!strcmp(contents("/Documents/s_out.txt"),"one\n"));
    exact("ECHO two >> s_out.txt",0,""); assert(!strcmp(contents("/Documents/s_out.txt"),"one\ntwo\n"));
    exact("ECHO three > s_out.txt",0,""); assert(!strcmp(contents("/Documents/s_out.txt"),"three\n"));
    exact("ECHO more>>s_out.txt",0,""); assert(!strcmp(contents("/Documents/s_out.txt"),"three\nmore\n"));
    exact("ECHO \"a > b\"",0,"a > b\n");
    exact("TYPE < s_out.txt",0,"three\nmore\n"); exact("ECHO ignored < s_out.txt",0,"ignored\n");
    exact("ECHO x > sub\\s_deep.txt",0,""); assert(!strcmp(contents("/Documents/sub/s_deep.txt"),"x\n"));
    command("ECHO bad > ",-EINVAL,"Syntax error"); command("TYPE < missing.txt",-ENOENT,"missing.txt: No such file");
    command("ECHO x > sub",-EISDIR,"Is a directory");
    { int n=fake_lookup("/Documents/s_out.txt"); assert(n>=0); }
    /* Pipes and the filters. */
    file("/Documents/s_list.txt","pear\napple\nfig\nbanana\n");
    exact("TYPE s_list.txt | SORT",0,"apple\nbanana\nfig\npear\n"); exact("TYPE s_list.txt | SORT /R",0,"pear\nfig\nbanana\napple\n");
    exact("TYPE s_list.txt | FIND \"an\"",0,"banana\n"); exact("FIND /C \"a\" s_list.txt",0,"3\n");
    exact("FIND /V /I \"A\" s_list.txt",0,"fig\n"); exact("TYPE s_list.txt | SORT | FIND /N \"fig\"",0,"[3]fig\n");
    exact("SORT < s_list.txt",0,"apple\nbanana\nfig\npear\n"); exact("SORT s_list.txt",0,"apple\nbanana\nfig\npear\n");
    exact("TYPE s_list.txt | SORT > s_sorted.txt",0,""); assert(!strcmp(contents("/Documents/s_sorted.txt"),"apple\nbanana\nfig\npear\n"));
    exact("TYPE s_list.txt | MORE",0,"pear\napple\nfig\nbanana\n"); exact("MORE s_list.txt",0,"pear\napple\nfig\nbanana\n");
    exact("ECHO a b c | FIND \"b\"",0,"a b c\n"); exact("ECHO one | ECHO two",0,"two\n");
    contains("DIR | FIND \"s_list\"",0,"s_list.txt",1); contains("DIR | FIND \"s_list\"",0,"s_sorted",0);
    command("FIND \"x\"",-EINVAL,"no input"); command("SORT",-EINVAL,"no input"); command("FIND",-EINVAL,"missing");
    command("FIND /Q \"x\" s_list.txt",-EINVAL,NULL); command("TYPE nothing | SORT",0,"No such file");   /* the failing first stage's message becomes data */
    exact("ECHO \"a|b\"",0,"a|b\n");
    /* Batch files. */
    file("/Documents/s_b.bat","ECHO called %1\r\nEXIT /B 3\r\nECHO never\r\n");
    file("/Documents/s_a.bat","@ECHO OFF\r\nREM a comment\r\n:: another\r\nSET X=%1\r\nIF \"%X%\"==\"go\" GOTO yes\r\nECHO no\r\nGOTO end\r\n:yes\r\n"
         "ECHO going %1 %2 [%*]\r\nFOR %%f IN (alpha beta) DO ECHO item %%f\r\nIF EXIST s_list.txt ECHO exists\r\nIF NOT EXIST nothing.txt ECHO missing\r\n"
         "IF EXIST s_*.txt ECHO globbed\r\nCALL s_b.bat from_a\r\nIF ERRORLEVEL 3 ECHO level3\r\nIF ERRORLEVEL 4 ECHO level4\r\nIF NOT ERRORLEVEL 4 ECHO below4\r\n"
         "ECHO 100%%\r\n:end\r\nECHO done\r\n");
    exact("s_a go two",0,"going go two [go two]\nitem alpha\nitem beta\nexists\nmissing\nglobbed\ncalled from_a\nlevel3\nbelow4\n100%\ndone\n");
    exact("s_a.bat stop",0,"no\ndone\n"); exact("s_a",0,"no\ndone\n"); exact("CALL s_a go",0,"going go [go]\nitem alpha\nitem beta\nexists\nmissing\nglobbed\ncalled from_a\nlevel3\nbelow4\n100%\ndone\n");
    exact("ECHO %ERRORLEVEL%",0,"0\n");
    char *out=run("s_a go",0); free(out);
    file("/Documents/s_c.bat","ECHO hi\r\nECHO OFF\r\nECHO quiet\r\nECHO ON\r\n@ECHO shown\r\nECHO %0\r\n");
    exact("s_c",0,"C:\\Documents>ECHO hi\nhi\nC:\\Documents>ECHO OFF\nquiet\nshown\nC:\\Documents>ECHO C:\\Documents\\s_c.bat\nC:\\Documents\\s_c.bat\n");
    file("/Documents/s_shift.bat","@ECHO OFF\r\nECHO %1 %2\r\nSHIFT\r\nECHO %1 %2\r\nSHIFT\r\nECHO [%1] %*\r\n");
    exact("s_shift a b c d",0,"a b\nb c\n[c] c d\n");
    file("/Documents/s_for.bat","@ECHO OFF\r\nFOR %%a IN (*.bat) DO IF %%a==s_b.bat ECHO found %%a\r\nFOR %%x IN (1 2 3) DO ECHO n%%x\r\nFOR %%y IN (nothing*.zzz) DO ECHO none\r\n");
    exact("s_for",0,"found s_b.bat\nn1\nn2\nn3\n");
    file("/Documents/s_redir.bat","@ECHO OFF\r\nECHO from batch > s_made.txt\r\nTYPE s_made.txt | FIND \"batch\"\r\nPAUSE\r\n");
    exact("s_redir",0,"from batch\nPress any key to continue . . .\n"); assert(!strcmp(contents("/Documents/s_made.txt"),"from batch\n"));
    assert(pause_turns==4 && !app.foreground && !app.busy && !ui.key_wait);
    file("/Documents/s_pause.bat","@ECHO OFF\nPAUSE\nECHO after > s_after.txt\n");
    pause_check=1; pause_turns=0;
    exact("s_pause",0,"Press any key to continue . . .\n");
    assert(pause_turns==4 && !strcmp(contents("/Documents/s_after.txt"),"after\n"));
    assert(!app.host.fs.unlink(app.host.fs.ctx,"/Documents/s_after.txt"));
    pause_action=1; pause_turns=0;
    contains("s_pause",-EINTR,"Press any key",1);
    assert(pause_turns==4 && app.interrupted && !app.foreground && !app.busy && !ui.key_wait); app.interrupted=0;
    pause_action=2; pause_turns=0;
    contains("s_pause",-EINTR,"Press any key",1);
    assert(app.quit && !app.foreground && !app.busy && !ui.key_wait); app.quit=0;
    pause_action=pause_check=0; pause_turns=0;
    exact("PAUSE",0,"Press any key to continue . . .\n");
    assert(pause_turns==4);
    pause_check=1;pause_turns=0;submit("s_pause");
    assert(pause_turns==4 && !app.busy && !strcmp(contents("/Documents/s_after.txt"),"after\n"));
    pause_check=0;fake_assert_clean();
    puts("terminal pause: PASS visible prompt, blocked batch side effect, modifier/focus/resize events, resume key, Ctrl+C and close");
    file("/Documents/s_loop.bat","@ECHO OFF\r\n:again\r\nGOTO again\r\n");
    contains("s_loop",-EIO,"ran too long",1);
    file("/Documents/s_rec.bat","@ECHO OFF\r\nCALL s_rec.bat\r\n");
    contains("s_rec",-EIO,"nested too deeply",1);
    file("/Documents/s_label.bat","@ECHO OFF\r\nGOTO nowhere\r\nECHO skipped\r\n");
    contains("s_label",-ENOENT,"Label not found - nowhere",1);
    file("/Documents/s_eof.bat","@ECHO OFF\r\nECHO before\r\nGOTO :EOF\r\nECHO after\r\n");
    exact("s_eof",0,"before\n");
    command("nosuch.bat",-ENOENT,"nosuch.bat"); command("GOTO x",-EINVAL,"only in a batch"); command("SHIFT",-EINVAL,NULL);
    command("CALL",-EINVAL,NULL); command("CALL nosuch",-ENOENT,NULL); command("IF",-EINVAL,NULL); command("IF EXIST",-EINVAL,NULL);
    exact("IF EXIST s_list.txt ECHO yes",0,"yes\n"); exact("IF NOT EXIST s_list.txt ECHO yes",0,""); exact("IF a==a ECHO same",0,"same\n"); exact("IF a==b ECHO same",0,"");
    exact("IF \"a b\"==\"a b\" ECHO quoted",0,"quoted\n"); exact("IF NOT a==b ECHO differs",0,"differs\n"); exact("IF a == a ECHO spaced",0,"spaced\n");
    exact("FOR %v IN (x y) DO ECHO [%v]",0,"[x]\n[y]\n"); command("FOR %v IN x DO ECHO",-EINVAL,NULL);
    exact("ECHO ok",0,"ok\n"); exact("ECHO %ERRORLEVEL%",0,"0\n"); term_execute(&app,"TYPE missing"); exact("ECHO %ERRORLEVEL%",0,"2\n");
    command("IF ERRORLEVEL x ECHO",-EINVAL,NULL);
    /* New commands. */
    contains("ATTRIB s_list.txt",0,"s_list.txt",1); contains("ATTRIB s_list.txt",0,"   C:\\Documents\\s_list.txt",1);
    exact("ATTRIB +R +H s_list.txt",0,"    HR     C:\\Documents\\s_list.txt\n");
    assert((fake_nodes[fake_lookup("/Documents/s_list.txt")].meta.attributes&3)==3);
    exact("ATTRIB -R s_list.txt",0,"    H      C:\\Documents\\s_list.txt\n"); exact("ATTRIB +A -H s_list.txt",0,"A          C:\\Documents\\s_list.txt\n");
    exact("ATTRIB -A s_list.txt",0,"           C:\\Documents\\s_list.txt\n");
    command("ATTRIB +X s_list.txt",-EINVAL,NULL); command("ATTRIB a b",-EINVAL,NULL); command("ATTRIB nothing.txt",-ENOENT,NULL);
    contains("ATTRIB +R sub",0,"folders keep their attributes",1);
    contains("ATTRIB",0,"one.txt",1);
    /* fx-ntfswrite round 3: COMPACT as Windows XP's compact.exe. */
    contains("COMPACT",0," Listing C:\\Documents\\\n New files added to this directory will not be compressed.",1);
    contains("COMPACT",0,"are compressed and",1); contains("COMPACT one.txt",0,"        6 :         6 = 1.0 to 1 U one.txt\n",1);
    contains("COMPACT /C one.txt",0," Compressing files in C:\\Documents\\\n",1);
    assert(fake_nodes[fake_lookup("/Documents/one.txt")].meta.attributes&CIUKI_ATTR_COMPRESSED);
    contains("COMPACT one.txt",0,"        6 :         1 = 6.0 to 1 C one.txt\n",1);
    contains("COMPACT one.txt",0,"\nOf 1 files within 1 directories\n1 are compressed and 0 are not compressed.\n6 total bytes of data are stored in 1 bytes.\nThe compression ratio is 6.0 to 1.\n",1);
    compressions=0; contains("COMPACT /C one.txt",0,"0 files within 1 directories were compressed.",1); assert(!compressions);   /* already: skipped */
    contains("COMPACT /C /F one.txt",0,"1 files within 1 directories were compressed.",1); assert(compressions==1);
    contains("COMPACT /U /Q one.txt",0,"1 files within 1 directories were uncompressed.",1);
    assert(!(fake_nodes[fake_lookup("/Documents/one.txt")].meta.attributes&CIUKI_ATTR_COMPRESSED));
    contains("COMPACT /C /S",0," Setting the directory C:\\Documents\\sub to compress new files [OK]",1);
    assert(fake_nodes[fake_lookup("/Documents/sub")].meta.attributes&CIUKI_ATTR_COMPRESSED);
    assert(fake_nodes[fake_lookup("/Documents/sub/child")].meta.attributes&CIUKI_ATTR_COMPRESSED);
    contains("COMPACT sub",0," New files added to this directory will be compressed.",1);
    contains("COMPACT /U /S",0,"were uncompressed.",1);
    assert(!(fake_nodes[fake_lookup("/Documents/sub/child")].meta.attributes&CIUKI_ATTR_COMPRESSED));
    file("/Documents/locked.bin","locked");
    contains("COMPACT /C locked.bin",-EOPNOTSUPP,"locked.bin [ERR]",1);
    contains("COMPACT /C /I locked.bin one.txt",0,"1 files within 1 directories were compressed.",1);
    exact("COMPACT /U /Q one.txt",0,"\n1 files within 1 directories were uncompressed.\n6 total bytes of data are stored in 6 bytes.\nThe compression ratio is 1.0 to 1.\n");
    command("COMPACT /X",-EINVAL,NULL); assert(!app.host.fs.unlink(app.host.fs.ctx,"/Documents/locked.bin"));
    exact("VOL",0," Volume in drive C is CIUKI\n"); exact("VOL D:",0," Volume in drive D has no label\n");
    exact("LABEL D: DATA DISK",0,""); exact("VOL D:",0," Volume in drive D is DATA DISK\n"); assert(label_sets==1);
    exact("LABEL",0," Volume in drive C is CIUKI\n"); command("LABEL Z: x",0,NULL); command("VOL 1",-EINVAL,NULL);
    /* fx-ntfsbeta round 2: an NTFS label (32 characters, case kept) is set and
     * shown whole; LABEL cut the text at 39 bytes. A text past the record's
     * 127 bytes is refused whole, nothing set. */
    exact("LABEL D: Giochi di Ciuki \xc3\xa8 1998-2004 NTFS",0,"");
    exact("VOL D:",0," Volume in drive D is Giochi di Ciuki \xc3\xa8 1998-2004 NTFS\n"); assert(label_sets==3);
    command("LABEL D: 0123456789012345678901234567890123456789 0123456789012345678901234567890123456789 0123456789012345678901234567890123456789 0123456789012345678901234567890123456789",-EINVAL,NULL);
    assert(label_sets==3 && !strcmp(labels[3],"Giochi di Ciuki \xc3\xa8 1998-2004 NTFS"));
    /* fx-sshdisk: CHKDSK runs the ScanDisk engine (diskcmds.c, terminal_disk_test.c). */
    contains("IPCONFIG",0,"IP Address. . . . . . . . . : 0.0.0.0",1); contains("IPCONFIG",0,"Connected",1); contains("IPCONFIG /ALL",0,"52-00-00-00-00-AB",1);
    contains("IPCONFIG /ALL",0,"rtl8139",1); command("IPCONFIG /X",-EINVAL,NULL);
    contains("PING 10.0.0.1",-ENOSYS,"error",1); contains("FORMAT A:",-ENOSYS,"error",1);
    contains("HELP",0,"ATTRIB",1); contains("HELP",0,"IPCONFIG",1); contains("HELP",0,"COMPACT",1);
    /* Interrupting a long redirection and the capture limits stay clean. */
    fake_assert_clean();
}
/* fx-inuse round 2: REN as MS-DOS 7 and cmd.exe. The template rules per
 * base/extension field (Microsoft "ren": characters represented by wildcards
 * in filename2 are the corresponding characters of filename1; RBIL INT 21h
 * AH=56h/AH=17h), several files with a wildcard source (files only), the
 * documented duplicate message with ERRORLEVEL 1 when a target exists, and
 * a case-only rename of the same entry. */
static void ren_name(const char *source,const char *mask,int expected,const char *want)
{
    char out[64]; int r=term_ren_name(source,mask,out,sizeof(out));
    if(r!=expected || (!r && strcmp(out,want))) { fprintf(stderr,"ren_name(%s,%s)=%d [%s] want %d [%s]\n",source,mask,r,out,expected,want); abort(); }
}
static void ren_rules(void)
{
    ren_name("a.txt","*.bak",0,"a.bak"); ren_name("report.txt","*.bak",0,"report.bak");
    ren_name("abc.txt","x?y.*",0,"xby.txt"); ren_name("abc.txt","??.*",0,"ab.txt");
    ren_name("abc.txt","ab*.doc",0,"abc.doc"); ren_name("abc.txt","q*",0,"qbc");         /* no extension in the template: none */
    ren_name("abc.txt","*.",0,"abc"); ren_name("abc","*.?x",0,"abc.x");                  /* '?' past the source field: nothing */
    ren_name("archive.tar.gz","*.old",0,"archive.tar.old");                              /* fields split at the last dot */
    ren_name(".profile","*.bak",0,".profile.bak"); ren_name("abc.txt","?",0,"a");
    ren_name("abc.txt",".*",-EINVAL,""); { char tiny[4]; assert(term_ren_name("abcdef","*",tiny,sizeof(tiny))==-ENAMETOOLONG); }
    command("MD renwild",0,NULL); command("CD renwild",0,NULL);
    file("/Documents/renwild/a.txt","a"); file("/Documents/renwild/b.txt","b"); file("/Documents/renwild/c.doc","c");
    command("MD dir.txt",0,NULL);
    command("REN *.txt *.bak",0,NULL);
    assert(fake_lookup("/Documents/renwild/a.bak")>=0 && fake_lookup("/Documents/renwild/b.bak")>=0 && fake_lookup("/Documents/renwild/a.txt")<0);
    assert(fake_lookup("/Documents/renwild/c.doc")>=0 && fake_lookup("/Documents/renwild/dir.txt")>=0);   /* a directory: not renamed */
    command("REN ?.bak ?x.txt",0,NULL); assert(fake_lookup("/Documents/renwild/ax.txt")>=0 && fake_lookup("/Documents/renwild/bx.txt")>=0);
    command("REN *.zip *.bak",-ENOENT,NULL);                                       /* nothing matches */
    file("/Documents/renwild/ax.bak","x");
    command("REN *.txt *.bak",1,"Duplicate file name or file not found");         /* ax.bak exists: skipped, bx renamed, ERRORLEVEL 1 */
    assert(fake_lookup("/Documents/renwild/ax.txt")>=0 && fake_lookup("/Documents/renwild/bx.bak")>=0 && fake_lookup("/Documents/renwild/bx.txt")<0);
    {   /* a case-only rename changes the case of the same entry */
        command("REN ax.txt AX.TXT",0,NULL); int n=fake_lookup("/Documents/renwild/ax.txt"); assert(n>=0 && !strcmp(fake_nodes[n].path,"/Documents/renwild/AX.TXT"));
        command("REN c.doc C.Doc",0,NULL); n=fake_lookup("/Documents/renwild/c.doc"); assert(n>=0 && !strcmp(fake_nodes[n].path,"/Documents/renwild/C.Doc"));
        command("REN dir.txt DIR.TXT",0,NULL); n=fake_lookup("/Documents/renwild/dir.txt"); assert(n>=0 && !strcmp(fake_nodes[n].path,"/Documents/renwild/DIR.TXT"));
        command("REN AX.TXT AX.TXT",0,NULL);                                        /* nothing changes */
        command("REN AX.TXT bx.bak",-EEXIST,NULL);                                  /* another entry: refused */
    }
    command("CD ..",0,NULL);
    command("RD renwild\\DIR.TXT",0,NULL); command("DEL renwild\\*.*",0,NULL); command("RD renwild",0,NULL);
}
static void builtins(void)
{
    assert(!term_execute(&app,"EXIT") && exits==1); app.quit=0;
    command("HELP",0,"DIR/ls"); command("VER",0,"Classic computing"); command("ECHO hello world",0,"hello world\n");
    command("echo \"quoted path\"",0,"quoted path"); command("DIR",0,"one.txt"); command("ls *.TXT",0,"one.txt"); command("DIR *.*",0,"plain");
    command("CD",0,"C:\\Documents"); command("cd sub",0,NULL); assert(!strcmp(app.cwd,"/Documents/sub"));
    command("CD ..",0,NULL); command("cd C:\\Documents\\sub\\..",0,NULL); assert(!strcmp(app.cwd,"/Documents"));
    command("CD Computer",0,NULL); command("DIR",0,"D:"); command("D:",0,NULL); assert(!strcmp(app.cwd,"/mnt/d"));
    command("cd ..",0,NULL); assert(!strcmp(app.cwd,"/mnt/d")); command("C:",0,NULL); command("cd ..",0,NULL); assert(!strcmp(app.cwd,"/"));
    /* fx-f9update round 3 (review r2 Low 1): .. stops at the root of A: and B: too, never /mnt. */
    { char p[FM_PATH], cwd[sizeof(app.cwd)]; snprintf(cwd,sizeof(cwd),"%s",app.cwd);
      assert(!term_path(&app,"A:\\..\\x",p) && !strcmp(p,"/mnt/a/x")); assert(!term_path(&app,"b:/../..",p) && !strcmp(p,"/mnt/b"));
      assert(!term_path(&app,"Z:\\..\\..\\y",p) && !strcmp(p,"/mnt/z/y")); assert(!term_path(&app,"/mnt/a/../x",p) && !strcmp(p,"/mnt/a/x"));
      assert(!term_path(&app,"C:\\..\\x",p) && !strcmp(p,"/x")); assert(!term_path(&app,"/mnt/ab/../x",p) && !strcmp(p,"/mnt/x"));
      snprintf(app.cwd,sizeof(app.cwd),"/mnt/a"); assert(!term_path(&app,"..",p) && !strcmp(p,"/mnt/a"));
      assert(!term_path(&app,"..\\..\\x",p) && !strcmp(p,"/mnt/a/x")); assert(!term_path(&app,"\\..\\y",p) && !strcmp(p,"/mnt/a/y"));
      snprintf(app.cwd,sizeof(app.cwd),"%s",cwd); }
    command("CD /Documents",0,NULL); command("cd C:Documents",-EINVAL,NULL); command("cd one.txt",-ENOTDIR,NULL);
    command("TYPE one.txt",0,"first\n"); command("cat \"space name.txt\"",0,"spaces\n");
    command("MD newdir",0,NULL); command("mkdir other",0,NULL); command("COPY *.txt newdir",0,NULL);
    assert(fake_lookup("/Documents/newdir/one.txt")>=0 && fake_lookup("/Documents/newdir/space name.txt")>=0);
    command("cp one.txt renamed.txt",0,NULL); assert(fake_lookup("/Documents/renamed.txt")>=0);
    command("COPY one.txt renamed.txt",-EEXIST,NULL); command("COPY one.txt newdir",-EEXIST,NULL);
    command("MOVE renamed.txt other",0,NULL); command("mv other/renamed.txt moved.txt",0,NULL);
    command("REN moved.txt final.txt",0,NULL); command("REN final.txt one.txt",-EEXIST,NULL);
    /* fx-inuse addendum 1: REN renames in the source's own folder, never into
     * the current directory; a path or drive in the new name is a syntax
     * error (cmd.exe text, ERRORLEVEL 1) and changes nothing. */
    command("MD rendir",0,NULL); command("COPY one.txt rendir\\b.txt",0,NULL); command("MD rendir\\b",0,NULL);
    command("REN C:\\Documents\\rendir\\b c",0,NULL);
    assert(fake_lookup("/Documents/rendir/c")>=0 && fake_lookup("/Documents/rendir/b")<0 && fake_lookup("/Documents/c")<0);
    command("REN rendir\\b.txt c.txt",0,NULL);
    assert(fake_lookup("/Documents/rendir/c.txt")>=0 && fake_lookup("/Documents/c.txt")<0);
    command("REN rendir\\c.txt other\\d.txt",1,"The syntax of the command is incorrect.");
    command("REN rendir\\c.txt C:d.txt",1,"The syntax of the command is incorrect.");
    command("REN rendir\\c.txt ..\\d.txt",1,"The syntax of the command is incorrect.");
    assert(fake_lookup("/Documents/rendir/c.txt")>=0 && fake_lookup("/Documents/d.txt")<0);
    command("DEL rendir\\c.txt",0,NULL); command("RD rendir\\c",0,NULL); command("RD rendir",0,NULL);
    ren_rules();
    command("MOVE final.txt D:\\other-name.txt",0,NULL); assert(fake_lookup("/mnt/d/other-name.txt")>=0 && fake_lookup("/Documents/final.txt")<0);
    command("rm newdir/*.txt",0,NULL); command("RD newdir",0,NULL); command("rmdir other",0,NULL);
    command("DEL plain",0,NULL); command("RD sub",-ENOTEMPTY,NULL); command("DEL sub",-EISDIR,NULL);
    command("COPY sub cloned",0,NULL); assert(fake_lookup("/Documents/cloned/child")>=0);
    command("MOVE cloned D:\\cloned",0,NULL); assert(fake_lookup("/mnt/d/cloned/child")>=0 && fake_lookup("/Documents/cloned")<0);
    command("TYPE missing",-ENOENT,NULL); command("COPY one.txt",-EINVAL,NULL); command("ECHO \"bad",-EINVAL,NULL);
    command("RUN hello",-ENOSYS,NULL); command("REG",-ENOSYS,NULL); command("mystery",-ENOSYS,NULL);
    command("START ciuknote \"space name.txt\"",0,"Launch requested"); assert(launches==1 && !strcmp(launched,"ciuknote") && !strcmp(argument,"/Documents/space name.txt"));
    command("START /Programs/tasks",0,NULL); assert(!strcmp(launched,"tasks") && !argument[0]);
    /* fx-sshfix L6: a path opens as a double-click opens it (cmd.exe's start, ShellExecute). */
    command("START ../tasks",0,"Launch requested"); assert(!strcmp(launched,"shell-open") && !strcmp(argument,"/tasks"));
    command("START C:\\Games\\DOOM.EXE",0,NULL); assert(!strcmp(launched,"shell-open") && !strcmp(argument,"/Games/DOOM.EXE"));
    command("START C:\\Games\\DOOM.EXE -warp",-EINVAL,"takes no parameters");
    command("clear",0,NULL); assert(app.count>0); /* captures do not clear the visible grid */
    assert(!term_execute(&app,"CLS") && !app.count); term_write(&app,"a\n"); assert(!term_execute(&app,"clear") && !app.count);
    fake_short_io=1; command("COPY one.txt short.txt",0,NULL); command("TYPE short.txt",0,"first\n"); fake_short_io=0;
    fake_countdown=3; command("COPY one.txt failed.txt",-EIO,NULL); fake_countdown=0; assert(fake_lookup("/Documents/failed.txt")<0);
    for(int fault=1;fault<=45;fault++) {
        fake_countdown=fault; int r=term_execute(&app,"COPY one.txt fault.txt"); fake_countdown=0;
        assert(r==0 || r==-EIO); assert(fake_lookup("/Documents/one.txt")>=0); fake_assert_clean();
        for(int i=0;i<FAKE_NODES;i++)if(fake_nodes[i].live)assert(!strstr(fake_nodes[i].path,".terminal-copy-"));
        int n=fake_lookup("/Documents/fault.txt"); if(n>=0) { assert(fake_nodes[n].meta.size==6 && !memcmp(fake_nodes[n].data,"first\n",6)); assert(!fake_vfs.unlink(NULL,"/Documents/fault.txt")); }
    }
    command("MD C:\\",-EPERM,NULL); command("RD D:",-EPERM,NULL); command("cp sub sub/nested",-EINVAL,NULL);
}
static void system_commands(void)
{
    command("NET",0,"rtl8139"); command("net",0,"52:00:00:00:00:ab"); command("NET",0,"Carrier: up");
    command("AUDIO",0,"L 65 R 60"); command("AUDIO volume 33",0,NULL); assert(master.left==33 && master.right==33);
    command("AUDIO mute",0,NULL); assert(master.mute); command("AUDIO unmute",0,NULL); assert(!master.mute);
    command("AUDIO volume 101",-EINVAL,NULL); command("audio volume rubbish",-EINVAL,NULL);
    command("TASKS",0,"ciuknote"); command("TASKS KILL 42",0,NULL); assert(kills==1 && killed==42);
    command("TASKS KILL 1",-EPERM,NULL); command("TASKS KILL 0",-EINVAL,NULL); command("TASKS KILL -1",-EINVAL,NULL);
    command("MEM",0,"131072 KB"); command("DISPLAY",0,"1024x768 32 bpp"); command("DISPLAY",0,"0118");
    command("DATE",0,"2026-10-13"); command("TIME",0,":");
    device_error=-ENODEV; command("NET",-ENODEV,NULL); command("AUDIO",-ENODEV,NULL); command("TASKS",-ENODEV,NULL); command("DISPLAY",-ENODEV,NULL); device_error=0;
    assert(!term_execute(&app,"SHUTDOWN") && !powers && du_dialog_id(&ui)==50); at_tap(&ui,DU_KEY_ESC); assert(!powers);
    assert(!term_execute(&app,"REBOOT")); ui.event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=50,.index=0},ui.user); du_dialog_close(&ui);
    assert(powers==1 && powered==CIUKI_POWER_REBOOT);
    assert(!term_execute(&app,"SHUTDOWN")); ui.event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=50,.index=0},ui.user); du_dialog_close(&ui);
    assert(powers==2 && powered==CIUKI_POWER_OFF); command("SHUTDOWN",-EPERM,NULL);
}
static void lua_and_ui(void)
{
    file("/Documents/test.lua","assert(arg[1]=='hello'); term.print(term.run('ECHO native')); print('script', 42)\n");
    /* A capture cannot nest term.run; use the visible application path. */
    assert(!term_execute(&app,"LUA test.lua hello")); assert(output_has("native") && output_has("script"));
    file("/Documents/auto.lua","term.print('auto file')\n"); assert(!term_execute(&app,"auto.lua")); assert(output_has("auto file"));
    file("/Documents/recurse.lua","local s, e=term.run('LUA auto.lua'); assert(e < 0); print('no recursion')");
    assert(!term_execute(&app,"LUA recurse.lua")); assert(output_has("no recursion"));
    submit("LUA"); assert(app.lua_mode); submit("x=40"); submit("x+2"); assert(output_has("42"));
    submit("for i=1,2 do"); assert(app.chunk_length); submit("term.print(i)"); submit("end"); assert(!app.chunk_length);
    submit("this is ???"); assert(output_has("Lua:"));
    cancel_after=2; pumps=0; submit("while true do end"); cancel_after=0; assert(app.interrupted && output_has("interrupted"));
    submit(".exit"); assert(!app.lua_mode);
    file("/Documents/loop.lua","while true do end"); cancel_after=3; pumps=0; submit("loop.lua"); cancel_after=0; assert(app.interrupted);
    assert(app.history_count>0 && fake_lookup("/Documents/.terminal_history")>=0);
    strcpy(app.input,"TYPE spa"); app.cursor=strlen(app.input); at_tap(&ui,DU_KEY_TAB); assert(!strcmp(app.input,"TYPE \"space name.txt\""));
    strcpy(app.input,"CD su"); app.cursor=strlen(app.input); at_tap(&ui,DU_KEY_TAB); assert(!strcmp(app.input,"CD sub"));   /* fx-sshchk item 7: cmd adds no separator */
    submit("ECHO recalled"); at_tap(&ui,DU_KEY_UP); assert(!strcmp(app.input,"ECHO recalled")); at_tap(&ui,DU_KEY_DOWN); assert(!app.input[0]);
    /* Actual pointer capture and Ctrl+C use production toolkit dispatch. */
    term_execute(&app,"CLS"); term_write(&app,"selection\n");
    at_move(&ui,4,5); struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=1,.value=1}; du_input(&ui,&e);
    at_move(&ui,4+9*TERM_CELL_W,5); e.value=0; du_input(&ui,&e); at_chord(&ui,DU_KEY_LCTRL,0x2e); assert(!strcmp(du_clipboard_get(),"selection"));
    du_clipboard_set("ECHO pasted"); at_chord(&ui,DU_KEY_LCTRL,0x2f); assert(!strcmp(app.input,"ECHO pasted"));
    at_tap(&ui,DU_KEY_ENTER); assert(output_has("pasted"));
    /* Command editing uses the same selection and clipboard rules as fields. */
    du_clipboard_set("alpha beta"); at_chord(&ui,DU_KEY_LCTRL,0x2f);
    at_chord(&ui,DU_KEY_LSHIFT,DU_KEY_HOME); assert(app.anchor==10 && app.cursor==0);
    selection_frame("command");
    at_chord(&ui,DU_KEY_LCTRL,0x2e); assert(!strcmp(du_clipboard_get(),"alpha beta"));
    at_tap(&ui,0x2c); assert(!strcmp(app.input,"z") && app.anchor==app.cursor);
    at_chord(&ui,DU_KEY_LCTRL,0x1e); at_chord(&ui,DU_KEY_LCTRL,0x2d); assert(!app.input[0]);
    at_chord(&ui,DU_KEY_LCTRL,0x2f); assert(!strcmp(app.input,"z")); at_tap(&ui,DU_KEY_ESC);
    term_execute(&app,"CLS"); term_write(&app,"alpha beta\n"); app.top=0; app.follow=0;
    ui.now+=1000000000ull; at_click(&ui,4+7*TERM_CELL_W,5);
    ui.now+=100000000ull; at_click(&ui,4+7*TERM_CELL_W,5);
    assert(app.selection_a==6 && app.selection_b==10);
    selection_frame("word");
    ui.now+=100000000ull; at_click(&ui,4+7*TERM_CELL_W,5);
    assert(app.selection_a==0 && app.selection_b==app.columns);
    selection_frame("line");
    at_chord(&ui,DU_KEY_LCTRL,0x2d); assert(output_has("alpha beta") && !strcmp(du_clipboard_get(),"alpha beta\n"));
    at_tap(&ui,DU_KEY_DELETE); assert(output_has("alpha beta"));
    at_chord(&ui,DU_KEY_LSHIFT,DU_KEY_UP); assert(app.selection_b==0);
    app.selection_a=app.selection_b=0; app.output_focus=0; app.follow=1;
    /* fx-gap61 G3 (AX-17): the context menu's Paste and Select All (the MS-DOS Prompt's Paste and Select All). */
    assert(app.menu_items[1].id==6 && app.menu_items[2].id==7 && app.menu_items[3].id==4 && app.menu_items[4].id==5);
    app.input[0]=0; app.cursor=app.anchor=0; du_clipboard_set("ECHO from menu");
    term_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=6},&app); assert(!strcmp(app.input,"ECHO from menu") && app.cursor==14);
    at_tap(&ui,DU_KEY_ESC);
    term_execute(&app,"CLS"); term_write(&app,"all of it\n");
    term_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=7},&app);
    assert(app.output_focus && app.selection_a==0 && app.selection_b>=app.columns);
    at_chord(&ui,DU_KEY_LCTRL,0x2d); assert(strstr(du_clipboard_get(),"all of it"));
    app.selection_a=app.selection_b=0; app.output_focus=0; app.follow=1;
    puts("terminal selection: PASS command Shift/Home/End, select-all, cut/copy/paste, replacement; output word/line clicks, keyboard extension and read-only cut/delete");
    for(unsigned i=0;i<1100;i++)term_printf(&app,"row %u\n",i);
    assert(app.count==TERM_SCROLLBACK); char row[TERM_LINE+1]; term_row(&app,0,row,sizeof(row)); assert(!strcmp(row,"row 100"));
    unsigned old_top=app.top; at_tap(&ui,DU_KEY_PGUP); assert(app.top<old_top && !app.follow); at_tap(&ui,DU_KEY_PGDN);
    du_render(&ui); uint32_t before=pixels[4*TERM_WIDTH+4]; assert(before==0x101820);
    unsigned count=app.count; du_resize(&ui,resized,800,600); assert(app.count==count && app.columns>80 && app.rows>25); du_render(&ui);
    du_resize(&ui,pixels,TERM_WIDTH,TERM_HEIGHT); assert(app.columns==80 && app.rows==25);
    term_execute(&app,"CLS"); char wide[201]; memset(wide,'a',200); wide[200]=0; term_write(&app,wide); term_write(&app,"\n"); assert(term_visual_rows(&app)==3);
    du_resize(&ui,resized,800,600); assert(term_visual_rows(&app)==2); du_resize(&ui,pixels,TERM_WIDTH,TERM_HEIGHT);
    assert(!term_history_save(&app));
    fake_countdown=3; assert(term_history_save(&app)==-EIO); fake_countdown=0; fake_assert_clean();
    assert(fake_lookup("/Documents/.terminal_history")>=0);
    unsigned history=app.history_count; term_detach(&app);
    struct term_host host={.fs=fake_vfs}; du_init(&ui,pixels,TERM_WIDTH,TERM_HEIGHT); assert(!term_attach(&app,&ui,&host)); assert(app.history_count==history);
    for(unsigned i=0;i<220;i++) { char s[32]; snprintf(s,sizeof(s),"ECHO history %u",i); submit(s); }
    assert(app.history_count==TERM_HISTORY && !strcmp(app.history[0],"ECHO history 20"));
    assert(!term_execute(&app,"EXIT") && app.quit);
}
static void pause_function_key(const char *name)
{
    if(!strcmp(name,"f1"))pause_resume_key=DU_KEY_F1;
    else if(!strcmp(name,"f10"))pause_resume_key=DU_KEY_F10;
    else if(!strcmp(name,"shift-f1")) { pause_resume_key=DU_KEY_F1; pause_resume_modifier=DU_KEY_LSHIFT; }
    else if(!strcmp(name,"shift-f10")) { pause_resume_key=DU_KEY_F10; pause_resume_modifier=DU_KEY_LSHIFT; }
    else if(!strcmp(name,"tab"))pause_resume_key=DU_KEY_TAB;
    else if(!strcmp(name,"dead-key")) { pause_resume_key=0x28; ui.input_layout=DU_LAYOUT_US_INTL; }
    else { assert(!strcmp(name,"menu")); pause_resume_key=DU_KEY_MENU; }
    /* Match main.c: a registered Help topic consumes F1 before DU_EV_KEY. */
    du_help_topic(&ui,"terminal"); ui.help_open=help_open;
    file("/Documents/s_pause.bat","@ECHO OFF\nPAUSE\nECHO resumed > s_after.txt\n");
    pause_check=1;
    submit("s_pause");
    assert(pause_turns==4 && !app.foreground && !app.busy && !ui.key_wait);
    assert(!strcmp(contents("/Documents/s_after.txt"),"resumed\n"));
    assert(!help_calls && !ui.whats_this && ui.menu<0 && !ui.input_dead);
    at_tap(&ui,DU_KEY_F1); assert(help_calls==1); /* Idle Help still works. */
    fake_assert_clean();
    printf("terminal pause %s: PASS blocked batch side effect until du_input key, then resumed; idle Help restored\n",name);
}
int main(int argc,char **argv)
{
    fake_reset(); assert(fake_create("/Documents",FM_DIR)>=0); assert(fake_create("/Documents/sub",FM_DIR)>=0);
    assert(fake_create("/mnt",FM_DIR)>=0); assert(fake_create("/mnt/d",FM_DIR)>=0); file("/Documents/one.txt","first\n"); file("/Documents/space name.txt","spaces\n"); file("/Documents/plain","plain"); file("/Documents/sub/child","child");
    struct term_host host={.fs=fake_vfs,.attributes=attributes,.compression=compression,.label_get=label_get,.label_set=label_set,.space=space,.net=net,.mixer=mixer,.volume=volume,.processes=processes,.display=display,.launch=launch,.kill=kill,.power=power,.now=now,.pump=pump,.quit=quit};
    du_init(&ui,pixels,TERM_WIDTH,TERM_HEIGHT); assert(!term_attach(&app,&ui,&host)); assert(app.columns==80 && app.rows==25);
    if(argc==2) {
        pause_function_key(argv[1]); term_detach(&app); fake_assert_clean(); du_release(&ui); return 0;
    }
    assert(argc==1);
    assert(!term_foreground_begin(&app,TERM_FOREGROUND_CHILD));app.input_secret=1;
    strcpy(app.input,"first-secret");app.anchor=app.cursor=strlen(app.input);du_render(&ui);
    uint32_t *masked=malloc(sizeof(pixels));assert(masked);memcpy(masked,pixels,sizeof(pixels));
    const char *secret_frame=getenv("CIUKI_TERMINAL_SECRET_FRAME");
    if(secret_frame) { FILE *f=fopen(secret_frame,"wb");assert(f&&fwrite(pixels,4,TERM_WIDTH*TERM_HEIGHT,f)==TERM_WIDTH*TERM_HEIGHT&&!fclose(f)); }
    strcpy(app.input,"other-secret");du_render(&ui);assert(!memcmp(masked,pixels,sizeof(pixels)));free(masked);
    term_event(&ui,&(struct du_event){.type=DU_EV_KEY,.key=DU_KEY_ENTER},&app);
    assert(!strcmp(app.child_input,"other-secret\n")&&!app.input[0]);
    for(unsigned i=0;i<app.count;i++)assert(!strstr(app.lines[(app.first+i)%TERM_SCROLLBACK],"secret"));
    term_foreground_end(&app);assert(!app.child_length&&!app.child_input[0]&&!app.input_secret);
    app.host.disktool=disktool;
    command("BACKUP FULL set.cbk one.txt",0,NULL); command("RESTORE set.cbk ORIGINAL OLDER",0,NULL); command("FDISK 1",0,NULL);
    assert(disktool_calls==3);
    builtins(); system_commands(); scripting(); lua_and_ui();
    app.host.run=native_run;app.host.registry=native_registry;app.host.network_command=network_command;
    command("RUN sample \"two words\"",7,"native child output");assert(app.errorlevel==7);
    command("REG ADD System\\Tools Message STRING \"hello world\"",0,"registry request");
    command("PING 127.0.0.1",0,"raw ICMP provider");
    command("POP3 peer",0,"mail/news provider");command("SMTP peer",0,"mail/news provider");command("NEWS peer",0,"mail/news provider");
    /* Every required accent survives arbitrary pipe reads and output copy.
     * A three-byte punctuation scalar exercises clipboard sizing as well. */
    const char *italian="à è é ì í ò ó ù ú À È É Ì Ò Ù ’ « »";
    for(size_t split=0;split<=strlen(italian);split++) {
        term_execute(&app,"CLS");
        char left[128];memcpy(left,italian,split);left[split]=0;
        term_write(&app,left);term_write(&app,italian+split);
        assert(!strchr(app.pending,'?') && !app.output_utf8_used);
        app.anchor=app.cursor=0;app.selection_a=0;app.selection_b=app.used;
        term_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=3},&app);
        assert(!strcmp(du_clipboard_get(),italian));
        du_render(&ui);
    }
    term_execute(&app,"CLS");term_write(&app,"\xc3");term_write(&app,"x\n");
    assert(!strcmp(app.lines[app.first],"?x"));
    term_execute(&app,"CLS");term_write(&app,"\xe2\x80");term_execute(&app,"CLS");term_write(&app,"ok");
    assert(!strcmp(app.pending,"ok"));
    term_execute(&app,"CLS");app.input[0]=0;app.anchor=app.cursor=0;
    term_event(&ui,&(struct du_event){.type=DU_EV_KEY,.ch=0xe8},&app);
    term_event(&ui,&(struct du_event){.type=DU_EV_KEY,.ch=0x2019},&app);
    assert(!strcmp(app.input,"è’") && app.cursor==5);
    du_render(&ui);assert(strlen(app.prompt_text)==strlen("C:\\Documents> ")+2);
    app.anchor=0;term_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=3},&app);
    assert(!strcmp(du_clipboard_get(),"è’"));
    strcpy(app.input,"ECHO caffè più");app.anchor=app.cursor=strlen(app.input);term_submit(&app);
    assert(!strcmp(app.history[app.history_count-1],"ECHO caffè più"));
    unsigned saved_history=app.history_count;
    assert(!term_history_load(&app));assert(app.history_count>=saved_history);
    assert(!strcmp(app.history[app.history_count-1],"ECHO caffè più"));
    assert(fake_create("/Documents/caffè",FM_DIR)>=0);
    command("CD /Documents/caffè",0,NULL);term_execute(&app,"CLS");du_render(&ui);
    app.selection_a=0;app.selection_b=strlen(app.prompt_text);
    term_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=3},&app);
    assert(!strcmp(du_clipboard_get(),"C:\\Documents\\caffè> "));
    command("CD /Documents",0,NULL);
    file("/Documents/caffé","coffee");strcpy(app.input,"TYPE caf");app.anchor=app.cursor=strlen(app.input);
    /* fx-sshchk item 7: cmd shows the first full match, then the next one (name order), wrapping; Shift+Tab goes back */
    term_complete(&app);assert(!strcmp(app.input,"TYPE caffè"));
    term_complete(&app);assert(!strcmp(app.input,"TYPE caffé"));
    term_complete(&app);assert(!strcmp(app.input,"TYPE caffè"));
    term_complete_cycle(&app,1);assert(!strcmp(app.input,"TYPE caffé"));
    strcpy(app.input,"CD caf x");app.anchor=app.cursor=6;   /* folders only after CD; the text after the word stays */
    term_complete(&app);assert(!strcmp(app.input,"CD caffè x") && app.cursor==9);
    term_complete(&app);assert(!strcmp(app.input,"CD caffè x"));
    /* Deterministic review scene: the production fixed-cell painter, accents,
     * descenders, cursor and selection. Independent of previous command output. */
    term_execute(&app,"CLS"); term_write(&app,"CiukiOS Terminal\nClassic computing, one woof at a time.\nAVATAR To Wa 0123456789 gjpqy\n");
    strcpy(app.input,"ECHO hello"); app.anchor=app.cursor=strlen(app.input); du_render(&ui);
    const char *frame=getenv("CIUKI_TERMINAL_FRAME");
    if(frame) { FILE *f=fopen(frame,"wb"); assert(f); assert(fwrite(pixels,sizeof(*pixels),TERM_WIDTH*TERM_HEIGHT,f)==TERM_WIDTH*TERM_HEIGHT); assert(!fclose(f)); }
    term_detach(&app); fake_assert_clean(); du_release(&ui);
    puts("terminal: PASS built-ins, aliases, VFS, nodes, Lua, interruption, history, completion, selection, resize, scrollback"); return 0;
}
