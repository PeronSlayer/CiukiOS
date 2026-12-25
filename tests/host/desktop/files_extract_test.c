/* SPDX-License-Identifier: MIT
 * fx-extractprogress: Extract All is a long operation with a progress dialog (after a delay), Cancel,
 * a [files] job=extract log, a close that waits for the operation, the archive's last-write times, and a UI thread
 * that stays responsive: no desktop round trip per extracted file, none from the periodic polls while it runs. */
#include "replay_base.h"
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include "../../../apps/files/zip.h"
#include "../../../apps/files/transfer_ui.h"
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipstore.h"
#include "../../../apps/files/l10n.h"
#include <assert.h>
#include <pthread.h>
#include "files_wait.h"
#include <unistd.h>
/* stderr carries the [files] job log (captured to a file below), so a failed check reports on the original descriptor. */
static int real_stderr=-1;
static void check_failed(const char *expression,int line)
{
    char text[400]; int n=snprintf(text,sizeof(text),"CHECK FAILED line %d: %s\n",line,expression);
    if (real_stderr>=0 && n>0) (void)!write(real_stderr,text,(size_t)n);
    abort();
}
#undef assert
#define assert(x) ((x) ? (void)0 : check_failed(#x,__LINE__))

int fm_system_clipboard_save(struct fm_model *);

/* ---- a recording sink: a VFS that keeps only names, sizes and times (4,000 files do not fit the fake tree) ---- */
#define SINK_MAX 4400
struct sink_node { char path[160]; uint64_t size; int64_t mtime; int dir, live, open; };
static struct sink_node sink_nodes[SINK_MAX];
static unsigned sink_count, sink_creates, sink_opens, sink_closes, sink_unlinks;
static unsigned sink_delay_us;
static pthread_mutex_t sink_lock=PTHREAD_MUTEX_INITIALIZER;
static int sink_find(const char *path)
{ for (unsigned i=sink_count;i-->0;) if (sink_nodes[i].live && !strcmp(sink_nodes[i].path,path)) return (int)i; return -1; }
static int sink_add(const char *path,int dir)
{
    if (sink_find(path)>=0) return -EEXIST;
    assert(sink_count<SINK_MAX && strlen(path)<sizeof(sink_nodes[0].path));
    struct sink_node *n=&sink_nodes[sink_count++]; memset(n,0,sizeof(*n)); strcpy(n->path,path); n->dir=dir; n->live=1;
    return (int)(n-sink_nodes);
}
static int sink_mkdir(void *c,const char *p){ (void)c; pthread_mutex_lock(&sink_lock); int r=sink_add(p,1); pthread_mutex_unlock(&sink_lock); return r<0 ? r : 0; }
static int sink_stat(void *c,const char *p,struct fm_meta *m)
{
    (void)c; pthread_mutex_lock(&sink_lock); int i=sink_find(p); int r=-ENOENT;
    if (i>=0) { memset(m,0,sizeof(*m)); m->type=sink_nodes[i].dir ? FM_DIR : FM_FILE; m->size=sink_nodes[i].size; m->modified=sink_nodes[i].mtime; r=0; }
    pthread_mutex_unlock(&sink_lock); return r;
}
static int sink_open(void *c,const char *p,int create)
{
    (void)c; assert(create);
    if (sink_delay_us) { struct timespec t={0,(long)sink_delay_us*1000}; nanosleep(&t,NULL); }
    pthread_mutex_lock(&sink_lock); int i=sink_add(p,0);
    if (i>=0) { sink_nodes[i].open=1; sink_opens++; sink_creates++; }
    pthread_mutex_unlock(&sink_lock); return i<0 ? i : i+10;
}
static int sink_write(void *c,int fd,const void *b,unsigned n)
{ (void)c;(void)b; pthread_mutex_lock(&sink_lock); assert(sink_nodes[fd-10].open); sink_nodes[fd-10].size+=n; pthread_mutex_unlock(&sink_lock); return (int)n; }
static int sink_read(void *c,int fd,void *b,unsigned n){ (void)c;(void)fd;(void)b;(void)n; return -EIO; }
static int sink_sync(void *c,int fd){ (void)c;(void)fd; return 0; }
static int sink_close(void *c,int fd)
{ (void)c; pthread_mutex_lock(&sink_lock); assert(sink_nodes[fd-10].open); sink_nodes[fd-10].open=0; sink_closes++; pthread_mutex_unlock(&sink_lock); return 0; }
static int sink_unlink(void *c,const char *p)
{ (void)c; pthread_mutex_lock(&sink_lock); int i=sink_find(p); if (i>=0) { sink_nodes[i].live=0; sink_unlinks++; } pthread_mutex_unlock(&sink_lock); return i<0 ? -ENOENT : 0; }
static int sink_metadata(void *c,const char *p,const struct fm_meta *m)
{
    (void)c; assert(m->time_mask&FM_TIME_ONLY_MODIFIED);   /* extraction changes the time and nothing else */
    pthread_mutex_lock(&sink_lock); int i=sink_find(p); if (i>=0) sink_nodes[i].mtime=m->modified; pthread_mutex_unlock(&sink_lock);
    return i<0 ? -ENOENT : 0;
}
static const struct fm_vfs sink={.mkdir=sink_mkdir,.stat_path=sink_stat,.open=sink_open,.read=sink_read,.write=sink_write,
    .sync=sink_sync,.close=sink_close,.unlink=sink_unlink,.rmdir=sink_unlink,.metadata=sink_metadata};
