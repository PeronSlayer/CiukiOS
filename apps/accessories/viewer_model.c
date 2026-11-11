/* SPDX-License-Identifier: MIT
 * Image Viewer decoding and integer scaling. */
#include "viewer.h"
#if !defined(__linux__) && !defined(__APPLE__)
#include <unistd.h>
#else
/* Only these POSIX calls are needed; avoid host sysconf enums colliding with
 * the deliberately freestanding CiukiOS ABI used by the model harness. */
int close(int);
int fsync(int);
#endif

#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "../../third_party/stb/stb_image.h"
#include "../../third_party/stb/stb_image_write.h"
#include "viewer_tiff.inc"

static const char *extension(const char *name)
{
    const char *base = strrchr(name, '/');
    name = base ? base + 1 : name;
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? dot + 1 : "";
}
int viewer_is_image_name(const char *name)
{
    static const char *const known[] = { "png", "jpg", "jpeg", "jpe", "bmp", "gif", "xrgb", "tif", "tiff" };
    const char *e = extension(name);
    for (unsigned i = 0; i < sizeof(known) / sizeof(*known); i++) if (!strcasecmp(e, known[i])) return 1;
    return 0;
}
void viewer_free(struct viewer_image *im) { free(im->pixels); memset(im, 0, sizeof(*im)); }

int viewer_decode(const uint8_t *data, size_t size, const char *name, struct viewer_image *out)
{
    memset(out, 0, sizeof(*out));
    if (!data || !size) return -EINVAL;
    if(size>=4 && ((!memcmp(data,"II\x2a\0",4)) || (!memcmp(data,"MM\0\x2a",4))))return viewer_tiff_page(data,size,0,out);
    if (!strcasecmp(extension(name), "xrgb")) {
        /* Raw XRGB8888 (B,G,R,0) squares: the portrait and cached wallpapers. */
        size_t pixels = size / 4, side = 0;
        while ((side + 1) * (side + 1) <= pixels) side++;
        if (size % 4 || !side || side * side != pixels || side > VIEWER_MAX_SIDE) return -EINVAL;
        out->pixels = malloc(size);
        if (!out->pixels) return -ENOMEM;
        for (size_t i = 0; i < pixels; i++) {
            uint32_t v; memcpy(&v, data + 4 * i, 4); out->pixels[i] = v & 0xffffffu;
        }
        out->width = out->height = (int)side; strcpy(out->format, "XRGB");
        return 0;
    }
    if (size > VIEWER_MAX_FILE || size > 0x7fffffffu) return -EFBIG;
    int w, h, n;
    if (!stbi_info_from_memory(data, (int)size, &w, &h, &n)) return -EINVAL;
    if (w <= 0 || h <= 0 || w > VIEWER_MAX_SIDE || h > VIEWER_MAX_SIDE || (uint64_t)w * (uint64_t)h > VIEWER_MAX_PIXELS) return -EFBIG;
    unsigned char *rgba = stbi_load_from_memory(data, (int)size, &w, &h, &n, 4);
    if (!rgba) return -EINVAL;
    out->pixels = malloc((size_t)w * (size_t)h * 4);
    if (!out->pixels) { stbi_image_free(rgba); return -ENOMEM; }
    /* Composite transparency over the classic light grey checker colour. */
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
        unsigned r = rgba[4 * i], g = rgba[4 * i + 1], b = rgba[4 * i + 2], a = rgba[4 * i + 3];
        unsigned bg = 0xc0;
        r = (r * a + bg * (255 - a) + 127) / 255; g = (g * a + bg * (255 - a) + 127) / 255; b = (b * a + bg * (255 - a) + 127) / 255;
        out->pixels[i] = (r << 16) | (g << 8) | b;
    }
    stbi_image_free(rgba);
    out->width = w; out->height = h;
    static const uint8_t png[4] = { 0x89, 'P', 'N', 'G' };
    strcpy(out->format, size >= 4 && !memcmp(data, png, 4) ? "PNG" : size >= 2 && data[0] == 0xff && data[1] == 0xd8 ? "JPEG" :
                        size >= 2 && data[0] == 'B' && data[1] == 'M' ? "BMP" : size >= 3 && !memcmp(data, "GIF", 3) ? "GIF" : "IMAGE");
    return 0;
}

