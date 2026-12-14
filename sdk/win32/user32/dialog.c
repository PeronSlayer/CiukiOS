/* Dialog manager: DIALOG/DIALOGEX templates (bounds-checked), dialog base
 * units from the dialog font, DefDlgProc, IsDialogMessage keyboard rules,
 * modal loop and the dialog item helpers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "unicode.h"
#include <w32/services.h>
#include "../../../apps/libdeskui/dibparse.h"
#include "bmpfile.h"
extern HANDLE W32API FindResourceA(HANDLE, const void *, const void *);
extern HANDLE W32API LoadResource(HANDLE, HANDLE);
extern DWORD W32API SizeofResource(HANDLE, HANDLE);
#define TEMPLATE_MAX (1u << 20)
struct dialog {
  DLGPROC proc;
  BOOL unicode; /* f5-20B: the dialog procedure takes Unicode messages */
  LRESULT msgresult;
  LONG user;
  HFONT font;
  BOOL owns_font, ended, modal, owns_menu;
  int base_x, base_y;
  intptr_t result;
  HWND focus;
  UINT defid;
  HANDLE menu;
  UINT diagnostic_kind;
  BOOL diagnostic_shown, diagnostic_done, diagnostic_text, initializing;
};
static struct dialog *dialog(HWND h) {
  struct u32_window *w = u32_window(h);
  return w ? w->dialog : 0;
}
/* Capture initialized visible STATIC controls only, never edit/password
 * contents. Template/control order is creation order in this window table.
 * One 160-byte aggregate and standard button ID bits bound all scanning. */
void u32_dialog_log(struct u32_window *w, BOOL shown, UINT result) {
  struct dialog *d = w ? w->dialog : 0;
  if (!d || d->initializing || (shown ? d->diagnostic_shown && d->diagnostic_text : d->diagnostic_done)) return;
  if (shown && d->ended) return;
  if (!shown && !d->diagnostic_shown && !d->ended) return;
  if (!shown && !d->ended && d->modal) result=(UINT)-1;
  char text[161] = {0};
  UINT at=0, buttons=0;
  for (UINT i=0; i<U32_WINDOWS; i++) {
    struct u32_window *c=&u32_windows[i];
    if (!c->handle || c->parent!=w->handle || !(c->style & WS_VISIBLE)) continue;
    if (!u32_stricmp(c->cls->name,"BUTTON")) buttons |= 1u << (c->id<31 ? c->id : 31);
    if (u32_stricmp(c->cls->name,"STATIC")) continue;
    const char *label=u32_static_text(c);
    if (!label) continue;
    if (label[0] && at && at<160) text[at++]=' ';
    for (UINT j=0; label[j] && at<160; j++) text[at++]=label[j];
  }
  /* Some launcher dialogs populate their STATICs after ShowWindow returns.
   * Keep the initial record, then capture the first nonempty static label;
   * never collect edit/password contents or stream changing application text. */
  if (shown && d->diagnostic_shown && !at) return;
  if (shown) { d->diagnostic_shown=1; d->diagnostic_text=at!=0; }
  else d->diagnostic_done=1;
  u32_ui_log(w, d->diagnostic_kind | (shown ? 0 : CIUKI_W32_UI_RESULT), buttons, result, text);
}
/* The desktop's end-of-session turn recognises a program's prompt as a
 * modal dialog (DialogBox, MessageBox) owned by one of its windows
 * (docs/design/desktop-shell.md, review 2 finding 7). */
/* Review 3, finding 5 and review 4, finding 6: the desktop learns the
 * modality from the CREATE packet, which CreateWindowExA sends before the
 * dialog record is attached; the modality travels with the window itself
 * (U32_EX_MODAL_PROMPT at creation, then w->modal_prompt), never through
 * state shared across the waits inside window creation. */
/* fx-gamesquit: EndDialog was called for this dialog (Worms Armageddon's
 * main menu answers WM_CLOSE with a 66-frame fade and EndDialog(15); MFC
 * destroys the window when its modal loop sees the flag). */
BOOL u32_dialog_ended(HWND h) {
  struct dialog *d = dialog(h);
  return d && d->ended;
}
BOOL u32_dialog_modal(struct u32_window *w) {
  if (!w)
    return 0;
  struct dialog *d = w->dialog;
  return d ? d->modal : w->modal_prompt;
}
int u32_muldiv(int a, int b, int c) {
  if (!c)
    return -1;
  int64_t v = (int64_t)a * b, half = (c > 0 ? c : -c) / 2;
  return (int)u32_div64(v >= 0 ? v + half : v - half, c);
}

/* ---- resources ---------------------------------------------------------- */
static void resource_record(HINSTANCE instance, const char *name, unsigned type, DWORD size, BOOL ok, DWORD elapsed) {
  static UINT records;
  if ((type!=5 && type!=6) || records>=128) return;
  records++;
  DWORD saved=GetLastError();
  char key[33]={0}, line[240];
  extern int wsprintfA(char *, const char *, ...);
  if ((uintptr_t)name<=65535) wsprintfA(key,"#%u",(UINT)(uintptr_t)name);
  else for (UINT i=0;i<32 && name[i];i++) key[i]=(unsigned char)name[i]>=32 ? name[i] : '?';
  wsprintfA(line,"[user32] resource module=%u type=%u name=%s bytes=%u result=%u error=%u ms=%u",
      U32_PTR(instance),type,key,size,ok,ok ? 0 : saved,elapsed);
#ifdef W32_HOST_MODEL
  const struct w32_services *s=w32_get_services ? w32_get_services() : 0;
  if (s && s->diagnostic) s->diagnostic(s->opaque,"info","user32.dll",line);
#else
  u32_backend.gate(CIUKI_SYS_DEBUG_WRITE,U32_PTR(line),w32_strlen(line),0);
#endif
  SetLastError(saved);
}
const void *u32_resource(HINSTANCE instance, const char *name, unsigned type,
                         DWORD *size) {
  DWORD started=u32_ticks();
  HANDLE r = FindResourceA(instance, name, (void *)(uintptr_t)type);
  if (!r) {
    resource_record(instance,name,type,0,0,u32_ticks()-started);
    return 0;
  }
  const void *p = LoadResource(instance, r);
  DWORD n = SizeofResource(instance, r);
  resource_record(instance,name,type,n,p && n,u32_ticks()-started);
  if (!p || !n)
    return 0;
  if (size)
    *size = n;
  return p;
}
int W32API LoadStringA(HINSTANCE instance, UINT id, char *out, int cap) {
  U32_GUARD;
  if (!out || cap < 0)
    return u32_fail(87);
  DWORD n = 0;
  const uint8_t *block = u32_resource(
      instance, (const char *)(uintptr_t)((id >> 4) + 1), 6, &n);
  if (cap)
    out[0] = 0;
  if (!block)
    return u32_fail(1814);
  DWORD at = 0;
  for (UINT i = 0; i < (id & 15); i++) {
    if (at + 2 > n)
      return 0;
    at += 2 + 2u * w32_u16(block + at);
  }
  if (at + 2 > n)
    return 0;
  UINT length = w32_u16(block + at);
  if (at + 2 + 2u * length > n)
    return 0;
  if (!cap)
    return 0;
  UINT k = length < (UINT)cap - 1 ? length : (UINT)cap - 1;
  for (UINT i = 0; i < k; i++) {
    int c = u32_ansi(w32_u16(block + at + 2 + 2 * i));
    out[i] = (char)(c >= 0 ? c : '?');
  }
  out[k] = 0;
  return (int)k;
}
int W32API LoadStringW(HINSTANCE instance, UINT id, WCHAR *out, int cap) {
  U32_GUARD;
  if (!out || cap < 0)
    return u32_fail(87);
  DWORD n = 0;
  const uint8_t *block = u32_resource(
      instance, (const char *)(uintptr_t)((id >> 4) + 1), 6, &n);
  if (!block)
    return u32_fail(1814);
  DWORD at = 0;
  for (UINT i = 0; i < (id & 15); i++) {
    if (at + 2 > n)
      return 0;
    at += 2 + 2u * w32_u16(block + at);
  }
  if (at + 2 > n)
    return 0;
  UINT length = w32_u16(block + at);
  if (at + 2 + 2u * length > n)
    return 0;
  if (!cap) {
    /* Read-only pointer to the resource string, as Win32 documents. */
    *(const void **)out = block + at + 2;
    return (int)length;
  }
  UINT k = length < (UINT)cap - 1 ? length : (UINT)cap - 1;
  for (UINT i = 0; i < k; i++)
    out[i] = (WCHAR)w32_u16(block + at + 2 + 2 * i);
  out[k] = 0;
  return (int)k;
}

/* ---- bitmaps: RT_BITMAP resources and .BMP files (packed DIBs) ----------- */
/* A packed DIB with any Windows header (BITMAPCOREHEADER, BITMAPINFOHEADER,
 * BITMAPV2/V3INFOHEADER, BITMAPV4HEADER, BITMAPV5HEADER). The shared parser
 * places a BI_BITFIELDS colour mask inside a V2-V5 header, not after it
 * (Microsoft "BITMAPV4HEADER", "BITMAPV5HEADER"; Wine 10.0 COMCTL32's
 * toolbar/image-list bitmaps are 32-bit BITMAPV4HEADER BI_BITFIELDS DIBs
 * that LoadImage(LR_CREATEDIBSECTION) and LoadBitmap must accept). */
#define U32_LR_CREATEDIBSECTION 0x2000u
/* fx-ddraw8: LR_CREATEDIBSECTION keeps the file's own format, as Wine 10.0
 * dlls/user32/cursoricon.c BITMAP_Load does: CreateDIBSection(0, info with
 * biCompression = BI_RGB, "DIBSection can't be compressed") and the pixels
 * drawn into it at their own size. Microsoft LoadImage: "LR_CREATEDIBSECTION
 * ... causes the function to return a DIB section bitmap rather than a
 * compatible bitmap", so GetObject reports the file's depth and bmBits.
 * Worms Armageddon's DXMfc.dll CSpriteList::Create loads
 * "Graphics\Background Stuff\stars.bmp" this way and refuses any
 * bmBitsPixel but 8; the display-compatible bitmap left its sprite count at 0
 * and wa.exe+1F31 divided rand() by it (T23 upd12f, code C0000094). */
