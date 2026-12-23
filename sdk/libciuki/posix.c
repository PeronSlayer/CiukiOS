/* SPDX-License-Identifier: MIT */
#include <ciuki/runtime.h>
#include <ciuki/spawn.h>
#include <ciuki/surface.h>
#include <ciuki/devices.h>
#include <ciuki/display.h>
#include <ciuki/channel.h>
#include <ciuki/w32_transport.h> /* private copied-record implementation; not installed in the native SDK */
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include "../private/windows_path.h"

static int32_t result(struct _reent *r,uint32_t value) {
    int e=ciuki_error(value);if(e) { r->_errno=e;return -1; }return value;
}
#define RET(v) result(__getreent(),(v))
static uint32_t high(int64_t n) { return (uint64_t)n>>32; }
/* fx-f9update: the C runtime's file calls take a drive-letter path (E:\FILE,
 * E:/dir, C:) as the Windows C runtime does, respelled with the system drive
 * mapping before the call (../private/windows_path.h). Round 2: only a
 * leading drive prefix; any other '\' or ':' still reaches the kernel's
 * POSIX parser and fails with EINVAL (posix-subset.md). A buffer per path,
 * CIUKI_PATH_MAX bytes. */
#define NATIVE_PATH(r,p,buffer) do { int spelled_=cu_windows_path((p),(buffer),sizeof(buffer)); \
    if(spelled_<0) { (r)->_errno=-spelled_;return -1; }if(spelled_)(p)=(buffer); } while(0)
int _open_r(struct _reent *r,const char *path,int flags,int mode) { char native[CIUKI_PATH_MAX];NATIVE_PATH(r,path,native);return result(r,CU_CALL(OPEN,CU_PTR(path),flags,mode,0,0,0)); }
int open(const char *path,int flags,...) { int mode=0;if(flags&O_CREAT) { va_list ap;va_start(ap,flags);mode=va_arg(ap,int);va_end(ap); }return _open_r(__getreent(),path,flags,mode); }
int creat(const char *p,mode_t m) { return open(p,O_CREAT|O_WRONLY|O_TRUNC,m); }
/* POSIX permits short byte transfers. Keep each request within the kernel
 * ABI, including newlib's direct/unbuffered stdio requests. Do not complete
 * the transfer here: callers must still observe EINTR/EAGAIN and offsets. */
