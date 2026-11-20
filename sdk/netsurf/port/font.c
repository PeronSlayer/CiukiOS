/* SPDX-License-Identifier: MIT
 * SDK font metrics and paint share the exact same whole-string advances. */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ciuki/font.h>
#include <libnsfb.h>
#include <libnsfb_plot.h>
#include "utils/errors.h"
#include "utils/utf8.h"
#include "netsurf/plot_style.h"
#include "netsurf/layout.h"
#include "netsurf/utf8.h"
#include "framebuffer/font.h"
#include "font.h"
#include "budget.h"
#include "font_work.h"
#include "font_lu.h"
#include "logline.h"
#include "webfont.h"
#include <strings.h>
/* declared in <ciuki/font.h> of an SDK built after fx-browser2-js round 3; repeated so that an older sysroot header still compiles (the
 * function itself needs the rebuilt libfont.a) */
int ciuki_font_set_linear_advance(struct ciuki_font_face *, int on);

static struct ciuki_font_work work;
static uint64_t clock_ns(void)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000000000u+t.tv_nsec;
}
/* fx-24: clock_gettime is a system call on CiukiOS; timing every measured
 * string with it cost two calls per width-cache miss (about 26,000 in one
 * article's first layout). The time stamp counter costs no system call
 * (user RDTSC, as apps/music uses); a layout's measure time is its share of
 * the span's cycles applied to the span's measured duration. */
static uint64_t cycles(void)
{
#if defined(__i386__) || defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#else
    return 0;
#endif
}
struct ciuki_font_work ciuki_font_work_read(void) { struct ciuki_font_work w=work;w.stamp=cycles();return w; }
void ciuki_font_work_report(struct ciuki_font_work before,uint64_t elapsed,bool local)
{
    static unsigned reports;
    if(reports>=16)return;
    reports++;
    uint64_t span=cycles()-before.stamp,share=work.measure_cycles-before.measure_cycles;
    uint64_t raw=elapsed/(ciuki_layout_clock_scale?ciuki_layout_clock_scale:1);
    uint64_t measure_ns=span && share<=span?(uint64_t)((double)raw*(double)share/(double)span):0;
    ciuki_log_line("[netsurf] layout work elapsed_us=%llu class=%s pass=%u font_opens=%u font_open_us=%llu font_measures=%u font_measure_us=%llu width_hits=%u measured_bytes=%llu",
        (unsigned long long)(elapsed/1000),local?"local":"remote",reports,work.opens-before.opens,
        (unsigned long long)((work.open_ns-before.open_ns)/1000),work.measures-before.measures,
        (unsigned long long)(measure_ns/1000),work.hits-before.hits,
        (unsigned long long)(work.bytes-before.bytes));
}
/* Exact whole-string SDK advances; fixed storage, no new font/glyph budget.
 * Hash collisions compare all bytes. Longer strings bypass the cache.
 *
 * fx-nsresponsive round 2: 4,096 slots (open addressing, up to 8 probes)
 * with the strings in a 192 KiB arena, instead of 128 direct-mapped slots of
 * 256 bytes each. A Wikipedia main page measures about 2,200 different runs;
 * the old cache kept fewer than 128 of them, so every later layout pass of
 * the same page (images arriving, the window resized) measured the same
 * 1,043 strings again: 23-31 ms of each 110-160 ms pass on the T23
 * (a92b2aa0 ns-wiki-1251: font_measures=1043 width_hits=937 every pass).
 * Measured runs average 10-45 bytes (line pieces and the prefixes of the
 * hit tests). The cache empties itself when three quarters full or out of
 * arena: 288 KiB of static storage in all (it was 34 KiB). */
