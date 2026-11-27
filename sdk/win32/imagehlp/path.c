/* IMAGEHLP.DLL path and loader helpers (w32crash), ported from Wine 10.0.
 *
 *   dlls/dbghelp/path.c       SearchTreeForFile (do_searchW, SearchTreeForFileW),
 *                             MakeSureDirectoryPathExists, SymMatchFileName(W),
 *                             FindDebugInfoFile(Ex), FindExecutableImage(Ex)
 *                             Copyright (C) 2004,2008, Eric Pouech
 *   dlls/dbghelp/dbghelp.c    ImagehlpApiVersion(Ex)
 *   dlls/imagehlp/access.c    ImageLoad, ImageUnload  (Copyright 1998 Patrik Stridvall)
 *   dlls/imagehlp/imagehlp_main.c  TouchFileTimes      (Copyright 1998 Patrik Stridvall)
 *
 * Imagehlp exports these (Wine 10.0 dlls/imagehlp/imagehlp.spec, most as
 * "-import" from DBGHELP). Windows 98 ships IMAGEHLP.DLL in SYSTEM; the
 * Worms Armageddon CD autorun (a Visual Basic 5 program) declares
 * SearchTreeForFile from it (trial upd12f: missing-export:SearchTreeForFile).
 *
 * Changes to the upstream code (freestanding build, no Wine headers or CRT):
 *  - TRACE/FIXME calls removed; Windows types spelled out below;
 *  - towupper/toupper of SymMatchFileName(W): ASCII and Latin-1 folding
 *    (fold() below) instead of the CRT's full tables;
 *  - lstrlenW/lstrcpyW/wcscmp/strlen/strchr/memcpy are local helpers;
 *  - MAX_PATH buffers and the A<->W conversions as in Wine (CP_ACP);
 *  - the callback of EnumDirTree is not exported (not an IMAGEHLP export).
 * FindFileInPath and FindFileInSearchPath are "@ stub" in Wine 10.0's
 * imagehlp.spec (no upstream implementation): they stay absent, so
 * GetProcAddress answers NULL and a Visual Basic Declare gets error 453.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include <stdint.h>

#define WINAPI __attribute__((stdcall))
#define MAX_PATH 260
typedef void *HANDLE;
typedef int BOOL;
typedef uint32_t DWORD;
typedef uint16_t WCHAR;
typedef uint16_t WORD;
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define GENERIC_READ 0x80000000u
#define FILE_SHARE_READ 1u
#define OPEN_EXISTING 3u
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define ERROR_ALREADY_EXISTS 183u
#define ERROR_INVALID_PARAMETER 87u
#define CP_ACP 0u

struct find_data_w {
  DWORD dwFileAttributes;
  DWORD times[6];
  DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
  WCHAR cFileName[MAX_PATH];
  WCHAR cAlternateFileName[14];
};
_Static_assert(offsetof(struct find_data_w, cFileName) == 44 && sizeof(struct find_data_w) == 592, "WIN32_FIND_DATAW");
struct api_version {
  WORD MajorVersion, MinorVersion, Revision, Reserved;
};
struct list_entry {
  struct list_entry *next, *prev;
};
struct loaded_image {
  char *ModuleName;
  HANDLE hFile;
  uint8_t *MappedAddress;
  void *FileHeader;
  void *LastRvaSection;
  DWORD NumberOfSections;
  void *Sections;
  DWORD Characteristics;
  uint8_t fSystemImage, fDOSImage, fReadOnly, Version;
  struct list_entry Links;
  DWORD SizeOfImage;
};
#if UINTPTR_MAX == 0xffffffffu /* the host unit test (tests/host/win32/imagehlp_path_test.c) is 64-bit */
_Static_assert(sizeof(struct loaded_image) == 48 && offsetof(struct loaded_image, Links) == 36, "LOADED_IMAGE i386");
#endif