_ssize_t _read_r(struct _reent *r,int fd,void *buf,size_t n) { return result(r,CU_CALL(READ,fd,CU_PTR(buf),n>CIUKI_IO_MAX ? CIUKI_IO_MAX : n,0,0,0)); }
_ssize_t _write_r(struct _reent *r,int fd,const void *buf,size_t n) { return result(r,CU_CALL(WRITE,fd,CU_PTR(buf),n>CIUKI_IO_MAX ? CIUKI_IO_MAX : n,0,0,0)); }
ssize_t read(int f,void *b,size_t n) { return _read_r(__getreent(),f,b,n); }
ssize_t write(int f,const void *b,size_t n) { return _write_r(__getreent(),f,b,n); }
ssize_t pread(int f,void *b,size_t n,off_t off) { return RET(CU_CALL(PREAD,f,CU_PTR(b),n>CIUKI_IO_MAX ? CIUKI_IO_MAX : n,(uint32_t)off,high(off),0)); }
ssize_t pwrite(int f,const void *b,size_t n,off_t off) { return RET(CU_CALL(PWRITE,f,CU_PTR(b),n>CIUKI_IO_MAX ? CIUKI_IO_MAX : n,(uint32_t)off,high(off),0)); }
_off_t _lseek_r(struct _reent *r,int fd,_off_t off,int whence) { int64_t out;return result(r,CU_CALL(LSEEK64,fd,(uint32_t)off,high(off),whence,CU_PTR(&out),0))<0?-1:out; }
off_t lseek(int fd,off_t off,int whence) { return _lseek_r(__getreent(),fd,off,whence); }
int _close_r(struct _reent *r,int fd) { return result(r,CU_CALL(CLOSE,fd,0,0,0,0,0)); }
int close(int fd) { return _close_r(__getreent(),fd); }
int _fstat_r(struct _reent *r,int fd,struct stat *s) { return result(r,CU_CALL(FSTAT,fd,CU_PTR(s),0,0,0,0)); }
int fstat(int fd,struct stat *s) { return _fstat_r(__getreent(),fd,s); }
int _stat_r(struct _reent *r,const char *p,struct stat *s) { char native[CIUKI_PATH_MAX];NATIVE_PATH(r,p,native);return result(r,CU_CALL(STAT,CU_PTR(p),CU_PTR(s),0,0,0,0)); }
int stat(const char *p,struct stat *s) { return _stat_r(__getreent(),p,s); }
int _isatty_r(struct _reent *r,int fd) { struct stat s;if(_fstat_r(r,fd,&s)<0)return 0;r->_errno=ENOTTY;return 0; }
int isatty(int f) { return _isatty_r(__getreent(),f); }
int mkdir(const char *p,mode_t m) { struct _reent *r=__getreent();char native[CIUKI_PATH_MAX];NATIVE_PATH(r,p,native);return result(r,CU_CALL(MKDIR,CU_PTR(p),m,0,0,0,0)); }
int rmdir(const char *p) { struct _reent *r=__getreent();char native[CIUKI_PATH_MAX];NATIVE_PATH(r,p,native);return result(r,CU_CALL(RMDIR,CU_PTR(p),0,0,0,0,0)); }
int _rename_r(struct _reent *r,const char *a,const char *b) { char from[CIUKI_PATH_MAX],to[CIUKI_PATH_MAX];NATIVE_PATH(r,a,from);NATIVE_PATH(r,b,to);return result(r,CU_CALL(RENAME,CU_PTR(a),CU_PTR(b),0,0,0,0)); }
int rename(const char *a,const char *b) { return _rename_r(__getreent(),a,b); }
int _unlink_r(struct _reent *r,const char *p) { char native[CIUKI_PATH_MAX];NATIVE_PATH(r,p,native);return result(r,CU_CALL(UNLINK,CU_PTR(p),0,0,0,0,0)); }
int unlink(const char *p) { return _unlink_r(__getreent(),p); }
int remove(const char *p) { struct stat s;if(stat(p,&s)<0)return -1;return S_ISDIR(s.st_mode)?rmdir(p):unlink(p); }
int dup(int f) { return RET(CU_CALL(DUP,f,0,0,0,0,0)); }
int dup2(int a,int b) { return RET(CU_CALL(DUP2,a,b,0,0,0,0)); }
int _fcntl_r(struct _reent *r,int f,int cmd,int arg) { return result(r,CU_CALL(FCNTL,f,cmd,arg,0,0,0)); }
int _mkdir_r(struct _reent *r,const char *p,int mode) { char native[CIUKI_PATH_MAX];NATIVE_PATH(r,p,native);return result(r,CU_CALL(MKDIR,CU_PTR(p),mode,0,0,0,0)); }
int _wait_r(struct _reent *r,int *status) { return result(r,CU_CALL(WAITPID,-1,CU_PTR(status),0,0,0,0)); }
int fcntl(int f,int cmd,...) { uint32_t arg=0;if(cmd==F_DUPFD||cmd==F_DUPFD_CLOEXEC||cmd==F_SETFD||cmd==F_SETFL) { va_list ap;va_start(ap,cmd);arg=va_arg(ap,int);va_end(ap); }return RET(CU_CALL(FCNTL,f,cmd,arg,0,0,0)); }
int fsync(int f) { return RET(CU_CALL(FSYNC,f,0,0,0,0,0)); }
int ftruncate(int f,off_t n) { return RET(CU_CALL(FTRUNCATE,f,(uint32_t)n,high(n),0,0,0)); }
char *getcwd(char *p,size_t n) { if(!p||!n) { errno=EINVAL;return NULL; }return RET(CU_CALL(GETCWD,CU_PTR(p),n,0,0,0,0))<0?NULL:p; }
int chdir(const char *p) { struct _reent *r=__getreent();char native[CIUKI_PATH_MAX];NATIVE_PATH(r,p,native);return result(r,CU_CALL(CHDIR,CU_PTR(p),0,0,0,0,0)); }
int _getpid_r(struct _reent *r) { (void)r;return CU_CALL(GETPID,0,0,0,0,0,0); }
pid_t getpid(void) { return CU_CALL(GETPID,0,0,0,0,0,0); }
pid_t getppid(void) { return CU_CALL(GETPPID,0,0,0,0,0,0); }
pid_t waitpid(pid_t p,int *s,int o) { return RET(CU_CALL(WAITPID,p,CU_PTR(s),o,0,0,0)); }
pid_t wait(int *s) { return waitpid(-1,s,0); }
/* The kernel abandons a spawn with EINTR when a caught signal is pending, so
 * the handler runs on the way out; process creation is not an interruptible
 * operation in POSIX (fork/posix_spawn never fail with EINTR; Linux restarts
 * fork internally), so retry here. Bounded: a dying caller does not spin.
 * img34 QEMU end-to-end: sshd's session spawn failed "Interrupted system
 * call" when SIGCHLD of the previous session arrived. */