#define WIDTH_SLOTS 4096u
#define WIDTH_PROBES 8u
#define WIDTH_BYTES 256
#define WIDTH_ARENA (192u * 1024u)
static struct width_entry {
    uint32_t hash,key,size,offset;
    uint16_t length;
    bool valid;
    int32_t width;
} widths[WIDTH_SLOTS];
static char width_text[WIDTH_ARENA];
static uint32_t width_used,width_count;
static void widths_clear(void) { memset(widths,0,sizeof(widths));width_used=width_count=0; }
/* Host negative control (CIUKI_NETSURF_WIDTH_CACHE=128): 128 direct-mapped
 * slots, the capacity before fx-nsresponsive round 2. */
static unsigned width_mask=WIDTH_SLOTS-1u,width_probes=WIDTH_PROBES;
static void widths_mode(void)
{
    static bool known;
    if(known)return;
    known=true;
#ifdef CIUKI_HOST
    const char *mode=getenv("CIUKI_NETSURF_WIDTH_CACHE");
    if(mode && !strcmp(mode,"128")) { width_mask=127u;width_probes=1u; }
#endif
}

/* Live faces, each with a glyph cache capped at CIUKI_FONT_CACHE_BYTES; no web
 * fonts. fx-11: six faces, the least recently used replaced. Four slots with
 * round-robin replacement evicted faces still in use: a 23 KB manual page
 * using six faces opened 13 (LRU with four: 9; six or eight: 6), each a whole
 * TTF read from disk on the T23. Worst case 6 x (416 KB face + 256 KiB glyph
 * cache), about 4 MB, against about 2.7 MB for four. */
#ifndef CIUKI_FONT_FACES
#define CIUKI_FONT_FACES 6
#endif
static struct { struct ciuki_font_face *face; unsigned key; uint64_t used; } faces[CIUKI_FONT_FACES];
static uint64_t face_clock;
static void face_path(char *path,size_t size,unsigned key)
{
    static const char *family_names[]={"Sans","Serif","Mono"};
    static const char *style_names[]={"Regular","Bold","Italic","BoldItalic"};
#ifdef CIUKI_HOST
    snprintf(path,size,"%s/assets/fonts/liberation/Liberation%s-%s.ttf",CIUKI_ROOT,family_names[key/4],style_names[key%4]);
#else
    snprintf(path,size,"/System/fonts/Liberation%s-%s.ttf",family_names[key/4],style_names[key%4]);
#endif
}
/* fx-15: the T23 trial of image e831e685 spent 617 ms of NetSurf's first
 * layout opening its two body faces (each a whole TTF read and a FreeType
 * face). They are opened on a worker from the first moment of start-up, in
 * parallel with option/message loading, network start, window creation
 * and the start page fetch; the UI thread adopts them at its first font
 * use (joining the worker if it is still reading). Same faces, same paths,
 * so layout and paint results are unchanged. */
