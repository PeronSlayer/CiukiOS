/* SPDX-License-Identifier: MIT
 * WM-21: bounded files, independent timing/bounds oracle, saved schemes. */
#include "../../../apps/desktop/pointer_image.h"
#include "../../../assets/cursors/hourglass.h"
#include "pointer_wait.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
static int parse_cursor_bytes(const unsigned char *bytes,unsigned n)
{
    struct iconx *x=malloc(sizeof(*x)); assert(x);
    struct iconx_memory memory={bytes,n}; struct cursorx a;
    iconx_init(x,iconx_memory_read,&memory,n);
    int e=cursorx_parse(x,&a); free(x); return e;
}
static void cursor_files(void)
{
    unsigned n=sizeof(desk_hourglass_ani);
    assert(!parse_cursor_bytes(desk_hourglass_ani,n));
    struct desk_pointer_image *native=desk_pointer_decode(desk_hourglass_ani,n,0);
    assert(native && native->size==32); free(native);
    for (unsigned k=0;k<n;k++) assert(parse_cursor_bytes(desk_hourglass_ani,k));
    unsigned char *file=malloc(n+48); assert(file);
    memcpy(file,desk_hourglass_ani,n);
    /* anih: duplicate count, empty counts, raw frames, absurd timing. */
    const unsigned offsets[]={12+8,24,28,48,52};
    for (unsigned k=0;k<sizeof(offsets)/sizeof(*offsets);k++) {
        unsigned off=offsets[k]; uint32_t old=desk_get32(file+off);
        desk_put32(file+off,0); assert(parse_cursor_bytes(file,n)); desk_put32(file+off,old);
    }
    desk_put32(file+24,CURSORX_FRAMES+1); assert(parse_cursor_bytes(file,n));
    memcpy(file,desk_hourglass_ani,56);
    /* Four independently chosen rates/frames, including a reordered start. */
    memcpy(file+56,"rate",4); desk_put32(file+60,16);
    memcpy(file+80,"seq ",4); desk_put32(file+84,16);
    for(unsigned k=0;k<4;k++) { desk_put32(file+64+k*4,k+1); desk_put32(file+88+k*4,3-k); }
    memcpy(file+104,desk_hourglass_ani+56,n-56); desk_put32(file+4,n+48-8); desk_put32(file+52,3);
    assert(!parse_cursor_bytes(file,n+48));
    /* Fields Windows and Wine ignore in AF_ICON files: width, height, bit
     * count, planes, unknown flag bits; the rate table makes a zero default
     * rate valid. Restored before the timing checks. */
    for (unsigned k=32;k<48;k+=4) desk_put32(file+k,32);
    desk_put32(file+48,0); desk_put32(file+52,3|0x100); assert(!parse_cursor_bytes(file,n+48));
    for (unsigned k=32;k<48;k+=4) desk_put32(file+k,0);
    desk_put32(file+48,9); desk_put32(file+52,3);
    struct desk_pointer_image *p=desk_pointer_decode(file,n+48,64); assert(p && p->size==64);
    uint64_t next=0;
    assert(cursorx_frame(&p->animation,0,&next)==3 && next==16666667);
    assert(cursorx_frame(&p->animation,16666666,&next)==3 && next==1);
    assert(cursorx_frame(&p->animation,16666667,&next)==2 && next==33333333);
    assert(cursorx_frame(&p->animation,50000000,&next)==1 && next==50000000);
    assert(cursorx_frame(&p->animation,166666667,&next)==3);
    assert(cursorx_frame(&p->animation,UINT64_MAX,&next)<4 && next);
    free(p);
    for (unsigned k=0;k<4;k++) desk_put32(file+88+k*4,0);
    p=desk_pointer_decode(file,n+48,32); assert(p);
    assert(cursorx_frame(&p->animation,0,&next)==0 && !next);
    assert(cursorx_frame(&p->animation,UINT64_MAX,&next)==0 && !next); free(p);
    for (unsigned k=0;k<4;k++) desk_put32(file+88+k*4,3-k);
    /* Without AF_SEQUENCE the table is ignored, as in Wine: frames in order. */
    desk_put32(file+52,1); p=desk_pointer_decode(file,n+48,32); assert(p);
    assert(cursorx_frame(&p->animation,0,&next)==0 && next==16666667); free(p); desk_put32(file+52,3);
    desk_put32(file+88,4); assert(parse_cursor_bytes(file,n+48)); desk_put32(file+88,3);
    desk_put32(file+64,0); assert(parse_cursor_bytes(file,n+48)); desk_put32(file+64,1);
    desk_put32(file+60,12); assert(parse_cursor_bytes(file,n+48));
    memcpy(file,desk_hourglass_ani,n);
    /* Odd unknown chunk without its WORD padding must fail. */
    memcpy(file+n,"JUNK",4); desk_put32(file+n+4,1); file[n+8]=0;
    desk_put32(file+4,n+1); assert(parse_cursor_bytes(file,n+9));
    file[n+9]=0; desk_put32(file+4,n+2); assert(!parse_cursor_bytes(file,n+10));
    /* Embedded CUR hotspot outside its actual image. */
    memcpy(file,desk_hourglass_ani,n); file[56+12+8+10]=255;
    assert(!desk_pointer_decode(file,n,32));
    free(file);
    puts("PASS WM-21 CUR/ANI: every truncation, parent padding, counts, flags, rates, sequences, hotspots, ignored raw-frame fields and drift-free timing");
}
static void repeated_sequence(void)
{
    struct cursorx a={.frames=3,.steps=4,.sequence={2,2,2,2},.rate={1,2,3,4}};
    uint64_t next;
    for (unsigned t=0;t<1000;t++) {
        assert(cursorx_frame(&a,(uint64_t)t*16666667,&next)==2 && !next);
    }
    struct cursorx one={.frames=1,.steps=2,.sequence={0,0},.rate={1,1}};
    assert(cursorx_frame(&one,0,&next)==0 && !next);
    assert(cursorx_frame(&one,16666667,&next)==0 && !next);
    a.sequence[2]=1;
    /* {2,2,1,2}: the first run ends at jiffy 3; the final run wraps
     * into the first two steps of the following cycle (jiffy 13). */
    assert(cursorx_frame(&a,0,&next)==2 && next==50000000);
    assert(cursorx_frame(&a,50000000,&next)==1 && next==50000000);
    assert(cursorx_frame(&a,100000000,&next)==2 && next==116666667);
    assert(cursorx_frame(&a,166666667,&next)==2 && next==50000000);
    assert(cursorx_frame(&a,216666667,&next)==1 && next==50000000);
    puts("PASS repeated-sequence ANI idle and combined deadlines across the loop boundary");
}
static void pointer_worker_stale(const char *folder)
{
    char slow[CFG_PATH_MAX], newer[CFG_PATH_MAX];
    snprintf(slow,sizeof(slow),"%s/slow.cur",folder);
    snprintf(newer,sizeof(newer),"%s/newer.cur",folder);
    assert(!mkfifo(slow,0600) && !mkfifo(newer,0600));
    d.shell=1; cfg_defaults(&d.sh.cfg); d.sh.cfg.pointer_scheme=3;
    desk_pointer_reload(&d); pointer_wait(&d);
    const struct desk_pointer_image *kept=d.pointer_roles[0];
    assert(kept && kept->size==64);
    d.sh.cfg.pointer_scheme=1; assert(!cfg_pointer_browse(&d.sh.cfg,0,slow));
    desk_pointer_reload(&d);
    /* The decoder takes its snapshot before marking itself busy. With no
     * writer it cannot finish opening this FIFO. Input can tick and submit. */
    for (unsigned k=0;k<10000 && !(desk_pointer_pending(&d)&2);k++) {
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    assert(desk_pointer_pending(&d)&2);
    desk_pointer_tick(&d); assert(d.pointer_roles[0]==kept);
    d.sh.cfg.pointer_scheme=7; assert(!cfg_pointer_browse(&d.sh.cfg,0,newer));
    desk_pointer_reload(&d);
    int writer=open(slow,O_WRONLY); assert(writer>=0); close(writer);
    writer=-1;
    for (unsigned k=0;k<10000 && writer<0;k++) {
        desk_pointer_tick(&d); assert(d.pointer_roles[0]==kept && d.pointer_scheme_loaded==3);
        writer=open(newer,O_WRONLY|O_NONBLOCK);
        if (writer<0) { assert(errno==ENXIO); struct timespec pause={0,1000000}; nanosleep(&pause,NULL); }
    }
    assert(writer>=0); close(writer); pointer_wait(&d);
    assert(d.pointer_roles[0]!=kept && d.pointer_roles[0]->size==32 && d.pointer_scheme_loaded==7);
    desk_pointer_release(&d); d.shell=0;
    assert(!unlink(slow) && !unlink(newer));
    puts("PASS stalled role reads stay off input thread; cursor retained; stale settings generation discarded");
}
static void pointer_artwork(void)
{
    d.shell=1; cfg_defaults(&d.sh.cfg);
    static const unsigned schemes[]={0,1,3};
    unsigned old_w=0,old_h=0;
    const struct desk_cursor_raster *base=desk_generic_cursor(DESK_CURSOR_ARROW);
    assert(base);
    for (unsigned k=0;k<3;k++) {
        d.sh.cfg.pointer_scheme=schemes[k]; desk_pointer_reload(&d); pointer_wait(&d);
        const struct desk_pointer_image *p=d.pointer_roles[0];
        unsigned size=p ? p->size : 32, w=0,h=0, left=size,top=size;
        for (unsigned y=0;y<size;y++) for (unsigned x=0;x<size;x++) {
            int opaque=p ? p->pixels[y*size+x]>>24==255 : !!(base->mask[y]&(0x80000000u>>x));
            if (opaque) { if (x+1>w) w=x+1; if (y+1>h) h=y+1; if(x<left)left=x; if(y<top)top=y; }
        }
        w-=left; h-=top;
        assert(w>old_w && h>old_h); old_w=w; old_h=h;
        assert(!p || (p->hot_x[0]==base->hot_x*size/32 && p->hot_y[0]==base->hot_y*size/32));
        assert(w==(k==0 ? 13u : k==1 ? 20u : 26u));
        assert(h==(k==0 ? 19u : k==1 ? 28u : 38u));
        /* Check nonzero hotspots as well as the arrow. */
        if (p) for (unsigned role=0;role<CFG_POINTER_ROLES;role++) {
            const struct desk_cursor_raster *r=desk_generic_cursor(cfg_pointer_shapes[role]);
            assert(d.pointer_roles[role]->hot_x[0]==r->hot_x*size/32);
            assert(d.pointer_roles[role]->hot_y[0]==r->hot_y*size/32);
        }
    }
    for (unsigned role=1;role<=2;role++) {
        d.sh.cfg.pointer_scheme=6; desk_pointer_reload(&d); pointer_wait(&d);
        const struct desk_pointer_image *plain=d.pointer_roles[role]; assert(plain);
        size_t bytes=(size_t)plain->animation.frames*plain->size*plain->size*4;
        uint32_t *pixels=malloc(bytes); assert(pixels); memcpy(pixels,plain->pixels,bytes);
        struct cursorx animation=plain->animation;
        d.sh.cfg.pointer_scheme=11; desk_pointer_reload(&d); pointer_wait(&d);
        const struct desk_pointer_image *bevel=d.pointer_roles[role]; assert(bevel && !memcmp(&animation,&bevel->animation,sizeof(animation)));
        unsigned changed=0;
        for (unsigned f=0;f<bevel->animation.frames;f++) {
            unsigned n=bevel->size, count=0;
            for (unsigned y=0;y<n;y++) for (unsigned x=0;x<n;x++) {
                size_t i=(size_t)f*n*n+y*n+x;
                int edge=x && y && pixels[i]==0xff000000u && pixels[i-n-1]==0xffffffffu;
                assert(bevel->pixels[i]==(edge ? 0xff808080u : pixels[i])); count+=edge;
            }
            assert(count); changed+=count;
        }
        assert(changed); free(pixels);
    }
    desk_pointer_release(&d); d.shell=0;
    puts("PASS Standard/Large/Extra Large visible extents 13x19/20x28/26x38, scaled role hotspots, 3D pixel oracle on both animated roles and every frame");
}
static void pointer_persistence(void)
{
    static struct ciuki_settings a,b,other; static char text[CFG_TEXT_MAX];
    cfg_defaults(&a); cfg_defaults(&other);
    for (unsigned k=0;k<CFG_POINTER_BUILTINS;k++) assert(!cfg_pointer_select(&a,k));
    assert(!cfg_pointer_select(&a,3));
    assert(!cfg_pointer_browse(&a,1,"/system/cursors/hourglass.ani"));
    assert(!cfg_pointer_browse(&a,2,"/system/cursors/working.ani"));
    assert(cfg_pointer_browse(&a,CFG_POINTER_ROLES,"/bad.cur"));
    assert(cfg_pointer_browse(&a,0,"relative.cur"));
    int saved=cfg_pointer_save(&a,"My Pointers"); assert(saved>=0);
    strcpy(a.extra,"another_component=kept\n");
    size_t n=cfg_format(&a,text,sizeof(text)); assert(n);
    cfg_defaults(&b); assert(!cfg_parse(&b,text,n));
    assert(b.pointer_scheme==3 && !strcmp(b.pointer_name,"My Pointers"));
    assert(!strcmp(b.pointer_file[1],"/system/cursors/hourglass.ani"));
    assert(!other.pointer_file[1][0] && !other.pointer_saved[saved].name[0]);
    assert(strstr(b.extra,"another_component=kept"));
    assert(!cfg_pointer_select(&b,0) && !b.pointer_file[1][0]);
    assert(!cfg_pointer_select(&b,CFG_POINTER_BUILTINS+(unsigned)saved));
    assert(!strcmp(b.pointer_file[2],"/system/cursors/working.ani"));
    assert(cfg_pointer_save(&b,"Windows Standard")<0);
    assert(!cfg_pointer_delete(&b,(unsigned)saved));
    n=cfg_format(&b,text,sizeof(text)); cfg_defaults(&a); assert(!cfg_parse(&a,text,n));
    assert(!a.pointer_saved[saved].name[0] && !a.pointer_name[0]);
    puts("PASS WM-21 per-user scheme isolation, Browse per role, Save As, Delete and serialization");
}
static void pointer_roles(const char *folder)
{
    repeated_sequence(); pointer_worker_stale(folder); pointer_artwork();
    /* A browsed role reloads without a scheme change (the desktop's settings
     * reload); unchanged roles are not read again and do not repaint. */
    char path[CFG_PATH_MAX]; snprintf(path,sizeof(path),"%s/busy.ani",folder); assert(path[0]=='/');
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(desk_hourglass_ani,1,sizeof(desk_hourglass_ani),f)==sizeof(desk_hourglass_ani) && !fclose(f));
    d.shell=1; cfg_defaults(&d.sh.cfg); desk_pointer_reload(&d); pointer_wait(&d); assert(!d.pointer_roles[1]);
    assert(!cfg_pointer_browse(&d.sh.cfg,1,path)); d.cursor_dirty=0; desk_pointer_reload(&d); pointer_wait(&d);
    assert(d.cursor_dirty && !d.pointer_roles[0] && d.pointer_roles[1] && d.pointer_roles[1]->animation.frames==4);
    const struct desk_pointer_image *kept=d.pointer_roles[1];
    d.cursor_dirty=0; desk_pointer_reload(&d); pointer_wait(&d); assert(!d.cursor_dirty && d.pointer_roles[1]==kept);
    /* A missing browsed file uses the scheme's own image. */
    d.sh.cfg.pointer_scheme=3; assert(!cfg_pointer_browse(&d.sh.cfg,0,"/missing/arrow.cur")); desk_pointer_reload(&d); pointer_wait(&d);
    assert(d.pointer_roles[0] && d.pointer_roles[0]->size==64 && d.pointer_roles[1]->animation.frames==4);
    /* A desktop theme selects its scheme and replaces every browsed role. */
    static struct sound_scheme sounds;
    assert(!cfg_desktop_theme_save(&d.sh.cfg,"Pointer Theme",&sounds));
    assert(!cfg_desktop_theme_use(&d.sh.cfg,"Pointer Theme",&sounds));
    assert(d.sh.cfg.pointer_scheme==3 && !d.sh.cfg.pointer_file[0][0] && !d.sh.cfg.pointer_file[1][0]);
    desk_pointer_reload(&d); pointer_wait(&d); assert(d.pointer_roles[1]->animation.frames==1 && d.pointer_roles[1]->size==64);
    desk_pointer_release(&d); cfg_defaults(&d.sh.cfg); d.shell=0; assert(!remove(path));
    puts("PASS WM-21 role-only reload, unchanged roles not reread or repainted, missing file fallback, desktop theme replaces browsed roles");
}
static void extended_presenter(void)
{
    d.shell=1; cfg_defaults(&d.sh.cfg); d.sh.cfg.pointer_scheme=3;
    desk_pointer_reload(&d); pointer_wait(&d);
    desk_damage_add(&d.damage,(struct desk_box){0,0,W,H},W,H);
    static const unsigned schemes[]={3,4,5,7,8,9,10,11,12,13};
    static const int points[][2]={{100,90},{0,0},{W-1,0},{0,H-1},{W-1,H-1}};
    uint32_t *expected=malloc(W*H*4); struct desktop *copy=malloc(sizeof(d)); assert(expected && copy);
    for (unsigned si=0;si<sizeof(schemes)/sizeof(*schemes);si++) {
      d.sh.cfg.pointer_scheme=(int)schemes[si]; desk_pointer_reload(&d); pointer_wait(&d);
      const struct desk_pointer_image *p=d.pointer_roles[0]; assert(p && p->size<=64);
      if (schemes[si]==3) assert(p->size==64);
      for (unsigned k=0;k<5;k++) {
        d.cursor_shape=DESK_CURSOR_ARROW; d.mouse_x=points[k][0]; d.mouse_y=points[k][1]; desk_cursor_motion(&d);
        cursor_states=legacy_rasters=0; redraw();
        assert(cursor_states==1 && !legacy_rasters);
        assert(d.cursor_box.w<=(int)p->size && d.cursor_box.h<=(int)p->size && !d.hw_cursor);
        if (!k) assert(d.cursor_box.w==(int)p->size && d.cursor_box.h==(int)p->size);
        *copy=d; copy->pixels=expected; copy->hw_cursor=1;
        desk_composite(copy,(struct desk_box){0,0,W,H});
        for(unsigned y=0;y<p->size;y++) for(unsigned x=0;x<p->size;x++) {
            int px=d.mouse_x-(int)p->hot_x[0]+(int)x, py=d.mouse_y-(int)p->hot_y[0]+(int)y;
            if(px<0 || py<0 || px>=W || py>=H)continue;
            uint32_t colour=p->pixels[y*p->size+x],*dst=&expected[py*W+px]; unsigned a=colour>>24;
            if (p->invert && colour==0xffffffffu) { *dst^=0xffffffu; continue; }
            uint32_t out=0;
            for(unsigned sh=0;sh<24;sh+=8) out|=(((((colour>>sh)&255)*a+((*dst>>sh)&255)*(255-a)+127)/255)<<sh);
            *dst=out;
        }
        assert(!memcmp(expected,d.pixels,W*H*4));
      }
    }
    free(copy); free(expected);
    d.sh.cfg.pointer_scheme=6; desk_pointer_reload(&d); pointer_wait(&d); d.cursor_shape=DESK_CURSOR_BUSY;
    d.now_ns=1000000000ull; desk_pointer_tick(&d);
    assert(d.pointer_frame==0 && d.pointer_next==1150000000ull);
    d.cursor_dirty=0; d.now_ns=1149999999ull; desk_pointer_tick(&d); assert(!d.cursor_dirty);
    d.now_ns++; desk_pointer_tick(&d); assert(d.pointer_frame==1 && d.cursor_dirty);
    d.cursor_shape=DESK_CURSOR_ARROW; desk_pointer_tick(&d); assert(!d.pointer_next);
    d.cursor_dirty=0; d.now_ns+=1000000000ull; desk_pointer_tick(&d); assert(!d.pointer_next && !d.cursor_dirty);
    d.cursor_shape=DESK_CURSOR_ARROW_BUSY; desk_pointer_tick(&d); assert(d.pointer_next);
    d.v3_cursor_hidden=1; desk_pointer_tick(&d); assert(!d.pointer_next);
    d.v3_cursor_hidden=0; desk_pointer_tick(&d); assert(d.pointer_next);
    struct desk_pointer_image *repeat=d.pointer_roles[2]; assert(repeat);
    repeat->animation.steps=2;
    repeat->animation.sequence[0]=repeat->animation.sequence[1]=0;
    repeat->animation.rate[0]=repeat->animation.rate[1]=1;
    desk_pointer_tick(&d); d.cursor_dirty=0;
    for (unsigned k=0;k<1000;k++) {
        d.now_ns+=16666667; desk_pointer_tick(&d);
        assert(!d.pointer_next && !d.cursor_dirty);
    }
    desk_pointer_release(&d); desk_damage_add(&d.damage,(struct desk_box){0,0,W,H},W,H); d.shell=0; d.cursor_shape=DESK_CURSOR_ARROW; desk_cursor_motion(&d); redraw();
    puts("PASS WM-21 64x64 presenter, one render state and zero legacy rasters per draw, independent alpha/clipping oracle at five positions; busy/background frame deadlines, static/hidden cursor has no animation wake");
}
