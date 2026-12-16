/* Section and view records shared by sections.c and the image cache
 * (imagecache.c, fx-dllcache). Kernel-private; no ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_W32_IMAGE_SECTION_H
#define CIUKI_W32_IMAGE_SECTION_H
#include <ciuki/w32_objects.h>
struct section_data {
    struct w32_object *object, *file;
    uint32_t refs, kind, bytes, count, protect, image_base, writer, writable_views;
    uint32_t *pages, *protection;
    uint32_t committed;
    uint8_t digest[32];
    struct kmutex lock;
    bool syncing;
    /* fx-bc-nw4, network files: views mapped now, and per resident page the
     * SHA-256 of the bytes last read from or written to the server (NULL
     * until the first page; without it every resident page is written). */
    uint32_t views;
    uint8_t *clean;
    /* fx-dllcache: populated pages, and an image section the image cache
     * relocated for image_base (never found by the digest lookup, whose
     * sections hold the file's unrelocated bytes). */
    uint32_t resident;
    bool relocated;
    /* fx-peimage: a demand-paged image section. Pages are read on fault from
     * the image file (backing, fdtable.c) by the PE layout, committed one by
     * one while resident; clean pages are discarded under memory pressure
     * and read again; pages written by relocation (PAGED_DIRTY) stay. */
    bool paged;
    struct file_image_backing *backing;
    struct w32_paged_layout *layout;
    uint8_t *paged_flags;  /* per page: PAGED_DIRTY, PAGED_YOUNG */
    uint32_t hand, slot;   /* discard clock; paged_sections slot + 1 */
};
/* fx-peimage: the bytes of a paged image page, as image_section_create
 * seeds them: SizeOfHeaders from offset 0, each section's SizeOfRawData at
 * its RVA (PointerToRawData 0: zero), nothing past the loader view. */
struct w32_paged_layout {
    uint32_t headers, view, count;
    struct { uint32_t rva, offset, raw; } run[96];
};
/* fx-hlacc3: the FAT file an image view maps (the image cache's key of a
 * cached EXE or DLL): its volume and directory location. Windows 98 keeps
 * a running program's file and its loaded DLLs open until they are unloaded,
 * so they cannot be deleted, renamed or opened for writing meanwhile
 * (w32_image_entry_mapped). Absent (no volume) for builtins and uncached
 * snapshots. */
struct w32_view_file {
    const void *vfs, *volume;
    uint32_t parent, index, first;
};
struct w32_view {
    struct w32_view *next;
    struct process *process;
    struct w32_object *object, *section;
    uint32_t base, bytes, offset, access;
    uint32_t *credits;
    uint32_t active;
    bool image, cow, writable, registered, busy, counted;
    bool paged; /* fx-peimage: holds its paged section's backing */
    struct w32_view_file file;
};
/* fx-hlacc3: views of all processes with a file (struct w32_view_file);
 * zero lets the in-use check skip the scan. */
extern uint32_t w32_image_file_views;
/* fx-dllcache: image sections for the Win32 image cache (sections.c). */
/* Serialize cold image publication (the image_section_building flag). */
void w32_image_build_enter(void);
void w32_image_build_exit(void);
bool w32_image_build_busy(void);
/* An existing unrelocated image section with these bytes (retained), or 0. */
struct w32_object *w32_image_section_find(const struct w32_image *im, const uint8_t digest[32]);
/* A new unrelocated image section seeded from f (retained by the caller). */
int w32_image_section_new(const struct ciuki_file *f, const struct w32_image *im, const uint8_t digest[32],
                          struct w32_object **out);
/* Map o as an image view at *base (0: anywhere), the range rules of the
 * digest path (builtin region for builtins). */
int w32_image_view_map(struct process *p, struct w32_object *o, const struct w32_image *im, bool builtin,
                       uint32_t *base);
/* The process already maps these exact bytes at base as an image. */
bool w32_image_view_present(struct process *p, uint32_t base, uint32_t bytes, const uint8_t digest[32]);
/* After a map: pages without IMAGE_SCN_MEM_READ become readable for the
 * structural walkers (as w32_loader_image); unmaps a fresh view on failure. */
int w32_image_view_finish(struct process *p, const struct w32_image *im, uint32_t address, bool fresh);
int w32_image_view_unmap(struct process *p, uint32_t base);
/* fx-hlacc3: record that the image view at base maps file (a FAT image
 * cache key); counted in w32_image_file_views until the view is freed. */
struct file_image_key;
void w32_image_view_file(struct process *p, uint32_t base, const struct file_image_key *file);
bool w32_image_section_idle(const struct w32_object *o);
uint32_t w32_image_section_resident(const struct w32_object *o);
/* Bytes at an image offset (zero where no page was ever populated). */
int w32_image_section_read(struct w32_object *o, uint32_t offset, void *dst, uint32_t bytes);
/* A private copy of an image section's pages (protections, digest). */
int w32_image_section_clone(struct w32_object *source, struct w32_object **out);
/* fx-commitwait: a section commitment of the current task was refused (after
 * the pagefile wait) since the counter read `before` (w32_commit_refusals). */
extern uint32_t w32_commit_refusals;
bool w32_commit_refused_since(uint32_t before);
/* Apply the image's base relocations for base to a section no view other
 * than the caller's fresh one maps. Keep the preferred OptionalHeader.ImageBase.
 * -ENOEXEC (nothing written) for relocation data the user loader would
 * refuse (sdk/pe/pe.c relocations), which then reports it as before. */
int w32_image_section_relocate(struct w32_object *o, const struct w32_image *im, uint32_t base);
/* fx-peimage: a new unrelocated image section paged from the paged file f
 * (fdtable.c file_image_backing_of); never found by the digest lookup. */
int w32_image_section_new_paged(const struct ciuki_file *f, const struct w32_image *im, const uint8_t digest[32],
                                struct w32_object **out);
bool w32_image_section_paged(const struct w32_object *o);
/* Clean resident pages of paged image sections given back (second chance,
 * every alias revoked first), at most `want`: the pages freed. */
uint32_t w32_image_paged_trim(uint32_t want);
#endif
