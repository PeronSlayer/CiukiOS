/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick round 4: the C library, POSIX and Linux interfaces that
 * exfatprogs 1.4.5 mkfs.exfat (third_party/exfatprogs, unmodified: mkfs/mkfs.c,
 * mkfs/upcase.c and the lib/ files of libexfat.a) is written against, for the
 * freestanding kernel and its host harnesses. Every standard header of this
 * directory includes this one. The implementation is ../port.c; every
 * function is renamed (exfat_mkfs_*) so the port never meets the kernel's or a
 * host C library's own symbols, and build.py keeps only the bridge
 * (../../exfat_mkfs_bridge.h) global in the combined object.
 *
 * What the port supplies (port.c, the run-time model of each call):
 * - one block device file, the volume FORMAT targets: open/close, pread,
 *   pwrite, lseek(SEEK_END) = its size, fstat (S_ISBLK, st_rdev 8:1), fsync
 *   = the bridge's flush, ioctl BLKSSZGET/BLKGETSIZE64 (logical block, size);
 *   BLKDISCARD, BLKSECDISCARD and BLKZEROOUT answer EOPNOTSUPP (mkfs.exfat
 *   then writes the zeros itself, its own fallback), BLKRRPART is never
 *   reached (-P none);
 * - the sysfs attributes exfat_get_blk_dev_info reads for that device
 *   (/sys/dev/block/8:1/{start,partition,removable,alignment_offset}, the
 *   "device" link, an empty "slaves" directory) from the bridge request;
 * - uname() release "6.12.0" (the Linux the tree pins), clock_gettime from the
 *   bridge clock, getpid/getpgrp 1, getenv NULL, isatty 0;
 * - malloc and friends over the bridge allocator, every block listed so an
 *   abandoned run (exit, abort, a failed assert) releases them all;
 * - printf-family output as log lines to the bridge, UTF-8 mbstowcs/wcrtomb
 *   (setlocale: "C.UTF-8"), strtoul family, getopt_long (no permutation: the
 *   bridge puts the device name last), a libblkid probe that finds nothing
 *   (FORMAT has already been confirmed; mkfs.exfat refuses only on a tty). */
#ifndef CIUKI_MKFS_LIBC_H
#define CIUKI_MKFS_LIBC_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdbool.h>
#include <limits.h>

/* ---- types --------------------------------------------------------------- */
typedef int64_t off_t;            /* long on LP64 hosts, so PRId64 formats it */
typedef __PTRDIFF_TYPE__ ssize_t;
typedef unsigned int mode_t;
typedef uint64_t dev_t;
typedef uint64_t ino_t;
typedef int pid_t;
typedef int64_t time_t;
typedef int clockid_t;
typedef __WCHAR_TYPE__ wchar_t;
typedef struct { unsigned bytes, need; uint32_t value; } mbstate_t;
typedef int8_t __s8;
typedef uint8_t __u8;
typedef int16_t __s16;
typedef uint16_t __u16;
typedef int32_t __s32;
typedef uint32_t __u32;
typedef int64_t __s64;
typedef uint64_t __u64;
typedef uint16_t __le16;
typedef uint32_t __le32;
typedef uint64_t __le64;
typedef uint16_t __be16;
typedef uint32_t __be32;
typedef uint64_t __be64;

#ifndef SSIZE_MAX
#define SSIZE_MAX __PTRDIFF_MAX__
#endif

/* ---- errno (Linux asm-generic/errno-base.h and errno.h values) ------------ */
extern int exfat_mkfs_errno;
#define errno exfat_mkfs_errno
#define EPERM 1
#define ENOENT 2
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define EBADF 9
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define ERANGE 34
#define ENAMETOOLONG 36
#define ENOSYS 38
#define EOVERFLOW 75
#define EBADFD 77
#define EILSEQ 84
#define EOPNOTSUPP 95
#define ENOTSUP EOPNOTSUPP
#define ECANCELED 125

/* ---- assert, exit, abort ------------------------------------------------- */
_Noreturn void exfat_mkfs_assert_fail(const char *expr, const char *file, int line);
#define assert(e) ((e) ? (void)0 : exfat_mkfs_assert_fail(#e, __FILE__, __LINE__))
_Noreturn void exfat_mkfs_exit(int);
_Noreturn void exfat_mkfs_abort(void);
#define exit exfat_mkfs_exit
#define abort exfat_mkfs_abort
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

