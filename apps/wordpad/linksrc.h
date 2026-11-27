/* SPDX-License-Identifier: MIT
 * fx-gap61 axr3 (AX-2): the OLE "Link Source" clipboard format (CFSTR_LINKSOURCE) behind Edit > Paste Special > Paste Link.
 * The format is a stream written by OleSaveToStream: the moniker's CLSID followed by IPersistStream::Save of the moniker
 * (a File moniker, or a Composite moniker whose first member is one), then the source object's CLSID.
 * File moniker layout: [MS-OSHARED] 2.3.7.8
 * (https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-oshared/c28c62d7-adc5-4055-85db-d957069965ac).
 * The module reads the source file's path only; it uses no system call and no toolkit header. */
#ifndef CIUKI_WORDPAD_LINKSRC_H
#define CIUKI_WORDPAD_LINKSRC_H
#include <stddef.h>
#include <stdint.h>
#define WP_LINK_SOURCE_FORMAT "Link Source"   /* l10n-ignore: registered clipboard format name */
/* The source file of a Link Source stream as a native path ("C:\a\b.doc" -> "/a/b.doc", "D:\x" -> "/mnt/d/x", as the COM bridge
 * maps drives). 0, or -EINVAL for a stream that is not a drive-absolute file moniker, -ENAMETOOLONG. */
int wp_link_source_path(const void *data, uint32_t bytes, char *out, size_t cap);
#endif
