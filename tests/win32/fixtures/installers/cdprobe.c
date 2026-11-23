/* Authored CD-archive probe (fx-scrun). It makes, in order, the calls with
 * which a 1998 Blizzard game finds and opens the MPQ archive appended to its
 * disc's INSTALL.EXE, as read from the disassembly of the Storm library the
 * StarCraft disc's INSTALL.EXE links statically (SFileOpenArchive at
 * 0x419a00, its CD check at 0x419e52, the header search at 0x419b68) and
 * from the CD scan of the same company's Diablo (devilution init.cpp
 * init_read_test_file: GetLogicalDriveStrings, GetDriveType == DRIVE_CDROM,
 * SFileOpenArchive of "<root>\<archive>"):
 *
 *   SFileOpenArchive(path, priority, flags, &mpq):
 *     GetFileAttributesA(path)                (FILE_ATTRIBUTE_DIRECTORY test)
 *     cd = CD check of the path's root:
 *        GetDriveTypeA(root); GetVolumeInformationA(root, 0, 0, 0, 0,
 *        &flags, fs, 260); GetDiskFreeSpaceA(root, &spc, &bps, &free,
 *        &total); v = (flags & 4) ^ free ^ bps ^ *(DWORD *)fs ^ type;
 *        cd = (WORD)(v ^ v >> 16) is 0x1f00 or 0x805
 *     a CD archive (flags != 0) without cd fails here, silently
 *     CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING,
 *        0, 0); GetFileSize; every 512 bytes SetFilePointer + ReadFile(32)
 *        until 'MPQ\x1a', header size >= 32 and archive size == file size -
 *        offset
 *
 * then reads the archive's hash and block tables (MoPaQ 1.0, the standard
 * table keys), looks up PROBE.TXT and reads it, and queries the handle as
 * an application does (GetFileInformationByHandle, GetFileType, GetFileSize);
 * GetFileType of the NULL standard handles of a GUI process is the C
 * runtime's _ioinit probe. It writes "name=value" lines to
 * %TEMP%\CDPROBE.LOG; tests/host/win32/installers/test_starcraft.py compares
 * them with the Windows answers. No commercial bytes.
 * SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
extern void W32API ExitProcess(DWORD);
extern DWORD W32API GetLogicalDriveStringsA(DWORD, char *);
extern DWORD W32API GetDriveTypeA(const char *);
extern BOOL W32API GetDiskFreeSpaceA(const char *, DWORD *, DWORD *, DWORD *, DWORD *);
extern DWORD W32API GetFileType(HANDLE);

static void copy_text(char *out, DWORD cap, const char *s) {
  DWORD i = 0;
  for (; s[i] && i + 1 < cap; i++) out[i] = s[i];
  if (cap) out[i] = 0;
}
static DWORD text_length(const char *s) { DWORD n = 0; while (s[n]) n++; return n; }
static void zero(void *p, DWORD n) { for (DWORD i = 0; i < n; i++) ((volatile uint8_t *)p)[i] = 0; }

static char log_text[8192];
static DWORD log_used;
static void put(const char *s) {
  while (*s && log_used < sizeof(log_text) - 1) log_text[log_used++] = *s++;
}
static void put_hex(DWORD v, int digits) {
  char b[9];
  for (int i = digits - 1; i >= 0; i--, v >>= 4) b[i] = "0123456789abcdef"[v & 15];
  b[digits] = 0;
  put(b);
}
static void put_dec(DWORD v) {
  char b[11]; int n = 10; b[n] = 0;
  do { b[--n] = (char)('0' + v % 10); v /= 10; } while (v);
  put(b + n);
}
static void fact(const char *name, const char *value) { put(name); put("="); put(value); put("\n"); }
static void fact_dec(const char *name, DWORD v) { put(name); put("="); put_dec(v); put("\n"); }
static void fact_hex(const char *name, DWORD v) { put(name); put("="); put_hex(v, 8); put("\n"); }

/* MoPaQ 1.0 encryption table and hashes (StormLib "The MoPaQ File Format 1.0"). */
static DWORD crypt_table[0x500];
static void crypt_init(void) {
  DWORD seed = 0x00100001;
  for (DWORD i = 0; i < 0x100; i++)
    for (DWORD j = 0, at = i; j < 5; j++, at += 0x100) {
      seed = (seed * 125 + 3) % 0x2aaaab;
      DWORD high = (seed & 0xffff) << 16;
      seed = (seed * 125 + 3) % 0x2aaaab;
      crypt_table[at] = high | (seed & 0xffff);
    }
}
static DWORD hash_text(const char *s, DWORD kind) {
  DWORD a = 0x7fed7fed, b = 0xeeeeeeee;
  for (; *s; s++) {
    DWORD c = (uint8_t)*s;
    if (c >= 'a' && c <= 'z') c -= 32;
    a = crypt_table[kind * 0x100 + c] ^ (a + b);
    b = c + a + b + (b << 5) + 3;
  }
  return a;
}
static void decrypt(DWORD *data, DWORD count, DWORD key) {
  DWORD key2 = 0xeeeeeeee;
  for (DWORD i = 0; i < count; i++) {
    key2 += crypt_table[0x400 + (key & 0xff)];
    data[i] ^= key + key2;
    key = ((~key << 21) + 0x11111111) | (key >> 11);
    key2 = data[i] + key2 + (key2 << 5) + 3;
  }
}

