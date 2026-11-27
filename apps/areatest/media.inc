/* fx-cxrtstnw: optional mounted media; included by ui.inc and the host transport test.
 * Never load/eject/format a device, reuse a directory, or clean a replacement volume.
 * SPDX-License-Identifier: MIT */
struct ui_media {
    char path[192];
    int drive;                 /* -1: ordinary report-folder scratch */
    uint32_t generation;
};
/* Read-only prerequisite for the DOS MSCDEX query. Unlike media: this does
 * not move scratch onto removable media or create anything there. */
static int ui_cdrom_ready(char *reason,size_t cap)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);
    if(fd<0) {
        if(errno!=ENOENT && errno!=ENODEV)return -errno;
        snprintf(reason,cap,"media_service_absent");return 1;
    }
    int result=1;
    for(unsigned slot=0;slot<4;slot++) {
        struct ciuki_media_cd_state q={.version=CIUKI_MEDIA_CD_VERSION,.size=sizeof(q),.slot=slot};
        if(ciuki_devctl(fd,MEDIA_CD_STATE,&q,sizeof(q))) {
            if(errno==ENODEV || errno==ENXIO)continue;
            result=-errno;break;
        }
        if(q.fault) {result=-EIO;break;}
        if(q.present && q.state==CIUKI_CD_READY) {result=0;break;}
        if(q.present && q.state!=CIUKI_CD_NO_MEDIUM) {result=-EAGAIN;break;}
    }
    close(fd);
    if(result==1)snprintf(reason,cap,"cdrom_media_absent");
    return result;
}
static int ui_media_current(const struct ui_media *m)
{
    if (m->drive < 0) return 1;
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);
    if (fd<0) return 0;
    struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
    int ok=!ciuki_devctl(fd,MEDIA_GET_STATE,&state,sizeof(state)) && state.generation[m->drive]==m->generation;
    struct ciuki_media_filesystem fs={.version=CIUKI_MEDIA_VERSION,.size=sizeof(fs),.drive=(unsigned)m->drive};
    ok=ok && !ciuki_devctl(fd,MEDIA_GET_FILESYSTEM,&fs,sizeof(fs)) && fs.generation==m->generation;
    close(fd);
    return ok;
}
/* 0: an exclusively created scratch directory, 1: SKIP, negative: FAIL.
 * NTFS excludes C: even if a future image installs there: this test is for a
 * second mounted filesystem, never the installed system's root. */
static int ui_media_prepare(struct ui_media *m,const char *kind,char *reason,size_t cap)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);
    if (fd<0) {
        if (errno!=ENOENT && errno!=ENODEV) return -errno;
        snprintf(reason,cap,"media_service_absent"); return 1;
    }
    struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
    if (ciuki_devctl(fd,MEDIA_GET_STATE,&state,sizeof(state))) { int e=-errno; close(fd); return e; }
    int floppy=!strcmp(kind,"floppy"), found=0;
    for (unsigned d=0;d<26;d++) {
        if (d==2) continue;
        if (floppy && (d>1 || state.type[d]!=CIUKI_MEDIA_FLOPPY || !(state.removable_mask&(1u<<d)))) continue;
        struct ciuki_media_filesystem fs={.version=CIUKI_MEDIA_VERSION,.size=sizeof(fs),.drive=d};
        if (ciuki_devctl(fd,MEDIA_GET_FILESYSTEM,&fs,sizeof(fs))) {
            if (errno==ENOENT || errno==ENODEV || errno==ENXIO) continue;
            int e=-errno; close(fd); return e;
        }
        if (!floppy && memcmp(fs.name,"NTFS\0",5)) continue;
        if (fs.generation!=state.generation[d]) { close(fd); return -ESTALE; }
        found=1;
        char path[192]; snprintf(path,sizeof(path),"/mnt/%c/CiukiAreaTest%u",'a'+d,(unsigned)getpid());
        if (mkdir(path,0700)) {
            if (errno==EROFS || errno==EACCES || errno==EPERM) continue;
            int e=-errno; close(fd); return e; /* includes EEXIST: never touch the colliding folder */
        }
        m->drive=(int)d; m->generation=state.generation[d]; snprintf(m->path,sizeof(m->path),"%s",path);
        close(fd);
        return ui_media_current(m) ? 0 : -ESTALE;
    }
    close(fd);
    snprintf(reason,cap,"%s_%s",kind,found ? "not_writable" : "media_absent");
    return 1;
}