extern HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
extern HANDLE WINAPI CreateFileW(const WCHAR *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
extern DWORD WINAPI SearchPathA(const char *, const char *, const char *, DWORD, char *, char **);
extern DWORD WINAPI SearchPathW(const WCHAR *, const WCHAR *, const WCHAR *, DWORD, WCHAR *, WCHAR **);
extern BOOL WINAPI CreateDirectoryA(const char *, void *);
extern DWORD WINAPI GetLastError(void);
extern void WINAPI SetLastError(DWORD);
extern HANDLE WINAPI FindFirstFileW(const WCHAR *, struct find_data_w *);
extern BOOL WINAPI FindNextFileW(HANDLE, struct find_data_w *);
extern BOOL WINAPI FindClose(HANDLE);
extern int WINAPI MultiByteToWideChar(DWORD, DWORD, const char *, int, WCHAR *, int);
extern int WINAPI WideCharToMultiByte(DWORD, DWORD, const WCHAR *, int, char *, int, const char *, BOOL *);
extern void WINAPI GetSystemTime(void *);
extern BOOL WINAPI SystemTimeToFileTime(const void *, void *);
extern BOOL WINAPI SetFileTime(HANDLE, const void *, const void *, const void *);
extern HANDLE WINAPI GetProcessHeap(void);
extern void *WINAPI HeapAlloc(HANDLE, DWORD, size_t);
extern BOOL WINAPI HeapFree(HANDLE, DWORD, void *);
extern BOOL WINAPI MapAndLoad(const char *, const char *, struct loaded_image *, BOOL, BOOL);
extern BOOL WINAPI UnMapAndLoad(struct loaded_image *);

static size_t lenA(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static size_t lenW(const WCHAR *s) { size_t n = 0; while (s[n]) n++; return n; }
static void cpyW(WCHAR *d, const WCHAR *s) { while ((*d++ = *s++)) ; }
static int cmpW(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) a++, b++; return *a - *b; }
static const char *chrA(const char *s, char c) { for (; *s; s++) if (*s == c) return s; return 0; }
static unsigned fold(unsigned c) {
  if ((c >= 'a' && c <= 'z') || (c >= 0xe0 && c <= 0xfe && c != 0xf7)) return c - 0x20;
  return c;
}
static inline BOOL is_sepA(char ch) { return ch == '/' || ch == '\\'; }
static inline BOOL is_sep(WCHAR ch) { return ch == '/' || ch == '\\'; }

static const char *file_nameA(const char *str) {
  const char *p;
  for (p = str + lenA(str) - 1; p >= str && !is_sepA(*p); p--)
    ;
  return p + 1;
}

/* FindDebugInfoFile (DBGHELP.@) */
HANDLE WINAPI FindDebugInfoFile(const char *FileName, const char *SymbolPath, char *DebugFilePath) {
  HANDLE h = CreateFileA(FileName, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) {
    if (!SearchPathA(SymbolPath, file_nameA(FileName), 0, MAX_PATH, DebugFilePath, 0))
      return 0;
    h = CreateFileA(DebugFilePath, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  }
  return h == INVALID_HANDLE_VALUE ? 0 : h;
}

/* FindDebugInfoFileEx (DBGHELP.@): a FIXME stub returning NULL upstream. */
HANDLE WINAPI FindDebugInfoFileEx(const char *FileName, const char *SymbolPath, char *DebugFilePath,
                                  void *Callback, void *CallerData) {
  (void)FileName; (void)SymbolPath; (void)DebugFilePath; (void)Callback; (void)CallerData;
  return 0;
}

/* FindExecutableImageEx (DBGHELP.@); the callback is unsupported upstream too. */
HANDLE WINAPI FindExecutableImageEx(const char *FileName, const char *SymbolPath, char *ImageFilePath,
                                    void *Callback, void *user) {
  (void)Callback; (void)user;
  if (!SearchPathA(SymbolPath, FileName, 0, MAX_PATH, ImageFilePath, 0))
    return 0;
  HANDLE h = CreateFileA(ImageFilePath, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  return h == INVALID_HANDLE_VALUE ? 0 : h;
}

/* FindExecutableImage (DBGHELP.@) */
HANDLE WINAPI FindExecutableImage(const char *FileName, const char *SymbolPath, char *ImageFilePath) {
  return FindExecutableImageEx(FileName, SymbolPath, ImageFilePath, 0, 0);
}

/* MakeSureDirectoryPathExists (DBGHELP.@) */
BOOL WINAPI MakeSureDirectoryPathExists(const char *DirPath) {
  char path[MAX_PATH];
  const char *p = DirPath;
  int n;

  if (p[0] && p[1] == ':') p += 2;
  while (*p == '\\') p++; /* skip drive root */
  while ((p = chrA(p, '\\')) != 0) {
    n = p - DirPath + 1;
    for (int i = 0; i < n; i++) path[i] = DirPath[i];
    path[n] = '\0';
    if (!CreateDirectoryA(path, 0) && GetLastError() != ERROR_ALREADY_EXISTS)
      return 0;
    p++;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS)
    SetLastError(0);
  return 1;
}

/* SymMatchFileNameW (DBGHELP.@): internal here (not an IMAGEHLP export). */
static BOOL SymMatchFileNameW(const WCHAR *file, const WCHAR *match, WCHAR **filestop, WCHAR **matchstop) {
  const WCHAR *fptr = file + lenW(file) - 1;
  const WCHAR *mptr = match + lenW(match) - 1;

  while (fptr >= file && mptr >= match) {
    if (fold(*fptr) != fold(*mptr) && !(is_sep(*fptr) && is_sep(*mptr)))
      break;
    fptr--; mptr--;
  }
  if (filestop) *filestop = (WCHAR *)fptr;
  if (matchstop) *matchstop = (WCHAR *)mptr;
  return mptr == match - 1;
}

/* SymMatchFileName (DBGHELP.@) */
BOOL WINAPI SymMatchFileName(const char *file, const char *match, char **filestop, char **matchstop) {
  const char *fptr = file + lenA(file) - 1;
  const char *mptr = match + lenA(match) - 1;

  while (fptr >= file && mptr >= match) {
    if (fold((uint8_t)*fptr) != fold((uint8_t)*mptr) && !(is_sepA(*fptr) && is_sepA(*mptr)))
      break;
    fptr--; mptr--;
  }
  if (filestop) *filestop = (char *)fptr;
  if (matchstop) *matchstop = (char *)mptr;
  return mptr == match - 1;
}

static const WCHAR star_dot_star[] = {'*', '.', '*', 0}, dot[] = {'.', 0}, dot_dot[] = {'.', '.', 0};

static BOOL do_searchW(const WCHAR *file, WCHAR *buffer, BOOL recurse) {
  HANDLE h;
  struct find_data_w fd;
  unsigned pos;
  BOOL found = 0;

  pos = lenW(buffer);
  if (pos == 0) return 0;
  if (buffer[pos - 1] != '\\') buffer[pos++] = '\\';
  cpyW(buffer + pos, star_dot_star);
  if ((h = FindFirstFileW(buffer, &fd)) == INVALID_HANDLE_VALUE)
    return 0;
  /* doc doesn't specify how the tree is enumerated...
   * doing a depth first based on, but may be wrong
   */
  do {
    if (!cmpW(fd.cFileName, dot) || !cmpW(fd.cFileName, dot_dot)) continue;

    cpyW(buffer + pos, fd.cFileName);
    if (recurse && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
      found = do_searchW(file, buffer, 1);
    else if (SymMatchFileNameW(buffer, file, 0, 0))
      found = 1;
  } while (!found && FindNextFileW(h, &fd));
  if (!found) buffer[--pos] = '\0';
  FindClose(h);

  return found;
}

/* SearchTreeForFileW (DBGHELP.@): internal here. */
static BOOL SearchTreeForFileW(const WCHAR *root, const WCHAR *file, WCHAR *buffer) {
  cpyW(buffer, root);
  return do_searchW(file, buffer, 1);
}

/* SearchTreeForFile (DBGHELP.@) */
BOOL WINAPI SearchTreeForFile(const char *root, const char *file, char *buffer) {
  WCHAR rootW[MAX_PATH];
  WCHAR fileW[MAX_PATH];
  WCHAR bufferW[MAX_PATH];
  BOOL ret;

  MultiByteToWideChar(CP_ACP, 0, root, -1, rootW, MAX_PATH);
  MultiByteToWideChar(CP_ACP, 0, file, -1, fileW, MAX_PATH);
  ret = SearchTreeForFileW(rootW, fileW, bufferW);
  if (ret)
    WideCharToMultiByte(CP_ACP, 0, bufferW, -1, buffer, MAX_PATH, 0, 0);
  return ret;
}

/* ImagehlpApiVersion (DBGHELP.@) */
static struct api_version api_version = {4, 0, 2, 0};
struct api_version *WINAPI ImagehlpApiVersion(void) { return &api_version; }

/* ImagehlpApiVersionEx (DBGHELP.@) */
struct api_version *WINAPI ImagehlpApiVersionEx(struct api_version *AppVersion) {
  if (!AppVersion) return 0;
  AppVersion->MajorVersion = api_version.MajorVersion;
  AppVersion->MinorVersion = api_version.MinorVersion;
  AppVersion->Revision = api_version.Revision;
  AppVersion->Reserved = api_version.Reserved;
  return AppVersion;
}

/* TouchFileTimes (IMAGEHLP.@) */
BOOL WINAPI TouchFileTimes(HANDLE FileHandle, void *lpSystemTime) {
  uint8_t FileTime[8];
  uint16_t SystemTime[8];

  if (!lpSystemTime) {
    GetSystemTime(SystemTime);
    lpSystemTime = SystemTime;
  }
  return SystemTimeToFileTime(lpSystemTime, FileTime) && SetFileTime(FileHandle, 0, 0, FileTime);
}

/* ImageLoad / ImageUnload (IMAGEHLP.@): the images ImageLoad returned. */
static struct list_entry image_list = {&image_list, &image_list};

struct loaded_image *WINAPI ImageLoad(const char *dll_name, const char *dll_path) {
  struct loaded_image *image = HeapAlloc(GetProcessHeap(), 0, sizeof(*image));
  if (!image) return 0;

  if (!MapAndLoad(dll_name, dll_path, image, 1, 1)) {
    HeapFree(GetProcessHeap(), 0, image);
    return 0;
  }
  image->Links.next = image_list.next;
  image->Links.prev = &image_list;
  image_list.next->prev = &image->Links;
  image_list.next = &image->Links;
  return image;
}

BOOL WINAPI ImageUnload(struct loaded_image *loaded_image) {
  struct list_entry *entry, *mark = &image_list;

  for (entry = mark->next; entry != mark; entry = entry->next)
    if ((struct loaded_image *)((uint8_t *)entry - offsetof(struct loaded_image, Links)) == loaded_image)
      break;
  if (entry == mark) {
    /* Not found */
    SetLastError(ERROR_INVALID_PARAMETER);
    return 0;
  }
  entry->prev->next = entry->next;
  entry->next->prev = entry->prev;
  UnMapAndLoad(loaded_image);
  HeapFree(GetProcessHeap(), 0, loaded_image);
  return 1;
}
