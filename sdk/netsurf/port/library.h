/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the data of the Library panel (bookmarks, history, downloads).
 *
 * The panel lists at most CIUKI_LIBRARY_MAX rows of one page. The caller
 * fills it from its stores through ciuki_library_add(), which keeps only the
 * rows that match the search text, so a search covers every stored entry
 * while the panel holds a bounded number of rows. Downloads of this session
 * are kept in a small ring (ciuki_download_log). Pure data and formatting,
 * no toolkit and no NetSurf. */
#ifndef CIUKI_NETSURF_LIBRARY_H
#define CIUKI_NETSURF_LIBRARY_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define CIUKI_LIBRARY_MAX 512
#define CIUKI_LIBRARY_TITLE 96
#define CIUKI_LIBRARY_URL 256
#define CIUKI_LIBRARY_QUERY 96
#define CIUKI_LIBRARY_CELL 40

enum ciuki_library_page { CIUKI_LIB_BOOKMARKS, CIUKI_LIB_HISTORY, CIUKI_LIB_DOWNLOADS, CIUKI_LIB_PAGES };
/* SAVED, FAILED and CANCELLED are the end states kept in the list; RUNNING (receiving), READY
 * (received, waiting for the Save dialog) and FLUSHING (being written to its destination) only
 * describe a download in progress. */
enum ciuki_download_state { CIUKI_DL_SAVED, CIUKI_DL_FAILED, CIUKI_DL_CANCELLED, CIUKI_DL_RUNNING, CIUKI_DL_READY, CIUKI_DL_FLUSHING };

struct ciuki_library_row {
	char title[CIUKI_LIBRARY_TITLE];	/* page title or file name */
	char url[CIUKI_LIBRARY_URL];		/* address, or the saved file's path */
	uint64_t when;				/* last visit / saved time, seconds; 0 unknown */
	uint64_t bytes;				/* downloads: size, or bytes received so far */
	uint64_t total;				/* running download: bytes expected, 0 unknown */
	int state;				/* enum ciuki_download_state */
	int key;				/* bookmarks: node index in the hotlist; running download: its slot */
	int parent;				/* bookmarks: node index of the folder it is in, -1 at the top level */
	unsigned char depth;			/* bookmarks: nesting, shown as indentation */
	unsigned char folder;			/* bookmarks: a folder, not an address */
};

struct ciuki_library {
	enum ciuki_library_page page;
	char query[CIUKI_LIBRARY_QUERY];
	unsigned count;				/* rows kept */
	unsigned skipped;			/* matches left out because the panel is full */
	struct ciuki_library_row row[CIUKI_LIBRARY_MAX];
	char cell[CIUKI_LIBRARY_MAX][2][CIUKI_LIBRARY_CELL];	/* formatted columns */
	char name[CIUKI_LIBRARY_MAX][CIUKI_LIBRARY_TITLE + 17];	/* first column: the name, indented for folders */
};

/** A panel for \a page with the search text \a query (NULL: none); NULL when
 *  memory is short. */
struct ciuki_library *ciuki_library_new(enum ciuki_library_page page, const char *query);
/** Forget the rows, keep the page and the search text (the caller refills). */
void ciuki_library_reset(struct ciuki_library *lib, enum ciuki_library_page page, const char *query);
/** Offer one entry. Returns 1 when kept, 0 when it does not match the search
 *  text, -1 when the panel is full (the caller can stop; it counted a skip). */
int ciuki_library_add(struct ciuki_library *lib, const char *url, const char *title,
		uint64_t when, uint64_t bytes, int state);
/** Offer one hotlist node. Without a search the tree is kept as it is (\a depth
 *  indents); with one only the addresses and folders that match are kept, flat.
 *  \a node is the node's index and \a parent its folder's (-1: top level).
 *  Same return values as ciuki_library_add. */
int ciuki_library_add_node(struct ciuki_library *lib, const char *url, const char *title,
		int node, int parent, unsigned depth, int folder);
/** Offer a download in progress (state RUNNING or FLUSHING; \a slot is its
 *  identity for Cancel). \a total is 0 when the server did not say. */
int ciuki_library_add_live(struct ciuki_library *lib, const char *name, uint64_t bytes,
		uint64_t total, int state, int slot);
/** Format the two detail columns of every row for the page (the time as
 *  ciuki_library_when with \a now and the zone offset \a tz seconds, sizes
 *  and states for downloads). */
void ciuki_library_format(struct ciuki_library *lib, uint64_t now, int tz);

/** "Today 14:05", "Yesterday 09:30", else "2026-11-18" (the local day of
 *  \a when given the zone offset \a tz); "" when \a when is 0. */
void ciuki_library_when(uint64_t now, uint64_t when, int tz, char *out, size_t n);
/** "512 B", "1.5 KB", "12.3 MB", "1.2 GB". */
void ciuki_library_size(uint64_t bytes, char *out, size_t n);
/** Whether \a state is a download in progress (it can be cancelled, it is not kept). */
int ciuki_download_live(int state);
/** The state's name: "Saved", "Failed", "Cancelled", "Downloading", "Saving"
 *  (translated). */
const char *ciuki_download_state_name(int state);

/** The finished downloads, newest first, at most CIUKI_DOWNLOAD_LOG (kept in
 *  the profile file Downloads.lst, so they outlive the session). */
#define CIUKI_DOWNLOAD_LOG 64
struct ciuki_download_log {
	struct ciuki_library_row row[CIUKI_DOWNLOAD_LOG];
	unsigned count;
};
void ciuki_download_log_add(struct ciuki_download_log *log, const char *name, const char *path,
		uint64_t bytes, uint64_t when, int state);
/** Remove entry \a index (0 is the newest); out of range is ignored. */
void ciuki_download_log_remove(struct ciuki_download_log *log, unsigned index);
void ciuki_download_log_clear(struct ciuki_download_log *log);
/** The text form of the list (the profile file): a header line, then one
 *  line per entry: state, time, bytes, name, path separated by tabs.
 *  Returns 0, or -1 on a write error. */
int ciuki_download_log_write(const struct ciuki_download_log *log, FILE *out);
/** Replace \a log by the list read from \a in. Lines that do not parse are
 *  skipped, at most CIUKI_DOWNLOAD_LOG are taken and a line over
 *  CIUKI_DOWNLOAD_LINE bytes ends the read; returns the number of entries, or -1 when
 *  the header is wrong or the stream fails. */
#define CIUKI_DOWNLOAD_LINE 1024
int ciuki_download_log_read(struct ciuki_download_log *log, FILE *in);
/** The directory part of \a path ("/Documents/a.zip" gives "/Documents"; no
 *  slash gives "/"). */
void ciuki_library_folder(const char *path, char *out, size_t n);
#endif
