#include "../../../apps/desktop/keymap.h"
/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "../../../apps/desktop/sounds.h"
#include "../../../apps/desktop/high_contrast.h"
#include "../../../apps/desktop/serialkeys.h"
#include "../../../apps/desktop/start-orb.h"   /* fx-startbar: the desktop's top bar height */
#include "../../../apps/desktop/appearance_spi.h"   /* fx-xprocwin round 5 */
static DWORD contrast_flags=0x7e;
static unsigned contrast_scheme;
static BOOL contrast_live;
static void appearance_reset_metrics(void);
static struct appearance appearance;
static BOOL appearance_set;
static const struct appearance *effective_appearance(void) {
    static struct appearance effective;
    if(!(contrast_flags&1)) return &appearance;
    if(appearance_set) effective=appearance; else ap_default(&effective,0);
    hc_appearance(&effective,contrast_scheme);
    return &effective;
}
/* fx-xprocwin round 4 (lead decision 1): USER frames a captioned top-level window as the desktop draws it
 * (theme.h DESK_FRAME_BORDER, DESK_FRAME_TITLE: the scheme's border and title band at its dpi), so a Win32
 * window rectangle is the desktop's frame at every DPI and the frame origin USER names in CREATE and PLACE
 * puts the content where USER has it (the desktop adds its own frame). Wine 10.0 win32u/defwnd.c
 * adjust_window_rect takes the NONCLIENTMETRICS of the DPI (sysparams.c get_entry_dpi, map_to_dpi). The
 * frame in force is kept here and changes only with the desktop's record or High Contrast, the two things
 * the desktop redraws its frames for; a program's own SPI write reaches it through the desktop's next
 * record. fx-xprocwin round 6 (lead decision 4): the band is border + iCaptionHeight + 1 for every scheme,
 * High Contrast included (appearance.h ap_caption_frame); the record's DESK_INPUT_SKIN_CAPTION flag, which the
 * desktop now sets on every record, no longer selects anything. */
static int caption_border=3, caption_band=24, caption_dpi=96;
void u32_caption_frame(int *border, int *band) { *border=caption_border; *band=caption_band; }
int u32_caption_dpi(void) { return caption_dpi; }
static void caption_frame_refresh(void) {
    int border=3, band=24, dpi=96;
    if(appearance_set || (contrast_flags&1)) {
      const struct appearance *a=effective_appearance();
      ap_caption_frame(a,&border,&band);
      dpi=a->dpi;
    }
    int old_border=caption_border, old_band=caption_band;
    BOOL keep=dpi!=caption_dpi;
    caption_dpi=dpi;
    if(border==old_border && band==old_band) return;
    caption_border=border; caption_band=band;
    /* An Appearance size, a scheme or High Contrast: the desktop keeps every frame where it is and fits the
     * content in it again, so each captioned top-level window keeps its rectangle and its client area follows
     * (WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_SIZE), in the window's own thread.
     * fx-xprocwin round 5 (lead decision 2): a new text size (the record's dpi) keeps each window's client
     * area instead and the frame grows or shrinks around it, its top left corner fixed, as the desktop does
     * (client.c desk_frames_follow); a minimized or maximized window's restore rectangle keeps its client
     * area too, and a maximized window keeps filling the work area. */
    int db=border-old_border, dt=band-old_band;
    for(UINT i=0;i<U32_WINDOWS;i++) {
      struct u32_window *w=&u32_windows[i];
      if(!w->handle || w->parent || w->creating || w->destroying || u32_popup_border(w->style,w->exstyle)>=0) continue;
      if(keep && (w->style&(WS_MINIMIZE|WS_MAXIMIZE)) && !IsRectEmpty(&w->normal)) {
        w->normal.right+=2*db; w->normal.bottom+=dt+db;
      }
      if(!(w->style&WS_MINIMIZE))
        u32_notify_system(w->handle,U32_REFRAME,(WPARAM)(old_border|old_band<<16),keep && !(w->style&WS_MAXIMIZE));
    }
}
static void appearance_notify(UINT action) {
    appearance_reset_metrics();
    u32_sys_brushes_refresh();   /* fx-syscolor: kept GetSysColorBrush handles follow */
    caption_frame_refresh();     /* fx-xprocwin round 4 */
    for(UINT i=0;i<U32_WINDOWS;i++) if(u32_windows[i].handle && !u32_windows[i].parent) {
      HWND h=u32_windows[i].handle;
      PostMessageA(h,21,0,0); u32_post_system(h,0x1a,action,0); InvalidateRect(h,0,1);
    }
}
void u32_appearance_load_caption(const char *value, BOOL skin_caption) {
    struct appearance next;
    (void)skin_caption;   /* fx-xprocwin round 6: always set by the desktop, no longer read */
    if(!*value) {
      BOOL changed=appearance_set; appearance_set=0;
      if(changed) appearance_notify(42);
      else caption_frame_refresh();
      return;
    }
    if(ap_decode(&next,value)) {
      int changed=!appearance_set;
      const uint8_t *old=(const uint8_t *)&appearance,*fresh=(const uint8_t *)&next;
      for(unsigned i=0;i<sizeof(next);i++) if(old[i]!=fresh[i]) changed=1;
      appearance=next; appearance_set=1;
      if(changed) appearance_notify(42);
      else caption_frame_refresh();   /* the same record (a program's own SPI write) */
    }
}
void u32_appearance_load(const char *value) { u32_appearance_load_caption(value,0); }
/* The desktop snapshot is authoritative, including changes not saved yet.
 * Once it arrives, an older desktop.cfg read must not undo a hotkey. */
void u32_contrast_load(DWORD flags,unsigned scheme,BOOL live) {
    if(flags>0x7f || scheme>=HC_COUNT || (!live && contrast_live)) return;
    if(live) contrast_live=1;
    BOOL changed=contrast_flags!=flags || contrast_scheme!=scheme;
    contrast_flags=flags; contrast_scheme=scheme;
    if(changed) appearance_notify(67);
}
/* Assemble a resident desktop snapshot atomically, tolerating nested pumps,
 * duplicate/missing parts and an older part arriving after a newer one. */
void u32_appearance_snapshot(const struct desk_packet *p) {
  _Static_assert(2u*DESK_APPEARANCE_PARTS*DESK_APPEARANCE_PART_BYTES==AP_HEX_BYTES,"appearance wire extent");
  static uint32_t serial, parts;
  static BOOL skin;   /* fx-xprocwin round 4: every part of a revision carries the same flag */
  static uint8_t bytes[DESK_APPEARANCE_PARTS*DESK_APPEARANCE_PART_BYTES];
  if(p->appearance_part>=DESK_APPEARANCE_PARTS || !p->appearance_serial) return;
  if(serial && (int32_t)(p->appearance_serial-serial)<0) return;
  if(serial!=p->appearance_serial) {serial=p->appearance_serial;parts=0;skin=0;}
  if(parts==((1u<<DESK_APPEARANCE_PARTS)-1)) return;
  w32_copy(bytes+p->appearance_part*DESK_APPEARANCE_PART_BYTES,p->appearance,DESK_APPEARANCE_PART_BYTES);
  parts|=1u<<p->appearance_part;
  skin|=!!(p->flags&DESK_INPUT_SKIN_CAPTION);
  if(parts!=((1u<<DESK_APPEARANCE_PARTS)-1)) return;
  char encoded[AP_HEX_BYTES+1];
  static const char hex[]="0123456789abcdef";
  BOOL any=0;
  for(UINT i=0;i<sizeof(bytes);i++) {
    any|=bytes[i]!=0;encoded[2*i]=hex[bytes[i]>>4];encoded[2*i+1]=hex[bytes[i]&15];
  }
  encoded[AP_HEX_BYTES]=0;
  struct appearance value;
  if(!any) u32_appearance_load("");
  else if(ap_decode(&value,encoded)) u32_appearance_load_caption(encoded,skin);
}
static int appearance_metric(int item,int fallback) {
    const struct appearance *a=effective_appearance();
    return appearance_set || (contrast_flags&1) ? ap_scale(a,a->item[item].size) : fallback;
}
static void appearance_font(uint8_t *out,int item) {
    const struct appearance *a=effective_appearance();
    /* fx-syscolor: appearance.h ap_font_*, shared with HKCU WindowMetrics. */
    w32_fill(out,0,60);
    w32_put32(out,(DWORD)ap_font_height(a,item));
    w32_put32(out+16,ap_font_weight(a,item)); out[20]=(uint8_t)ap_font_italic(a,item); out[23]=1;
    const char *name=ap_font_face(a->item[item].font); w32_copy(out+28,name,w32_strlen(name)+1);
}
/* fx-xprocwin round 5 (lead decision 1): a program's SystemParametersInfo write of a value the desktop's
 * appearance record holds goes to the desktop (DESK_APPEARANCE_SPI, apps/desktop/appearance_spi.h), which maps
 * it back to its own record, draws it, keeps it for the session or saves it (SPIF_UPDATEINIFILE: desktop.cfg
 * and HKCU through the registry copy) and sends every program the new record, this one before the request's
 * RESULT, so the call returns with the new value in force. USER wrote its Win32 view of the record (Windows'
 * iCaptionHeight 20 and iMenuHeight 18 for the skin's 24-pixel band and 19-pixel rows, the faces folded to two)
 * to desktop.cfg as the desktop's own: a program that only wrote back what it had read changed the desktop's
 * look. Only what the program changed against what USER reported travels, in 96-DPI units of that view. */
