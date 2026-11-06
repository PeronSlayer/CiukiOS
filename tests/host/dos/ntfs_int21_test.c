/* fx-bc-ntfsw: DOS INT 21h file services on a writable NTFS volume.
 * Production DOS bridge (vm/dos_file*.c), VFS, fs_ro views, NTFS adapter and
 * write engine over the shared block cache and a file-backed device with a
 * qualified flush; fake guest memory as tests/host/dos_file_api_test.c.
 * The guest's C: is the NTFS volume (argv[1], made by mkntfs); the caller
 * verifies it with ntfs-3g afterwards.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/vm/dos_file_hook.h"
#include "../../../src/kernel/vm/dos_file_volume.h"
#include <ciuki/fs_ro.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
void klog(const char *fmt, ...) { (void)fmt; }
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL line %u: %s\n", __LINE__, #x); exit(1); } } while (0)
#define OK(x) CHECK((x) == 0)

static int fd; static uint64_t writes, flushes;
static int dev_read(struct blkdev *d, uint64_t lba, uint32_t n, void *buf)
{ int e = blkdev_range(d, lba, n); if (e) return e; return pread(fd, buf, (size_t)n * 512, (off_t)(lba * 512)) == (ssize_t)n * 512 ? 0 : -FS_EIO; }
static int dev_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{ int e = blkdev_range(d, lba, n); if (e) return e; writes += n; return pwrite(fd, buf, (size_t)n * 512, (off_t)(lba * 512)) == (ssize_t)n * 512 ? 0 : -FS_EIO; }
static int dev_flush(struct blkdev *d) { (void)d; flushes++; return fsync(fd) ? -FS_EIO : 0; }
static struct blkdev device = { .read = dev_read, .write = dev_write, .flush = dev_flush, .sector_size = 512,
    .write_cache_state = BLKDEV_CACHE_ENABLED };

static struct dos_file bridge; static struct vfs space; static struct block_cache cache;
static struct fs_ro_volume ntfs; static struct vfs_table table;
static uint8_t guest[0x110000]; static uint64_t wall_time;
static bool memory_check(void *arg, uint32_t linear, size_t n, bool write)
{ (void)arg; (void)write; return linear < 0x10fff0 && n <= 0x10fff0 - linear; }
static void memory_read(void *arg, uint32_t linear, void *buf, size_t n) { (void)arg; memcpy(buf, guest + linear, n); }
static void memory_write(void *arg, uint32_t linear, const void *buf, size_t n) { (void)arg; memcpy(guest + linear, buf, n); }
static void memory_release(void *arg) { (void)arg; }
static uint64_t wall(void *arg) { (void)arg; return wall_time += 3; }
static void pause_time(void *arg) { (void)arg; wall_time += 1000; }
static bool critical(void *arg, uint64_t token, const struct dos_file_frame *f, uint8_t flags, uint8_t cause)
{ (void)arg; (void)token; (void)f; (void)flags; (void)cause; CHECK(!"critical error"); return false; }
static void abort_process(void *arg, uint16_t psp) { (void)arg; (void)psp; }
static bool stopped(void *arg) { (void)arg; return false; }
static struct dos_file_ops ops = { memory_check, memory_read, memory_write, memory_release, wall, wall, pause_time,
    critical, abort_process, stopped, 0, 0 };

static struct dos_file_frame frame(unsigned ax)
{ return (struct dos_file_frame){ (uint16_t)ax, 0, 0, 0, 0x5000, 0x5000, 0, 0, 0, 0x0ed4, 0x1000, 0x1234, 0x6000, 0x8000 }; }
static struct dos_file_frame call(struct dos_file_frame f)
{ unsigned ax = f.ax; int r = dos_file_dispatch(&bridge, &f, DOS_FILE_V86, 0x21); if (r != DOS_FILE_DONE) fprintf(stderr, "AX=%04x result %d\n", ax, r); CHECK(r == DOS_FILE_DONE); return f; }
static void put(uint32_t at, const char *s) { strcpy((char *)guest + at, s); }
#define PATH1 0x50100u
#define PATH2 0x50500u
#define DATA  0x51000u   /* DS:1000h */
static struct dos_file_frame path(unsigned ax, const char *p, unsigned cx)
{ put(PATH1, p); struct dos_file_frame f = frame(ax); f.dx = 0x100; f.cx = (uint16_t)cx; return call(f); }
static unsigned handle_ok(struct dos_file_frame f) { CHECK(!(f.flags & 1)); return f.ax; }
static void close_h(unsigned h) { struct dos_file_frame f = frame(0x3e00); f.bx = (uint16_t)h; CHECK(!(call(f).flags & 1)); }
static unsigned write_h(unsigned h, unsigned n)
{ struct dos_file_frame f = frame(0x4000); f.bx = (uint16_t)h; f.cx = (uint16_t)n; f.dx = 0x1000; f = call(f); CHECK(!(f.flags & 1)); return f.ax; }
static unsigned read_h(unsigned h, unsigned n)
{ struct dos_file_frame f = frame(0x3f00); f.bx = (uint16_t)h; f.cx = (uint16_t)n; f.dx = 0x1000; f = call(f); CHECK(!(f.flags & 1)); return f.ax; }
static uint32_t seek_h(unsigned h, unsigned origin, uint32_t at)
{ struct dos_file_frame f = frame(0x4200 | origin); f.bx = (uint16_t)h; f.cx = (uint16_t)(at >> 16); f.dx = (uint16_t)at;
  f = call(f); CHECK(!(f.flags & 1)); return (uint32_t)f.dx << 16 | f.ax; }
