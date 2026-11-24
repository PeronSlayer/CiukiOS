/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/areatest/settings_transaction.h"
#include <assert.h>
#include <stdlib.h>
#include "../../../apps/desktop/settings.h"
static uint64_t clock_ns=1000000000ull;
static struct access engine;
static void input(int code,int value)
{
    struct access_out out={0};clock_ns+=40000000ull;
    access_key(&engine,clock_ns,code,value,&out);assert(!out.confirm);
}
static void hold(int code,unsigned ms)
{
    input(code,1);clock_ns+=(uint64_t)ms*1000000ull;
    struct access_out out={0};access_tick(&engine,clock_ns,&out);assert(!out.confirm);input(code,0);
}
static void hotkeys(const struct at_settings_transaction *s)
{
    struct ciuki_settings cfg;cfg_defaults(&cfg);
    char data[65536];int fd=open(s->path,O_RDONLY);assert(fd>=0);ssize_t n=read(fd,data,sizeof(data));assert(n>0);close(fd);
    assert(!cfg_parse(&cfg,data,(size_t)n));
    const uint32_t flags[]={cfg.access.sticky,cfg.access.filter,cfg.access.toggle,cfg.access.mouse,cfg.access.contrast};
    for(unsigned i=0;i<5;i++)assert((flags[i]&ACC_HOTKEY) && !(flags[i]&(ACC_ON|ACC_CONFIRM)));
    access_init(&engine,&cfg.access,clock_ns);
    for(unsigned enabled=1;enabled<=2;enabled++) {
        for(unsigned i=0;i<5;i++){input(42,1);input(42,0);}
        assert(!!(engine.s.sticky&ACC_ON)==(enabled==1));
    }
    for(unsigned enabled=1;enabled<=2;enabled++){hold(54,8500);assert(!!(engine.s.filter&ACC_ON)==(enabled==1));}
    for(unsigned enabled=1;enabled<=2;enabled++){hold(69,5500);assert(!!(engine.s.toggle&ACC_ON)==(enabled==1));}
    for(unsigned feature=0;feature<2;feature++)for(unsigned enabled=1;enabled<=2;enabled++) {
        input(56,1);input(42,1);input(feature ? 311:69,1);input(feature ? 311:69,0);input(42,0);input(56,0);
        assert(!!((feature ? engine.s.contrast:engine.s.mouse)&ACC_ON)==(enabled==1));
    }
}
static void put(const char *path,const char *text) {FILE *f=fopen(path,"wb");assert(f);assert(fwrite(text,1,strlen(text),f)==strlen(text));assert(!fclose(f));}
int main(void) {
    char dir[]="/tmp/ciuki-settings-XXXXXX";assert(mkdtemp(dir));
    char path[192];snprintf(path,sizeof(path),"%s/settings",dir);
    static struct at_settings_transaction s;
    put(path,"# owner comment\nunknown=keep\npattern=3\n");assert(!chmod(path,0640));
    assert(!at_settings_save(&s,path));assert(at_settings_save(&s,path)==-EBUSY);
    /* Parse our exact on-disk baseline and exercise the production input
     * engine with the same keys/holds as cx2.access_keys, then roll back. */
    assert(!at_settings_access(&s));hotkeys(&s);
    put(path,"pattern=7\n");
    /* A pre-existing temporary is not ours: retain it and keep rollback armed. */
    put(s.temporary,"unrelated");assert(at_settings_restore(&s)==-EEXIST && s.active);
    assert(!unlink(s.temporary));assert(!at_settings_restore(&s) && !s.active);
    char data[80]={0};FILE *f=fopen(path,"rb");assert(f);assert(fread(data,1,sizeof(data)-1,f)==strlen("# owner comment\nunknown=keep\npattern=3\n"));assert(!fclose(f));
    assert(!strcmp(data,"# owner comment\nunknown=keep\npattern=3\n"));
    struct stat st;assert(!stat(path,&st) && (st.st_mode&0777)==0640);
    assert(!unlink(path));assert(!at_settings_save(&s,path));put(path,"new settings");assert(!at_settings_restore(&s));
    assert(stat(path,&st) && errno==ENOENT);
    /* Oversized and non-file inputs refuse before a transaction becomes active. */
    f=fopen(path,"wb");assert(f);for(unsigned i=0;i<65537;i++)fputc('x',f);fclose(f);
    assert(at_settings_save(&s,path)==-EFBIG && !s.active);assert(!unlink(path));
    assert(at_settings_save(&s,dir)<0 && !s.active);
    assert(!rmdir(dir));puts("PASS settings transactions: exact bytes/mode, absence, collision and bounds");
}