int u32_stricmp(const char *, const char *);   /* classic.c */
static uint16_t effects_alone=AP_FULL_DRAG|AP_SMOOTH|AP_MENU_ANIMATION;   /* without a record (ap_default's) */
static uint16_t effects_now(void) { return appearance_set ? appearance.effects : effects_alone; }
static BOOL appearance_spi_send(UINT action, struct ap_spi *q, UINT flags) {
    q->flags=flags&3; q->action=action;
    uint8_t data[AP_SPI_BYTES];
    ap_spi_encode(q,data);
    static struct u32_window context;   /* see u32_input_setting: 4 KiB frame limit */
    w32_fill(&context,0,sizeof(context));
    return u32_wire(&context,DESK_APPEARANCE_SPI,data,sizeof(data),-1);
}
static BOOL appearance_spi_effect(UINT action, BOOL on, UINT flags) {
    struct ap_spi q;
    w32_fill(&q,0,sizeof(q));
    uint32_t bit=ap_spi_effect(action);
    q.effect_mask=bit; q.effects=(action==73 ? !on : on) ? bit : 0;   /* AP_NO_WINDOW_ANIMATION is inverted */
    if(!appearance_spi_send(action,&q,flags)) return 0;
    effects_alone=(uint16_t)((effects_alone&~bit)|q.effects);
    return 1;
}
static unsigned appearance_unscale(const struct appearance *a, uint32_t pixels) {
    return (unsigned)((pixels*96+a->dpi/2)/a->dpi);
}
static BOOL appearance_spi_ncm(const uint8_t *p, UINT flags) {
    const struct appearance *a=effective_appearance();
    struct ap_spi q;
    w32_fill(&q,0,sizeof(q));
    /* AP_SPI_* order: iBorderWidth, iScrollWidth, iCaptionHeight, iSmCaptionHeight, iMenuHeight, then the
     * widths iScrollHeight, iCaptionWidth, iSmCaptionWidth, iMenuWidth (NONCLIENTMETRICSA offsets). */
    static const uint8_t offsets[AP_SPI_SIZES]={4,8,20,88,156,12,16,84,152};
    static const int8_t items[AP_SPI_SIZES]={AP_ACTIVE_BORDER,AP_SCROLLBAR,AP_ACTIVE_TITLE,AP_SMALL_TITLE,AP_MENU,-1,-1,-1,-1};
    static const uint8_t dimensions[4]={AP_SCROLL_HEIGHT,AP_CAPTION_WIDTH,AP_SMALL_WIDTH,AP_MENU_WIDTH};
    for(unsigned k=0;k<AP_SPI_SIZES;k++) {
      unsigned own=items[k]>=0 ? a->item[items[k]].size : a->dimension[dimensions[k-AP_SPI_SCROLL_HEIGHT]];
      uint32_t got=w32_u32(p+offsets[k]);
      if(got==(uint32_t)ap_scale(a,(int)own)) continue;   /* what USER reported: unchanged */
      if(got>(k==AP_SPI_BORDER ? 20u : 320u)) return u32_fail(87);
      unsigned size=appearance_unscale(a,got);
      if(items[k]>=0 ? size<(unsigned)ap_size_min(items[k]) || size>(unsigned)ap_size_max(items[k]) : !size || size>128)
        return u32_fail(87);
      q.size[k]=(uint8_t)size; q.size_mask|=1u<<k;
    }
    static const uint16_t fonts[AP_SPI_FONTS]={24,92,160,220,280};
    for(unsigned f=0;f<AP_SPI_FONTS;f++) {
      const uint8_t *font=p+fonts[f]; int item=ap_spi_font_item(f);
      int32_t height=(int32_t)w32_u32(font);
      BOOL bold=w32_u32(font+16)>=700, italic=font[20]!=0;
      if(height!=ap_font_height(a,item) || bold!=(ap_font_weight(a,item)>=700) || italic!=!!ap_font_italic(a,item)) {
        if(height==INT32_MIN || height>240 || height<-240) return u32_fail(87);
        if(height<0) height=-height;
        unsigned points=((unsigned)height*72+a->dpi/2)/a->dpi;
        if(points<6 || points>36) return u32_fail(87);
        q.font[f].points=(uint8_t)points; q.font[f].style=(uint8_t)((bold ? 1 : 0)|(italic ? 2 : 0));
        q.font_mask|=1u<<f;
      }
      /* The face: the desktop draws Inter and Inconsolata. Another name (a program's "MS Sans Serif" or
       * "Tahoma") leaves the desktop's face. */
      char face[32];
      w32_copy(face,font+28,31); face[31]=0;
      if(!u32_stricmp(face,ap_font_face(a->item[item].font))) continue;
      unsigned family=!u32_stricmp(face,ap_font_face(3)) ? AP_SPI_FACE_FIXED :     /* ap_font_face: 3 Inconsolata */
                      !u32_stricmp(face,ap_font_face(0)) ? AP_SPI_FACE_PROPORTIONAL : 0;   /* 0 Inter */
      if(family) { q.font[f].face=(uint8_t)family; q.font_mask|=AP_SPI_FONT_FACE(f); }
    }
    return appearance_spi_send(42,&q,flags);
}
/* fx-sshchk round 8: the session's SetSysColors overlay as the desktop keeps
 * it (DESK_SYSCOLORS): bit n of color_overrides = COLOR_* index n answers
 * color_overlay[n] (COLORREF). */
static DWORD color_overrides, color_overlay[29];
static DWORD settings[128];
int u32_spi_metric(int, int);
static uint8_t setting_written[128];
/* The colour the session had before any SetSysColors: the desktop's
 * appearance record (fx-syscolor: always sent, the skin's own scheme
 * included), or, without a desktop (host fixtures, a process outside a
 * session), Windows 98's published "Windows Standard" scheme: scheme 0 of
 * classic_schemes_data.h (WinPaletter "Windows Classic (98)", hot tracking
 * and alternate face from ReactOS Classic), the same record Appearance
 * offers. fx-syscolor round 2 (lead decision 1): no private copy, so
 * COLOR_3DLIGHT is 192 192 192, COLOR_HOTLIGHT 0 0 128 and the caption
 * gradients 16 132 208 / 181 181 181 as Windows 98 answers them. */
static DWORD syscolor_durable(int n) {
  uint32_t rgb=appearance_set ? ap_colour(&appearance,n) : classic_schemes[0].colour[n];
  return ((rgb&255)<<16)|(rgb&0xff00)|((rgb>>16)&255);
}
/* fx-syscolor: the colour as it stands, without refreshing the desktop
 * snapshot (u32_sys_brushes_refresh runs inside a colour change). */
DWORD u32_syscolor_current(int n) {
  if((contrast_flags&1) && n>=0 && n<29) {
    uint32_t rgb=hc_colour(contrast_scheme,n);
    return ((rgb&255)<<16)|(rgb&0xff00)|((rgb>>16)&255);
  }
  if(n>=0 && n<29 && (color_overrides&(1u<<n))) return color_overlay[n];
  return n >= 0 && n < 29 ? syscolor_durable(n) : 0;
}
DWORD W32API GetSysColor(int n) {
  U32_GUARD;
  u32_settings();
  return u32_syscolor_current(n);
}
/* fx-sshchk round 8: the session's colours changed (the desktop's overlay,
 * or this process's own SetSysColors): Windows sends WM_SYSCOLORCHANGE to
 * the top-level windows and repaints all visible windows (Microsoft Learn,
 * SetSysColors and WM_SYSCOLORCHANGE; Wine 10.0 NtUserSetSysColors:
 * HWND_BROADCAST, then RedrawWindow RDW_INVALIDATE | RDW_ERASE |
 * RDW_ALLCHILDREN). own: the caller's SetSysColors, which sends (Wine
 * send_message_timeout, SMTO_ABORTIFHUNG, 2000 ms); the desktop's event posts, as USER's other
 * system notifications do. Returns whether anything changed. */
static BOOL syscolors_take(DWORD mask, const DWORD *values, BOOL own) {
  BOOL changed = mask != color_overrides;
  for (UINT k = 0; k < 29; k++) {
    DWORD v = (mask & (1u << k)) ? values[k] & 0xffffffu : 0;
    changed |= v != color_overlay[k];
    color_overlay[k] = v;
  }
  color_overrides = mask;
  if (!changed) return 0;
  u32_sys_brushes_refresh();   /* fx-syscolor: kept GetSysColorBrush handles follow */
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    HWND h = u32_windows[i].handle;
    if (!h || u32_windows[i].parent) continue;
    /* fx-syscolor round 2: as Wine 10.0 NtUserSetSysColors, send_message_timeout(...,
     * SMTO_ABORTIFHUNG, 2000): a window whose thread does not pump (hung, or blocked
     * in a wait) cannot hold the SetSysColors caller forever. */
    uintptr_t ignored = 0;
    if (own) SendMessageTimeoutA(h, 21, 0, 0, 0x2 /* SMTO_ABORTIFHUNG */, 2000, &ignored);
    else u32_post_system(h, 21, 0, 0);
    RedrawWindow(h, 0, 0, 0x1 | 0x4 | 0x80);   /* RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN */
  }
  return 1;
}
void u32_syscolors_load(const struct desk_packet *p) {
  (void)syscolors_take(p->flags, p->input_settings, 0);
}
/* fx-sshchk round 8: SetSysColors applies to the whole session (Microsoft
 * Learn: "sends a WM_SYSCOLORCHANGE message to all windows ... this function
 * affects only the current session. The new colors are not saved when the
 * system terminates"). The desktop keeps the session's overlay
 * (DESK_SYSCOLORS): an index set back to the colour the session had before any
 * SetSysColors leaves the overlay, so a program that restores what it read
 * leaves no trace. Invalid arguments fail with ERROR_INVALID_PARAMETER before
 * anything changes. Without a desktop (no session to share) the colours stay
 * this process's. n == 0 changes nothing and sends nothing. */
