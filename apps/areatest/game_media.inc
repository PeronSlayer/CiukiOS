/* Data-disc prerequisites for game checks. No eject, replacement or payload
 * copying. Mounted ISO images use the same machine-wide media namespace as
 * physical discs. SPDX-License-Identifier: MIT */
#define HL_DISC_CONFIG AT_REPORT_DIR "/hl-disc.txt"

/* A configured path is one absolute native or DOS path, optionally followed
 * by one line ending. Never truncate a path or accept a second command. */
static int game_disc_path(const char *text, size_t length, char *out, size_t cap)
{
    if (length && text[length-1]=='\n') length--;
    if (length && text[length-1]=='\r') length--;
    if (!length || length>=cap || memchr(text,0,length) ||
        memchr(text,'\n',length) || memchr(text,'\r',length)) return -EINVAL;
    if (text[0]!='/' && !(length>=3 &&
        ((text[0]>='A' && text[0]<='Z') || (text[0]>='a' && text[0]<='z')) &&
        text[1]==':' && (text[2]=='/' || text[2]=='\\'))) return -EINVAL;
    memcpy(out,text,length); out[length]=0;
    return 0;
}

static const char *game_disc_tail(const char *p, unsigned *drive)
{
    *drive=0;
    if (!strncmp(p,"/mnt/",5) && p[5]>='a' && p[5]<='z' && p[6]=='/') {
        *drive=(unsigned)(p[5]-'a'+1);return p+6;
    }
    if (((p[0]>='A' && p[0]<='Z') || (p[0]>='a' && p[0]<='z')) && p[1]==':' && (p[2]=='/' || p[2]=='\\')) {
        *drive=(unsigned)((p[0]|32)-'a'+1);return p+2;
    }
    return p;
}
static int game_disc_same(const char *a, const char *b)
{
    unsigned ad,bd;
    a=game_disc_tail(a,&ad);b=game_disc_tail(b,&bd);
    if (ad!=bd) return 0;
    for (;;) {
        unsigned ac=(unsigned char)*a++,bc=(unsigned char)*b++;
        if (ac=='\\') ac='/';if (bc=='\\') bc='/';
        if (ac>='A' && ac<='Z') ac+=32;
        if (bc>='A' && bc<='Z') bc+=32;
        if (ac!=bc) return 0;
        if (!ac) return 1;
    }
}

/* 0 ready, 1 absent, negative transport error. MEDIA_CD_STATE alone does
 * not enumerate file-backed images. A filesystem query and an open of its
 * root prove that a data volume is mounted and visible to this session. */
static int game_disc_find(int fd, uint32_t wanted, unsigned *drive, uint32_t *generation)
{
    struct ciuki_media_state s={.version=CIUKI_MEDIA_VERSION,.size=sizeof(s)};
    if (ciuki_devctl(fd,MEDIA_GET_STATE,&s,sizeof(s))) return -errno;
    for (unsigned d=3;d<26;d++) {
        if ((wanted<26 && d!=wanted) || s.type[d]!=CIUKI_MEDIA_OPTICAL) continue;
        struct ciuki_media_filesystem fs={.version=CIUKI_MEDIA_VERSION,.size=sizeof(fs),.drive=d};
        if (ciuki_devctl(fd,MEDIA_GET_FILESYSTEM,&fs,sizeof(fs))) {
            if (errno==ENOENT || errno==ENODEV || errno==ENXIO) continue;
            return -errno;
        }
        if (fs.generation!=s.generation[d]) return -ESTALE;
        char root[16]; snprintf(root,sizeof(root),"/mnt/%c",'a'+d);
        int dir=open(root,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if (dir<0) return -errno;
        close(dir);
        struct ciuki_media_filesystem confirm={.version=CIUKI_MEDIA_VERSION,.size=sizeof(confirm),.drive=d};
        if (ciuki_devctl(fd,MEDIA_GET_FILESYSTEM,&confirm,sizeof(confirm))) return -errno;
        if (confirm.generation!=fs.generation) return -ESTALE;
        *drive=d; *generation=fs.generation;
        return 0;
    }
    return 1;
}

/* Prefer the explicitly configured image when supplied, even if a different
 * disc is inserted. Reuse an already attached image; never eject someone
 * else's medium. */
static int game_disc_prepare(const char *image, unsigned *drive, uint32_t *generation)
{
    int fd=open("/dev/media",O_RDONLY|O_CLOEXEC);
    if (fd<0) return errno==ENOENT || errno==ENODEV ? 1 : -errno;
    int e=1;
    if (image && image[0]) {
        struct ciuki_media_image q;
        for (unsigned d=3;d<26;) {
            memset(&q,0,sizeof(q)); q.version=CIUKI_MEDIA_IMAGE_VERSION; q.size=sizeof(q); q.drive=d;
            if (ciuki_devctl(fd,MEDIA_IMAGE_LIST,&q,sizeof(q))) {
                if (errno!=ENOENT) e=-errno;
                break;
            }
            if (q.drive<d || q.drive>=26 || !memchr(q.path,0,sizeof(q.path))) { e=-EIO; break; }
            if (game_disc_same(image,q.path)) { e=game_disc_find(fd,q.drive,drive,generation); break; }
            d=q.drive+1;
        }
        if (e==1) {
            memset(&q,0,sizeof(q)); q.version=CIUKI_MEDIA_IMAGE_VERSION; q.size=sizeof(q);
            size_t n=strlen(image);
            if (n>=sizeof(q.path)) e=-ENAMETOOLONG;
            else {
                memcpy(q.path,image,n+1);
                if (ciuki_devctl(fd,MEDIA_IMAGE_MOUNT,&q,sizeof(q)))
                    e=errno==ENOENT || errno==ENODEV || errno==ENXIO ? 1 : -errno;
                else if (q.drive<3 || q.drive>=26) e=-EIO;
                else {
                    e=game_disc_find(fd,q.drive,drive,generation);
                    if (!e && *generation!=q.generation) e=-ESTALE;
                }
            }
        }
        /* An absent configured source does not preclude the physical CD. */
        if (e==1) e=game_disc_find(fd,26,drive,generation);
    } else e=game_disc_find(fd,26,drive,generation);
    close(fd);
    return e;
}