static uint32_t spawn_restart(uint32_t args)
{
    uint32_t r=0;
    for (unsigned i=0;i<64;i++) { r=CU_CALL(SPAWN,args,0,0,0,0,0); if (ciuki_error(r)!=EINTR) break; }
    return r;
}
ciuki_pid_t ciuki_spawn(const char *path,char *const argv[],char *const envp[],const struct ciuki_spawn_fd *fds,uint32_t count,uint32_t flags) {
    struct ciuki_spawn_args args={sizeof(args),CU_PTR(path),CU_PTR(argv),CU_PTR(envp),CU_PTR(fds),count,flags,0};
    return RET(spawn_restart(CU_PTR(&args)));
}
ciuki_pid_t ciuki_spawn_cwd(const char *path,char *const argv[],char *const envp[],const struct ciuki_spawn_fd *fds,uint32_t count,uint32_t flags,const char *cwd) {
    struct ciuki_spawn_cwd_args args={{sizeof(args),CU_PTR(path),CU_PTR(argv),CU_PTR(envp),CU_PTR(fds),count,flags,0},CU_PTR(cwd)};
    return RET(spawn_restart(CU_PTR(&args)));
}
void *mmap(void *hint,size_t len,int prot,int flags,int fd,off_t offset) {
    struct ciuki_mmap_args a={sizeof(a),CU_PTR(hint),len,prot,flags,fd,offset};
    uint32_t r=CU_CALL(MMAP,CU_PTR(&a),0,0,0,0,0);int e=ciuki_error(r);if(e)errno=e;
    return e?MAP_FAILED:(void *)(uintptr_t)r;
}
int munmap(void *p,size_t n) { return RET(CU_CALL(MUNMAP,CU_PTR(p),n,0,0,0,0)); }
int mprotect(void *p,size_t n,int prot) { return RET(CU_CALL(MPROTECT,CU_PTR(p),n,prot,0,0,0)); }
static uint32_t heap_origin,heap_high_water;
uint32_t ciuki_heap_high_water(void) { return __atomic_load_n(&heap_high_water,__ATOMIC_RELAXED); }
static void account_heap(uint32_t old,uint32_t next) {
    if(!heap_origin)heap_origin=old;
    if(next>=heap_origin&&next-heap_origin>heap_high_water)__atomic_store_n(&heap_high_water,next-heap_origin,__ATOMIC_RELAXED);
}
extern void __malloc_lock(struct _reent *),__malloc_unlock(struct _reent *);
void *_sbrk_r(struct _reent *r,ptrdiff_t inc) {
    __malloc_lock(r);
    uint32_t old=CU_CALL(BRK,0,0,0,0,0,0);int e=ciuki_error(old);
    int64_t next=(int64_t)old+inc;
    if(!e&&(next<=0||next>UINT32_MAX))e=ENOMEM;
    if(!e&&inc) { uint32_t changed=CU_CALL(BRK,(uint32_t)next,0,0,0,0,0);e=ciuki_error(changed); }
    if(!e)account_heap(old,(uint32_t)next);
    __malloc_unlock(r);if(e) { r->_errno=e;return (void *)-1; }return (void *)(uintptr_t)old;
}
void *sbrk(ptrdiff_t n) { return _sbrk_r(__getreent(),n); }
int brk(void *p) { struct _reent *r=__getreent();__malloc_lock(r);uint32_t old=CU_CALL(BRK,0,0,0,0,0,0);uint32_t out=ciuki_error(old)?old:CU_CALL(BRK,CU_PTR(p),0,0,0,0,0);if(!ciuki_error(out))account_heap(old,out);__malloc_unlock(r);int e=ciuki_error(out);if(e) { r->_errno=e;return -1; }return 0; }
int uname(struct utsname *u) { return RET(CU_CALL(UNAME,CU_PTR(u),0,0,0,0,0)); }
int getpagesize(void) { return CIUKI_PAGE_SIZE; }
long sysconf(int n) {
    switch(n) { case _SC_PAGESIZE:return CIUKI_SC_PAGESIZE_VALUE;case _SC_OPEN_MAX:return CIUKI_SC_OPEN_MAX_VALUE;
    case _SC_ARG_MAX:return CIUKI_SC_ARG_MAX_VALUE;case _SC_THREAD_KEYS_MAX:return CIUKI_SC_THREAD_KEYS_MAX_VALUE;
    case _SC_THREAD_STACK_MIN:return CIUKI_SC_THREAD_STACK_MIN_VALUE;default:errno=EINVAL;return -1; }
}
int ciuki_surface_create(uint32_t w,uint32_t h,uint32_t f) { return RET(CU_CALL(SURFACE_CREATE,w,h,f,0,0,0)); }
void *ciuki_surface_map(int f,int prot) { uint32_t r=CU_CALL(SURFACE_MAP,f,prot,0,0,0,0);int e=ciuki_error(r);if(e)errno=e;return e?MAP_FAILED:(void *)(uintptr_t)r; }
int ciuki_surface_info(int f,struct ciuki_surface_info *i) { return RET(CU_CALL(SURFACE_INFO,f,CU_PTR(i),0,0,0,0)); }
int ciuki_present(int d,int s,const struct ciuki_rect *r) { return RET(CU_CALL(PRESENT,d,s,CU_PTR(r),0,0,0)); }
int ciuki_display_accel(int d,const struct ciuki_accel_request *q) { return (int32_t)CU_CALL(DISPLAY_ACCEL,d,CU_PTR(q),0,0,0,0); }
int ciuki_display_accel_info(int d,uint32_t generation,struct ciuki_accel_info *out)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_QUERY,.generation=generation};
    return (int32_t)CU_CALL(DISPLAY_ACCEL,d,CU_PTR(&q),CU_PTR(out),0,0,0);
}
int ciuki_display_engine_info(int d,uint32_t generation,struct ciuki_display_engine_info *out)
{
    if (!out) return -EINVAL;
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_QUERY_ENGINE,
        .generation=generation,.colour=out->version,.background=out->size};
    return (int32_t)CU_CALL(DISPLAY_ACCEL,d,CU_PTR(&q),CU_PTR(out),0,0,0);
}
int ciuki_display_info(int d,struct ciuki_framebuffer_info *i) { return RET(CU_CALL(DISPLAY_INFO,d,CU_PTR(i),0,0,0,0)); }
int ciuki_display_commands(int d,uint32_t generation,struct ciuki_command_info *out)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_QUERY_COMMANDS,
        .generation=generation,.colour=1,.background=sizeof(*out)};
    return (int32_t)CU_CALL(DISPLAY_ACCEL,d,CU_PTR(&q),CU_PTR(out),0,0,0);
}
int ciuki_display_batch(int d,const void *blob,uint32_t bytes,struct ciuki_batch_reply *out)
{
    if (!out) return -EINVAL;
    *out=(struct ciuki_batch_reply){.size=sizeof(*out),.version=1};
    struct ciuki_batch_submit envelope={.size=sizeof(envelope),.version=1,.input_address=CU_PTR(blob),
        .input_bytes=bytes,.reply_address=CU_PTR(out),.reply_bytes=sizeof(*out)};
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_BATCH};
    return (int32_t)CU_CALL(DISPLAY_ACCEL,d,CU_PTR(&q),CU_PTR(&envelope),0,0,0);
}
int ciuki_display_fence(int d,uint64_t fence,uint16_t action,uint32_t timeout,struct ciuki_batch_reply *out)
{
    if (!out) return -EINVAL;
    struct ciuki_fence_control envelope={.size=sizeof(envelope),.version=1,.action=action,.fence=fence,
        .timeout_ms=timeout,.reply_address=CU_PTR(out),.reply_bytes=sizeof(*out)};
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_FENCE};
    return (int32_t)CU_CALL(DISPLAY_ACCEL,d,CU_PTR(&q),CU_PTR(&envelope),0,0,0);
}
int ciuki_batch_surface_info(int display,int surface,struct ciuki_batch_surface_info *out)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_QUERY_SURFACE,
        .colour=1,.background=sizeof(*out),.rect={.src_x=surface}};
    return (int32_t)CU_CALL(DISPLAY_ACCEL,display,CU_PTR(&q),CU_PTR(out),0,0,0);
}
int ciuki_input_read(int d,struct ciuki_input_event *e,uint32_t n) { return RET(CU_CALL(INPUT_READ,d,CU_PTR(e),n,0,0,0)); }
int ciuki_channel_pair(int fds[2]) { return RET(CU_CALL(CHANNEL_PAIR,CU_PTR(fds),0,0,0,0,0)); }
int pipe(int fds[2]) { return RET(CU_CALL(CHANNEL_PAIR,CU_PTR(fds),CIUKI_CHANNEL_PIPE,0,0,0,0)); }
int ciuki_channel_send(int f,const struct ciuki_message *m,uint32_t flags) { return RET(CU_CALL(CHANNEL_SEND,f,CU_PTR(m),flags,0,0,0)); }
int ciuki_channel_recv(int f,struct ciuki_message *m,uint32_t flags) { return RET(CU_CALL(CHANNEL_RECV,f,CU_PTR(m),flags,0,0,0)); }
int ciuki_desktop_connect(uint32_t timeout_ms)
{
    struct ciuki_w32_service_args a={.header={1,sizeof(a),W32_SERVICE,0},
        .action=W32_SVC_RECONNECT,.service=W32_SERVICE_DESKTOP,.pid=timeout_ms};
    if (RET(CU_CALL(W32,CU_PTR(&a),sizeof(a),0,0,0,0))<0) return -1;
    if (!a.error && a.result) return (int)a.endpoint;
    errno=a.error==1460 ? ETIMEDOUT : a.error==5 ? EACCES :
        a.error==995 ? EINTR : a.error==8 ? ENOMEM : a.error==4 ? EMFILE : EIO;
    return -1;
}
int ciuki_wait_word(uint32_t *w,uint32_t e,const struct ciuki_timespec *d,int clock) { return RET(CU_CALL(WAIT_WORD,CU_PTR(w),e,CU_PTR(d),clock,0,0)); }
int ciuki_wake_word(uint32_t *w,uint32_t n) { return RET(CU_CALL(WAKE_WORD,CU_PTR(w),n,0,0,0,0)); }