BOOL W32API SetSysColors(int n, const int *index, const DWORD *values) {
  U32_GUARD;
  if (n < 0 || (!index && n) || (!values && n))
    return u32_fail(87);
  for (int i = 0; i < n; i++)
    if (index[i] < 0 || index[i] >= 29)
      return u32_fail(87);
  if (!n) return 1;
  u32_settings();
  static DWORD next[29];   /* USER calls are serialized under the process USER lock */
  DWORD set = 0, clear = 0;
  for (UINT k = 0; k < 29; k++) next[k] = color_overlay[k];
  for (int i = 0; i < n; i++) {   /* in order: the last value for an index wins */
    UINT k = (UINT)index[i];
    DWORD v = values[i] & 0xffffffu;
    if (v == syscolor_durable((int)k)) { clear |= 1u << k; set &= ~(1u << k); next[k] = 0; }
    else { set |= 1u << k; clear &= ~(1u << k); next[k] = v; }
  }
  DWORD error = GetLastError();
  if (u32_connect()) {
    uint8_t data[DESK_SYSCOLORS_BYTES];
    w32_fill(data, 0, sizeof(data));
    desk_put32(data, set); desk_put32(data + 4, clear);
    for (UINT k = 0; k < 29; k++) if (set & (1u << k)) desk_put32(data + 8 + 4 * k, next[k]);
    static struct u32_window context;   /* see u32_input_setting: 4 KiB frame limit */
    w32_fill(&context, 0, sizeof(context));
    if (!u32_wire(&context, DESK_SYSCOLORS, data, sizeof(data), -1)) return 0;
  }
  SetLastError(error);
  /* The desktop's copy of the overlay may have arrived during the wait (then nothing changes here);
   * merge into the overlay as it stands now, not as it stood before the wait. */
  for (UINT k = 0; k < 29; k++)
    if (!((set | clear) & (1u << k))) next[k] = color_overlay[k];
  (void)syscolors_take((color_overrides | set) & ~clear, next, 1);
  return 1;
}
int W32API GetSystemMetrics(int n) {
  U32_GUARD;
  u32_settings();
  const struct appearance *a=effective_appearance();
  if(appearance_set || (contrast_flags&1)) switch(n) {
    case 2: case 10: case 21: return appearance_metric(AP_SCROLLBAR,16);
    case 3: case 9: case 20: return ap_scale(a,a->dimension[AP_SCROLL_HEIGHT]);
    /* fx-syscolor round 2: SM_CYCAPTION is the caption area, iCaptionHeight (the item, Appearance's
     * "Size") plus the one-pixel SM_CYBORDER line (Wine 10.0 win32u/sysparams.c get_system_metrics:
     * ncm.iCaptionHeight + 1; Microsoft Learn GetSystemMetrics, NONCLIENTMETRICS). */
    case 4: return appearance_metric(AP_ACTIVE_TITLE,20)+1;
    /* fx-syscolor round 4 (lead decision 1): SM_CXSIZE (30) is the caption-button width, iCaptionWidth;
     * SM_CYSIZE (31) its height, iCaptionHeight (Wine 10.0 win32u/sysparams.c get_system_metrics:
     * ncm.iCaptionHeight; Microsoft Learn GetSystemMetrics: "the width and height of a button in a window
     * caption or title bar"). It answered the width dimension. */
    case 30: return ap_scale(a,a->dimension[AP_CAPTION_WIDTH]);
    case 31: return appearance_metric(AP_ACTIVE_TITLE,20);
    case 49: case 50: return ap_scale(a,16);
    /* fx-syscolor round 3 (lead decision 3), Wine 10.0 win32u/sysparams.c get_system_metrics and Microsoft
     * Learn GetSystemMetrics/NONCLIENTMETRICS: SM_CYSMCAPTION (51) is the small caption, iSmCaptionHeight + 1
     * (the SM_CYBORDER line, as SM_CYCAPTION); SM_CXSMSIZE (52) the small caption button width,
     * iSmCaptionWidth; SM_CYSMSIZE (53) its height, iSmCaptionHeight. 51 answered the width and 52 the
     * height. SM_CXMENUSIZE/SM_CYMENUSIZE (54/55) are iMenuWidth/iMenuHeight. */
    case 51: return appearance_metric(AP_SMALL_TITLE,15)+1;
    case 52: return ap_scale(a,a->dimension[AP_SMALL_WIDTH]);
    case 53: return appearance_metric(AP_SMALL_TITLE,15);
    case 54: return ap_scale(a,a->dimension[AP_MENU_WIDTH]);
    case 55: return appearance_metric(AP_MENU,18);
    case 5: case 6: case 7: case 8: case 32: case 33: return appearance_metric(AP_ACTIVE_BORDER,3);
    case 11: case 12: return ap_scale(a,(a->effects&AP_LARGE_ICONS) ? 48 : a->item[AP_ICON].size);
    /* fx-syscolor round 3: SM_CYMENU is the single-line menu bar, iMenuHeight + 1 (Wine get_system_metrics;
     * the bar is a 1-px top line and rows of iMenuHeight, menu.c bar_layout). */
    case 15: return appearance_metric(AP_MENU,18)+1;
    case 38: return appearance_metric(AP_ICON_X,96);
    case 39: return appearance_metric(AP_ICON_Y,94);
    default: break;
  }
  struct ciuki_display_info d = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(d)};
  if ((int32_t)u32_backend.gate(CIUKI_SYS_DISPLAY, CIUKI_DISPLAY_QUERY,
                                U32_PTR(&d), 0) == 0 &&
      d.width && d.height) {
    u32_screen_w = d.width;
    u32_screen_h = d.height;
  }
  switch (n) {
  /* fx-winpos review, finding 4: SM_CXMAXTRACK/SM_CYMAXTRACK leave room for
   * the frame, the screen plus 4 and twice SM_CXFRAME/SM_CYFRAME (Wine 10.0
   * win32u/sysparams.c), so DefWindowProc does not shrink a framed window
   * whose client area is as wide as the screen. */
  case 59:
    return (int)u32_screen_w + 4 + 2 * GetSystemMetrics(32);
  case 60:
    return (int)u32_screen_h + 4 + 2 * GetSystemMetrics(33);
  case 0:
  case 16:
  case 61:
    return u32_screen_w;
  case 1:
  case 17:
  case 62:
    return n == 17 ? (int)u32_screen_h - 32 : (int)u32_screen_h;
  case 2:
  case 3:
  case 9:
  case 10:
  case 20:
  case 21:
    return 16;
  case 4:
    return 21;
  case 5:
  case 6:
    return 1;
  case 7:
  case 8:
    return 3;
  case 11:
  case 12:
  case 13:
  case 14:
    return 32;
  case 15:
    return 19;   /* fx-syscolor round 3: SM_CYMENU = iMenuHeight 18 + 1 (Wine get_system_metrics) */
  case 19:
    return 1;
  case 28:
    return 112;
  case 29:
    return 27;
  case 30:
    return 18;
  case 31:
    return 20;   /* fx-syscolor round 4: SM_CYSIZE = iCaptionHeight 20 (SM_CYCAPTION 21 - SM_CYBORDER) */
  case 32:
  case 33:
    return 3;
  case 34:
    return 112;
  case 35:
    /* fx-winpos: SM_CYMINTRACK is SM_CYMIN (27) as on Windows 98 (Wine
     * 10.0 win32u/sysparams.c); DefWindowProc's WM_WINDOWPOSCHANGING now
     * holds sizable windows to it. */
    return 27;
  case 23:
  case 36:
  case 37:
  case 38:
  case 39:
    return u32_spi_metric(n, 0);
  case 40:
    return 0;
  case 43:
    return 3;
  /* fx-bc-w32q round 4: SM_CXEDGE and SM_CYEDGE are SM_CXBORDER + 1 (Wine
   * 10.0 win32u/sysparams.c get_system_metrics); SM_CYEDGE returned 0, so
   * a WS_BORDER rebar sized its window without its edges (Wine comctl32
   * rebar.c REBAR_ForceResize, NCCalcSize). */
  case 45:
  case 46:
    return 2;
  /* fx-mdi: minimized child windows (SM_CXMINSPACING, SM_CYMINSPACING,
   * SM_CXMINIMIZED, SM_CYMINIMIZED) are caption bars of 160 x 24 pixels
   * (frame + caption + frame), and the menu-bar buttons of a maximized MDI
   * child (SM_CXMENUSIZE, SM_CYMENUSIZE) are 18 pixels; Windows 98 defaults. */
  case 47:
  case 57:
    return 160;
  case 48:
  case 58:
    return 2 * U32_CHILD_FRAME + U32_CHILD_CAPTION;
  case 54:
  case 55:
    return 18;
  case 49:
  case 50:
    return 16;
  /* fx-syscolor round 3: Windows Standard's small caption (SmCaptionHeight and SmCaptionWidth 15, Wine
   * 10.0 sysparams.c entry_SMCAPTIONHEIGHT/WIDTH -225 twips; classic_schemes_data.h "Windows Standard"):
   * SM_CYSMCAPTION = iSmCaptionHeight + 1, SM_CXSMSIZE = iSmCaptionWidth, SM_CYSMSIZE = iSmCaptionHeight,
   * the values SPI_GETNONCLIENTMETRICS reports below (they answered 18/18/17 against 16/21 there). */
  case 51:
    return 16;
  case 52:
  case 53:
    return 15;
  case 56: /* SM_ARRANGE: MINIMIZEDMETRICS.iArrange, ARW_HIDE by default (Wine MinArrange) */
    return u32_spi_metric(n, 8);
  /* fx-bc-w32q round 4, Wine 10.0 get_system_metrics: SM_NETWORK 3 (the
   * network is present), SM_CLEANBOOT 0 (a normal boot; it returned 4),
   * SM_CXDRAG and SM_CYDRAG 4 (SM_CYDRAG returned 0, so DragDetect and
   * list views started a drag on any vertical move), SM_CXMENUCHECK and
   * SM_CYMENUCHECK 13 (the check mark of the 8-point MS Sans Serif menu
   * font: ((tmHeight + tmExternalLeading + 1) / 2) * 2 - 1), the virtual
   * screen (one monitor at the origin) and SM_SAMEDISPLAYFORMAT 1. */
  case 63:
    return 3;
  case 64:
  case 65:
  case 66:
  case 67:
    return 0;
  case 68:
  case 69:
    return 4;
  case 71:
  case 72:
    return 13;
  case 73:
  case 74:
  case 76:
  case 77:
    return 0;
  case 75:
    return 1;
  case 78:
    return u32_screen_w;
  case 79:
    return u32_screen_h;
  case 81:
    return 1;
  case 70: /* SM_SHOWSOUNDS */
    return u32_spi_metric(n, 0);
  case 80:
    return 1;
  default:
    return 0;
  }
}
static void logfont(uint8_t *out, BOOL bold) {
  w32_fill(out, 0, 60);
  w32_put32(out, (DWORD)-11);
  w32_put32(out + 16, bold ? 700 : 400);
  out[23] = 1;
  out[27] = 0x22;
  w32_copy(out + 28, "MS Sans Serif", 14);
}
/* Except for the shared G10 saver path below, SPI state is process-global
 * for every GUI thread and never persisted: SPIF_UPDATEINIFILE is accepted without writing native
 * desktop settings; SPIF_SENDCHANGE notifies this process's top-level windows
 * with WM_SETTINGCHANGE (wParam = action). Each setter follows the argument
 * convention Microsoft documents for its action (uiParam value, pvParam
 * value, or pvParam structure). Windows 98 SE defaults. */
