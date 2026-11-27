/* SPDX-License-Identifier: MIT
 * Actual codecs, POSIX document storage and libciuki byte-I/O wrappers.
 * Only the kernel transport is substituted: reject >1 MiB and return
 * short transfers, as the guest does. No guest or disk image is run. */
#include "rich.h"
#include "image.h"
#include "links.h"
#include "../ciuknote/doc.h"
#include "../../../apps/mail/store.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ciuki/abi.h>

ssize_t __real_read(int, void *, size_t);
ssize_t __real_write(int, const void *, size_t);
struct _reent { int _errno; };
typedef ssize_t _ssize_t;
static struct _reent reent;
static struct _reent *__getreent(void) { return &reent; }
static unsigned calls, rejected, interrupt_next;
static int force_error;
static uint32_t transport(unsigned nr, int fd, uintptr_t ptr, size_t n, uint32_t lo, uint32_t hi)
{
    calls++;
    if (n > CIUKI_IO_MAX) { rejected++; return (uint32_t)-EINVAL; }
    if (force_error) return (uint32_t)-force_error;
    if (interrupt_next) { interrupt_next = 0; return (uint32_t)-EINTR; }
    if (n > 65536) n = 65536;
    off_t off = (off_t)((uint64_t)lo | (uint64_t)hi << 32);
    ssize_t r = nr == CIUKI_SYS_READ ? __real_read(fd, (void *)ptr, n) :
                nr == CIUKI_SYS_WRITE ? __real_write(fd, (void *)ptr, n) :
                nr == CIUKI_SYS_PREAD ? pread(fd, (void *)ptr, n, off) :
                pwrite(fd, (void *)ptr, n, off);
    return r < 0 ? (uint32_t)-errno : (uint32_t)r;
}
static int32_t result(struct _reent *r, uint32_t v)
{
    int32_t value = (int32_t)v;
    if (value < 0) { r->_errno = -value; return -1; }
    return value;
}
static uint32_t high(int64_t n) { return (uint64_t)n >> 32; }
#define RET(v) result(__getreent(), (v))
#define CU_PTR(p) ((uintptr_t)(p))
#define CU_CALL(n,b,c,d,s,i,p) transport(CIUKI_SYS_##n,b,c,d,s,i)
#define read sdk_read
#define write sdk_write
#define pread sdk_pread
#define pwrite sdk_pwrite
#include "io_wrappers.inc"
#undef read
#undef write
#undef pread
#undef pwrite
ssize_t __wrap_read(int fd, void *p, size_t n)
{ ssize_t r = sdk_read(fd, p, n); if (r < 0) errno = reent._errno; return r; }
ssize_t __wrap_write(int fd, const void *p, size_t n)
{ ssize_t r = sdk_write(fd, p, n); if (r < 0) errno = reent._errno; return r; }

int __real_rename(const char *,const char *);
static unsigned rename_rejected, fail_publish;
int __wrap_rename(const char *from,const char *to)
{
    struct stat st;
    if(!stat(to,&st)) { rename_rejected++;errno=EEXIST;return -1; }
    if(fail_publish && strstr(from,".cn~")) { fail_publish=0;errno=EIO;return -1; }
    return __real_rename(from,to);
}