static void sink_reset(void)
{ pthread_mutex_lock(&sink_lock); memset(sink_nodes,0,sizeof(sink_nodes)); sink_count=sink_creates=sink_opens=sink_closes=sink_unlinks=0; pthread_mutex_unlock(&sink_lock); }
static int64_t sink_time(const char *path)
{ pthread_mutex_lock(&sink_lock); int i=sink_find(path); assert(i>=0); int64_t t=sink_nodes[i].mtime; pthread_mutex_unlock(&sink_lock); return t; }
static unsigned sink_files(void)
{ unsigned n=0; pthread_mutex_lock(&sink_lock); for (unsigned i=0;i<sink_count;i++) if (sink_nodes[i].live && !sink_nodes[i].dir) n++; pthread_mutex_unlock(&sink_lock); return n; }

static const char *fixture;
static int sink_extract(const struct fm_vfs *fs,const char *archive,const char *destination,const struct files_zip_progress *progress)
{
    (void)fs; char path[FM_PATH]; assert(!fm_join(path,fixture,fm_basename(archive)));
    return files_zip_extract_progress(&sink,path,destination,progress);
}

/* ---- the UI under test ---- */
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static const char *frames;
static unsigned closed, declined, wakes, clip_requests, media_polls;
static int count_media(struct ciuki_media_state *state){ (void)state; __atomic_fetch_add(&media_polls,1,__ATOMIC_RELAXED); return 0; }
static struct clip_store store;
static void on_close(struct files_app *a){ assert(!a->zip_job && !a->job_active); closed++; }
static void on_declined(struct files_app *a){ (void)a; declined++; }
static unsigned detaches; static int detach_result;
static int on_detach(struct files_app *a){ (void)a; detaches++; return detach_result; }
static void on_wake(void *ctx){ (void)ctx; __atomic_fetch_add(&wakes,1,__ATOMIC_RELAXED); }
static int transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{ __atomic_fetch_add(&clip_requests,1,__ATOMIC_RELAXED); return clip_request(ctx,1,w,data,r,out); }
static uint64_t now_ns(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec; }
static uint64_t worst_ns;
static void event_raw(int type,int id,int index,const char *text)
{
    struct du_event e={.type=type,.id=id,.index=index,.text=text};
    uint64_t t=now_ns(); files_event_now(&ui,&e,&app); uint64_t spent=now_ns()-t; if (spent>worst_ns) worst_ns=spent;
}
static void event(int type,int id,int index,const char *text)
{ struct du_event e={.type=type,.id=id,.index=index,.text=text}; files_event(&ui,&e,&app); }
static void frame(const char *name)
{
    du_render(&ui);
    char path[FM_PATH]; snprintf(path,sizeof(path),"%s/%s.xrgb",frames,name);
    FILE *f=fopen(path,"wb"); assert(f); assert(fwrite(pixels,1,sizeof(pixels),f)==sizeof(pixels)); fclose(f);
    snprintf(path,sizeof(path),"%s/%s.size",frames,name); f=fopen(path,"w"); assert(f); fputs("760 520\n",f); fclose(f);
}
static void pause_ms(unsigned ms){ struct timespec t={0,(long)ms*1000000}; nanosleep(&t,NULL); }
/* One turn of the program's loop while the worker runs: its job tick and the 1 s media poll the real timer fires. */
static void turn(void)
{
    event_raw(DU_EV_TICK,1,0,NULL);
    struct du_event media={.type=DU_EV_TICK,.id=2}; uint64_t t=now_ns(); files_event_now(&ui,&media,&app);
    uint64_t spent=now_ns()-t; if (spent>worst_ns) worst_ns=spent;
    pause_ms(2);
}
static void start_extract(const char *destination)
{
    fm_select_name(&app.model,"big.zip",0);
    event(DU_EV_ACTIVATE,7462,0,NULL); assert(du_dialog_id(&ui)==7463);
    du_dialog_close(&ui); event(DU_EV_DIALOG,7463,0,destination);
    assert(app.zip_job && app.job_active);
}
static void finish_extract(void)
{ for (unsigned i=0;app.zip_job && i<20000;i++) turn(); assert(!app.zip_job && !app.job_active); files_test_wait(&app); }

