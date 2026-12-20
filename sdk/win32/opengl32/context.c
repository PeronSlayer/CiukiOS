/* Serialized WGL contexts; the current mapping is per thread. TinyGL globals
 * are selected only inside the common lock. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "internal.h"
#include "fast.h"
#include "mesa.h"
static struct gl_context *contexts[16];
static unsigned serial, owner, depth;
static volatile uint32_t mutex;
/* A successful takeover never repairs the dead owner's partial update.
 * Keep this generation even after the exit thread releases the lock. */
static uint32_t abandonment_generation;
static unsigned tid(void) {
#ifdef W32_HOST_MODEL
  const struct w32_services *s = w32_get_services();
  return s->thread_id(s->opaque);
#else
  /* fx-glfast: TEB.ClientId.UniqueThread, the value the thread_id service
   * returns (sdk/win32/services/ciuki.c tid), without the two calls into
   * ntdll that each GL call paid for it. */
  return *(const uint32_t __seg_fs *)0x24u;
#endif
}
/* fx-glfast (fast.h): the fast-call records, one per thread that was ever
 * armed, and the one that is armed. `armed`, the records' tables and their
 * owner words change only under the lock. */
#ifdef W32_HOST_MODEL
_Thread_local uintptr_t gl_fast_thread;
#else
#include <w32/ntdll.h>
_Static_assert(offsetof(struct w32_teb, glTable) == GL_FAST_TEB_TABLE, "fast.h: TEB.glTable");
_Static_assert(offsetof(struct w32_teb, ClientId.UniqueThread) == GL_FAST_TEB_THREAD, "fast.h: TEB thread id");
#endif
_Static_assert(!(GL_FAST_RECORDS & (GL_FAST_RECORDS - 1)), "fast.h masks the token");
struct gl_fast gl_fast_records[GL_FAST_RECORDS];
static struct gl_fast *armed;
/* fx-hlfps3 (fast.h gl_fast_mark): set at DLL_PROCESS_ATTACH, before any GL
 * call of the process; zero (the locked exchanges) until then. */
uint32_t gl_fast_uniprocessor;
void gl_fast_wake(struct gl_fast *f) {
  const struct w32_services *s = w32_get_services();
  s->wake_word(s->opaque, &f->inside);
}
/* Round 2 (F4): a fault that the program's own handler unwound out of a
 * fast call left "inside" set. On the base commit the same fault left the
 * lock held by the faulting thread, which went on at full speed (the lock
 * recurses) while every other thread waited for good. Here the owner, back
 * at an entry point whose frame is at or above the lost call's, takes its
 * mark back: it is not inside Mesa, so a waiting revoker may go on, and the
 * thread locks and arms again like any other. The context is as half
 * updated as a dead lock owner's: the next lock holder counts it as an
 * abandonment (no census at exit) and writes the record. Called without the
 * lock, by the record's owner only. */
static volatile uint32_t unwound_pending;
static uint32_t unwound_total;
void gl_fast_unwound(struct gl_fast *f) {
  f->nested = 0;
  (void)__atomic_fetch_add(&unwound_pending, 1, __ATOMIC_SEQ_CST);
  (void)__atomic_exchange_n(&f->inside, 0, __ATOMIC_SEQ_CST);
  gl_fast_wake(f);
}
/* One line at the 1st, 2nd, 4th, 8th... unwound call of the process: at
 * most 32 lines however often a program faults inside GL. The text and its
 * one key are what scripts/gen_log_schema.py declares for the log filter. */
static void unwound_record(uint32_t total) {
  char line[48];
  unsigned at = 0;
  for (const char *t = "[gl] fast-call unwound count="; *t; t++)
    line[at++] = *t;
  char digits[10];
  unsigned count = 0;
  do {
    digits[count++] = (char)('0' + total % 10u);
    total /= 10u;
  } while (total);
  while (count)
    line[at++] = digits[--count];
  line[at++] = '\n';
  line[at] = 0;
  gl_debug_write(line, at);
}
static void unwound_note(void) {
  uint32_t n = __atomic_exchange_n(&unwound_pending, 0, __ATOMIC_SEQ_CST);
  if (!n)
    return;
  if (!++abandonment_generation)
    abandonment_generation = 1;
  uint32_t before = unwound_total;
  unwound_total += n;
  if (unwound_total < before)
    unwound_total = 0xffffffffu;
  /* A power of two lies in (before, total]. */
  uint32_t top = unwound_total;
  while (top & (top - 1))
    top &= top - 1;
  if (top > before)
    unwound_record(unwound_total);
}
/* The caller holds the lock (depth 1). No other thread may be inside Mesa
 * while it does: the armed thread loses its table and, when it is inside a
 * call, is waited for. keep: the caller touches neither Mesa nor the
 * current-context mapping, so its own armed state survives. */
