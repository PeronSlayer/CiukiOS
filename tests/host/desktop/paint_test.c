/* CiukPaint production-code harness: real libdeskui input and pixel assertions.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/paint/paint.h"
#include "../../../apps/paint/xform.h"
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipstore.h"
#include "../../../apps/desktop/catalog.h"
#include "../../../assets/cursors/paint.h"
#include "acc_test.h"
#include "../../../third_party/stb/stb_image_write.h"
#include "../../../third_party/stb/stb_image.h"
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
static struct du_ui ui;
static uint32_t pixels[PAINT_W*PAINT_H+1];
static int include_cursor;
static struct clip_store shared;
static unsigned paint_client=1, other_client=2;
static int transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{ return clip_request(&shared,*(unsigned *)ctx,w,data,r,out); }
static unsigned print_requests,setup_requests;
static void host_print(void *arg,int setup) { (void)arg;if(setup)setup_requests++;else print_requests++; }
static struct paint_state state(void) { struct paint_state s; paint_snapshot(&s); return s; }
static void button(int n,int down)
{ struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=n,.value=down}; du_input(&ui,&e); }
static void image_move(int x,int y)
{ struct paint_state s=state(); at_move(&ui,s.view.x+4+(x-s.scroll_x)*s.zoom,s.view.y+4+(y-s.scroll_y)*s.zoom); }
static void stroke(int t,int x,int y,int xx,int yy,int b)
{
    at_click_widget(&ui,P_TOOL+t); image_move(x,y); button(b,1); image_move(xx,yy); button(b,0);
}
static void image_click(int x,int y,int b) { image_move(x,y); button(b,1); button(b,0); }
static void opt(int col,int row)
{ struct paint_state s=state(); at_click(&ui,s.options.x+2+col,s.options.y+2+row); }
static void dialog_button(unsigned b)
{ struct du_rect r=du_dialog_button(&ui,b); at_click(&ui,r.x+r.w/2,r.y+r.h/2); }
static void common_rgb(const char *red, const char *green, const char *blue)
{
    /* Exercise the real Define Custom Colors button before editing RGB. */
    for (unsigned i=0;i<ui.dialog.count;i++) if (ui.dialog.items[i].id==-10400 && !ui.dialog.items[i].disabled) {
        struct du_event e={.type=DU_EV_ACTIVATE,.id=-10400}; assert(ui.dialog.on_event(&ui,&e)); break;
    }
    const char *values[] = {red, green, blue};
    for (unsigned c = 0; c < 3; c++) {
        int id = -10423 - (int)c; struct du_widget *w = NULL;
        for (unsigned i = 0; i < ui.dialog.count; i++) if (ui.dialog.items[i].id == id) w = &ui.dialog.items[i];
        assert(w); du_set_text(w, values[c]);
        struct du_event e = {.type = DU_EV_CHANGE, .id = id}; assert(ui.dialog.on_event(&ui, &e));
    }
}
static void attributes(int w,int h)
{
    paint_command(M_ATTR); char buf[12];
    snprintf(buf,sizeof(buf),"%d",w); du_set_text(&ui.dialog.items[3],buf);
    snprintf(buf,sizeof(buf),"%d",h); du_set_text(&ui.dialog.items[5],buf);
    dialog_button(0); assert(!ui.dialog.kind && state().width==w && state().height==h);
}
static void foreground(int sw) { at_click_widget(&ui,P_SWATCH+sw); }
static void background(int sw)
{ struct du_rect r=du_get(&ui,P_SWATCH+sw)->box; at_move(&ui,r.x+7,r.y+7); button(2,1); button(2,0); }
static void undo(void) { at_chord(&ui,DU_KEY_LCTRL,0x2c); }
static void redo(void) { at_chord(&ui,DU_KEY_LCTRL,0x15); }
static void transform_choice(int n)
{ paint_command(M_FLIP); struct du_rect r=ui.dialog.items[1+n].box; at_click(&ui,r.x+12,r.y+9); dialog_button(0); }
static void render_write(void *f,void *data,int n) { assert(fwrite(data,1,(size_t)n,f)==(size_t)n); }
static void render(const char *folder,const char *name)
{
    du_render(&ui); assert(pixels[PAINT_W*PAINT_H]==0xdeadbeefu);
    size_t n=(size_t)ui.canvas.width*(size_t)ui.canvas.height;
    uint32_t *retained=malloc(n*4); assert(retained);
    memcpy(retained,ui.canvas.pixels,n*4);
    ui.dirty=1; du_render(&ui);
    if (memcmp(retained,ui.canvas.pixels,n*4)) {
        int left=ui.canvas.width,top=ui.canvas.height,right=0,bottom=0;
        for(int y=0;y<ui.canvas.height;y++)for(int x=0;x<ui.canvas.width;x++) {
            size_t at=(size_t)y*ui.canvas.width+x;
            if(retained[at]==ui.canvas.pixels[at])continue;
            if(x<left)left=x;if(x>right)right=x;if(y<top)top=y;if(y>bottom)bottom=y;
        }
        fprintf(stderr,"%s: partial/full mismatch at %d,%d..%d,%d\n",name,left,top,right,bottom); abort();
    }
    if(include_cursor) {
        struct desk_tool_cursor r=desk_tool_cursor(du_cursor_at(&ui));
        for(int y=0;y<32;y++)for(int x=0;x<32;x++) {
            int xx=ui.mouse_x-r.hot_x+x,yy=ui.mouse_y-r.hot_y+y; uint32_t bit=0x80000000u>>x;
            if(xx>=0 && yy>=0 && xx<ui.canvas.width && yy<ui.canvas.height && (r.mask[y]&bit))
                ui.canvas.pixels[(size_t)yy*ui.canvas.width+xx]=(r.image[y]&bit)?0xffffffu:0x101010u;
        }
    }
    char p[1100]; snprintf(p,sizeof(p),"%s/%s.png",folder,name);
    uint8_t *data=malloc(n*3); assert(data);
    for (size_t i=0;i<n;i++) { data[i*3]=(uint8_t)(ui.canvas.pixels[i]>>16); data[i*3+1]=(uint8_t)(ui.canvas.pixels[i]>>8); data[i*3+2]=(uint8_t)ui.canvas.pixels[i]; }
    FILE *f=fopen(p,"wb"); assert(f);
    assert(stbi_write_png_to_func(render_write,f,ui.canvas.width,ui.canvas.height,3,data,ui.canvas.width*3));
    assert(!fclose(f)); free(data);
    /* The test's cursor overlay belongs to the captured frame, never to
     * the retained client surface which the next paint uses as backing. */
    memcpy(ui.canvas.pixels,retained,n*4); free(retained);
}
static void stroke_continuity(void)
{
    const char *folder="build/host/f2-71";
    assert(!mkdir(folder,0755) || errno==EEXIST);
    paint_command(M_Z1); attributes(96,72); paint_command(M_CLEARIMG); foreground(2);
    render(folder,"before");
    at_click_widget(&ui,P_TOOL+T_PENCIL); image_move(3,3); button(1,1); image_move(82,61); button(1,0);
    int x=3,y=3,dx=79,dy=-58,sx=1,sy=1,err=dx+dy;
    for (;;) {
        assert(paint_pixel(x,y)==state().foreground);
        if (x==82 && y==61) break;
        int e2=2*err;
        if (e2>=dy) { err+=dy; x+=sx; }
        if (e2<=dx) { err+=dx; y+=sy; }
    }
    render(folder,"after");
    puts("paint stroke continuity: PASS fast diagonal pencil segment has no gaps");
}
static void write_raw(const char *path,const void *data,size_t n)
{ FILE *f=fopen(path,"wb"); assert(f && fwrite(data,1,n,f)==n && !fclose(f)); }
static void lasso(void)
{
    at_click_widget(&ui,P_TOOL+T_SELECT); opt(1,20); assert(state().free_select);
    image_move(20,20); button(1,1); image_move(70,20); image_move(20,70); image_move(20,20); button(1,0);
    assert(state().selection && du_cursor_at(&ui)==DESK_CURSOR_CROSSHAIR);
}
static void freeform_and_text(const char *folder)
{
    paint_command(M_Z1); paint_command(M_CLEARIMG); foreground(2);
    uint32_t red=state().foreground,bg=state().background;
    at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,20,20,70,70,1);
    lasso(); render(folder,"paint-freeform-selection");
    paint_command(M_COPY); paint_command(M_CLEARSEL);
    assert(paint_pixel(25,25)==bg && paint_pixel(65,65)==red);
    undo(); assert(paint_pixel(25,25)==red);
    lasso(); image_move(25,25); button(1,1); image_move(35,35); button(1,0);
    assert(state().floating && paint_pixel(25,25)==bg && paint_pixel(35,35)==red && paint_pixel(65,65)==red);
    render(folder,"paint-freeform-move"); undo(); assert(paint_pixel(25,25)==red && !state().selection);
    paint_command(M_CLEARIMG); paint_command(M_PASTE);
    assert(paint_pixel(5,5)==red && paint_pixel(45,45)==bg);
    transform_choice(3); at_tap(&ui,DU_KEY_ESC); undo();
    lasso(); image_move(80,80); button(1,1); image_move(100,100);
    struct ciuki_input_event sync={.type=CIUKI_INPUT_RESYNC}; du_input(&ui,&sync); assert(!state().selection);
    at_click_widget(&ui,P_TOOL+T_TEXT); image_click(10,90,1);
    du_clipboard_set("alpha beta\nline"); at_chord(&ui,DU_KEY_LCTRL,0x2f); assert(state().text_bytes==15);
    at_chord(&ui,DU_KEY_LCTRL,0x1e); paint_command(M_COPY); assert(!strcmp(du_clipboard_get(),"alpha beta\nline"));
    paint_command(M_CUT); assert(!state().text_bytes); paint_command(M_PASTE); assert(state().text_bytes==15);
    ui.now+=1000000000ull; image_click(12,92,1); ui.now+=100000000ull; image_click(12,92,1);
    assert(state().text_anchor==0 && state().text_cursor==5);
    ui.now+=100000000ull; image_click(12,92,1); assert(state().text_anchor==0 && state().text_cursor==11);
    render(folder,"paint-text-selection");
    at_tap(&ui,0x2c); assert(state().text_bytes==5); at_tap(&ui,DU_KEY_ESC);
    puts("paint selection: PASS free-form mask, copy, clear, move, undo, transparent paste/rotate, capture cancellation, text clipboard and word/line selection");
}
static void cursors(const char *folder)
{
    static const unsigned expected[NTOOLS]={DESK_CURSOR_CROSSHAIR,DESK_CURSOR_ERASER,DESK_CURSOR_FILL,
        DESK_CURSOR_PICK,DESK_CURSOR_ZOOM,DESK_CURSOR_PENCIL,DESK_CURSOR_BRUSH,DESK_CURSOR_PRECISION,
        DESK_CURSOR_TEXT,DESK_CURSOR_CROSSHAIR,DESK_CURSOR_CROSSHAIR,DESK_CURSOR_CROSSHAIR,
        DESK_CURSOR_CROSSHAIR,DESK_CURSOR_CROSSHAIR,DESK_CURSOR_CROSSHAIR};
    paint_command(M_Z1); include_cursor=1;
    for(int t=0;t<NTOOLS;t++) {
        at_click_widget(&ui,P_TOOL+t); image_move(40,40); assert(du_cursor_at(&ui)==expected[t]);
        char name[64]; snprintf(name,sizeof(name),"paint-cursor-%02d",t); render(folder,name);
        at_move(&ui,10,15); assert(du_cursor_at(&ui)==DESK_CURSOR_ARROW);
    }
    at_click_widget(&ui,P_TOOL+T_PENCIL); image_move(40,40); button(1,1);
    at_move(&ui,10,15); assert(du_cursor_at(&ui)==DESK_CURSOR_ARROW); button(1,0);
    for(int z=1;z<=8;z*=2) {
        paint_command(z==1?M_Z1:z==2?M_Z2:z==4?M_Z4:M_Z8);
        for(int t=T_ERASER;t<=T_BRUSH;t+=T_BRUSH-T_ERASER) {
            at_click_widget(&ui,P_TOOL+t); image_move(40,40);
            static uint32_t before[200*150]; struct paint_state s=state();
            assert(s.width==200 && s.height==150);
            for(int y=0;y<s.height;y++)for(int x=0;x<s.width;x++)before[y*s.width+x]=paint_pixel(x,y);
            char name[64]; snprintf(name,sizeof(name),"paint-footprint-%d-%dx",t,z); render(folder,name);
            for(int y=0;y<s.height;y++)for(int x=0;x<s.width;x++)assert(before[y*s.width+x]==paint_pixel(x,y));
            assert(s.dirty==state().dirty && s.can_undo==state().can_undo);
        }
    }
    paint_command(M_Z1); image_move(40,40); paint_command(M_ATTR);
    assert(du_cursor_at(&ui)!=DESK_CURSOR_BRUSH); dialog_button(1);
    include_cursor=0;
    puts("paint cursors: PASS every tool, arrow outside image including capture, modal override, exact raster hotspots, footprint leaves image and history unchanged at 1/2/4/8x");
}
static void footprint_matches_stamp(void)
{
    uint32_t *preview=malloc(sizeof(pixels)),*base=malloc(sizeof(pixels)); assert(preview && base); include_cursor=0;
    foreground(2); uint32_t bg=state().background;
    const int zooms[]={1,4,8};
    for(unsigned z=0;z<3;z++)for(int option=0;option<16;option++) {
        paint_command(zooms[z]==1?M_Z1:zooms[z]==4?M_Z4:M_Z8); at_tap(&ui,DU_KEY_HOME);
        paint_command(M_CLEARIMG);
        int eraser=option>=12; uint32_t under=bg;
        if(eraser) { at_click_widget(&ui,P_TOOL+T_FILL); image_click(0,0,1); under=state().foreground; }
        at_click_widget(&ui,P_TOOL+(eraser?T_ERASER:T_BRUSH));
        if(eraser)opt(1,(option-12)*19+1); else opt((option%3)*16+1,(option/3)*19+1);
        du_render(&ui); memcpy(base,pixels,sizeof(pixels));
        image_move(40,40); du_render(&ui); memcpy(preview,pixels,sizeof(pixels));
        button(1,1); button(1,0); struct paint_state s=state();
        for(int y=30;y<51;y++)for(int x=30;x<51;x++) {
            int member=paint_pixel(x,y)!=under;
            int edge[4]={paint_pixel(x-1,y)==under,paint_pixel(x+1,y)==under,paint_pixel(x,y-1)==under,paint_pixel(x,y+1)==under};
            int sx=s.view.x+4+(x-s.scroll_x)*s.zoom,sy=s.view.y+4+(y-s.scroll_y)*s.zoom;
            for(int yy=0;yy<s.zoom;yy++)for(int xx=0;xx<s.zoom;xx++) {
                if(!du_contains(du_get(&ui,P_CANVAS)->cursor_box,sx+xx,sy+yy))continue;
                int selected=member && ((edge[0] && !xx) || (edge[1] && xx==s.zoom-1) || (edge[2] && !yy) || (edge[3] && yy==s.zoom-1));
                unsigned at=(unsigned)((sy+yy)*PAINT_W+sx+xx);
                uint32_t expected=base[at]^(selected?0xffffffu:0);
                if(preview[at]!=expected) {
                    fprintf(stderr,"footprint option=%d zoom=%d image=%d,%d sub=%d,%d member=%d got=%06x expected=%06x\n",
                            option,s.zoom,x,y,xx,yy,member,preview[at],expected); abort();
                }
            }
        }
    }
    free(preview); free(base);
    puts("paint footprint: PASS preview boundary equals actual stamped pixels for all 12 brushes and four eraser sizes at 1/4/8x");
}
static void tools(void)
{
    attributes(96,72); foreground(2); uint32_t red=state().foreground, white=paint_pixel(0,0);
    stroke(T_PENCIL,2,2,12,2,1); for (int x=2;x<=12;x++) assert(paint_pixel(x,2)==red);
    undo(); assert(paint_pixel(2,2)==white && state().can_redo); redo(); assert(paint_pixel(12,2)==red);
    foreground(6); uint32_t blue=state().foreground;
    stroke(T_PENCIL,2,4,12,4,2); assert(paint_pixel(2,4)==state().background);
    background(16); uint32_t back=state().background;
    stroke(T_PENCIL,2,6,12,6,2); assert(paint_pixel(2,6)==back);
    /* Either button retains capture across the canvas edge and ignores an
     * unrelated button release. */
    image_move(2,8); button(2,1); button(1,1); button(1,0); assert(ui.capture>=0);
    image_move(20,8); button(2,0); assert(paint_pixel(20,8)==back && ui.capture<0);
    stroke(T_LINE,3,12,25,12,1); assert(paint_pixel(12,12)==blue);
    at_click_widget(&ui,P_TOOL+T_LINE); opt(10,31); /* width 3 */
    stroke(T_LINE,3,17,25,17,1); assert(paint_pixel(12,16)==blue && paint_pixel(12,18)==blue);
    /* Shift constrains a rectangle to a square. */
    at_key(&ui,DU_KEY_LSHIFT,1); stroke(T_RECT,30,3,50,12,1); at_key(&ui,DU_KEY_LSHIFT,0);
    assert(paint_pixel(39,12)==blue && paint_pixel(45,8)==white);
    at_click_widget(&ui,P_TOOL+T_LINE); opt(10,0); /* width 1 */
    at_click_widget(&ui,P_TOOL+T_RECT); opt(10,26); /* outline + background */
    stroke(T_RECT,30,18,45,28,1); assert(paint_pixel(30,18)==blue && paint_pixel(35,23)==back);
    opt(10,51); stroke(T_RECT,48,18,58,28,1); assert(paint_pixel(53,23)==blue);
    stroke(T_ELLIPSE,62,18,82,34,1); assert(paint_pixel(72,26)==blue && paint_pixel(62,18)==white);
    stroke(T_RRECT,62,38,86,56,1); assert(paint_pixel(72,46)==blue && paint_pixel(62,38)==white);
    /* Filled outline remains four-connected. */
    at_click_widget(&ui,P_TOOL+T_RECT); opt(10,0); stroke(T_RECT,3,32,20,49,1);
    foreground(2); image_click(0,0,1); /* Rectangle single point */
    at_click_widget(&ui,P_TOOL+T_FILL); image_click(10,40,1);
    assert(paint_pixel(10,40)==red && paint_pixel(2,40)==white && paint_pixel(3,40)==blue);
    undo(); assert(paint_pixel(10,40)==white); redo(); assert(paint_pixel(10,40)==red);
    stroke(T_BRUSH,30,40,40,40,1); assert(paint_pixel(35,40)==red && paint_pixel(35,39)==red);
    /* Square and both diagonal brush options are reachable. */
    opt(1,20); stroke(T_BRUSH,30,53,40,53,1); assert(paint_pixel(35,53)==red);
    opt(1,39); stroke(T_BRUSH,45,40,45,40,1); assert(paint_pixel(45,40)==red);
    opt(1,59); stroke(T_BRUSH,45,54,45,54,1); assert(paint_pixel(45,54)==red);
    stroke(T_ERASER,35,40,35,40,2); assert(paint_pixel(35,40)==back); /* replace foreground only */
    stroke(T_ERASER,3,32,3,32,2); assert(paint_pixel(3,32)==blue);
    stroke(T_ERASER,3,32,3,32,1); assert(paint_pixel(3,32)==back);
    /* Airbrush sprays while held, including without pointer motion. */
    at_click_widget(&ui,P_TOOL+T_AIR); image_move(35,64); button(1,1);
    unsigned before=0,after=0; for (int y=57;y<72;y++) for(int x=22;x<48;x++) before+=paint_pixel(x,y)==red;
    du_tick(&ui,ui.now+220000000ull); button(1,0);
    for (int y=57;y<72;y++) for(int x=22;x<48;x++) after+=paint_pixel(x,y)==red;
    assert(after>before);
    at_click_widget(&ui,P_TOOL+T_PICK); image_click(10,40,1); assert(state().foreground==red && state().tool==T_AIR);
    at_click_widget(&ui,P_TOOL+T_PICK); image_click(12,12,2); assert(state().background==blue);
    /* Three-stage cubic curve, one undo operation. */
    foreground(6); stroke(T_CURVE,48,4,80,4,1);
    image_move(56,12); button(1,1); image_move(56,12); button(1,0);
    image_move(72,12); button(1,1); image_move(72,12); button(1,0);
    assert(!state().operation && paint_pixel(48,4)==blue); undo(); assert(paint_pixel(48,4)==white); redo();
    /* Polygon closes on the starting point; Esc cancels a preview. */
    at_click_widget(&ui,P_TOOL+T_POLY); opt(10,51); stroke(T_POLY,60,58,85,58,1);
    image_click(85,69,1); image_click(60,58,1); assert(paint_pixel(78,61)==blue && !state().operation);
    stroke(T_LINE,3,60,20,60,1); undo();
    at_click_widget(&ui,P_TOOL+T_LINE); image_move(3,60); button(1,1); image_move(20,60);
    struct ciuki_input_event sync={.type=CIUKI_INPUT_RESYNC}; du_input(&ui,&sync);
    assert(!state().operation && paint_pixel(10,60)!=blue && ui.capture<0);
    /* One level: a later stroke replaces the previous history. */
    stroke(T_PENCIL,90,2,90,3,1); stroke(T_PENCIL,92,2,92,3,1); undo();
    assert(paint_pixel(90,2)==blue && paint_pixel(92,2)==white); undo(); assert(paint_pixel(90,2)==blue);
    redo(); assert(paint_pixel(92,2)==blue);
}
static void selection_and_text(void)
{
    background(14); paint_command(M_CLEARIMG); foreground(2); uint32_t red=state().foreground, white=state().background;
    at_click_widget(&ui,P_TOOL+T_RECT); opt(5,51); stroke(T_RECT,2,2,7,7,1);
    stroke(T_SELECT,2,2,7,7,1); assert(state().selection && state().selection_w==6);
    at_key(&ui,DU_KEY_LCTRL,1); image_move(3,3); button(1,1); image_move(13,13); button(1,0); at_key(&ui,DU_KEY_LCTRL,0);
    assert(state().floating && paint_pixel(2,2)==red && paint_pixel(12,12)==red);
    at_tap(&ui,DU_KEY_ESC); assert(!state().selection);
    undo(); assert(paint_pixel(12,12)==white && paint_pixel(2,2)==red); redo();
    stroke(T_SELECT,2,2,7,7,1); at_chord(&ui,DU_KEY_LCTRL,0x2e); /* copy */
    at_chord(&ui,DU_KEY_LCTRL,0x2d); assert(paint_pixel(2,2)==white && !state().selection);
    at_chord(&ui,DU_KEY_LCTRL,0x2f); assert(state().floating && paint_pixel(0,0)==red);
    at_tap(&ui,DU_KEY_RIGHT); at_tap(&ui,DU_KEY_DOWN); assert(state().selection_x==1 && state().selection_y==1);
    at_tap(&ui,DU_KEY_ESC); assert(paint_pixel(1,1)==red);
    undo(); assert(paint_pixel(1,1)==white); redo();
    /* Whole image flips and rotate, including a dimension-changing undo. */
    transform_choice(1); assert(paint_pixel(94,1)==red); undo(); assert(paint_pixel(1,1)==red);
    transform_choice(2); assert(paint_pixel(1,70)==red); undo();
    transform_choice(3); assert(state().width==72 && state().height==96 && paint_pixel(70,1)==red);
    undo(); assert(state().width==96 && state().height==72 && paint_pixel(1,1)==red); redo(); undo();
    transform_choice(4); assert(paint_pixel(94,70)==red); undo();
    transform_choice(5); assert(state().width==72 && state().height==96 && paint_pixel(1,94)==red); undo();
    uint32_t old=paint_rgb(paint_pixel(1,1)); paint_command(M_INVERT); assert(paint_rgb(paint_pixel(1,1))!=old); undo();
    /* Selection transform keeps the hole and can be cancelled/undone. */
    stroke(T_SELECT,1,1,6,6,1); transform_choice(3); assert(state().floating); at_tap(&ui,DU_KEY_ESC); undo();
    /* CFN text on a live preview, editing keys, opaque and transparent. */
    paint_command(M_CLEARIMG); at_click_widget(&ui,P_TOOL+T_TEXT); image_click(10,10,1);
    assert(state().text); at_tap(&ui,0x1e); at_tap(&ui,0x30); /* ab */
    unsigned count=0; for (int y=10;y<26;y++) for(int x=10;x<32;x++) count+=paint_pixel(x,y)==red; assert(count>0);
    at_tap(&ui,DU_KEY_ENTER); at_tap(&ui,0x2e); at_tap(&ui,DU_KEY_BACKSPACE); at_tap(&ui,0x20);
    at_chord(&ui,DU_KEY_LCTRL,0x1e); at_chord(&ui,DU_KEY_LCTRL,0x2e); at_tap(&ui,DU_KEY_END);
    paint_command(M_FONT); assert(ui.dialog.items[2].count>=1); du_set_text(&ui.dialog.items[4],"2");
    at_click(&ui,ui.dialog.items[5].box.x+5,ui.dialog.items[5].box.y+8); dialog_button(0);
    assert(state().text); image_click(75,60,1); assert(!state().text && state().can_undo);
    undo(); assert(paint_pixel(12,12)==white); redo();
    image_click(10,10,1); at_tap(&ui,0x1e); at_tap(&ui,DU_KEY_ESC); assert(!state().text);
    /* Size validation and Default never discard pixels on invalid input. */
    paint_command(M_ATTR); du_set_text(&ui.dialog.items[3],"0"); dialog_button(0); assert(ui.dialog.kind);
    dialog_button(2); assert(!strcmp(ui.dialog.items[3].text,"512")); dialog_button(1); assert(!ui.dialog.kind);
    attributes(112,80); assert(state().can_undo); undo(); assert(state().width==96 && state().height==72); redo();
    /* Last edit is still available across relayout, visible chrome toggles. */
    paint_command(M_Z4); at_chord(&ui,DU_KEY_LCTRL,0x22); assert(state().zoom==4);
    at_click_widget(&ui,P_TOOL+T_ZOOM); image_click(20,20,1); assert(state().zoom==6);
    at_click_widget(&ui,P_TOOL+T_ZOOM); image_click(20,20,2); assert(state().zoom==4);
    paint_command(M_TOOLBOX); assert(du_get(&ui,P_TOOL)->hidden); paint_command(M_TOOLBOX);
    paint_command(M_COLORBOX); assert(du_get(&ui,P_SWATCH)->hidden); paint_command(M_COLORBOX);
    paint_command(M_STATUS); assert(du_get(&ui,P_STATUS)->hidden); paint_command(M_STATUS);
    paint_command(M_Z8); at_tap(&ui,DU_KEY_END); assert(state().scroll_y>0); at_tap(&ui,DU_KEY_HOME);
}
static void put32(uint8_t *b,uint32_t n)
{ for(int i=0;i<4;i++) b[i]=(uint8_t)(n>>(i*8)); }
static void codecs(const char *scratch)
{
    char path[1100]; snprintf(path,sizeof(path),"%s/fixture.bmp",scratch);
    /* Independently constructed BMPs: packed indices, padded rows, both row
     * orders, BGR24 and BGRX32. The legacy reader ignores the fourth byte. */
    const int depths[]={1,4,8,24,32};
    for(unsigned k=0;k<sizeof(depths)/sizeof(depths[0]);k++) for(int top=0;top<2;top++) {
        uint8_t bmp[1100]={0}; int bits=depths[k],colors=bits<=8?2:0,off=54+colors*4;
        unsigned stride=((3u*(unsigned)bits+31)/32)*4,size=(unsigned)off+stride*2;
        bmp[0]='B';bmp[1]='M';put32(bmp+2,size);put32(bmp+10,(uint32_t)off);put32(bmp+14,40);
        put32(bmp+18,3);put32(bmp+22,top?(uint32_t)-2:2);bmp[26]=1;bmp[28]=(uint8_t)bits;put32(bmp+46,(uint32_t)colors);
        if(colors) { bmp[54+4]=255;bmp[54+5]=255;bmp[54+6]=255; }
        for(int y=0;y<2;y++) for(int x=0;x<3;x++) {
            unsigned white=(unsigned)((x+y)&1),offset=(unsigned)off+(unsigned)(top?y:1-y)*stride;
            if(bits==1) bmp[offset]|=(uint8_t)(white<<(7-x));
            else if(bits==4) bmp[offset+(unsigned)x/2]|=(uint8_t)(white<<(x&1?0:4));
            else if(bits==8) bmp[offset+(unsigned)x]=(uint8_t)white;
            else { for(int j=0;j<3;j++) bmp[offset+(unsigned)x*(unsigned)(bits/8)+(unsigned)j]=(uint8_t)(white?255:0); if(bits==32) bmp[offset+(unsigned)x*4+3]=64; }
        }
        write_raw(path,bmp,size); struct paint_image im={0}; int result=paint_read_image(path,&im);
        if(result) fprintf(stderr,"BMP%d top=%d: error %d (%s)\n",bits,top,result,stbi_failure_reason());
        assert(!result);
        assert(im.w==3 && im.h==2);
        for(int y=0;y<2;y++) for(int x=0;x<3;x++) {
            uint32_t c=paint_rgb(im.pixels[y*3+x]); assert(c==((x+y)&1?0xffffffu:0u));
        }
        free(im.pixels);
        write_raw(path,bmp,size-1); assert(paint_read_image(path,&im)==-EINVAL);
        put32(bmp+18,2049);write_raw(path,bmp,size);assert(paint_read_image(path,&im)==-EFBIG);
    }
    /* PNG alpha is composited over white. */
    snprintf(path,sizeof(path),"%s/alpha.png",scratch); uint8_t rgba[]={255,0,0,0,255,255,255,255};
    FILE *f=fopen(path,"wb"); assert(f); assert(stbi_write_png_to_func(render_write,f,2,1,4,rgba,8));assert(!fclose(f));
    struct paint_image im={0}; assert(!paint_read_image(path,&im) && paint_rgb(im.pixels[0])==0xffffffu && paint_rgb(im.pixels[1])==0xffffffu);free(im.pixels);
    /* Failure preserves an existing target and removes its temporary file. */
    snprintf(path,sizeof(path),"%s/keep.bmp",scratch);write_raw(path,"KEEP",4);
    uint32_t invalid=0x1000000u;im=(struct paint_image){1,1,&invalid}; assert(paint_write_image(path,PAINT_BMP8,&im)==-EINVAL);
    uint8_t head[4];f=fopen(path,"rb");assert(f && fread(head,1,4,f)==4 && !memcmp(head,"KEEP",4));fclose(f);
    /* Explicit indexed export keeps BITMAPINFOHEADER and a compact BGR palette. */
    uint32_t two[]={0,0xffffff,0,0xffffff,0,0xffffff};im=(struct paint_image){3,2,two};assert(!paint_write_image(path,PAINT_BMP8,&im));
    uint8_t bmp[70];f=fopen(path,"rb");assert(f && fread(bmp,1,70,f)==70 && fgetc(f)==EOF);fclose(f);
    assert(bmp[10]==62 && bmp[28]==8 && bmp[46]==2 && bmp[54]==0 && bmp[58]==255);
    assert(bmp[62]==1 && bmp[63]==0 && bmp[64]==1 && bmp[65]==0 && bmp[66]==0 && bmp[67]==1 && bmp[68]==0 && bmp[69]==0);
}
static void files(const char *scratch)
{
    char path[1100],bad[1100]; snprintf(bad,sizeof(bad),"%s/broken.bmp",scratch); write_raw(bad,"not a bitmap",12);
    const char *names[]={"original.bmp","rgb.bmp","drawing.png"};
    struct paint_state s=state(); size_t n=(size_t)s.width*(size_t)s.height;
    uint32_t *reference=malloc(n*4); assert(reference);
    for(size_t i=0;i<n;i++) reference[i]=paint_rgb(paint_pixel((int)(i%(size_t)s.width),(int)(i/(size_t)s.width)));
    for(int f=0;f<3;f++) {
        snprintf(path,sizeof(path),"%s/%s",scratch,names[f]); assert(!paint_save(path,(enum paint_format)f));
        assert(!state().dirty && !strcmp(paint_path(),path));
        FILE *file=fopen(path,"rb"); uint8_t head[54]; assert(file && fread(head,1,54,file)==54); fclose(file);
        if (f<2) assert(head[0]=='B' && head[1]=='M' && head[28]==(f?24:8)); else assert(!memcmp(head,"\x89PNG\r\n\x1a\n",8));
        assert(!paint_open(path)); assert(state().width==s.width && state().height==s.height && !state().can_undo);
        for(size_t i=0;i<n;i++) assert(paint_rgb(paint_pixel((int)(i%(size_t)s.width),(int)(i/(size_t)s.width)))==reference[i]);
        assert(!paint_open_begin(path)); assert(paint_open_begin(path)==-EBUSY);
        int done=0;
        for(unsigned poll=0;poll<2000 && !done;poll++) {
            du_tick(&ui,ui.now+1000000ull); done=paint_open_poll();
            if (!done) nanosleep(&(struct timespec){.tv_nsec=1000000},NULL);
        }
        assert(done==1 && state().width==s.width && state().height==s.height);
        for(size_t i=0;i<n;i++) assert(paint_rgb(paint_pixel((int)(i%(size_t)s.width),(int)(i/(size_t)s.width)))==reference[i]);
    }
    assert(!paint_open_begin(path)); paint_command(M_CLEARIMG);
    int stale=0;
    for(unsigned i=0;i<2000 && !stale;i++) { stale=paint_open_poll();if(!stale)nanosleep(&(struct timespec){.tv_nsec=1000000},NULL); }
    assert(stale==-EBUSY && state().dirty); assert(!paint_open(path));
    assert(paint_open(bad)==-EINVAL && state().width==s.width); /* old image retained */
    /* fx-19 WM_DROPFILES: the first dropped picture opens after the unsaved-changes question. */
    {
        char drop[1100]; snprintf(drop,sizeof(drop),"%s/paint-drop.data",scratch);
        FILE *f=fopen(drop,"wb"); assert(f && fprintf(f,"X\nF%s\nF%s\n",path,bad)>0 && !fclose(f));
        assert(!du_drop_source(drop));
        foreground(2); stroke(T_PENCIL,1,1,4,1,1); assert(state().dirty);
        struct du_event dropped={.type=DU_EV_DROPFILES,.x=50,.y=50}; ui.event(&ui,&dropped,ui.user);
        assert(ui.dialog.kind && state().dirty); dialog_button(1);
        assert(!ui.dialog.kind && !state().dirty && !strcmp(paint_path(),path));
        remove(drop); assert(!du_drop_source("/system/settings/files.drag"));
        puts("PASS fx-19 Paint drop: unsaved-changes question, first dropped picture opened");
    }
    snprintf(path,sizeof(path),"%s/no-directory/fail.png",scratch);
    foreground(2); stroke(T_PENCIL,1,1,4,1,1); assert(state().dirty);
    assert(paint_save(path,PAINT_PNG)==-ENOENT && state().dirty);
    /* Real Save As format picker, native file dialog and overwrite prompt. */
    paint_command(M_SAVEAS); assert(ui.dialog.kind && ui.dialog.items[3].kind==DU_RADIO);
    struct du_rect radio=ui.dialog.items[3].box; at_click(&ui,radio.x+5,radio.y+8); dialog_button(0);
    assert(ui.dialog.kind==DU_DLG_SAVE && strstr(ui.dialog.items[5].text,".bmp"));
    snprintf(path,sizeof(path),"%s/ui-export.bmp",scratch); du_set_text(&ui.dialog.items[5],path); dialog_button(0);
    assert(!ui.dialog.kind && !strcmp(paint_path(),path));
    FILE *exported=fopen(path,"rb"); uint8_t header[54];assert(exported && fread(header,1,54,exported)==54 && header[28]==24);fclose(exported);
    paint_command(M_SAVEAS); dialog_button(0); du_set_text(&ui.dialog.items[5],path); dialog_button(0);
    /* fx-uismall: the overwrite question is an owned Yes/No message box over the parked Save dialog (No default). */
    assert(ui.dialog_depth && ui.dialog_stack[ui.dialog_depth-1]->dialog.kind==DU_DLG_SAVE &&
           ui.dialog_stack[ui.dialog_depth-1]->dialog.sub==1 && ui.dialog.kind==DU_DLG_MESSAGE &&
           ui.dialog.buttons==2 && ui.dialog.items[ui.dialog.focus].id==-1001); { struct du_widget *yes=NULL;
        for (unsigned i=0;i<ui.dialog.count;i++) if (ui.dialog.items[i].id==-1000) yes=&ui.dialog.items[i];
        assert(yes); at_click(&ui,yes->box.x+yes->box.w/2,yes->box.y+yes->box.h/2); }
    assert(!ui.dialog.kind);   /* the dialog's own "already exists" prompt: Yes */
    /* Open and New from their menu accelerators. */
    at_chord(&ui,DU_KEY_LCTRL,0x18); assert(ui.dialog.kind==DU_DLG_OPEN);
    du_set_text(&ui.dialog.items[5],path); dialog_button(0); assert(!ui.dialog.kind && !state().dirty);
    at_chord(&ui,DU_KEY_LCTRL,0x31); assert(!paint_path()[0] && !state().dirty);
    stroke(T_PENCIL,1,1,4,1,1); assert(state().dirty);
    assert(!strcmp(desk_catalog_file("/Documents/Art.BmP")->name,"viewer"));
    assert(!strcmp(desk_catalog_file("picture.PNG")->name,"viewer"));
    assert(desk_catalog_supports(desk_catalog_find("paint"),"/Documents/Art.BmP"));
    assert(desk_catalog_supports(desk_catalog_find("paint"),"picture.PNG"));
    assert(!desk_catalog_supports(desk_catalog_find("paint"),"a.jpg"));
    assert(!strcmp(desk_catalog_file("a.jpg")->name,"viewer")); assert(!desk_catalog_file("a.png/noext"));
    /* Save/discard/cancel on close uses the live native modal. */
    assert(paint_request_close() && ui.dialog.kind); dialog_button(2); assert(state().dirty);
    assert(paint_request_close()); dialog_button(0); assert(ui.dialog.kind==DU_DLG_SAVE);
    snprintf(path,sizeof(path),"%s/close-save.bmp",scratch);du_set_text(&ui.dialog.items[5],path);dialog_button(0);assert(!state().dirty);
    free(reference);
}

