/* fx-rtfm round 2: Win32 fixtures of the area self-test's file-interchange (XF-1..XF-4) and common file dialog
 * (CD-8), keyboard, clipboard and fx-cxrtstnw checks. Built by scripts/win32/rtfm_fixture.py (RTFM_MODE, RTFM_SAMPLES: the generated sample
 * header) and staged in /System/Win32/Fixtures. Each program writes its sample files into a scratch folder it
 * creates under the Win32 temporary folder and removes before it exits, whatever the result, and calls the
 * system DLLs as a Windows 98 program does. Exit code: bit n set when sub-check n failed (0 = all passed), so the
 * desktop's "[win32] exit pid=<p> code=<mask>" record in BOOT.LOG names the failures; bit 31 = no scratch folder.
 * A failed sub-check also writes "[rtfm] FAIL <mode>.<n> step=<s>" to the inherited native stderr (the serial
 * log), as dialogs-exercise.exe does. No CRT: entry point entry@0.
 * Sources: Microsoft LoadImage, GetIconInfo, GetDIBits, MCI command strings (status ... track, number of tracks,
 * current track), AVIFileOpen/AVIStreamRead, OPENFILENAME/OFNHookProc/CDN_INITDONE/CDM_SETCONTROLTEXT reference
 * pages; Wine 10.0 dlls/comdlg32/filedlg.c (CDN_INITDONE after the controls are filled; edt1 is the file name)
 * and dlls/comdlg32/tests/filedlg.c (hooks that post IDOK).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include <stdint.h>
#include <ciuki/abi.h>

#define W32API __attribute__((stdcall))
typedef uint32_t DWORD;
typedef int BOOL;
typedef void *HANDLE;
typedef unsigned UINT;
typedef intptr_t LPARAM;
typedef uintptr_t WPARAM;

extern __attribute__((noreturn)) void W32API ExitProcess(UINT);
extern DWORD W32API GetTempPathA(DWORD, char *);
extern BOOL W32API CreateDirectoryA(const char *, void *);
extern BOOL W32API RemoveDirectoryA(const char *);
extern HANDLE W32API CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
extern BOOL W32API WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
extern BOOL W32API CloseHandle(HANDLE);
extern BOOL W32API DeleteFileA(const char *);
extern BOOL W32API SetFileAttributesA(const char *, DWORD);
extern DWORD W32API GetCurrentProcessId(void);
extern DWORD W32API GetTickCount(void);
extern HANDLE W32API GetModuleHandleA(const char *);

void *memset(void *d, int c, size_t n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
static size_t length(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static __attribute__((unused)) int same(const void *a, const void *b, size_t n) { const unsigned char *p = a, *q = b; while (n--) if (*p++ != *q++) return 0; return 1; }
/* Paths compare as Windows does: case-insensitively (the shell may report another case than GetTempPath). */
static __attribute__((unused)) int equal(const char *a, const char *b)
{
  for (;; a++, b++) {
    char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
    if (x != y) return 0;
    if (!x) return 1;
  }
}
static char *append(char *out, size_t cap, const char *s)
{
  size_t at = length(out);
  while (*s && at + 1 < cap) out[at++] = *s++;
  out[at] = 0;
  return out;
}
static char *append_number(char *out, size_t cap, DWORD v)
{
  char digits[12]; int i = 11; digits[i] = 0;
  do digits[--i] = (char)('0' + v % 10); while ((v /= 10) && i);
  return append(out, cap, digits + i);
}
static __attribute__((unused)) DWORD number(const char *s)
{
  DWORD v = 0;
  while (*s == ' ') s++;
  if (*s < '0' || *s > '9') return 0xffffffffu;
  while (*s >= '0' && *s <= '9') v = v * 10 + (DWORD)(*s++ - '0');
  return *s ? 0xffffffffu : v;
}

static void stderr_line(const char *text)
{
  int32_t written;
  __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                   : "=a"(written)
                   : "a"(CIUKI_SYS_WRITE), "b"(2), "c"(text), "d"(length(text)), "S"(0), "D"(0)
                   : "memory", "cc");
  (void)written;
}

#define RTFM_SCRATCH_FAILED 0x80000000u
static DWORD failed;
static const char *mode_name;
/* Records sub-check `bit`: step 0 passed, otherwise the first step that did not hold. */
static void report(unsigned bit, unsigned step)
{
  if (!step) return;
  failed |= 1u << bit;
  char line[96] = "[rtfm] FAIL ";
  append(line, sizeof(line), mode_name); append(line, sizeof(line), ".");
  append_number(line, sizeof(line), bit); append(line, sizeof(line), " step=");
  append_number(line, sizeof(line), step); append(line, sizeof(line), "\n");
  stderr_line(line);
}

