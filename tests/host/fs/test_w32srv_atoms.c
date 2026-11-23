/* fx-w32fix: the w32srv window directory (apps/w32srv/directory.c: atoms,
 * the HWND reservation and the lazy 2 s checkpoint) on the production
 * FAT32/VFS code, through a wr_io that issues exactly what
 * apps/w32srv/posix_io.c issues:
 *   read  : open O_RDONLY, fstat, read whole file, close
 *   write : open O_WRONLY|O_CREAT|O_TRUNC, write, close
 *   patch : open O_WRONLY, lseek, write, close
 *   sync  : open O_RDWR, fsync, close
 * Every device FLUSH the fake disk receives is counted per step.
 *
 * The scenario is the first Win32 launch of acc-desktop-cd on image
 * a7530f8447db02dc (c159308e5): CDPLAYER.EXE joins (W32R_CLIENT: the client
 * marker atom), then its first CreateWindow("STATIC") registers user32's
 * ten predefined classes (sdk/win32/user32/controls.c
 * u32_controls_register), ten sequential local ATOM_ADD requests. On that
 * image every atom_add took 0.5-3 s, so the lazy checkpoint ran between
 * them and each add after a checkpoint truncated SERVICE.CRD: a FAT
 * truncation publishes with device barriers. Windows keeps atoms in memory
 * only; execution-abi.md (fx-q3resp amendment 1) promises atom deltas into
 * the VFS cache without fsync or barriers.
 *
 * Asserted: no ATOM_ADD (client marker included) and no HWND reservation
 * issues a device flush; a checkpoint issues exactly its two fsyncs (no
 * truncation barriers); a process crash (no flush, no checkpoint) followed by
 * a restart from the same cache finds every acknowledged atom and never
 * reuses an atom or HWND id; the journal stays bounded (compaction).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vfs.h"
#include "fake.h"
#include "../../../apps/w32srv/registry.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
/* MEASURE: report the costs without asserting them (the pre-fix baseline). */
#ifdef MEASURE
#define COST(x) do { if (!(x)) printf("cost-violation %s:%d: %s\n",__FILE__,__LINE__,#x); } while (0)
#else
#define COST(x) CHECK(x)
#endif
#define DIR "C:/WINDOWS/"
#define PID 12u
static struct fake f;
static struct block_cache cache;
static struct fat_volume vol;
static struct vfs space;
static struct vfs_table t;
static unsigned truncating_writes; /* write() calls on an existing non-empty file */
static unsigned creating_writes;   /* write() calls that create the file (once per slot/journal) */
static unsigned sync_calls, sync_flushes; /* io_sync calls and the device flushes inside them */
static int trace; /* argv[2]=="trace": the flushes of every I/O call */
static void traced(const char *op, const char *name, unsigned flushes, size_t bytes) {
    if (trace) printf("io %s %s bytes=%zu flushes=%u\n",op,name,bytes,f.flushes-flushes);
}