#define PREFETCH_FACES 2
static struct { pthread_t thread; int started; struct ciuki_font_face *face[PREFETCH_FACES]; } prefetch;
static void *prefetch_run(void *unused)
{
    (void)unused;
    for(unsigned key=0;key<PREFETCH_FACES;key++) {
        char path[512]; face_path(path,sizeof(path),key);
        if(ciuki_font_open(path,&prefetch.face[key]))prefetch.face[key]=NULL;
        else (void)ciuki_font_set_linear_advance(prefetch.face[key],1);
    }
    return NULL;
}
void ciuki_font_prefetch(void)
{
    if(prefetch.started || faces[0].face)return;
    prefetch.started=!pthread_create(&prefetch.thread,NULL,prefetch_run,NULL);
}
static void prefetch_adopt(void)
{
    if(!prefetch.started)return;
    pthread_join(prefetch.thread,NULL);prefetch.started=0;
    for(unsigned key=0;key<PREFETCH_FACES;key++) if(prefetch.face[key]) {
        unsigned slot=0; while(slot<CIUKI_FONT_FACES && faces[slot].face)slot++;
        if(slot==CIUKI_FONT_FACES) { ciuki_font_close(prefetch.face[key]); prefetch.face[key]=NULL; continue; }
        faces[slot].face=prefetch.face[key];faces[slot].key=key;faces[slot].used=++face_clock;prefetch.face[key]=NULL;
    }
}
/* fx-browser2-webfonts: registered downloadable faces (webfont.h). */
static struct {
    char family[128];
    int weight;
    bool italic;
    struct ciuki_font_face *head, *tail;
} webfonts[CIUKI_WEBFONT_FACES];
static unsigned webfont_entries, webfont_faces;
static size_t webfont_bytes;
static uint32_t webfont_hashes[CIUKI_WEBFONT_FACES];
static uint32_t webfont_hash(const uint8_t *data, size_t length)
{
    uint32_t h = 2166136261u ^ (uint32_t)length;
    for (size_t i = 0; i < length; i++) { h ^= data[i]; h *= 16777619u; }
    return h;
}
unsigned ciuki_webfont_count(void) { return webfont_faces; }
int ciuki_webfont_add(const char *family, int weight, bool italic, const uint32_t *ranges, unsigned n_ranges,
                      const uint8_t *data, size_t length)
{
    if (!family || !*family || !data) return -1;
    uint32_t h = webfont_hash(data, length);
    /* the same bytes under another unicode-range are a distinct face */
    for (unsigned i = 0; i < n_ranges * 2; i++) h = (h ^ ranges[i]) * 16777619u;
    for (unsigned i = 0; i < webfont_faces; i++) if (webfont_hashes[i] == h) return 0; /* same face again */
    if (webfont_faces >= CIUKI_WEBFONT_FACES || webfont_bytes + length > CIUKI_WEBFONT_BYTES) return -1;
    struct ciuki_font_face *face;
    if (ciuki_font_open_memory(data, length, &face)) return -1;
    if (ciuki_font_set_ranges(face, ranges, n_ranges)) { ciuki_font_close(face); return -1; }
    (void) ciuki_font_set_linear_advance(face, 1);	/* fractional advances, as the reference browser measures */
#ifdef CIUKI_HOST
    ciuki_font_set_fallback_path(face, CIUKI_ROOT "/assets/fonts/fallback/DejaVuSans.ttf");
#endif
    unsigned e = 0;
    while (e < webfont_entries && !(webfonts[e].weight == weight && webfonts[e].italic == italic &&
           !strcasecmp(webfonts[e].family, family))) e++;
    if (e == webfont_entries) {
        snprintf(webfonts[e].family, sizeof(webfonts[e].family), "%s", family);
        webfonts[e].weight = weight; webfonts[e].italic = italic;
        webfonts[e].head = webfonts[e].tail = face;
        webfont_entries++;
    } else if (ciuki_font_set_next(webfonts[e].tail, face)) {
        ciuki_font_close(face); return -1;
    } else {
        webfonts[e].tail = face;
    }
    webfont_hashes[webfont_faces++] = h;
    webfont_bytes += length;
    widths_clear(); /* family keys now resolve differently */
    return 0;
}
/* CSS Fonts 4 section 5.2 (font matching), reduced to the registered
 * faces: the first family of the list with a face; italic before weight;
 * the nearest weight, heavier first for weights above 500. */
