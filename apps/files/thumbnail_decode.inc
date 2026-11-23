/* SPDX-License-Identifier: MIT
 * Private worker-only decoder; reuse the pinned stb_image, no exported symbols. */
#define FT_SIDE 64
#define FT_SLOTS 64
#define FT_BYTES (4u * 1024u * 1024u)
/* 2 Mi pixels: a 1600 x 1200 photograph or a 1448 x 1086 wallpaper previews.
 * One decoder allocation holds at most the RGBA image (8 MiB) plus slack. */
#define FT_PIXELS (2048u * 1024u)
#define FT_ALLOC (FT_PIXELS * 4u + 65536u)
static void *ft_malloc(size_t n) { return n <= FT_ALLOC ? malloc(n) : NULL; }
static void *ft_realloc(void *p, size_t n) { return n <= FT_ALLOC ? realloc(p,n) : NULL; }
#define STBI_MALLOC(n) ft_malloc(n)
#define STBI_REALLOC(p,n) ft_realloc(p,n)
#define STBI_FREE(p) free(p)
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MAX_DIMENSIONS 4096
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wdouble-promotion"
#pragma clang diagnostic ignored "-Wframe-larger-than"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#include "../../third_party/stb/stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

struct ft_key { char path[FM_PATH]; uint64_t size; int64_t modified; };
struct ft_entry { struct ft_key key; uint32_t *pixels; uint64_t used; int valid; };
struct ft_job { struct ft_key key; struct fm_vfs fs; unsigned slot; uint32_t *pixels; };
struct files_thumbnails {
    struct ft_entry cache[FT_SLOTS];
    /* fx-bigfolders: list->previews, one pointer per row (row_capacity >= the list's count); only the rows in
     * [shown_first, shown_end) can be set (the visible page, thumb_range). */
    const uint32_t **rows; unsigned row_capacity, shown_first, shown_end;
    uint64_t clock;
    int busy;
};
static int ft_equal(const struct ft_key *a, const struct ft_key *b)
{ return a->size == b->size && a->modified == b->modified && !strcmp(a->path,b->path); }
static int ft_meta(const struct ft_key *key, const struct fm_meta *m)
{ return m->type == FM_FILE && m->size == key->size && m->modified == key->modified; }
static void ft_job_free(struct ft_job *job)
{ if (job) { free(job->pixels); free(job); } }
static uint32_t *ft_picture(const unsigned char *data, size_t size)
{
    int w=0,h=0,n=0;
    if (!data || !size || size>FT_BYTES || !stbi_info_from_memory(data,(int)size,&w,&h,&n) ||
        w<=0 || h<=0 || w>4096 || h>4096 || (uint64_t)w*(uint64_t)h>FT_PIXELS) return NULL;
    unsigned char *rgba=stbi_load_from_memory(data,(int)size,&w,&h,&n,4);
    if (!rgba) return NULL;
    uint32_t *out=calloc(FT_SIDE*FT_SIDE,sizeof(*out));
    if (out) {
        unsigned dw=FT_SIDE,dh=FT_SIDE;
        if (w>h) dh=(unsigned)h*FT_SIDE/(unsigned)w;
        else dw=(unsigned)w*FT_SIDE/(unsigned)h;
        if (!dw) dw=1;
        if (!dh) dh=1;
        unsigned left=(FT_SIDE-dw)/2,top=(FT_SIDE-dh)/2;
        for (unsigned y=0;y<dh;y++) for (unsigned x=0;x<dw;x++) {
            unsigned sx=x*(unsigned)w/dw,sy=y*(unsigned)h/dh;
            const unsigned char *p=rgba+((size_t)sy*(unsigned)w+sx)*4;
            out[(top+y)*FT_SIDE+left+x]=(uint32_t)p[3]<<24 | (uint32_t)p[0]<<16 | (uint32_t)p[1]<<8 | p[2];
        }
    }
    stbi_image_free(rgba);
    return out;
}
/* Kept optional for small controller-only host harnesses; the native Files
 * program always links the provider and its existing OLE/metafile readers. */
extern uint32_t *files_office_thumbnail(const void *,size_t,
    uint32_t *(*)(const unsigned char *,size_t)) __attribute__((weak));
static uint32_t *ft_decode(const unsigned char *data,size_t size)
{
    static const unsigned char ole[]={0xd0,0xcf,0x11,0xe0,0xa1,0xb1,0x1a,0xe1};
    if (size>=8 && !memcmp(data,ole,8))
        return files_office_thumbnail ? files_office_thumbnail(data,size,ft_picture) : NULL;
    return ft_picture(data,size);
}
/* Called only on the existing scan worker. Stat twice to refuse a file that
 * changed between enumeration, the read and publication. No writes. */
static void ft_read(struct ft_job *job)
{
    const struct fm_vfs *fs=&job->fs;
    struct fm_meta m;
    if (!job->key.size || job->key.size>FT_BYTES || !fs->stat_path || !fs->open || !fs->read || !fs->close ||
        fs->stat_path(fs->ctx,job->key.path,&m) || !ft_meta(&job->key,&m)) return;
    unsigned char *data=malloc((size_t)job->key.size);
    if (!data) return;
    int fd=fs->open(fs->ctx,job->key.path,0);
    size_t at=0; int error=fd<0;
    while (!error && at<job->key.size) {
        unsigned room=(unsigned)(job->key.size-at);
        if (room>FM_CHUNK) room=FM_CHUNK;
        int got=fs->read(fs->ctx,fd,data+at,room);
        if (got<=0 || (unsigned)got>room) error=1;
        else at+=(unsigned)got;
    }
    if (fd>=0 && fs->close(fs->ctx,fd)) error=1;
    if (!error && !fs->stat_path(fs->ctx,job->key.path,&m) && ft_meta(&job->key,&m))
        job->pixels=ft_decode(data,at);
    free(data);
}