static const char italian[] = "Città: à è é ì ò ù; “Ciuki” e l’amico.\tFine\nSeconda riga\n";
static void same(const struct wp_doc *a, const struct wp_doc *b, int rich)
{
    assert(a->len == b->len && !memcmp(a->text, b->text, a->len));
    if (!rich) return;
    if (a->has_page) {
        assert(b->has_page);
        assert(!memcmp(&a->page, &b->page, sizeof(a->page)));
    }
    assert(a->npara == b->npara);
    for (unsigned i = 0; i < a->npara; i++) assert(wp_pattr_eq(&a->paras[i].a, &b->paras[i].a));
    for (size_t i = 0; i < a->len; i = wp_next(a, i)) {
        struct wp_cattr x = wp_attr_of(a, i), y = wp_attr_of(b, i);
        assert(x.flags == y.flags && x.size == y.size);
        assert(!strcmp(a->fonts[x.font].name, b->fonts[y.font].name));
        assert(a->colors[x.color] == b->colors[y.color]);
        struct wp_pic *p = wp_pic_at(a, i), *q = wp_pic_at(b, i);
        assert(!!p == !!q);
        if (p) {
            assert(p->kind == q->kind && p->len == q->len && (!p->len || !memcmp(p->data, q->data, p->len)));
            assert(p->objkind == q->objkind && p->objlen == q->objlen);
            assert(!strcmp(p->cls, q->cls));
            if (p->objlen) assert(!memcmp(p->objdata, q->objdata, p->objlen));
            assert(p->goalw == q->goalw && p->goalh == q->goalh);
        }
    }
}
static int write_format(const struct wp_doc *d, unsigned fmt, char **data, size_t *n)
{ return fmt == 0 ? wp_rtf_write(d, data, n) : fmt == 1 ? wp_word_write(d, data, n) : fmt == 2 ? wp_write_write(d, data, n) : wp_text_write_as(d, data, n, 1, fmt == 4 ? WP_TEXT_UTF16 : fmt == 5 ? WP_TEXT_DOS : WP_TEXT_UTF8); }
static int read_format(struct wp_doc *d, unsigned fmt, const char *data, size_t n)
{
    struct wp_report report;
    return fmt == 0 ? wp_rtf_read(d, data, n, &report) : fmt == 1 ? wp_word_read(d, (const uint8_t *)data, n, &report) :
           fmt == 2 ? wp_write_read(d, (const uint8_t *)data, n, &report) : wp_text_read_as(d, data, n, fmt == 5 ? WP_TEXT_DOS : WP_TEXT_AUTO);
}
static void roundtrip(const char *root, struct wp_doc *d, unsigned fmt)
{
    static const char *ext[] = {"rtf", "doc", "wri", "txt", "unicode.txt", "dos.txt"};
    const struct cn_fs *fs = cn_native_fs();
    char *data = NULL; size_t n = 0;
    int e = write_format(d, fmt, &data, &n);
    if (e) fprintf(stderr, "export %s: %d\n", ext[fmt], e);
    assert(!e);
    for (unsigned drive = 0; drive < 2; drive++) {
        char path[CN_PATH]; snprintf(path, sizeof(path), "%s/%c/Lettera città di Ciuki.%s", root, drive ? 'E' : 'C', ext[fmt]);
        interrupt_next = 1;
        assert(!fs->save(NULL, path, data, n));
        assert(!fs->save(NULL, path, data, n)); /* same named file, native FAT rename semantics */
        char *raw = malloc((16u << 20) + 1); assert(raw); size_t bytes = 0;
        interrupt_next = 1;
        assert(!fs->load(NULL, path, raw, (16u << 20) + 1, &bytes));
        assert(bytes == n && !memcmp(raw, data, n));
        struct wp_doc copy; assert(!wp_init(&copy));
        e = read_format(&copy, fmt, raw, bytes);
        if (e) fprintf(stderr, "reopen %s: %d\n", ext[fmt], e);
        assert(!e); same(d, &copy, fmt < 3);
        wp_free(&copy); free(raw); assert(!unlink(path));
    }
    free(data);
}
static void io_contract(const char *root)
{
    char path[CN_PATH]; snprintf(path, sizeof(path), "%s/io", root);
    int fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0600); assert(fd >= 0);
    char *data = malloc(CIUKI_IO_MAX + 1); assert(data); memset(data, 'x', CIUKI_IO_MAX + 1);
    assert(_write_r(&reent, fd, data, CIUKI_IO_MAX + 1) == 65536);
    off_t position=lseek(fd,0,SEEK_CUR);assert(position==65536);
    assert(sdk_pwrite(fd, data, CIUKI_IO_MAX + 1, 7) == 65536);
    assert(sdk_pread(fd, data, CIUKI_IO_MAX + 1, 7) == 65536);
    assert(lseek(fd,0,SEEK_CUR)==position);
    assert(lseek(fd, 0, SEEK_SET) == 0);
    assert(_read_r(&reent, fd, data, CIUKI_IO_MAX + 1) == 65536);
    assert(!sdk_read(fd, data, 0) && !sdk_write(fd, data, 0));
    force_error = EAGAIN; assert(sdk_read(fd, data, CIUKI_IO_MAX + 1) == -1 && reent._errno == EAGAIN);
    force_error = EINTR; assert(sdk_pwrite(fd, data, CIUKI_IO_MAX + 1, 0) == -1 && reent._errno == EINTR);
    force_error = 0; assert(!close(fd)); assert(!unlink(path)); free(data);
    puts("PASS libc I/O: bounded read/write/pread/pwrite, short transfers, zero, EAGAIN, EINTR");
}
static void text_editors(const char *root)
{
    char path[CN_PATH]; snprintf(path, sizeof(path), "%s/C/Sorgente città.c", root);
    const struct cn_fs *fs = cn_native_fs();
    size_t n = strlen(italian); char encoded[512], decoded[512];
    size_t bytes = cn_encode(italian, n, 1, encoded), got = 0, length = 0; int crlf = 0;
    assert(!fs->save(NULL, path, encoded, bytes));
    assert(!fs->load(NULL, path, decoded, sizeof(decoded), &got) && got == bytes);
    assert(!cn_decode(decoded, got, encoded, sizeof(encoded), &length, &crlf));
    assert(crlf && length == n && !memcmp(encoded, italian, n));
    fail_publish=1;
    assert(fs->save(NULL,path,"replacement",11)==-EIO && !fail_publish);
    got=0;assert(!fs->load(NULL,path,decoded,sizeof(decoded),&got) && got==bytes);
    assert(!cn_decode(decoded,got,encoded,sizeof(encoded),&length,&crlf) && length==n && !memcmp(encoded,italian,n));
    assert(!unlink(path)); puts("PASS shared CiukNote/CiukIDE text storage: Italian UTF-8/CRLF, repeated save and failed publication rollback");
}
static void mail(const char *root)
{
    char path[CN_PATH]; snprintf(path, sizeof(path), "%s/Mail", root);
    struct mail_store store; assert(!store_open(&store, path));
    size_t n = (2u << 20) + 17; char *data = malloc(n); assert(data);
    memset(data, 'a', n); memcpy(data, italian, strlen(italian));
    char file[24]; assert(!store_add(&store, "Drafts", data, n, 0, file));
    assert(!store_set_flags(&store,"Drafts",file,1));assert(!store_set_flags(&store,"Drafts",file,2));
    assert(store_flags(&store,"Drafts",file)==2);
    char *copy = NULL; size_t bytes = 0; assert(!store_read(&store, "Drafts", file, &copy, &bytes));
    assert(bytes == n && !memcmp(data, copy, n)); free(copy); free(data);
    puts("PASS Mail Drafts: 2 MiB message save/reopen byte equality");
}