/* G27: Stretch/Skew, Edit Colours, GIF and JPEG, Set As Wallpaper. */
static void expect_pixels(const struct paint_image *im,int w,int h,const uint32_t *want)
{
    if(im->w!=w || im->h!=h) { fprintf(stderr,"xform: %dx%d, want %dx%d\n",im->w,im->h,w,h); abort(); }
    for(int i=0;i<w*h;i++) if(im->pixels[i]!=want[i]) { fprintf(stderr,"xform: pixel %d is %u, want %u\n",i,im->pixels[i],want[i]); abort(); }
}
static void xform_tests(void)
{
    uint32_t data[8]={1,2,3,4,5,6,7,8}; struct paint_image src={4,2,data},out;
    assert(!paint_stretch_skew(&src,&out,100,100,0,0,9)); expect_pixels(&out,4,2,data); free(out.pixels);
    assert(!paint_stretch_skew(&src,&out,200,100,0,0,9)); expect_pixels(&out,8,2,(uint32_t[]){1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8}); free(out.pixels);
    assert(!paint_stretch_skew(&src,&out,50,100,0,0,9)); expect_pixels(&out,2,2,(uint32_t[]){1,3,5,7}); free(out.pixels);
    assert(!paint_stretch_skew(&src,&out,100,200,0,0,9)); expect_pixels(&out,4,4,(uint32_t[]){1,2,3,4,1,2,3,4,5,6,7,8,5,6,7,8}); free(out.pixels);
    assert(!paint_stretch_skew(&src,&out,1,1,0,0,9)); expect_pixels(&out,1,1,(uint32_t[]){1}); free(out.pixels);       /* never smaller than a pixel */
    /* Horizontal skew: the top leans right for a positive angle, left for a negative one (45 degrees: one pixel per row). */
    assert(!paint_stretch_skew(&src,&out,100,100,45,0,9)); expect_pixels(&out,5,2,(uint32_t[]){9,1,2,3,4,5,6,7,8,9}); free(out.pixels);
    assert(!paint_stretch_skew(&src,&out,100,100,-45,0,9)); expect_pixels(&out,5,2,(uint32_t[]){1,2,3,4,9,9,5,6,7,8}); free(out.pixels);
    /* Vertical skew: a positive angle lifts the right edge; 45 degrees lifts one row per column. */
    assert(!paint_stretch_skew(&src,&out,100,100,0,45,9));
    expect_pixels(&out,4,5,(uint32_t[]){9,9,9,4, 9,9,3,8, 9,2,7,9, 1,6,9,9, 5,9,9,9}); free(out.pixels);
    assert(!paint_stretch_skew(&src,&out,100,100,0,-45,9));
    expect_pixels(&out,4,5,(uint32_t[]){1,9,9,9, 5,2,9,9, 9,6,3,9, 9,9,7,4, 9,9,9,8}); free(out.pixels);
    /* Both skews and the stretch together stay inside the output. */
    assert(!paint_stretch_skew(&src,&out,300,200,30,-20,9)); assert(out.w>12 && out.h>4); free(out.pixels);
    /* A small angle: 10 degrees over 100 rows moves the top by 17 columns. */
    uint32_t *tall=calloc(10*100,4); struct paint_image t={10,100,tall};
    assert(!paint_stretch_skew(&t,&out,100,100,10,0,9) && out.w==10+17 && out.h==100); free(out.pixels); free(tall);
    /* Limits. */
    assert(paint_stretch_skew(&src,&out,0,100,0,0,9)==-EINVAL && paint_stretch_skew(&src,&out,501,100,0,0,9)==-EINVAL);
    assert(paint_stretch_skew(&src,&out,100,100,90,0,9)==-EINVAL && paint_stretch_skew(&src,&out,100,100,0,-90,9)==-EINVAL);
    struct paint_image invalid={0,2,data};
    out=(struct paint_image){7,9,NULL};
    assert(paint_stretch_skew(&invalid,&out,100,100,0,0,9)==-EINVAL && out.w==7 && out.h==9 && !out.pixels);
    uint32_t *wide=calloc(2048,4); struct paint_image big={2048,1,wide};
    assert(paint_stretch_skew(&big,&out,500,100,0,0,9)==-EFBIG); assert(paint_stretch_skew(&big,&out,100,500,0,0,9)==0); free(out.pixels);   /* 2048x5 fits */
    free(wide);
}
static void gif_round_trip(const char *scratch)
{
    char path[1100]; snprintf(path,sizeof(path),"%s/g27.gif",scratch);
    static const int dims[][2]={{1,1},{2,1},{3,3},{17,9},{200,150},{640,100}};
    for(unsigned d=0;d<sizeof(dims)/sizeof(dims[0]);d++) for(int colours=1;colours<=3;colours++) {
        int w=dims[d][0],h=dims[d][1]; size_t n=(size_t)w*(size_t)h;
        uint32_t *px=malloc(n*4); assert(px);
        unsigned seed=1234u+(unsigned)d*7u; static const int counts[3]={1,2,120};
        for(size_t i=0;i<n;i++) { seed=seed*1103515245u+12345u; px[i]=(uint8_t)(counts[colours-1]==1 ? 40 : 16+(seed>>16)%(unsigned)counts[colours-1]); }
        struct paint_image im={w,h,px},back={0};
        assert(!paint_write_image(path,PAINT_GIF,&im));
        FILE *f=fopen(path,"rb"); uint8_t head[13]; assert(f && fread(head,1,13,f)==13 && !memcmp(head,"GIF89a",6));
        unsigned entries=1u<<((head[10]&7)+1); assert(head[10]&128);
        uint8_t seen[256]={0}; unsigned count=0,expected_entries=2;
        for(size_t i=0;i<n;i++) if(!seen[px[i]]) { seen[px[i]]=1; count++; }
        while(expected_entries<count) expected_entries*=2;
        assert(entries==expected_entries);
        assert(entries<=256);
        uint8_t table[256*3]; assert(fread(table,3,entries,f)==entries); fclose(f);
        /* Every used source color occurs exactly in this image's adaptive table. */
        for(size_t i=0;i<n;i++) {
            int found=0; unsigned c=px[i];
            for(unsigned j=0;j<entries;j++) if(table[j*3]==(uint8_t)(c>>16) &&
                table[j*3+1]==(uint8_t)(c>>8) && table[j*3+2]==(uint8_t)c) { found=1; break; }
            assert(found);
        }
        int r=paint_read_image(path,&back);
        if(r) fprintf(stderr,"gif %dx%d colours=%d: error %d (%s)\n",w,h,counts[colours-1],r,stbi_failure_reason());
        assert(!r && back.w==w && back.h==h);
        for(size_t i=0;i<n;i++) if(paint_rgb(back.pixels[i])!=paint_rgb(px[i])) { fprintf(stderr,"gif %dx%d colours=%d: pixel %zu differs\n",w,h,counts[colours-1],i); abort(); }
        free(back.pixels); free(px);
    }
    remove(path);
}
static void g27(const char *scratch)
{
    xform_tests();
    gif_round_trip(scratch);
    /* JPEG: lossy, but the size and the overall colours survive. */
    {
        char path[1100]; snprintf(path,sizeof(path),"%s/g27.jpg",scratch);
        uint32_t *px=malloc(64*48*4); assert(px); for(int i=0;i<64*48;i++) px[i]=(i%64)<32 ? 0 : 0xffffff;   /* black left, white right */
        struct paint_image im={64,48,px},back={0};
        assert(!paint_write_image(path,PAINT_JPEG,&im));
        FILE *f=fopen(path,"rb"); uint8_t head[3]; assert(f && fread(head,1,3,f)==3 && head[0]==0xff && head[1]==0xd8); fclose(f);
        assert(!paint_read_image(path,&back) && back.w==64 && back.h==48);
        int dark=0,light=0; for(int y=0;y<48;y++) { dark+=paint_rgb(back.pixels[y*64+5])==0u; light+=paint_rgb(back.pixels[y*64+58])==0xffffffu; }
        assert(dark>=44 && light>=44);
        free(back.pixels); free(px); remove(path);
    }
    /* The application: Save As with .gif/.jpg names, format choice, and reopening. */
    paint_command(M_NEW); dialog_button(1);                         /* a clean picture: any "save changes" question answered No */
    ui.dialog.kind=0;
    paint_command(M_CLEARIMG); foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,5,5,60,40,1);
    char path[1100]; snprintf(path,sizeof(path),"%s/g27-app.gif",scratch);
    assert(!paint_save(path,PAINT_GIF)); assert(!paint_open(path) && state().width>0);
    paint_command(M_SAVEAS); assert(ui.dialog.items[2+3].kind==DU_RADIO && ui.dialog.items[2+4].kind==DU_RADIO);   /* GIF and JPEG choices */
    struct du_rect r=ui.dialog.items[2+4].box; at_click(&ui,r.x+12,r.y+9);
    assert(ui.dialog.items[2+4].value && !ui.dialog.items[2+3].value);
    dialog_button(1); ui.dialog.kind=0;
    remove(path);
    /* Stretch/Skew through the dialog: whole picture, undo, validation. */
    paint_command(M_Z1); attributes(40,20); paint_command(M_CLEARIMG); foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,2,2,30,15,1);
    uint32_t before=paint_pixel(10,10);
    paint_command(M_STRETCH); assert(ui.dialog.kind && ui.dialog.items[3].kind==DU_EDIT && !strcmp(ui.dialog.items[3].text,"100") && !strcmp(ui.dialog.items[7].text,"0"));
    du_set_text(&ui.dialog.items[3],"0"); dialog_button(0); assert(ui.dialog.kind && state().width==40);   /* out of range: the dialog stays */
    du_set_text(&ui.dialog.items[3],"200"); du_set_text(&ui.dialog.items[5],"50"); du_set_text(&ui.dialog.items[7],"0"); du_set_text(&ui.dialog.items[9],"0");
    dialog_button(0); assert(!ui.dialog.kind && state().width==80 && state().height==10 && state().dirty);
    assert(paint_pixel(20,5)==before);                                                           /* the filled rectangle scaled with the picture */
    undo(); assert(state().width==40 && state().height==20 && paint_pixel(10,10)==before);
    paint_command(M_STRETCH); du_set_text(&ui.dialog.items[3],"100"); du_set_text(&ui.dialog.items[5],"100");
    du_set_text(&ui.dialog.items[7],"45"); du_set_text(&ui.dialog.items[9],"0"); dialog_button(0);
    assert(state().width==40+19 && state().height==20);                                          /* 45 degrees over 20 rows */
    undo();
    paint_command(M_STRETCH); du_set_text(&ui.dialog.items[7],"90"); dialog_button(0); assert(ui.dialog.kind); dialog_button(1);
    paint_command(M_STRETCH); du_set_text(&ui.dialog.items[3],"500"); du_set_text(&ui.dialog.items[5],"500"); dialog_button(0);
    assert(state().width==200 && state().height==100); undo();
    /* The selection is stretched, not the picture. */
    paint_command(M_SELALL); assert(state().selection);
    paint_command(M_STRETCH); du_set_text(&ui.dialog.items[3],"150"); du_set_text(&ui.dialog.items[5],"100"); dialog_button(0);
    assert(state().width==40 && state().selection_w==60 && state().selection_h==20);
    undo();
    /* Edit Colors retains the exact RGB choice independently of stored pixels. */
    paint_command(M_NEW); ui.dialog.kind=0; dialog_button(1); ui.dialog.kind=0;
    foreground(14); paint_command(M_COLOURS); assert(ui.dialog.kind == DU_DLG_COLOR);
    common_rgb("255","128","0");
    dialog_button(0); assert(!ui.dialog.kind);
    uint32_t custom=state().foreground; assert(paint_rgb(custom)==0xff8000u);
    foreground(2); assert(state().foreground!=custom);
    foreground(14); assert(state().foreground==custom);                                          /* the edited box */
    paint_command(M_COLOURS); common_rgb("255","128","0"); dialog_button(0);
    assert(state().foreground==custom);                                                          /* the same RGB value */
    foreground(15); paint_command(M_COLOURS); common_rgb("10","200","40"); dialog_button(0);
    uint32_t second=state().foreground; assert(second!=custom && paint_rgb(custom)==0xff8000u);   /* another swatch; the first is untouched */
    foreground(15); assert(state().foreground==second);
    for(int i=0;i<16;i++) {
        foreground(14+i%14);
        paint_command(M_COLOURS); char v[8]; snprintf(v,sizeof(v),"%d",20+i*8);
        common_rgb(v,"7","90"); dialog_button(0);
    }
    /* Stored picture colors are independent of edited swatches. */
    foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,1,1,30,20,1);
    uint32_t used=paint_rgb(paint_pixel(10,10));
    for(int i=0;i<20;i++) { paint_command(M_COLOURS); char v[8]; snprintf(v,sizeof(v),"%d",3+i*7);
        common_rgb(v,"211","13"); dialog_button(0); }
    assert(paint_rgb(paint_pixel(10,10))==used);
}
static int wallpaper_calls, wallpaper_mode; static char wallpaper_file[1100];
static int wallpaper_set(void *host,const char *file,int mode) { (void)host; wallpaper_calls++; wallpaper_mode=mode; snprintf(wallpaper_file,sizeof(wallpaper_file),"%s",file); return 0; }
static void wallpaper_tests(const char *scratch)
{
    /* Without a hook the commands do nothing. */
    paint_command(M_WALL_TILE); assert(!wallpaper_calls && !ui.dialog.kind);
    paint_wallpaper_callback(wallpaper_set,NULL,scratch);
    paint_command(M_NEW); ui.dialog.kind=0; dialog_button(1); ui.dialog.kind=0;
    paint_command(M_CLEARIMG); foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,5,5,50,40,1);
    paint_command(M_WALL_TILE);
    char want[1100]; snprintf(want,sizeof(want),"%s/CiukPaint.bmp",scratch);
    assert(wallpaper_calls==1 && wallpaper_mode==PAINT_WALL_TILE && !strcmp(wallpaper_file,want) && ui.dialog.kind);
    dialog_button(0);
    struct paint_image back={0};
    assert(!paint_read_image(want,&back) && back.w==state().width && back.h==state().height);
    assert(paint_rgb(back.pixels[10*back.w+20])==paint_rgb(paint_pixel(20,10))); free(back.pixels);
    FILE *f=fopen(want,"rb"); uint8_t head[30]; assert(f && fread(head,1,30,f)==30 && head[0]=='B' && head[28]==24); fclose(f);   /* a 24-bit bitmap */
    paint_command(M_WALL_CENTER); assert(wallpaper_calls==2 && wallpaper_mode==PAINT_WALL_CENTER); dialog_button(0);
    remove(want);
    paint_wallpaper_callback(wallpaper_set,NULL,"/nonexistent-folder");
    paint_command(M_WALL_CENTER); assert(wallpaper_calls==2 && ui.dialog.kind); dialog_button(0);    /* the picture could not be saved: no wallpaper change */
    paint_wallpaper_callback(NULL,NULL,NULL);
}
static struct du_widget *dialog_item(int id)
{
    for(unsigned i=0;i<ui.dialog.count;i++) if(ui.dialog.items[i].id==id) return &ui.dialog.items[i];
    assert(0); return NULL;
}
static void restart(void)
{ paint_detach(); du_init(&ui,pixels,PAINT_W,PAINT_H); assert(!paint_attach(&ui)); }
/* Read the first 8-bit JPEG quantization table coefficient, independent of
 * the encoder's internal state; a lower quality must quantize more coarsely. */