static void path(char *out, size_t cap, const char *name) { CHECK(strlen(name)<64); snprintf(out,cap,DIR "%s",name); }
static int io_read(void *o, const char *name, uint8_t **out, size_t *size) {
    (void)o; char p[96]; path(p,sizeof(p),name); *out=NULL; *size=0;
    int h=vfs_open(&t,p,VFS_READ,VFS_DENY_NONE,0);
    if (h==-FS_ENOENT) return 0;
    if (h<0) return -1;
    struct fat_entry st; uint64_t position;
    if (vfs_handle_stat(&t,h,&st,&position)) { vfs_close(&t,h); return -1; }
    if ((uint64_t)st.size>W32R_TEXT+40) { vfs_close(&t,h); return 1; } /* posix_io.c: oversized reads as empty */
    uint8_t *b=malloc(st.size ? st.size : 1); CHECK(b);
    size_t at=0;
    while (at<st.size) {
        size_t done=0; int e=vfs_read(&t,h,b+at,st.size-at,&done);
        if (e || !done) { free(b); vfs_close(&t,h); return -1; }
        at+=done;
    }
    if (vfs_close(&t,h)) { free(b); return -1; }
    *out=b; *size=st.size; return 1;
}
static int io_write(void *o, const char *name, const void *data, size_t n) {
    (void)o; char p[96]; path(p,sizeof(p),name);
    int probe=vfs_open(&t,p,VFS_READ,VFS_DENY_NONE,0);
    if (probe>=0) {
        struct fat_entry st; uint64_t position;
        if (!vfs_handle_stat(&t,probe,&st,&position) && st.size) truncating_writes++;
        vfs_close(&t,probe);
    } else creating_writes++;
    unsigned flushes=f.flushes;
    int h=vfs_open(&t,p,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);
    if (h<0) return -1;
    traced("write:open(O_TRUNC)",name,flushes,0); flushes=f.flushes;
    size_t at=0;
    while (at<n) {
        size_t done=0; int e=vfs_write(&t,h,(const uint8_t *)data+at,n-at,&done);
        if (e || !done) { vfs_close(&t,h); return -1; }
        at+=done;
    }
    int e=vfs_close(&t,h); traced("write:data+close",name,flushes,n); return e ? -1 : 0;
}
static int io_patch(void *o, const char *name, size_t off, const void *data, size_t n) {
    (void)o; char p[96]; path(p,sizeof(p),name);
    unsigned flushes=f.flushes;
    int h=vfs_open(&t,p,VFS_WRITE,VFS_DENY_NONE,0);
    if (h<0) return -1;
    uint64_t position;
    if (vfs_seek(&t,h,(int64_t)off,VFS_SEEK_SET,&position) || position!=off) { vfs_close(&t,h); return -1; }
    size_t at=0;
    while (at<n) {
        size_t done=0; int e=vfs_write(&t,h,(const uint8_t *)data+at,n-at,&done);
        if (e || !done) { vfs_close(&t,h); return -1; }
        at+=done;
    }
    int e=vfs_close(&t,h); traced("patch",name,flushes,n); return e ? -1 : 0;
}
static int io_sync(void *o, const char *name) {
    (void)o; char p[96]; path(p,sizeof(p),name);
    unsigned flushes=f.flushes;
    int h=vfs_open(&t,p,VFS_READ|VFS_WRITE,VFS_DENY_NONE,0);
    if (h<0) return -1;
    int e=vfs_commit(&t,h);
    if (vfs_close(&t,h)) e=-1;
    sync_calls++; sync_flushes+=f.flushes-flushes;
    traced("sync",name,flushes,0); return e ? -1 : 0;
}
static void io_log(void *o, const char *line) { (void)o; printf("log: %s\n",line); }
static const struct wr_io disk_io={NULL,io_read,io_write,io_patch,io_sync,io_log};

/* wr_user_start (apps/w32srv/security_io.c) without the PROFILE RPC: the
 * session-only server, empty hives, the directory loaded from the disk. */
static struct wr_server server;
static void start(uint64_t now) {
    memset(&server,0,sizeof(server)); server.io=disk_io; server.now=now; server.session_only=1;
    server.subject.uid=1000; server.subject.session=1;
    for (unsigned h=0;h<4;h++) {
        server.roots[h]=wr_add_key(&server,NULL,h==0 ? "HKLM" : h==1 ? "HKU" : h==2 ? "HKCC" : "HKDD",h);
        CHECK(server.roots[h]);
    }
    CHECK(wr_directory_init(&server));
}
static uint32_t atom(unsigned op, unsigned local, const char *name, uint32_t key, uint32_t *id) {
    struct w32r_request r={.version=1,.op=op,.key=key,.index=local};
    struct w32r_reply out; memset(&out,0,sizeof(out));
    static uint8_t bytes[W32R_DATA+W32R_NAME];
    uint32_t e=wr_directory_call(&server,PID,&r,name,NULL,&out,bytes);
    if (!e && id) *id=out.key;
    return e;
}
static size_t file_size(const char *name) {
    uint8_t *b=NULL; size_t n=0; int s=io_read(NULL,name,&b,&n); free(b);
    return s>0 ? n : 0;
}
/* The ten classes of u32_controls_register in its order (controls.c
 * class_names, then the dialog, menu and MDI client classes). */
static const char *const classes[]={"Button","Edit","Static","ListBox","ScrollBar","ComboBox","ComboLBox",
                                    "#32770","#32768","MDICLIENT"};
#define CLASSES (sizeof(classes)/sizeof(*classes))

/* fx-w32fix round 2 (lead decision 2): the registry service's hive commit
 * (apps/w32srv/storage.c wr_commit, used by registry#35 for SYSTEM.CRG and
 * every USER.CRG) on the same FAT32/VFS. Before this round every commit
 * after a slot's first rewrote it with write (O_TRUNC): the truncation's
 * publication barriers came on top of the two fsyncs. Now an existing slot
 * is rewritten in place; a record that shrinks leaves a stale tail the
 * loader ignores (declared length). A hive of about 60 KiB of text, twelve
 * commits each after one changed value, then one after half its values
 * were removed. */
