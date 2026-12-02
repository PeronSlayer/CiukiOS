/* Authored ISO -> real FAT backing -> optical VFS -> native/Win32/devctl.
 * No guest execution. SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS 1
#include "../win32/kernel32_files.c"
#include "../../../src/kernel/drivers/isomount.h"
#include "../../../src/kernel/fs/owner.h"
/* No OWNER locators are installed on this removable-policy fixture. */
int owner_label(const struct owner_store *s,uint64_t locator,struct owner_record *out)
{ (void)s;(void)locator;(void)out;return -EIO; }

/* Unrelated /dev/media commands are outside this fixture's storage backend. */
int storage_convert(struct storage *s,struct ciuki_media_convert *r,bool execute)
{ (void)s;(void)r;(void)execute;return -FS_EOPNOTSUPP; }
int storage_defrag(struct storage *s,struct ciuki_media_defrag *r,bool step)
{ (void)s;(void)r;(void)step;return -FS_EOPNOTSUPP; }
int storage_format_removable(struct storage *s,struct ciuki_media_format *r,bool write)
{ (void)s;(void)r;(void)write;return -FS_EOPNOTSUPP; }
int storage_format_status(struct storage *s,struct ciuki_media_format_status *r,bool cancel)
{ (void)s;(void)r;(void)cancel;return -FS_EOPNOTSUPP; }
int storage_floppy_copy(struct storage *s,struct ciuki_floppy_image *r,storage_floppy_copy_fn copy,void *arg,bool write)
{ (void)s;(void)r;(void)copy;(void)arg;(void)write;return -FS_EOPNOTSUPP; }