/* ---- log capture: job_record writes to stderr ---- */
static char log_path[FM_PATH];
static char *log_text(void)
{
    fflush(stderr); FILE *f=fopen(log_path,"rb"); assert(f); static char text[1<<16];
    size_t n=fread(text,1,sizeof(text)-1,f); text[n]=0; fclose(f); return text;
}

/* ---- the archive's dates (Addendum 3) ---- */
static void test_dates(void)
{
    char path[FM_PATH]; assert(!fm_join(path,fixture,"dated.zip"));
    sink_reset(); sink_delay_us=0;
    int dated=files_zip_extract_progress(&sink,path,"/dated",NULL);
    if (dated) { char t[64]; int n=snprintf(t,sizeof(t),"dated.zip error %d\n",dated); (void)!write(real_stderr,t,(size_t)n); }
    assert(!dated);
    /* Independent literals: calendar.timegm of the DOS fields (local time = UTC in the harness), not computed by the code under test. */
    assert(sink_time("/dated/DOS.TXT")==829863000);       /* 1996-04-18 21:30:00, the DOS date and time only */
    assert(sink_time("/dated/UT.TXT")==1000000000);       /* 0x5455 beats the DOS time */
    assert(sink_time("/dated/NTFS.TXT")==829863000);      /* 0x000a is not read by UnZip 6.0: the DOS time */
    assert(sink_time("/dated/BOTH.TXT")==1100000000);     /* 0x5455 and 0x000a: the extended timestamp */
    assert(sink_time("/dated/NOMT.TXT")==829863000);      /* 0x5455 without a modification time, then 0x000a: DOS time (UnZip never reads 0x000a) */
    assert(sink_time("/dated/BAD.TXT")==981173106);       /* 0x5455 claims a time it has no room for: no mtime, the DOS time (2001-02-03 04:05:06) */
    assert(sink_time("/dated/TRAIL.TXT")==1000000000);    /* a valid 0x5455 then a short 0x000a block: the 0x5455 time stays */
    assert(sink_time("/dated/OVERRUN.TXT")==1000000000);  /* a block running past the field ends the scan, the earlier 0x5455 time stays */
    assert(sink_time("/dated/OVERRUN1.TXT")==1015218372); /* the overrun comes first: the 0x5455 behind it is never reached, DOS time (2002-03-04 05:06:12) */
    assert(sink_time("/dated/NTFSBAD.TXT")==1083827290);  /* an NTFS block is ignored: DOS time (2004-05-06 07:08:10) */
    assert(sink_time("/dated/UX.TXT")==1050000000);       /* 0x5855: mtime is the second word */
    assert(sink_time("/dated/PKUNIX.TXT")==1060000000);   /* 0x000d has the same layout */
    assert(sink_time("/dated/UXSHORT.TXT")==981259506);  /* a UX block shorter than 8 bytes: DOS time (2001-02-04 04:05:06) */
    assert(sink_time("/dated/UT_UX.TXT")==1000000000);    /* 0x5855 after 0x5455 is ignored */
    assert(sink_time("/dated/UX_UT.TXT")==1000000000);    /* 0x5455 after 0x5855 replaces it */
    assert(sink_time("/dated/UX_UTNOMT.TXT")==981259508);  /* 0x5455 without a mtime discards the earlier UX time: DOS time */
    assert(sink_time("/dated/UX2_UX.TXT")==981259510);    /* 0x5855 after 0x7855 is ignored: DOS time */
    assert(sink_time("/dated/UT_UT.TXT")==1100000000);    /* the last 0x5455 block wins */
    assert(sink_time("/dated/UT_UTNOMT.TXT")==981259512); /* the last 0x5455 replaces the earlier one: no mtime, DOS time */
    assert(sink_time("/dated/HIGH.TXT")==829863000);      /* bit 31 with a pre-2038 DOS time: the block is ignored, DOS time */
    assert(sink_time("/dated/HIGH2038.TXT")==0x90000000LL); /* bit 31 with a DOS time >= 2038-01-18: trusted, read as unsigned */
    assert(sink_time("/dated/ZERO.TXT")==0);              /* UnZip uses a found zero (1970): FAT cannot hold it, so the extraction time stays */
    assert(sink_time("/dated/BADDATE.TXT")==0);           /* month 0: no usable time, the extraction time stays */
    assert(sink_time("/dated/LOC_UT.TXT")==1000000000);   /* local and central 0x5455 disagree: UnZip reads the local header's field */
    assert(sink_time("/dated/LOC_ONLY.TXT")==1000000000); /* the time exists only in the local header: used */
    assert(sink_time("/dated/CEN_ONLY.TXT")==829863000);  /* only in the central record: UnZip never reads it, DOS time */
    assert(sink_time("/dated/LOC_DOS.TXT")==829863000);  /* bit 31 with a 1996 LOCAL DOS time: ignored; UnZip then converts the LOCAL DOS time (1996), not the central one (2001) */
    assert(sink_time("/dated/LOC_DOS2.TXT")==0x90000000LL); /* bit 31 with a LOCAL DOS time >= 2038: trusted */
    assert(sink_time("/dated/OLD")==802512550);           /* a folder entry's time, applied after its child was written */
    assert(sink_time("/dated/OLD/IN.TXT")==1104635046);
    assert(sink_time("/dated")==0);                       /* the root has no entry of its own */
    assert(sink_opens==sink_closes);
    puts("PASS fx-extractprogress archive dates: UnZip 6.0 precedence (0x5455, 0x5855, 0x000d, DOS), folders, malformed fields");
}