static void gl_fast_revoke(int keep) {
  struct gl_fast *mine = gl_fast_mine(), *f = armed;
  if (__atomic_load_n(&unwound_pending, __ATOMIC_RELAXED))
    unwound_note();
  /* A token that names no record of this thread (an earlier load of this
   * DLL wrote it) is dropped; gl_fast_mine never trusted it. */
  if (!mine && GL_FAST_TOKEN())
    GL_FAST_SET(0);
  if (keep && f && f == mine)
    return;
  if (!f)
    return;
  armed = 0;
  (void)__atomic_exchange_n(&f->table, 0, __ATOMIC_SEQ_CST);
  if (f == mine)
    return; /* this thread is not inside a fast call: it is here */
  while (__atomic_load_n(&f->inside, __ATOMIC_SEQ_CST)) {
    /* fx-exitq3b: ExitProcess terminated the armed thread inside its
     * call. Its context is half updated, like a dead lock owner's. */
    if (w32_exit_takeover()) {
      if (!++abandonment_generation)
        abandonment_generation = 1;
      break;
    }
    const struct w32_services *s = w32_get_services();
    s->wait_word(s->opaque, &f->inside, 1);
  }
}
/* The calling thread's record, taking a free one the first time (lock
 * held). A record stays its thread's until CiukiGlThreadExit: no other
 * thread is ever given a record whose owner may still hold its token. A
 * thread that ended without that call leaves its record taken; a later
 * thread with the same id finds it again. NULL: all taken (the thread
 * stays on the locked path). */
static struct gl_fast *fast_hold(void) {
  struct gl_fast *f = gl_fast_mine();
  if (f)
    return f;
  const uintptr_t self = GL_FAST_SELF();
  struct gl_fast *spare = 0;
  for (unsigned i = 0; i < GL_FAST_RECORDS && !f; i++) {
    uintptr_t holder = __atomic_load_n(&gl_fast_records[i].owner, __ATOMIC_RELAXED);
    if (holder == self)
      f = &gl_fast_records[i];
    else if (!holder && !spare)
      spare = &gl_fast_records[i];
  }
  if (!f)
    f = spare;
  /* "inside" set in a record nobody is armed on: its thread was terminated
   * inside a call (the exit takeover got past it). Not reused. */
  if (!f || __atomic_load_n(&f->inside, __ATOMIC_ACQUIRE))
    return 0;
  f->nested = 0;
  f->frame = 0;
  __atomic_store_n(&f->owner, self, __ATOMIC_RELEASE);
  GL_FAST_SET((uintptr_t)(f - gl_fast_records) + 1);
  return f;
}
/* CiukiGlThreadExit, under the lock (which revoked the caller). */
static void fast_release(void) {
  struct gl_fast *f = gl_fast_mine();
  GL_FAST_SET(0);
  if (f && !__atomic_load_n(&f->inside, __ATOMIC_ACQUIRE))
    __atomic_store_n(&f->owner, 0, __ATOMIC_RELEASE);
}
void gl_fast_arm(struct gl_context *c, unsigned index, void *entry) {
  unsigned t = tid();
  /* Only the outermost locked call of the context's own thread arms: a
   * bridge function that issues GL calls of its own (fonts, list replay)
   * may change Mesa's current context after them. */
  if (!c || !entry || depth != 1 || __atomic_load_n(&owner, __ATOMIC_ACQUIRE) != t ||
      c->tid != t || !c->mesa_private || c->capability)
    return;
  /* Round 2 (F2): NULL when the module boundary is not on C's module. */
  void **entries = gl_mesa_fast_entries(c);
  struct gl_fast *f = entries ? fast_hold() : 0;
  if (!f)
    return;
  entries[index] = entry;
  __atomic_store_n(&f->table, (void *const *)entries, __ATOMIC_SEQ_CST);
  armed = f;
}
/* fx-q3mesa: the lock word is 0 free, 1 held, 2 held with possible waiters
 * (Drepper, "Futexes Are Tricky", 2011, mutex3). An uncontended unlock no
 * longer issues the W32_WORD wake: Quake III makes thousands of GL calls a
 * frame and each one ended in an int 0x80 wake with nobody waiting. A
 * waiter publishes 2 before it sleeps on that value, so the unlock that
 * replaces 2 by 0 is the one that must wake. */
static void lock(int keep) {
  /* fx-glfast: a locked call made from inside this thread's own fast call
   * (a Mesa callback into the bridge). The thread is the only one inside
   * Mesa and every other locker waits for it in gl_fast_revoke, so it must
   * not wait for the lock word; as before, such a call nests. */
  struct gl_fast *mine = gl_fast_mine();
  if (mine && mine->inside) {
    /* Round 2 (F4): below the fast call's frame this is a call from inside
     * it; at or above it, that call was unwound (gl_fast_unwound). */
    if ((uintptr_t)__builtin_frame_address(0) < mine->frame) {
      mine->nested++;
      return;
    }
    gl_fast_unwound(mine);
  }
  unsigned t = tid();
  if (__atomic_load_n(&owner, __ATOMIC_ACQUIRE) == t) {
    depth++;
    return;
  }
  uint32_t c = 0;
  if (!__atomic_compare_exchange_n(&mutex, &c, 1, 0, __ATOMIC_ACQUIRE,
                                   __ATOMIC_RELAXED)) {
    if (c != 2)
      c = __atomic_exchange_n(&mutex, 2, __ATOMIC_ACQUIRE);
    while (c) {
      /* An application's DLL detach may call GL after ExitProcess
       * terminated the holder. Admit the exit thread and remember the
       * abandoned update even after that call releases the orphaned lock. */
      if (w32_exit_takeover()) {
        if (!++abandonment_generation)
          abandonment_generation = 1;
        break;
      }
      const struct w32_services *s = w32_get_services();
      s->wait_word(s->opaque, &mutex, 2);
      c = __atomic_exchange_n(&mutex, 2, __ATOMIC_ACQUIRE);
    }
  }
  depth = 1;
  __atomic_store_n(&owner, t, __ATOMIC_RELEASE);
  gl_fast_revoke(keep);
}
void gl_lock(void) { lock(0); }
/* Readers of the current-context mapping only (wglGetCurrentContext,
 * wglGetCurrentDC): WineD3D asks at every context acquisition. */