static int webfont_for(const plot_font_style_t *style)
{
    if (!webfont_entries || !style->families) return -1;
    bool italic = (style->flags & (FONTF_ITALIC | FONTF_OBLIQUE)) != 0;
    for (lwc_string * const *f = style->families; *f; f++) {
        const char *name = lwc_string_data(*f);
        size_t len = lwc_string_length(*f);
        int best = -1; long best_score = 0;
        for (unsigned e = 0; e < webfont_entries; e++) {
            if (strlen(webfonts[e].family) != len || strncasecmp(webfonts[e].family, name, len)) continue;
            long d = webfonts[e].weight - style->weight;
            long score = (webfonts[e].italic != italic ? 100000 : 0) + (d < 0 ? -d : d) * 2 +
                         ((style->weight > 500) == (d < 0) ? 1 : 0);
            if (best < 0 || score < best_score) { best = (int)e; best_score = score; }
        }
        if (best >= 0) return best;
    }
    return -1;
}
static unsigned face_key(const plot_font_style_t *style)
{
    int web = webfont_for(style);
    if (web >= 0) return 16u + (unsigned)web;
    unsigned family=style->family==PLOT_FONT_FAMILY_SERIF?1:style->family==PLOT_FONT_FAMILY_MONOSPACE?2:0;
    return family*4+(style->weight>=600?1:0)+((style->flags&(FONTF_ITALIC|FONTF_OBLIQUE))?2:0);
}
static struct ciuki_font_face *face_for(const plot_font_style_t *style)
{
    prefetch_adopt();
    int web = webfont_for(style);
    if (web >= 0) return webfonts[web].head;
    unsigned key=face_key(style),i=CIUKI_FONT_FACES;
    for (unsigned n=0;n<CIUKI_FONT_FACES;n++) {
        if (faces[n].face && faces[n].key==key) { faces[n].used=++face_clock; return faces[n].face; }
        /* An empty slot first, otherwise the least recently used face. */
        if (i==CIUKI_FONT_FACES || (faces[i].face && (!faces[n].face || faces[n].used<faces[i].used))) i=n;
    }
    ciuki_font_close(faces[i].face); faces[i].face=NULL;
    char path[512]; face_path(path,sizeof(path),key);
    uint64_t start=clock_ns();
    int error=ciuki_font_open(path,&faces[i].face);
    if(!error)(void)ciuki_font_set_linear_advance(faces[i].face,1);
    uint64_t end=clock_ns();
    work.opens++;if(end>=start)work.open_ns+=end-start;
    if(error)return NULL;
    faces[i].key=key;faces[i].used=++face_clock;
    return faces[i].face;
}
/* fx-nsperf: glyph bitmap cache totals over the open faces (frame bench). */
void ciuki_font_stats(struct ciuki_font_cache_stats *sum)
{
    memset(sum,0,sizeof(*sum));
    for(unsigned i=0;i<CIUKI_FONT_FACES;i++) {
        struct ciuki_font_cache_stats s;
        if(!faces[i].face || ciuki_font_cache_info(faces[i].face,&s))continue;
        sum->glyphs+=s.glyphs;sum->bytes+=s.bytes;sum->hits+=s.hits;sum->misses+=s.misses;sum->evictions+=s.evictions;
    }
}
static unsigned em(const plot_font_style_t *s)
{
    int64_t value=(int64_t)s->size*96*64/(72*PLOT_STYLE_SCALE);
    return value<64?64:value>8192?8192:(unsigned)value;
}
bool fb_font_init(void) { return true; }
bool fb_font_finalise(void)
{
    prefetch_adopt();
    for(unsigned i=0;i<CIUKI_FONT_FACES;i++) { ciuki_font_close(faces[i].face); faces[i].face=NULL; faces[i].used=0; }
    widths_clear();face_clock=0;
    return true;
}
static unsigned codepoints(const char *s,size_t n)
{
    unsigned count=0;
    for(size_t i=0;i<n;i++)if(((unsigned char)s[i]&0xc0)!=0x80)count++;
    return count;
}
static nserror font_width_plain(const plot_font_style_t *style,const char *s,size_t n,int *width);
/* fx-browser2: CSS Text 3 section 8.2: letter-spacing adds its length after
 * every character (the last one included, as Firefox and Chrome do). The
 * measured width is cached without it. */
/* fx-browser2-js round 4: the layout engine measures in layout units, 1/64 px, which is what the face
 * returns (26.6 advances); letter-spacing (26.6 px as well) is added without rounding. */