/* ---- the scratch folder ---- */
#define RTFM_FILES 16
static char scratch[200];
static char written[RTFM_FILES][232];
static unsigned written_count;
static int scratch_create(void)
{
  char base[160];
  DWORD n = GetTempPathA(sizeof(base), base);
  const char *candidates[2] = {n && n < sizeof(base) ? base : "C:\\WINDOWS\\TEMP\\", "C:\\WINDOWS\\TEMP\\"};
  for (unsigned i = 0; i < 2; i++) {
    scratch[0] = 0;
    append(scratch, sizeof(scratch), candidates[i]);
    if (scratch[length(scratch) - 1] != '\\') append(scratch, sizeof(scratch), "\\");
    append(scratch, sizeof(scratch), "RTFM"); append_number(scratch, sizeof(scratch), GetCurrentProcessId() % 100000u);
    if (CreateDirectoryA(scratch, 0)) return 1;
  }
  return 0;
}
static void scratch_path(char *out, size_t cap, const char *name)
{
  out[0] = 0; append(out, cap, scratch); append(out, cap, "\\"); append(out, cap, name);
}
/* Writes a sample into the scratch folder; 0 on failure. */
static __attribute__((unused)) int sample(const char *name, const void *data, DWORD size, char *path, size_t cap)
{
  scratch_path(path, cap, name);
  HANDLE f = CreateFileA(path, 0x40000000u, 0, 0, 1 /* CREATE_NEW */, 0x80, 0);
  if (!f || f == (HANDLE)(intptr_t)-1) return 0;
  if (written_count < RTFM_FILES) { written[written_count][0] = 0; append(written[written_count++], sizeof(*written), path); }
  DWORD done = 0;
  BOOL ok = WriteFile(f, data, size, &done, 0) && done == size;
  return CloseHandle(f) && ok;
}
static void scratch_remove(void)
{
  unsigned error=0;
  for (unsigned i = 0; i < written_count; i++) {
    SetFileAttributesA(written[i], 0x80);
    if (!DeleteFileA(written[i])) error=1;
  }
  if (!RemoveDirectoryA(scratch)) error=1;
  report(30,error); /* cleanup is part of the fixture's verdict */
}