static void encodings(const char *root)
{
    struct wp_doc doc, copy; assert(!wp_init(&doc) && !wp_init(&copy));
    assert(!wp_text_read(&doc, italian, strlen(italian)));
    char *raw = NULL; size_t n = 0;
    assert(wp_text_write_as(&doc, &raw, &n, 1, WP_TEXT_DOS) == -EILSEQ && !raw && !n);
    assert(!wp_text_read(&doc, "à è é ì ò ù\tCiuki\n", strlen("à è é ì ò ù\tCiuki\n")));
    roundtrip(root, &doc, 5);
    /* The UTF-16 BOM makes double-click/automatic Open unambiguous. */
    assert(!wp_text_read(&doc, "à “Ciuki” 🐕\n", strlen("à “Ciuki” 🐕\n")));
    roundtrip(root, &doc, 4);
    assert(!wp_text_write_as(&doc, &raw, &n, 1, WP_TEXT_UTF16));
    assert(n > 2 && (uint8_t)raw[0] == 255 && (uint8_t)raw[1] == 254);
    /* Read the corresponding big-endian file too. */
    for (size_t i = 0; i < n; i += 2) { char b = raw[i]; raw[i] = raw[i+1]; raw[i+1] = b; }
    assert(!wp_text_read(&copy, raw, n)); same(&doc, &copy, 0);
    assert(wp_text_read(&copy, raw, n - 1) == -EILSEQ); same(&doc, &copy, 0);
    const char *bad[] = {"\xff\xfe\x00\xd8", "\xff\xfe\x00\xdc", "\xff\xfe\x00\xd8\x61\x00"};
    size_t sizes[] = {4,4,6};
    for (unsigned i = 0; i < 3; i++) { assert(wp_text_read(&copy, bad[i], sizes[i]) == -EILSEQ); same(&doc, &copy, 0); }
    free(raw); wp_free(&doc); wp_free(&copy);
    assert(!wp_init(&doc));
    const char rtf[]="{\\rtf1\\ansi\\ansicpg1252\\uc1 \\'e0 \\'e8 \\'e9 \\'ec \\'f2 \\'f9 \\u8220?Ciuki\\u8221? {\\uc0\\u8364} \\u-10179?\\u-9195?\\par}";
    assert(!wp_rtf_read(&doc,rtf,strlen(rtf),NULL));
    assert(!strcmp(doc.text,"à è é ì ò ù “Ciuki” € 🐕"));roundtrip(root,&doc,0);wp_free(&doc);
    puts("PASS Unicode and DOS text: Italian CP850, UTF-16 LE/BE/surrogates, unrepresentable quotes, damaged input atomicity");
}
static void pictures_objects(const char *root)
{
    struct wp_doc doc; assert(!wp_init(&doc));
    struct wp_cattr normal = wp_default_cattr();
    assert(!wp_append(&doc, italian, strlen(italian), &normal));
    doc.paras[0].a.bullet=1;doc.paras[0].a.left=360;doc.paras[0].a.first=-360;
    struct wp_cstyle red = {.font=2,.size=36,.color=wp_color_add(&doc,0xff0000),.set=WP_BOLD|WP_UNDERLINE};
    assert(!wp_style_chars(&doc,0,6,&red));
    uint32_t pixels[]={0xff0000,0x00ff00,0x0000ff,0xffffff};uint8_t *png;size_t n;
    assert(!wp_image_png(pixels,2,2,&png,&n));
    struct wp_pic *pic=wp_pic_new(WP_PIC_PNG,png,n);assert(pic);free(png);
    pic->pw=pic->ph=2;pic->goalw=pic->goalh=720;
    assert(!wp_insert_pic(&doc,doc.len,pic,&normal));
    roundtrip(root,&doc,0);
    /* OLE1 LinkedObject: source filename contains CP1252 quotes and accents. */
    uint8_t object[256]={1,5,0,0,1,0,0,0};size_t at=8;
    const char *fields[]={"Package",("C:\\Lettera citt\xe0 \x93" "Ciuki\x94.txt"),""};
    for(unsigned i=0;i<3;i++) { size_t bytes=strlen(fields[i])+1;object[at]=(uint8_t)bytes;at+=4;memcpy(object+at,fields[i],bytes);at+=bytes; }
    at+=12; /* empty NetworkName, reserved DWORD, LinkUpdateOption */
    struct wp_link_info link;assert(!wp_link_info(object,at,&link));
    assert(!strcmp(link.source,"C:\\Lettera città “Ciuki”.txt"));
    pic=wp_pic_new(WP_PIC_NONE,NULL,0);assert(pic);
    pic->goalw=pic->goalh=1440;pic->objkind=WP_OBJ_LINK;strcpy(pic->cls,"Package");pic->objlen=(uint32_t)at;pic->objdata=malloc(at);assert(pic->objdata);memcpy(pic->objdata,object,at);
    assert(!wp_insert_pic(&doc,doc.len,pic,&normal));roundtrip(root,&doc,0);
    wp_free(&doc);
    puts("PASS RTF rich round trip: colours, bullets, PNG, linked object bytes and accented smart-quote source path");
}

