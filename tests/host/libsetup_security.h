/* Host bridge to the production native file syscalls. GPL-2.0-only */
#ifndef LIBSETUP_SECURITY_H
#define LIBSETUP_SECURITY_H
struct vfs;
struct block_cache;
void st_security_start(struct vfs *, struct block_cache *, const char *);
void st_security_stop(void);
int st_security_open(const char *, unsigned);
int st_security_read(int, void *, unsigned);
int st_security_write(int, const void *, unsigned);
int st_security_seek(int, unsigned long long);
int st_security_sync(int);
int st_security_close(int);
int st_security_mkdir(const char *);
int st_security_devctl(int, unsigned, void *, unsigned);
int st_security_rename(const char *, const char *);
int st_security_unlink(const char *);
void st_security_verify(void);
#endif