static void gl_lock_keep(void) { lock(1); }
#define GL_GUARD_KEEP int guard __attribute__((cleanup(gl_unlock))) = (gl_lock_keep(), 0)
void gl_unlock(int *unused) {
  (void)unused;
  struct gl_fast *mine = gl_fast_mine();
  if (mine && mine->nested) {
    mine->nested--;
    return;
  }
  if (--depth)
    return;
  __atomic_store_n(&owner, 0, __ATOMIC_RELEASE);
  if (__atomic_exchange_n(&mutex, 0, __ATOMIC_RELEASE) == 2) {
    const struct w32_services *s = w32_get_services();
    s->wake_word(s->opaque, &mutex);
  }
}
/* fx-glcost: opengl32's own memory (contexts, the TinyGL engine's state and
 * buffers, texture images, display lists, staging copies) comes from a
 * private growable heap made once per process, as Wine 10.0's opengl32
 * allocates with malloc/calloc/free (dlls/opengl32/wgl.c, unix_wgl.c) and
 * the msvcrt.dll it links keeps its blocks in its own HeapCreate(0, 0, 0)
 * heap (dlls/msvcrt/heap.c msvcrt_init_heap, _MSVCR_VER <= 100). Before,
 * every gl_alloc was a W32_VM_ALLOC system call (services map, top-down
 * reserve+commit of whole pages, `[3d] vm runtime=`) and every gl_dealloc a
 * W32_VM_FREE, with a demand-zero fault per touched page. The heap is
 * Wine 10.0's (ntdll/heap.c since fx-q3cpu): freed blocks are reused inside
 * committed subheaps without entering the kernel, and blocks of
 * HEAP_MIN_LARGE_BLOCK_SIZE (about 508 KiB) and more are mapped privately,
 * as Windows' heap does above its VirtualMemoryThreshold. gdi32 does the
 * same since fx-hlplay round 2 (objects.c gdi_heap). Blocks stay 16-byte
 * aligned (the services pages gave 16 bytes past a page start; the packed
 * SSE worker's MOVAPS depends on it) and zeroed (HEAP_ZERO_MEMORY). The
 * allocator is chosen once per process, so a block is always freed by the
 * allocator that made it; a host model without HeapCreate keeps the
 * services allocator, whose fixtures count and fail allocations. */
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
__declspec(dllimport) void *W32API HeapCreate(DWORD, DWORD, DWORD);
__declspec(dllimport) BOOL W32API HeapDestroy(void *);
__declspec(dllimport) void *W32API HeapAlloc(void *, DWORD, DWORD);
__declspec(dllimport) BOOL W32API HeapFree(void *, DWORD, void *);
#define GL_HEAP_LINKED 1
#else
extern void *W32API HeapCreate(DWORD, DWORD, DWORD) __attribute__((weak));
extern BOOL W32API HeapDestroy(void *) __attribute__((weak));
extern void *W32API HeapAlloc(void *, DWORD, DWORD) __attribute__((weak));
extern BOOL W32API HeapFree(void *, DWORD, void *) __attribute__((weak));
#define GL_HEAP_LINKED (HeapCreate && HeapDestroy && HeapAlloc && HeapFree)
#endif
static void *volatile gl_heap_handle;
static volatile LONG gl_heap_mode; /* 0 undecided, 1 heap, 2 services */
static volatile LONG gl_heap_live; /* blocks of the heap not freed yet */
static void *gl_heap(void) {
  LONG mode = __atomic_load_n(&gl_heap_mode, __ATOMIC_ACQUIRE);
  if (!mode) {
    void *heap = GL_HEAP_LINKED ? HeapCreate(0, 0, 0) : 0, *none = 0;
    if (heap && !__atomic_compare_exchange_n(&gl_heap_handle, &none, heap, 0,
                                             __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      HeapDestroy(heap); /* another thread's heap won */
    LONG expected = 0;
    __atomic_compare_exchange_n(&gl_heap_mode, &expected,
                                __atomic_load_n(&gl_heap_handle, __ATOMIC_ACQUIRE) ? 1 : 2, 0,
                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    mode = __atomic_load_n(&gl_heap_mode, __ATOMIC_ACQUIRE);
  }
  return mode == 1 ? __atomic_load_n(&gl_heap_handle, __ATOMIC_ACQUIRE) : 0;
}
/* FreeLibrary (DllMain detach, lpReserved NULL) after every context is
 * deleted: the heap goes with the DLL when none of its blocks is live (as
 * gdi32's gdi_heap_release), and a later load makes a new one. A block
 * still live (a TinyGL global, a leaked list) keeps it: its owner may still
 * free it. Process termination reclaims everything (Microsoft Learn,
 * DllMain). */
static void gl_heap_release(void) {
  if (__atomic_load_n(&gl_heap_mode, __ATOMIC_ACQUIRE) != 1 ||
      __atomic_load_n(&gl_heap_live, __ATOMIC_ACQUIRE))
    return;
  void *heap = __atomic_exchange_n(&gl_heap_handle, (void *)0, __ATOMIC_ACQ_REL);
  __atomic_store_n(&gl_heap_mode, 0, __ATOMIC_RELEASE);
  if (heap && GL_HEAP_LINKED)
    HeapDestroy(heap);
}
void *gl_alloc(unsigned n) {
  if (!n || n > 64 * 1024 * 1024)
    return 0;
  void *heap = gl_heap();
  if (heap) {
    uint8_t *raw = HeapAlloc(heap, 8 /* HEAP_ZERO_MEMORY */, n + 32);
    if (!raw)
      return 0;
    uint8_t *v = (uint8_t *)(((uintptr_t)raw + 31) & ~(uintptr_t)15);
    ((void **)v)[-1] = raw;
    __atomic_fetch_add(&gl_heap_live, 1, __ATOMIC_RELAXED);
    return v;
  }
  const struct w32_services *s = w32_get_services();
  unsigned *p = s->alloc(s->opaque, n + 16);
  if (!p)
    return 0;
  *p = n + 16;
  w32_fill(p + 4, 0, n);
  return p + 4;
}
void gl_dealloc(void *v) {
  if (!v)
    return;
  void *heap = gl_heap();
  if (heap) {
    HeapFree(heap, 0, ((void **)v)[-1]);
    __atomic_fetch_sub(&gl_heap_live, 1, __ATOMIC_RELAXED);
    return;
  }
  unsigned *p = (unsigned *)v - 4;
  const struct w32_services *s = w32_get_services();
  s->free(s->opaque, p, *p);
}
struct gl_context *gl_current(void) {
  unsigned t = tid();
  for (unsigned i = 0; i < 16; i++)
    if (contexts[i] && contexts[i]->tid == t)
      return contexts[i];
  return 0;
}
static struct gl_context *find(HGLRC h) {
  for (unsigned i = 0; i < 16; i++)
    if (contexts[i] && contexts[i]->handle == h)
      return contexts[i];
  return 0;
}
static void free_attachments(struct gl_context *c) {
  if (c->doublebuffer) gl_dealloc(c->front_color);
  c->front_color = c->back_color = 0;
  gl_dealloc(c->sw.depth);
  gl_dealloc(c->sw.depth24);
  gl_dealloc(c->sw.stencil);
  c->sw.depth = 0; c->sw.depth24 = 0; c->sw.stencil = 0;
}
int gl_refresh_target(struct gl_context *c, HDC dc) {
  unsigned dw, dh, window;
  if (!gl_target(dc, &dw, &dh, &window) || !dw || !dh || dw > 2048 || dh > 2048)
    return 0;
  unsigned w = dw, h = dh;
  gl_render_size(&w, &h);
  if (w != c->sw.width || h != c->sw.height) {
    BITMAPINFO info = {.bmiHeader = {.biSize = 40, .biWidth = w,
        .biHeight = -(LONG)h, .biPlanes = 1, .biBitCount = 32}};
    void *bits = 0;
    HBITMAP back = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, 0, 0);
    void *depth = gl_alloc(w * h * (c->depth_bits == 24 ? 4 : 2));
    uint8_t *stencil = c->stencil_bits ? gl_alloc(w * h) : 0;
    uint32_t *front = c->doublebuffer ? gl_alloc(w * h * 4) : bits;
    if (!back || !bits || !depth || (c->stencil_bits && !stencil) || !front) {
      if (back) DeleteObject(back);
      gl_dealloc(depth);
      gl_dealloc(stencil);
      if (c->doublebuffer) gl_dealloc(front);
      return 0;
    }
    /* Contents after drawable resize are undefined; never expose old storage. */
    gl_hw_close(c);
    gl_release_present(c);
    if (c->back) DeleteObject(c->back);
    free_attachments(c);
    c->back = back; c->back_color = bits; c->front_color = front;
    gl_select_buffer(c);
    if (c->depth_bits == 24) c->sw.depth24 = depth;
    else c->sw.depth = depth;
    c->sw.stencil = stencil;
    c->sw.width = w; c->sw.height = h;
  }
  c->drawable_width = dw; c->drawable_height = dh;
  gl_window_state(c);
  return 1;
}
HGLRC W32API wglCreateContext(HDC dc) {
  GL_GUARD;
  int format = GetPixelFormat(dc);
  unsigned w = 0, h = 0, window = 0;
  if (!format || !gl_target(dc, &w, &h, &window) || !w || !h || w > 2048 ||
      h > 2048) {
    gl_wgl_record("create","target",dc,0,0);
    return 0;
  }
  unsigned slot;
  for (slot = 0; slot < 16 && contexts[slot]; slot++) {
  }
  if (slot == 16) {
    gl_wgl_record("create","slots",dc,0,0);
    return 0;
  }
  struct gl_context *c = gl_alloc(sizeof(*c));
  if (!c) {
    gl_wgl_record("create","memory",dc,0,0);
    return 0;
  }
  PIXELFORMATDESCRIPTOR pfd;
  if (!DescribePixelFormat(dc, format, sizeof(pfd), &pfd) ||
      (pfd.cDepthBits != 16 && pfd.cDepthBits != 24) ||
      (pfd.cStencilBits && pfd.cStencilBits != 8)) {
    gl_dealloc(c); gl_wgl_record("create","format",dc,0,0); return 0;
  }
  c->format = format;
  c->depth_bits = pfd.cDepthBits;
  c->alpha_bits = pfd.cAlphaBits;
  c->stencil_bits = pfd.cStencilBits;
  c->doublebuffer = !!(pfd.dwFlags & PFD_DOUBLEBUFFER);
  c->sw.rgb565 = pfd.cColorBits <= 16;
  c->share = gl_alloc(sizeof(*c->share));
  if (!c->share) {
    gl_dealloc(c);
    gl_wgl_record("create","share",dc,0,0);
    return 0;
  }
  c->share->refs = 1;
  c->zb = ZB_open(4, 4, ZB_MODE_RGBA, 0);
  if (!gl_refresh_target(c, dc) || !c->zb) {
    if (c->back)
      DeleteObject(c->back);
    free_attachments(c);
    gl_dealloc(c->share);
    if (c->zb)
      ZB_close(c->zb);
    gl_dealloc(c);
    gl_wgl_record("create","attachments",dc,0,0);
    return 0;
  }
  c->handle = (++serial << 4) | slot;
  c->dc = dc;
  c->format = format;
  gl_selected_context = &c->tiny;
  glInit(c->zb);
  if (c->tiny.error_flag) {
    glClose();
    gl_selected_context = 0;
    ZB_close(c->zb);
    DeleteObject(c->back);
    free_attachments(c);
    gl_dealloc(c->share);
    gl_dealloc(c);
    gl_wgl_record("create","tinygl",dc,0,0);
    return 0;
  }
  c->tiny.software_triangle = gl_clip_triangle;
  c->tiny.software_vertex = gl_vertex_generated;
  c->tiny.software_line = gl_compat_line;
  c->tiny.software_state = c;
  c->texture_base[0] = c->texture_ptr[0] = c->tiny.matrix_stack[2];
  c->texture_base[1] = c->texture_ptr[1] = c->texture1_stack;
  gl_M4_Id(c->texture1_stack);
  for (int unit = 0; unit < 2; unit++)
    c->tiny.software_texture_matrix[unit] = c->texture_ptr[unit];
  c->tiny.current_tex_coord1.W = 1;
  c->viewport[2] = w;
  c->viewport[3] = h;
  c->scissor[2] = w; c->scissor[3] = h;
  gl_window_state(c);
  glViewport(0, 0, w, h);
  gl_defaults(c);
  gl_census_open(c);
  contexts[slot] = c;
  gl_selected_context = 0;
  gl_wgl_record("create","ready",dc,c->handle,1);
  return c->handle;
}
/* Private Wine platform contract: no visible window or display lease. */
HGLRC W32API w32_gl_caps_context(HDC dc) {
  GL_GUARD;
  HGLRC handle=wglCreateContext(dc);
  struct gl_context *c=find(handle);
  if(c) c->capability=1;
  return handle;
}
/* fx-voodoo12 round 3 (docs/design/f7-family-3dfx-voodoo.md, "Direct3D: the
 * board as a secondary adapter"): WineD3D's second adapter, the 3D add-in
 * board, as Windows 9x enumerates a Voodoo Graphics/Voodoo2 board beside
 * the primary display (DirectDrawEnumerate: "the primary DirectDraw display
 * device and a non-display device (such as a 3-D accelerator that has no
 * 2-D capabilities)"). Its capability context (gl_caps_context_board) and
 * its device contexts (gl_board_context) are served only by the board's
 * module (mesa.c voodoo_bind); without a board they fail at
 * wglMakeCurrent. The capability context opens a windowed board session
 * (no pass-through relay) for the probe's duration: fxMesa answers
 * glGetString only from an open Glide session. */
HGLRC W32API w32_gl_caps_context_board(HDC dc) {
  GL_GUARD;
  HGLRC handle=wglCreateContext(dc);
  struct gl_context *c=find(handle);
  if(c) { c->capability=1; c->board_adapter=1; }
  return handle;
}
HGLRC W32API w32_gl_board_context(HDC dc) {
  GL_GUARD;
  HGLRC handle=wglCreateContext(dc);
  struct gl_context *c=find(handle);
  if(c) c->board_adapter=1;
  return handle;
}
static void release_share(struct gl_share *s) {
  if (--s->refs)
    return;
  gl_free_textures(s);
  for (unsigned i = 0; i < GL_LISTS; i++)
    gl_free_list(&s->lists[i]);
  gl_dealloc(s);
}
BOOL W32API wglDeleteContext(HGLRC h) {
  GL_GUARD;
  struct gl_context *c = find(h);
  if (!c || (c->tid && c->tid != tid()))
    return 0;
  gl_mesa_close(c);
  gl_hw_close(c);
  gl_census_close(c);
  for (unsigned i = 0; i < 16; i++)
    if (contexts[i] == c)
      contexts[i] = 0;
  gl_selected_context = &c->tiny;
  c->tiny.matrix_stack[2] = c->texture_base[0];
  glClose();
  gl_selected_context = 0;
  ZB_close(c->zb);
  gl_drop_state(c);
  gl_free_list(&c->pending_list);
  gl_texture_cleanup(c);
  gl_release_present(c);
  release_share(c->share);
  if (c->back)
    DeleteObject(c->back);
  free_attachments(c);
  gl_dealloc(c);
  return 1;
}
BOOL W32API wglMakeCurrent(HDC dc, HGLRC h) {
  GL_GUARD;
  struct gl_context *old = gl_current(), *c = h ? find(h) : 0;
  if (old) {
    gl_mesa_unbind(old);
    gl_hw_sync(old);
    old->tid = 0;
  }
  if (!h) {
    if (old) gl_wgl_record("unbind","released",dc,0,1);
    return 1;
  }
  if (!c || (c->tid && c->tid != tid()) || GetPixelFormat(dc) != (int)c->format) {
    gl_wgl_record("make-current","context-format-thread",dc,h,0);
    return 0;
  }
  if (!gl_refresh_target(c, dc)) {
    gl_wgl_record("make-current","target",dc,h,0);
    return 0;
  }
  c->tid = tid();
  if (c->dc != dc) {
    gl_hw_close(c);
    gl_release_present(c);
  }
  c->dc = dc;
  /* Quake probes device gamma immediately after MakeCurrent, before swapping. */
  if(!c->capability) gl_prepare_present(c, dc);
  if(gl_mesa_bind(c)<0) { c->tid=0; return 0; }
  if (old!=c) gl_wgl_record("make-current","ready",dc,h,1);
  return 1;
}
void *gl_mesa_share_peer(struct gl_context *c) {
  for(unsigned i=0;i<16;i++) if(contexts[i] && contexts[i]!=c && contexts[i]->share==c->share) {
    /* fx-voodoo12 round 3: a board context belongs to another module (one
     * module per adapter) and is never a peer of the primary adapter's. */
    void *p=gl_mesa_context(contexts[i]); if(p && !gl_mesa_board(contexts[i])) return p;
  }
  return 0;
}
HGLRC W32API wglGetCurrentContext(void) {
  GL_GUARD_KEEP;
  struct gl_context *c = gl_current();
  return c ? c->handle : 0;
}
HDC W32API wglGetCurrentDC(void) {
  GL_GUARD_KEEP;
  struct gl_context *c = gl_current();
  return c ? c->dc : 0;
}
void *W32API wglGetProcAddress(const char *n) {
  GL_GUARD;
  struct gl_context *c=gl_current();
  if(!c || !n) return 0;
  void *wgl=gl_wgl_extension(n);
  if(wgl) return wgl;
  if(c->mesa_private && !gl_mesa_extension(n)) return 0;
  void *entry=gl_extension(n);
  return entry ? entry : c->mesa_private ? gl_mesa_extension_proc(n) : 0;
}
BOOL W32API wglShareLists(HGLRC a, HGLRC b) {
  GL_GUARD;
  struct gl_context *s = find(a), *d = find(b);
  if (!s || !d || s == d || d->tid || s->format != d->format)
    return 0;
  for (struct gl_texture *n = d->share->textures; n; n = n->next)
    if (n->value.used)
      return 0;
  for (unsigned i = 1; i < GL_LISTS; i++)
    if (d->share->lists[i].reserved)
      return 0;
  if(!gl_mesa_share(s,d)) return 0;
  release_share(d->share);
  d->share = s->share;
  d->share->refs++;
  gl_sync_textures(d);
  return 1;
}
/* Font bridge GGO_BITMAP rows are DWORD-aligned, MSB first, top-down;
 * GL bitmap rows run bottom-up. Commands own a deep copy of their bitmap. */
static const unsigned font_unpack_names[]={GL_UNPACK_ALIGNMENT,GL_UNPACK_ROW_LENGTH,
    GL_UNPACK_SKIP_ROWS,GL_UNPACK_SKIP_PIXELS,GL_UNPACK_SWAP_BYTES,GL_UNPACK_LSB_FIRST};
static void font_unpack_restore(struct gl_context *c,const int old[6]) {
  if(c->mesa_private) for(unsigned i=0;i<6;i++) w32_glPixelStorei(font_unpack_names[i],old[i]);
  else w32_copy(c->unpack,old,6*sizeof(int));
}
static BOOL fonts(HDC dc, DWORD first, DWORD count, DWORD base, int wide) {
  GL_GUARD;
  struct gl_context *c = gl_current();
  if (!c || !base || base >= GL_LISTS || count > GL_LISTS - base ||
      first > 65535 || count > 65536 - first)
    return 0;

  int old[6];
  w32_copy(old, c->unpack, sizeof(old));
  if(c->mesa_private) {
    for(unsigned i=0;i<6;i++) { w32_glGetIntegerv(font_unpack_names[i],&old[i]); w32_glPixelStorei(font_unpack_names[i],i?0:1); }
  } else { w32_fill(c->unpack,0,sizeof(c->unpack)); c->unpack[0]=1; }
  for (DWORD i = 0; i < count; i++) {
    GLYPHMETRICS m;
    DWORD n = w32_gdi_gl_glyph(dc, first + i, wide, &m, 0, 0);
    if (n == 0xffffffffu) {
      font_unpack_restore(c,old);
      return 0;
    }
    uint8_t *bits = n ? gl_alloc(n) : 0, *flipped = n ? gl_alloc(n) : 0;
    if (n && (!bits || !flipped)) {
      gl_dealloc(bits);
      gl_dealloc(flipped);
      font_unpack_restore(c,old);
      return 0;
    }
    if (n) {
      DWORD r = w32_gdi_gl_glyph(dc, first + i, wide, &m, n, bits);
      if (r != n) {
        gl_dealloc(bits);
        gl_dealloc(flipped);
        font_unpack_restore(c,old);
        return 0;
      }
      unsigned pitch = (m.gmBlackBoxX + 31) / 32 * 4,
               row = (m.gmBlackBoxX + 7) / 8;
      for (unsigned y = 0; y < m.gmBlackBoxY; y++)
        w32_copy(flipped + y * row, bits + (m.gmBlackBoxY - 1 - y) * pitch,
                 row);
    }
    w32_glNewList(base + i, GL_COMPILE);
    w32_glBitmap(m.gmBlackBoxX, m.gmBlackBoxY, -m.gmptGlyphOrigin.x,
                 (float)m.gmBlackBoxY - m.gmptGlyphOrigin.y, m.gmCellIncX,
                 m.gmCellIncY, flipped);
    w32_glEndList();
    gl_dealloc(bits);
    gl_dealloc(flipped);
  }
  font_unpack_restore(c,old);
  return !c->error;
}
BOOL W32API wglUseFontBitmapsA(HDC d, DWORD f, DWORD n, DWORD b) {
  return fonts(d, f, n, b, 0);
}
BOOL W32API wglUseFontBitmapsW(HDC d, DWORD f, DWORD n, DWORD b) {
  return fonts(d, f, n, b, 1);
}
BOOL W32API wglUseFontBitmaps(HDC d, DWORD f, DWORD n, DWORD b) {
  return fonts(d, f, n, b, 0);
}
/* Private WineD3D drawable selector; consumed by the next SwapBuffers call.
 * Unlike a GL draw/read buffer change this does not alter rendering state.
 * fx-d3dsav round 4: on a window drawable (fx-glwindow) source 0 is
 * WineD3D's probe for a windowed Direct3D 7 target in the back buffer
 * (wined3d_swapchain_bind_window_target): 1 only when the family's kernel
 * driver presents windows on the GPU (cm_driver.window_present); it selects
 * nothing and keeps the window's planes coupled (its swap copies back to
 * front, glFlush of the front presents it, the kernel repaints exposures
 * from the front plane). A selected plane of a window needs that path too. */
BOOL W32API w32_gl_present_source(HDC dc, unsigned source) {
  GL_GUARD;
  struct gl_context *c = gl_current();
  if (c) c->mesa_present_source = 0;
  if (!c || c->dc != dc || c->capability || !c->mesa_private || !c->doublebuffer ||
      (source && source != GL_FRONT && source != GL_BACK))
    return 0;
  if (c->mesa_window) {
    if (!gl_mesa_window_present(c))
      return 0;
    if (!source)
      return 1;
  } else if (!gl_mesa_present_planes(c)) {
    /* fx-d3d89 round 3: a full-screen context whose family presents no
     * selected plane (abi.h CIUKI_DRM_INFO_PRESENT_PLANE absent: Rage 128,
     * SiS, Mach64, Radeon, tdfx) refuses the selection and WineD3D's probe
     * (source 0, wined3d_swapchain_bind_drawable). DirectDraw's flip chain
     * then stays unbound and Wine presents each Flip as it does without page
     * flipping: a copy of the new front surface into the swapchain's back
     * buffer and the ordinary swap (ddraw_surface_update_frontbuffer). */
    return 0;
  }
  c->mesa_independent_planes = 1;
  c->mesa_present_source = source;
  return 1;
}
BOOL W32API w32_gl_swap(HDC dc) {
  GL_GUARD;
  struct gl_context *c = gl_current();
  if (!c)
    return 0;
  unsigned source = c->mesa_present_source;
  c->mesa_present_source = 0;
  if (c->dc != dc || c->tiny.in_begin)
    return 0;
  /* gl_present shares the selected-plane route with regular WGL swaps. */
  c->mesa_present_source = source;
  if (!gl_swap_wait(c)) { c->mesa_present_source=0; return 0; }
  BOOL result = gl_present(c, 0);
  c->mesa_present_source = 0;
  if (!result)
    return 0;
  gl_swap_completed(c);
  if(c->mesa_private) { c->frames++; return 1; }
  /* After a GPU swap the front buffer is the completed presentation copy,
   * read only when the CPU reads, draws or presents the front (f7-15). */
  if (c->doublebuffer && !gl_hw_swap_front(c)) {
    /* The CPU copy changes front even when it is the loaded GPU attachment. */
    gl_hw_software(c);
    w32_copy(c->front_color, c->back_color, c->sw.width * c->sw.height * 4);
  }
  c->frames++;
  gl_hw_frame(c);
  if (c->census) gl_census_frame(c);
  return 1;
}
/* fx-cdclose: the exiting thread releases its current context from kernel32's
 * ExitThread, outside the loader lock. GL holders take the loader lock
 * (GetModuleHandleA/GetProcAddress binding) and USER, so waiting for the GL
 * lock in DLL_THREAD_DETACH, under the loader lock, inverted the lock order
 * (Microsoft, "Dynamic-Link Library Best Practices"). */
void W32API CiukiGlThreadExit(void) {
  GL_GUARD;
  struct gl_context *c = gl_current();
  if (c) {
    gl_mesa_unbind(c);
    c->tid = 0;
  }
  fast_release(); /* fx-glfast round 2: the thread's fast-call record */
}
/* fx-exitq3b: lpReserved non-NULL is ExitProcess. The other threads are
 * terminated, perhaps inside GL with a context half updated. Microsoft,
 * DllMain: when the process is terminating "it is not safe for the DLL to
 * clean up the resources. Instead, the DLL should allow the operating
 * system to reclaim the memory"; Wine 10.0 dlls/opengl32/wgl.c returns at
 * once ("if (reserved) break;"). No context, texture or buffer is freed and
 * no hardware context is closed: the kernel's render3d transport retires
 * the dead process's contexts (render3d_process_exit) and the desktop drops
 * its windows. The one record that leaves the process, the GL census of a
 * context the program never deleted, is still written, and only when no
 * terminated thread held or abandoned the GL lock. FreeLibrary (lpReserved
 * NULL) still deletes every context. */
BOOL W32API GlDllMain(void *m, DWORD why, void *reserved) {
  (void)m;
#ifndef W32_HOST_MODEL
  if (why == 1) {
    /* fx-hlfps3: the processor count, through the module's existing
     * kernel32 lookups (no new import). */
    extern void *W32API GetModuleHandleA(const char *);
    extern void *W32API GetProcAddress(void *, const char *);
    void *kernel = GetModuleHandleA("kernel32.dll");
    /* Microsoft, SYSTEM_INFO: dwOemId, dwPageSize, lpMinimumApplicationAddress,
     * lpMaximumApplicationAddress, dwActiveProcessorMask, dwNumberOfProcessors,
     * dwProcessorType, dwAllocationGranularity, wProcessorLevel,
     * wProcessorRevision (36 bytes on x86; <w32/kernel32.h> collides with
     * TinyGL's X/Y macros here). */
    struct { DWORD oem, page; void *minimum, *maximum; DWORD mask, processors, type, granularity; uint16_t level, revision; } system = {0};
    _Static_assert(sizeof(system) == 36 && offsetof(__typeof__(system), processors) == 20, "SYSTEM_INFO");
    void (W32API *info)(void *) = kernel ? (void (W32API *)(void *))GetProcAddress(kernel, "GetSystemInfo") : 0;
    if (info)
      info(&system);
    gl_fast_uniprocessor = system.processors == 1;
    return 1;
  }
#endif
  if (why == 0 && reserved) {
    /* fx-glfast: a thread inside a lock-free call when the process ended
     * (terminated there, or this very thread: Mesa's own exit()) held the
     * lock before; its context is as half updated now. */
    struct gl_fast *busy = armed;
    if (__atomic_load_n(&mutex, __ATOMIC_ACQUIRE) || abandonment_generation ||
        (busy && __atomic_load_n(&busy->inside, __ATOMIC_ACQUIRE)))
      return 1;
    GL_GUARD;
    if (abandonment_generation)
      return 1;
    for (unsigned i = 0; i < 16; i++)
      if (contexts[i])
        gl_census_exit(contexts[i]);
    return 1;
  }
  if (why == 0) {
    GL_GUARD;
    for (unsigned i = 0; i < 16; i++)
      if (contexts[i]) {
        contexts[i]->tid = 0;
        wglDeleteContext(contexts[i]->handle);
      }
    gl_mesa_shutdown();
    gl_swap_shutdown();
    gl_present_copy_release();
    gl_heap_release();
  }
  return 1;
}