/* ---- memory and strings -------------------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
void *exfat_mkfs_malloc(size_t);
void *exfat_mkfs_calloc(size_t, size_t);
void *exfat_mkfs_realloc(void *, size_t);
void exfat_mkfs_free(void *);
int exfat_mkfs_posix_memalign(void **, size_t, size_t);
int exfat_mkfs_strcmp(const char *, const char *);
int exfat_mkfs_strncmp(const char *, const char *, size_t);
char *exfat_mkfs_strerror(int);
unsigned long exfat_mkfs_strtoul(const char *, char **, int);
unsigned long long exfat_mkfs_strtoull(const char *, char **, int);
long exfat_mkfs_strtol(const char *, char **, int);
long long exfat_mkfs_strtoll(const char *, char **, int);
char *exfat_mkfs_getenv(const char *);
size_t exfat_mkfs_mbstowcs(wchar_t *, const char *, size_t);
size_t exfat_mkfs_wcrtomb(char *, wchar_t, mbstate_t *);
#define malloc exfat_mkfs_malloc
#define calloc exfat_mkfs_calloc
#define realloc exfat_mkfs_realloc
#define free exfat_mkfs_free
#define posix_memalign exfat_mkfs_posix_memalign
#define strcmp exfat_mkfs_strcmp
#define strncmp exfat_mkfs_strncmp
#define strerror exfat_mkfs_strerror
#define strtoul exfat_mkfs_strtoul
#define strtoull exfat_mkfs_strtoull
#define strtol exfat_mkfs_strtol
#define strtoll exfat_mkfs_strtoll
#define getenv exfat_mkfs_getenv
#define mbstowcs exfat_mkfs_mbstowcs
#define wcrtomb exfat_mkfs_wcrtomb

/* ---- stdio ----------------------------------------------------------------- */
typedef struct exfat_mkfs_file FILE;
extern FILE exfat_mkfs_stdin, exfat_mkfs_stdout, exfat_mkfs_stderr;
#define stdin (&exfat_mkfs_stdin)
#define stdout (&exfat_mkfs_stdout)
#define stderr (&exfat_mkfs_stderr)
#define EOF (-1)
int exfat_mkfs_printf(const char *, ...) __attribute__((format(printf, 1, 2)));
int exfat_mkfs_fprintf(FILE *, const char *, ...) __attribute__((format(printf, 2, 3)));
int exfat_mkfs_vfprintf(FILE *, const char *, va_list);
int exfat_mkfs_snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int exfat_mkfs_vsnprintf(char *, size_t, const char *, va_list);
int exfat_mkfs_fputs(const char *, FILE *);
int exfat_mkfs_fflush(FILE *);
FILE *exfat_mkfs_fdopen(int, const char *);
int exfat_mkfs_fclose(FILE *);
int exfat_mkfs_fscanf(FILE *, const char *, ...);
#define printf exfat_mkfs_printf
#define fprintf exfat_mkfs_fprintf
#define vfprintf exfat_mkfs_vfprintf
#define snprintf exfat_mkfs_snprintf
#define vsnprintf exfat_mkfs_vsnprintf
#define fputs exfat_mkfs_fputs
#define fflush exfat_mkfs_fflush
#define fdopen exfat_mkfs_fdopen
#define fclose exfat_mkfs_fclose
#define fscanf exfat_mkfs_fscanf