struct ciuki_DIR { int fd;struct dirent record; };
DIR *fdopendir(int fd) { struct stat s;if(fstat(fd,&s)<0)return NULL;if(!S_ISDIR(s.st_mode)) { errno=ENOTDIR;return NULL; }DIR *d=malloc(sizeof(*d));if(d)d->fd=fd;return d; }
DIR *opendir(const char *p) { int f=open(p,O_RDONLY|O_DIRECTORY|O_CLOEXEC);if(f<0)return NULL;DIR *d=fdopendir(f);if(!d) { int e=errno;close(f);errno=e; }return d; }
struct dirent *readdir(DIR *d) {
    if(!d) { errno=EINVAL;return NULL; }
    int n=RET(CU_CALL(GETDENTS,d->fd,CU_PTR(&d->record),sizeof(d->record),0,0,0));
    if(n<=0)return NULL;
    if(n!=(int)sizeof(d->record)||d->record.d_reclen!=sizeof(d->record)||d->record.d_namlen>CIUKI_NAME_MAX||d->record.d_name[d->record.d_namlen]) { errno=EIO;return NULL; }
    return &d->record;
}
void rewinddir(DIR *d) { if(!d)errno=EINVAL;else (void)lseek(d->fd,0,SEEK_SET); }
int closedir(DIR *d) { if(!d) { errno=EINVAL;return -1; }int r=close(d->fd);free(d);return r; }
int dirfd(DIR *d) { if(!d) { errno=EINVAL;return -1; }return d->fd; }
static pthread_mutex_t temp_lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned temp_counter;
int mkstemp(char *name) {
    size_t n=strlen(name);if(n<6||strcmp(name+n-6,"XXXXXX")) { errno=EINVAL;return -1; }
    if(pthread_mutex_lock(&temp_lock)) { errno=EIO;return -1; }
    int fd=-1;for(unsigned attempt=0;attempt<10000;++attempt) {
        unsigned k=(++temp_counter+(unsigned)getpid()*2654435761u);
        for(unsigned i=0;i<6;++i) { name[n-1-i]="abcdefghijklmnopqrstuvwxyz0123456789"[k%36];k/=36; }
        fd=open(name,O_CREAT|O_EXCL|O_RDWR,0600);if(fd>=0||errno!=EEXIST)break;
    }
    if(pthread_mutex_unlock(&temp_lock)) { if(fd>=0)close(fd);errno=EIO;return -1; }return fd;
}
/* mkdtemp beside mkstemp: newlib defines both in one object (mktemp.c), so
 * a program using mkdtemp would pull a second mkstemp into the link. */