static struct {
  UINT mouse_speed, icon_x, icon_y, title_wrap, menu_drop, click_w, click_h,
      swap, beep, keyboard_pref, show_sounds, min_animate;
  RECT work;
  BOOL work_set, ncm_set, font_set, minimized_set, icons_set;
  uint8_t ncm[340], icon_font[60], minimized[20], icon_metrics[76];
} spi = {.mouse_speed = 10, .icon_x = 75, .icon_y = 75,
         .title_wrap = 1, .click_w = 4, .click_h = 4, .beep = 1,
         .min_animate = 1};
#ifdef W32_HOST_MODEL
/* fx-wormsplay host tests: forget a program-set work area (SPI_SETWORKAREA). */
void u32_host_work_area_reset(void) { spi.work_set = 0; }
#endif
static UINT input_values[DESK_INPUT_VALUES]={0,1,31,530,0,0,3,0,10,500,1,3,0,1,0,2,0,2,2,1,300,0x1fe,0x7e,1000,1000,500,0,0x3e,0x7e,80,3000,8,0,300000,6,10,1};
void u32_input_snapshot(const uint32_t *values)
{
  UINT old_layouts[U32_WINDOWS];
  for(UINT i=0;i<U32_WINDOWS;i++)
    old_layouts[i]=u32_thread_layout(u32_existing_thread(u32_windows[i].tid));
  UINT mask=values[DESK_INPUT_INSTALLED-1] ? values[DESK_INPUT_INSTALLED-1] : 3;
  BOOL layout_changed=input_values[0]!=values[0] || !(mask&(1u<<u32_layout));
  if(layout_changed) {
    u32_keyboard_reset();
  } else u32_keyboard_prune(mask);
  BOOL caret_changed=input_values[3]!=values[3];
  for(UINT k=0;k<DESK_INPUT_VALUES;k++)input_values[k]=values[k];
  if(caret_changed)u32_caret_preferences();
  if(layout_changed)u32_layout=values[0];
  spi.swap=values[4];spi.mouse_speed=values[8];
  for(UINT i=0;i<U32_WINDOWS;i++)if(u32_windows[i].handle && !u32_windows[i].parent) {
    UINT layout=u32_thread_layout(u32_existing_thread(u32_windows[i].tid));
    if(old_layouts[i]!=layout)
      SendNotifyMessageA(u32_windows[i].handle,0x51,0,ciuki_keymap_info(layout)->hkl);
  }
}
UINT u32_input_value(UINT key) {return key && key<=DESK_INPUT_VALUES ? input_values[key-1] : 0;}
BOOL u32_input_setting(UINT key, UINT value, UINT flags)
{
  uint8_t data[12];desk_put32(data,key);desk_put32(data+4,value);
  desk_put32(data+8,flags&(key ? 3u : 3u|DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_MOUSE));
  /* struct u32_window exceeds the 4 KiB PE stack-frame limit once inlined into
   * SystemParametersInfo: use one zeroed static context (USER calls are serialized
   * under the process USER lock). */
  static struct u32_window context;
  w32_fill(&context,0,sizeof(context));
  return u32_wire(&context,DESK_INPUT_SETTINGS,data,sizeof(data),-1);
}
/* fx-gap61 w32r3: SetLocaleInfo of KERNEL32. The regional formats live in the profile's desktop.cfg,
 * which the desktop owns and rewrites whole, so KERNEL32 hands each change to the desktop
 * (DESK_REGIONAL, apps/desktop/protocol.h) through the connection USER32 keeps; the desktop checks,
 * applies and saves it. KERNEL32 finds this export in a process that loaded USER32. */
BOOL W32API CiukiRegionalSet(DWORD field, const char *value)
{
  uint8_t data[52]={0};
  if(!value || field>=DESK_REGIONAL_FIELDS || w32_strlen(value)>=48){SetLastError(87);return 0;}
  desk_put32(data,field);w32_copy(data+4,value,w32_strlen(value));
  static struct u32_window context;   /* see u32_input_setting: 4 KiB frame limit */
  w32_fill(&context,0,sizeof(context));
  return u32_wire(&context,DESK_REGIONAL,data,sizeof(data),-1);
}
/* A change another program (or this one) made to the regional formats: Windows broadcasts
 * WM_SETTINGCHANGE (WM_WININICHANGE) with lParam "intl" to every top-level window. */
void u32_regional_changed(void)
{
  static const char intl[]="intl";
  for(UINT i=0;i<U32_WINDOWS;i++)
    if(u32_windows[i].handle && !u32_windows[i].parent) u32_notify_system(u32_windows[i].handle,0x1a,0,(LPARAM)(uintptr_t)intl);
}
/* fx-sshchk round 5: another program changed a shared setting (Files' Folder
 * Options: DESK_SETTING_SHELLSTATE, the Explorer settings in the user's
 * registry). Windows sends WM_SETTINGCHANGE to every top-level window with
 * lParam the registry leaf ("ShellState", as ReactOS SHGetSetSettings
 * broadcasts after it writes them; Microsoft: "When the string is a
 * registry name, it typically indicates only the leaf node in the
 * registry"), so a program's shell views re-read them.
 * fx-sshchk round 7: every section the desktop announces, with the topic
 * Windows uses (Microsoft Learn, WM_SETTINGCHANGE): "intl" (wParam 0) for
 * the regional formats, "Environment", "Policy" (wParam 1 computer policy,
 * 0 user policy), the registry leaf "WindowMetrics", WM_SYSCOLORCHANGE for
 * the colours (SetSysColors: "sends a WM_SYSCOLORCHANGE message to all
 * windows"), and wParam the SystemParametersInfo action with lParam NULL
 * for SPI (the wallpaper Regional/Display Properties changed). A change a
 * Win32 program broadcast itself never comes back here (the desktop tells
 * the native windows only). */
void u32_setting_changed(UINT section, UINT value)
{
  static const char *const topics[DESK_SETTING_LAST+1]={0,"ShellState","intl","Environment","Policy","WindowMetrics",0,0};
  if(!section || section>DESK_SETTING_LAST) return;
  for(UINT i=0;i<U32_WINDOWS;i++) {
    HWND h=u32_windows[i].handle;
    if(!h || u32_windows[i].parent) continue;
    if(section==DESK_SETTING_COLORS) u32_post_system(h,0x15,0,0);   /* WM_SYSCOLORCHANGE */
    else if(section==DESK_SETTING_SPI) u32_notify_system(h,0x1a,value,0);
    else u32_notify_system(h,0x1a,section==DESK_SETTING_POLICY ? value : 0,(LPARAM)(uintptr_t)topics[section]);
  }
}
/* fx-sshchk round 6: a Win32 program broadcast WM_SETTINGCHANGE itself
 * (HWND_BROADCAST, BroadcastSystemMessage) after writing the Explorer
 * settings, as ReactOS SHGetSetSettings does ("ShellState") or a tweak
 * program does with the key's path or no string at all. The Win32
 * top-level windows already have the message (u32_broadcast); the native
 * windows (Files, the desktop's icons, libdeskui dialogs) hear it through
 * the desktop (DESK_SETTING_CHANGED request): it re-reads the user's store
 * and notifies them when the values changed. The name: the leaf
 * "ShellState" or "Advanced" (Microsoft, WM_SETTINGCHANGE: "it typically
 * indicates only the leaf node in the registry, but it can also be the full
 * registry path"), compared without case; no string with wParam 0 too.
 * fx-sshchk round 7: the other topics a program can broadcast reach the
 * native windows as well (u32_setting_section): "intl", "Environment",
 * "Policy" (wParam 1 or 0), "WindowMetrics" (leaf or full path),
 * WM_SYSCOLORCHANGE, and a SystemParametersInfo action in wParam (with
 * lParam NULL, "" as Wine sends, or another section name). Other strings
 * name nothing the native side keeps and are not forwarded. */
