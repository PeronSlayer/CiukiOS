/* SPDX-License-Identifier: MIT. Native clipboard client, process-wide. */
#ifndef DU_CLIPBOARD_H
#define DU_CLIPBOARD_H
#include "../desktop/protocol.h"
#include <stddef.h>
typedef int (*du_clip_transport)(void *, struct desk_clip_wire *, const void *, struct desk_clip_wire *, void **);
void du_clip_bind(du_clip_transport, void *);
int du_clip_call(struct desk_clip_wire *, const void *, struct desk_clip_wire *, void **);
int du_clip_open(void);
int du_clip_close(void);
int du_clip_empty(void);
/* fx-explorerperf round 3: EmptyClipboard only while the clipboard sequence is still `sequence` (-EAGAIN otherwise:
 * another owner wrote since; nonzero sequence), as the store's DESK_CLIP_EMPTY token check does it atomically. */
int du_clip_empty_if(uint32_t sequence);
int du_clip_put(unsigned format, const void *, uint32_t);
/* fx-explorerperf round 4: an asynchronous render (DESK_CLIP_RENDERING): du_clip_render_later answers a RENDER (the
 * readers wait); du_clip_render_put gives the data later without opening the clipboard (zero bytes declines; the
 * clipboard sequence after it in *sequence). */
int du_clip_render_later(unsigned format);
int du_clip_render_put(unsigned format, const void *, uint32_t, uint32_t *sequence);
int du_clip_get(unsigned format, void **, uint32_t *);
/* Producer callback: DESK_CLIP_RENDER (one format), DESTROY, or RELEASE
 * (render all before window destruction). RENDER calls du_clip_put without
 * opening the clipboard; RELEASE opens/closes it like WM_RENDERALLFORMATS. */
typedef void (*du_clip_producer)(void *, unsigned event, unsigned format);
void du_clip_producer_bind(du_clip_producer, void *);
int du_clip_delay(unsigned format);
void du_clip_event(const struct desk_clip_wire *);
/* fx-explorerperf round 5: posted messages a clipboard wait could not queue (beyond Windows' 10,000; client.c). A RENDER
 * whose producer returns without answering (or with none bound) is declined by du_clip_event. */
uint64_t du_clip_dropped(void);
unsigned du_clip_queued(void);   /* posted messages waiting for the window's next turn */
void du_clip_release(void);
/* CF_OWNERDISPLAY viewer messages 0309h..030eh, explicit byte payload. */
int du_clip_display(unsigned message,const void *,uint32_t,void **,uint32_t *);
int du_clip_register(const char *);
int du_clip_query(struct desk_clip_wire *);
int du_clip_available(unsigned format); /* notification-cached menu state; GET remains fresh */
void du_clip_observe(uint32_t);
uint32_t du_clip_observed(void);
int du_system_clipboard_text_set(const char *, size_t);
const char *du_system_clipboard_text_get(void);
/* Status of the last text retrieval; distinguishes valid empty text. */
int du_system_clipboard_text_error(void);
#endif