char *mkdtemp(char *name) {
    size_t n=name?strlen(name):0;if(n<6||strcmp(name+n-6,"XXXXXX")) { errno=EINVAL;return NULL; }
    if(pthread_mutex_lock(&temp_lock)) { errno=EIO;return NULL; }
    int ok=0;for(unsigned attempt=0;attempt<10000;++attempt) {
        unsigned k=(++temp_counter+(unsigned)getpid()*2654435761u);
        for(unsigned i=0;i<6;++i) { name[n-1-i]="abcdefghijklmnopqrstuvwxyz0123456789"[k%36];k/=36; }
        if(!mkdir(name,0700)) { ok=1;break; }if(errno!=EEXIST)break;
    }
    int e=errno;if(pthread_mutex_unlock(&temp_lock)) { if(ok)rmdir(name);errno=EIO;return NULL; }
    if(!ok) { errno=e;return NULL; }return name;
}
/* sec-user-05 (user-security-contract.md 8.2, A1-10): temporaries go in the
 * session's private directory, TMPDIR, which the kernel launch generates as
 * <committed profile>/Local Settings/Temp and the desktop forwards; its
 * missing components are created inside the profile. Only a profile-less
 * process (SYSTEM tools, pre-logon bootstrap) keeps P_tmpdir, which the
 * kernel path policy leaves writable to administrators alone. */