/* Storm's CD check (INSTALL.EXE 0x419e52), with its inputs recorded. */
static int storm_cd_check(const char *path, int record) {
  char root[4];
  copy_text(root, sizeof(root), path);
  DWORD type = GetDriveTypeA(root);
  char fs[260];
  zero(fs, sizeof(fs));
  DWORD flags = 0;
  int ok = GetVolumeInformationA(root, 0, 0, 0, 0, &flags, fs, sizeof(fs)) ? 1 : 0;
  DWORD spc = 0, bps = 0, free_clusters = 0, total = 0;
  if (ok) ok = GetDiskFreeSpaceA(root, &spc, &bps, &free_clusters, &total) ? 1 : 0;
  DWORD first = 0;
  for (int i = 0; i < 4; i++) first |= (DWORD)(uint8_t)fs[i] << (8 * i);
  DWORD v = (flags & 4) ^ free_clusters ^ bps ^ first ^ type;
  DWORD folded = (v ^ (v >> 16)) & 0xffff;
  int cd = ok && (folded == 0x1f00 || folded == 0x805);
  if (record) {
    fact_dec("cd_type", type);
    fact_hex("cd_flags", flags);
    fact("cd_fs", fs);
    fact_dec("cd_bps", bps);
    fact_dec("cd_free", free_clusters);
    fact_dec("cd_queries", (DWORD)ok);
    put("cd_fold="); put_hex(folded, 4); put("\n");
    fact_dec("cd_check", (DWORD)cd);
  }
  return cd;
}

struct mpq_header { DWORD magic, header_size, archive_size; uint16_t version, sector_shift;
                    DWORD hash_offset, block_offset, hash_count, block_count; };
static DWORD tables[2 * 4 * 1024];
static const char probe_text[] = "CiukiOS fx-scrun CD archive probe";

static BOOL read_at(HANDLE h, DWORD offset, void *out, DWORD n, DWORD *done) {
  if (SetFilePointer(h, (LONG)offset, 0, 0) == ~0u && GetLastError()) return 0;
  return ReadFile(h, out, n, done, 0);
}

/* SFileOpenArchive of a CD archive, then the archive's tables and one file. */
static void open_archive(const char *path) {
  fact("archive_path", path);
  SetLastError(0);
  DWORD attributes = GetFileAttributesA(path);
  fact_hex("archive_attributes", attributes);
  if (!storm_cd_check(path, 1)) { fact("archive", "not_cd"); return; }
  HANDLE h = CreateFileA(path, 0x80000000u, 1, 0, 3, 0, 0);
  if (h == K32_INVALID) { fact("archive", "open_failed"); fact_dec("archive_error", GetLastError()); return; }
  DWORD size = GetFileSize(h, 0);
  fact_dec("archive_file_size", size);
  BY_HANDLE_FILE_INFORMATION info;
  zero(&info, sizeof(info));
  BOOL got = GetFileInformationByHandle(h, &info);
  fact_dec("handle_info", got ? 1 : 0);
  if (!got) fact_dec("handle_info_error", GetLastError());
  fact_hex("handle_attributes", info.attributes);
  fact_dec("handle_size", info.size_low);
  fact_dec("handle_size_high", info.size_high);
  fact_dec("handle_links", info.links);
  fact_hex("handle_serial", info.serial);
  fact_dec("handle_creation_set", info.write.low || info.write.high ? 1 : 0);
  fact_dec("handle_type", GetFileType(h));
  struct mpq_header header;
  DWORD offset = 0, done = 0, reads = 0, found = 0;
  for (;;) {
    zero(&header, sizeof(header));
    if (!read_at(h, offset, &header, 32, &done) || done != 32) break;
    reads++;
    if (header.magic == 0x1a51504du && header.header_size >= 32 && header.archive_size == size - offset) { found = 1; break; }
    offset += 0x200;
  }
  fact_dec("header_reads", reads);
  fact_dec("header_found", found);
  if (!found) { CloseHandle(h); fact("archive", "no_header"); return; }
  fact_dec("header_offset", offset);
  DWORD hashes = header.hash_count, blocks = header.block_count;
  if (hashes > 1024 || blocks > 1024 || !hashes || (hashes & (hashes - 1))) {
    fact("archive", "tables_too_large"); CloseHandle(h); return;
  }
  DWORD *hash = tables, *block = tables + 4 * 1024;
  if (!read_at(h, offset + header.hash_offset, hash, hashes * 16, &done) || done != hashes * 16 ||
      !read_at(h, offset + header.block_offset, block, blocks * 16, &done) || done != blocks * 16) {
    fact("archive", "table_read_failed"); fact_dec("archive_error", GetLastError()); CloseHandle(h); return;
  }
  decrypt(hash, hashes * 4, hash_text("(hash table)", 3));
  decrypt(block, blocks * 4, hash_text("(block table)", 3));
  DWORD valid = 1;
  for (DWORD i = 0; i < hashes; i++) {
    DWORD index = hash[i * 4 + 3];
    if (index != ~0u && index != ~1u && index >= blocks) valid = 0;
  }
  for (DWORD i = 0; i < blocks; i++)
    if ((block[i * 4 + 3] & 0x80000000u) && block[i * 4] + block[i * 4 + 1] > header.archive_size) valid = 0;
  fact_dec("tables_valid", valid);
  /* PROBE.TXT: the hash slot chain from hash 0, names by hashes 1 and 2. */
  const char *name = "PROBE.TXT";
  DWORD start = hash_text(name, 0) & (hashes - 1), a = hash_text(name, 1), b = hash_text(name, 2), at = ~0u;
  for (DWORD n = 0; n < hashes; n++) {
    DWORD *e = hash + ((start + n) & (hashes - 1)) * 4;
    if (e[3] == ~0u) break;
    if (e[0] == a && e[1] == b && e[3] < blocks) { at = e[3]; break; }
  }
  fact_dec("probe_found", at != ~0u);
  if (at != ~0u && valid) {
    char data[64];
    DWORD length = block[at * 4 + 2];
    zero(data, sizeof(data));
    if (length < sizeof(data) && read_at(h, offset + block[at * 4], data, length, &done) && done == length) {
      DWORD same = length == text_length(probe_text);
      for (DWORD i = 0; same && i < length; i++) same = data[i] == probe_text[i];
      fact_dec("probe_text", same);
    }
  }
  CloseHandle(h);
  fact("archive", "opened");
}