int viewer_rotate(struct viewer_image *im, int quarter_turns)
{
    int turns = ((quarter_turns % 4) + 4) % 4;
    if (!turns || !im->pixels) return 0;
    int w = im->width, h = im->height;
    if (turns == 2) {                         /* reverse the pixel order */
        for (size_t i = 0, j = (size_t)w * (size_t)h - 1; i < j; i++, j--) { uint32_t t = im->pixels[i]; im->pixels[i] = im->pixels[j]; im->pixels[j] = t; }
        return 0;
    }
    uint32_t *out = malloc((size_t)w * (size_t)h * 4);
    if (!out) return -ENOMEM;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        /* Clockwise: old (x, y) goes to (h - 1 - y, x); counter-clockwise: to (y, w - 1 - x). */
        int nx = turns == 1 ? h - 1 - y : y, ny = turns == 1 ? x : w - 1 - x;
        out[(size_t)ny * (size_t)h + (size_t)nx] = im->pixels[(size_t)y * (size_t)w + (size_t)x];
    }
    free(im->pixels); im->pixels = out; im->width = h; im->height = w;
    return 0;
}

static void bmp32(uint8_t *p, uint32_t n)
{ for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (8 * i)); }
int viewer_export_matches(const char *path, enum viewer_export_format format)
{
    if (!path) return 0;
    const char *e = extension(path);
    return format == VIEWER_BMP ? !strcasecmp(e, "bmp") :
           format == VIEWER_PNG ? !strcasecmp(e, "png") :
           format == VIEWER_JPEG ? (!strcasecmp(e, "jpg") || !strcasecmp(e, "jpeg") || !strcasecmp(e, "jpe")) :
           format == VIEWER_TIFF && (!strcasecmp(e,"tif") || !strcasecmp(e,"tiff"));
}
struct export_writer { FILE *file; size_t bytes; int error; };
static void export_bytes(void *ctx, void *data, int n)
{
    struct export_writer *w = ctx;
    if (w->error) return;
    if (n < 0 || (size_t)n > VIEWER_MAX_FILE - w->bytes) { w->error = -EFBIG; return; }
    errno = 0;
    if (fwrite(data, 1, (size_t)n, w->file) != (size_t)n) w->error = errno ? -errno : -EIO;
    else w->bytes += (size_t)n;
}
int viewer_export_pages(const char *path,unsigned pages,int (*page)(void *,unsigned,struct viewer_image *),void *ctx)
{ return viewer_export_pages_wang(path,pages,page,NULL,ctx); }
/* Baseline RGB pages, one strip each, IFD then BitsPerSample then pixels;
 * fx-bc-ax9: an optional tag 32932 (BYTE) after the pixels carries the
 * page's Wang annotations, as Imaging keeps them editable in TIFF files. */