static HANDLE dib_to_section(const struct u32_graphics *g, const uint8_t *dib,
                             const struct dib_layout *d, uint32_t at) {
  /* Header, BI_BITFIELDS masks and colour table (dibparse.h offset). */
  uint8_t info[124 + 12 + 256 * 4];
  if (!g->dib_section || !g->set_dib_bits || d->offset > sizeof(info))
    return (HANDLE)(uintptr_t)u32_fail(120);
  w32_copy(info, dib, d->offset);
  if (d->header != 12 && (d->compression == 1 || d->compression == 2)) {
    w32_put32(info + 16, 0); /* BI_RGB */
    w32_put32(info + 20, 0); /* biSizeImage */
  }
  void *bits = 0;
  DWORD section = g->dib_section(0, info, 0, &bits, 0, 0);
  if (!section || !bits) {
    if (section)
      g->delete_object(section);
    return (HANDLE)(uintptr_t)u32_fail(8);
  }
  if (d->compression != 1 && d->compression != 2) {
    /* Same header and colour table: the pixel rows are the file's rows. */
    w32_copy(bits, dib + at, d->size);
    return (HANDLE)(uintptr_t)section;
  }
  DWORD dc = g->memory_dc(0);
  int lines = g->set_dib_bits(dc, section, 0, d->height, dib + at, dib, 0);
  g->delete_dc(dc);
  if (lines <= 0) {
    g->delete_object(section);
    return (HANDLE)(uintptr_t)u32_fail(13);
  }
  return (HANDLE)(uintptr_t)section;
}
/* fx-ddraw8b: LoadImage(IMAGE_BITMAP) with a requested size, as Wine 10.0
 * dlls/user32/cursoricon.c BITMAP_Load: the bitmap is created at
 * desiredx x desiredy (a zero keeps the file's own dimension; a top-down
 * DIB stays top-down) - a DIB section in the file's format with
 * biCompression = BI_RGB for LR_CREATEDIBSECTION, otherwise a monochrome
 * bitmap for a black/white 1-bpp DIB (is_dib_monochrome) or a
 * display-compatible one (create_color_bitmap) - and the file's pixels are
 * drawn into it with StretchDIBits, in HALFTONE stretch mode above 1 bpp.
 * Microsoft LoadImage: cx/cy "the width/height, in pixels, of the icon or
 * cursor"... "If this parameter is zero ... uses the actual resource width"
 * (for IMAGE_BITMAP the same parameters stretch the image). */
#define U32_HALFTONE 4
static BOOL dib_monochrome(const uint8_t *dib, const struct dib_layout *d) {
  if (d->bpp != 1 || d->colors == 1)
    return 0;
  const uint8_t *c = dib + d->table;
  unsigned e = d->entry;
  return !c[0] && !c[1] && !c[2] && (e == 3 || !c[3]) && c[e] == 0xff &&
         c[e + 1] == 0xff && c[e + 2] == 0xff && (e == 3 || !c[e + 3]);
}
static HANDLE dib_resampled(const struct u32_graphics *g, const uint8_t *dib,
                            const struct dib_layout *d, uint32_t at, UINT flags,
                            int cx, int cy) {
  if (cx < 0 || cy < 0 || cx > 8192 || cy > 8192)
    return (HANDLE)(uintptr_t)u32_fail(87);
  if (!g->stretch_dib_bits || !g->select || !g->delete_object)
    return (HANDLE)(uintptr_t)u32_fail(120);
  int w = cx ? cx : (int)d->width, h = cy ? cy : (int)d->height;
  DWORD bitmap = 0;
  if (flags & U32_LR_CREATEDIBSECTION) {
    uint8_t info[124 + 12 + 256 * 4];
    if (!g->dib_section || d->offset > sizeof(info))
      return (HANDLE)(uintptr_t)u32_fail(120);
    w32_copy(info, dib, d->offset);
    if (d->header == 12) {
      w32_put16(info + 4, (uint16_t)w);
      w32_put16(info + 6, (uint16_t)h);
    } else {
      w32_put32(info + 4, (DWORD)w);
      w32_put32(info + 8, d->top_down ? (DWORD)-h : (DWORD)h);
      w32_put32(info + 16, d->compression == 3 ? 3u : 0u); /* "DIBSection can't be compressed" */
      w32_put32(info + 20, 0);
    }
    void *bits = 0;
    bitmap = g->dib_section(0, info, 0, &bits, 0, 0);
  } else if ((flags & 1u /* LR_MONOCHROME */) || dib_monochrome(dib, d)) {
    bitmap = g->create_bitmap ? g->create_bitmap(w, h, 1, 1, 0) : 0;
  } else if (g->compatible_bitmap) {
    DWORD screen = g->display_dc ? g->display_dc() : g->memory_dc(0);
    bitmap = screen ? g->compatible_bitmap(screen, w, h) : 0;
    if (screen)
      g->delete_dc(screen);
  }
  if (!bitmap)
    return (HANDLE)(uintptr_t)u32_fail(8);
  DWORD dc = g->memory_dc(0);
  if (!dc) {
    g->delete_object(bitmap);
    return (HANDLE)(uintptr_t)u32_fail(8);
  }
  DWORD old = g->select(dc, bitmap);
  if (d->bpp > 1 && g->stretch_mode)
    g->stretch_mode(dc, U32_HALFTONE);
  /* Wine draws and returns the bitmap whatever StretchDIBits answers. */
  g->stretch_dib_bits(dc, 0, 0, w, h, 0, 0, (int)d->width, (int)d->height,
                      dib + at, dib, 0, 0xcc0020u);
  g->select(dc, old);
  g->delete_dc(dc);
  return (HANDLE)(uintptr_t)bitmap;
}
static HANDLE dib_to_bitmap_fixed(const uint8_t *dib, DWORD size, DWORD bits_off,
                                  UINT flags, int cx, int cy) {
  struct dib_layout d;
  uint32_t at, rle;
  if (!bmp_dib_admit(dib, size, bits_off, &d, &at, &rle))
    return (HANDLE)(uintptr_t)u32_fail(13);
  const struct u32_graphics *g = u32_graphics();
  if (!g || !g->dib_bitmap || !g->memory_dc)
    return (HANDLE)(uintptr_t)u32_fail(120);
  if ((cx && (DWORD)cx != d.width) || (cy && (DWORD)cy != d.height)) {
    if (!rle || d.image_bytes)
      return dib_resampled(g, dib, &d, at, flags, cx, cy);
    /* GDI wants biSizeImage for RLE; some encoders leave it zero. */
    uint8_t *copy = u32_alloc(size);
    if (!copy) return (HANDLE)(uintptr_t)u32_fail(8);
    w32_copy(copy, dib, size);
    w32_put32(copy + 20, rle);
    d.image_bytes = rle;
    HANDLE h = dib_resampled(g, copy, &d, at, flags, cx, cy);
    u32_free(copy);
    return h;
  }
  if (flags & U32_LR_CREATEDIBSECTION) {
    if (!rle || d.image_bytes)
      return dib_to_section(g, dib, &d, at);
    /* GDI wants biSizeImage for RLE; some encoders leave it zero. */
    uint8_t *copy = u32_alloc(size);
    if (!copy) return (HANDLE)(uintptr_t)u32_fail(8);
    w32_copy(copy, dib, size);
    w32_put32(copy + 20, rle);
    d.image_bytes = rle;
    HANDLE h = dib_to_section(g, copy, &d, at);
    u32_free(copy);
    return h;
  }
  uint8_t *patched = 0;
  if (rle && !d.image_bytes) {
    /* GDI wants biSizeImage for RLE; some encoders leave it zero. */
    patched = u32_alloc(size);
    if (!patched) return (HANDLE)(uintptr_t)u32_fail(8);
    w32_copy(patched, dib, size);
    w32_put32(patched + 20, rle);
    dib = patched;
  }
  /* A new memory DC selects a 1x1 monochrome bitmap. CreateDIBitmap
   * inherits that depth: retain it for monochrome loads, use the screen
   * DC for ordinary colour loads. Same-size 1-bpp input keeps its indices. */
  BOOL mono=(flags & 1u) || dib_monochrome(dib,&d);
  DWORD dc = mono ? g->memory_dc(0) : g->display_dc ? g->display_dc() : 0;
  if (!dc) { if (patched) u32_free(patched); return (HANDLE)(uintptr_t)u32_fail(120); }
  DWORD bitmap = g->dib_bitmap(dc, dib, 4, dib + at, dib, 0);
  g->delete_dc(dc);
  if (patched) u32_free(patched);
  return (HANDLE)(uintptr_t)bitmap;
}
/* fx-followups1: LR_LOADTRANSPARENT / LR_LOADMAP3DCOLORS as Wine 10.0
 * dlls/user32/cursoricon.c DIB_FixColorsToLoadflags (called by BITMAP_Load on
 * the DIB's header and colour table before StretchDIBits/CreateDIBSection).
 * Microsoft LoadImage: "LR_LOADTRANSPARENT: Retrieves the color value of the
 * first pixel in the image and replaces the corresponding entry in the color
 * table with the default window color (COLOR_WINDOW). All pixels in the image
 * that use that entry become the default window color. This value applies
 * only to images that have corresponding color tables... If fuLoad includes
 * both LR_LOADTRANSPARENT and LR_LOADMAP3DCOLORS, LR_LOADTRANSPARENT takes
 * precedence. However, the color table entry is replaced with COLOR_3DFACE
 * rather than COLOR_WINDOW." "LR_LOADMAP3DCOLORS: Searches the color table for
 * the image and replaces the following shades of gray with the corresponding
 * 3-D color: Dk Gray RGB(128,128,128) COLOR_3DSHADOW; Gray RGB(192,192,192)
 * COLOR_3DFACE; Lt Gray RGB(223,223,223) COLOR_3DLIGHT."
 * Wine reads the "first pixel" as the byte at the end of the colour table
 * (info + bitmap_info_size), shifted to the index of the top bits for 1 and
 * 4 bpp, and leaves the table untouched (including the 3-D mapping) when that
 * index is not below the colour count. Images above 8 bpp are not changed. */
