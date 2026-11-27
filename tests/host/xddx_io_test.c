/* Native read-only handles, owner teardown and Radeon option parsing.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_io.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static unsigned live, attempts, fail, opens, closes, reads;
static long error;
static size_t position, chunk;
static const char content[] = "alpha\nbeta\n01234567";
static void *alloc(void *ctx, size_t n)
{ (void)ctx; if (++attempts == fail) return NULL; void *p = malloc(n); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t n) { (void)ctx; (void)n; assert(p && live); live--; free(p); }
static int open_file(void *ctx, const char *path, void **handle)
{ (void)ctx; assert(!strcmp(path, "edid")); if (error) return -5; opens++; *handle = &position; position = 0; return 0; }
static long read_file(void *ctx, void *handle, void *out, size_t bytes)
{
    (void)ctx; assert(handle == &position); reads++;
    if (error) return error;
    size_t remaining = sizeof(content) - 1 - position;
    if (bytes > remaining) bytes = remaining;
    if (bytes > chunk) bytes = chunk;
    memcpy(out, content + position, bytes); position += bytes; return (long)bytes;
}
static int close_file(void *ctx, void *handle) { (void)ctx; assert(handle == &position); closes++; return error ? -5 : 0; }
static void scanner_tests(void)
{
    const char *cases[] = {"640x480", "  +1024x-768suffix", "-2147483648x2147483647", "bad", "123z456", "", "-2x0"};
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        int a = 99, b = 88, c = 99, d = 88;
        int got = xddx_scan_integers(cases[i], "%dx%d", &a, &b), want = sscanf(cases[i], "%dx%d", &c, &d);
        assert(got == want && a == c && b == d);
    }
    unsigned a[8], b[8]; const char *values = "0,1,2,3,4,5,6,4294967295";
    assert(xddx_scan_integers(values, "%u,%u,%u,%u,%u,%u,%u,%u", a,a+1,a+2,a+3,a+4,a+5,a+6,a+7) == 8);
    assert(sscanf(values, "%u,%u,%u,%u,%u,%u,%u,%u", b,b+1,b+2,b+3,b+4,b+5,b+6,b+7) == 8);
    assert(!memcmp(a,b,sizeof(a)));
    a[0] = 5; assert(xddx_scan_integers("4294967296", "%u", a) == 0 && a[0] == 5);
    const char *numbers[] = {"0x123tail", "010", "-5", "184467440737095516160", "+0", "nonsense", "0x"};
    for (unsigned i = 0; i < sizeof(numbers) / sizeof(*numbers); i++) {
        char *x, *y; unsigned long got = xddx_strtoul(numbers[i], &x, 0), want = strtoul(numbers[i], &y, 0);
        assert(got == want && x == y);
    }
}
int main(void)
{
    struct xddx_services services = {.alloc = alloc, .free = release};
    struct xddx p = {.sv = &services}; xddx_current = &p;
    assert(xddx_file_open("edid",0) == -1);
    services.file_open = open_file; services.file_read = read_file; services.file_close = close_file;
    assert(xddx_file_open("edid",1) == -1 && !opens);
    assert(!xddx_fopen("edid","w") && !xddx_fopen("edid","r+"));
    fail = attempts + 1; assert(xddx_file_open("edid",0) == -1 && !opens); fail = 0;
    error = -5; assert(xddx_file_open("edid",0) == -1 && !live); error = 0;
    int fd = xddx_file_open("edid",0); assert(fd == 4);
    char text[32] = {0}; chunk = 3;
    assert(xddx_file_read(fd,text,6) == 3 && !memcmp(text,"alp",3));
    assert(xddx_file_read(fd,NULL,0) == 0 && xddx_file_read(fd,NULL,1) == -1);
    error = -5; assert(xddx_file_read(fd,text,1) == -1); error = 0;
    assert(xddx_file_close(fd) == 0 && xddx_file_close(fd) == -1 && !live);
    struct xddx_file *stream = xddx_fopen("edid","rb"); assert(stream);
    assert(xddx_fread(text,2,4,stream) == 4 && !memcmp(text,content,8));
    assert(xddx_fread(text,(size_t)-1,2,stream) == 0);
    assert(xddx_fclose(stream) == 0 && xddx_fclose(stream) == -1);
    stream = xddx_fopen("edid","r"); assert(stream);
    assert(xddx_fgets(text,sizeof(text),stream) && !strcmp(text,"alpha\n"));
    assert(xddx_fgets(text,3,stream) && !strcmp(text,"be"));
    error = -5; assert(!xddx_fgets(text,sizeof(text),stream));
    assert(xddx_fclose(stream) == -1 && !live); error = 0;
    for (unsigned i = 0; i < 8; i++) { p.alloc_owner = i % 2 + 1; assert(xddx_file_open("edid",0) >= 4); }
    assert(xddx_file_open("edid",0) == -1);
    xddx_free_owner(1); assert(live == 4);
    p.alloc_owner = 0; assert(xddx_file_open("edid",0) >= 4);
    xddx_free_owner(0); assert(live == 4);
    struct xddx second = {.sv = &services}; xddx_current = &second;
    assert(xddx_file_read(4,text,1) == -1); assert(xddx_file_open("edid",0) == 4);
    xddx_free_all(); assert(live == 4); xddx_current = &p;
    xddx_free_all(); assert(!live && opens == closes && reads);
    scanner_tests(); xddx_current = NULL;
    puts("xddx IO: PASS (partial/error/EOF reads, stream/OOM/refusal, eight-handle bound, instance isolation, owner/all teardown; integer option scanner/overflow)");
    return 0;
}
