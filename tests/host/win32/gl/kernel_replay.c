/* Quake-like ordered lightmap/HUD passes, real GL/provider/wire/fake Savage.
 * SPDX-License-Identifier: MIT */
#include "../../../../sdk/win32/opengl32/backend.h"
#include "../../../../sdk/win32/opengl32/minimum.h"
#include "../gdi32/support.h"
#include "aliases.h"
#include <w32/opengl32.h>
#include <ciuki/abi.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
void gl_hardware_native(int);
void gl_kernel_setup(int);
void gl_kernel_teardown(void);
void gl_kernel_revoke(void);
void gl_kernel_process_exit(void);
extern void gl_kernel_query_refuse(unsigned,int) __attribute__((weak));
extern void gl_kernel_open_refuse(int,int) __attribute__((weak));
unsigned gl_kernel_draws(void);
unsigned gl_kernel_copies(void);
unsigned gl_kernel_writes(void);
unsigned gl_kernel_presents(void);
const uint32_t *gl_kernel_pixels(void);
extern const struct gl_hw_driver *w32_gdi_render3d_native(unsigned);
struct gl_context *gl_current(void);
static unsigned replay_width=64,replay_height=64;
static unsigned replay_stencil;
static HDC make_kernel_context(HGLRC *rc) {
  HDC dc=CreateCompatibleDC(0);
  BITMAPINFO bi={.bmiHeader={.biSize=40,.biWidth=replay_width,.biHeight=-(int)replay_height,.biPlanes=1,.biBitCount=32}};
  void *bits=0;
  HBITMAP bitmap=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,0,0);
  assert(bitmap && SelectObject(dc,bitmap));
  PIXELFORMATDESCRIPTOR f={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_BITMAP|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
    .cColorBits=32,.cDepthBits=16,.cStencilBits=replay_stencil};
  int pf=replay_stencil ? 7 : ChoosePixelFormat(dc,&f); assert(pf && SetPixelFormat(dc,pf,&f));
  *rc=wglCreateContext(dc); assert(*rc && wglMakeCurrent(dc,*rc));
  /* GDI retains the selected bitmap; teardown restores and deletes it. */
  return dc;
}
static void triangle_kernel(unsigned color) {
  glColor4ub((color>>16)&255,(color>>8)&255,color&255,color>>24);
  const GLfloat positions[]={-.75f,-.75f,0,.75f,-.75f,0,-.75f,.75f,0};
  const GLushort indices[]={0,1,2};
  glTexCoord2f(.375f,.375f);
  glEnableClientState(GL_VERTEX_ARRAY);glVertexPointer(3,GL_FLOAT,0,positions);
  glDrawElements(GL_TRIANGLES,3,GL_UNSIGNED_SHORT,indices);glDisableClientState(GL_VERTEX_ARRAY);
}
static void replay(uint32_t *pixels,int hardware) {
  HGLRC rc; HDC dc=make_kernel_context(&rc);
  glViewport(0,0,replay_width,replay_height); glClearColor(.1f,.2f,.3f,1); glClearDepth(1);
  glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
  unsigned char texels[16]={160,200,240,255,240,80,120,255,40,160,80,255,200,120,40,255};
  for (unsigned u=0;u<2;u++) {
    glActiveTextureARB(GL_TEXTURE0_ARB+u); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D,11+u);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,texels);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB+u,.375f,.375f);
  }
  glActiveTextureARB(GL_TEXTURE0_ARB);
  unsigned capture=0;
  for (unsigned i=0;i<(replay_width==64 ? 12u : 4u);i++) triangle_kernel(0xff806040u);
  glReadPixels(0,0,replay_width,replay_height,GL_RGBA,GL_UNSIGNED_BYTE,pixels+replay_width*replay_height*capture++);
  glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER,.1f); triangle_kernel(0x8080c040u);
  glReadPixels(0,0,replay_width,replay_height,GL_RGBA,GL_UNSIGNED_BYTE,pixels+replay_width*replay_height*capture++);
  /* DST_COLOR and polygon offset deliberately exercise whole-draw fallback. */
  glBlendFunc(GL_DST_COLOR,GL_ZERO); triangle_kernel(0xff80ffffu);
  glReadPixels(0,0,replay_width,replay_height,GL_RGBA,GL_UNSIGNED_BYTE,pixels+replay_width*replay_height*capture++);
  glDisable(GL_BLEND); glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1,1); triangle_kernel(0xff4080c0u);
  glReadPixels(0,0,replay_width,replay_height,GL_RGBA,GL_UNSIGNED_BYTE,pixels+replay_width*replay_height*capture++);
  glDisable(GL_POLYGON_OFFSET_FILL);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
  triangle_kernel(0xff804020u);
  glFinish(); glReadPixels(0,0,replay_width,replay_height,GL_RGBA,GL_UNSIGNED_BYTE,pixels+replay_width*replay_height*capture++);
  assert(capture==5);
  assert(glGetError()==GL_NO_ERROR);
  if (hardware) assert(gl_kernel_draws()>0);
  HBITMAP bitmap=GetCurrentObject(dc,OBJ_BITMAP);
  assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
  assert(DeleteDC(dc) && DeleteObject(bitmap));
}
static void decoded_texture_replay(const struct gl_hw_driver *d) {
  struct gl_hw_format f={64,64,16,0,0};
  unsigned pixels[16],output[4096]; uint16_t depth[4096];
  for (unsigned i=0;i<16;i++) pixels[i]=0x00ff0000;
  for (unsigned format=0;format<2;format++) {
    unsigned id,handle; assert(!d->open(0,&f,&id));
    struct sw_texture t={.wrap_s=GL_REPEAT,.wrap_t=GL_REPEAT,.min=GL_NEAREST,.mag=GL_NEAREST};
    t.image[0]=(struct sw_image){.w=4,.h=4,.pixels=pixels,.internal=format ? 0x83f1 : 0x83f0};
    assert(!d->texture(id,&t,&handle));
    struct gl_hw_command g={.state={.width=64,.height=64,.color=output,.depth=depth,
      .color_mask=~0u,.depth_test=1,.depth_write=1,.depth_func=GL_LESS,
      .alpha_test=1,.alpha_func=GL_GEQUAL,.alpha_ref=128},.count=3,
      .clear_mask=GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT,.clear_color=0xff0000ff,.clear_depth=65535};
    g.texture[0]=handle; g.state.unit[0]=(struct sw_unit){.enabled=1,.mode=GL_REPLACE,.texture=&t};
    for (unsigned i=0;i<3;i++) g.vertices[i]=(struct sw_vertex){.x=i==1 ? 1024 : 0,
      .y=i==2 ? 1024 : 0,.z=1000,.qw={1048576,1048576},.uv={{32768,32768}},.color={255,255,255,128}};
    int submitted=d->submit(id,&g),finished=submitted ? 0 : d->finish(id);
    int read=(submitted || finished) ? 0 : d->read(id,&g.state);
    if (submitted || finished || read) fprintf(stderr,"decoded texture format=%u submit=%d finish=%d read=%d\n",format,submitted,finished,read);
    assert(!submitted && !finished && !read);
    unsigned at=56*64+8;
    assert(output[at]==(format ? 0xff0000ffu : 0x80ff0000u));
    assert(depth[at]==(format ? 65535 : 1000));
    d->free_texture(id,handle); d->close(id);
  }
  puts("PASS decoded S3TC RGB/RGBA wire upload: opaque RGB alpha, RGB REPLACE preserves vertex alpha, sampled-alpha rejection and depth");
}
static void pixel_work_replay(void) {
  extern void gl_kernel_work_reset(void),gl_kernel_work_check(unsigned,unsigned);
  HGLRC rc; HDC dc=make_kernel_context(&rc);
  glViewport(0,0,replay_width,replay_height);
  glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); glFinish();
  assert(gl_hw_active(gl_current()));
  gl_kernel_work_reset(); unsigned before=gl_kernel_draws();
  for (unsigned i=0;i<5;i++) {
    glBegin(GL_TRIANGLES);
    glVertex2f(-1,-1); glVertex2f(1,-1); glVertex2f(-1,1);
    glEnd();
  }
  glFinish();
  gl_kernel_work_check(replay_width,replay_height);
  assert(gl_kernel_draws()==before+5 && gl_hw_active(gl_current()));
  /* The same HGLRC must continue submitting after the formerly refused merge. */
  triangle_kernel(0xffffffffu); glFinish();
  assert(gl_kernel_draws()==before+6 && gl_hw_active(gl_current()));
  assert(glGetError()==GL_NO_ERROR);
  HBITMAP bitmap=GetCurrentObject(dc,OBJ_BITMAP);
  assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
  assert(DeleteDC(dc) && DeleteObject(bitmap));
  replay_stencil=8; dc=make_kernel_context(&rc);
  PIXELFORMATDESCRIPTOR format;
  assert(DescribePixelFormat(dc,GetPixelFormat(dc),sizeof(format),&format));
  assert(format.cDepthBits==16 && format.cStencilBits==8 && !glIsEnabled(GL_STENCIL_TEST));
  assert(!gl_hw_active(gl_current()));
  before=gl_kernel_draws();
  glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); triangle_kernel(0xffffffffu); glFinish();
  assert(gl_kernel_draws()==before && !gl_hw_active(gl_current()));
  bitmap=GetCurrentObject(dc,OBJ_BITMAP);
  assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
  assert(DeleteDC(dc) && DeleteObject(bitmap)); replay_stencil=0;
  puts("PASS production D16/S8 with stencil disabled: provider stays closed, clear/draw remain software");
}
/* Q3 GLW_ChoosePFD's relevant strict filters and ordered preference.
 * Its first attempt needs stencil; GLW_InitDriver retries with stencil zero.
 * The fixture owns this independent implementation; no game source/assets. */