#define U32_LR_LOADTRANSPARENT 0x20u
#define U32_LR_LOADMAP3DCOLORS 0x1000u
static void dib_fix_colors(uint8_t *dib, DWORD size, const struct dib_layout *d,
                           UINT flags) {
  if (d->bpp > 8)
    return;
  DWORD window = GetSysColor(5), shadow = GetSysColor(16),
        face = GetSysColor(15), light = GetSysColor(22);
  unsigned colors = d->colors;
  if (flags & U32_LR_LOADTRANSPARENT) {
    unsigned pix = d->offset < size ? dib[d->offset] : 0;
    if (d->bpp == 1)
      pix >>= 7;
    else if (d->bpp == 4)
      pix >>= 4;
    if (pix >= colors)
      return;
    DWORD c = flags & U32_LR_LOADMAP3DCOLORS ? face : window;
    uint8_t *e = dib + d->table + pix * d->entry;
    e[0] = (uint8_t)(c >> 16);
    e[1] = (uint8_t)(c >> 8);
    e[2] = (uint8_t)c;
  }
  if (flags & U32_LR_LOADMAP3DCOLORS)
    for (unsigned i = 0; i < colors; i++) {
      uint8_t *e = dib + d->table + i * d->entry;
      DWORD c = e[2] | (DWORD)e[1] << 8 | (DWORD)e[0] << 16, to = c;
      if (c == 0x808080u)
        to = shadow;
      else if (c == 0xc0c0c0u)
        to = face;
      else if (c == 0xdfdfdfu)
        to = light;
      e[0] = (uint8_t)(to >> 16);
      e[1] = (uint8_t)(to >> 8);
      e[2] = (uint8_t)to;
    }
}
static HANDLE dib_to_bitmap(const uint8_t *dib, DWORD size, DWORD bits_off, UINT flags,
                            int cx, int cy) {
  if (flags & (U32_LR_LOADTRANSPARENT | U32_LR_LOADMAP3DCOLORS)) {
    struct dib_layout d;
    uint32_t at, rle;
    if (bmp_dib_admit(dib, size, bits_off, &d, &at, &rle) && d.bpp <= 8) {
      uint8_t *fixed = u32_alloc(size);
      if (!fixed)
        return (HANDLE)(uintptr_t)u32_fail(8);
      w32_copy(fixed, dib, size);
      dib_fix_colors(fixed, size, &d, flags);
      HANDLE h = dib_to_bitmap_fixed(fixed, size, bits_off, flags, cx, cy);
      u32_free(fixed);
      return h;
    }
  }
  return dib_to_bitmap_fixed(dib, size, bits_off, flags, cx, cy);
}
HANDLE W32API LoadBitmapA(HINSTANCE instance, const char *name) {
  U32_GUARD;
  if (!instance)
    return (HANDLE)(uintptr_t)u32_fail(1814);
  DWORD size = 0;
  const uint8_t *dib = u32_resource(instance, name, 2, &size);
  if (!dib)
    return (HANDLE)(uintptr_t)u32_fail(1814);
  return dib_to_bitmap(dib, size, 0, 0, 0, 0);
}
static HANDLE resource_bitmap(HINSTANCE instance, const char *name, UINT flags,
                              int cx, int cy) {
  if (!instance)
    return (HANDLE)(uintptr_t)u32_fail(1814);
  DWORD size = 0;
  const uint8_t *dib = u32_resource(instance, name, 2, &size);
  if (!dib)
    return (HANDLE)(uintptr_t)u32_fail(1814);
  return dib_to_bitmap(dib, size, 0, flags, cx, cy);
}
static HANDLE bitmap_file(const char *path, UINT flags, int cx, int cy) {
  HANDLE file = CreateFileA(path, 0x80000000u, 1, 0, 3, 0, 0);
  if (!file || file == (HANDLE)(intptr_t)-1)
    return (HANDLE)(uintptr_t)u32_fail(2);
  DWORD cap = 1u << 16, n = 0;
  uint8_t *data = u32_alloc(cap);
  for (BOOL more = data != 0; more;) {
    DWORD got = 0;
    if (n == cap) {
      uint8_t *bigger = cap < (8u << 20) ? u32_alloc(cap * 2) : 0;
      if (!bigger) {
        u32_free(data);
        data = 0;
        break;
      }
      w32_copy(bigger, data, n);
      u32_free(data);
      data = bigger;
      cap *= 2;
    }
    more = ReadFile(file, data + n, cap - n, &got, 0) && got;
    n += got;
  }
  CloseHandle(file);
  HANDLE h = 0;
  /* BITMAPFILEHEADER: 'BM', size, reserved, bfOffBits; then the DIB. */
  DWORD dib_bytes, bits_off;
  if (data && bmp_file_frame(data, n, &dib_bytes, &bits_off)) {
    /* Realign the DIB that follows the 14-byte file header. */
    for (DWORD i = BMP_FILE_HEADER; i < n; i++)
      data[i - BMP_FILE_HEADER] = data[i];
    h = dib_to_bitmap(data, dib_bytes, bits_off, flags, cx, cy);
  }
  else
    u32_fail(13);
  u32_free(data);
  return h;
}
HANDLE W32API LoadImageA(HINSTANCE instance, const char *name, UINT type,
                         int cx, int cy, UINT flags) {
  U32_GUARD;
  /* CUR/ANI files are resampled by the bounded cursor core; bitmaps with a
   * requested size are stretched as Wine's BITMAP_Load does (fx-ddraw8b). */
  if (type == 0)
    return flags & 0x10 ? bitmap_file(name, flags, cx, cy)
           : (flags & (1u /* LR_MONOCHROME */ | U32_LR_CREATEDIBSECTION | U32_LR_LOADTRANSPARENT |
                       U32_LR_LOADMAP3DCOLORS)) || cx || cy
               ? resource_bitmap(instance, name, flags, cx, cy)
               : LoadBitmapA(instance, name);
  /* fx-rtfm round 3: stand-alone .ico/.cur/.ani files (icons.c u32_image_file, Wine CURSORICON_LoadFromFile). */
  if ((flags & 0x10) && (type == 1 || type == 2))
    return u32_image_file(name, cx, cy, flags, type == 2);
  if (type == 1)
    return LoadIconA(instance, name);
  if (type == 2)
    return LoadCursorA(instance, name);
  return (HANDLE)(uintptr_t)u32_fail(87);
}

/* ---- template parser ------------------------------------------------------ */
struct reader {
  const uint8_t *p;
  DWORD n, at;
  BOOL bad;
};
static UINT r16(struct reader *r) {
  if (r->bad || r->at + 2 > r->n) {
    r->bad = 1;
    return 0;
  }
  UINT v = w32_u16(r->p + r->at);
  r->at += 2;
  return v;
}
static DWORD r32(struct reader *r) {
  UINT lo = r16(r), hi = r16(r);
  return lo | ((DWORD)hi << 16);
}
static void align4(struct reader *r) {
  r->at = (r->at + 3) & ~3u;
  if (r->at > r->n)
    r->bad = 1;
}
static void r_string(struct reader *r, char *out, UINT cap) {
  UINT n = 0;
  for (;;) {
    UINT c = r16(r);
    if (r->bad || !c)
      break;
    if (n + 1 < cap) {
      int a = u32_ansi(c);
      out[n++] = (char)(a >= 0 ? a : '?');
    }
  }
  out[n] = 0;
}
static void r_name(struct reader *r, char *out, UINT cap, UINT *ordinal) {
  *ordinal = 0;
  out[0] = 0;
  if (r->bad || r->at + 2 > r->n) {
    r->bad = 1;
    return;
  }
  UINT first = w32_u16(r->p + r->at);
  if (first == 0) {
    r->at += 2;
    return;
  }
  if (first == 0xffff) {
    r->at += 2;
    *ordinal = r16(r);
    return;
  }
  r_string(r, out, cap);
}
static const char *const atoms[] = {"BUTTON",    "EDIT",    "STATIC",
                                    "LISTBOX",   "SCROLLBAR", "COMBOBOX"};
BOOL u32_template_parse(const void *data, DWORD size, struct u32_template *t) {
  struct reader r = {data, size, 0, 0};
  w32_fill(t, 0, sizeof(*t));
  if (!data || size < 18)
    return 0;
  t->extended = w32_u16(data) == 1 && w32_u16((const uint8_t *)data + 2) == 0xffff;
  UINT count;
  if (t->extended) {
    r.at = 4;
    t->help = r32(&r);
    t->ex = r32(&r);
    t->style = r32(&r);
  } else {
    t->style = r32(&r);
    t->ex = r32(&r);
  }
  count = r16(&r);
  t->x = (int16_t)r16(&r);
  t->y = (int16_t)r16(&r);
  t->cx = (int16_t)r16(&r);
  t->cy = (int16_t)r16(&r);
  r_name(&r, t->menu, sizeof(t->menu), &t->menu_ordinal);
  UINT class_ordinal;
  r_name(&r, t->klass, sizeof(t->klass), &class_ordinal);
  /* A class ordinal names a registered atom; only the dialog class itself
   * (atom 32770, "#32770") is meaningful for dialog templates. */
  if (class_ordinal)
    u32_strcpy(t->klass, sizeof(t->klass), U32_DIALOG_CLASS);
  r_string(&r, t->title, sizeof(t->title));
  /* Font data is present exactly when DS_SETFONT is set (DS_SHELLFONT
   * includes it). */
  if (t->style & DS_SETFONT) {
    t->has_font = 1;
    t->point = (int16_t)r16(&r);
    if (t->extended) {
      t->weight = r16(&r);
      UINT pair = r16(&r);
      t->italic = (pair & 0xff) != 0;
      t->charset = (uint8_t)(pair >> 8);
    }
    r_string(&r, t->face, sizeof(t->face));
  }
  if (r.bad || count > U32_TEMPLATE_ITEMS || t->cx < 0 || t->cy < 0)
    return 0;
  for (UINT i = 0; i < count; i++) {
    struct u32_template_item *it = &t->items[i];
    align4(&r);
    if (t->extended) {
      it->help = r32(&r);
      it->ex = r32(&r);
      it->style = r32(&r);
    } else {
      it->style = r32(&r);
      it->ex = r32(&r);
    }
    it->x = (int16_t)r16(&r);
    it->y = (int16_t)r16(&r);
    it->cx = (int16_t)r16(&r);
    it->cy = (int16_t)r16(&r);
    it->id = t->extended ? r32(&r) : r16(&r);
    UINT atom;
    r_name(&r, it->klass, sizeof(it->klass), &atom);
    if (atom) {
      if (atom < 0x80 || atom > 0x85) {
        r.bad = 1;
        break;
      }
      u32_strcpy(it->klass, sizeof(it->klass), atoms[atom - 0x80]);
    }
    if (!it->klass[0])
      r.bad = 1;
    r_name(&r, it->text, sizeof(it->text), &it->text_ordinal);
    UINT extra = r16(&r);
    if (r.bad)
      break;
    if (extra) {
      if (r.at + extra > r.n) {
        r.bad = 1;
        break;
      }
      /* lpCreateParams points at the size word, as Win32 passes it. */
      it->data = r.p + r.at - 2;
      it->data_bytes = extra;
      r.at += extra;
    }
  }
  if (r.bad)
    return 0;
  t->count = count;
  return 1;
}