int viewer_export_pages_wang(const char *path,unsigned pages,int (*page)(void *,unsigned,struct viewer_image *),
                             int (*notes)(void *,unsigned,uint8_t **,size_t *),void *ctx)
{
    if(!path || !viewer_export_matches(path,VIEWER_TIFF) || !pages || pages>256 || !page || strlen(path)+12>=VIEWER_PATH)return -EINVAL;
    char temp[VIEWER_PATH];snprintf(temp,sizeof(temp),"%s.XXXXXX",path);int fd=mkstemp(temp);if(fd<0)return -errno;
    FILE *f=fdopen(fd,"wb");if(!f) { int e=-errno;close(fd);remove(temp);return e; }
    struct export_writer wr={.file=f};uint8_t header[8]={'I','I',42,0,8,0,0,0};export_bytes(&wr,header,8);int e=wr.error;
    for(unsigned i=0;!e && i<pages;i++) {
        struct viewer_image im={0};uint8_t *blob=NULL;size_t blob_size=0;e=page(ctx,i,&im);
        if(!e && notes)e=notes(ctx,i,&blob,&blob_size);
        if(!e && blob_size>VIEWER_MAX_FILE)e=-EFBIG;
        uint64_t size=(uint64_t)(unsigned)im.width*(unsigned)im.height*3;
        unsigned entries=blob_size ? 11 : 10,ifd_bytes=2+12*entries+4+6;
        uint64_t total=ifd_bytes+size+(size&1)+(blob_size>4 ? blob_size+(blob_size&1) : 0);
        if(!e && (!im.pixels || im.width<=0 || im.height<=0 || im.width>VIEWER_MAX_SIDE || im.height>VIEWER_MAX_SIDE || size>VIEWER_MAX_FILE || wr.bytes+total>VIEWER_MAX_FILE))e=-EFBIG;
        if(!e) {
            uint32_t start=(uint32_t)wr.bytes,bps=start+ifd_bytes-6,pixels=start+ifd_bytes,annotations=pixels+(uint32_t)size+(uint32_t)(size&1);
            uint32_t values[]={ (uint32_t)im.width,(uint32_t)im.height,bps,1,2,pixels,3,(uint32_t)im.height,(uint32_t)size,1,annotations };
            const unsigned ids[]={256,257,258,259,262,273,277,278,279,284,VIEWER_WANG_TAG},types[]={4,4,3,3,3,4,3,4,4,3,1};
            uint8_t ifd[2+12*11+4+6]={0};ifd[0]=(uint8_t)entries;
            for(unsigned t=0;t<entries;t++) {
                uint8_t *p=ifd+2+t*12;p[0]=(uint8_t)ids[t];p[1]=(uint8_t)(ids[t]>>8);p[2]=(uint8_t)types[t];
                bmp32(p+4,t==2 ? 3 : t==10 ? (uint32_t)blob_size : 1);
                if(t==10 && blob_size<=4)memcpy(p+8,blob,blob_size);else bmp32(p+8,values[t]);
            }
            bmp32(ifd+2+12*entries,i+1<pages ? start+(uint32_t)total : 0);
            ifd[ifd_bytes-6]=ifd[ifd_bytes-4]=ifd[ifd_bytes-2]=8;export_bytes(&wr,ifd,ifd_bytes);
            uint8_t *row=malloc((size_t)im.width*3);if(!row)e=-ENOMEM;
            for(int y=0;!e && !wr.error && y<im.height;y++) {
                for(int x=0;x<im.width;x++) { uint32_t c=im.pixels[(size_t)y*im.width+x];row[3*x]=(uint8_t)(c>>16);row[3*x+1]=(uint8_t)(c>>8);row[3*x+2]=(uint8_t)c; }
                export_bytes(&wr,row,im.width*3);
            }
            free(row);uint8_t zero=0;if(size&1)export_bytes(&wr,&zero,1);
            if(blob_size>4)export_bytes(&wr,blob,(int)blob_size);
            if(blob_size>4 && (blob_size&1))export_bytes(&wr,&zero,1);
        }
        free(blob);viewer_free(&im);if(!e)e=wr.error;
    }
    if(!e && (fflush(f) || fsync(fileno(f))))e=-(errno ? errno : EIO);
    if(fclose(f) && !e)e=-(errno ? errno : EIO);
    if(!e)e=acc_publish_file(temp,path);else remove(temp);
    return e;
}
static int export_bmp(const struct viewer_image *im, struct export_writer *wr)
{
    size_t stride = ((size_t)im->width * 3 + 3) & ~(size_t)3;
    uint8_t header[54] = {'B', 'M'}, *row = calloc(1, stride);
    if (!row) return -ENOMEM;
    bmp32(header + 2, (uint32_t)(54 + stride * im->height)); bmp32(header + 10, 54);
    bmp32(header + 14, 40); bmp32(header + 18, (uint32_t)im->width); bmp32(header + 22, (uint32_t)im->height);
    header[26] = 1; header[28] = 24; bmp32(header + 34, (uint32_t)(stride * im->height));
    export_bytes(wr, header, sizeof(header));
    for (int y = im->height - 1; !wr->error && y >= 0; y--) {
        for (int x = 0; x < im->width; x++) {
            uint32_t rgb = im->pixels[(size_t)y * im->width + x];
            row[3 * x] = (uint8_t)rgb; row[3 * x + 1] = (uint8_t)(rgb >> 8); row[3 * x + 2] = (uint8_t)(rgb >> 16);
        }
        export_bytes(wr, row, (int)stride);
    }
    free(row);
    return wr->error;
}
static int export_one(void *ctx,unsigned index,struct viewer_image *out)
{
    (void)index;const struct viewer_image *im=ctx;
    if(!im || !im->pixels || im->width<=0 || im->height<=0 || (uint64_t)(unsigned)im->width*(unsigned)im->height>VIEWER_MAX_PIXELS)return -EINVAL;
    *out=*im;size_t n=(size_t)im->width*im->height*4;out->pixels=malloc(n);if(!out->pixels)return -ENOMEM;memcpy(out->pixels,im->pixels,n);return 0;
}
int viewer_export(const struct viewer_image *im, const char *path, enum viewer_export_format format, int quality)
{
    if(format==VIEWER_TIFF)return viewer_export_pages(path,1,export_one,(void *)im);
    if (!im || !im->pixels || !path || !*path || im->width <= 0 || im->height <= 0 ||
        im->width > VIEWER_MAX_SIDE || im->height > VIEWER_MAX_SIDE ||
        (uint64_t)im->width * im->height > VIEWER_MAX_PIXELS) return -EINVAL;
    if (!viewer_export_matches(path, format) || (format == VIEWER_JPEG && (quality < 1 || quality > 100))) return -EINVAL;
    size_t output_stride = ((size_t)im->width * 3 + 3) & ~(size_t)3;
    if (format == VIEWER_BMP && 54 + output_stride * (size_t)im->height > VIEWER_MAX_FILE) return -EFBIG;
    if (strlen(path) + 12 >= VIEWER_PATH) return -ENAMETOOLONG;
    char temp[VIEWER_PATH]; snprintf(temp, sizeof(temp), "%s.XXXXXX", path);
    int fd = mkstemp(temp);
    if (fd < 0) return -errno;
    FILE *f = fdopen(fd, "wb");
    if (!f) { int e = errno; close(fd); remove(temp); return -e; }
    struct export_writer wr = { .file = f };
    int e = 0;
    if (format == VIEWER_BMP) e = export_bmp(im, &wr);
    else {
        size_t count = (size_t)im->width * im->height;
        uint8_t *rgb = malloc(count * 3);
        if (!rgb) e = -ENOMEM;
        else {
            for (size_t i = 0; i < count; i++) {
                rgb[3 * i] = (uint8_t)(im->pixels[i] >> 16);
                rgb[3 * i + 1] = (uint8_t)(im->pixels[i] >> 8);
                rgb[3 * i + 2] = (uint8_t)im->pixels[i];
            }
            int ok = format == VIEWER_PNG ? stbi_write_png_to_func(export_bytes, &wr, im->width, im->height, 3, rgb, im->width * 3) :
                     stbi_write_jpg_to_func(export_bytes, &wr, im->width, im->height, 3, rgb, quality);
            e = wr.error ? wr.error : ok ? 0 : -ENOMEM;
            free(rgb);
        }
    }
    if (fflush(f) && !e) e = -EIO;
    if (!e && fsync(fd)) e = -errno;
    if (fclose(f) && !e) e = -EIO;
    if (!e) e = acc_publish_file(temp, path);
    if (e) remove(temp);
    return e;
}
int viewer_save_bmp(const struct viewer_image *im, const char *path)
{ return viewer_export(im, path, VIEWER_BMP, 90); }