nserror ciuki_font_width_lu(const plot_font_style_t *style,const char *s,size_t n,int *width)
{
    nserror e=font_width_plain(style,s,n,width);
    if(!e && style->letter_spacing) {
        int64_t extra=(int64_t)style->letter_spacing*codepoints(s,n);
        *width+=(int)extra;
        if(*width<0)*width=0;
    }
    return e;
}
/* whole pixels for the toolkit's own text widgets and the hit tests */
nserror fb_font_width(const plot_font_style_t *style,const char *s,size_t n,int *width)
{
    int lu;
    nserror e=ciuki_font_width_lu(style,s,n,&lu);
    *width=(lu+32)>>6;
    return e;
}
/* Browser area round 5: a measurement the layout's limit or a cancel
 * request interrupts reports 1 layout unit, never 0. The layout ignores the
 * error at several sites and stores the width, and a stored space width of
 * 0 means "no space follows this box" (layout.c): a pass cut while it
 * measured a space left the space out of every later pass ("government
 * island" painted "governmentisland" after a Stop, with the space of the
 * box gone for good: layout_forget_measures resets only non-zero widths).
 * 1 is reset and measured again by the next pass. */
#define CIUKI_WIDTH_INTERRUPTED (cut_reset_enabled()?1:0)
/* CIUKI_NETSURF_CUT_RESET=0: 0 as before (the host negative control) */
static int cut_reset_enabled(void)
{
    static int enabled=-1;
    if(enabled<0) { const char *e=getenv("CIUKI_NETSURF_CUT_RESET");enabled=!(e && *e=='0'); }
    return enabled;
}
static nserror font_width_plain(const plot_font_style_t *style,const char *s,size_t n,int *width)
{
    *width=0;
    /* fx-14: no run-length cap (it was 8192 bytes); one measurement is
     * linear in n and long layouts stay bounded by the layout deadline. */
    if(ciuki_layout_expired()) { *width=CIUKI_WIDTH_INTERRUPTED;return NSERROR_BAD_SIZE; }
    unsigned key=face_key(style),size=em(style),hash=key*33u+size;
    for(size_t i=0;i<n;i++)hash=hash*33u+(unsigned char)s[i];
    widths_mode();
    unsigned slot=hash&width_mask;
    if(n<=WIDTH_BYTES) for(unsigned probe=0;probe<width_probes;probe++) {
        const struct width_entry *e=&widths[(slot+probe)&width_mask];
        if(!e->valid)break;
        if(e->hash==hash && e->key==key && e->size==size && e->length==n && !memcmp(width_text+e->offset,s,n)) {
            *width=e->width;work.hits++;return NSERROR_OK;
        }
    }
    struct ciuki_font_face *face=face_for(style); int32_t advance;
    if(!face)return NSERROR_NOMEM;
    uint64_t start=cycles();
    int error=ciuki_font_measure(face,size,s,n,&advance);
    work.measures++;work.bytes+=n;work.measure_cycles+=cycles()-start;
    if(error)return NSERROR_NOMEM;
    ciuki_layout_check_next(); /* a real measurement: read the clock (budget.h) */
    if(ciuki_layout_expired()) { *width=CIUKI_WIDTH_INTERRUPTED;return NSERROR_STOPPED; }
    *width=advance;
    if(n<=WIDTH_BYTES) {
        if(width_count>=(width_mask+1u)/4u*3u || width_used+n>WIDTH_ARENA)widths_clear();
        for(unsigned probe=0;probe<width_probes;probe++) {
            struct width_entry *e=&widths[(slot+probe)&width_mask];
            if(e->valid && width_probes>1u)continue;
            if(e->valid) { width_count--; }   /* direct-mapped: replace */
            *e=(struct width_entry){hash,key,size,width_used,(uint16_t)n,true,*width};
            memcpy(width_text+width_used,s,n);width_used+=(uint32_t)n;width_count++;
            break;
        }
    }
    return NSERROR_OK;
}
/* At most ceil(log2(n+1))+2 complete measurements, rather than one
 * measurement per growing prefix. Boundaries are UTF-8 byte offsets. */