/* ---- cancel through the API: completed files stay, the unfinished one goes ---- */
struct cancel_after { unsigned files; unsigned seen; };
static void cancel_update(void *ctx,unsigned files,unsigned total,uint64_t bytes,uint64_t total_bytes,const char *name)
{ (void)total;(void)bytes;(void)total_bytes;(void)name; struct cancel_after *c=ctx; c->seen=files; }
static int cancel_poll(void *ctx){ struct cancel_after *c=ctx; return c->seen>=c->files; }
static void test_cancel_api(void)
{
    char path[FM_PATH]; assert(!fm_join(path,fixture,"big.zip"));
    sink_reset(); sink_delay_us=0; struct cancel_after c={.files=37};
    const struct files_zip_progress p={&c,cancel_update,cancel_poll,NULL,NULL,NULL};
    assert(files_zip_extract_progress(&sink,path,"/c",&p)==-ECANCELED);
    assert(sink_files()==37 && sink_opens==sink_closes);
    for (unsigned i=0;i<sink_count;i++) if (sink_nodes[i].live && !sink_nodes[i].dir) assert(sink_nodes[i].size==48);
    /* Any other failure still removes everything the extraction created. */
    sink_reset(); assert(files_zip_extract_progress(&sink,path,"/f",NULL)==0); assert(sink_files()==4000);
    puts("PASS fx-extractprogress cancel keeps completed files, removes the unfinished one, closes every handle");
}