void storage_reserve_slot_locked(struct storage *s,unsigned d,unsigned type)
{ CHECK(s->ready && d<26); s->vfs.slot_type[d]=(uint8_t)type; }
static int image_call(int fd,uint32_t op,struct ciuki_media_image *r)
{
    CHECK(!ua_write(client->memory,USER,r,sizeof(*r)));
    int e=media_devctl(client,fd,op,USER,sizeof(*r));
    if (!e) CHECK(!ua_read(client->memory,r,USER,sizeof(*r)));
    return e;
}
static struct ciuki_media_image request(const char *path)
{
    struct ciuki_media_image r={.version=1,.size=sizeof(r)};
    if (path) snprintf(r.path,sizeof(r.path),"%s",path);
    return r;
}
static void source_writable(void)
{
    client->subject->credential.group_count=2;
    client->subject->credential.groups[1]=CIUKI_GID_ADMINISTRATORS;
    struct ciuki_w32_file_args a=open_request("C:\\disc.iso",0x40000000u,7,3);
    CHECK(!a.error); close_handle(a.result);
    client->subject->credential.group_count=1;
}
static void put_source(struct vfs_table *t,const char *path,const char *source,unsigned cut)
{
    FILE *f=fopen(source,"rb"); CHECK(f);
    int h=vfs_open(t,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(h>=0);
    uint8_t bytes[4096]; size_t n,done; unsigned written=0;
    while ((n=fread(bytes,1,sizeof(bytes),f))) {
        if (cut && written+n>cut) n=cut-written;
        CHECK(!vfs_write(t,h,bytes,n,&done) && done==n); written+=(unsigned)n;
        if (cut && written==cut) break;
    }
    CHECK(!ferror(f)); fclose(f); CHECK(!vfs_close(t,h));
}
static void media_snapshot(int fd,struct ciuki_media_state *state)
{
    *state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(*state)};
    CHECK(!ua_write(client->memory,USER,state,sizeof(*state)));
    CHECK(!media_devctl(client,fd,MEDIA_GET_STATE,USER,sizeof(*state)));
    CHECK(!ua_read(client->memory,state,USER,sizeof(*state)));
}
static int eject_call(int fd,unsigned drive,uint32_t generation)
{
    struct ciuki_media_remove r={CIUKI_MEDIA_VERSION,sizeof(r),drive,generation};
    CHECK(!ua_write(client->memory,USER,&r,sizeof(r)));
    return media_devctl(client,fd,MEDIA_SAFE_REMOVE,USER,sizeof(r));
}
int main(int argc,char **argv)
{
    CHECK(argc==3);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram);
    controller.state=T_RUNNING; g_current=&controller; proc_init();
    struct storage *s=storage_get();
    CHECK(!fake_open(&disk[0],argv[1])); disk[0].undo_enabled=true;
    CHECK(!cache_init(&s->cache,128*1024)); vfs_init(&s->vfs); s->ready=true;
    CHECK(!fat_mount(&volumes[0],&s->cache,&disk[0].dev,0,disk[0].dev.capacity,true));
    CHECK(!vfs_attach(&s->vfs,2,&volumes[0]));
    CHECK(!files_attach(&s->vfs,&space));
    client_thread=make_process(proc_supervisor(),&client);
    g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process w32_state; client->w32=&w32_state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    /* A real session record is needed for a session-owned backing subject.
     * The fixture supplies the already authenticated console credential. */
    security_sessions[0]=(struct security_session){.state=CIUKI_SECURITY_SESSION_ACTIVE,.refs=1,
        .credential={.version=1,.size=64,.uid=1000,.primary_gid=545,.group_count=1,.groups={545},
            .session_id=1,.flags=CIUKI_CRED_INTERACTIVE}};
    session_high_water=1;
    client->subject->credential=security_sessions[0].credential;
    client->subject->session=&security_sessions[0];
    struct vfs_table source; CHECK(!vfs_table_init(&s->vfs,&source,2));
    put_source(&source,"C:/disc.iso",argv[2],0);
    put_source(&source,"C:/truncated.iso",argv[2],17*2048);
    int bad=vfs_open(&source,"C:/bad.iso",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(bad>=0);
    uint8_t zero[2048]={0}; size_t done;
    for (unsigned i=0;i<32;i++) CHECK(!vfs_write(&source,bad,zero,sizeof(zero),&done) && done==sizeof(zero));
    CHECK(!vfs_close(&source,bad));
    int fd=file_open(client,"/dev/media",O_RDONLY,0); CHECK(fd>=0);
    static struct policy_volume source_policy;
    CHECK(!policy_init(&source_policy,1,1,false,true,false,0));
    CHECK(!policy_rule_add(&source_policy,"/disc.iso",POLICY_DENY));
    vfs_lock(&s->vfs,0); CHECK(!policy_bind_locked(&s->vfs,2,&source_policy)); vfs_unlock(&s->vfs);
    struct ciuki_media_image denied=request("C:/disc.iso");
    CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&denied)==-EACCES && !vfs_letter_taken(&s->vfs,3));
    vfs_lock(&s->vfs,0); policy_unbind_locked(&s->vfs,2); vfs_unlock(&s->vfs);
    struct ciuki_media_state state; media_snapshot(fd,&state);
    CHECK(!media_poll_events(file_fd(client,fd)));
    struct ciuki_media_image r=request("C:/disc.iso");
    CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r) && r.drive==3 && r.generation && r.sectors);
    CHECK(!strcmp(r.label,"CIUKI_FIXTURE"));
    uint32_t first_generation=r.generation;
    CHECK(media_poll_events(file_fd(client,fd))==POLLIN);
    media_snapshot(fd,&state);
    CHECK(state.type[3]==CIUKI_MEDIA_OPTICAL && (state.removable_mask&(1u<<3)) && state.generation[3]==r.generation);
    struct ciuki_w32_disk_info info; CHECK(!disk_request("D:\\",&info));
    CHECK(info.type==5 && !strcmp(info.label,r.label) && !strcmp(info.filesystem,"CDFS"));
    CHECK(info.serial==fs_ro_volume_serial(s->vfs.ro_volumes[3]));
    CHECK(info.cluster_bytes==2048 && !info.free_low && info.total_low==r.sectors*2048u);
    struct ciuki_w32_file_args open=open_request("D:\\HELLO.TXT",0x80000000u,7,3); CHECK(!open.error);
    struct ciuki_w32_file_args read={.action=W32_F_READ,.handle=open.result,.buffer=USER2,.bytes=32};
    CHECK(!w32_file_call(client_thread,&read) && !read.error && read.result==18);
    char hello[32]={0}; CHECK(!ua_read(client->memory,hello,USER2,18) && !strcmp(hello,"hello mounted ISO\n"));
    CHECK(eject_call(fd,3,r.generation)==-EBUSY);
    close_handle(open.result);
    open=open_request("D:\\AUTORUN.INF",0x80000000u,7,3); CHECK(!open.error); close_handle(open.result);
    CHECK(open_request("C:\\disc.iso",0x40000000u,7,3).error==32);
    CHECK(move_request("C:\\bad.iso","D:\\new.iso")!=0);
    CHECK(path_request("C:\\disc.iso",W32_F_DELETE)==32);
    struct ciuki_media_image duplicate=request("C:/DISC.ISO");
    CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&duplicate)==-EBUSY);
    duplicate=request("/disc.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&duplicate)==-EBUSY);
    CHECK(vfs_open(&source,"C:/disc.iso",VFS_WRITE,VFS_DENY_NONE,0)<0);
    struct ciuki_media_image listed=request(0); CHECK(!image_call(fd,MEDIA_IMAGE_LIST,&listed) && listed.drive==3);
    /* A different uid has neither the letter nor the mount/path metadata. */
    client->subject->credential.uid=1001;
    CHECK(disk_request("D:\\",&info)==15 && !(info.drives&(1u<<3)));
    listed=request(0); CHECK(image_call(fd,MEDIA_IMAGE_LIST,&listed)==-ENOENT);
    media_snapshot(fd,&state); CHECK(!state.type[3] && !(state.removable_mask&(1u<<3)));
    CHECK(eject_call(fd,3,r.generation)==-ENOENT);
    CHECK(optical_image_eject_as(s,3,r.generation,client->subject)==-FS_EACCES);
    CHECK(file_open(client,"/mnt/d/HELLO.TXT",O_RDONLY,0)==-EACCES);
    client->subject->credential.uid=1000;
    /* The backing subject survives the mounting process's revocation. */
    client->subject->live=false; optical_images_service(s); CHECK(s->vfs.ro_volumes[3]); client->subject->live=true;
    CHECK(!eject_call(fd,3,r.generation));
    CHECK(!vfs_letter_taken(&s->vfs,3));
    CHECK(!disk_request("C:\\",&info) && !(info.drives&(1u<<3)));
    source_writable();
    puts("PASS isomount: publication/AutoPlay wake, CD type/label/serial, Win32 reads, sharing violation 32, duplicate aliases, user isolation, process-independent lifetime, eject");
    r=request("C:/truncated.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&r)==-EINVAL && !vfs_letter_taken(&s->vfs,3));
    r=request("C:/bad.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&r)==-EINVAL && !vfs_letter_taken(&s->vfs,3));
    CHECK(!vfs_delete(&source,"C:/truncated.iso"));
    for (unsigned d=3;d<26;d++) s->vfs.slot_type[d]=VFS_SLOT_OPTICAL;
    r=request("C:/disc.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&r)==-ENOSPC);
    for (unsigned d=3;d<26;d++) s->vfs.slot_type[d]=0;
    source_writable();
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r) && r.generation!=first_generation);
    CHECK(eject_call(fd,3,first_generation)==-EIO);
    open=open_request("D:\\HELLO.TXT",0x80000000u,7,3); CHECK(!open.error);
    security_sessions[0].state=CIUKI_SECURITY_SESSION_CLOSING;
    optical_images_service(s); CHECK(!vfs_letter_taken(&s->vfs,3));
    security_sessions[0].state=CIUKI_SECURITY_SESSION_ACTIVE;
    read=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=open.result,.buffer=USER2,.bytes=1};
    CHECK(!w32_file_call(client_thread,&read) && read.error);
    /* A remote mount is visible to the same user's console, survives its
     * command process, and closes when the SSH session goes away. */
    remote_sessions[0].state=CIUKI_SECURITY_SESSION_ACTIVE;
    remote_sessions[0].credential=security_sessions[0].credential;
    remote_sessions[0].credential.session_id=2; remote_sessions[0].credential.flags=0;
    struct security_subject remote={.credential=remote_sessions[0].credential,.refs=1,.live=true};
    struct ciuki_media_image ssh=request("C:/disc.iso");
    CHECK(!optical_image_mount(s,&remote,&ssh));
    CHECK(!w32_file_call(client_thread,&read) && read.error); /* old handle after slot/letter reuse */
    close_handle(open.result);
    remote.live=false; optical_images_service(s); CHECK(s->vfs.ro_volumes[3]);
    CHECK(!disk_request("D:\\",&info) && info.type==5);
    remote_sessions[0].state=CIUKI_SECURITY_SESSION_CLOSING;
    optical_images_service(s); CHECK(!vfs_letter_taken(&s->vfs,3));
    memset(&remote_sessions[0],0,sizeof(remote_sessions[0]));
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r));
    optical_images_stop(s); CHECK(!vfs_letter_taken(&s->vfs,3));
    CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&r)==-EBUSY);
    s->images_stopping=false;
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r));
    s->vfs.generation[2]++; /* backing mount was replaced, even with cached ISO names */
    struct fat_entry expired; CHECK(vfs_stat(&source,"D:/HELLO.TXT",&expired)==-FS_EIO);
    optical_images_service(s); CHECK(!vfs_letter_taken(&s->vfs,3));
    CHECK(!vfs_delete(&source,"C:/disc.iso"));
    CHECK(!optical_images_destroy(s)); CHECK(!file_close(client,fd));
    vfs_table_destroy(&source);
    for (unsigned d=0;d<26;d++) if (w32_state.drive_cwd[d]) px_release(w32_state.drive_cwd[d]);
    client->w32=0; all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&s->vfs,2)); vfs_destroy(&s->vfs); cache_destroy(&s->cache);
    fake_reset(&disk[0]); fake_close(&disk[0]); CHECK(!pages_used); free(ram);
    puts("PASS isomount: truncated/non-ISO/letter exhaustion rollback, stale generation and handle, logoff, shutdown, no retained source handles");
    return 0;
}
