/* Deterministic native-call faults: earlier chunks use the real FAT/VFS.
 * Include after vfs.h; link with --wrap=vfs_read,--wrap=vfs_write.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned native_read_fail, native_write_fail, native_faults;
static unsigned native_read_calls, native_write_calls;
static void (*native_read_completed)(struct vfs_table *,size_t);
static void (*native_read_observe)(struct vfs_table *,size_t,bool);
int __real_vfs_read(struct vfs_table *,int,void *,size_t,size_t *);
int __real_vfs_write(struct vfs_table *,int,const void *,size_t,size_t *);
int __wrap_vfs_read(struct vfs_table *t,int fd,void *b,size_t n,size_t *done) {
    native_read_calls++;
    if (native_read_fail && !--native_read_fail) { *done=0; native_faults++; return -FS_EACCES; }
    if (native_read_observe) native_read_observe(t,n,false);
    int e=__real_vfs_read(t,fd,b,n,done);
    if (native_read_observe) native_read_observe(t,n,true);
    if (native_read_completed) native_read_completed(t,*done);
    return e;
}
int __wrap_vfs_write(struct vfs_table *t,int fd,const void *b,size_t n,size_t *done) {
    native_write_calls++;
    if (native_write_fail && !--native_write_fail) { *done=0; native_faults++; return -FS_ENOSPC; }
    return __real_vfs_write(t,fd,b,n,done);
}