/* ---- base units ------------------------------------------------------------ */
LONG W32API GetDialogBaseUnits(void) {
  U32_GUARD;
  const struct u32_font_info *f = u32_font_info(0);
  return (LONG)((uint16_t)f->base_x | ((uint32_t)(uint16_t)f->base_y << 16));
}
static void base_units(HWND h, int *x, int *y) {
  struct dialog *d = dialog(h);
  if (d) {
    *x = d->base_x;
    *y = d->base_y;
    return;
  }
  const struct u32_font_info *f = u32_font_info(0);
  *x = f->base_x;
  *y = f->base_y;
}
BOOL W32API MapDialogRect(HWND h, RECT *r) {
  U32_GUARD;
  if (!r || !dialog(h))
    return u32_fail(1400);
  int x, y;
  base_units(h, &x, &y);
  r->left = u32_muldiv(r->left, x, 4);
  r->right = u32_muldiv(r->right, x, 4);
  r->top = u32_muldiv(r->top, y, 8);
  r->bottom = u32_muldiv(r->bottom, y, 8);
  return 1;
}

/* ---- tab order, groups and focus ----------------------------------------------
 * The tab order is the z-order, top first (Microsoft Learn, "Dialog Box
 * Programming Considerations": GetNextDlgTabItem follows the z-order; Wine
 * 10.0 user32/dialog.c DIALOG_GetNextTabItem walks GW_HWNDNEXT). Template
 * controls are on top in template order, since CreateWindowEx puts each new
 * child at the bottom (fx-bc-w32q round 6). */
static UINT children(HWND parent, HWND *out, UINT cap) {
  UINT n = 0;
  for (UINT i = 0; i < U32_WINDOWS && n < cap; i++) {
    struct u32_window *w = &u32_windows[i];
    if (w->handle && w->parent == parent && (w->style & WS_CHILD))
      out[n++] = w->handle;
  }
  for (UINT i = 1; i < n; i++)
    for (UINT j = i; j > 0; j--) {
      struct u32_window *a = u32_window(out[j - 1]), *b = u32_window(out[j]);
      if (b->z <= a->z)
        break;
      HWND t = out[j - 1];
      out[j - 1] = out[j];
      out[j] = t;
    }
  return n;
}
/* Flattened tab order, descending into WS_EX_CONTROLPARENT children. */
static UINT flatten(HWND parent, HWND *out, UINT n, UINT cap, UINT depth) {
  HWND list[U32_WINDOWS];
  UINT count = children(parent, list, U32_WINDOWS);
  for (UINT i = 0; i < count && n < cap; i++) {
    struct u32_window *w = u32_window(list[i]);
    if ((w->exstyle & WS_EX_CONTROLPARENT) && depth < 8) {
      if ((w->style & WS_VISIBLE) && !(w->style & WS_DISABLED))
        n = flatten(list[i], out, n, cap, depth + 1);
    } else
      out[n++] = list[i];
  }
  return n;
}
/* The control's own state decides; hidden or disabled control-parent
 * containers are already skipped by flatten(). */
static BOOL usable(HWND h) {
  struct u32_window *w = u32_window(h);
  return w && (w->style & WS_VISIBLE) && !(w->style & WS_DISABLED);
}
/* fx-xprocwin round 2: another process's dialog. Its controls and their
 * styles come from the window server in the same order (top of the stacking
 * order first), WS_EX_CONTROLPARENT containers flattened as above; Wine 10.0
 * user32/dialog.c DIALOG_GetNextTabItem walks GetWindow/GetWindowLong, which
 * answer for any process's window. */
static UINT flatten_foreign(HWND parent, HWND *out, DWORD *styles, UINT n, UINT cap, UINT depth) {
  struct u32_tree t;
  if (!u32_tree_read(parent, 0, &t))
    return n;
  for (UINT i = 0; i < t.count && n < cap; i++) {
    const struct w32r_window *v = &t.items[i].v;
    if ((v->exstyle & WS_EX_CONTROLPARENT) && depth < 8) {
      if ((v->flags & WS_VISIBLE) && !(v->flags & WS_DISABLED))
        n = flatten_foreign(u32_hwnd_of(v->hwnd), out, styles, n, cap, depth + 1);
    } else {
      out[n] = u32_hwnd_of(v->hwnd);
      styles[n++] = v->flags;
    }
  }
  u32_tree_free(&t);
  return n;
}
static HWND foreign_tab_item(HWND dlg, HWND ctl, BOOL previous) {
  HWND *list = u32_alloc(U32_WINDOWS * (sizeof(HWND) + sizeof(DWORD)));
  if (!list)
    return (HWND)(uintptr_t)u32_fail(8);
  DWORD *styles = (DWORD *)(list + U32_WINDOWS);
  UINT n = flatten_foreign(dlg, list, styles, 0, U32_WINDOWS, 0);
  HWND found = n ? ctl : 0;
  int start = -1;
  for (UINT i = 0; i < n; i++)
    if (list[i] == ctl)
      start = (int)i;
  for (UINT k = 1; k <= n; k++) {
    int i = start < 0 ? (previous ? (int)n - (int)k : (int)k - 1)
                      : (int)(((int)start + (previous ? -(int)k : (int)k) + (int)n * 2) % (int)n);
    if ((styles[i] & (WS_TABSTOP | WS_VISIBLE | WS_DISABLED)) == (WS_TABSTOP | WS_VISIBLE)) {
      found = list[i];
      break;
    }
  }
  u32_free(list);
  return found;
}
HWND W32API GetNextDlgTabItem(HWND dlg, HWND ctl, BOOL previous) {
  U32_GUARD;
  if (!IsWindow(dlg))
    return (HWND)(uintptr_t)u32_fail(1400);
  if (!u32_window(dlg))
    return foreign_tab_item(dlg, ctl, previous);
  HWND list[U32_WINDOWS];
  UINT n = flatten(dlg, list, 0, U32_WINDOWS, 0);
  if (!n)
    return 0;
  int start = -1;
  for (UINT i = 0; i < n; i++)
    if (list[i] == ctl)
      start = (int)i;
  for (UINT k = 1; k <= n; k++) {
    int i = start < 0 ? (previous ? (int)n - (int)k : (int)k - 1)
                      : (int)(((int)start + (previous ? -(int)k : (int)k) +
                               (int)n * 2) %
                              (int)n);
    struct u32_window *w = u32_window(list[i]);
    if (w && (w->style & WS_TABSTOP) && usable(list[i]))
      return list[i];
  }
  return ctl;
}
/* fx-xprocwin round 3: GetNextDlgGroupItem of another process's dialog, by
 * the same rule as below over the window server's controls and styles
 * (flatten_foreign; Wine 10.0 user32/dialog.c GetNextDlgGroupItem walks
 * GetWindow/GetWindowLong, which answer for any process's window). */
static HWND foreign_group_item(HWND dlg, HWND ctl, BOOL previous) {
  HWND *list = u32_alloc(U32_WINDOWS * (sizeof(HWND) + sizeof(DWORD)));
  if (!list)
    return (HWND)(uintptr_t)u32_fail(8);
  DWORD *styles = (DWORD *)(list + U32_WINDOWS);
  UINT n = flatten_foreign(dlg, list, styles, 0, U32_WINDOWS, 0);
  HWND found = 0;
  int at = -1;
  for (UINT i = 0; i < n; i++)
    if (list[i] == ctl)
      at = (int)i;
  if (at < 0) {
    for (UINT k = 0; k < n && !found; k++) {
      UINT i = previous ? n - 1 - k : k;
      if ((styles[i] & (WS_VISIBLE | WS_DISABLED)) == WS_VISIBLE)
        found = list[i];
    }
    u32_free(list);
    return found;
  }
  int first = at, last = at;
  while (first > 0 && !(styles[first] & WS_GROUP))
    first--;
  while (last + 1 < (int)n && !(styles[last + 1] & WS_GROUP))
    last++;
  int size = last - first + 1;
  found = ctl;
  for (int k = 1; k < size; k++) {
    int i = first + ((at - first + (previous ? -k : k)) % size + size) % size;
    if ((styles[i] & (WS_VISIBLE | WS_DISABLED)) == WS_VISIBLE) {
      found = list[i];
      break;
    }
  }
  u32_free(list);
  return found;
}
HWND W32API GetNextDlgGroupItem(HWND dlg, HWND ctl, BOOL previous) {
  U32_GUARD;
  if (!IsWindow(dlg))
    return (HWND)(uintptr_t)u32_fail(1400);
  if (!u32_window(dlg))
    return foreign_group_item(dlg, ctl, previous);
  HWND list[U32_WINDOWS];
  UINT n = flatten(dlg, list, 0, U32_WINDOWS, 0);
  int at = -1;
  for (UINT i = 0; i < n; i++)
    if (list[i] == ctl)
      at = (int)i;
  if (at < 0) {
    for (UINT k = 0; k < n; k++) {
      HWND candidate = list[previous ? n - 1 - k : k];
      if (usable(candidate)) return candidate;
    }
    return 0;
  }
  int first = at, last = at;
  while (first > 0 && !(u32_window(list[first])->style & WS_GROUP))
    first--;
  while (last + 1 < (int)n && !(u32_window(list[last + 1])->style & WS_GROUP))
    last++;
  int size = last - first + 1;
  for (int k = 1; k < size; k++) {
    int i = first + ((at - first + (previous ? -k : k)) % size + size) % size;
    if (usable(list[i]))
      return list[i];
  }
  return ctl;
}
HWND u32_dialog_of(HWND h) {
  for (struct u32_window *w = u32_window(h); w; w = u32_window(w->parent)) {
    if (w->dialog && !(w->exstyle & WS_EX_CONTROLPARENT && w->style & WS_CHILD &&
                       !w->dialog))
      return w->handle;
    if (!(w->style & WS_CHILD))
      break;
  }
  for (struct u32_window *w = u32_window(h); w; w = u32_window(w->parent))
    if (w->dialog)
      return w->handle;
  return 0;
}
static UINT dlg_code(HWND h, MSG *m) {
  return (UINT)SendMessageA(h, WM_GETDLGCODE, m ? m->wParam : 0, (LPARAM)m);
}
static HWND find_default(HWND dlg, UINT id) {
  HWND list[U32_WINDOWS];
  UINT n = flatten(dlg, list, 0, U32_WINDOWS, 0);
  for (UINT i = 0; i < n; i++)
    if (u32_window(list[i])->id == id)
      return list[i];
  return 0;
}
static void set_button(HWND h, BOOL defaulted) {
  struct u32_window *w = u32_window(h);
  if (!w)
    return;
  UINT type = w->style & 15;
  if ((type == BS_DEFPUSHBUTTON) == !!defaulted)
    return;
  SendMessageA(h, BM_SETSTYLE,
               (w->style & 0xfff0u) |
                   (defaulted ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
               1);
}
/* Focus change with the classic default-button transfer. */
void u32_dialog_focus(HWND dlg, HWND target) {
  if (!target || !IsWindow(target))
    return;
  UINT code = dlg_code(target, 0);
  HWND list[U32_WINDOWS];
  UINT n = flatten(dlg, list, 0, U32_WINDOWS, 0);
  struct dialog *d = dialog(dlg);
  UINT defid = d ? d->defid : 0;
  if (code & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)) {
    for (UINT i = 0; i < n; i++)
      if (list[i] != target && (dlg_code(list[i], 0) & DLGC_DEFPUSHBUTTON))
        set_button(list[i], 0);
    set_button(target, 1);
  } else {
    for (UINT i = 0; i < n; i++) {
      UINT c = dlg_code(list[i], 0);
      if (c & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON))
        set_button(list[i], defid && u32_window(list[i])->id == defid);
    }
  }
  if (code & DLGC_HASSETSEL)
    SendMessageA(target, EM_SETSEL, 0, -1);
  SetFocus(target);
  if ((d = dialog(dlg)))
    d->focus = target;
}