int gl_quake3_enumerate_format(HDC dc,unsigned stencil) {
  PIXELFORMATDESCRIPTOR best={0}; int chosen=0;
  int count=DescribePixelFormat(dc,1,0,0);
  for (int n=1;n<=count;n++) {
    PIXELFORMATDESCRIPTOR p; assert(DescribePixelFormat(dc,n,40,&p)==count);
    if ((p.dwFlags&PFD_GENERIC_FORMAT) || p.iPixelType!=PFD_TYPE_RGBA ||
        !(p.dwFlags&PFD_SUPPORT_OPENGL) || !(p.dwFlags&PFD_DOUBLEBUFFER) ||
        p.cDepthBits<15 || (stencil && p.cStencilBits<4)) continue;
    if (!chosen || (best.cColorBits!=32 && (p.cColorBits==32 || p.cColorBits>best.cColorBits)) ||
        (best.cDepthBits!=24 && (p.cDepthBits==24 || p.cDepthBits>best.cDepthBits)) ||
        (best.cStencilBits!=stencil && (p.cStencilBits==stencil || (stencil && p.cStencilBits>best.cStencilBits)))) {
      chosen=n; best=p;
    }
  }
  return chosen;
}
static void default_formats(int qualified) {
  unsigned pixels[32*32]={0}; struct w32_dib dib=test_dib(pixels,32,32,32,0,1);
  HDC dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0); assert(dc);
  unsigned writes=gl_kernel_writes();
  PIXELFORMATDESCRIPTOR request={.nSize=40,.nVersion=1,
    .dwFlags=PFD_DOUBLEBUFFER|PFD_SUPPORT_OPENGL|PFD_DRAW_TO_WINDOW,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
  int expected=qualified==2 ? 9 : qualified ? 1 : 9;
  assert(ChoosePixelFormat(dc,&request)==expected);
  request.dwFlags|=PFD_GENERIC_FORMAT|0x1000u; /* ignored input description bits */
  assert(ChoosePixelFormat(dc,&request)==expected);
  request.dwFlags&=~(PFD_GENERIC_FORMAT|0x1000u);
  request.cColorBits=16;
  assert(ChoosePixelFormat(dc,&request)==(qualified==2 ? 2 : qualified ? 1 : 10));
  /* fx-q3lease3: 16-bit colour with a 24-bit depth and no stencil. The
   * Savage (Mesa savage_xmesa.c savageInitScreen) offers depth 16 at cpp=2
   * and depth 24 only at cpp=4; the kernel QUERY refuses RGB565+D24S8, so
   * that format is described PFD_GENERIC_FORMAT and the closest accelerated
   * one, RGB565/D16 (index 2), is chosen, as Windows' ChoosePixelFormat
   * returns the closest match instead of failing an exact request. */
  request.cStencilBits=0;
  assert(ChoosePixelFormat(dc,&request)==(qualified==2 ? 2 : qualified ? 1 : 6));
  request.cStencilBits=8;
  /* fx-intelops round 6 (R5-2): the single-buffered 32/24/8 format 15 is
   * the exact match where it is accelerated (or nothing is); a driver that
   * accelerates only D16 keeps the accelerated single-buffered format 3. */
  request.cColorBits=32; request.dwFlags&=~PFD_DOUBLEBUFFER;
  int single=qualified==1 ? 3 : 15;
  assert(ChoosePixelFormat(dc,&request)==single);
  request.dwFlags|=PFD_SUPPORT_GDI; assert(!ChoosePixelFormat(dc,&request)); request.dwFlags&=~PFD_SUPPORT_GDI;
  request.dwFlags|=PFD_STEREO; assert(!ChoosePixelFormat(dc,&request)); request.dwFlags|=0x80000000u;
  assert(ChoosePixelFormat(dc,&request)==single);
  for (int n=1;n<=16;n++) {
    PIXELFORMATDESCRIPTOR p; assert(DescribePixelFormat(dc,n,40,&p)==16);
    int m=n>10 ? n-6 : n; /* 11-16: the single-buffered twins of 5-10 */
    int generic=qualified && !(m==1 || m==3 || (qualified==2 && (m==2 || m==4 || m==5 || m==9)));
    assert(!!(p.dwFlags&PFD_GENERIC_FORMAT)==generic);
  }
  assert(gl_kernel_writes()==writes);
  assert(DeleteDC(dc));
  printf("PASS default pixel formats qualification=%d: class before precision, 16/32 colour, explicit sixteen indices, ignored generic input, buffering/stereo/GDI rules, zero writes\n",qualified);
}
/* fx-hlplay-gl round 2 (lead decision 4): the colour depth of the
 * full-screen mode the process set (USER's w32_user_display_mode); 0 means
 * no such mode, the answer every other case of this binary gets. */