static int jpeg_quant(const char *path)
{
    FILE *f=fopen(path,"rb"); assert(f); int prev=0,c;
    while((c=fgetc(f))!=EOF) {
        if(prev==255 && c==0xdb) {
            int hi=fgetc(f),lo=fgetc(f),id=fgetc(f),q=fgetc(f);
            assert(hi>=0 && lo>=0 && (hi*256+lo)>=67 && id==0 && q>0);
            assert(!fclose(f)); return q;
        }
        prev=c;
    }
    assert(0); fclose(f); return 0;
}
static void settings_and_quality(const char *scratch,const char *renders)
{
    restart();
    char cfg[1100],jpg[1100],reference[1100];
    snprintf(cfg,sizeof(cfg),"%s/ciukpaint.cfg",scratch);
    snprintf(jpg,sizeof(jpg),"%s/quality.jpg",scratch);
    snprintf(reference,sizeof(reference),"%s/reference.jpg",scratch);
    assert(paint_settings_load(cfg)==-ENOENT);
    paint_command(M_STRETCH); render(renders,"paint-stretch-skew"); dialog_button(1);
    foreground(6); uint32_t original=paint_rgb(state().foreground);
    paint_command(M_COLOURS); assert(ui.dialog.kind==DU_DLG_COLOR);
    assert(dialog_item(-10423)->hidden); render(renders,"paint-colors-basic");
    common_rgb("19","111","213");
    assert(!dialog_item(-10423)->hidden && !strcmp(dialog_item(-10423)->text,"19"));
    render(renders,"paint-colors-custom");
    dialog_button(0);
    uint32_t edited=paint_rgb(state().foreground); assert(edited!=original);
    foreground(5); foreground(6); assert(paint_rgb(state().foreground)==edited);
    assert(!state().dirty); /* swatch settings do not alter picture pixels */
    /* Custom dialog colors survive Cancel and a process-style restart. */
    paint_command(M_COLOURS); common_rgb("210","20","60");
    struct du_event add={.type=DU_EV_ACTIVATE,.id=-10399}; assert(ui.dialog.on_event(&ui,&add));
    dialog_button(1); assert(!ui.dialog.kind && paint_rgb(state().foreground)==edited);
    paint_command(M_SAVEAS); assert(!strcmp(ui.dialog.items[8].text,"90"));
    struct du_rect radio=ui.dialog.items[6].box; at_click(&ui,radio.x+10,radio.y+10);
    du_set_text(&ui.dialog.items[8],"0"); dialog_button(0); assert(ui.dialog.kind==DU_DLG_MESSAGE);
    du_set_text(&ui.dialog.items[8],"101"); dialog_button(0); assert(ui.dialog.kind==DU_DLG_MESSAGE);
    dialog_button(1); paint_command(M_SAVEAS);
    radio=ui.dialog.items[6].box; at_click(&ui,radio.x+10,radio.y+10);
    du_set_text(&ui.dialog.items[8],"37"); render(renders,"paint-save-quality");
    dialog_button(0); assert(ui.dialog.kind); dialog_button(1); /* cancel file choice */
    assert(!ui.dialog.kind);
    uint32_t swatches[28];
    for(int i=0;i<28;i++) { foreground(i); swatches[i]=paint_rgb(state().foreground); }
    restart(); assert(!paint_settings_load(cfg));
    for(int i=0;i<28;i++) { foreground(i); assert(paint_rgb(state().foreground)==swatches[i]); }
    foreground(6); assert(paint_rgb(state().foreground)==edited);
    paint_command(M_COLOURS); common_rgb("1","2","3");
    struct du_rect cell=dialog_item(-10397)->box;
    struct du_event select={.type=DU_EV_POINTER,.index=DU_POINTER_DOWN,.id=-10397,.x=cell.x+4,.y=cell.y+4,.key=1};
    assert(ui.dialog.on_event(&ui,&select));
    assert(!strcmp(dialog_item(-10423)->text,"210") && !strcmp(dialog_item(-10424)->text,"20") && !strcmp(dialog_item(-10425)->text,"60"));
    dialog_button(1);
    paint_command(M_SAVEAS); assert(!strcmp(ui.dialog.items[8].text,"37"));
    du_set_text(&ui.dialog.items[8],"99"); dialog_button(1);
    paint_command(M_SAVEAS); assert(!strcmp(ui.dialog.items[8].text,"37")); dialog_button(1);
    /* Actual saved JPEG uses 37, not the codec's default or canceled 99. */
    assert(!paint_save(jpg,PAINT_JPEG));
    uint32_t px[64*48];
    for(unsigned i=0;i<sizeof(px)/sizeof(px[0]);i++) px[i]=(uint8_t)(16+i%100);
    struct paint_image im={64,48,px},back={0};
    assert(!paint_write_image_quality(reference,PAINT_JPEG,&im,37));
    assert(jpeg_quant(jpg)==jpeg_quant(reference));
    assert(!paint_write_image_quality(reference,PAINT_JPEG,&im,20)); int coarse=jpeg_quant(reference);
    assert(!paint_read_image(reference,&back) && back.w==64 && back.h==48); free(back.pixels);
    assert(!paint_write_image_quality(reference,PAINT_JPEG,&im,90)); assert(coarse>jpeg_quant(reference));
    assert(!paint_read_image(reference,&back) && back.w==64 && back.h==48); free(back.pixels);
    int previous=jpeg_quant(reference);
    assert(paint_write_image_quality(reference,PAINT_JPEG,&im,0)==-EINVAL && jpeg_quant(reference)==previous);
    assert(paint_write_image_quality(reference,PAINT_JPEG,&im,101)==-EINVAL && jpeg_quant(reference)==previous);
    /* All-or-nothing input: invalid versions/quality, truncation and trailing
     * data must retain the complete default state. */
    FILE *f=fopen(cfg,"rb"); assert(f); uint8_t data[1024]; size_t n=fread(data,1,sizeof(data),f); assert(n==9+(28+16)*3); fclose(f);
    for(unsigned variant=0;variant<6;variant++) {
        restart(); uint8_t bad[1024]; memcpy(bad,data,n); size_t bytes=n;
        if(variant==0) bad[0]='?';
        if(variant==1) bad[8]=0;
        if(variant==2) bad[7]='3';
        if(variant==3) bad[8]=101;
        if(variant==4) bytes--;
        if(variant==5) bad[bytes++]=0;
        f=fopen(cfg,"wb"); assert(f && fwrite(bad,1,bytes,f)==bytes && !fclose(f));
        assert(paint_settings_load(cfg)==-EINVAL); foreground(6); assert(paint_rgb(state().foreground)==original);
    }
    restart(); assert(paint_settings_load("/nonexistent-folder/ciukpaint.cfg")==-ENOENT);
    foreground(6); paint_command(M_COLOURS); common_rgb("19","111","213"); dialog_button(0);
    assert(ui.dialog.kind && paint_rgb(state().foreground)==edited); dialog_button(0);
    paint_command(M_SAVEAS); dialog_button(0); /* settings failure must not block image export */
    assert(ui.dialog.kind==DU_DLG_MESSAGE); dialog_button(0);
    assert(ui.dialog.kind==DU_DLG_SAVE); dialog_button(1);
    restart(); remove(cfg); remove(jpg); remove(reference);
    puts("paint settings: PASS 28 persistent swatches, custom colors, checked load/save, JPEG quality/cancel/round-trip");
}
static void shared_clipboard(void)
{
    /* Paint -> independent reader and another program -> Paint, through the
     * real clipboard service/client/DIB codecs and the public menu commands. */
    attributes(8,6); foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,0,0,7,5,1);
    uint32_t copied=paint_rgb(paint_pixel(1,1)); paint_command(M_SELALL); paint_command(M_COPY);
    du_clip_bind(transport,&other_client);
    void *dib=NULL; uint32_t bytes=0,*rgb=NULL; unsigned w=0,h=0;
    assert(!du_clip_open() && !du_clip_get(DESK_CF_DIB,&dib,&bytes) && !du_clip_close());
    assert(!clip_dib_decode(dib,bytes,&rgb,&w,&h) && w==8 && h==6 && rgb[9]==copied);
    free(dib); free(rgb);
    uint32_t foreign[4]={0xffffffu,0u,0u,0xffffffu};
    assert(!clip_dib_encode(foreign,2,2,2,&dib,&bytes));
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_put(DESK_CF_DIB,dib,bytes) && !du_clip_close()); free(dib);
    du_clip_bind(transport,&paint_client); paint_command(M_PASTE);
    assert(state().floating && state().selection_w==2 && state().selection_h==2);
    for(int y=0;y<2;y++) for(int x=0;x<2;x++) assert(paint_rgb(paint_pixel(x,y))==foreign[y*2+x]);
    undo();
    /* Clear the system store. Paste must not resurrect Paint's cached copy. */
    du_clip_bind(transport,&other_client); assert(!du_clip_open() && !du_clip_empty() && !du_clip_close());
    du_clip_bind(transport,&paint_client); paint_command(M_PASTE); assert(!state().floating);
    puts("paint clipboard: PASS cross-client CF_DIB copy/paste, replacement and empty store");
}
/* fx-gap61 G3 (AX-3): Windows 98 Edit > Copy To and Paste From, with real files. */
static void copy_to_paste_from_dialogs(const char *scratch)
{
    char file[1100]; snprintf(file,sizeof(file),"%s/copy-to-selection.png",scratch);
    paint_command(M_NEW); ui.dialog.kind=0; dialog_button(1); ui.dialog.kind=0;
    paint_command(M_CLEARIMG); paint_command(M_Z1);
    /* Copy To needs a selection; Paste From does not. */
    assert(ui.menus[1].items[9].id==M_COPYTO && ui.menus[1].items[10].id==M_PASTEFROM);
    paint_command(M_COPYTO); assert(!ui.dialog.kind);
    foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,10,10,40,30,1);
    foreground(24); stroke(T_ELLIPSE,50,10,80,40,1);
    at_click_widget(&ui,P_TOOL+T_SELECT); opt(1,2); assert(!state().free_select);
    stroke(T_SELECT,8,8,38,28,1); assert(state().selection && state().selection_w>=20 && state().selection_h>=12);
    int sw=state().selection_w, sh=state().selection_h, sx=state().selection_x, sy=state().selection_y;
    uint32_t inside=paint_pixel(sx+5,sy+5);
    struct paint_state before=state(); char kept_path[1100]; snprintf(kept_path,sizeof(kept_path),"%s",paint_path());
    paint_command(M_COPYTO); assert(ui.dialog.kind==DU_DLG_SAVE && strstr(ui.dialog.title,"Copy To"));
    du_set_text(&ui.dialog.items[5],file); dialog_button(0); assert(!ui.dialog.kind);
    /* The document, its name and its saved state are unchanged. */
    assert(state().dirty==before.dirty && !strcmp(paint_path(),kept_path) && state().width==before.width && state().selection);
    struct paint_image back={0}; assert(!paint_read_image(file,&back) && back.w==sw && back.h==sh);
    assert(paint_rgb(back.pixels[5*back.w+5])==paint_rgb(inside)); free(back.pixels);
    /* A refused extension writes nothing. */
    char bad[1100]; snprintf(bad,sizeof(bad),"%s/copy-to-selection.txt",scratch);
    paint_command(M_COPYTO); du_set_text(&ui.dialog.items[5],bad); dialog_button(0);
    FILE *none=fopen(bad,"rb"); assert(!none); if (none) fclose(none);
    ui.dialog.kind=0;
    /* Paste From: the file becomes a floating selection at the top left of the view; the clipboard is untouched. */
    paint_command(M_CLEARIMG); assert(!state().selection);
    paint_command(M_PASTEFROM); assert(ui.dialog.kind==DU_DLG_OPEN && strstr(ui.dialog.title,"Paste From"));
    du_set_text(&ui.dialog.items[5],file); dialog_button(0); assert(!ui.dialog.kind);
    assert(state().floating && state().selection && state().selection_w==sw && state().selection_h==sh);
    assert(state().selection_x==state().scroll_x && state().selection_y==state().scroll_y);
    paint_command(M_PASTEFROM); du_set_text(&ui.dialog.items[5],bad); dialog_button(0);   /* not a picture: a message, no selection change */
    /* fx-uismall: the missing file is reported by the Open dialog's own owned message box (OFN_FILEMUSTEXIST) over the
     * parked picker; OK returns to the picker and Cancel leaves the selection as it was (no dialog level left behind). */
    assert(ui.dialog.kind==DU_DLG_MESSAGE && ui.dialog_depth==1 && ui.dialog_stack[0]->dialog.kind==DU_DLG_OPEN);
    dialog_button(0); assert(ui.dialog.kind==DU_DLG_OPEN && !ui.dialog_depth); dialog_button(1);
    assert(!ui.dialog.kind && state().floating && state().selection_w==sw && state().selection_h==sh);
    remove(file);
    puts("PASS fx-gap61 Paint Copy To and Paste From: real files, selection only, unchanged document");
}
static void deliver(int id,int index,const char *text)
{ struct du_event e={.type=DU_EV_DIALOG,.id=id,.index=index,.text=text}; ui.event(&ui,&e,ui.user); }
static void copy_to_paste_from(const char *folder)
{
    /* fx-area-accessories: Edit > Copy To writes the selection to a picture file and Paste From floats a file's picture. */
    char file[512]; snprintf(file,sizeof(file),"%s/copyto.bmp",folder);
    attributes(8,6); foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,0,0,7,5,1);
    uint32_t inside=paint_rgb(paint_pixel(1,1)), corner=paint_rgb(paint_pixel(0,0));
    paint_command(M_COPYTO); assert(!ui.dialog.kind);                              /* nothing selected: nothing to write */
    paint_command(M_SELALL); assert(state().selection);
    du_clipboard_set("sentinel");
    paint_command(M_COPYTO); assert(ui.dialog.kind && !strcmp(ui.dialog.title,"Copy To (BMP, PNG, GIF or JPEG)"));
    int id=du_dialog_id(&ui); du_dialog_close(&ui);
    deliver(id,1,file); { struct stat st; assert(stat(file,&st)); }                  /* Cancel writes nothing */
    paint_command(M_COPYTO); id=du_dialog_id(&ui); du_dialog_close(&ui);
    deliver(id,0,"/nonexistent-directory/selection.txt"); assert(ui.dialog.kind); dialog_button(0);   /* only the picture extensions */
    paint_command(M_COPYTO); id=du_dialog_id(&ui); du_dialog_close(&ui); deliver(id,0,file);
    /* fx-redsd item 5: hostfull6 aborted here once under load and never alone; say why if it recurs. */
    struct paint_image written={0}; int read_result=paint_read_image(file,&written);
    if (read_result || written.w!=8 || written.h!=6) {
        struct stat st; int st_result=stat(file,&st);
        fprintf(stderr,"paint copy-to: read=%d w=%d h=%d stat=%d errno=%d size=%lld dialog=%d selection=%d\n",read_result,written.w,written.h,
                st_result,st_result ? errno : 0,st_result ? -1LL : (long long)st.st_size,ui.dialog.kind,state().selection);
    }
    assert(!read_result && written.w==8 && written.h==6);
    assert((written.pixels[1*8+1]&0xffffff)==(inside&0xffffff) && (written.pixels[0]&0xffffff)==(corner&0xffffff)); free(written.pixels);
    assert(!strcmp(du_clipboard_get(),"sentinel"));                                  /* the clipboard is not touched */
    /* Paste From: the file becomes the floating selection; a missing file is reported. */
    paint_command(M_NEW); if (ui.dialog.kind) { dialog_button(1); } ui.dialog.kind=0;
    paint_command(M_PASTEFROM); assert(ui.dialog.kind && !strcmp(ui.dialog.title,"Paste From (BMP, PNG, GIF or JPEG)"));
    id=du_dialog_id(&ui); du_dialog_close(&ui);
    deliver(id,0,file); assert(state().floating && state().selection_w==8 && state().selection_h==6);
    assert((paint_pixel(1,1)&0xffffff)==(inside&0xffffff));
    undo();
    paint_command(M_PASTEFROM); id=du_dialog_id(&ui); du_dialog_close(&ui); deliver(id,0,"/nonexistent-directory/none.bmp");
    assert(ui.dialog.kind); dialog_button(0);
    remove(file);
    puts("paint copy-to/paste-from: PASS file round trip, cancel, bad extension, missing file, clipboard untouched");
}