/* ---- dialog creation ------------------------------------------------------- */
static HFONT dialog_font(const struct u32_template *t) {
  const struct u32_graphics *g = u32_graphics();
  if (!g || !g->font_indirect)
    return 0;
  if (!t->has_font)
    return (t->style & DS_FIXEDSYS) && g->stock
               ? (HFONT)(uintptr_t)g->stock(16)
               : 0;
  if (t->point == 0x7fff)
    return 0;
  struct u32_logfont lf = {0};
  lf.height = -u32_muldiv(t->point, 96, 72);
  lf.weight = t->weight;
  lf.italic = (uint8_t)t->italic;
  lf.charset = t->extended ? t->charset : 1;
  u32_strcpy(lf.face, sizeof(lf.face), t->face);
  return (HFONT)(uintptr_t)g->font_indirect(&lf);
}
HWND u32_dialog_create(HINSTANCE instance, const struct u32_template *t,
                       HWND owner, DLGPROC proc, LPARAM param, BOOL modal) {
  return u32_dialog_create_ex(instance, t, owner, proc, param, modal, 0);
}
HWND u32_dialog_create_ex(HINSTANCE instance, const struct u32_template *t,
                          HWND owner, DLGPROC proc, LPARAM param, BOOL modal,
                          BOOL wide) {
  u32_controls_register();
  HFONT font = dialog_font(t);
  BOOL owns_font = font && t->has_font;
  const struct u32_font_info *f = u32_font_info(font);
  int bx = f->base_x, by = f->base_y;
  DWORD style = t->style, ex = t->ex;
  if (style & DS_MODALFRAME)
    ex |= WS_EX_DLGMODALFRAME;
  if (style & DS_CONTEXTHELP)
    ex |= WS_EX_CONTEXTHELP; /* G15: the "?" caption button */
  if (style & DS_CONTROL) {
    style = (style & ~(WS_CAPTION | 0x80000u | WS_POPUP)) | WS_CHILD;
    ex |= WS_EX_CONTROLPARENT;
  }
  HANDLE menu = 0;
  if (!(style & WS_CHILD) && (t->menu[0] || t->menu_ordinal))
    menu = LoadMenuA(instance, t->menu_ordinal
                                   ? (const char *)(uintptr_t)t->menu_ordinal
                                   : t->menu);
  RECT r = {u32_muldiv(t->x, bx, 4), u32_muldiv(t->y, by, 8), 0, 0};
  r.right = r.left + u32_muldiv(t->cx, bx, 4);
  r.bottom = r.top + u32_muldiv(t->cy, by, 8);
  AdjustWindowRectEx(&r, style, menu != 0, ex);
  int width = r.right - r.left, height = r.bottom - r.top;
  if (style & WS_CHILD) {
    /* Template coordinates are relative to the parent's client area. */
  } else if (style & DS_CENTER) {
    RECT work = {0, 0, GetSystemMetrics(0), GetSystemMetrics(1)};
    SystemParametersInfoA(48, 0, &work, 0);
    r.left = work.left + (work.right - work.left - width) / 2;
    r.top = work.top + (work.bottom - work.top - height) / 2;
  } else if (!(style & DS_ABSALIGN) && owner) {
    POINT o = {0, 0};
    ClientToScreen(owner, &o);
    r.left += o.x;
    r.top += o.y;
  }
  if (!(style & WS_CHILD)) {
    int sw = GetSystemMetrics(0), sh = GetSystemMetrics(1);
    if (r.left + width > sw)
      r.left = sw - width;
    if (r.top + height > sh)
      r.top = sh - height;
    if (r.left < 0)
      r.left = 0;
    if (r.top < 0)
      r.top = 0;
  }
  const char *klass = t->klass[0] ? t->klass : U32_DIALOG_CLASS;
  HWND h = CreateWindowExA(ex | (modal && !(style & WS_CHILD) ? U32_EX_MODAL_PROMPT : 0), klass, t->title,
                           style & ~WS_VISIBLE, r.left, r.top, width, height, owner, menu, instance, 0);
  if (!h) {
    if (owns_font)
      u32_graphics()->delete_object(U32_PTR(font));
    if (menu)
      DestroyMenu(menu);
    return 0;
  }
  struct u32_window *w = u32_window(h);
  struct dialog *d = u32_alloc(sizeof(*d));
  if (!d) {
    DestroyWindow(h);
    return 0;
  }
  w32_fill(d, 0, sizeof(*d));
  d->proc = proc;
  d->unicode = !!wide;
  /* f5-20B: a dialog created by a W function is a Unicode window whose
   * procedure is DefDlgProcW (IsWindowUnicode, GetWindowLongW). */
  if (wide && w->proc == u32_dialog_proc) {
    w->proc = DefDlgProcW;
    w->unicode = 1;
  }
  d->font = font;
  d->owns_font = owns_font;
  d->base_x = bx;
  d->base_y = by;
  d->modal = modal;
  d->diagnostic_kind = t->diagnostic_kind ? t->diagnostic_kind : modal ? CIUKI_W32_UI_DIALOG : CIUKI_W32_UI_CREATE;
  d->initializing = 1;
  d->menu = menu;
  d->owns_menu = menu != 0;
  w->dialog = d;
  if (!(style & WS_CHILD)) { /* fx-wormsplay: watched until shown */
    w->hidden_since = u32_ticks() | 1u;
    struct u32_thread *self = u32_thread();
    if (self)
      self->idle_checks = self->idle_found = 0;
  }
  /* fx-w32first: the controls of the template are created as one unit; their
   * directory updates are sent together before WM_INITDIALOG (u32_sync_end). */
  BOOL held = u32_sync_begin();
  if (font)
    SendMessageA(h, WM_SETFONT, (WPARAM)font, 0);
  for (UINT i = 0; i < t->count && IsWindow(h); i++) {
    const struct u32_template_item *it = &t->items[i];
    /* fx-mdi: the dialog manager's controls do not send WM_PARENTNOTIFY
     * (Wine 10.0 user32/dialog.c DIALOG_CreateControls32). */
    DWORD cs = it->style | WS_CHILD, cex = it->ex | WS_EX_NOPARENTNOTIFY;
    BOOL edit_like = !u32_stricmp(it->klass, "EDIT") ||
                     !u32_stricmp(it->klass, "LISTBOX") ||
                     !u32_stricmp(it->klass, "COMBOBOX");
    if (edit_like && (cs & WS_BORDER)) {
      cs &= ~WS_BORDER;
      cex |= WS_EX_CLIENTEDGE;
    }
    int x = u32_muldiv(it->x, bx, 4), y = u32_muldiv(it->y, by, 8),
        cx = u32_muldiv(it->cx, bx, 4), cy = u32_muldiv(it->cy, by, 8);
    HWND c = CreateWindowExA(cex, it->klass, it->text, cs, x, y, cx, cy, h,
                             (HANDLE)(uintptr_t)it->id, instance,
                             (void *)(uintptr_t)it->data);
    if (!c) {
      if (t->style & DS_NOFAILCREATE)
        continue;
      u32_sync_end(held);
      DestroyWindow(h);
      return 0;
    }
    /* fx-bc-w32q round 6: each control goes to the bottom of the z-order
     * when CreateWindowEx creates it, as every child window does, so the
     * template order is the z-order and the tab order (first control on
     * top). */
    if (it->text_ordinal) {
      UINT type = cs & SS_TYPEMASK;
      if (!u32_stricmp(it->klass, "STATIC") && type == SS_ICON) {
        HICON icon = LoadIconA(instance, (const char *)(uintptr_t)it->text_ordinal);
        if (icon)
          SendMessageA(c, STM_SETICON, (WPARAM)icon, 0);
      }
      if (!u32_stricmp(it->klass, "STATIC") && type == SS_BITMAP) {
        HANDLE bitmap =
            LoadBitmapA(instance, (const char *)(uintptr_t)it->text_ordinal);
        if (bitmap)
          SendMessageA(c, STM_SETIMAGE, 0, (LPARAM)bitmap);
      }
    }
    if (font)
      SendMessageA(c, WM_SETFONT, (WPARAM)font, 0);
    if ((d = dialog(h)) && !d->defid && !u32_stricmp(it->klass, "BUTTON") &&
        (cs & 15) == BS_DEFPUSHBUTTON)
      d->defid = it->id;
  }
  u32_sync_end(held);
  if (!IsWindow(h))
    return 0;
  HWND first = GetNextDlgTabItem(h, 0, 0);
  /* TRUE asks the dialog manager to focus wParam's control; FALSE leaves
   * the focus the procedure chose. */
  BOOL set_focus = 0;
  if (SendMessageA(h, WM_INITDIALOG, (WPARAM)first, param) && IsWindow(h)) {
    HWND target = IsWindow(first) ? first : GetNextDlgTabItem(h, 0, 0);
    if ((d = dialog(h)))
      d->focus = target;
    set_focus = 1;
  }
  if (!IsWindow(h))
    return 0;
  if ((d = dialog(h))) d->initializing = 0;
  if ((w = u32_window(h)) && (w->style & WS_VISIBLE) && d && !d->ended)
    u32_dialog_log(w, 1, 0);
  if ((t->style & WS_VISIBLE) && !(GetWindowLongA(h, GWL_STYLE) & WS_VISIBLE)) {
    ShowWindow(h, 5);
    UpdateWindow(h);
  }
  if (set_focus && (d = dialog(h)) && d->focus && IsWindow(d->focus))
    u32_dialog_focus(h, d->focus);
  return h;
}
HWND u32_dialog_from(HINSTANCE instance, const void *data, DWORD size,
                     HWND owner, DLGPROC proc, LPARAM param, BOOL modal,
                     BOOL wide) {
  struct u32_template *t = u32_alloc(sizeof(*t));
  if (!t)
    return (HWND)(uintptr_t)u32_fail(8);
  HWND h = 0;
  if (!u32_template_parse(data, size, t))
    u32_fail(1812);
  else {
    if (modal)
      t->style |= WS_VISIBLE;
    h = u32_dialog_create_ex(instance, t, owner, proc, param, modal, wide);
  }
  u32_free(t);
  return h;
}
HWND W32API w32_create_dialog(HINSTANCE instance, const void *data,
                              DWORD size, HWND owner, DLGPROC proc,
                              LPARAM param) {
  U32_GUARD;
  return u32_dialog_from(instance, data, size, owner, proc, param, 0, 0);
}
HWND W32API CreateDialogIndirectParamA(HINSTANCE instance,
                                       const DLGTEMPLATE *t, HWND owner,
                                       DLGPROC proc, LPARAM param) {
  U32_GUARD;
  return u32_dialog_from(instance, t, TEMPLATE_MAX, owner, proc, param, 0, 0);
}
HWND W32API CreateDialogIndirectA(HINSTANCE i, const DLGTEMPLATE *t, HWND o,
                                  DLGPROC p) {
  return CreateDialogIndirectParamA(i, t, o, p, 0);
}
HWND W32API CreateDialogParamA(HINSTANCE instance, const char *name,
                               HWND owner, DLGPROC proc, LPARAM param) {
  U32_GUARD;
  DWORD size = 0;
  const void *data = u32_resource(instance, name, 5, &size);
  if (!data)
    return (HWND)(uintptr_t)u32_fail(1812);
  return u32_dialog_from(instance, data, size, owner, proc, param, 0, 0);
}
HWND W32API CreateDialogA(HINSTANCE i, const char *n, HWND o, DLGPROC p) {
  return CreateDialogParamA(i, n, o, p, 0);
}