static const char *temp_directory(void)
{
    const char *d=getenv("TMPDIR");
    return d && d[0]=='/' && strlen(d)<200 && !strstr(d,"/../") && !strstr(d,"/./") ? d : "/tmp";
}
static int temp_ready(const char *dir)
{
    char path[200];size_t n=strlen(dir);if(n>=sizeof(path)) { errno=ENAMETOOLONG;return -1; }
    memcpy(path,dir,n+1);
    for(size_t i=1;i<=n;i++) {
        if(i<n&&path[i]!='/')continue;
        if(path[i-1]=='/')continue;
        char c=path[i];path[i]=0;struct stat st;int failed=0;
        if(!stat(path,&st)) { if(!S_ISDIR(st.st_mode)) { errno=ENOTDIR;failed=1; } }
        else if(errno!=ENOENT||(mkdir(path,0700)&&errno!=EEXIST))failed=1;
        path[i]=c;if(failed)return -1;
    }
    return 0;
}
FILE *tmpfile(void) {
    char name[256];const char *dir=temp_directory();
    if(temp_ready(dir))return NULL;
    snprintf(name,sizeof(name),"%s/ciuki-XXXXXX",dir);int fd=mkstemp(name);if(fd<0)return NULL;
    if(unlink(name)<0) { int e=errno;close(fd);errno=e;return NULL; }
    FILE *f=fdopen(fd,"w+b");if(!f) { int e=errno;close(fd);errno=e; }return f;
}
char *tmpnam(char *out) {
    static char buffer[L_tmpnam];if(!out)out=buffer;
    if(pthread_mutex_lock(&temp_lock)) { errno=EIO;return NULL; }
    unsigned counter=++temp_counter;int e=pthread_mutex_unlock(&temp_lock);if(e) { errno=e;return NULL; }
    snprintf(out,L_tmpnam,"%s/c%lx-%lx",temp_directory(),(unsigned long)getpid(),(unsigned long)counter);return out;
}

