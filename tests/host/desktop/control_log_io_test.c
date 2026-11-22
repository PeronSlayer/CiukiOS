/* SPDX-License-Identifier: MIT
 * Execute the native applet's positioned reader on a host fixture. */
#include "replay_base.h"
#include "host_socket_undef.h"
#undef IPPROTO_IP
#undef IPPROTO_TCP
#undef IPPROTO_UDP
#undef IPPROTO_ICMP
#undef SOCK_RAW
#include <netinet/in.h>
int cp_test_open(const char *,int,...);
ssize_t cp_test_pread(int,void *,size_t,off_t);
int cp_test_fputs(const char *,FILE *);
int cp_test_nanosleep(const struct timespec *,struct timespec *);
#define main cp_native_main
#define open cp_test_open
#define pread cp_test_pread
#define fputs cp_test_fputs
#define nanosleep cp_test_nanosleep
#include "../../../apps/control/main.c"
#undef main
#undef open
#undef pread
#undef fputs
#undef nanosleep
#include <assert.h>

/* ASan retains the native program store callbacks. Only the catalogue call
 * is exercised here; mutation/settings callbacks below must remain unused. */
static unsigned query_calls,query_sleeps,query_busy;
static int query_error;
static uint32_t query_op,query_game;
int ciuki_dosvm(uint32_t op,struct ciuki_dosvm_command *c)
{
    assert(op==query_op);
    struct ciuki_dosvm_command expected={.version=CIUKI_DOSVM_VERSION,.size=sizeof(*c)};
    expected.launch.game=query_game;assert(!memcmp(c,&expected,sizeof(*c)));
    query_calls++;
    if(query_busy || query_error) {
        if(query_busy){query_busy--;errno=EBUSY;}else errno=query_error;
        /* Even an unsuccessful provider may have written output fields. */
        c->changed=123;c->state=9;return -1;
    }
    c->changed=4096;c->state=1;return 0;
}
int cp_test_nanosleep(const struct timespec *delay,struct timespec *left)
{(void)left;assert(!delay->tv_sec && delay->tv_nsec==250000000);query_sleeps++;return 0;}
static void catalogue_busy_test(void)
{
    for(unsigned game=1;game<=DESK_GAME_COUNT;game++) {
        query_game=game;query_op=CIUKI_DOSVM_GAME_QUERY;
        query_busy=3;query_calls=query_sleeps=0;query_error=0;
        uint32_t bytes=0;
        assert(game_program(NULL,game,0,&bytes)==1 && bytes==4096);
        assert(query_calls==4 && query_sleeps==3);
        query_busy=1000;query_calls=query_sleeps=0;
        assert(game_program(NULL,game,0,&bytes)==-EBUSY);
        assert(query_calls==20 && query_sleeps==19);
        query_busy=0;query_error=EIO;query_calls=query_sleeps=0;
        assert(game_program(NULL,game,0,&bytes)==-EIO && query_calls==1 && !query_sleeps);
        query_error=0;query_busy=1;query_calls=query_sleeps=0;query_op=CIUKI_DOSVM_GAME_REMOVE;
        assert(game_program(NULL,game,1,&bytes)==-EBUSY && query_calls==1 && !query_sleeps);
    }
    puts("PASS catalogue queries: all five games retry transient EBUSY, bound persistent contention, preserve hard errors and immediate removal refusal");
}
void cfg_icon_forget(struct ciuki_settings *s,const char *name)
{(void)s;(void)name;assert(0);}
size_t cfg_format(const struct ciuki_settings *s,char *out,size_t cap)
{(void)s;(void)out;(void)cap;assert(0);return 0;}
int cfg_writer_submit(struct cfg_writer *w,const char *text,size_t length)
{(void)w;(void)text;(void)length;assert(0);return -1;}
int cfg_writer_result(struct cfg_writer *w,int *error)
{(void)w;(void)error;assert(0);return -1;}
void cp_settings_saved(struct cp_app *a,int error)
{(void)a;(void)error;assert(0);}
void cp_settings_reload_result(struct cp_app *a,int error)
{(void)a;(void)error;assert(0);}
void cp_settings_message(struct ciuki_message *m,uint32_t serial,unsigned request,int value,int flag)
{(void)m;(void)serial;(void)request;(void)value;(void)flag;assert(0);}
int du_window_queue(struct du_window *w,struct ciuki_message *m)
{(void)w;(void)m;assert(0);return -1;}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{(void)fd;(void)m;(void)flags;assert(0);return -1;}
const char *cp_program_package(unsigned game)
{(void)game;assert(0);return NULL;}
/* The font services table (apps/control/main.c) retains these references. */
uint32_t ciuki_syscall(uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f,uint32_t g)
{(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;assert(0);return (uint32_t)-1;}
uint32_t desk_w32_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{(void)in;(void)n;(void)out;(void)cap;(void)used;assert(0);return 0;}
int desk_w32_native_path(const char *p,char *o,size_t n)
{(void)p;(void)o;(void)n;assert(0);return -1;}
int desk_w32_windows_path(const char *p,char *o,size_t n)
{(void)p;(void)o;(void)n;assert(0);return -1;}
static unsigned state_records;
static char last_state_record[256];
int cp_test_fputs(const char *line, FILE *stream)
{
    assert(stream == stderr && strstr(line, "[control] display state="));
    state_records++; snprintf(last_state_record, sizeof(last_state_record), "%s", line); return 0;
}
int cp_system_thumbnail(const char *path, char *out, size_t size)
{ (void)out; (void)size; return !strcmp(path, "/system/wallpapers/Ciuk2.png"); }
static void state_log_test(void)
{
    static struct cp_main m;
    m.app.page = CP_DISPLAY; m.app.decode_wait = 1;
    strcpy(m.app.decode_path, "/system/wallpapers/Ciuk2.png");
    display_log(&m, "event");
    assert(state_records == 1 && strstr(last_state_record, "state=background decode=thumbnail ui_wait=event"));
    for (unsigned i = 0; i < 1000; i++) display_log(&m, "event");
    assert(state_records == 1);
    m.app.display_tab = CP_APPEARANCE; m.app.decode_cancelled = 1; display_log(&m, "event");
    assert(state_records == 2 && strstr(last_state_record, "state=appearance decode=cancelling"));
    m.app.decode_wait = m.app.decode_cancelled = 0; m.app.decode_done++; display_log(&m, "event");
    assert(state_records == 3 && strstr(last_state_record, "decode=idle"));
    m.app.page = CP_HOME; display_log(&m, "event"); display_log(&m, "event");
    assert(state_records == 4 && strstr(last_state_record, "state=closed"));
    m.app.page = CP_DISPLAY; m.app.display_tab = CP_SCREEN_SETTINGS; display_log(&m, "timer");
    assert(state_records == 5 && strstr(last_state_record, "state=settings") && strstr(last_state_record, "ui_wait=timer"));
    puts("PASS display state records: one per transition, 1000 idle calls emit none, cancel, completion, tabs and close");
}
static const char *fixture;
static const char *expected_log = CP_LOG_FILE; /* fx-folderids: the session's LOGS spelling */
static unsigned reads, interruptions, service_reads;
static int fail_open;
/* sec-sysvc: the SYSTEM log service. 0: ENOSYS (an older kernel: the
 * native applet reads the file), 1: serves the fixture, 2: EPERM. */
static int log_service;
int ciuki_system_log_read(unsigned scope,const char *name,uint32_t offset,void *buffer,size_t capacity,size_t *got,uint32_t *total)
{
    assert(scope==CIUKI_SYSTEM_LOG_MACHINE && !strcmp(name,"BOOT.LOG") && capacity<=CIUKI_SYSTEM_LOG_DATA_MAX && got && total);
    if (!log_service) { errno=ENOSYS; return -1; }
    if (log_service==2) { errno=EPERM; return -1; }
    service_reads++;
    int fd=open(fixture,O_RDONLY); assert(fd>=0);
    struct stat st; assert(!fstat(fd,&st)); *total=(uint32_t)st.st_size; *got=0;
    size_t want=offset<*total ? *total-offset : 0; if (want>capacity) want=capacity;
    ssize_t n=want ? pread(fd,buffer,want,offset) : 0; assert(n==(ssize_t)want); *got=(size_t)n;
    close(fd); return 0;
}
int cp_test_open(const char *path, int flags, ...)
{
    assert(!strcmp(path, expected_log));
    assert(flags == (O_RDONLY | O_CLOEXEC));
    if (fail_open) { errno=ENOENT; return -1; }
    return open(fixture,flags);
}
ssize_t cp_test_pread(int fd, void *out, size_t size, off_t offset)
{
    reads++;
    if (interruptions) { interruptions--; errno=EINTR; return -1; }
    if (size>97) size=97;
    return pread(fd,out,size,offset);
}
int main(int argc, char **argv)
{
    assert(argc==2); fixture=argv[1]; unsetenv("USERPROFILE"); state_log_test();catalogue_busy_test();
    static char actual[CP_LOG_BYTES], expected[CP_LOG_BYTES];
    size_t n; uint32_t total;
    FILE *f=fopen(fixture,"rb"); assert(f && !fseek(f,0,SEEK_END));
    long size=ftell(f); assert(size==320*1024);
    interruptions=2;
    for (uint32_t offset=0;offset<(uint32_t)size;offset+=CP_LOG_BYTES) {
        assert(!log_read(NULL,offset,actual,sizeof(actual),&n,&total));
        assert(total==(uint32_t)size && n<=sizeof(actual));
        assert(!fseek(f,(long)offset,SEEK_SET));
        assert(fread(expected,1,sizeof(expected),f)==n && !memcmp(actual,expected,n));
    }
    assert(reads>40 && !interruptions);
    assert(!log_read(NULL,total,actual,sizeof(actual),&n,&total) && !n);
    fail_open=1; assert(log_read(NULL,0,actual,sizeof(actual),&n,&total)==-ENOENT);
    /* The same pages through the SYSTEM log service, which an administrator
     * uses on a managed system volume; a standard user gets EPERM. */
    fail_open=0; log_service=1; unsigned file_reads=reads;
    for (uint32_t offset=0;offset<(uint32_t)size;offset+=CP_LOG_BYTES) {
        assert(!log_read(NULL,offset,actual,sizeof(actual),&n,&total));
        assert(total==(uint32_t)size && n<=sizeof(actual));
        assert(!fseek(f,(long)offset,SEEK_SET));
        assert(fread(expected,1,sizeof(expected),f)==n && !memcmp(actual,expected,n));
    }
    assert(reads==file_reads && service_reads==(unsigned)((size+CP_LOG_BYTES-1)/CP_LOG_BYTES));
    log_service=2; assert(log_read(NULL,0,actual,sizeof(actual),&n,&total)==-EPERM && reads==file_reads);
    /* fx-folderids round 2: an older kernel's file read names the LOGS folder
     * by its ID: the native folder in a native session, the layout-0 literal
     * in a layout-0 one (and a malformed native root is not a native session). */
    log_service=0;
    setenv("USERPROFILE","/CiukiOS/Users/Alice",1); expected_log="/CiukiOS/System/Logs/BOOT.LOG";
    assert(!log_read(NULL,0,actual,sizeof(actual),&n,&total) && total==(uint32_t)size);
    setenv("USERPROFILE","/Windows/Profiles/Alice",1); expected_log=CP_LOG_FILE;
    assert(!log_read(NULL,0,actual,sizeof(actual),&n,&total) && total==(uint32_t)size);
    setenv("USERPROFILE","/CiukiOS/Users/../Bob",1);
    assert(!log_read(NULL,0,actual,sizeof(actual),&n,&total) && total==(uint32_t)size);
    unsetenv("USERPROFILE");
    fclose(f);
    puts("PASS native boot log: fixed read-only path, complete 320 KiB in bounded pages, short reads, EINTR, EOF and missing file; SYSTEM log service pages, EPERM for a standard user; LOGS folder by ID on a native and a layout-0 session");
    return 0;
}