/* fx-wormsplay: a top-level dialog that stays hidden while its thread keeps
 * pumping. MFC 4.2's modal loop (CWnd::RunModalLoop with MLF_SHOWONIDLE,
 * and Team17's copy in DXMfc.dll 1000F476h) shows a dialog it created
 * hidden only when PeekMessage(NULL, 0, 0, PM_NOREMOVE) finds the queue
 * empty. Trial upd12q: Worms Armageddon's single-player screen, created after
 * the main menu's EndDialog, never reached the desktop (no show, no
 * placement) while the game kept presenting; the clicks went to windows the
 * dialog's screen did not belong to. One record per dialog, 3 s after its
 * creation, with what USER saw: ShowWindow calls, whether one found
 * WS_VISIBLE already set, the idle checks since the dialog was created, how
 * many found a message and the last messages found. */
void u32_dialog_hidden_check(struct u32_thread *t) {
  DWORD now = u32_ticks();
  if (!t || (int32_t)(now - t->idle_examined) < 500)
    return;
  t->idle_examined = now;
  static UINT records;
  for (UINT i = 0; i < u32_window_end && records < 8; i++) {   /* fx-turncost: the slots in use */
    struct u32_window *w = &u32_windows[i];
    struct dialog *d = w->handle ? w->dialog : 0;
    if (!d || w->tid != t->id || w->parent || !w->hidden_since || w->hidden_reported || w->destroying ||
        d->ended || (int32_t)(now - w->hidden_since) < 3000)
      continue;
    w->hidden_reported = 1;
    records++;
    extern int wsprintfA(char *, const char *, ...);
    char line[200];
    struct u32_window *o = u32_window(w->owner);
    wsprintfA(line,
              "[user32] dialog-hidden hwnd=%u ms=%u shows=%u skipped=%u style=%08x owner=%u owner_enabled=%u "
              "idle_checks=%u found=%u last=%x,%x,%x,%x",
              U32_PTR(w->handle), (UINT)(now - w->hidden_since), w->show_calls, (UINT)w->show_skipped,
              (UINT)w->style, o ? U32_PTR(o->handle) : 0u, o ? (UINT)!(o->style & WS_DISABLED) : 0u,
              t->idle_checks, t->idle_found, t->idle_last[t->idle_found % 4], t->idle_last[(t->idle_found + 3) % 4],
              t->idle_last[(t->idle_found + 2) % 4], t->idle_last[(t->idle_found + 1) % 4]);
    u32_debug_line(line);
  }
}
/* ---- modal loop ----------------------------------------------------------- */
static HWND top_owner(HWND h) {
  struct u32_window *w = u32_window(h);
  while (w && (w->style & WS_CHILD) && w->parent)
    w = u32_window(w->parent);
  return w ? w->handle : 0;
}
intptr_t u32_dialog_run(HWND h, HWND owner) {
  struct dialog *d = dialog(h);
  if (!d)
    return -1;
  d->modal = 1;
  BOOL disabled = 0;
  if (owner && IsWindowEnabled(owner)) {
    EnableWindow(owner, 0);
    disabled = 1;
  }
  MSG msg;
  intptr_t result = -1;
  BOOL quit = 0;
  WPARAM quit_code = 0;
  for (;;) {
    d = dialog(h);
    if (!d || !IsWindow(h))
      break;
    if (d->ended) {
      result = d->result;
      break;
    }
    if (!u32_peek(&msg, 0, 0, 0, 0)) {
      struct u32_window *w = u32_window(h);
      if (w && !(w->style & DS_NOIDLEMSG) && owner)
        SendMessageA(owner, WM_ENTERIDLE, MSGF_DIALOGBOX, (LPARAM)h);
      if (!(d = dialog(h)) || d->ended)
        continue;
    }
    BOOL got = GetMessageA(&msg, 0, 0, 0);
    if ((int)got == -1)
      break;
    if (!got) {
      quit = 1;
      quit_code = msg.wParam;
      break;
    }
    if (!IsDialogMessageA(h, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
    }
  }
  if (disabled && IsWindow(owner))
    EnableWindow(owner, 1);
  if (owner && IsWindow(owner) && IsWindow(h) && GetActiveWindow() == h)
    SetActiveWindow(owner);
  if (IsWindow(h))
    DestroyWindow(h);
  if (quit)
    PostQuitMessage((int)quit_code);
  return result;
}
intptr_t u32_dialog_box(HINSTANCE instance, const void *data, DWORD size,
                        HWND parent, DLGPROC proc, LPARAM param, BOOL wide) {
  HWND owner = top_owner(parent);
  HWND h = u32_dialog_from(instance, data, size, owner, proc, param, 1, wide);
  if (!h) {
    /* q3exec2: installers take any result but Cancel and Back as Next
     * (Installer VISE), so a page that cannot be created is skipped
     * silently; record the first one on the serial log. */
    static volatile uint32_t once;
    if (!__atomic_exchange_n(&once, 1, __ATOMIC_RELAXED))
      w32_diag("warning", "user32.dll", "dialogbox-create-failed");
    return -1;
  }
  return u32_dialog_run(h, owner);
}
intptr_t W32API DialogBoxIndirectParamA(HINSTANCE instance,
                                        const DLGTEMPLATE *t, HWND parent,
                                        DLGPROC proc, LPARAM param) {
  U32_GUARD;
  return u32_dialog_box(instance, t, TEMPLATE_MAX, parent, proc, param, 0);
}
intptr_t W32API DialogBoxIndirectA(HINSTANCE i, const DLGTEMPLATE *t, HWND o,
                                   DLGPROC p) {
  return DialogBoxIndirectParamA(i, t, o, p, 0);
}
intptr_t W32API DialogBoxParamA(HINSTANCE instance, const char *name,
                                HWND parent, DLGPROC proc, LPARAM param) {
  U32_GUARD;
  DWORD size = 0;
  const void *data = u32_resource(instance, name, 5, &size);
  if (!data) {
    u32_fail(1812);
    return -1;
  }
  return u32_dialog_box(instance, data, size, parent, proc, param, 0);
}
intptr_t W32API DialogBoxA(HINSTANCE i, const char *n, HWND o, DLGPROC p) {
  return DialogBoxParamA(i, n, o, p, 0);
}
BOOL W32API EndDialog(HWND h, intptr_t result) {
  U32_GUARD;
  struct dialog *d = dialog(h);
  if (!d)
    return u32_fail(1400);
  d->result = result;
  d->ended = 1;
  /* EndDialog during WM_INITDIALOG still has the initialized controls. */
  d->initializing = 0;
  u32_dialog_log(u32_window(h), 0, (UINT)result);
  /* fx-t23logs (trial boot 58, Half-Life's launcher): Windows ends every
   * dialog box this way, modal or modeless (Wine 10.0 dlls/user32/dialog.c
   * EndDialog, "as done in Windows"): the owner (GWLP_HWNDPARENT) is
   * enabled, the focus moves from a control to the dialog itself, the
   * dialog is hidden by SetWindowPos(SWP_HIDEWINDOW) (no WM_SHOWWINDOW),
   * the active dialog hands the activation to its owner (the desktop picks
   * the next window for an unowned one, as NtUserActivateOtherWindow), and
   * WM_NULL wakes the loop. Only a DialogBox dialog was hidden before:
   * Half-Life runs its Ok/Cancel prompts as modeless dialogs in its own
   * loop; the prompt its IDCANCEL ended (Alt+F4, WM_SYSCOMMAND SC_CLOSE ->
   * WM_CLOSE -> IDCANCEL) stayed on the screen with the keyboard, the
   * desktop's next two Alt+F4 went to it again, and the third opened "This
   * program is not responding"; End Task killed the game. */
  struct u32_window *w = u32_window(h);
  HWND owner = w ? (w->parent ? w->parent : w->owner) : 0;
  if (owner && IsWindow(owner))
    EnableWindow(owner, 1);
  HWND focus = GetFocus();
  if (focus && focus != h && IsChild(h, focus))
    SetFocus(h);
  if (IsWindow(h))
    SetWindowPos(h, 0, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_HIDEWINDOW);
  if (IsWindow(h) && h == GetActiveWindow() && owner && IsWindow(owner) &&
      (w = u32_window(h)) && !w->parent && IsWindowVisible(owner))
    SetForegroundWindow(owner);
  if (IsWindow(h))
    PostMessageA(h, 0, 0, 0);
  return 1;
}

/* ---- DefDlgProc --------------------------------------------------------- */
static BOOL returns_directly(UINT m) {
  return (m >= WM_CTLCOLORMSGBOX && m <= WM_CTLCOLORSTATIC) ||
         m == WM_COMPAREITEM || m == WM_VKEYTOITEM || m == WM_CHARTOITEM ||
         m == WM_QUERYDRAGICON || m == WM_INITDIALOG;
}
static LRESULT dialog_default(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  struct dialog *d = dialog(h);
  switch (m) {
  case WM_ERASEBKGND: {
    RECT r;
    GetClientRect(h, &r);
    HBRUSH b = (HBRUSH)SendMessageA(h, WM_CTLCOLORDLG, wp, (LPARAM)h);
    if (!b)
      b = GetSysColorBrush(COLOR_BTNFACE);
    FillRect((HDC)wp, &r, b);
    return 1;
  }
  case WM_SETFONT:
    if (d)
      d->font = (HFONT)wp;
    return 0;
  case WM_GETFONT:
    return d ? (LRESULT)d->font : 0;
  case DM_GETDEFID:
    return d && d->defid ? (LRESULT)(d->defid | (DC_HASDEFID << 16)) : 0;
  case DM_SETDEFID: {
    /* Wine 10.0 defdlg.c: an ended dialog (DF_END) keeps its default. */
    if (!d || d->ended)
      return 0;
    UINT old = d->defid;
    d->defid = (UINT)wp;
    HWND focus = GetFocus();
    if (!(focus && IsChild(h, focus) &&
          (dlg_code(focus, 0) & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)))) {
      HWND a = old ? find_default(h, old) : 0, b = find_default(h, d->defid);
      if (a)
        set_button(a, 0);
      if (b)
        set_button(b, 1);
    }
    return 1;
  }
  case WM_NEXTDLGCTL: {
    HWND target = (lp & 0xffff)
                      ? (HWND)wp
                      : GetNextDlgTabItem(h, GetFocus(), wp != 0);
    if (target)
      u32_dialog_focus(h, target);
    return 0;
  }
  case WM_CLOSE: {
    HWND cancel = GetDlgItem(h, IDCANCEL);
    if (!cancel || IsWindowEnabled(cancel))
      PostMessageA(h, WM_COMMAND, IDCANCEL | (BN_CLICKED << 16),
                   (LPARAM)cancel);
    return 0;
  }
  case WM_SETFOCUS:
    /* Wine 10.0 defdlg.c DEFDLG_RestoreFocus: "Don't set the focus back to
     * controls if EndDialog is already called" (DF_END); EndDialog moved
     * the focus to the dialog itself. */
    if (d && d->ended)
      return 0;
    /* Restoring the saved focus keeps the edit selection. */
    if (d && d->focus && IsWindow(d->focus) && IsChild(h, d->focus))
      SetFocus(d->focus);
    else {
      HWND first = GetNextDlgTabItem(h, 0, 0);
      if (first)
        u32_dialog_focus(h, first);
    }
    return 0;
  case WM_ACTIVATE:
    if (d && !(wp & 0xffff)) {
      HWND focus = GetFocus();
      if (focus && IsChild(h, focus))
        d->focus = focus;
    } else if (d && !d->ended && d->focus && IsWindow(d->focus) && GetFocus() != d->focus)
      SetFocus(d->focus);
    return 0;
  case WM_SHOWWINDOW:
    if (wp && d && !d->focus) {
      HWND focus = GetFocus();
      if (focus && IsChild(h, focus))
        d->focus = focus;
    }
    return DefWindowProcA(h, m, wp, lp);
  case WM_GETDLGCODE:
    return 0;
  default:
    return DefWindowProcA(h, m, wp, lp);
  }
}
LRESULT W32API DefDlgProcA(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  struct dialog *d = dialog(h);
  if (!d)
    return DefWindowProcA(h, m, wp, lp);
  if (d->proc) {
    d->msgresult = 0;
    intptr_t r = u32_call_proc((WNDPROC)d->proc, d->unicode, 0, h, m, wp, lp);
    d = dialog(h);
    if (r || !d) {
      if (returns_directly(m))
        return r;
      return d ? d->msgresult : r;
    }
  }
  if (m == WM_NCDESTROY) {
    u32_dialog_destroyed(h);
    return DefWindowProcA(h, m, wp, lp);
  }
  return dialog_default(h, m, wp, lp);
}
static LRESULT dialog_default_ansi(void *unused, HWND h, UINT m, WPARAM wp,
                                   LPARAM lp) {
  (void)unused;
  return dialog_default(h, m, wp, lp);
}
LRESULT W32API DefDlgProcW(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  struct dialog *d = dialog(h);
  if (!d)
    return DefWindowProcW(h, m, wp, lp);
  if (d->proc) {
    d->msgresult = 0;
    intptr_t r = u32_call_proc((WNDPROC)d->proc, d->unicode, 1, h, m, wp, lp);
    d = dialog(h);
    if (r || !d) {
      if (returns_directly(m))
        return r;
      return d ? d->msgresult : r;
    }
  }
  if (m == WM_NCDESTROY) {
    u32_dialog_destroyed(h);
    return DefWindowProcW(h, m, wp, lp);
  }
  return u32_convert(0, dialog_default_ansi, 0, h, m, wp, lp);
}
LRESULT W32API u32_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  return DefDlgProcA(h, m, wp, lp);
}
void u32_dialog_destroyed(HWND h) {
  struct u32_window *w = u32_window(h);
  struct dialog *d = w ? w->dialog : 0;
  if (!d)
    return;
  w->dialog = 0;
  const struct u32_graphics *g = u32_graphics();
  if (d->owns_font && d->font && g)
    g->delete_object(U32_PTR(d->font));
  u32_free(d);
}
int u32_dialog_long(HWND h, int index, LONG *value, BOOL set) {
  return u32_dialog_long_ex(h, index, value, set, 0);
}
int u32_dialog_long_ex(HWND h, int index, LONG *value, BOOL set, BOOL wide) {
  struct dialog *d = dialog(h);
  if (!d || (index != DWL_MSGRESULT && index != DWL_DLGPROC &&
             index != DWL_USER))
    return 0;
  LONG old = index == DWL_MSGRESULT ? (LONG)d->msgresult
             : index == DWL_DLGPROC
                 ? (LONG)u32_proc_handle((WNDPROC)d->proc, d->unicode, wide)
                 : d->user;
  if (set) {
    if (index == DWL_MSGRESULT)
      d->msgresult = *value;
    else if (index == DWL_DLGPROC) {
      BOOL proc_wide;
      d->proc = (DLGPROC)u32_proc_decode((uintptr_t)(DWORD)*value, wide,
                                         &proc_wide);
      d->unicode = proc_wide;
    } else
      d->user = *value;
  }
  *value = old;
  return 1;
}

