/* IMAGEHLP.DLL: the PE image helpers Windows 98 ships in SYSTEM (fx-inst-engines).
 *
 * Ghost Installer's own DLLs (FileMan, DepRslvr, WizLib, VBIniDep) import
 * MapAndLoad, UnMapAndLoad, ImageDirectoryEntryToData and ImageRvaToVa to
 * read the import tables of the files they install; without IMAGEHLP the
 * loader refused them and the installation rolled back. As in Wine 10.0
 * (dlls/imagehlp/imagehlp.spec), ImageNtHeader, ImageRvaToVa and
 * ImageDirectoryEntryToData are NTDLL's Rtl functions (forwarders, see
 * scripts/win32/imagehlp.py); this unit holds MapAndLoad and UnMapAndLoad
 * (Wine dlls/imagehlp/access.c), ImageRvaToSection (Wine
 * dlls/ntdll/loader.c RtlImageRvaToSection) and CheckSumMappedFile,
 * MapFileAndCheckSumA/W (Wine dlls/imagehlp/modify.c). The LOADED_IMAGE
 * layout is Microsoft's (imagehlp.h; 48 bytes on i386).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include <stdint.h>

#define WINAPI __attribute__((stdcall))
typedef void *HANDLE;
typedef int BOOL;
typedef uint32_t DWORD;
typedef uint16_t WCHAR;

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
_Static_assert(sizeof(struct loaded_image) == 48 && offsetof(struct loaded_image, Links) == 36, "LOADED_IMAGE i386");

extern DWORD WINAPI SearchPathA(const char *, const char *, const char *, DWORD, char *, char **);
extern HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
extern HANDLE WINAPI CreateFileW(const WCHAR *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
extern HANDLE WINAPI CreateFileMappingA(HANDLE, void *, DWORD, DWORD, DWORD, const char *);
extern void *WINAPI MapViewOfFile(HANDLE, DWORD, DWORD, DWORD, DWORD);
extern BOOL WINAPI UnmapViewOfFile(const void *);
extern BOOL WINAPI CloseHandle(HANDLE);
extern DWORD WINAPI GetFileSize(HANDLE, DWORD *);
extern HANDLE WINAPI GetProcessHeap(void);
extern void *WINAPI HeapAlloc(HANDLE, DWORD, size_t);
extern BOOL WINAPI HeapFree(HANDLE, DWORD, void *);
extern void WINAPI SetLastError(DWORD);
extern void *WINAPI RtlImageNtHeader(void *);

#define INVALID_HANDLE ((HANDLE)(intptr_t)-1)
static DWORD u16(const uint8_t *p) { return p[0] | (DWORD)p[1] << 8; }
static DWORD u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }

/* The section whose raw data holds RVA (Wine RtlImageRvaToSection). */
void *WINAPI ImageRvaToSection(void *nt, void *base, DWORD rva) {
  (void)base;
  if (!nt)
    return 0;
  const uint8_t *headers = nt, *table = headers + 24 + u16(headers + 20);
  for (DWORD i = 0, count = u16(headers + 6); i < count; i++) {
    const uint8_t *s = table + i * 40;
    DWORD va = u32(s + 12);
    if (rva >= va && rva - va < u32(s + 16))
      return (void *)s;
  }
  return 0;
}

static void *map_file(HANDLE file, BOOL read_only) {
  HANDLE map = CreateFileMappingA(file, 0, (read_only ? 2u : 4u) | 0x8000000u, 0, 0, 0); /* PAGE_READONLY/READWRITE | SEC_COMMIT */
  if (!map)
    return 0;
  void *view = MapViewOfFile(map, read_only ? 4u : 2u, 0, 0, 0);                          /* FILE_MAP_READ / FILE_MAP_WRITE */
  CloseHandle(map);
  return view;
}

BOOL WINAPI MapAndLoad(const char *name, const char *path, struct loaded_image *image, BOOL dll, BOOL read_only) {
  char found[260];
  if (!name || !image || !SearchPathA(path, name, dll ? ".DLL" : ".EXE", sizeof(found), found, 0)) {
    SetLastError(2);
    return 0;
  }
  HANDLE file = CreateFileA(found, 0x80000000u | (read_only ? 0 : 0x40000000u), 1, 0, 3, 0, 0);
  if (file == INVALID_HANDLE)
    return 0;
  uint8_t *view = map_file(file, read_only);
  uint8_t *nt = view ? RtlImageNtHeader(view) : 0;
  if (!nt) {
    if (view)
      UnmapViewOfFile(view);
    CloseHandle(file);
    return 0;
  }
  size_t n = 0;
  while (found[n])
    n++;
  image->ModuleName = HeapAlloc(GetProcessHeap(), 0, n + 1);
  for (size_t i = 0; image->ModuleName && i <= n; i++)
    image->ModuleName[i] = found[i];
  image->hFile = file;
  image->MappedAddress = view;
  image->FileHeader = nt;
  image->Sections = nt + 24 + u16(nt + 20);
  image->NumberOfSections = u16(nt + 6);
  image->SizeOfImage = GetFileSize(file, 0);
  image->Characteristics = u16(nt + 22);
  image->LastRvaSection = image->Sections;
  image->fSystemImage = image->fDOSImage = 0;
  image->fReadOnly = !!read_only;
  image->Version = 0;
  image->Links.next = image->Links.prev = &image->Links;
  return 1;
}