#if RTFM_MODE == 1 || RTFM_MODE == 2
/* ---- GDI: bitmaps and their pixels ---- */
typedef struct { int32_t bmType, bmWidth, bmHeight, bmWidthBytes; uint16_t bmPlanes, bmBitsPixel; void *bmBits; } BITMAP;
typedef struct {
  DWORD biSize; int32_t biWidth, biHeight; uint16_t biPlanes, biBitCount;
  DWORD biCompression, biSizeImage; int32_t biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
extern int W32API GetObjectA(HANDLE, int, void *);
extern HANDLE W32API CreateCompatibleDC(HANDLE);
extern BOOL W32API DeleteDC(HANDLE);
extern int W32API GetDIBits(HANDLE, HANDLE, UINT, UINT, void *, void *, UINT);
extern BOOL W32API DeleteObject(HANDLE);
extern HANDLE W32API LoadImageA(HANDLE, const char *, UINT, int, int, UINT);
#define IMAGE_BITMAP 0u
#define IMAGE_ICON 1u
#define IMAGE_CURSOR 2u
#define LR_LOADFROMFILE 0x10u
struct rtfm_pixel { uint8_t x, y; DWORD rgb; };
static uint32_t pixels[64 * 64];
/* The bitmap's pixels as 32 bpp top-down 0x00RRGGBB (GetDIBits, BI_RGB). */
static int read_pixels(HANDLE bitmap, int width, int height)
{
  struct { BITMAPINFOHEADER h; DWORD colors[256]; } info;
  memset(&info, 0, sizeof(info));
  info.h.biSize = sizeof(info.h); info.h.biWidth = width; info.h.biHeight = -height;
  info.h.biPlanes = 1; info.h.biBitCount = 32;
  if (width <= 0 || height <= 0 || width * height > 64 * 64) return 0;
  HANDLE dc = CreateCompatibleDC(0);
  if (!dc) return 0;
  int lines = GetDIBits(dc, bitmap, 0, (UINT)height, pixels, &info, 0);
  DeleteDC(dc);
  return lines == height;
}
/* Within 8 per channel: a DDB of a 15/16 bpp display keeps 5 or 6 bits. */
static int near(DWORD got, DWORD want)
{
  for (int shift = 0; shift < 24; shift += 8) {
    int a = (int)((got >> shift) & 255), b = (int)((want >> shift) & 255);
    if (a - b > 8 || b - a > 8) return 0;
  }
  return 1;
}
#endif

#if RTFM_MODE == 1
/* XF-1: LoadImage(IMAGE_BITMAP, LR_LOADFROMFILE): CORE 24/4 bpp, RLE8, RLE4, bfOffBits after a gap.
 * Sub-check n = rtfm_bitmaps[n]. Steps: 1 write, 2 load, 3 GetObject size, 4 GetDIBits, 5+k pixel k. */
struct rtfm_bitmap { const char *name; const unsigned char *data; DWORD size; int width, height; const struct rtfm_pixel *pixels; unsigned count; };
#include RTFM_SAMPLES
static unsigned bitmap_check(const struct rtfm_bitmap *b)
{
  char path[232];
  if (!sample(b->name, b->data, b->size, path, sizeof(path))) return 1;
  HANDLE h = LoadImageA(0, path, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE);
  if (!h) return 2;
  BITMAP bm; unsigned step = 0;
  if (GetObjectA(h, sizeof(bm), &bm) < (int)sizeof(bm) - 4 || bm.bmWidth != b->width || bm.bmHeight != b->height) step = 3;
  else if (!read_pixels(h, b->width, b->height)) step = 4;
  else
    for (unsigned k = 0; k < b->count && !step; k++)
      if (!near(pixels[b->pixels[k].y * b->width + b->pixels[k].x] & 0xffffffu, b->pixels[k].rgb)) step = 5 + k;
  DeleteObject(h);
  return step;
}
static void run(void)
{
  mode_name = "bitmaps";
  for (unsigned i = 0; i < sizeof(rtfm_bitmaps) / sizeof(*rtfm_bitmaps); i++) report(i, bitmap_check(&rtfm_bitmaps[i]));
}
#elif RTFM_MODE == 2
/* XF-2: RT_GROUP_ICON/RT_ICON layouts through LoadImage(IMAGE_ICON) and GetIconInfo, the CUR file through
 * LoadImage(IMAGE_CURSOR, LR_LOADFROMFILE) and its RT_CURSOR twin, and (round 3) a stand-alone .ico of three sizes
 * through LoadImage(IMAGE_ICON, LR_LOADFROMFILE) at each size of rtfm_icon_cases (the first entry for cx = cy = 0,
 * else the closest size: Wine CURSORICON_FindBestIcon). Sub-check n < icons: icon resource n; then the cursor
 * file, then the cursor resource, then one per icon-file case. Steps: 1 write, 2 load, 3 GetIconInfo (kind, hotspot),
 * 4 colour bitmap 32x32, 5 its pixels, 6 opaque left half colour, 7 mask bitmap pixels, 8 mask: left opaque,
 * right transparent. */
typedef struct { BOOL fIcon; DWORD xHotspot, yHotspot; HANDLE hbmMask, hbmColor; } ICONINFO;
extern BOOL W32API GetIconInfo(HANDLE, ICONINFO *);
extern BOOL W32API DestroyIcon(HANDLE);
extern BOOL W32API DestroyCursor(HANDLE);
struct rtfm_icon { unsigned id; DWORD rgb; };
struct rtfm_icon_case { int cx, cy; DWORD rgb; };
#include RTFM_SAMPLES
static unsigned image_check(HANDLE h, int icon, DWORD hx, DWORD hy, DWORD rgb)
{
  ICONINFO ii; unsigned step = 0;
  memset(&ii, 0, sizeof(ii));
  if (!GetIconInfo(h, &ii)) return 3;
  BITMAP bm;
  if (!ii.fIcon != !icon || ii.xHotspot != hx || ii.yHotspot != hy) step = 3;
  else if (!ii.hbmColor || GetObjectA(ii.hbmColor, sizeof(bm), &bm) < (int)sizeof(bm) - 4 || bm.bmWidth != 32 || bm.bmHeight != 32) step = 4;
  else if (!read_pixels(ii.hbmColor, 32, 32)) step = 5;
  else if (!near(pixels[16 * 32 + 4] & 0xffffffu, rgb) || !near(pixels[2 * 32 + 12] & 0xffffffu, rgb)) step = 6;
  else if (!ii.hbmMask || !read_pixels(ii.hbmMask, 32, 32)) step = 7;
  /* the mask: black (0) where the image is opaque, white where the screen shows through */
  else if ((pixels[16 * 32 + 4] & 0xffffffu) != 0 || (pixels[16 * 32 + 28] & 0xffffffu) != 0xffffffu) step = 8;
  if (ii.hbmColor) DeleteObject(ii.hbmColor);
  if (ii.hbmMask) DeleteObject(ii.hbmMask);
  return step;
}
static void run(void)
{
  mode_name = "icons";
  HANDLE self = GetModuleHandleA(0);
  unsigned n = sizeof(rtfm_icons) / sizeof(*rtfm_icons);
  for (unsigned i = 0; i < n; i++) {
    HANDLE h = LoadImageA(self, (const char *)(uintptr_t)rtfm_icons[i].id, IMAGE_ICON, 32, 32, 0);
    report(i, h ? image_check(h, 1, 16, 16, rtfm_icons[i].rgb) : 2);
    if (h) DestroyIcon(h);
  }
  char path[232];
  if (!sample(RTFM_CURSOR_NAME, rtfm_cursor_file, sizeof(rtfm_cursor_file), path, sizeof(path))) report(n, 1);
  else {
    HANDLE h = LoadImageA(0, path, IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE);
    report(n, h ? image_check(h, 0, RTFM_HOTSPOT_X, RTFM_HOTSPOT_Y, 0xffffffu) : 2);
    if (h) DestroyCursor(h);
  }
  HANDLE h = LoadImageA(self, (const char *)(uintptr_t)RTFM_CURSOR_RESOURCE, IMAGE_CURSOR, 32, 32, 0);
  report(n + 1, h ? image_check(h, 0, RTFM_HOTSPOT_X, RTFM_HOTSPOT_Y, 0xffffffu) : 2);
  if (h) DestroyCursor(h);
  int written_icon = sample(RTFM_ICON_FILE_NAME, rtfm_icon_file, sizeof(rtfm_icon_file), path, sizeof(path));
  for (unsigned i = 0; i < sizeof(rtfm_icon_cases) / sizeof(*rtfm_icon_cases); i++) {
    const struct rtfm_icon_case *c = &rtfm_icon_cases[i];
    HANDLE icon = written_icon ? LoadImageA(0, path, IMAGE_ICON, c->cx, c->cy, LR_LOADFROMFILE) : 0;
    report(n + 2 + i, !written_icon ? 1 : icon ? image_check(icon, 1, 16, 16, c->rgb) : 2);
    if (icon) DestroyIcon(icon);
  }
}
#elif RTFM_MODE == 3
/* XF-3: a type 2 SMF through the MCI sequencer (command strings, as a Windows 98 program or Media Player sends
 * them). Sub-checks: 0 open and status (number of tracks = songs, lengths per song with the tempo reset at the
 * second song, position of song 2), 1 play from the start to the end with wait (the songs hold no note: nothing
 * is heard), 2 seek into song 2 and current track. */
extern DWORD W32API mciSendStringA(const char *, char *, UINT, HANDLE);
#include RTFM_SAMPLES
static char reply[128];
static int mci(const char *command, const char *a, const char *b)
{
  char text[300] = "";
  append(text, sizeof(text), command); append(text, sizeof(text), a); append(text, sizeof(text), b);
  reply[0] = 0;
  return mciSendStringA(text, reply, sizeof(reply), 0) == 0;
}
static int status(const char *item, DWORD want)
{
  return mci("status rtfmseq ", item, "") && number(reply) == want;
}
static void run(void)
{
  mode_name = "midi";
  char path[232], quoted[240] = "\"";
  if (!sample("type2.mid", rtfm_smf, sizeof(rtfm_smf), path, sizeof(path))) { report(0, 1); return; }
  append(quoted, sizeof(quoted), path); append(quoted, sizeof(quoted), "\"");
  if (!mci("open ", quoted, " type sequencer alias rtfmseq")) { report(0, 2); return; }
  unsigned step = 0;
  if (!mci("set rtfmseq time format milliseconds", "", "")) step = 3;
  else if (!status("number of tracks", 2)) step = 4;
  else if (!status("length", RTFM_SONG1_MS + RTFM_SONG2_MS)) step = 5;
  else if (!status("length track 1", RTFM_SONG1_MS)) step = 6;
  else if (!status("length track 2", RTFM_SONG2_MS)) step = 7;   /* the tempo reset to 500000 us at song 2 */
  else if (!status("position track 2", RTFM_SONG1_MS)) step = 8;
  report(0, step);
  step = 0;
  DWORD t = GetTickCount();
  if (!mci("play rtfmseq from 0 wait", "", "")) step = 1;
  else {
    DWORD spent = GetTickCount() - t;
    if (spent + 150 < RTFM_SONG1_MS + RTFM_SONG2_MS || spent > 10000) step = 2;
    else if (!status("position", RTFM_SONG1_MS + RTFM_SONG2_MS)) step = 3;
  }
  report(1, step);
  step = 0;
  char to[16] = ""; append_number(to, sizeof(to), RTFM_SONG1_MS + 100);
  if (!mci("seek rtfmseq to ", to, "")) step = 1;
  else if (!status("current track", 2)) step = 2;
  report(2, step);
  mci("close rtfmseq", "", "");
}
#elif RTFM_MODE == 4
/* XF-4: the AVI layouts through AVIFile: stream count, every stream's length and every chunk's bytes.
 * Sub-check n = rtfm_avis[n]. Steps: 1 write, 2 AVIFileOpen, 3 AVIFileInfo stream count, 10+s stream s
 * (AVIFileGetStream, AVIStreamLength), 40+k read k. */
extern void W32API AVIFileInit(void);
extern void W32API AVIFileExit(void);
extern int32_t W32API AVIFileOpenA(HANDLE *, const char *, UINT, void *);
extern int32_t W32API AVIFileInfoA(HANDLE, void *, int32_t);
extern int32_t W32API AVIFileGetStream(HANDLE, HANDLE *, DWORD, int32_t);
extern int32_t W32API AVIStreamLength(HANDLE);
extern int32_t W32API AVIStreamRead(HANDLE, int32_t, int32_t, void *, int32_t, int32_t *, int32_t *);
extern DWORD W32API AVIStreamRelease(HANDLE);
extern DWORD W32API AVIFileRelease(HANDLE);
struct rtfm_avi_read { uint8_t stream; uint16_t position; uint8_t count; DWORD offset; uint8_t bytes; };
struct rtfm_avi { const char *name; const unsigned char *data; DWORD size; unsigned streams; const unsigned short *lengths; unsigned first, reads; };
#include RTFM_SAMPLES
static unsigned avi_check(const struct rtfm_avi *v)
{
  char path[232];
  if (!sample(v->name, v->data, v->size, path, sizeof(path))) return 1;
  HANDLE file = 0;
  if (AVIFileOpenA(&file, path, 0, 0) || !file) return 2;
  unsigned step = 0;
  DWORD info[27];
  memset(info, 0, sizeof(info));
  if (AVIFileInfoA(file, info, sizeof(info)) || info[3] != v->streams) step = 3;
  for (unsigned s = 0; s < v->streams && !step; s++) {
    HANDLE stream = 0;
    if (AVIFileGetStream(file, &stream, 0, (int32_t)s) || !stream) { step = 10 + s; break; }
    if (AVIStreamLength(stream) != v->lengths[s]) step = 10 + s;
    for (unsigned k = 0; k < v->reads && !step; k++) {
      const struct rtfm_avi_read *r = &rtfm_avi_reads[v->first + k];
      if (r->stream != s) continue;
      unsigned char got[64]; int32_t bytes = 0, samples = 0;
      if (AVIStreamRead(stream, r->position, r->count, got, sizeof(got), &bytes, &samples) || bytes != r->bytes ||
          !same(got, rtfm_avi_payload + r->offset, r->bytes)) step = 40 + k;
    }
    AVIStreamRelease(stream);
  }
  AVIFileRelease(file);
  return step;
}
static void run(void)
{
  mode_name = "avi";
  AVIFileInit();
  for (unsigned i = 0; i < sizeof(rtfm_avis) / sizeof(*rtfm_avis); i++) report(i, avi_check(&rtfm_avis[i]));
  AVIFileExit();
}
#elif RTFM_MODE == 5
/* CD-8: the Explorer-style common file dialogs of COMDLG32, as a program opens them, on the scratch folder.
 * A hook (OFN_ENABLEHOOK) does at CDN_INITDONE what the user does: it reads the folder (CDM_GETFOLDERPATH),
 * counts the listed files (the shell view's list view), types a file name (CDM_SETCONTROLTEXT, edt1) and
 * presses OK (IDOK). Sub-checks: 0 Open (folder, listing filtered by "*.txt", the returned path, nFileOffset and
 * nFileExtension), 1 Save As (lpstrDefExt appended to a typed name without extension, OFN_OVERWRITEPROMPT
 * without a prompt for a new name). Steps: 1 write, 2 dialog returned FALSE (CommDlgExtendedError in the log
 * line's step as 100 + error when non-zero), 3 hook not called, 4 folder, 5 listing, 6 returned path,
 * 7 offsets. */
typedef intptr_t (W32API *HOOK)(HANDLE, UINT, WPARAM, LPARAM);
typedef struct {
  DWORD lStructSize; HANDLE hwndOwner, hInstance; const char *lpstrFilter; char *lpstrCustomFilter;
  DWORD nMaxCustFilter, nFilterIndex; char *lpstrFile; DWORD nMaxFile; char *lpstrFileTitle; DWORD nMaxFileTitle;
  const char *lpstrInitialDir, *lpstrTitle; DWORD Flags; uint16_t nFileOffset, nFileExtension;
  const char *lpstrDefExt; LPARAM lCustData; HOOK lpfnHook; const char *lpTemplateName;
} OPENFILENAMEA;
_Static_assert(sizeof(OPENFILENAMEA) == 76, "OPENFILENAME_SIZE_VERSION_400");
typedef struct { HANDLE hwndFrom; uintptr_t idFrom; UINT code; } NMHDR;
extern BOOL W32API GetOpenFileNameA(OPENFILENAMEA *);
extern BOOL W32API GetSaveFileNameA(OPENFILENAMEA *);
extern DWORD W32API CommDlgExtendedError(void);
extern LPARAM W32API SendMessageA(HANDLE, UINT, WPARAM, LPARAM);
extern BOOL W32API PostMessageA(HANDLE, UINT, WPARAM, LPARAM);
extern HANDLE W32API GetParent(HANDLE);
extern HANDLE W32API FindWindowExA(HANDLE, HANDLE, const char *, const char *);
#define WM_NOTIFY 0x004Eu
#define WM_COMMAND 0x0111u
#define CDN_INITDONE ((UINT)(0u - 601u))
#define CDM_GETFOLDERPATH (0x0400u + 100u + 2u)
#define CDM_SETCONTROLTEXT (0x0400u + 100u + 4u)
#define LVM_GETITEMCOUNT 0x1004u
#define EDT1 0x0480u
#define IDOK 1u
#define OFN_OVERWRITEPROMPT 0x2u
#define OFN_HIDEREADONLY 0x4u
#define OFN_NOCHANGEDIR 0x8u
#define OFN_ENABLEHOOK 0x20u
#define OFN_PATHMUSTEXIST 0x800u
#define OFN_FILEMUSTEXIST 0x1000u
#define OFN_EXPLORER 0x80000u
static struct { const char *type; unsigned called, folder, listed; } hook_state;
static intptr_t W32API hook(HANDLE dialog, UINT message, WPARAM wparam, LPARAM lparam)
{
  (void)wparam;
  if (message != WM_NOTIFY || ((const NMHDR *)lparam)->code != CDN_INITDONE) return 0;
  HANDLE parent = GetParent(dialog);
  char folder[232] = "";
  hook_state.called++;
  hook_state.folder = SendMessageA(parent, CDM_GETFOLDERPATH, sizeof(folder), (LPARAM)folder) > 0 && equal(folder, scratch);
  HANDLE view = FindWindowExA(parent, 0, "SHELLDLL_DefView", 0);
  HANDLE list = view ? FindWindowExA(view, 0, "SysListView32", 0) : 0;
  hook_state.listed = list ? (unsigned)SendMessageA(list, LVM_GETITEMCOUNT, 0, 0) : 0xffffu;
  SendMessageA(parent, CDM_SETCONTROLTEXT, EDT1, (LPARAM)hook_state.type);
  PostMessageA(parent, WM_COMMAND, IDOK, 0);
  return 0;
}
static unsigned dialog_check(int save)
{
  char file[260] = "", want[232];
  OPENFILENAMEA o;
  memset(&o, 0, sizeof(o)); memset(&hook_state, 0, sizeof(hook_state));
  o.lStructSize = sizeof(o);
  o.lpstrFilter = "Text Documents (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";   /* l10n-ignore */
  o.nFilterIndex = 1; o.lpstrFile = file; o.nMaxFile = sizeof(file); o.lpstrInitialDir = scratch;
  o.Flags = OFN_EXPLORER | OFN_ENABLEHOOK | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
            (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
  o.lpfnHook = hook; o.lpstrDefExt = "txt";
  hook_state.type = save ? "saved" : "second.txt";
  BOOL ok = save ? GetSaveFileNameA(&o) : GetOpenFileNameA(&o);
  if (!ok) { DWORD e = CommDlgExtendedError(); return e ? 100 + (e & 0xffffu) : 2; }
  if (hook_state.called != 1) return 3;
  if (!hook_state.folder) return 4;
  if (!save && hook_state.listed != 2) return 5;   /* first.txt and second.txt; other.dat is filtered out */
  scratch_path(want, sizeof(want), save ? "saved.txt" : "second.txt");
  if (!equal(file, want)) return 6;
  size_t name = length(scratch) + 1;
  if (o.nFileOffset != name || o.nFileExtension != name + (save ? 6 : 7)) return 7;
  return 0;
}
static void run(void)
{
  mode_name = "filedlg";
  char path[232];
  if (!sample("first.txt", "one\r\n", 5, path, sizeof(path)) || !sample("second.txt", "two\r\n", 5, path, sizeof(path)) ||
      !sample("other.dat", "x", 1, path, sizeof(path))) { report(0, 1); report(1, 1); return; }
  report(0, dialog_check(0));
  report(1, dialog_check(1));
  /* the Save As dialog only returns the name: nothing named saved.txt is created by COMDLG32 */
}
#elif RTFM_MODE == 6 || RTFM_MODE == 10
/* fx-t23verify input.backspace: an EDIT control in a dialog, typed into by the area self-test through the
 * desktop's input entry as a keyboard types (KEY, then the kernel's TEXT): "abcx", Backspace, Ctrl+A (Windows 98's
 * single-line EDIT selects nothing with it: no character either), Shift+Home, Ctrl+C, End, Ctrl+V, NumLock, the
 * keypad digits 1 2 3, NumLock again, Esc (IDCANCEL: counted, the dialog stays), Enter (IDOK, the default
 * button). The text must then be RTFM_EDIT_EXPECT and Esc must have reached the dialog once. Sub-checks: 0 the
 * text (step 1 the dialog failed, 2 no Enter within RTFM_EDIT_WAIT_MS, 3 another text), 1 Esc (step 1 + the
 * count seen). "[rtfm] edit text=\"...\" esc=<n>" goes to stderr whatever the result.
 * Sources: Microsoft Learn, DialogBoxIndirectParamA, DLGTEMPLATE and DLGITEMTEMPLATE (the in-memory layout: WORD
 * arrays, items DWORD-aligned, predefined classes 0xFFFF 0x0080 Button, 0x0081 Edit), "Dialog Box Keyboard
 * Interface" (ESC is IDCANCEL, ENTER the default push button), "Using Keyboard Input" (TranslateMessage makes
 * WM_CHAR for BACKSPACE); fx-bksp (docs/validation/fx-bksp.md). */
#if RTFM_MODE == 10
#define RTFM_EDIT_EXPECT "Clipboard42"
#else
#define RTFM_EDIT_EXPECT "abcabc123"
#endif
#define RTFM_EDIT_WAIT_MS 120000u
typedef intptr_t (W32API *DLGPROC)(HANDLE, UINT, WPARAM, LPARAM);
extern intptr_t W32API DialogBoxIndirectParamA(HANDLE, const void *, HANDLE, DLGPROC, LPARAM);
extern BOOL W32API EndDialog(HANDLE, intptr_t);
extern UINT W32API GetDlgItemTextA(HANDLE, int, char *, int);
extern HANDLE W32API GetDlgItem(HANDLE, int);
extern HANDLE W32API SetFocus(HANDLE);
extern uintptr_t W32API SetTimer(HANDLE, uintptr_t, UINT, void *);
extern intptr_t W32API SendMessageA(HANDLE, UINT, WPARAM, LPARAM);
#define WM_INITDIALOG 0x0110u
#define WM_COMMAND 0x0111u
#define WM_TIMER 0x0113u
#define IDOK 1u
#define IDCANCEL 2u
#define EDIT_ID 100
static struct { char text[64]; unsigned esc, timeout, ok; } edit_state;
static intptr_t W32API edit_proc(HANDLE dialog, UINT message, WPARAM wparam, LPARAM lparam)
{
  (void)lparam;
  switch (message) {
  case WM_INITDIALOG:
    SetTimer(dialog, 1, RTFM_EDIT_WAIT_MS, 0);
    SetFocus(GetDlgItem(dialog, EDIT_ID));
    return 0;   /* the focus was set here */
  case WM_TIMER:
    edit_state.timeout = 1;
    EndDialog(dialog, 3);
    return 1;
  case WM_COMMAND:
    if ((wparam & 0xffffu) == IDCANCEL) { edit_state.esc++; return 1; }   /* counted; the dialog stays */
    if ((wparam & 0xffffu) == IDOK) {
      GetDlgItemTextA(dialog, EDIT_ID, edit_state.text, sizeof(edit_state.text));
#if RTFM_MODE == 10
      /* An independent USER EDIT receives native text, then copies its own
       * reply for the native consumer. Neither side reads a private buffer. */
      HANDLE edit = GetDlgItem(dialog, EDIT_ID);
      SendMessageA(edit, 0x000cu /* WM_SETTEXT */, 0, (LPARAM)"Win32reply42");
      SendMessageA(edit, 0x00b1u /* EM_SETSEL */, 0, -1);
      SendMessageA(edit, 0x0301u /* WM_COPY */, 0, 0);
#endif
      edit_state.ok = 1;
      EndDialog(dialog, 1);
      return 1;
    }
    return 0;
  default:
    return 0;
  }
}
/* The dialog template in memory (DLGTEMPLATE, then three DLGITEMTEMPLATEs). */
static uint16_t edit_template[128];
static unsigned edit_at;
static void word(uint16_t v) { if (edit_at < sizeof(edit_template) / 2) edit_template[edit_at++] = v; }
static void dword(DWORD v) { word((uint16_t)v); word((uint16_t)(v >> 16)); }
static void wide(const char *s) { while (*s) word((uint16_t)(unsigned char)*s++); word(0); }
static void align4(void) { if (edit_at & 1) word(0); }
static void item(DWORD style, short x, short y, short cx, short cy, uint16_t id, uint16_t atom, const char *title)
{
  align4();
  dword(style); dword(0); word((uint16_t)x); word((uint16_t)y); word((uint16_t)cx); word((uint16_t)cy); word(id);
  word(0xffffu); word(atom); wide(title); word(0);
}
static void run(void)
{
  mode_name = RTFM_MODE == 10 ? "cliptext" : "edit";
  edit_at = 0;
  dword(0x80000000u | 0x00C00000u | 0x00080000u | 0x80u | 0x200u);   /* WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFOREGROUND */
  dword(0); word(3); word(10); word(10); word(180); word(52);
  word(0); word(0); wide("CiukiOS edit check");   /* l10n-ignore: fixture title */
  item(0x50810080u, 7, 7, 166, 14, EDIT_ID, 0x0081u, "");   /* WS_CHILD|WS_VISIBLE|WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL */
  item(0x50010001u, 62, 30, 50, 14, IDOK, 0x0080u, "OK");     /* BS_DEFPUSHBUTTON */
  item(0x50010000u, 120, 30, 50, 14, IDCANCEL, 0x0080u, "Cancel");   /* l10n-ignore: fixture button */
  intptr_t r = DialogBoxIndirectParamA(GetModuleHandleA(0), edit_template, 0, edit_proc, 0);
  char line[128] = "[rtfm] edit text=\"";
  append(line, sizeof(line), edit_state.text); append(line, sizeof(line), "\" esc=");
  append_number(line, sizeof(line), edit_state.esc); append(line, sizeof(line), "\n");
  stderr_line(line);
  const char *want = RTFM_EDIT_EXPECT;
  report(0, r <= 0 ? 1 : edit_state.timeout || !edit_state.ok ? 2 : !(length(edit_state.text) == length(want) && same(edit_state.text, want, length(want))) ? 3 : 0);
  if (RTFM_MODE == 6) report(1, edit_state.esc == 1 ? 0 : 1 + (edit_state.esc > 8 ? 8 : edit_state.esc));
}
#elif RTFM_MODE >= 7 && RTFM_MODE <= 9
#include "cxrtstnw.inc"
#elif RTFM_MODE >= 11 && RTFM_MODE <= 15
#include "runtime.inc"
#elif RTFM_MODE >= 16 && RTFM_MODE <= 21
#include "cxw32zip.inc"
#else
#error RTFM_MODE
#endif

void W32API entry(void)
{
  if (RTFM_MODE != 21 && !scratch_create()) { stderr_line("[rtfm] FAIL scratch\n"); ExitProcess(RTFM_SCRATCH_FAILED); }
  run();
  if (RTFM_MODE != 21) scratch_remove();
  ExitProcess(failed);
}