/* ---- IsDialogMessage ---------------------------------------------------- */
UINT u32_mnemonic(const char *s) {
  for (; s && *s; s++)
    if (*s == '&') {
      if (s[1] == '&') {
        s++;
        continue;
      }
      UINT c = (uint8_t)s[1];
      return c >= 'a' && c <= 'z' ? c - 32 : c;
    }
  return 0;
}
static BOOL mnemonic(HWND dlg, UINT ch) {
  if (ch >= 'a' && ch <= 'z')
    ch -= 32;
  HWND list[U32_WINDOWS];
  UINT n = flatten(dlg, list, 0, U32_WINDOWS, 0);
  HWND focus = GetFocus();
  int start = -1;
  for (UINT i = 0; i < n; i++)
    if (list[i] == focus)
      start = (int)i;
  for (UINT k = 1; k <= n; k++) {
    HWND c = list[(UINT)(start + (int)k + (int)n) % n];
    struct u32_window *w = u32_window(c);
    if (!w || !usable(c))
      continue;
    char text[256];
    GetWindowTextA(c, text, sizeof(text));
    UINT code = dlg_code(c, 0);
    if ((code & DLGC_STATIC) && (w->style & SS_NOPREFIX) && !(code & DLGC_BUTTON))
      continue;
    if (u32_mnemonic(text) != ch)
      continue;
    if (code & DLGC_STATIC) {
      /* The control after the label in tab order, skipping statics. */
      int at = -1;
      for (UINT j = 0; j < n; j++)
        if (list[j] == c)
          at = (int)j;
      for (UINT j = 1; j < n; j++) {
        HWND candidate = list[(UINT)(at + (int)j) % n];
        struct u32_window *cw = u32_window(candidate);
        if (usable(candidate) && cw && (cw->style & WS_TABSTOP)) {
          u32_dialog_focus(dlg, candidate);
          return 1;
        }
      }
      return 1;
    }
    if (code & DLGC_BUTTON) {
      UINT type = w->style & 15;
      if (type == BS_GROUPBOX)
        continue;
      u32_dialog_focus(dlg, c);
      SendMessageA(c, BM_CLICK, 0, 0);
      return 1;
    }
    u32_dialog_focus(dlg, c);
    return 1;
  }
  return 0;
}
/* A WM_SYSCHAR that reached DefWindowProc inside a dialog whose loop did not
 * call IsDialogMessage: run the dialog manager's mnemonic search here, so
 * Alt+letter presses the button as it does through IsDialogMessage. */
BOOL u32_dialog_sysmnemonic(HWND h, UINT ch) {
  HWND dlg = u32_dialog_of(h);
  if (!dlg || ch <= ' ' || GetMenu(dlg))
    return 0;
  return mnemonic(dlg, ch);
}
static void press(HWND dlg, UINT id) {
  HWND ctl = GetDlgItem(dlg, (int)id);
  if (ctl && !IsWindowEnabled(ctl)) {
    MessageBeep(0);
    return;
  }
  SendMessageA(dlg, WM_COMMAND, (id & 0xffff) | (BN_CLICKED << 16),
               (LPARAM)ctl);
}
/* A multiline or single-line control inside a dialog that did not see the key
 * through IsDialogMessage: Enter presses the default button, Escape cancels
 * (Wine 10.0 dlls/user32/edit.c EDIT_WM_KeyDown VK_RETURN and VK_ESCAPE,
 * dlls/riched20/txthost.c handle_dialog_enter). Returns 1 when consumed. */
