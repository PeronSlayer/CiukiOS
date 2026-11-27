/* Real settings I/O, production profile lock, deterministic two-writer and
 * FAT destructive-rename failures. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/desktop/soundfont.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
static char settings[600];
static int failure,arrived[2],resume_writer[2],pause_writer;
enum {STAGE_SYNC=1,BACKUP_SYNC,RENAME_LOSS,INSTALLED_SYNC};
int __real_rename(const char *,const char *);
int __real_fsync(int);
int __wrap_rename(const char *from,const char *to)
{
    if(!strcmp(to,settings)) {
        if(pause_writer){assert(write(arrived[1],"a",1)==1);char c;assert(read(resume_writer[0],&c,1)==1);}
        if(failure==RENAME_LOSS) {
            /* fat_rename_replace can durably remove both names before its
             * publication fails. POSIX's atomic rename would hide this bug. */
            assert(!unlink(from));assert(!unlink(to));errno=EIO;return -1;
        }
    }
    return __real_rename(from,to);
}
int __wrap_fsync(int fd)
{
    char link[64],path[800];snprintf(link,sizeof(link),"/proc/self/fd/%d",fd);
    ssize_t n=readlink(link,path,sizeof(path)-1);assert(n>=0);path[n]=0;
    if((failure==STAGE_SYNC && strstr(path,"midi.cfg.new")) ||
       (failure==BACKUP_SYNC && strstr(path,"midi.cfg.bak")) ||
       (failure==INSTALLED_SYNC && !strcmp(path,settings))) {errno=EIO;return -1;}
    return __real_fsync(fd);
}
static void same(const struct sf_store *store,const struct sf_options *expected)
{
    struct sf_options got;assert(!sf_options_load(store,&got));
    assert(!memcmp(&got,expected,sizeof(got)));
}
static void writers(struct sf_store *store)
{
    struct sf_options old={.path="/old.sf2",.gain=23,.reverb=1},a={.path="/a.sf2",.gain=41},b={.path="/b.sf2",.gain=67,.chorus=1};
    assert(!sf_options_save(store,&old));assert(!pipe(arrived) && !pipe(resume_writer));
    pid_t pid=fork();assert(pid>=0);
    if(!pid){close(resume_writer[1]);pause_writer=1;int e=sf_options_save(store,&a);_exit(e ? 1 : 0);}
    char c;assert(read(arrived[0],&c,1)==1);
    /* A owns its closed/synced stage and the publication lock. B must not
     * unlink A's stage or publish anything while A is stopped at rename. */
    assert(sf_options_save(store,&b)==-EBUSY);same(store,&old);
    assert(write(resume_writer[1],"b",1)==1);int status;
    assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));same(store,&a);
    assert(!sf_options_save(store,&b));same(store,&b);
    close(arrived[0]);close(arrived[1]);close(resume_writer[0]);close(resume_writer[1]);
    puts("PASS MIDI settings writer interleaving: live-owner exclusion, own stage, synced publication, next writer succeeds");
}
static void recovery(struct sf_store *store)
{
    struct sf_options old={.path="/previous.sf2",.gain=33,.reverb=1,.chorus=1},next={.path="/next.sf2",.gain=82};
    char backup[620];snprintf(backup,sizeof(backup),"%s.bak",settings);
    unlink(settings);unlink(backup);assert(!sf_options_save(store,&old));
    const int points[]={STAGE_SYNC,RENAME_LOSS,BACKUP_SYNC};
    for(unsigned i=0;i<sizeof(points)/sizeof(*points);i++) {
        assert(!sf_options_save(store,&old));
        failure=points[i];assert(sf_options_save(store,&next)==-EIO);failure=0;
        same(store,&old);
    }
    /* Repeating the destructive failure when only the recovery copy exists
     * must not rotate/truncate that sole valid copy. */
    FILE *f=fopen(settings,"w");assert(f);fputs("damaged\n",f);fclose(f);
    failure=RENAME_LOSS;assert(sf_options_save(store,&next)==-EIO);failure=0;same(store,&old);
    assert(!sf_options_save(store,&next));same(store,&next);
    failure=INSTALLED_SYNC;assert(sf_options_save(store,&old)==-EIO);failure=0;
    same(store,&old); /* complete old or new snapshot, never partial defaults */
    f=fopen(settings,"w");assert(f);fputs("damaged\n",f);fclose(f);same(store,&next);
    assert(!unlink(settings));same(store,&next);
    assert(!sf_options_save(store,&old));same(store,&old);
    puts("PASS MIDI settings recovery: stage/backup sync failures, destructive FAT publication, sole-backup retention, installed sync failure, corrupt/missing primary");
}
int main(int argc,char **argv)
{
    assert(argc==3);snprintf(settings,sizeof(settings),"%s/midi.cfg",argv[1]);
    struct sf_store store={.settings=settings};
    if(!strcmp(argv[2],"writers"))writers(&store);else {assert(!strcmp(argv[2],"recovery"));recovery(&store);}
    return 0;
}
