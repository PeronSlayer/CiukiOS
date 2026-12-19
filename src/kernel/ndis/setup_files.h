/* SetupAPI destination-file semantics for driver INFs (fx-ndis round 11):
 * the DIRIDs CiukiOS maps, a PE file's VS_FIXEDFILEINFO version, and the
 * CopyFiles/DelFiles decisions Windows' device installer takes for an
 * existing or in-use target. Pure functions over caller memory: no
 * allocation, no I/O; the SYSTEM driver-pack transaction applies the result.
 * Sources: Microsoft "Using Dirids", INF CopyFiles/DelFiles/DestinationDirs,
 * VS_FIXEDFILEINFO and VS_VERSIONINFO; Wine dlls/setupapi/queue.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_SETUP_FILES_H
#define CIUKI_NDIS_SETUP_FILES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "package.h"
/* The destination of a DIRID as `leaf` = <folder>[\<subdir>]\<name>, the
 * Win32 path below the system volume's root (fx-ndis round 18, lead
 * decision 3: package.h ndp_dirid_folder; "WINDOWS\SYSTEM\x.sys",
 * "Program Files\Vendor\x.exe", "x.ini" for the root itself). The SYSTEM
 * transaction opens it through the volume's logical namespace, so a
 * compatibility view resolves it exactly as for a Win32 program. A DIRID
 * with no destination folder: -ENOENT. subdir is relative (no drive, no "."
 * or "..", no empty component). 0, -EINVAL or -ENAMETOOLONG. */
int ndp_dirid_leaf(uint32_t dirid,const char *subdir,const char *name,char *out,size_t capacity);
/* fx-ndis round 12: subdir and name are Windows long names (package.h
 * ndp_long_name/ndp_long_relative) in an ANSI code page; the leaf keeps
 * those bytes. ndp_ansi_utf8 spells such a string as the VFS's UTF-8 path
 * text (page: ciuki_ansi_locale_page of the manifest language): 0, -EINVAL
 * (arguments), -EILSEQ (an unsupported page or a byte with no mapping) or
 * -ENAMETOOLONG. */
int ndp_ansi_utf8(uint32_t page,const char *ansi,char *out,size_t capacity);
/* The VS_FIXEDFILEINFO file version (dwFileVersionMS/LS) of a PE32 image:
 * 1 found, 0 none (not a PE image, or no RT_VERSION resource, or no fixed
 * information), -1 malformed resource extents or a read failure. The reader
 * returns 0 after filling exactly [offset, offset+bytes) of a file of `size`
 * bytes; every read is at most 64 bytes, so no image is held in memory. */
typedef int (*ndp_version_reader)(void *ctx,uint32_t offset,void *out,uint32_t bytes);
int ndp_file_version_read(ndp_version_reader,void *ctx,uint32_t size,uint32_t *ms,uint32_t *ls);
/* The same over an image in memory. */
int ndp_file_version(const uint8_t *image,size_t bytes,uint32_t *ms,uint32_t *ls);
struct ndp_copy_target {
    bool exists, in_use;
    bool source_versioned, target_versioned;
    uint32_t source_ms, source_ls, target_ms, target_ls;
};
enum ndp_copy_result {
    NDP_COPY_REPLACE=1,    /* write the file now (the target's before-image is kept) */
    NDP_COPY_KEEP=2,       /* leave the existing target, success */
    NDP_COPY_AT_RESTART=3, /* in use: stage it and replace it at the next restart */
    NDP_COPY_REFUSE=4      /* the flags forbid the copy and require it (NOSKIP) */
};
enum ndp_copy_result ndp_copy_decide(uint32_t copyflags,const struct ndp_copy_target *);
enum ndp_delete_result {
    NDP_DELETE_NOW=1, NDP_DELETE_AT_RESTART=2, NDP_DELETE_ABSENT=3, NDP_DELETE_KEEP=4
};
enum ndp_delete_result ndp_delete_decide(uint32_t delflags,bool exists,bool in_use);
/* ---- fx-ndis round 30: INI edits (UpdateInis, UpdateIniFields) ----
 * An INI file in caller memory (data[0..bytes), room up to capacity) edited
 * in place, as Windows 98 SetupX and SetupAPI apply an INF's UpdateInis and
 * UpdateIniFields entries (Microsoft "INF UpdateInis Directive" flag table,
 * "INF UpdateIniFields Directive"; Windows 98 Resource Kit appendix C):
 * sections and keys compare case-insensitively, a key=value line is the
 * entry, ';' starts a comment line, new lines take the file's own line
 * ending (CR LF when it has none). Each change is appended to an optional
 * change log, which ndp_ini_undo applies backwards at the package's
 * removal: a line the package added goes, a line it deleted returns, a
 * line it replaced gets its old text back while it still holds the
 * package's text, a section it created goes once empty. Nothing else of
 * the file is touched, so other packages' and the user's lines stay.
 * Freestanding: no allocation, no I/O. */
struct ndp_ini_buffer { uint8_t *data; size_t bytes, capacity; };
/* The change-log records: u32 op, u32 section, u32 old, u32 new lengths,
 * then those bytes (the line texts without their line ending). */
enum ndp_ini_op { NDP_INI_ADDED=1, NDP_INI_DELETED=2, NDP_INI_REPLACED=3, NDP_INI_SECTION=4 };
/* Room one edit may need on a file of file_bytes bytes: in the file (its
 * growth and the scratch a rebuilt line takes at the top of the room), and
 * in the change log. */
size_t ndp_ini_file_room(const struct ndp_setup_view *,size_t file_bytes);
size_t ndp_ini_log_room(const struct ndp_setup_view *,size_t file_bytes);
/* Apply one NDP_SETUP_INI or NDP_SETUP_INI_FIELDS record (its flags
 * without NDP_DEST_CLASS_INSTALL). log may be NULL (an unowned change).
 * 0 (applied or nothing to do), -EINVAL, -ENOSPC (room exhausted; the
 * buffers are then unspecified). */
int ndp_ini_apply(struct ndp_ini_buffer *file,const struct ndp_setup_view *,struct ndp_ini_buffer *log);
/* A well-formed change log; the room its undo may need in the file. */
int ndp_ini_log_valid(const uint8_t *log,size_t bytes);
size_t ndp_ini_undo_room(const uint8_t *log,size_t bytes);
/* Undo a change log on the file as it is now (reverse order). 0, -EINVAL,
 * -ENOSPC. */
int ndp_ini_undo(struct ndp_ini_buffer *file,const uint8_t *log,size_t bytes);
#endif