int ciuki_devices(struct ciuki_devices_info *i) { return RET(CU_CALL(DEVICES,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_firmware_inventory(struct ciuki_firmware_page *i) { return RET(CU_CALL(DEVICES,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_hardware_inventory(struct ciuki_hardware_info *i) { return RET(CU_CALL(DEVICES,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_driver_catalog(struct ciuki_driver_catalog *i) { return RET(CU_CALL(DEVICES,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_device_children(struct ciuki_device_children *i) { return RET(CU_CALL(DEVICES,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_device_children_page(struct ciuki_device_children_page *i) { return RET(CU_CALL(DEVICES,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_driver_control(struct ciuki_driver_control *i) { return RET(CU_CALL(DRIVER_CONTROL,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_isa_device(struct ciuki_isa_device *i) { return RET(CU_CALL(ISA_DEVICE,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_isa_resources(struct ciuki_isa_resources *i) { return RET(CU_CALL(ISA_DEVICE,CU_PTR(i),sizeof(*i),0,0,0,0)); }
int ciuki_ndis_device(struct ciuki_ndis_device *i) { return RET(CU_CALL(NDIS_DEVICE,CU_PTR(i),sizeof(*i),0,0,0,0)); }   /* fx-ndis round 31 */
int ciuki_pccard(struct ciuki_pccard_control *i) { return RET(CU_CALL(PCCARD,CU_PTR(i),sizeof(*i),0,0,0,0)); }   /* fx-cardbus: call 107 */
int ciuki_display_recovery_query(struct ciuki_display_recovery *i) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_RECOVERY_QUERY,CU_PTR(i),0,0,0,0); }
int ciuki_display_recovery_retry(struct ciuki_display_recovery *i) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_RECOVERY_RETRY,CU_PTR(i),0,0,0,0); }
int ciuki_display_language(unsigned language) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_LANGUAGE,language,0,0,0,0); }   /* fx-chromerec Part 10 */
int ciuki_display_query(struct ciuki_display_info *i) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_QUERY,CU_PTR(i),0,0,0,0); }
int ciuki_display_monitor(struct ciuki_monitor_info *i) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_MONITOR,CU_PTR(i),0,0,0,0); }
int ciuki_display_refresh(struct ciuki_display_refresh *i) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_REFRESH,CU_PTR(i),0,0,0,0); }
int ciuki_display_refresh_request(struct ciuki_display_refresh *i) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_REFRESH_REQUEST,CU_PTR(i),0,0,0,0); }
int ciuki_display_set(uint16_t id) { return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_SET,id,0,0,0,0); }
int ciuki_display_set_refresh(uint16_t id,uint32_t rate)
{
    struct ciuki_display_refresh q={.version=CIUKI_MONITOR_VERSION,.size=sizeof(q),.mode_id=id,.current_millihz=rate};
    return (int32_t)CU_CALL(DISPLAY,CIUKI_DISPLAY_SET_REFRESH,CU_PTR(&q),0,0,0,0);
}