static void hive_commits(void) {
    static struct wr_server h; memset(&h,0,sizeof(h)); h.io=disk_io;
    h.roots[0]=wr_add_key(&h,NULL,"HKLM",0); CHECK(h.roots[0]);
    struct wr_key *software=wr_add_key(&h,h.roots[0],"Software",0); CHECK(software);
    struct wr_key *vendors[300];
    for (unsigned i=0;i<300;i++) {
        char name[32]; snprintf(name,sizeof(name),"Vendor%03u",i); vendors[i]=wr_add_key(&h,software,name,0); CHECK(vendors[i]);
        for (unsigned v=0;v<4;v++) {
            char value[16], data[48]; snprintf(value,sizeof(value),"Value%u",v); snprintf(data,sizeof(data),"C:\\Program Files\\Vendor%03u\\%u",i,v);
            CHECK(!wr_put(&h,vendors[i],value,1,data,(uint32_t)strlen(data)+1));
        }
    }
    unsigned creating=0, steady=0, steady_flushes=0, steady_outside=0, steady_truncations=0, worst=0;
    for (unsigned c=0;c<13;c++) {
        char data[32]; snprintf(data,sizeof(data),"commit %u",c);
        if (c==12) for (unsigned i=0;i<300;i+=2) for (unsigned v=0;v<4;v++) { char value[16]; snprintf(value,sizeof(value),"Value%u",v); CHECK(!wr_remove_value(&h,vendors[i],value)); }
        CHECK(!wr_put(&h,vendors[7],"Changed",1,data,(uint32_t)strlen(data)+1));
        unsigned before=f.flushes, writes=truncating_writes, created=creating_writes, inside=sync_flushes;
        CHECK(!wr_commit(&h,0));
        unsigned flushes=f.flushes-before, outside=flushes-(sync_flushes-inside), truncations=truncating_writes-writes;
        if (trace || c<3 || c==12) printf("step hive_commit=%u flushes=%u flushes_outside_fsync=%u truncating_writes=%u creating_writes=%u\n",
                                          c,flushes,outside,truncations,creating_writes-created);
        if (creating_writes!=created) { creating++; continue; }
        steady++; steady_flushes+=flushes; steady_outside+=outside; steady_truncations+=truncations; if (flushes>worst) worst=flushes;
    }
    printf("RESULT hive commits on FAT32: %u creating a slot, %u on existing slots: %u flushes (%u outside the fsyncs, worst %u per commit), truncating_writes=%u\n",
           creating,steady,steady_flushes,steady_outside,worst,steady_truncations);
    COST(creating==2 && !steady_truncations && !steady_outside);
    /* The last record is shorter than its slot file: it loads (declared length). */
    size_t slot_bytes=file_size(h.hive[0].slot ? "SYSTEM.CRG.1" : "SYSTEM.CRG.0");
    printf("step hive shrunk: record=%zu slot file=%zu\n",40+h.hive[0].text,slot_bytes);
#ifndef MEASURE
    CHECK(slot_bytes>40+h.hive[0].text);
#endif
    static struct wr_server c; memset(&c,0,sizeof(c)); c.io=disk_io;
    CHECK(wr_load_hive(&c,0) && c.hive[0].sequence==h.hive[0].sequence);
    struct wr_key *k=wr_walk(&c,0,"Software\\Vendor007"); CHECK(k && !wr_walk(&c,0,"Software\\Vendor007\\Missing"));
    struct wr_key *odd=wr_walk(&c,0,"Software\\Vendor001"), *even=wr_walk(&c,0,"Software\\Vendor002");
    CHECK(odd && odd->values && even && !even->values);
    wr_destroy(&c); wr_destroy(&h);
}