static const int steps[] = { 10, 25, 33, 50, 67, 100, 150, 200, 300, 400, 800 };
#define STEPS (int)(sizeof(steps) / sizeof(*steps))
int viewer_zoom_step(int zoom, int direction)
{
    if (direction > 0) { for (int i = 0; i < STEPS; i++) if (steps[i] > zoom) return steps[i]; return steps[STEPS - 1]; }
    for (int i = STEPS - 1; i >= 0; i--) if (steps[i] < zoom) return steps[i];
    return steps[0];
}
int viewer_fit_percent(const struct viewer_image *im, int w, int h)
{
    if (!im->width || !im->height || w <= 0 || h <= 0) return 100;
    int zx = (int)((int64_t)w * 100 / im->width), zy = (int)((int64_t)h * 100 / im->height);
    int z = zx < zy ? zx : zy;
    if (z > 100) z = 100;    /* best fit never enlarges, as Windows' viewer */
    return z < 1 ? 1 : z;
}
void viewer_blit(struct du_canvas *c, struct du_rect area, const struct viewer_image *im, int zoom, int sx, int sy)
{
    if (!im->pixels || zoom <= 0) return;
    int64_t dw = (int64_t)im->width * zoom / 100, dh = (int64_t)im->height * zoom / 100;
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    /* Centre images smaller than the area; otherwise start at the scroll offset. */
    int ox = dw < area.w ? area.x + (int)(area.w - dw) / 2 : area.x - (int)((int64_t)sx * zoom / 100);
    int oy = dh < area.h ? area.y + (int)(area.h - dh) / 2 : area.y - (int)((int64_t)sy * zoom / 100);
    struct du_rect target = du_intersection(du_intersection(area, c->clip), (struct du_rect){ox, oy, (int)dw, (int)dh});
    for (int y = target.y; y < target.y + target.h; y++) {
        int iy = (int)((int64_t)(y - oy) * im->height / dh);
        const uint32_t *row = im->pixels + (size_t)iy * (size_t)im->width;
        uint32_t *dst = c->pixels + (size_t)y * (size_t)c->width;
        for (int x = target.x; x < target.x + target.w; x++) dst[x] = row[(int64_t)(x - ox) * im->width / dw];
    }
}