static void cd_scan(void) {
  char drives[128];
  DWORD n = GetLogicalDriveStringsA(sizeof(drives), drives);
  fact_dec("drive_strings", n);
  if (!n || n > sizeof(drives)) return;
  for (char *root = drives; *root; root += text_length(root) + 1) {
    DWORD type = GetDriveTypeA(root);
    put("drive_"); put((char[2]){root[0], 0}); put("="); put_dec(type); put("\n");
    if (type == 5) {
      char path[64];
      copy_text(path, sizeof(path), root);
      copy_text(path + text_length(path), sizeof(path) - text_length(path), "INSTALL.EXE");
      open_archive(path);
      char label[64];
      DWORD serial = 0;
      if (GetVolumeInformationA(root, label, sizeof(label), &serial, 0, 0, 0, 0)) { fact("cd_label", label); fact_hex("cd_serial", serial); }
      return;
    }
  }
}

void W32API entry(void) {
  crypt_init();
  /* The C runtime's _ioinit: GetFileType of each standard handle of a GUI
   * process (NULL without a console): FILE_TYPE_UNKNOWN, ERROR_INVALID_HANDLE. */
  for (DWORD i = 0; i < 3; i++) {
    HANDLE std = GetStdHandle((DWORD)-10 - i);
    SetLastError(0);
    DWORD type = GetFileType(std);
    put("std"); put_dec(i); put("_handle="); put_hex((DWORD)(uintptr_t)std, 8); put("\n");
    put("std"); put_dec(i); put("_type="); put_dec(type); put(" error="); put_dec(GetLastError()); put("\n");
  }
  SetLastError(0);
  fact_dec("null_type", GetFileType(0));
  fact_dec("null_type_error", GetLastError());
  SetLastError(0);
  fact_dec("invalid_type", GetFileType(K32_INVALID));
  fact_dec("invalid_type_error", GetLastError());
  cd_scan();
  char path[260];
  DWORD n = GetTempPathA(sizeof(path) - 16, path);
  DWORD status = 1;
  if (n && n < sizeof(path) - 16) {
    copy_text(path + n, sizeof(path) - n, path[n - 1] == '\\' ? "CDPROBE.LOG" : "\\CDPROBE.LOG");
    HANDLE h = CreateFileA(path, 0x40000000u, 0, 0, 2, 128, 0);
    if (h != K32_INVALID) {
      DWORD done = 0, at = 0;
      status = 0;
      while (!status && at < log_used) {
        DWORD k = log_used - at > 512 ? 512 : log_used - at;
        if (!WriteFile(h, log_text + at, k, &done, 0) || done != k) status = 1000 + GetLastError();
        at += k;
      }
      CloseHandle(h);
    }
  }
  ExitProcess(status);
}