static nserror position_lu(const plot_font_style_t *style,const char *s,size_t n,int x,size_t *offset,int *actual)
{
    *offset=0;*actual=0;
    if(x<=0 || !n)return NSERROR_OK;
    if(n>=SIZE_MAX/sizeof(size_t))return NSERROR_BAD_SIZE;
    size_t *ends=malloc((n+1)*sizeof(*ends));
    if(!ends)return NSERROR_NOMEM;
    size_t count=0;
    ends[count++]=0;
    for(size_t at=0;at<n;) { at=utf8_next(s,n,at);ends[count++]=at; }
    size_t lo=1,hi=count;int width=0;
    nserror err=NSERROR_OK;
    while(lo<hi) {
        size_t mid=lo+(hi-lo)/2;
        err=ciuki_font_width_lu(style,s,ends[mid],&width);if(err)goto done;
        if(width<x)lo=mid+1;else hi=mid;
    }
    if(lo==count)lo=count-1;
    err=ciuki_font_width_lu(style,s,ends[lo],&width);if(err)goto done;
    int prior=0;
    if(lo) { err=ciuki_font_width_lu(style,s,ends[lo-1],&prior);if(err)goto done; }
    if((int64_t)x-prior < (int64_t)width-x) { *offset=ends[lo-1];*actual=prior; }
    else { *offset=ends[lo];*actual=width; }
done:
    free(ends);return err;
}
nserror fb_font_position(const plot_font_style_t *style,const char *s,size_t n,int x,size_t *offset,int *actual)
{
    nserror e=position_lu(style,s,n,x*64,offset,actual);
    *actual=(*actual+32)>>6;
    return e;
}
/* fx-14: linear in the length of the line, not of the run. The f6-14 split
 * measured the whole remainder and binary-searched its spaces with one
 * prefix measurement each: O(n log n) per line, quadratic per paragraph,
 * which the 8192-byte run cap used to hide. It now walks the run word by
 * word (words hit the width cache) and stops at the first word past x;
 * the chosen prefix is then measured exactly (kerning across a space is
 * not in the word sum) and steps back a word while it exceeds x. Same
 * result as before: the last space whose prefix fits, the first space when
 * none fits, the whole run when it fits or has no space (spaces from
 * offset 1). */
nserror ciuki_font_split_lu(const plot_font_style_t *style,const char *s,size_t n,int x,size_t *offset,int *actual)
{
    *offset=n;*actual=0;
    size_t start=0,candidate=0,first=0;
    int64_t sum=0;int width=0;nserror err;
    if(!n)return ciuki_font_width_lu(style,s,0,actual);
    for(size_t at=1;at<=n;at++) {
        if(at<n && s[at]!=' ')continue;
        err=ciuki_font_width_lu(style,s+start,at-start,&width);if(err)return err;
        sum+=width;start=at;
        if(at<n && !first)first=at;
        if(sum>x)break;
        candidate=at;
    }
    /* No space: the single measured piece is the whole run. */
    if(!first) { *actual=(int)sum;return NSERROR_OK; }
    if(!candidate)candidate=first;
    for(;;) {
        err=ciuki_font_width_lu(style,s,candidate,actual);if(err)return err;
        if(*actual<=x || candidate==first)break;
        size_t back=candidate-1;
        while(back>first && s[back]!=' ')back--;
        candidate=back;
    }
    *offset=candidate;return NSERROR_OK;
}
static nserror split(const plot_font_style_t *style,const char *s,size_t n,int x,size_t *offset,int *actual)
{
    nserror e=ciuki_font_split_lu(style,s,n,x*64,offset,actual);
    *actual=(*actual+32)>>6;
    return e;
}