static uint8_t byte_at(uint32_t off, unsigned seed) { return (uint8_t)((off * 131 + seed) & 0xff); }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    fd = open(argv[1], O_RDWR); CHECK(fd >= 0);
    struct stat st; CHECK(!fstat(fd, &st)); device.capacity = (uint64_t)st.st_size / 512;
    OK(cache_init(&cache, 1u << 20)); vfs_init(&space);
    OK(fs_ro_mount(&ntfs, &ntfs_ops, &cache, &device, 0, device.capacity)); CHECK(ntfs.writable);
    OK(vfs_attach_ro(&space, 3, &ntfs)); OK(vfs_table_init(&space, &table, 3)); /* native D:, guest C: */
    memset(guest, 0xa7, sizeof(guest));
    guest[0x24 * 4] = 0x34; guest[0x24 * 4 + 1] = 0x12; guest[0x24 * 4 + 2] = 0x00; guest[0x24 * 4 + 3] = 0x70;
    dos_file_init(&bridge, 1, 77, &ops);
    struct dos_file_binding binding = { {0,0x8000}, {0,0x8100}, {0,0x8200}, {0,0x8300}, 0x30, 128,
        {0x1050,0xf000}, {0,0x8400}, {0,0x8500}, {0,0x8600}, {0x10,0x8600} };
    OK(dos_file_bind(&bridge, &binding)); OK(dos_file_map(&bridge, 2, &table, 3, false));
    static const char *names[] = { "CON", "AUX", "PRN", "NUL" };
    for (unsigned i = 0; i < 4; i++) {
        uint32_t at = 0x87000 + 0x20 * i; memset(guest + at, 0, 18); guest[at + 4] = 0x00; guest[at + 5] = 0x80;
        memcpy(guest + at + 10, names[i], strlen(names[i]));
        OK(dos_file_register_device(&bridge, names[i], (struct dos_file_far){(uint16_t)(0x20 * i), 0x8700}, i == 3 ? 0x84 : 0x83));
    }
    OK(dos_file_register_dpb(&bridge, 2, (struct dos_file_far){0, 0x8800}));
    OK(dos_file_lifecycle(&bridge, DOS_FILE_PSP_CREATE, 0x2000, 0, (struct dos_file_far){0, 0x2100}));

    /* 39h MKDIR, 3Ch CREATE, 40h WRITE in 512-byte records, 42h LSEEK. */
    CHECK(!(path(0x3900, "C:\\SAVEGAME", 0).flags & 1));
    unsigned h = handle_ok(path(0x3c00, "C:\\SAVEGAME\\SLOT1.DAT", 0));
    for (uint32_t at = 0; at < 64000; at += 512) {
        for (unsigned i = 0; i < 512; i++) guest[DATA + i] = byte_at(at + i, 1);
        CHECK(write_h(h, 512) == 512);
    }
    CHECK(seek_h(h, 0, 1000) == 1000);
    for (unsigned i = 0; i < 100; i++) guest[DATA + i] = byte_at(1000 + i, 2);
    CHECK(write_h(h, 100) == 100);
    /* 40h with CX=0 sets the file size (DOS truncation). */
    CHECK(seek_h(h, 0, 50000) == 50000); CHECK(write_h(h, 0) == 0);
    CHECK(seek_h(h, 2, 0) == 50000);
    close_h(h);
    /* 3Dh OPEN read-only, 3Fh READ back. */
    h = handle_ok(path(0x3d00, "C:\\SAVEGAME\\SLOT1.DAT", 0));
    CHECK(seek_h(h, 0, 990) == 990 && read_h(h, 20) == 20);
    for (unsigned i = 0; i < 20; i++) CHECK(guest[DATA + i] == byte_at(990 + i, 990 + i < 1000 ? 1 : 2));
    close_h(h);
    /* 5701h set time by handle; 4301h attributes; 4300h reads them back. */
    h = handle_ok(path(0x3d02, "C:\\SAVEGAME\\SLOT1.DAT", 0));
    struct dos_file_frame f = frame(0x5701); f.bx = (uint16_t)h;
    f.cx = (uint16_t)(10 << 11 | 20 << 5 | 15); f.dx = (uint16_t)((1999 - 1980) << 9 | 12 << 5 | 31);
    CHECK(!(call(f).flags & 1));
    f = frame(0x5700); f.bx = (uint16_t)h; f = call(f);
    CHECK(!(f.flags & 1) && f.cx == (uint16_t)(10 << 11 | 20 << 5 | 15) && f.dx == (uint16_t)((1999 - 1980) << 9 | 12 << 5 | 31));
    close_h(h);
    CHECK(!(path(0x4301, "C:\\SAVEGAME\\SLOT1.DAT", 0x01).flags & 1));
    f = path(0x4300, "C:\\SAVEGAME\\SLOT1.DAT", 0); CHECK(!(f.flags & 1) && (f.cx & 0x27) == 0x01);
    f = path(0x3d01, "C:\\SAVEGAME\\SLOT1.DAT", 0); CHECK((f.flags & 1) && f.ax == 5);   /* access denied */
    f = path(0x4100, "C:\\SAVEGAME\\SLOT1.DAT", 0); CHECK((f.flags & 1) && f.ax == 5);
    CHECK(!(path(0x4301, "C:\\SAVEGAME\\SLOT1.DAT", 0x20).flags & 1));
    /* 56h RENAME across directories; 41h DELETE; 3Ah RMDIR. */
    h = handle_ok(path(0x3c00, "C:\\TEMP.TMP", 0)); for (unsigned i = 0; i < 300; i++) guest[DATA + i] = byte_at(i, 3);
    CHECK(write_h(h, 300) == 300); close_h(h);
    put(PATH1, "C:\\TEMP.TMP"); put(PATH2, "C:\\SAVEGAME\\SLOT2.DAT");
    f = frame(0x5600); f.dx = 0x100; f.es = 0x5000; f.di = 0x500; CHECK(!(call(f).flags & 1));
    f = path(0x3d00, "C:\\TEMP.TMP", 0); CHECK((f.flags & 1) && f.ax == 2);
    h = handle_ok(path(0x3c00, "C:\\DOOMED.DAT", 0)); CHECK(write_h(h, 512) == 512); close_h(h);
    CHECK(!(path(0x4100, "C:\\DOOMED.DAT", 0).flags & 1));
    f = path(0x3a00, "C:\\SAVEGAME", 0); CHECK(f.flags & 1);                               /* not empty */
    CHECK(!(path(0x3900, "C:\\EMPTY", 0).flags & 1) && !(path(0x3a00, "C:\\EMPTY", 0).flags & 1));
    /* 6Ch extended open/create (create if missing). LFN functions 71xxh are
     * served by the unified IFS over the same VFS calls; here a long name
     * made by the native side is reached through its NTFS 8.3 alias. */
    put(PATH1, "C:\\EXTENDED.DAT"); f = frame(0x6c00); f.si = 0x100; f.bx = 2; f.cx = 0; f.dx = 0x10; f = call(f);
    CHECK(!(f.flags & 1) && f.cx == 2); h = f.ax; for (unsigned i = 0; i < 700; i++) guest[DATA + i] = byte_at(i, 4);
    CHECK(write_h(h, 700) == 700); close_h(h);
    OK(vfs_mkdir(&table, "D:/Long Directory Name", 0));
    int vh = vfs_open(&table, "D:/Long Directory Name/Saved Game With Long Name.sav", VFS_WRITE | VFS_CREATE, VFS_DENY_NONE, 0);
    CHECK(vh >= 0); size_t done; CHECK(!vfs_write(&table, vh, "long", 4, &done) && done == 4); OK(vfs_close(&table, vh));
    h = handle_ok(path(0x3d00, "C:\\LONGDI~1\\SAVEDG~1.SAV", 0)); CHECK(read_h(h, 1000) == 4 && !memcmp(guest + DATA, "long", 4)); close_h(h);
    h = handle_ok(path(0x3d01, "C:\\LONGDI~1\\SAVEDG~1.SAV", 0)); CHECK(write_h(h, 4) == 4); close_h(h);
    /* 36h free space: a real NTFS count. */
    f = frame(0x3600); f.dx = 3; f = call(f); CHECK(f.ax != 0xffff && f.bx > 0 && f.cx > 0);
    /* 68h commit through a handle. */
    h = handle_ok(path(0x3d00, "C:\\SAVEGAME\\SLOT2.DAT", 0));
    f = frame(0x6800); f.bx = (uint16_t)h; CHECK(!(call(f).flags & 1)); close_h(h);

    dos_file_cancel(&bridge); vfs_table_destroy(&table);
    OK(vfs_detach(&space, 3)); CHECK(!ntfs.mounted);
    vfs_destroy(&space); cache_destroy(&cache); close(fd);
    printf("PASS fx-bc-ntfsw DOS INT 21h 39h/3Ch/3Dh/3Fh/40h/42h/41h/56h/3Ah/4300h/4301h/5700h/5701h/36h/68h/6Ch on NTFS checks=%u writes=%llu flushes=%llu\n",
           checks, (unsigned long long)writes, (unsigned long long)flushes);
    return 0;
}
