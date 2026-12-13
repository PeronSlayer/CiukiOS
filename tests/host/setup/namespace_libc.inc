/* The libc directory/open/read/close boundary, backed by the real native
 * descriptions. The application and directory adapter are unchanged.
 * SPDX-License-Identifier: MIT */
struct setup_directory { int fd;struct dirent entry; };
DIR *__wrap_opendir(const char *path)
{
    int fd=file_open(&setup,path,O_RDONLY|O_DIRECTORY,0);
    if(fd<0) { errno=-fd;return 0; }
    struct setup_directory *d=calloc(1,sizeof(*d));CHECK(d);d->fd=fd;
    return (DIR *)d;
}
struct dirent *__wrap_readdir(DIR *dir)
{
    struct setup_directory *d=(void *)dir;
    struct file_description *f=file_fd(&setup,d->fd);struct ciuki_dirent entry;
    vfs_lock(f->node->space->vfs,0);
    int e=file_description_authorize_locked(f,POLICY_READ);
    if(!e)e=px_getdents_locked(f,&entry);
    vfs_unlock(f->node->space->vfs);
    if(e<0) { errno=-e;return 0; }
    if(!e)return 0;
    CHECK(entry.d_namlen<sizeof(d->entry.d_name));
    memcpy(d->entry.d_name,entry.d_name,entry.d_namlen+1);
    return &d->entry;
}
int __wrap_closedir(DIR *dir)
{
    struct setup_directory *d=(void *)dir;int e=file_close(&setup,d->fd);free(d);
    if(e) { errno=-e;return -1; }return 0;
}
int __wrap_open(const char *path,int flags,...)
{
    int fd=file_open(&setup,path,(uint32_t)flags,0);
    if(fd<0) { errno=-fd;return -1; }return fd;
}
ssize_t __wrap_read(int fd,void *buf,size_t n)
{
    struct file_description *d=file_fd(&setup,fd);CHECK(d);size_t done=0;
    vfs_lock(d->node->space->vfs,0);int e=file_io_locked(d,buf,n,false,false,0,&done);
    vfs_unlock(d->node->space->vfs);
    if(e) { errno=-e;return -1; }return (ssize_t)done;
}
int __wrap_close(int fd)
{
    int e=file_close(&setup,fd);if(e) { errno=-e;return -1; }return 0;
}