int u32_stricmp(const char *, const char *);   /* classic.c */
static const char *setting_leaf(const char *text)
{
  const char *leaf=text;
  for(const char *p=text;*p;p++) if(*p=='\\') leaf=p+1;
  return leaf;
}
UINT u32_setting_section(UINT m, WPARAM wp, const char *text, UINT *value)
{
  *value=0;
  if(m==0x15) return DESK_SETTING_COLORS;
  if(m!=0x1a) return 0;
  if(text && *text) {
    const char *leaf=setting_leaf(text);
    if(!u32_stricmp(leaf,"ShellState") || !u32_stricmp(leaf,"Advanced")) return DESK_SETTING_SHELLSTATE;
    if(!u32_stricmp(text,"intl")) return DESK_SETTING_INTL;
    if(!u32_stricmp(leaf,"Environment")) return DESK_SETTING_ENVIRONMENT;
    if(!u32_stricmp(text,"Policy")) { *value=wp==1; return DESK_SETTING_POLICY; }
    if(!u32_stricmp(leaf,"WindowMetrics")) return DESK_SETTING_METRICS;
  } else if(!text && !wp) return DESK_SETTING_SHELLSTATE;
  if(wp && wp<=0xffffu) { *value=(UINT)wp; return DESK_SETTING_SPI; }
  return 0;
}
void u32_broadcast_native(UINT m, WPARAM wp, LPARAM lp, BOOL wide)
{
  if(m!=0x1a && m!=0x15) return;
  char text[300]; const char *name=0;
  if(m==0x1a && lp) {
    UINT n=0; name=text; text[0]=0;
    if(wide) {
      const WCHAR *w=(const WCHAR *)lp;
      while(n<sizeof(text)-1 && w[n]) n++;
      if(!w[n]) u32_to_ansi(text,sizeof(text),w,-1);   /* longer: no topic of ours, only wParam counts */
    } else {
      const char *a=(const char *)lp;
      while(n<sizeof(text)-1 && a[n]) { text[n]=a[n]; n++; }
      text[a[n] ? 0 : n]=0;
    }
  }
  UINT value=0, section=u32_setting_section(m,wp,name,&value);
  if(!section) return;
  uint8_t data[12];
  desk_put32(data,section);desk_put32(data+4,DESK_SETTING_NOTIFY);
  desk_put32(data+8,section==DESK_SETTING_SHELLSTATE ? 0 : value);
  static struct u32_window context;   /* see u32_input_setting: 4 KiB frame limit */
  w32_fill(&context,0,sizeof(context));
  DWORD error=GetLastError();
  (void)u32_wire(&context,DESK_SETTING_CHANGED,data,sizeof(data),-1);
  SetLastError(error);
}
void u32_input_refresh(void)
{
  static BOOL busy,read;static DWORD last;
  DWORD now=u32_ticks();
  if(busy || u32_input_depth || (read && now-last<1000))return;   /* no wire round trip inside an input event */
  busy=1;read=1;last=now;
  DWORD error=GetLastError();(void)u32_input_setting(0,0,DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_MOUSE);SetLastError(error);busy=0;
}
static void appearance_reset_metrics(void) {
    /* fx-sshchk round 8: the SetSysColors overlay is the desktop's (DESK_SYSCOLORS ends it). */
    spi.ncm_set=spi.font_set=spi.icons_set=0;
}
int u32_spi_metric(int n, int fallback) {
  u32_input_refresh();
  switch (n) {
  case 23: /* SM_SWAPBUTTON */
    return (int)spi.swap;
  case 36: /* SM_CXDOUBLECLK */
    return (int)spi.click_w;
  case 37:
    return (int)spi.click_h;
  case 38: /* SM_CXICONSPACING */
    return (int)spi.icon_x;
  case 39:
    return (int)spi.icon_y;
  case 70: /* SM_SHOWSOUNDS: fx-bc-acc1, the desktop's system-wide flag */
    return (int)!!input_values[DESK_INPUT_SHOW_SOUNDS-1];
  case 56: /* SM_ARRANGE: SPI_SETMINIMIZEDMETRICS iArrange */
    return spi.minimized_set ? (int)w32_u32(spi.minimized + 16) : fallback;
  default:
    return fallback;
  }
}
/* G25: the accessibility records of SystemParametersInfo (STICKYKEYS, FILTERKEYS, TOGGLEKEYS, MOUSEKEYS,
 * SOUNDSENTRY, ACCESSTIMEOUT). GET reads the shared desktop snapshot; SET
 * validates a complete record before the broker applies/persists it atomically.
 * HIGHCONTRAST uses the desktop snapshot above; its legacy SET remains process-local;
 * the defaults are those of the desktop's settings (apps/desktop/access.h access_defaults): the flag words are the
 * Win32 values, so a bridge to the desktop is a field copy. The latched and locked bits of STICKYKEYS and the
 * button and mode bits of MOUSEKEYS are state, ignored on SET and zero on GET (the desktop owns the keys).
 * fx-bc-acc1: SOUNDSENTRY, SHOWSOUNDS and SERIALKEYS are system-wide (acc_global). docs/design/accessibility.md. */
static struct {
  DWORD sticky, filter, wait, delay, repeat, bounce, toggle, mouse, mouse_max,
      mouse_time, mouse_ctrl, sentry, sentry_window, sentry_ms,
      timeout, timeout_ms;
} acc = {.sticky = 0x1fe, .filter = 0x7e, .wait = 1000, .delay = 1000,
         .repeat = 500, .toggle = 0x3e, .mouse = 0x7e, .mouse_max = 80,
         .mouse_time = 3000, .mouse_ctrl = 8, .sentry = 2, .sentry_ms = 200,
         .timeout_ms = 300000};