/* fx-browser2-flexfix: the baseline of a line box of the given height. CSS 2.1
 * section 10.8.1: the glyphs' content area (ascent + descent of the face, whole
 * pixels as Gecko rounds them) is centred in the line box, so the baseline is
 * half-leading + ascent below its top. Core NetSurf assumed 0.75 of the line
 * height, which sits 5-10 px high for IBM Plex at the site's tight line-heights. */
/* The layout runs in 1/64 px: height and result are layout units; the glyphs' content area (ascent and descent) is
 * whole pixels as Gecko rounds them, the half-leading is not rounded. */
int ciuki_font_baseline_lu(const plot_font_style_t *style,int height)
{
    struct ciuki_font_face *face=face_for(style);
    struct ciuki_font_size_metrics m;
    if(!face || ciuki_font_get_size_metrics(face,em(style),&m)) return height*3/4;
    int ascent=(m.ascent+32)>>6, descent=(-m.descent+32)>>6;
    if(descent<0) descent=m.descent>0?(m.descent+32)>>6:0;
    int leading=height-(ascent+descent)*64;
    int base=ascent*64+((leading+1)>>1);
    return base<0?0:base;
}
int ciuki_font_baseline(const plot_font_style_t *style,int height)
{
    return (ciuki_font_baseline_lu(style,height*64)+32)>>6;
}
struct paint_context { nsfb_t *surface; nsfb_colour_t colour; };
static int paint(void *context,int x,int y,const struct ciuki_font_bitmap *bitmap)
{
    struct paint_context *p=context;
    nsfb_bbox_t box={x,y,x+(int)bitmap->width,y+(int)bitmap->height};
    if (!bitmap->width || !bitmap->height) return 0;
    return nsfb_plot_glyph8(p->surface,&box,bitmap->coverage,bitmap->stride,p->colour)?0:-1;
}
/* fx-browser2-js round 4: the sub-pixel part (26.6) of the text origin that the layout rounded away, set by the
 * painter of a text box around its plot calls; 0 elsewhere. */
int ciuki_text_origin_lu;
nserror ciuki_font_plot(nsfb_t *surface,const plot_font_style_t *style,int x,int y,const char *s,size_t n)
{
    ciuki_ui_keepalive(); /* f6-20: a long first paint still reads the desktop channel */
    struct ciuki_font_face *face=face_for(style);
    struct paint_context p={surface,style->foreground};
    int32_t advance;
    int origin=ciuki_text_origin_lu;
    if(!style->letter_spacing)
        return face && !ciuki_font_paint_frac(face,em(style),s,n,x,origin,y,paint,&p,&advance)?NSERROR_OK:NSERROR_NOMEM;
    /* letter-spacing: each character at its kerned position plus the spacing */
    if(!face)return NSERROR_NOMEM;
    unsigned size=em(style);
    size_t at=0;
    unsigned index=0;
    while(at<n) {
        size_t next=utf8_next(s,n,at);
        int32_t before=0;
        if(at && ciuki_font_measure(face,size,s,at,&before))return NSERROR_NOMEM;
        int64_t spacing=(int64_t)style->letter_spacing*index;
        int64_t total=before+spacing+origin;
        int px=x+(int)(total>>6),frac=(int)(total&63);
        if(ciuki_font_paint_frac(face,size,s+at,next-at,px,frac,y,paint,&p,&advance))return NSERROR_NOMEM;
        at=next;index++;
    }
    return NSERROR_OK;
}
static nserror local(const char *s,size_t n,char **out)
{
    *out=malloc(n+1); if(!*out) return NSERROR_NOMEM;
    memcpy(*out,s,n); (*out)[n]=0; return NSERROR_OK;
}
static struct gui_layout_table layout={.width=fb_font_width,.position=fb_font_position,.split=split};
static struct gui_utf8_table utf8={.utf8_to_local=local,.local_to_utf8=local};
struct gui_layout_table *framebuffer_layout_table=&layout;
struct gui_utf8_table *framebuffer_utf8_table=&utf8;