static unsigned replay_mode_bpp;
BOOL W32API w32_user_display_mode(DWORD *v) {
  if (!replay_mode_bpp) return 0;
  v[0]=640; v[1]=480; v[2]=replay_mode_bpp; return 1;
}
/* In a full-screen mode only that depth's driver formats are offered
 * accelerated, as a Windows 98 ICD enumerates them; the others are described
 * PFD_GENERIC_FORMAT and rank after them. ChoosePixelFormat (Half-Life's
 * hw.dll 24/32 request) and an enumerating game (Quake III GLW_ChoosePFD,
 * which skips generic formats) both stay at the mode's depth. The old
 * driver-wide set offered XRGB8888 in a 16 bpp mode (a second mode switch). */
static void mode_formats(HDC dc) {
  PIXELFORMATDESCRIPTOR hl={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
    .iPixelType=PFD_TYPE_RGBA,.cColorBits=24,.cDepthBits=32};
  for (unsigned bpp=16;bpp<=32;bpp+=16) {
    replay_mode_bpp=bpp;
    for (int n=1;n<=16;n++) {
      PIXELFORMATDESCRIPTOR p; assert(DescribePixelFormat(dc,n,40,&p)==16);
      int m=n>10 ? n-6 : n;
      int offered=bpp==16 ? (m==2 || m==4) : (m==1 || m==3 || m==5 || m==9);
      assert(!!(p.dwFlags&PFD_GENERIC_FORMAT)==!offered);
    }
    PIXELFORMATDESCRIPTOR got; int n=ChoosePixelFormat(dc,&hl);
    assert(n && DescribePixelFormat(dc,n,40,&got) && got.cColorBits==bpp && !(got.dwFlags&PFD_GENERIC_FORMAT));
    /* q3gl16: a 16 bpp mode's hardware visual is RGB565 Z16 (Mesa savage/mga/r128/i810). */
    assert(n==(bpp==16 ? 2 : 5) && got.cDepthBits==(bpp==16 ? 16 : 24));
    int q3=gl_quake3_enumerate_format(dc,8);
    if (!q3) q3=gl_quake3_enumerate_format(dc,0); /* GLW_InitDriver's retry without stencil */
    assert(q3==(bpp==16 ? 2 : 9));
  }
  replay_mode_bpp=0;
  assert(gl_quake3_enumerate_format(dc,8)==9 && ChoosePixelFormat(dc,&hl)==5);
  puts("PASS fx-hlplay-gl formats follow the full-screen mode: 16 bpp offers RGB565 only (HL 24/32 -> RGB565 Z16, Q3 enumeration -> 2), 32 bpp XRGB8888, no mode: driver set unchanged");
}
static void optional_formats_replay(void) {
  static unsigned pixels[64*64]; uint32_t z[64*64]; uint8_t stencil[64*64];
  struct w32_dib dib=test_dib(pixels,64,64,32,0,1);
  HDC dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0); assert(dc);
  default_formats(2);
  assert(gl_quake3_enumerate_format(dc,8)==9);
  mode_formats(dc);
  assert(!w32_gdi_render3d_native(2u)); /* retired pre-SIMD sw_state layout */
  const struct gl_hw_driver *d=w32_gdi_render3d_native(GL_HW_VERSION);
  struct gl_hw_format f={64,64,24,8,0}; struct gl_hw_caps caps; unsigned id;
  assert(d->query(0,&f,&caps) && !d->open(0,&f,&id));
  struct gl_hw_command q={.state={.width=64,.height=64,.color=pixels,.depth24=z,.stencil=stencil,
    .color_mask=~0u,.depth_write=1,.stencil_write_mask=255},
    .clear_mask=GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT,
    .clear_color=0xff123456,.clear_depth=0x123457,.clear_stencil=0xa5};
  for (unsigned i=0;i<64*64;i++) { pixels[i]=0; z[i]=17; stencil[i]=9; }
  assert(!d->load(id,&q.state) && !d->submit(id,&q) && !d->finish(id) && !d->read(id,&q.state));
  assert(z[0]==0x123457 && stencil[0]==0xa5 && pixels[0]==0xff123456);
  q.clear_mask=GL_STENCIL_BUFFER_BIT; q.clear_stencil=0x5a; q.state.stencil_write_mask=0x0f;
  assert(!d->submit(id,&q) && !d->finish(id) && !d->read(id,&q.state));
  assert(z[0]==0x123457 && stencil[0]==0xaa);
  q.clear_mask=GL_DEPTH_BUFFER_BIT; q.clear_depth=0xabcdef;
  assert(!d->submit(id,&q) && !d->finish(id) && !d->read(id,&q.state));
  assert(z[0]==0xabcdef && stencil[0]==0xaa);
  d->close(id);
  uint16_t z16[64*64]={0}; f=(struct gl_hw_format){64,64,16,0,1};
  assert(d->query(0,&f,&caps) && !d->open(0,&f,&id));
  q=(struct gl_hw_command){.state={.width=64,.height=64,.color=pixels,.depth=z16,
    .rgb565=1,.color_mask=~0u,.depth_write=1},.clear_mask=GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT,
    .clear_color=0xff123456,.clear_depth=65535};
  assert(!d->load(id,&q.state) && !d->submit(id,&q) && !d->finish(id) && !d->read(id,&q.state));
  assert(pixels[0]==0xff103452 && z16[0]==65535);
  d->close(id); assert(DeleteDC(dc));
  puts("PASS copied provider D24/S8 exact packed load/read, separate masked clears preserve other attachment, RGB565 deterministic conversion");
}
void gl_kernel_replay(void) {
  uint32_t golden[4096*5],actual[4096*5];
  gl_hardware_native(1);
  gl_kernel_setup(0); default_formats(0); replay(golden,0); assert(!gl_kernel_writes()); gl_kernel_teardown();
  gl_kernel_setup(1); default_formats(1); replay(actual,1);
  unsigned different=0;
  for (unsigned i=0;i<4096*5;i++) for (unsigned c=0;c<4;c++) {
    int d=(int)(actual[i]>>(c*8)&255)-(int)(golden[i]>>(c*8)&255);
    assert(d>=-2 && d<=2); different+=d!=0;
  }
  printf("PASS real GL/GDI/copied wire/validator/fake Savage replay: %u channel differences <=2; %u GPU triangles\n",different,gl_kernel_draws());
  const struct gl_hw_driver *d=w32_gdi_render3d_native(GL_HW_VERSION);
  struct gl_hw_format f={64,64,16,0,0}; struct gl_hw_caps caps; unsigned id;
  assert(d->query(0,&f,&caps) && caps.texture_units==2 && caps.max_vertices==3 && caps.max_pixel_work==4096);
  if (gl_kernel_query_refuse) {
    const int errors[]={-EBUSY,-EAGAIN,-ETIMEDOUT};
    for (unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++) {
      assert(d->query(0,&f,&caps));
      gl_kernel_query_refuse(1,errors[i]); id=0;
      assert(d->open(0,&f,&id)==(errors[i]==-ETIMEDOUT ? -EAGAIN : errors[i]) && !id);
      assert(!d->open(0,&f,&id) && id); d->close(id);
    }
    puts("PASS fx-cxrevdisp provider: successful initial QUERY followed by EBUSY/EAGAIN/ETIMEDOUT on OPEN's actual QUERY, then successful retry");
  }
  if (gl_kernel_open_refuse) {
    for (unsigned close_busy=0;close_busy<2;close_busy++) {
      gl_kernel_open_refuse(-EBUSY,close_busy ? -EBUSY : 0); id=0;
      assert(d->open(0,&f,&id)==(close_busy ? -EIO : -EBUSY) && !id);
      gl_kernel_open_refuse(0,0);
      gl_kernel_process_exit();   /* reap the context whose CLOSE was refused */
      assert(!d->open(0,&f,&id) && id); d->close(id);
    }
    puts("PASS fx-cxrevdisp provider cleanup: RESOURCE contention is retryable after successful CLOSE only; refused cleanup is terminal");
  }
  f.depth_bits=24; assert(!d->query(0,&f,&caps)); f.depth_bits=16;
  f.stencil_bits=8; assert(!d->query(0,&f,&caps)); f.stencil_bits=0;
  f.width=65; assert(!d->query(0,&f,&caps)); f.width=64;
  assert(!d->open(0,&f,&id));
  struct gl_hw_command q={.state={.width=64,.height=64,.color_mask=~0u},.clear_mask=GL_COLOR_BUFFER_BIT,.clear_color=0xff123456};
  assert(!d->submit(id,&q) && !d->finish(id));
  assert(d->present(id,1234,42,64,64,32,256)==1);
  assert(gl_kernel_copies()==1 && gl_kernel_presents()==1 && gl_kernel_pixels()[0]==0xff123456);
  {   /* fx-glwindow: the same completed copy swapped into a window region,
       * box by box, never outside it; another process's drawable refuses. */
    extern void gl_kernel_window(unsigned,int), gl_kernel_window_fill(uint32_t);
    extern uint32_t gl_kernel_window_pixel(unsigned,unsigned);
    gl_kernel_window_fill(0x777777); gl_kernel_window(5,16);
    unsigned out[4]={0,0,0,0};
    assert(d->present_window && d->present_window(id,5,42,64,64,out)==1 && out[1]==1 && out[2]==64 && out[3]==64);
    assert(gl_kernel_window_pixel(16,0)==0x123456 && gl_kernel_window_pixel(55,63)==0x123456 &&
        gl_kernel_window_pixel(56,0)==0x777777 && gl_kernel_window_pixel(15,0)==0x777777);
    assert(d->present_window(id,6,42,64,64,out)<0);
    assert(!d->present_window(id,5,41,64,64,out));       /* another generation: not this context's */
    gl_kernel_window(0,0);
  }
  gl_kernel_revoke(); assert(d->present(id,1234,42,64,64,32,256)<0 && gl_kernel_presents()==1);
  decoded_texture_replay(d);
  assert(!d->submit(id,&q)); gl_kernel_process_exit();
  assert(d->finish(id)<0); d->close(id); gl_kernel_teardown();
  gl_hardware_native(0);
  puts("PASS format/mode refusal, completed GPU linear copy, revoked lease and process death mid-frame; zero retained allocations");
  static uint32_t full_golden[640*480*5],full_actual[640*480*5];
  replay_width=640; replay_height=480; gl_hardware_native(1);
  gl_kernel_setup(0); replay(full_golden,0); assert(!gl_kernel_writes()); gl_kernel_teardown();
  gl_kernel_setup(2); unsigned before=gl_kernel_draws(); replay(full_actual,1);
  assert(gl_kernel_draws()>before);
  for (unsigned i=0;i<640*480*5;i++) for (unsigned c=0;c<4;c++) {
    int delta=(int)(full_actual[i]>>(c*8)&255)-(int)(full_golden[i]>>(c*8)&255);
    assert(delta>=-2 && delta<=2);
  }
  struct gl_hw_format full_format={640,480,16,0,0};
  assert(d->query(0,&full_format,&caps) && caps.max_pixel_work==4*640*480);
  pixel_work_replay();
  optional_formats_replay();
  gl_kernel_teardown(); gl_hardware_native(0); replay_width=replay_height=64;
  puts("PASS 640x480 real GL/GDI/copied-wire/fake Savage: full-size boot qualification, lightmap/depth/blend/HUD replay equals software golden within two levels; unqualified zero writes");
}