#define ACC_AVAILABLE 2u
/* HIGHCONTRASTA: its pointer is as wide as the build's (12 bytes on the 32-bit guest). */
struct acc_contrast { UINT cb; DWORD flags; char *scheme; };
static int acc_copy_name(char *to, UINT size, const char *from) {
  UINT n = 0;
  while (n<size && from[n])
    n++;
  if (n >= size)
    return 0;
  w32_copy(to, from, n + 1);
  return 1;
}
static BOOL acc_size(const void *p, UINT param, UINT size) {
  if (!p || param != size || w32_u32(p) != size)
    return u32_fail(87);
  return 1;
}
static BOOL acc_get(UINT action, UINT param, void *out) {
  uint8_t *o = out;
  switch (action) {
  case 58: /* SPI_GETSTICKYKEYS */
    if (!acc_size(out, param, 8))
      return 0;
    w32_put32(o + 4, (u32_input_value(DESK_INPUT_STICKY) | ACC_AVAILABLE) & 0x1ffu);
    return 1;
  case 50: /* SPI_GETFILTERKEYS */
    if (!acc_size(out, param, 24))
      return 0;
    w32_put32(o + 4, (u32_input_value(DESK_INPUT_FILTER) | ACC_AVAILABLE) & 0x7fu);
    w32_put32(o + 8, u32_input_value(DESK_INPUT_FILTER_WAIT));
    w32_put32(o + 12, u32_input_value(DESK_INPUT_FILTER_DELAY));
    w32_put32(o + 16, u32_input_value(DESK_INPUT_FILTER_REPEAT));
    w32_put32(o + 20, u32_input_value(DESK_INPUT_FILTER_BOUNCE));
    return 1;
  case 52: /* SPI_GETTOGGLEKEYS */
    if (!acc_size(out, param, 8))
      return 0;
    w32_put32(o + 4, (u32_input_value(DESK_INPUT_ACCESS_TOGGLE) | ACC_AVAILABLE) & 0x3fu);
    return 1;
  case 54: /* SPI_GETMOUSEKEYS */
    if (!acc_size(out, param, 28))
      return 0;
    w32_put32(o + 4, (u32_input_value(DESK_INPUT_MOUSE_KEYS) | ACC_AVAILABLE) & 0xffu);
    w32_put32(o + 8, u32_input_value(DESK_INPUT_MOUSE_MAX));
    w32_put32(o + 12, u32_input_value(DESK_INPUT_MOUSE_TIME));
    w32_put32(o + 16, u32_input_value(DESK_INPUT_MOUSE_CTRL));
    w32_put32(o + 20, 0);
    w32_put32(o + 24, 0);
    return 1;
  case 64: { /* SPI_GETSOUNDSENTRY: fx-bc-acc1, the desktop's system-wide record */
    if (!acc_size(out, param, 48))
      return 0;
    UINT dos = u32_input_value(DESK_INPUT_SENTRY_DOS);
    w32_fill(o + 4, 0, 44);
    w32_put32(o + 4, (u32_input_value(DESK_INPUT_SENTRY) | ACC_AVAILABLE) & 0x7u);
    w32_put32(o + 8, dos);                       /* iFSTextEffect: SSTF_NONE, SSTF_BORDER or SSTF_DISPLAY */
    w32_put32(o + 12, acc.sentry_ms);
    w32_put32(o + 20, dos ? 3u : 0u);            /* iFSGrafEffect: graphics flash the display (SSGF_DISPLAY) */
    w32_put32(o + 24, acc.sentry_ms);
    w32_put32(o + 32, u32_input_value(DESK_INPUT_SENTRY_EFFECT));
    w32_put32(o + 36, acc.sentry_ms);
    return 1;
  }
  case 66: { /* SPI_GETHIGHCONTRAST fills a system-owned name pointer (no caller buffer size exists). */
    if (!acc_size(out, param, sizeof(struct acc_contrast)))
      return 0;
    struct acc_contrast *hc = out;
    hc->flags = contrast_flags;
    hc->scheme = (char *)hc_palettes[contrast_scheme].name;
    return 1;
  }
  case 60: /* SPI_GETACCESSTIMEOUT */
    if (!acc_size(out, param, 12))
      return 0;
    w32_put32(o + 4, u32_input_value(DESK_INPUT_TIMEOUT) & 3u);
    w32_put32(o + 8, u32_input_value(DESK_INPUT_TIMEOUT_MS));
    return 1;
  default:
    return -1;
  }
}
static BOOL acc_set(UINT action, UINT param, const void *in) {
  const uint8_t *i = in;
  switch (action) {
  case 59: /* SPI_SETSTICKYKEYS */
    if (!acc_size(in, param, 8))
      return 0;
    acc.sticky = w32_u32(i + 4) & 0x1ffu;
    return 1;
  case 51: { /* SPI_SETFILTERKEYS: BounceKeys excludes the other three (FILTERKEYS remarks), 20 s at most */
    if (!acc_size(in, param, 24))
      return 0;
    DWORD wait = w32_u32(i + 8), delay = w32_u32(i + 12),
          repeat = w32_u32(i + 16), bounce = w32_u32(i + 20);
    if (wait > 20000 || delay > 20000 || repeat > 20000 || bounce > 20000 ||
        (bounce ? (wait || delay || repeat) : (!wait || !delay || !repeat)))
      return u32_fail(87);
    acc.filter = w32_u32(i + 4) & 0x107fu;
    acc.wait = wait; acc.delay = delay; acc.repeat = repeat; acc.bounce = bounce;
    return 1;
  }
  case 53: /* SPI_SETTOGGLEKEYS */
    if (!acc_size(in, param, 8))
      return 0;
    acc.toggle = w32_u32(i + 4) & 0x3fu;
    return 1;
  case 55: { /* SPI_SETMOUSEKEYS: the Windows NT ranges, reserved fields zero */
    if (!acc_size(in, param, 28))
      return 0;
    DWORD max = w32_u32(i + 8), time = w32_u32(i + 12), ctrl = w32_u32(i + 16);
    if (max < 10 || max > 360 || time < 1000 || time > 5000 || !ctrl ||
        ctrl > 32 || w32_u32(i + 20) || w32_u32(i + 24))
      return u32_fail(87);
    acc.mouse = w32_u32(i + 4) & 0xffu;
    acc.mouse_max = max; acc.mouse_time = time; acc.mouse_ctrl = ctrl;
    return 1;
  }
  case 65: /* SPI_SETSOUNDSENTRY: system-wide since fx-bc-acc1 (sentry_set below) */
    return -1;
  case 67: { /* SPI_SETHIGHCONTRAST */
    if (!acc_size(in, param, sizeof(struct acc_contrast)))
      return 0;
    const struct acc_contrast *hc = in;
    unsigned scheme=contrast_scheme;
    if(hc->scheme) {
      char name[64];
      if(!acc_copy_name(name,sizeof(name),hc->scheme)) return u32_fail(87);
      int index=hc_index(name);
      if(index<0) return u32_fail(87);
      scheme=(unsigned)index;
    }
    u32_contrast_load(hc->flags&0x7fu,scheme,1);
    return 1;
  }
  case 61: /* SPI_SETACCESSTIMEOUT */
    if (!acc_size(in, param, 12))
      return 0;
    acc.timeout = w32_u32(i + 4) & 3u;
    acc.timeout_ms = w32_u32(i + 8);
    return 1;
  default:
    return -1;
  }
}
static BOOL put_bool(void *out, UINT value) {
  if (!out)
    return u32_fail(87);
  *(BOOL *)out = (BOOL)value;
  return 1;
}
static BOOL spi_get(UINT action, UINT param, void *out) {
  switch (action) {
  case 1: /* SPI_GETBEEP */
    return put_bool(out, spi.beep);
  case 13: /* SPI_ICONHORIZONTALSPACING / 24 VERTICAL: get when pvParam */
  case 24:
    if (!out)
      return -1;
    *(int *)out = (appearance_set || (contrast_flags&1)) ? appearance_metric(action==13 ? AP_ICON_X : AP_ICON_Y,75) : (int)(action == 13 ? spi.icon_x : spi.icon_y);
    return 1;
  case 25: /* SPI_GETICONTITLEWRAP */
    return put_bool(out, spi.title_wrap);
  case 27: /* SPI_GETMENUDROPALIGNMENT */
    return put_bool(out, spi.menu_drop);
  case 31: /* SPI_GETICONTITLELOGFONT */
    if (!out)
      return u32_fail(87);
    if(appearance_set || (contrast_flags&1)) { appearance_font(out,AP_ICON); return 1; }
    if (spi.font_set)
      w32_copy(out, spi.icon_font, 60);
    else
      logfont(out, 0);
    return 1;
  case 41: { /* SPI_GETNONCLIENTMETRICS */
    if (!out || w32_u32(out) != 340)
      return u32_fail(87);
    uint8_t *p = out;
    if (spi.ncm_set) {
      w32_copy(p + 4, spi.ncm + 4, 336);
      return 1;
    }
    if(appearance_set || (contrast_flags&1)) {
      const struct appearance *a=effective_appearance();
      w32_fill(p+4,0,336);
      w32_put32(p+4,appearance_metric(AP_ACTIVE_BORDER,3));
      w32_put32(p+8,appearance_metric(AP_SCROLLBAR,16)); w32_put32(p+12,ap_scale(a,a->dimension[AP_SCROLL_HEIGHT]));
      w32_put32(p+16,ap_scale(a,a->dimension[AP_CAPTION_WIDTH])); w32_put32(p+20,appearance_metric(AP_ACTIVE_TITLE,24));
      appearance_font(p+24,AP_ACTIVE_TITLE);
      w32_put32(p+84,ap_scale(a,a->dimension[AP_SMALL_WIDTH])); w32_put32(p+88,appearance_metric(AP_SMALL_TITLE,18));
      appearance_font(p+92,AP_SMALL_TITLE);
      w32_put32(p+152,ap_scale(a,a->dimension[AP_MENU_WIDTH])); w32_put32(p+156,appearance_metric(AP_MENU,18));
      appearance_font(p+160,AP_MENU); appearance_font(p+220,AP_TOOLTIP); appearance_font(p+280,AP_MESSAGE);
      return 1;
    }
    w32_fill(p + 4, 0, 336);
    w32_put32(p + 4, 1);
    w32_put32(p + 8, 16);
    w32_put32(p + 12, 16);
    w32_put32(p + 16, 18);
    w32_put32(p + 20, 20);   /* fx-syscolor round 2: iCaptionHeight = SM_CYCAPTION 21 - SM_CYBORDER */
    logfont(p + 24, 1);
    w32_put32(p + 84, 15);   /* fx-syscolor round 3: iSmCaptionWidth/iSmCaptionHeight 15, as GetSystemMetrics 51-53 */
    w32_put32(p + 88, 15);
    logfont(p + 92, 0);
    w32_put32(p + 152, 18);
    w32_put32(p + 156, 18);
    logfont(p + 160, 0);
    logfont(p + 220, 0);
    logfont(p + 280, 0);
    return 1;
  }
  case 43: /* SPI_GETMINIMIZEDMETRICS */
    if (!out || w32_u32(out) != 20)
      return u32_fail(87);
    if (spi.minimized_set) {
      w32_copy((uint8_t *)out + 4, spi.minimized + 4, 16);
      return 1;
    }
    w32_put32((uint8_t *)out + 4, 160);
    w32_put32((uint8_t *)out + 8, 0);
    w32_put32((uint8_t *)out + 12, 0);
    w32_put32((uint8_t *)out + 16, 8);
    return 1;
  case 45: /* SPI_GETICONMETRICS */
    if (!out || w32_u32(out) != 76)
      return u32_fail(87);
    if (spi.icons_set) {
      w32_copy((uint8_t *)out + 4, spi.icon_metrics + 4, 72);
      return 1;
    }
    w32_put32((uint8_t *)out + 4, (appearance_set || (contrast_flags&1)) ? appearance_metric(AP_ICON_X,75) : spi.icon_x);
    w32_put32((uint8_t *)out + 8, (appearance_set || (contrast_flags&1)) ? appearance_metric(AP_ICON_Y,75) : spi.icon_y);
    w32_put32((uint8_t *)out + 12, spi.title_wrap);
    if(appearance_set || (contrast_flags&1)) appearance_font((uint8_t *)out+16,AP_ICON);
    else logfont((uint8_t *)out + 16, 0);
    return 1;
  case 48: /* SPI_GETWORKAREA */
    if (!out)
      return u32_fail(87);
    GetSystemMetrics(0);
    /* fx-wormsplay: the work area is the screen less the desktop's bars
     * (Microsoft Learn, SystemParametersInfo SPI_GETWORKAREA: "not obscured
     * by the system taskbar or by application desktop toolbars"). The
     * desktop's top bar is not on a screen leased to this process (the
     * desktop is suspended; the mode and every pixel are the program's), so
     * there the work area is the whole leased screen. MFC's CenterWindow and
     * the dialog manager clamp a dialog to its top-left: with the top bar's
     * 24 rows Worms Armageddon's 640x480 front end would start 24 rows down,
     * where Windows 98 (taskbar at the bottom) puts it at 0,0. */
    *(RECT *)out =
        spi.work_set ? spi.work
        : u32_display_leased() ? (RECT){0, 0, u32_screen_w, u32_screen_h}
                               : (RECT){0, DESK_TOPBAR_BASE, u32_screen_w, u32_screen_h};   /* below the desktop's top bar */
    return 1;
  case 68: /* SPI_GETKEYBOARDPREF */
    return put_bool(out, spi.keyboard_pref);
  case 72: /* SPI_GETANIMATION */
    if (!out || w32_u32(out) != 8)
      return u32_fail(87);
    w32_put32((uint8_t *)out + 4, spi.min_animate);
    return 1;
  case 112: /* SPI_GETMOUSESPEED */
    if (!out)
      return u32_fail(87);
    *(int *)out = (int)spi.mouse_speed;
    return 1;
  default:
    return acc_get(action, param, out);
  }
}
static BOOL spi_set(UINT action, UINT param, void *in) {
  switch (action) {
  case 2: /* SPI_SETBEEP: uiParam */
    spi.beep = !!param;
    return 1;
  case 13: /* pvParam NULL: uiParam is the new spacing */
  case 24:
    if (param < 32 || param > 4096)
      return u32_fail(87);
    *(action == 13 ? &spi.icon_x : &spi.icon_y) = param;
    return 1;
  case 20: /* SPI_SETDESKWALLPAPER, 21 SETDESKPATTERN: the desktop owns these */
  case 21:
  case 87: /* SPI_SETCURSORS / 88 SPI_SETICONS: reload from the registry */
  case 88:
    return 1;
  case 26: /* SPI_SETICONTITLEWRAP: uiParam */
    spi.title_wrap = !!param;
    return 1;
  case 28: /* SPI_SETMENUDROPALIGNMENT: uiParam */
    spi.menu_drop = !!param;
    return 1;
  case 29: /* SPI_SETDOUBLECLKWIDTH / 30 HEIGHT: uiParam */
  case 30:
    if (param > 1024)
      return u32_fail(87);
    *(action == 29 ? &spi.click_w : &spi.click_h) = param;
    return 1;
  case 32: /* SPI_SETDOUBLECLICKTIME: uiParam */
    return SetDoubleClickTime(param);
  case 33: /* SPI_SETMOUSEBUTTONSWAP: uiParam */
    spi.swap = !!param;
    return 1;
  case 34: /* SPI_SETICONTITLELOGFONT: pvParam LOGFONTA, uiParam its size */
    if (!in || (param && param != 60))
      return u32_fail(87);
    w32_copy(spi.icon_font, in, 60);
    spi.font_set = 1;
    return 1;
  case 42: /* SPI_SETNONCLIENTMETRICS */
    if (!in || w32_u32(in) != 340)
      return u32_fail(87);
    w32_copy(spi.ncm, in, 340);   /* no desktop record: this process's own (with one: appearance_spi_ncm) */
    spi.ncm_set = 1;
    return 1;
  case 44: /* SPI_SETMINIMIZEDMETRICS */
    if (!in || w32_u32(in) != 20)
      return u32_fail(87);
    w32_copy(spi.minimized, in, 20);
    spi.minimized_set = 1;
    return 1;
  case 46: /* SPI_SETICONMETRICS */
    if (!in || w32_u32(in) != 76)
      return u32_fail(87);
    w32_copy(spi.icon_metrics, in, 76);
    spi.icon_x = w32_u32(spi.icon_metrics + 4);
    spi.icon_y = w32_u32(spi.icon_metrics + 8);
    spi.title_wrap = !!w32_u32(spi.icon_metrics + 12);
    spi.icons_set = 1;
    return 1;
  case 47: { /* SPI_SETWORKAREA: pvParam RECT, NULL = the full screen */
    GetSystemMetrics(0);
    RECT screen = {0, 0, u32_screen_w, u32_screen_h}, r;
    if (!in) {
      spi.work = screen;
      spi.work_set = 1;
      return 1;
    }
    r = *(const RECT *)in;
    if (IsRectEmpty(&r) || r.left < 0 || r.top < 0 ||
        r.right > screen.right || r.bottom > screen.bottom)
      return u32_fail(87);
    spi.work = r;
    spi.work_set = 1;
    return 1;
  }
  case 69: /* SPI_SETKEYBOARDPREF: uiParam */
    spi.keyboard_pref = !!param;
    return 1;
  case 73: /* SPI_SETANIMATION: pvParam ANIMATIONINFO */
    if (!in || w32_u32(in) != 8)
      return u32_fail(87);
    spi.min_animate = !!w32_u32((const uint8_t *)in + 4);
    return 1;
  case 113: /* SPI_SETMOUSESPEED: the value is pvParam itself (1..20) */
    if ((uintptr_t)in < 1 || (uintptr_t)in > 20)
      return u32_fail(87);
    spi.mouse_speed = (UINT)(uintptr_t)in;
    return 1;
  default:
    return acc_set(action, param, in);
  }
}
static BOOL acc_shared(UINT action, UINT param, void *out, UINT flags) {
  UINT key=action==59 ? DESK_INPUT_STICKY : action==51 ? DESK_INPUT_FILTER :
      action==53 ? DESK_INPUT_ACCESS_TOGGLE : action==55 ? DESK_INPUT_MOUSE_KEYS :
      action==61 ? DESK_INPUT_TIMEOUT : 0;
  if (!key) return -1;
  if (!acc_set(action,param,out)) return 0;
  UINT count=key==DESK_INPUT_FILTER ? 5 : key==DESK_INPUT_MOUSE_KEYS ? 4 : key==DESK_INPUT_TIMEOUT ? 2 : 1;
  uint8_t data[28];
  UINT state=key==DESK_INPUT_STICKY ? acc.sticky : key==DESK_INPUT_FILTER ? acc.filter :
      key==DESK_INPUT_ACCESS_TOGGLE ? acc.toggle : key==DESK_INPUT_MOUSE_KEYS ? acc.mouse : acc.timeout;
  desk_put32(data,key); desk_put32(data+4,state); desk_put32(data+8,flags&3);
  for (UINT k=1;k<count;k++) desk_put32(data+8+k*4,w32_u32((uint8_t *)out+4+k*4));
  static struct u32_window context;   /* see u32_input_setting: 4 KiB frame limit */
  w32_fill(&context,0,sizeof(context));
  return u32_wire(&context,DESK_INPUT_SETTINGS,data,12+4*(count-1),-1);
}
/* G10: share native desktop policy across all Win32 processes. */
BOOL u32_saver_command(UINT command, int value) {
  struct ciuki_screen_control q = {.version=CIUKI_SCREEN_VERSION,.size=sizeof(q),
                                  .action=command,.value=value};
  int32_t e=(int32_t)u32_backend.gate(CIUKI_SYS_DISPLAY,CIUKI_DISPLAY_SCREEN,U32_PTR(&q),0);
  return e<0 ? u32_fail(e==-22 ? 87 : 50) : 1;
}
static BOOL saver_spi(UINT action, UINT param, void *out, UINT flags) {
  BOOL get=action==14 || action==16 || action==114 || action==118;
  if (get && !out) return u32_fail(87);
  /* G32 owns passwords; never report a successful secure lock setter. */
  if (action==119) return u32_fail(120);
  if (action==118) { *(BOOL *)out=0; return 1; }
  struct ciuki_screen_control q={.version=CIUKI_SCREEN_VERSION,.size=sizeof(q),
      .action=get ? 0 : action,.value=(int32_t)param,
      .flags=(flags&1) ? CIUKI_SCREEN_PERSIST : 0};
  if (action==15 && param>INT32_MAX) return u32_fail(87);
  int32_t e=(int32_t)u32_backend.gate(CIUKI_SYS_DISPLAY,CIUKI_DISPLAY_SCREEN,U32_PTR(&q),0);
  if (e<0) return u32_fail(e==-22 ? 87 : 50);
  if (get) *(UINT *)out=action==14 ? q.timeout : action==16 ? q.enabled : q.running;
  if (action==97 && out) *(BOOL *)out=q.value;
  if (!get && (flags&2))
    for (UINT i=0;i<U32_WINDOWS;i++)
      if (u32_windows[i].handle && !u32_windows[i].parent)
        u32_notify_system(u32_windows[i].handle,0x1a,action,0);
  return 1;
}
/* fx-bc-acc1 (AC-3, AC-6): ShowSounds, SoundSentry and SerialKeys are the desktop's system-wide settings,
 * as in Windows 98: every program sees one value, SPIF_UPDATEINIFILE (1) also writes it to desktop.cfg and the
 * Accessibility Options applet shows it. They travel as DESK_INPUT_SETTINGS keys 15..21 (protocol.h). */