/* ---- files (fcntl.h, unistd.h, sys/stat.h, sys/ioctl.h, dirent.h) -------- */
#define O_RDONLY 00
#define O_WRONLY 01
#define O_RDWR 02
#define O_EXCL 0200
#define O_DIRECT 040000
#define O_DIRECTORY 0200000
#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 0x100
#define F_GETFL 3
#define F_SETFL 4
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFBLK 0060000
#define S_IFREG 0100000
#define S_IFLNK 0120000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISBLK(m) (((m) & S_IFMT) == S_IFBLK)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
struct stat {
    dev_t st_dev;
    ino_t st_ino;
    mode_t st_mode;
    dev_t st_rdev;
    off_t st_size;
};
#define major(d) ((unsigned)((d) >> 8))
#define minor(d) ((unsigned)((d) & 0xffu))
#define makedev(ma, mi) (((dev_t)(ma) << 8) | (dev_t)(mi))
int exfat_mkfs_open(const char *, int, ...);
int exfat_mkfs_openat(int, const char *, int, ...);
int exfat_mkfs_close(int);
ssize_t exfat_mkfs_read(int, void *, size_t);
ssize_t exfat_mkfs_write(int, const void *, size_t);
ssize_t exfat_mkfs_pread(int, void *, size_t, off_t);
ssize_t exfat_mkfs_pwrite(int, const void *, size_t, off_t);
off_t exfat_mkfs_lseek(int, off_t, int);
int exfat_mkfs_fsync(int);
int exfat_mkfs_fstat(int, struct stat *);
int exfat_mkfs_fstatat(int, const char *, struct stat *, int);
int exfat_mkfs_ioctl(int, unsigned long, ...);
int exfat_mkfs_fcntl(int, int, ...);
int exfat_mkfs_isatty(int);
pid_t exfat_mkfs_getpid(void);
pid_t exfat_mkfs_getpgrp(void);
#define open exfat_mkfs_open
#define openat exfat_mkfs_openat
#define close exfat_mkfs_close
#define read exfat_mkfs_read
#define write exfat_mkfs_write
#define pread exfat_mkfs_pread
#define pwrite exfat_mkfs_pwrite
#define lseek exfat_mkfs_lseek
#define fsync exfat_mkfs_fsync
#define fstat exfat_mkfs_fstat
#define fstatat exfat_mkfs_fstatat
#define ioctl exfat_mkfs_ioctl
#define fcntl exfat_mkfs_fcntl
#define isatty exfat_mkfs_isatty
#define getpid exfat_mkfs_getpid
#define getpgrp exfat_mkfs_getpgrp
typedef struct exfat_mkfs_dir DIR;
struct dirent { ino_t d_ino; char d_name[256]; };
DIR *exfat_mkfs_fdopendir(int);
struct dirent *exfat_mkfs_readdir(DIR *);
int exfat_mkfs_closedir(DIR *);
#define fdopendir exfat_mkfs_fdopendir
#define readdir exfat_mkfs_readdir
#define closedir exfat_mkfs_closedir

/* ---- time, locale, system -------------------------------------------------- */
struct timespec { time_t tv_sec; long tv_nsec; };
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
int exfat_mkfs_clock_gettime(clockid_t, struct timespec *);
time_t exfat_mkfs_time(time_t *);
struct tm *exfat_mkfs_gmtime_r(const time_t *, struct tm *);
#define clock_gettime exfat_mkfs_clock_gettime
#define time exfat_mkfs_time
#define gmtime_r exfat_mkfs_gmtime_r
#define LC_ALL 6
char *exfat_mkfs_setlocale(int, const char *);
#define setlocale exfat_mkfs_setlocale
struct utsname { char sysname[65], nodename[65], release[65], version[65], machine[65]; };
int exfat_mkfs_uname(struct utsname *);
#define uname exfat_mkfs_uname

/* ---- getopt_long (glibc getopt.h) ------------------------------------------ */
struct option { const char *name; int has_arg; int *flag; int val; };
#define no_argument 0
#define required_argument 1
#define optional_argument 2
extern char *exfat_mkfs_optarg;
extern int exfat_mkfs_optind, exfat_mkfs_opterr, exfat_mkfs_optopt;
int exfat_mkfs_getopt_long(int, char *const *, const char *, const struct option *, int *);
#define optarg exfat_mkfs_optarg
#define optind exfat_mkfs_optind
#define opterr exfat_mkfs_opterr
#define optopt exfat_mkfs_optopt
#define getopt_long exfat_mkfs_getopt_long

/* ---- byteswap.h ------------------------------------------------------------ */
#define bswap_16(x) __builtin_bswap16(x)
#define bswap_32(x) __builtin_bswap32(x)
#define bswap_64(x) __builtin_bswap64(x)

/* ---- inttypes.h (format macros of this target's 64-bit type) -------------- */
#if __SIZEOF_LONG__ == 8
#define __EXFAT_MKFS_PRI64 "l"
#else
#define __EXFAT_MKFS_PRI64 "ll"
#endif
#define PRId32 "d"
#define PRIu32 "u"
#define PRIx32 "x"
#define PRIX32 "X"
#define PRId64 __EXFAT_MKFS_PRI64 "d"
#define PRIu64 __EXFAT_MKFS_PRI64 "u"
#define PRIx64 __EXFAT_MKFS_PRI64 "x"
#define PRIX64 __EXFAT_MKFS_PRI64 "X"
#endif