/* ---- the periodic clipboard poll costs one request while nothing changed ---- */
static void test_poll_cost(void)
{
    struct fm_model m; memset(&m,0,sizeof(m)); m.clipboard=calloc(2,sizeof(char *)); assert(m.clipboard);
    m.clipboard[0]=strdup("/Documents/Ciuki.txt"); m.clipboard[1]=strdup("/Documents/Woof.txt"); m.clipboard_count=2;
    assert(!fm_system_clipboard_save(&m));
    /* On the program's target the periodic media poll reloads the file clipboard on the UI thread (scan_done): each
     * load is the registered format, open, two gets, a query and a close unless the desktop's sequence is unchanged. */
    struct fm_model other; memset(&other,0,sizeof(other));
    unsigned first=0;
    for (unsigned i=0;i<20;i++) {
        unsigned before=clip_requests; assert(!fm_clipboard_load(&other));
        unsigned cost=clip_requests-before;
        if (!i) { first=cost; assert(first>=5 && other.clipboard_count==2); }
        else assert(cost<=1);   /* a sequence query at most (before: the full load every second) */
    }
    printf("poll cost: first load %u requests, the next 19 polls <=1 each\n",first);
    for (unsigned i=0;i<other.clipboard_count;i++) free(other.clipboard[i]);
    free(other.clipboard);
    for (unsigned i=0;i<m.clipboard_count;i++) free(m.clipboard[i]);
    free(m.clipboard);
    puts("PASS fx-extractprogress poll cost");
}

/* ---- frames with fixed numbers ---- */
static void test_frames(void)
{
    ui.now=1000000000ull;
    fm_extract_progress_dialog(&ui,7464,"/Games/RetroRobaCiuki.zip","/Games/RetroRobaCiuki","",0,0,0,0,0);
    assert(du_dialog_id(&ui)==7464); frame("extract-preparing"); du_dialog_close(&ui);
    fm_extract_progress_dialog(&ui,7464,"/Games/RetroRobaCiuki.zip","/Games/RetroRobaCiuki","DUKE3D.EXE",12,4012,3145728ull,1073741824ull,1000000000ull);
    frame("extract-first-second"); du_dialog_close(&ui);
    fm_extract_progress_dialog(&ui,7464,"/Games/RetroRobaCiuki.zip","/Games/RetroRobaCiuki","DUKE3D.EXE",1288,4012,314572800ull,1073741824ull,120000000000ull);
    frame("extract-progress"); du_dialog_close(&ui);
    fm_extract_progress_dialog(&ui,7464,"/Games/RetroRobaCiuki.zip","/Games/RetroRobaCiuki","DUKE3D.EXE",3900,4012,1066000000ull,1073741824ull,400000000000ull);
    frame("extract-nearly-done"); du_dialog_close(&ui);
}