struct acc_serial { UINT cb; DWORD flags; char *active; char *port; UINT baud, state, active_reserved; };
static BOOL acc_global(UINT action, UINT param, void *out, UINT flags)
{
  const uint8_t *i = out;
  switch (action) {
  case 56: /* SPI_GETSHOWSOUNDS */
    return put_bool(out, !!u32_input_value(DESK_INPUT_SHOW_SOUNDS));
  case 57: /* SPI_SETSHOWSOUNDS: uiParam */
    return u32_input_setting(DESK_INPUT_SHOW_SOUNDS, !!param, flags);
  case 65: { /* SPI_SETSOUNDSENTRY: SOUNDSENTRY remarks; the effect DLL and ordinal are reserved (no custom effects) */
    if (!acc_size(out, param, 48))
      return 0;
    DWORD effect = w32_u32(i + 32), text = w32_u32(i + 8), graphics = w32_u32(i + 20);
    if (effect > 3 || text > 3 || text == 1 || (graphics && graphics != 3) || w32_u32(i + 40) || w32_u32(i + 44))
      return u32_fail(87);
    if (w32_u32(i + 36))
      acc.sentry_ms = w32_u32(i + 36);
    return u32_input_setting(DESK_INPUT_SENTRY, (w32_u32(i + 4) & 0x7u) | ACC_AVAILABLE, flags) &&
           u32_input_setting(DESK_INPUT_SENTRY_EFFECT, effect, flags) &&
           u32_input_setting(DESK_INPUT_SENTRY_DOS, text ? text : graphics, flags);
  }
  case 62: { /* SPI_GETSERIALKEYS: the active port is a system-owned name, as HIGHCONTRAST's scheme */
    static char port[8];
    if (!acc_size(out, param, sizeof(struct acc_serial)))
      return 0;
    struct acc_serial *sk = out;
    UINT state = u32_input_value(DESK_INPUT_SERIAL), number = u32_input_value(DESK_INPUT_SERIAL_PORT);
    w32_copy(port, "COM1", 5); port[3] = (char)('0' + (number >= 1 && number <= 4 ? number : 1));
    sk->flags = (state | ACC_AVAILABLE) & 0x7u;
    sk->active = (state & 1) ? port : 0; sk->port = 0;
    sk->baud = u32_input_value(DESK_INPUT_SERIAL_BAUD);
    sk->state = (state & 1) ? 2 : 0;   /* iPortState 2: all input on the port is SerialKeys commands */
    sk->active_reserved = 0;
    return 1;
  }
  case 63: { /* SPI_SETSERIALKEYS: lpszActivePort "COM1".."COM4" (NULL keeps the port), CBR_* rates */
    if (!acc_size(out, param, sizeof(struct acc_serial)))
      return 0;
    const struct acc_serial *sk = out;
    UINT number = u32_input_value(DESK_INPUT_SERIAL_PORT), baud = sk->baud ? sk->baud : u32_input_value(DESK_INPUT_SERIAL_BAUD);
    if (sk->active) {
      const char *s = sk->active;
      if ((s[0] | 32) != 'c' || (s[1] | 32) != 'o' || (s[2] | 32) != 'm' || s[3] < '1' || s[3] > '4' || s[4])
        return u32_fail(87);
      number = (UINT)(s[3] - '0');
    }
    if (sk->port || sk->state > 2 || !sk_baud_valid(baud))
      return u32_fail(87);
    UINT on = (sk->flags & 1) && sk->state != 0 ? 1u : 0u;
    return u32_input_setting(DESK_INPUT_SERIAL_PORT, number, flags) &&
           u32_input_setting(DESK_INPUT_SERIAL_BAUD, baud, flags) &&
           u32_input_setting(DESK_INPUT_SERIAL, ((sk->flags & 0x4u) | on) | ACC_AVAILABLE, flags);
  }
  default:
    return -1;
  }
}
BOOL W32API SystemParametersInfoA(UINT action, UINT param, void *out,
                                  UINT flags) {
  U32_GUARD;
  u32_input_refresh();
  if(action==3 || action==4) {
    if(!out) return u32_fail(87);
    if(action==3) {
      for(UINT k=0;k<3;k++) ((int *)out)[k]=(int)u32_input_value(DESK_INPUT_MOUSE_THRESHOLD1+k);
      return 1;
    }
    const int *m=out;
    if(m[0]<0 || m[1]<0 || m[2]<0 || m[2]>2) return u32_fail(87);
    uint8_t data[20]; desk_put32(data,DESK_INPUT_MOUSE_THRESHOLD1);
    desk_put32(data+4,(UINT)m[0]); desk_put32(data+8,flags&3);
    desk_put32(data+12,(UINT)m[1]); desk_put32(data+16,(UINT)m[2]);
    static struct u32_window context;
    w32_fill(&context,0,sizeof(context));
    return u32_wire(&context,DESK_INPUT_SETTINGS,data,sizeof(data),-1);
  }
  UINT key=action==10 || action==11 ? DESK_INPUT_SPEED : action==22 || action==23 ? DESK_INPUT_DELAY :
      action==94 || action==93 ? DESK_INPUT_TRAILS : action==104 || action==105 ? DESK_INPUT_WHEEL :
      action==112 || action==113 ? DESK_INPUT_MOUSE_SPEED : action==33 ? DESK_INPUT_SWAP :
      action==32 ? DESK_INPUT_DOUBLE_CLICK : 0;
  if(key) {
    BOOL get=action==10 || action==22 || action==94 || action==104 || action==112;
    if(get) {
      if(!out)return u32_fail(87);
      UINT value=u32_input_value(key);
      if(key==DESK_INPUT_WHEEL && value==101)value=0xffffffffu;
      *(UINT *)out=value;return 1;
    }
    UINT value=action==113 ? (UINT)(uintptr_t)out : param;
    if(key==DESK_INPUT_SPEED && value>31)value=31;
    if(key==DESK_INPUT_WHEEL && value==0xffffffffu)value=101;
    if(key==DESK_INPUT_MOUSE_SPEED) {if(value<1 || value>20)return u32_fail(87);}
    if(key==DESK_INPUT_SWAP)value=!!value;
    if(key==DESK_INPUT_DOUBLE_CLICK)value=value ? (value>5000 ? 5000 : value) : 500;
    BOOL result=u32_input_setting(key,value,flags);
    return result;
  }
  if (action==59 || action==51 || action==53 || action==55 || action==61)
    return acc_shared(action,param,out,flags);
  /* fx-xprocwin round 2: the foreground lock settings are the desktop's. */
  if (action==0x2000 || action==0x2001 || action==0x2004 || action==0x2005)
    return u32_foreground_spi(action,out,flags);
  if (action==56 || action==57 || action==62 || action==63 || action==65) {
    BOOL global=acc_global(action,param,out,flags);
    if(global==1 && (flags&2) && action!=56 && action!=62)
      for(UINT i=0;i<U32_WINDOWS;i++)
        if(u32_windows[i].handle && !u32_windows[i].parent) u32_notify_system(u32_windows[i].handle,0x1a,action,0);
    return global;
  }
  u32_settings();
  /* fx-deskmotion: ANIMATIONINFO.iMinAnimate is the desktop's window
   * animation setting (Display Properties > Effects, AP_NO_WINDOW_ANIMATION).
   * fx-xprocwin round 5: the four Effects and NONCLIENTMETRICS are written through the desktop
   * (appearance_spi_send); without a record yet USER answers the last value it set. */
  if(action==72) {
    if(!out || w32_u32(out)!=8) return u32_fail(87);
    w32_put32((uint8_t *)out+4,!(effects_now()&AP_NO_WINDOW_ANIMATION)); return 1;
  }
  if(action==38 || action==74 || action==0x1002)
    return put_bool(out,!!(effects_now()&(action==38 ? AP_FULL_DRAG : action==74 ? AP_SMOOTH : AP_MENU_ANIMATION)));
  BOOL written=-1;
  if(action==73) {
    if(!out || w32_u32(out)!=8) return u32_fail(87);
    written=appearance_spi_effect(action,w32_u32((const uint8_t *)out+4)!=0,flags);
    if(written) spi.min_animate=!!w32_u32((const uint8_t *)out+4);
  } else if(action==37 || action==75 || action==0x1003)
    written=appearance_spi_effect(action,action==0x1003 ? !!(uintptr_t)out : !!param,flags);
  else if(action==42 && appearance_set) {
    if(!out || w32_u32(out)!=340) return u32_fail(87);
    written=appearance_spi_ncm(out,flags);
  }
  if(written!=(BOOL)-1) {
    if(written && (flags&2)) for(UINT i=0;i<U32_WINDOWS;i++)
      if(u32_windows[i].handle && !u32_windows[i].parent) u32_notify_system(u32_windows[i].handle,0x1a,action,0);
    return written;
  }
  if (action==14 || action==15 || action==16 || action==17 || action==97 ||
      action==114 || action==118 || action==119) return saver_spi(action,param,out,flags);
  static const struct {
    UINT get, set, value;
  } values[] = {{5, 6, 1},   {10, 11, 31},
                {22, 23, 1}, {38, 37, 1},     {70, 71, 0},   {74, 75, 1},
                {94, 93, 0}, {102, 103, 400}, {104, 105, 3}, {106, 107, 400}};
  BOOL setter = 0, result = (BOOL)-1;
  for (UINT i = 0; i < sizeof(values) / sizeof(*values); i++) {
    UINT key = values[i].get;
    if (action == key) {
      if (!out)
        return u32_fail(87);
      *(DWORD *)out = setting_written[key] ? settings[key] : values[i].value;
      return 1;
    }
    if (action == values[i].set) {
      settings[key] = param;
      setting_written[key] = 1;
      setter = 1;
      result = 1;
    }
  }
  if (result == (BOOL)-1) {
    result = spi_get(action, param, out);
    if (result == (BOOL)-1) {
      result = spi_set(action, param, out);
      setter = result == 1;
    }
  }
  if (result == (BOOL)-1)
    return u32_fail(120);
  if (setter && (flags & 2))
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle && !u32_windows[i].parent)
        u32_notify_system(u32_windows[i].handle,0x1a, action, 0);
  return result;
}
/* MessageBeep plays the user's system sound for the icon (the desktop owns the
 * scheme, volume and mute): MB_ICONERROR/HAND/STOP -> Error, MB_ICONEXCLAMATION
 * and MB_ICONWARNING -> Error (the scheme has one alert sound), MB_ICONQUESTION
 * -> Question, MB_ICONASTERISK/INFORMATION and MB_OK or any other value (and
 * 0xFFFFFFFF, the simple beep) -> Information. The sound is queued and the call
 * returns; with SPI_SETBEEP off, or before the process has a window to carry the
 * request, nothing is played and the call still succeeds. */