int main(int argc, char **argv) {
    CHECK(argc==2 || argc==3); trace=argc==3 && !strcmp(argv[2],"trace");
    CHECK(!fake_open(&f,argv[1]));
    CHECK(!cache_init(&cache,4u*1024u*1024u));
    cache.writer_online=true; /* the guest's storage-writer owns ordered write-back */
    vfs_init(&space);
    CHECK(!fat_mount(&vol,&cache,&f.dev,0,f.dev.capacity,false) && vol.type==32);
    CHECK(!fat_enable_write(&vol) && !vol.readonly);
    CHECK(!vfs_attach(&space,2,&vol));
    CHECK(!vfs_table_init(&space,&t,2));

    /* A session that already ran: its directory has a checkpoint and a
     * journal file with content (the state at every later program start). */
    start(1000);
    CHECK(!wr_client_join(&server,7)); /* the desktop's client marker */
    uint32_t global=0; CHECK(!atom(W32R_ATOM_ADD,0,"Shell_TrayWnd",0,&global));
    server.now=3100; CHECK(!wr_tick(&server,server.now));
    CHECK(file_size("SERVICE.CRS.0") && file_size("SERVICE.CRD"));

    /* CDPLAYER.EXE: the client marker, then ten class atoms, each one more
     * than 2 s after the previous one, so the lazy checkpoint runs between
     * every pair (the interleave of the failing run). */
    uint64_t now=10000; server.now=now;
    unsigned before=f.flushes, writes=truncating_writes;
    CHECK(!wr_client_join(&server,PID));
    unsigned join_flushes=f.flushes-before, join_truncations=truncating_writes-writes;
    unsigned add_flushes[CLASSES], add_truncations[CLASSES];
    unsigned tick_flushes[CLASSES], tick_syncs[CLASSES], tick_other[CLASSES], tick_truncations[CLASSES], tick_creations[CLASSES];
    uint32_t ids[CLASSES];
    for (unsigned i=0;i<CLASSES;i++) {
        now+=2100; server.now=now;
        before=f.flushes; writes=truncating_writes; unsigned calls=sync_calls, inside=sync_flushes, created=creating_writes;
        CHECK(!wr_tick(&server,now)); tick_creations[i]=creating_writes-created;
        tick_flushes[i]=f.flushes-before; tick_syncs[i]=sync_calls-calls;
        tick_other[i]=tick_flushes[i]-(sync_flushes-inside); tick_truncations[i]=truncating_writes-writes;
        before=f.flushes; writes=truncating_writes;
        CHECK(!atom(W32R_ATOM_ADD,1,classes[i],0,&ids[i]));
        add_flushes[i]=f.flushes-before; add_truncations[i]=truncating_writes-writes;
    }
    for (unsigned i=0;i<CLASSES;i++)
        printf("step atom_add class=%s id=%#x flushes=%u truncating_writes=%u | checkpoint before it: flushes=%u fsyncs=%u flushes_outside_fsync=%u truncating_writes=%u creating_writes=%u\n",
               classes[i],ids[i],add_flushes[i],add_truncations[i],tick_flushes[i],tick_syncs[i],tick_other[i],tick_truncations[i],tick_creations[i]);
    printf("step client_join flushes=%u truncating_writes=%u\n",join_flushes,join_truncations);
    unsigned total_add=join_flushes;
    for (unsigned i=0;i<CLASSES;i++) total_add+=add_flushes[i];
    printf("RESULT atom_add device flushes=%u (client marker + %zu classes)\n",total_add,CLASSES);
    COST(!join_flushes && !join_truncations);
    for (unsigned i=0;i<CLASSES;i++) COST(!add_flushes[i] && !add_truncations[i]);
    /* Each checkpoint between the adds (one after every journaled add; the
     * integer atoms #32770/#32768 change nothing): its two fsyncs, no
     * truncation, and no flush outside them, except the one checkpoint that
     * creates SERVICE.CRS.1 (a FAT file creation, once per profile). */
    unsigned creations=0;
    for (unsigned i=0;i<CLASSES;i++) {
        if (!tick_syncs[i] && !tick_flushes[i]) continue;
        creations+=tick_creations[i];
        COST(tick_syncs[i]==2 && !tick_truncations[i] && (!tick_other[i] || tick_creations[i]==1));
    }
    COST(creations==1);

    /* The main window (complete record, fx-w32first), its title, and an HWND
     * reservation block (wr_new_id journals one record per 1024) cost no
     * flush on the request either: windows wait for the lazy checkpoint. */
    before=f.flushes; writes=truncating_writes;
    {
        struct w32r_window v={.pid=PID,.tid=35,.class_atom=ids[2],.flags=0x00ca0000u};
        struct w32r_request r={.version=1,.op=W32R_WINDOW_ALLOC,.index=35,.type=ids[2],.flags=0x00ca0000u,.data_bytes=sizeof(v)};
        struct w32r_reply out; memset(&out,0,sizeof(out)); static uint8_t bytes[W32R_DATA+W32R_NAME];
        CHECK(!wr_directory_call(&server,PID,&r,"CD Player",&v,&out,bytes) && out.key);
        v.hwnd=out.key; uint8_t record[sizeof(v)+16]; memcpy(record,&v,sizeof(v)); memcpy(record+sizeof(v),"CD Player 2",12);
        struct w32r_request set={.version=1,.op=W32R_WINDOW_SET,.key=out.key,.data_bytes=(uint32_t)(sizeof(v)+12)};
        CHECK(!wr_directory_call(&server,PID,&set,"",record,&out,bytes));
    }
    for (unsigned i=0;i<1100;i++) CHECK(wr_new_id(&server));
    printf("step window_alloc+set+1100 hwnd ids flushes=%u truncating_writes=%u\n",f.flushes-before,truncating_writes-writes);
    COST(f.flushes==before && truncating_writes==writes);

    /* Process crash: no wr_flush, no checkpoint; restart from the cache. */
    uint32_t next_hwnd=wr_new_id(&server); CHECK(next_hwnd);
    wr_destroy(&server);
    start(now+10);
    for (unsigned i=0;i<CLASSES;i++) { uint32_t id=0; CHECK(!atom(W32R_ATOM_FIND,1,classes[i],0,&id) && id==ids[i]); }
    { uint32_t id=0; CHECK(!atom(W32R_ATOM_FIND,0,"Shell_TrayWnd",0,&id) && id==global); }
    { uint32_t id=0; CHECK(!atom(W32R_ATOM_ADD,1,"AfterCrash",0,&id) && id>ids[CLASSES-1]); }
    CHECK(wr_new_id(&server)>next_hwnd);

    /* The journal is compacted by a checkpoint once it is large, so it stays
     * bounded however many atoms change; still no flush or truncation on any
     * atom request, and a crash after compactions still recovers. */
    size_t largest=0, round_bytes=0; unsigned add_flush_total=0, add_truncation_total=0;
    for (unsigned round=0;round<40;round++) {
        size_t start_bytes=file_size("SERVICE.CRD");
        for (unsigned i=0;i<64;i++) {
            char name[48]; snprintf(name,sizeof(name),"Journal-%u-%u-padding-padding-padding",round,i);
            before=f.flushes; writes=truncating_writes; uint32_t id=0;
            CHECK(!atom(W32R_ATOM_ADD,0,name,0,&id) && !atom(W32R_ATOM_DELETE,0,"",id,NULL));
            add_flush_total+=f.flushes-before; add_truncation_total+=truncating_writes-writes;
        }
        size_t n=file_size("SERVICE.CRD"); if (n>largest) largest=n;
        if (n>start_bytes && n-start_bytes>round_bytes) round_bytes=n-start_bytes;
        now+=2100; server.now=now; CHECK(!wr_tick(&server,now));
    }
    printf("RESULT journal largest=%zu bytes (one round %zu) after %u atom changes, add/delete flushes=%u truncating_writes=%u\n",
           largest,round_bytes,40u*64u*2u,add_flush_total,add_truncation_total);
    COST(!add_flush_total && !add_truncation_total);
#ifdef WR_JOURNAL_COMPACT
    CHECK(round_bytes && largest<=WR_JOURNAL_COMPACT+round_bytes+4);
#endif
    { uint32_t id=0; CHECK(!atom(W32R_ATOM_ADD,0,"Survivor",0,&id)); uint32_t kept=id; uint32_t hwnd=wr_new_id(&server);
      wr_destroy(&server); start(now+10);
      CHECK(!atom(W32R_ATOM_FIND,0,"Survivor",0,&id) && id==kept);
      for (unsigned i=0;i<CLASSES;i++) { CHECK(!atom(W32R_ATOM_FIND,1,classes[i],0,&id) && id==ids[i]); }
      CHECK(atom(W32R_ATOM_FIND,0,"Journal-39-63-padding-padding-padding",0,&id)==6); /* deleted */
      CHECK(!atom(W32R_ATOM_ADD,0,"After compaction",0,&id) && id>kept && wr_new_id(&server)>hwnd); }

    wr_destroy(&server);
    hive_commits();
    vfs_table_destroy(&t);
    CHECK(!vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache); fake_close(&f);
    puts("PASS w32srv atoms on FAT32: no device flush per atom_add or HWND reservation, checkpoint = two fsyncs, process-crash recovery, bounded journal; "
         "hive commit = two fsyncs on an existing slot (fx-w32fix round 2)");
    return 0;
}