int main(int argc,char **argv)
{
    assert(argc==3); frames=argv[1]; fixture=argv[2];
    real_stderr=dup(2); snprintf(log_path,sizeof(log_path),"%s/extract.log",fixture); assert(freopen(log_path,"w",stderr));
    clip_init(&store); du_clip_bind(transport,&store);
    fake_image_tree(); assert(fake_file("/big.zip",1,0)>=0);
    assert(fake_create("/bigout",FM_DIR)>=0 && fake_create("/bigout2",FM_DIR)>=0 && fake_create("/bigout3",FM_DIR)>=0);
    app.zip_extract=sink_extract; app.media_read=count_media; app.close=on_close; app.close_declined=on_declined; app.detach=on_detach;
    detach_result=-1;   /* sections 1-3: the program cannot detach, the question applies */
    app.progress_delay_ns=300000000ull;
    du_init(&ui,pixels,760,520); ui.wake=on_wake; assert(!files_setup(&app,&ui,&fake_vfs,"/")); assert(!files_navigate(&app,"/"));

    test_dates(); test_cancel_api(); test_poll_cost(); test_frames();

    /* 1. A long extraction: no dialog during the delay, then the progress dialog; polls and clipboard stay quiet. */
    sink_reset(); sink_delay_us=300;
    /* The idle window polls its media once a second... */
    unsigned polls=media_polls;
    for (unsigned i=0;i<6 && media_polls==polls;i++) {
        struct du_event media={.type=DU_EV_TICK,.id=2}; files_event(&ui,&media,&app);
        for (unsigned k=0;k<12;k++) { struct du_event browser={.type=DU_EV_TICK,.id=3}; files_event_now(&ui,&browser,&app); pause_ms(5); }
    }
    assert(media_polls>polls);
    polls=media_polls; wakes=0;
    start_extract("/bigout");
    assert(du_dialog_id(&ui)==0);                                   /* inside the delay nothing is shown */
    uint64_t began=now_ns(); int shown=0;
    while (sink_files()<1500) {
        turn();
        if (!shown && now_ns()-began>450000000ull) { shown=1; assert(du_dialog_id(&ui)==7464 && ui.dialog.kind==DU_DLG_PROGRESS); }
        assert(app.zip_job);
    }
    assert(shown);
    assert(media_polls==polls);                                     /* ...and not while the operation runs: no folder or clipboard poll per turn */
    /* The window is closed during the operation: the question, and No keeps everything running. */
    assert(files_close_request(&app)==0 && du_dialog_id(&ui)==206);
    du_dialog_close(&ui); event(DU_EV_DIALOG,206,1,NULL); assert(declined==1 && app.zip_job && !closed);
    for (unsigned i=0;i<50;i++) turn();
    printf("after No: dialog=%d zip=%p files=%u\n",du_dialog_id(&ui),(void*)app.zip_job,sink_files()); fflush(stdout);
    assert(du_dialog_id(&ui)==7464);                                /* the progress dialog is back, still visible */
    /* Yes: the operation is cancelled cleanly and the window closes when it has ended, once. */
    assert(files_close_request(&app)==0 && du_dialog_id(&ui)==206);
    uint64_t asked=now_ns(); worst_ns=0;
    du_dialog_close(&ui); event(DU_EV_DIALOG,206,0,NULL);
    assert(!closed || !app.zip_job);
    for (unsigned i=0;!closed && i<5000;i++) turn();
    uint64_t latency=now_ns()-asked;
    assert(closed==1 && !app.zip_job && !app.job_active);
    printf("close latency %llu ms, worst UI event %llu ms, wakes %u\n",(unsigned long long)(latency/1000000),(unsigned long long)(worst_ns/1000000),wakes);
    assert(latency<1000000000ull);                                  /* the close is not stuck behind 4,000 files */
    assert(worst_ns<250000000ull);                                  /* the UI thread never blocks on a long request */
    unsigned kept=sink_files(); assert(kept>=1500 && kept<4000);
    for (unsigned i=0;i<sink_count;i++) if (sink_nodes[i].live && !sink_nodes[i].dir) assert(sink_nodes[i].size==48);
    assert(sink_opens==sink_closes);                                /* no handle left behind */
    assert(wakes<400);                                              /* 100 ms at most between wakes, never one per file */
    char *log=log_text();
    assert(strstr(log,"[files] job=extract start items=4000") && strstr(log,"[files] job=extract cancel") && strstr(log,"[files] job=extract done"));
    assert(strstr(log,"errors=0"));
    closed=0; app.close_pending=0;   /* the window would be gone; the test goes on with the same program state */

    /* 2. The dialog's own Cancel button. */
    sink_reset(); start_extract("/bigout2");
    began=now_ns();
    while (du_dialog_id(&ui)!=7464) { turn(); assert(app.zip_job && now_ns()-began<5000000000ull); }
    du_dialog_close(&ui); event(DU_EV_DIALOG,7464,0,NULL);
    finish_extract();
    printf("cancel button: closed=%u files=%u opens=%u closes=%u\n",closed,sink_files(),sink_opens,sink_closes); fflush(stdout);
    assert(!closed && sink_files()<4000 && sink_opens==sink_closes);
    for (unsigned i=0;i<sink_count;i++) if (sink_nodes[i].live && !sink_nodes[i].dir) assert(sink_nodes[i].size==48);
    assert(du_dialog_id(&ui)==0 && !strcmp(app.model.path,"/"));   /* stays in the folder it was in */

    /* 3. A complete extraction of 4,000 files: the folder is shown once, at the end; the window then closes at once. */
    sink_reset(); sink_delay_us=0; polls=media_polls; wakes=0; worst_ns=0;
    start_extract("/bigout3"); finish_extract();
    assert(sink_files()==4000 && sink_opens==sink_closes && sink_opens==4000);
    assert(!strcmp(app.model.path,"/bigout3"));
    assert(media_polls==polls);                                     /* no poll during the whole run */
    assert(worst_ns<250000000ull && wakes<400);
    log=log_text(); assert(strstr(log,"job=extract start items=4000 bytes=192000"));
    /* Idle: no operation question; the close waits at most for the history save (navigation_closing), as before. */
    closed=0; app.close_pending=0;
    if (!files_close_request(&app)) { assert(du_dialog_id(&ui)==0); for (unsigned i=0;!closed && i<500;i++) { struct du_event t={.type=DU_EV_TICK,.id=5}; files_event_now(&ui,&t,&app); if (ui.service) ui.service(&ui,&app); pause_ms(2); } assert(closed==1); }
    printf("4000-file run: %u media polls, %u wakes, worst UI event %llu ms\n",media_polls-polls,wakes,(unsigned long long)(worst_ns/1000000));

    /* 4. Round 2, Explorer: closing the window during the operation detaches it. At once, with no question, the
     * progress dialog is on screen (no waiting for the delay), the operation goes on, a second close request waits
     * quietly, the dialog's Cancel stops it cleanly and the program closes once, when the worker has ended. */
    assert(!files_navigate(&app,"/")); files_test_wait(&app); app.close_pending=0;
    detach_result=0; detaches=0; closed=0; declined=0;
    sink_reset(); sink_delay_us=300; start_extract("/bigout");
    assert(du_dialog_id(&ui)==0);                                   /* inside the delay: nothing shown yet */
    for (unsigned i=0;i<5;i++) turn();
    assert(files_close_request(&app)==0 && detaches==1 && app.detached && app.close_pending);
    assert(du_dialog_id(&ui)==7464 && ui.dialog.kind==DU_DLG_PROGRESS);   /* the progress window at once, no 206 question */
    assert(app.zip_job && !closed);
    for (unsigned i=0;i<40;i++) turn();
    assert(files_close_request(&app)==0 && detaches==1 && du_dialog_id(&ui)==7464 && app.zip_job && !closed);
    assert(declined==0);
    du_dialog_close(&ui); event(DU_EV_DIALOG,7464,0,NULL);          /* Cancel in the progress window */
    for (unsigned i=0;!closed && i<5000;i++) turn();
    assert(closed==1 && !app.zip_job && !app.job_active);
    assert(sink_files()<4000 && sink_opens==sink_closes);
    for (unsigned i=0;i<sink_count;i++) if (sink_nodes[i].live && !sink_nodes[i].dir) assert(sink_nodes[i].size==48);
    assert(!strcmp(app.model.path,"/"));                       /* no navigation after a cancelled, detached extraction */
    /* ...and an operation left to finish completes and then closes, without opening the destination. */
    app.detached=0; app.close_pending=0; closed=0; detaches=0;
    sink_reset(); sink_delay_us=0; start_extract("/bigout2");
    assert(files_close_request(&app)==0 && detaches==1);
    for (unsigned i=0;!closed && i<20000;i++) turn();
    assert(closed==1 && sink_files()==4000 && sink_opens==sink_closes && !app.zip_job);
    assert(!strcmp(app.model.path,"/"));
    /* A program that cannot detach (the toolkit refused) keeps the question. */
    app.detached=0; app.close_pending=0; closed=0; detaches=0; detach_result=-1;
    sink_reset(); sink_delay_us=300; start_extract("/bigout3");
    assert(files_close_request(&app)==0 && detaches==1 && !app.detached && !app.close_pending && du_dialog_id(&ui)==206);
    du_dialog_close(&ui); event(DU_EV_DIALOG,206,0,NULL);
    for (unsigned i=0;!closed && i<5000;i++) turn();
    assert(closed==1);

    du_clip_bind(NULL,NULL); clip_destroy(&store);
    files_destroy(&app); fake_assert_clean();
    puts("PASS fx-extractprogress progress dialog after the delay, Cancel, close during the operation, handles, log, request count");
    return 0;
}
