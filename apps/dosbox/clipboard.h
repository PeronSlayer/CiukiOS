/* G17 toolbar clipboard; provider is the shared native toolkit clipboard.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_CLIPBOARD_H
#define CIUKI_DOSBOX_CLIPBOARD_H
#include "../../sdk/libciuki/intl_runtime.h"   /* D_() */
#include "window.h"
#include <ciuki/dosvm.h>
#include <stdlib.h>
#include "oem.h"
static inline void db_command(struct ciuki_dosvm_command *c, uint32_t id, uint32_t generation)
{
    memset(c,0,sizeof(*c)); c->version=CIUKI_DOSVM_VERSION; c->size=sizeof(*c);
    c->id=id; c->generation=generation;
}
static inline int db_policy(const struct dosbox_window *w, uint32_t id, uint32_t generation)
{
    struct ciuki_dosvm_command c; db_command(&c,id,generation);
    c.policy.marking=(unsigned)w->marking; c.policy.idle_sensitivity=w->profile.idle;
    c.policy.guest_keys=DOSBOX_WINDOWS_KEYS&~w->profile.windows_keys;   /* fx-pif: keys the program gets */
    c.policy.exclusive_foreground=w->profile.screen==DOSBOX_SCREEN_EXCLUSIVE;
    c.policy.detect_windows=!w->profile.hide_windows;
    c.policy.caret_flags=CIUKI_DOSVM_CARET_SYSTEM;
    c.policy.caret_blink_ms=w->caret_blink_ms;
    return ciuki_dosvm(CIUKI_DOSVM_POLICY,&c);
}
static inline void db_end_mark(struct dosbox_window *w, uint32_t id, uint32_t generation)
{
    w->marking=w->selecting=w->selected=0; w->dirty=1;
    (void)db_policy(w,id,generation);
}
static inline int db_mark(struct dosbox_window *w, uint32_t id, uint32_t generation)
{
    struct ciuki_dosvm_command c; db_command(&c,id,generation);
    w->marking=1;
    if (db_policy(w,id,generation)) { w->marking=0; return -1; }
    if (ciuki_dosvm(CIUKI_DOSVM_TEXT_CHUNK,&c) || !c.text_chunk.columns || c.text_chunk.columns>160 ||
        !c.text_chunk.rows || c.text_chunk.rows>100) {
        db_end_mark(w,id,generation); db_notice(w,D_("dosbox", N_("Mark is available in DOS text modes."))); return -1;
    }
    w->columns=c.text_chunk.columns; w->rows=c.text_chunk.rows;
    db_select(w); w->x0=w->x1; w->y0=w->y1; w->selecting=1;
    db_notice(w,D_("dosbox", N_("Mark text with the mouse or Shift+arrows. Enter copies; Esc cancels.")));
    return 0;
}
static inline int db_copy(struct dosbox_window *w, uint32_t id, uint32_t generation)
{
    if (!w->marking || !w->selected) { db_notice(w,D_("dosbox", N_("Select text with Mark first."))); return -1; }
    int left=w->x0<w->x1 ? w->x0 : w->x1, right=w->x0>w->x1 ? w->x0 : w->x1;
    int top=w->y0<w->y1 ? w->y0 : w->y1, bottom=w->y0>w->y1 ? w->y0 : w->y1;
    size_t capacity=(size_t)(right-left+1)*(size_t)(bottom-top+1)*3u+(size_t)(bottom-top+1)*2u+1u;
    char *text=malloc(capacity); if (!text) { db_notice(w,D_("dosbox", N_("Not enough memory to copy text."))); return -1; }
    struct ciuki_dosvm_command session;db_command(&session,id,generation);
    if(ciuki_dosvm(CIUKI_DOSVM_SESSION,&session) || !db_oem_table(session.text.code_page)) {
        free(text);db_notice(w,D_("dosbox", N_("The guest OEM code page is unavailable or unsupported.")));return -1;
    }
    size_t at=0;
    for (int row=top;row<=bottom;row++) {
        size_t start=at;
        for (int col=left;col<=right;) {
            struct ciuki_dosvm_command c; db_command(&c,id,generation);
            c.text_chunk.row=(unsigned)row; c.text_chunk.column=(unsigned)col;
            if (ciuki_dosvm(CIUKI_DOSVM_TEXT_CHUNK,&c) || c.text_chunk.columns!=w->columns || c.text_chunk.rows!=w->rows) {
                free(text); db_end_mark(w,id,generation); db_notice(w,D_("dosbox", N_("The DOS text mode changed. Select the text again."))); return -1;
            }
            for (unsigned i=0;i<CIUKI_DOSVM_TEXT_BYTES && col<=right;i++,col++) at+=db_oem_utf8(session.text.code_page,c.text_chunk.characters[i],text+at);
        }
        while (at>start && text[at-1]==' ') at--;
        if (row<bottom) { text[at++]='\r'; text[at++]='\n'; }
    }
    text[at]=0;
    int error=du_clipboard_set_n(text,at); free(text);
    if (error) { db_notice(w,D_("dosbox", N_("Cannot write to the clipboard."))); return -1; }
    db_end_mark(w,id,generation); db_notice(w,D_("dosbox", N_("Text copied to the clipboard."))); return 0;
}
void dos_clip_init(int channel, uint32_t *pixels);
void dos_clip_settings(const char *program);
void dos_clip_modes(int quick_edit, int exclusive);   /* fx-pif: from the program profile */
int dos_clip_exclusive(void);
int dos_clip_quick_edit(void);
int dos_clip_service(void);
void dos_clip_vm(uint32_t id, uint32_t generation, uint32_t server);
int dos_clip_recv(struct ciuki_message *);
int dos_clip_action(unsigned action); /* 1 Mark, 2 Copy, 3 Paste */
int dos_clip_drop(const char *source); /* quoted drive paths, no Enter */
int dos_clip_input(const struct desk_packet *);
void dos_clip_tick(int focused);
void dos_clip_policy(int fast);
void dos_clip_focus(int focused);
int dos_clip_cancel(void);
int dos_clip_error(void);
int dos_clip_marking(void);
int dos_clip_pasting(void);
int dos_clip_dirty(void);
void dos_clip_destroy(void);
#endif