BOOL W32API MessageBeep(UINT type) {
  U32_GUARD;
  if (!spi.beep)
    return 1;
  UINT event = type == 0x10 || type == 0x30 ? SOUND_ERROR
               : type == 0x20               ? SOUND_QUESTION
                                            : SOUND_INFORMATION;
  struct u32_thread *t=u32_thread();
  struct u32_window *active=t ? u32_window(t->input->active) : 0;
  for (UINT i = 0; i <= U32_WINDOWS; i++) {
    struct u32_window *w = i ? &u32_windows[i-1] : active;
    if (!w || !w->handle || !w->wire)
      continue;
    uint8_t data[4];
    desk_put32(data, event);
    u32_wire(w, DESK_V3_SOUND, data, 4, -1);
    return 1;
  }
  return 1;
}
BOOL W32API ExitWindowsEx(UINT flags, DWORD reserved) {
  U32_GUARD;
  (void)reserved;
  if (flags & ~0x1fu)
    return u32_fail(87);
  struct {struct w32r_request r;char empty[2];} a={.r={.version=1,.op=W32R_SHUTDOWN,
    .index=W32R_SHUTDOWN_REQUEST,.flags=flags,.path_bytes=1,.name_bytes=1}};
  struct w32r_reply reply;DWORD used=0;
  DWORD e=u32_backend.rpc(&a,sizeof(a.r)+2,&reply,sizeof(reply),&used);
  if(!e)e=used==sizeof(reply)?reply.error:13;
  return e?u32_fail(e):1;
}