int main(int argc, char **argv)
{
    assert(argc == 2); const char *root = argv[1]; char path[CN_PATH];
    for (unsigned i = 0; i < 2; i++) { snprintf(path, sizeof(path), "%s/%c", root, i ? 'E' : 'C'); assert(!mkdir(path, 0700)); }
    char resolved[CN_PATH];
    assert(!cn_resolve(resolved,"/","C:\\Documents\\Lettera città.rtf") && !strcmp(resolved,"/Documents/Lettera città.rtf"));
    assert(!cn_resolve(resolved,"/","E:\\Documents\\Lettera città.rtf") && !strcmp(resolved,"/mnt/e/Documents/Lettera città.rtf"));
    assert(!cn_resolve(resolved,"/","E:\\..\\Lettera città.rtf") && !strcmp(resolved,"/mnt/e/Lettera città.rtf"));
    io_contract(root);
    struct wp_doc doc; assert(!wp_init(&doc));
    for (unsigned fmt = 0; fmt < 6; fmt++) roundtrip(root, &doc, fmt);
    struct wp_cattr normal = wp_default_cattr();
    assert(!wp_append(&doc, italian, strlen(italian), &normal));
    struct wp_cstyle style = {.font = 1, .size = 28, .color = -1, .set = WP_BOLD | WP_ITALIC | WP_UNDERLINE};
    assert(!wp_style_chars(&doc, 0, 6, &style));
    doc.paras[0].a.align = WP_RIGHT; doc.paras[0].a.left = 720; doc.paras[0].a.first = -360;
    doc.paras[0].a.ntabs = 2; doc.paras[0].a.tabs[0] = 1440; doc.paras[0].a.tabs[1] = 2880;
    doc.paras[0].a.tab_align[1] = WP_TAB_DECIMAL;
    doc.has_page = 1; doc.page = (struct wp_page_setup){11906,16838,720,1440,1080,720,1};
    for (unsigned fmt = 0; fmt < 5; fmt++) roundtrip(root, &doc, fmt);
    /* Long files cross both the ABI maximum and the guest's short-transfer size. */
    assert(!wp_reset(&doc));
    char *long_text = malloc((2u << 20) + 1); assert(long_text); memset(long_text, 'a', 2u << 20);
    assert(!wp_append(&doc, long_text, 2u << 20, &normal)); free(long_text);
    for (unsigned fmt = 0; fmt < 6; fmt++) roundtrip(root, &doc, fmt);
    assert(!wp_reset(&doc));assert(!wp_append(&doc,italian,strlen(italian),&normal));
    struct wp_cstyle red={.font=2,.size=36,.color=wp_color_add(&doc,0xff0000),.set=WP_BOLD|WP_UNDERLINE};
    assert(!wp_style_chars(&doc,0,6,&red));doc.paras[0].a.bullet=1;doc.paras[0].a.left=360;doc.paras[0].a.first=-360;
    roundtrip(root,&doc,0);roundtrip(root,&doc,1);
    char *unsupported=NULL;size_t unsupported_bytes=0;
    assert(wp_write_write(&doc,&unsupported,&unsupported_bytes)==-ENOTSUP && !unsupported && !unsupported_bytes);
    wp_free(&doc); encodings(root); pictures_objects(root); text_editors(root); mail(root);
    assert(!rejected && calls > 100 && !rename_rejected);
    puts("PASS WordPad RTF/DOC/WRI/Text/Unicode/DOS: empty, Italian styles/tabs, 2 MiB, spaced accented C/E paths");
    fflush(stdout);
    return 0;
}