BOOL u32_dialog_control_key(HWND h, UINT vk, BOOL wants_return) {
  HWND dlg = u32_dialog_of(h);
  if (!dlg)
    return 0;
  if (vk == VK_RETURN) {
    if (wants_return || GetKeyState(VK_CONTROL) < 0)
      return 0;
    LRESULT def = SendMessageA(dlg, DM_GETDEFID, 0, 0);
    press(dlg, (def >> 16) == DC_HASDEFID ? (UINT)(def & 0xffff) : IDOK);
    return 1;
  }
  if (vk == VK_ESCAPE) {
    PostMessageA(dlg, WM_CLOSE, 0, 0);
    return 1;
  }
  return 0;
}
/* fx-gap61 G7 (W32-5): the dialog that receives the commands and the focus
 * changes IsDialogMessage generates. A child dialog with DS_CONTROL does not
 * keep them: they go to the first ancestor that is not DS_CONTROL, or whose
 * parent is not a dialog (Wine 10.0 dlls/user32/dialog.c
 * DIALOG_FindMsgDestination: "undocumented behaviour"). A wizard page that
 * is a DS_CONTROL dialog (the NSIS InstallOptions pages, whose own message loop
 * calls IsDialogMessage(page) first and the wizard second) then reaches the
 * wizard's default button and tab order: Enter finishes the Finish page. */
static HWND message_destination(HWND dlg) {
  for (UINT depth = 0; depth < U32_WINDOWS; depth++) {
    struct u32_window *w = u32_window(dlg);
    if (!w || !(w->style & DS_CONTROL))
      break;
    HWND parent = GetParent(dlg);
    if (!parent || !dialog(parent))
      break;
    dlg = parent;
  }
  return dlg;
}
BOOL W32API IsDialogMessageA(HWND dlg, MSG *msg) {
  U32_GUARD;
  if (!msg || !IsWindow(dlg))
    return 0;
  if (msg->hwnd != dlg && !IsChild(dlg, msg->hwnd))
    return 0;
  if(u32_property_sheet_key(dlg,msg)) return 1;
  dlg = message_destination(dlg);
  UINT m = msg->message;
  if (m == WM_KEYDOWN || m == WM_CHAR || m == WM_SYSCHAR) {
    HWND target = msg->hwnd;
    UINT code = target != dlg ? dlg_code(target, msg) : 0;
    if (code & DLGC_WANTMESSAGE) {
      TranslateMessage(msg);
      DispatchMessageA(msg);
      return 1;
    }
    if (m == WM_KEYDOWN) {
      BOOL shift = GetKeyState(VK_SHIFT) < 0;
      switch (msg->wParam) {
      case VK_TAB:
        if (!(code & DLGC_WANTTAB)) {
          SendMessageA(dlg, WM_NEXTDLGCTL, shift, 0);
          return 1;
        }
        break;
      case VK_LEFT:
      case VK_UP:
      case VK_RIGHT:
      case VK_DOWN:
        if (!(code & DLGC_WANTARROWS)) {
          HWND next = GetNextDlgGroupItem(
              dlg, GetFocus(), msg->wParam == VK_LEFT || msg->wParam == VK_UP);
          /* An auto radio button is checked by the arrow key that reaches it
           * (BM_CLICK, as Wine 10.0 IsDialogMessageW does); the focus alone
           * does not check it. */
          if (next && next != GetFocus()) {
            u32_dialog_focus(dlg, next);
            if ((dlg_code(next, 0) & DLGC_RADIOBUTTON) &&
                (u32_window(next)->style & 0xfu) == BS_AUTORADIOBUTTON &&
                SendMessageA(next, BM_GETCHECK, 0, 0) != BST_CHECKED)
              SendMessageA(next, BM_CLICK, 1, 0);
          }
          return 1;
        }
        break;
      case VK_RETURN: {
        HWND focus = GetFocus();
        UINT fc = focus && IsChild(dlg, focus) ? dlg_code(focus, msg) : 0;
        if (fc & DLGC_WANTALLKEYS)
          break;
        if (fc & DLGC_DEFPUSHBUTTON && IsWindowEnabled(focus)) {
          press(dlg, (UINT)GetDlgCtrlID(focus));
          return 1;
        }
        LRESULT def = SendMessageA(dlg, DM_GETDEFID, 0, 0);
        press(dlg, (def >> 16) == DC_HASDEFID ? (UINT)(def & 0xffff) : IDOK);
        return 1;
      }
      case VK_ESCAPE:
        if (!(code & DLGC_WANTALLKEYS)) {
          press(dlg, IDCANCEL);
          return 1;
        }
        break;
      default:
        break;
      }
    } else if (m == WM_CHAR) {
      if (!(code & (DLGC_WANTCHARS | DLGC_WANTALLKEYS)) &&
          msg->wParam > ' ' && mnemonic(dlg, (UINT)msg->wParam))
        return 1;
    } else if (m == WM_SYSCHAR) {
      if (mnemonic(dlg, (UINT)msg->wParam))
        return 1;
    }
  }
  TranslateMessage(msg);
  DispatchMessageA(msg);
  return 1;
}

/* ---- dialog item helpers ----------------------------------------------- */
HWND W32API GetDlgItem(HWND dlg, int id) {
  U32_GUARD;
  if (dlg && dlg != U32_DESKTOP && !u32_window(dlg)) {
    /* fx-xprocwin: another process's dialog: its first child with the
     * identifier, in its stacking order, from the window server (Wine 10.0
     * user32/dialog.c GetDlgItem over WIN_ListChildren; Windows answers
     * for any process's window: WinHelp's caller finds WINHLP32's RichEdit
     * pane with GetDlgItem(main, 0x701)). */
    struct u32_tree t;
    if (!u32_tree_read(dlg, 0, &t))
      return 0;
    HWND found = 0;
    for (UINT i = 0; i < t.count && !found; i++) {
      const struct w32r_window *v = &t.items[i].v;
      if ((v->flags & WS_CHILD) && ((int)v->id == id || (uint16_t)v->id == (uint16_t)id))
        found = u32_hwnd_of(v->hwnd);
    }
    u32_tree_free(&t);
    if (!found)
      u32_fail(1421);
    return found;
  }
  if (!IsWindow(dlg)) {
    u32_fail(1400);
    return 0;
  }
  HWND list[U32_WINDOWS];
  UINT n = children(dlg, list, U32_WINDOWS);
  for (UINT i = 0; i < n; i++)
    if ((int)u32_window(list[i])->id == id ||
        (uint16_t)u32_window(list[i])->id == (uint16_t)id)
      return list[i];
  u32_fail(1421);
  return 0;
}
int W32API GetDlgCtrlID(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  struct w32r_window v;
  if (!w) /* fx-xprocwin: another process's window (its GWL_ID) */
    return u32_foreign(h, &v) ? (v.flags & WS_CHILD ? (int)v.id : 0) : u32_fail(1400);
  return w->style & WS_CHILD ? (int)w->id : 0;
}
LRESULT W32API SendDlgItemMessageA(HWND dlg, int id, UINT m, WPARAM wp,
                                   LPARAM lp) {
  U32_GUARD;
  HWND c = GetDlgItem(dlg, id);
  return c ? SendMessageA(c, m, wp, lp) : 0;
}
UINT W32API GetDlgItemTextA(HWND dlg, int id, char *out, int n) {
  U32_GUARD;
  if (out && n > 0)
    out[0] = 0;
  HWND c = GetDlgItem(dlg, id);
  return c ? (UINT)SendMessageA(c, WM_GETTEXT, (WPARAM)n, (LPARAM)out) : 0;
}
BOOL W32API SetDlgItemTextA(HWND dlg, int id, const char *s) {
  U32_GUARD;
  HWND c = GetDlgItem(dlg, id);
  return c ? (BOOL)SendMessageA(c, WM_SETTEXT, 0, (LPARAM)(s ? s : "")) : 0;
}
UINT W32API GetDlgItemInt(HWND dlg, int id, BOOL *ok, BOOL is_signed) {
  U32_GUARD;
  char text[64];
  if (ok)
    *ok = 0;
  if (!GetDlgItem(dlg, id))
    return 0;
  GetDlgItemTextA(dlg, id, text, sizeof(text));
  const char *s = text;
  while (*s == ' ' || *s == '\t')
    s++;
  BOOL negative = 0;
  if (is_signed && *s == '-') {
    negative = 1;
    s++;
  }
  if (*s < '0' || *s > '9')
    return 0;
  uint64_t v = 0;
  for (; *s >= '0' && *s <= '9'; s++) {
    v = v * 10 + (uint64_t)(*s - '0');
    if (v > (is_signed ? (negative ? 0x80000000ull : 0x7fffffffull)
                       : 0xffffffffull))
      return 0;
  }
  while (*s == ' ' || *s == '\t')
    s++;
  if (*s)
    return 0;
  if (ok)
    *ok = 1;
  return negative ? (UINT)(-(int64_t)v) : (UINT)v;
}
BOOL W32API SetDlgItemInt(HWND dlg, int id, UINT value, BOOL is_signed) {
  U32_GUARD;
  char text[16];
  char *p = text + sizeof(text) - 1;
  *p = 0;
  BOOL negative = is_signed && (int)value < 0;
  uint32_t v = negative ? (uint32_t)(-(int64_t)(int)value) : value;
  do {
    *--p = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  if (negative)
    *--p = '-';
  return SetDlgItemTextA(dlg, id, p);
}
BOOL W32API CheckDlgButton(HWND dlg, int id, UINT check) {
  U32_GUARD;
  HWND c = GetDlgItem(dlg, id);
  if (!c)
    return 0;
  SendMessageA(c, BM_SETCHECK, check, 0);
  return 1;
}
UINT W32API IsDlgButtonChecked(HWND dlg, int id) {
  U32_GUARD;
  HWND c = GetDlgItem(dlg, id);
  return c ? (UINT)SendMessageA(c, BM_GETCHECK, 0, 0) : 0;
}
BOOL W32API CheckRadioButton(HWND dlg, int first, int last, int check) {
  U32_GUARD;
  if (!IsWindow(dlg))
    return u32_fail(1400);
  HWND list[U32_WINDOWS];
  UINT n = children(dlg, list, U32_WINDOWS);
  for (UINT i = 0; i < n; i++) {
    int id = (int)u32_window(list[i])->id;
    if (id >= first && id <= last)
      SendMessageA(list[i], BM_SETCHECK, id == check ? BST_CHECKED : 0, 0);
  }
  return 1;
}