/* fx-gap61 G3 round 2 (AX-3): the recent file list, Custom Zoom, Show Thumbnail, View Bitmap, Print Preview and Send. */
static char sent_file[1100]; static unsigned sent_count; static int send_result;
static int host_send(void *arg,const char *file) { (void)arg; snprintf(sent_file,sizeof(sent_file),"%s",file); sent_count++; return send_result; }
static struct paint_page preview_page_value;
static int host_page(void *arg,struct paint_page *page) { (void)arg; *page=preview_page_value; return 0; }
static const struct du_menu_item *menu_item(int menu,int id)
{
    for (unsigned i=0;i<ui.menus[menu].count;i++) if (ui.menus[menu].items[i].id==id) return &ui.menus[menu].items[i];
    return NULL;
}
static void make_picture(const char *file,enum paint_format format,uint32_t colour)
{
    struct paint_image image={.w=40,.h=30,.pixels=calloc(40*30,4)}; assert(image.pixels);
    for (int i=0;i<40*30;i++) image.pixels[i]=colour;
    assert(!paint_write_image(file,format,&image)); free(image.pixels);
}
static void recent_files(const char *scratch,const char *renders)
{
    char settings[1100],names[6][1100]; snprintf(settings,sizeof(settings),"%s/recent-settings.bin",scratch);
    const char *ext[]={"a.bmp","b.png","c.gif","d.jpg","e.bmp","f.png"}; const enum paint_format fmt[]={PAINT_BMP24,PAINT_PNG,PAINT_GIF,PAINT_JPEG,PAINT_BMP24,PAINT_PNG};
    /* The labels show the end of a long path: a fixed-length tail keeps the menu frame the same in every run. */
    char folder[1100]; snprintf(folder,sizeof(folder),"%s/recent-pictures",scratch); mkdir(folder,0755);
    snprintf(folder,sizeof(folder),"%s/recent-pictures/of-the-test-folder",scratch); mkdir(folder,0755);
    for (int i=0;i<6;i++) { snprintf(names[i],sizeof(names[i]),"%s/%s",folder,ext[i]); make_picture(names[i],fmt[i],0x203040u*(unsigned)(i+1)); }
    char list[1100+16]; snprintf(list,sizeof(list),"%s.recent",settings); remove(list); remove(settings);
    paint_detach(); assert(!paint_attach(&ui)); paint_print_callback(host_print); paint_page_callback(host_page); paint_send_callback(host_send,scratch);
    assert(paint_settings_load(settings)==-ENOENT);
    /* No recent files: the File menu is the fixed part only, Exit last. */
    assert(!menu_item(0,M_RECENT1) && ui.menus[0].items[ui.menus[0].count-1].id==M_EXIT);
    for (int i=0;i<6;i++) {
        assert(!paint_open(names[i]));
        assert(menu_item(0,M_RECENT1) && !strcmp(paint_path(),names[i]));
    }
    /* Four entries, newest first (f, e, d, c); the label shows the number and the path. */
    assert(menu_item(0,M_RECENT4) && !menu_item(0,M_RECENT4+1));
    assert(!strncmp(menu_item(0,M_RECENT1)->label,"&1 ",3) && strstr(menu_item(0,M_RECENT1)->label,"f.png"));
    assert(strstr(menu_item(0,M_RECENT4)->label,"c.gif"));
    assert(ui.menus[0].items[ui.menus[0].count-1].id==M_EXIT && ui.menus[0].items[ui.menus[0].count-2].id==0);   /* a separator before Exit */
    du_menu_open(&ui,0,0); render(renders,"paint-file-menu"); du_menu_close(&ui);
    /* Reopening an entry moves it to the top. */
    paint_command(M_RECENT3); assert(!strcmp(paint_path(),names[3]) && strstr(menu_item(0,M_RECENT1)->label,"d.jpg"));
    assert(strstr(menu_item(0,M_RECENT2)->label,"f.png") && strstr(menu_item(0,M_RECENT4)->label,"c.gif") ||
           strstr(menu_item(0,M_RECENT4)->label,"e.bmp"));
    /* Unsaved changes: the question comes first; No opens the entry anyway. */
    attributes(41,31); assert(state().dirty);
    paint_command(M_RECENT2); assert(ui.dialog.kind && du_dialog_id(&ui)==500); /* D_CHANGES */
    int id=du_dialog_id(&ui); du_dialog_close(&ui); deliver(id,1,"");
    assert(!state().dirty && state().width==40);
    /* The list is saved with the settings and read again in a new session. */
    char saved[4][1100]; for (int i=0;i<4;i++) snprintf(saved[i],sizeof(saved[i]),"%s",menu_item(0,M_RECENT1+i)->label);
    paint_detach(); assert(!paint_attach(&ui)); paint_print_callback(host_print);
    assert(paint_settings_load(settings)==-ENOENT);
    for (int i=0;i<4;i++) assert(!strcmp(menu_item(0,M_RECENT1+i)->label,saved[i]));
    /* A file that cannot be opened leaves the list and is reported. */
    char gone[1100]; snprintf(gone,sizeof(gone),"%s",strchr(menu_item(0,M_RECENT1)->label,' ')+1);
    int first=-1; for (int i=0;i<6;i++) if (strstr(gone,ext[i])) first=i;
    assert(first>=0); remove(names[first]);
    paint_command(M_RECENT1); assert(ui.dialog.kind); dialog_button(0);
    assert(!strstr(menu_item(0,M_RECENT1)->label,ext[first]) && !menu_item(0,M_RECENT4));
    assert(!menu_item(0,M_RECENT4));
    /* Saving a picture adds it too. */
    char saveas[1100]; snprintf(saveas,sizeof(saveas),"%s/saved.bmp",folder);
    assert(!paint_save(saveas,PAINT_BMP24) && strstr(menu_item(0,M_RECENT1)->label,"saved.bmp"));
    for (int i=0;i<6;i++) remove(names[i]);
    remove(saveas); remove(list); remove(settings); remove(folder); snprintf(folder,sizeof(folder),"%s/recent-pictures",scratch); remove(folder);
    puts("PASS fx-gap61 Paint recent file list: four entries, order, persistence, unreadable entry, Save adds");
}
static void zoom_thumbnail_bitmap(const char *renders)
{
    paint_detach(); assert(!paint_attach(&ui)); paint_print_callback(host_print);
    attributes(600,400); paint_command(M_CLEARIMG); foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,10,10,590,390,1);
    foreground(24); stroke(T_ELLIPSE,100,100,500,300,1);
    /* Custom zoom: the five Windows 98 factors; Cancel keeps the zoom. */
    paint_command(M_ZOOM_CUSTOM); assert(ui.dialog.kind && !strcmp(ui.dialog.title,"Custom Zoom"));
    for (int i=0;i<5;i++) ui.dialog.items[3+i].value=i==2;
    render(renders,"paint-custom-zoom");
    dialog_button(1); assert(state().zoom==1);
    paint_command(M_ZOOM_CUSTOM); for (int i=0;i<5;i++) ui.dialog.items[3+i].value=i==2; dialog_button(0);
    assert(!ui.dialog.kind && state().zoom==4);
    paint_command(M_ZOOM_CUSTOM); assert(ui.dialog.items[5].value && !ui.dialog.items[3].value); dialog_button(1);   /* the current zoom is preselected */
    /* Show Thumbnail: enabled while the picture is magnified, a click centres the editor there. */
    assert(!(menu_item(2,M_THUMB)->flags&DU_ITEM_DISABLED));
    paint_command(M_THUMB); assert(menu_item(2,M_THUMB)->flags&DU_ITEM_CHECKED);
    du_menu_open(&ui,2,0); render(renders,"paint-view-menu"); du_menu_close(&ui);
    render(renders,"paint-thumbnail");
    struct paint_state s=state(); int pw=(s.view.w-8)/s.zoom;
    int bx=s.view.x+s.view.w-8-164+2+80, by=s.view.y+s.view.h-8-124+2+14+53;   /* the middle of a 160x106 thumbnail picture */
    at_click(&ui,bx,by);
    s=state(); assert(s.selection==0 && abs(s.scroll_x-(300-pw/2))<=8 && abs(s.scroll_y-(200-(s.view.h-8)/s.zoom/2))<=8);
    paint_command(M_Z1); assert(menu_item(2,M_THUMB)->flags&DU_ITEM_DISABLED);
    paint_command(M_Z4); assert(menu_item(2,M_THUMB)->flags&DU_ITEM_CHECKED);   /* still on when the zoom returns */
    paint_command(M_THUMB); paint_command(M_Z1);
    /* View Bitmap: only the picture, from the corner; a key or a click ends it; Ctrl+F toggles. */
    assert(!du_get(&ui,P_TOOL)->hidden);
    at_chord(&ui,DU_KEY_LCTRL,0x21);
    assert(du_get(&ui,P_TOOL)->hidden && du_get(&ui,P_VSCROLL)->hidden && (menu_item(2,M_VIEWBMP)->flags&DU_ITEM_CHECKED));
    render(renders,"paint-view-bitmap");
    assert((ui.canvas.pixels[(size_t)(20+10)*ui.canvas.width+10]&0xffffff)==(paint_rgb(paint_pixel(10,10))&0xffffff));
    assert((ui.canvas.pixels[(size_t)(20+200)*ui.canvas.width+300]&0xffffff)==(paint_rgb(paint_pixel(300,200))&0xffffff));
    at_tap(&ui,0x1e); assert(!du_get(&ui,P_TOOL)->hidden);
    paint_command(M_VIEWBMP); assert(du_get(&ui,P_TOOL)->hidden); at_click(&ui,200,200); assert(!du_get(&ui,P_TOOL)->hidden);
    paint_command(M_VIEWBMP); at_chord(&ui,DU_KEY_LCTRL,0x21); assert(!du_get(&ui,P_TOOL)->hidden);   /* Ctrl+F again returns */
    paint_command(M_VIEWBMP); paint_command(M_NEW); if (ui.dialog.kind) { dialog_button(1); } ui.dialog.kind=0; assert(!du_get(&ui,P_TOOL)->hidden);   /* another command ends it */
    puts("PASS fx-gap61 Paint Custom Zoom, Show Thumbnail (click scrolls), View Bitmap (keys, click, Ctrl+F)");
}
static void preview_and_send(const char *scratch,const char *renders)
{
    paint_detach(); assert(!paint_attach(&ui)); print_requests=setup_requests=0;
    /* Without a printing service or a page the preview is disabled; so is Send without a mail callback. */
    assert((menu_item(0,M_PREVIEW)->flags&DU_ITEM_DISABLED) && (menu_item(0,M_SEND)->flags&DU_ITEM_DISABLED));
    paint_command(M_PREVIEW); assert(du_get(&ui,P_PREVIEW)->hidden);
    paint_print_callback(host_print); paint_command(M_PREVIEW); assert(du_get(&ui,P_PREVIEW)->hidden);   /* a page is needed too */
    preview_page_value=(struct paint_page){612,792,0,72,72,72,72}; paint_page_callback(host_page);
    assert(!(menu_item(0,M_PREVIEW)->flags&DU_ITEM_DISABLED));
    attributes(200,100); paint_command(M_CLEARIMG); foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,0,0,199,99,1);
    paint_command(M_PREVIEW);
    assert(!du_get(&ui,P_PREVIEW)->hidden && !du_get(&ui,P_PREVIEW+2)->hidden && du_get(&ui,P_TOOL)->hidden);
    render(renders,"paint-print-preview");
    /* Letter portrait, one inch margins, a 200 x 100 picture: fitted to the printable width, from the top left margin. */
    uint32_t red=paint_rgb(paint_pixel(5,5))&0xffffff;
    assert((ui.canvas.pixels[(size_t)152*ui.canvas.width+319]&0xffffff)==red);            /* inside the picture */
    assert((ui.canvas.pixels[(size_t)230*ui.canvas.width+319]&0xffffff)==0xffffff);       /* paper below it */
    assert((ui.canvas.pixels[(size_t)70*ui.canvas.width+175]&0xffffff)==0xffffff);        /* the margin is blank paper */
    /* The preview's own buttons. */
    at_click_widget(&ui,P_PREVIEW); assert(print_requests==1 && !du_get(&ui,P_PREVIEW)->hidden);
    at_click_widget(&ui,P_PREVIEW+1); assert(setup_requests==1 && !du_get(&ui,P_PREVIEW)->hidden);
    du_focus(&ui,P_CANVAS); at_tap(&ui,0x1c); assert(print_requests==2);                    /* Enter prints (the picture area has the focus) */
    preview_page_value=(struct paint_page){792,612,1,36,36,36,36};
    ui.dirty=1; render(renders,"paint-print-preview-landscape");
    at_tap(&ui,0x01); assert(du_get(&ui,P_PREVIEW)->hidden && !du_get(&ui,P_TOOL)->hidden);   /* Esc closes */
    paint_command(M_PREVIEW); at_click_widget(&ui,P_PREVIEW+2); assert(du_get(&ui,P_PREVIEW)->hidden);   /* so does Close */
    paint_command(M_PREVIEW); paint_command(M_Z2); assert(du_get(&ui,P_PREVIEW)->hidden && state().zoom==2);   /* and any other command */
    paint_command(M_Z1);
    /* Send: an unchanged saved picture goes as it is; a changed or untitled one as a copy in the Send folder. */
    char folder[1100],file[1100],copy[1100]; snprintf(folder,sizeof(folder),"%s/outgoing",scratch); mkdir(folder,0755);
    snprintf(file,sizeof(file),"%s/send-me.png",scratch);
    paint_send_callback(host_send,folder); assert(!(menu_item(0,M_SEND)->flags&DU_ITEM_DISABLED));
    paint_command(M_SEND); assert(sent_count==1);                                          /* untitled: a copy named Untitled */
    snprintf(copy,sizeof(copy),"%s/Untitled.bmp",folder); assert(!strcmp(sent_file,copy));
    struct paint_image back={0}; assert(!paint_read_image(copy,&back) && back.w==200 && back.h==100 && (paint_rgb(back.pixels[5])&0xffffff)==red); free(back.pixels);
    assert(!paint_save(file,PAINT_PNG));
    paint_command(M_SEND); assert(sent_count==2 && !strcmp(sent_file,file));               /* unchanged: the file itself */
    foreground(24); stroke(T_RECT,50,20,60,30,1); assert(state().dirty);
    paint_command(M_SEND); assert(sent_count==3);
    snprintf(copy,sizeof(copy),"%s/send-me.png",folder); assert(!strcmp(sent_file,copy));  /* changed: a copy, the document untouched */
    assert(state().dirty && !strcmp(paint_path(),file));
    assert(!paint_read_image(copy,&back) && back.w==200 && (paint_rgb(back.pixels[25*200+55])&0xffffff)==(paint_rgb(paint_pixel(55,25))&0xffffff)); free(back.pixels);
    send_result=-ENOENT; paint_command(M_SEND); assert(ui.dialog.kind); render(renders,"paint-send-failed"); dialog_button(0); send_result=0;
    paint_send_callback(host_send,NULL); paint_command(M_SEND); assert(ui.dialog.kind && sent_count==4); dialog_button(0);   /* no folder: the dirty picture cannot be copied */
    remove(file); remove(copy); snprintf(copy,sizeof(copy),"%s/Untitled.bmp",folder); remove(copy); remove(folder);
    puts("PASS fx-gap61 Paint Print Preview (geometry, buttons, keys) and Send (saved file, copy, failure)");
}
int main(int argc,char **argv)
{
    assert(argc==3); pixels[PAINT_W*PAINT_H]=0xdeadbeefu;
    clip_init(&shared); du_clip_bind(transport,&paint_client);
    du_init(&ui,pixels,PAINT_W,PAINT_H); assert(!paint_attach(&ui));
    assert(ui.menu_count==6 && !strcmp(ui.menus[4].label,"&Colors") && ui.menus[4].items[0].id==M_COLOURS);
    paint_print_callback(host_print);paint_command(M_PAGESETUP);assert(setup_requests==1);
    struct paint_state initial_print=state();at_chord(&ui,DU_KEY_LCTRL,0x19);assert(print_requests==1);
    paint_print_callback(NULL);at_chord(&ui,DU_KEY_LCTRL,0x19);assert(print_requests==1);
    paint_print_callback(host_print);at_chord(&ui,DU_KEY_LCTRL,0x19);assert(print_requests==2);
    assert(state().width==initial_print.width && state().height==initial_print.height && state().dirty==initial_print.dirty);
    stroke_continuity();
    render(argv[2],"paint-initial"); tools(); render(argv[2],"paint-tools");
    selection_and_text(); render(argv[2],"paint-zoom-grid"); codecs(argv[1]); files(argv[1]);
    paint_command(M_Z1); attributes(200,150); paint_command(M_CLEARIMG);
    foreground(2); at_click_widget(&ui,P_TOOL+T_RECT); opt(1,51); stroke(T_RECT,20,20,80,60,1);
    foreground(24); stroke(T_ELLIPSE,100,10,178,70,1);
    paint_command(M_FONT); du_set_text(&ui.dialog.items[4],"1"); ui.dialog.items[5].value=0; dialog_button(0);
    foreground(0); at_click_widget(&ui,P_TOOL+T_TEXT); image_click(20,80,1);
    at_key(&ui,DU_KEY_LSHIFT,1); at_tap(&ui,0x2e); at_key(&ui,DU_KEY_LSHIFT,0);
    const unsigned keys[]={0x17,0x16,0x25,0x19,0x1e,0x17,0x31,0x14};
    for(unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);i++) { if(i==3) at_chord(&ui,DU_KEY_LSHIFT,(int)keys[i]); else at_tap(&ui,(int)keys[i]); }
    image_click(190,140,1); foreground(9); stroke(T_PENCIL,10,134,190,134,1); at_click_widget(&ui,P_TOOL+T_TEXT); render(argv[2],"paint-legacy-scene");
    /* Both growing and shrinking preserve the image/history and guards. */
    struct paint_state before=state(); uint32_t p=paint_pixel(20,20);
    uint32_t *large=calloc(800*600+1,4); assert(large); large[800*600]=0xdeadbeef;
    du_resize(&ui,large,800,600); du_render(&ui); assert(large[800*600]==0xdeadbeef && paint_pixel(20,20)==p && state().can_undo==before.can_undo);
    render(argv[2],"paint-resized"); du_resize(&ui,pixels,PAINT_W,PAINT_H); free(large);
    paint_command(M_HELP); render(argv[2],"paint-help"); dialog_button(0);
    paint_command(M_ABOUT); render(argv[2],"paint-about"); dialog_button(0);
    cursors(argv[2]); footprint_matches_stamp(); freeform_and_text(argv[2]); g27(argv[1]); wallpaper_tests(argv[1]); copy_to_paste_from_dialogs(argv[1]);
    settings_and_quality(argv[1],argv[2]); shared_clipboard(); copy_to_paste_from(argv[1]);
    recent_files(argv[1],argv[2]); zoom_thumbnail_bitmap(argv[2]); preview_and_send(argv[1],argv[2]);
    paint_detach(); assert(!ui.count); du_clip_bind(NULL,NULL); clip_destroy(&shared); puts("paint: PASS"); return 0;
}