BOOL WINAPI UnMapAndLoad(struct loaded_image *image) {
  if (!image)
    return 0;
  if (image->ModuleName)
    HeapFree(GetProcessHeap(), 0, image->ModuleName);
  if (image->MappedAddress)
    UnmapViewOfFile(image->MappedAddress);
  if (image->hFile != INVALID_HANDLE)
    CloseHandle(image->hFile);
  return 1;
}

static DWORD fold(DWORD start, const uint8_t *base, DWORD words) {
  DWORD sum = start;
  for (DWORD i = 0; i < words; i++) {
    sum += u16(base + 2 * i);
    if (sum >> 16)
      sum = (sum & 0xffff) + (sum >> 16);
  }
  return (sum & 0xffff) + (sum >> 16);
}

void *WINAPI CheckSumMappedFile(void *base, DWORD length, DWORD *header_sum, DWORD *check_sum) {
  /* Wine reads (length + 1) / 2 words; an odd length's last byte pairs with a zero. */
  DWORD sum = fold(0, base, length / 2) & 0xffff;
  if (length & 1) {
    sum += ((const uint8_t *)base)[length - 1];
    sum = ((sum & 0xffff) + (sum >> 16)) & 0xffff;
  }
  uint8_t *nt = RtlImageNtHeader(base);
  if (!nt)
    return 0;
  DWORD stored = u32(nt + 24 + 64);
  *header_sum = stored;
  sum = (sum & 0xffff) >= (stored & 0xffff) ? sum - (stored & 0xffff) : (((sum & 0xffff) - (stored & 0xffff)) & 0xffff) - 1;
  sum = (sum & 0xffff) >= (stored >> 16) ? sum - (stored >> 16) : (((sum & 0xffff) - (stored >> 16)) & 0xffff) - 1;
  *check_sum = sum + length;
  return nt;
}

static DWORD checksum_file(HANDLE file, DWORD *header_sum, DWORD *check_sum) {
  if (file == INVALID_HANDLE)
    return 1;                                  /* CHECKSUM_OPEN_FAILURE */
  HANDLE map = CreateFileMappingA(file, 0, 2, 0, 0, 0);
  if (!map) {
    CloseHandle(file);
    return 2;                                  /* CHECKSUM_MAP_FAILURE */
  }
  void *view = MapViewOfFile(map, 4, 0, 0, 0);
  if (!view) {
    CloseHandle(map);
    CloseHandle(file);
    return 3;                                  /* CHECKSUM_MAPVIEW_FAILURE */
  }
  CheckSumMappedFile(view, GetFileSize(file, 0), header_sum, check_sum);
  UnmapViewOfFile(view);
  CloseHandle(map);
  CloseHandle(file);
  return 0;
}

DWORD WINAPI MapFileAndCheckSumA(const char *name, DWORD *header_sum, DWORD *check_sum) {
  return checksum_file(CreateFileA(name, 0x80000000u, 3, 0, 3, 0x80, 0), header_sum, check_sum);
}

DWORD WINAPI MapFileAndCheckSumW(const WCHAR *name, DWORD *header_sum, DWORD *check_sum) {
  return checksum_file(CreateFileW(name, 0x80000000u, 3, 0, 3, 0x80, 0), header_sum, check_sum);
}

/* fx-inst-msi/fx-inst-engines merge: the reused MSI imports BindImage through a delay import and only
 * logs its failure (Wine dlls/msi/action.c); the typed failure that the absent-DLL stub gave
 * (FALSE, ERROR_NOT_SUPPORTED) now lives in this real IMAGEHLP. */
BOOL WINAPI BindImage(const char *image, const char *dll_path, const char *symbol_path) {
  (void)image; (void)dll_path; (void)symbol_path;
  SetLastError(50);                            /* ERROR_NOT_SUPPORTED */
  return 0;
}
