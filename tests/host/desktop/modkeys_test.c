/* SPDX-License-Identifier: MIT */
#include "deskui.h"
#include "keymap.h"
#include "textarea.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct du_ui u;
static uint32_t pixels[640 * 480];
static void edge(unsigned code, int value)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)code,.value=value};
    du_input(&u,&e);
}
static void chord_key(unsigned code, unsigned ch)
{
    edge(code,1);
    struct ciuki_input_event e={.type=CIUKI_INPUT_TEXT,.code=(int)ch};
    du_input(&u,&e); edge(code,0);
}
static void edits(struct du_widget *w)
{
    chord_key(0x1e,'a'); assert(w->anchor==0 && w->cursor==strlen(w->text));
    chord_key(0x2e,'c'); assert(!strcmp(w->text,"original"));
    chord_key(0x2d,'x'); assert(!w->text[0]);
    chord_key(0x2f,'v'); assert(!strcmp(w->text,"original"));
    chord_key(0x2c,'z'); assert(!w->text[0]);
    chord_key(0x2c,'z'); assert(!strcmp(w->text,"original"));
    chord_key(0x10,'q'); assert(!strcmp(w->text,"original"));
}
int main(void)
{
    static const unsigned mods[]={DU_KEY_LCTRL,DU_KEY_RCTRL,DU_KEY_LSHIFT,DU_KEY_RSHIFT,DU_KEY_LALT,DU_KEY_RALT};
    for(unsigned k=0;k<sizeof(mods)/sizeof(*mods);k++) {
        du_init(&u,pixels,640,480);
        struct du_widget *button=du_add(&u,DU_BUTTON,1,(struct du_rect){10,10,80,24},"Button");
        edge(mods[k],1);
        u.capture=0; u.buttons=1; button->pressed=1;
        assert(!du_input_box(&u,20,"Input","Name","original"));
        assert(u.keys[mods[k]] && u.modifiers && !u.buttons && u.capture==-1 && !button->pressed);
        if(mods[k]==DU_KEY_LCTRL || mods[k]==DU_KEY_RCTRL)edits(&u.dialog.items[u.dialog.focus]);
        du_dialog_nest(&u);
        assert(!du_input_box(&u,21,"Nested","Name","original"));
        assert(u.dialog_depth==1 && u.keys[mods[k]]);
        du_dialog_close(&u); assert(u.keys[mods[k]]);
        du_dialog_close(&u); assert(u.keys[mods[k]]);
        du_window_focus(&u,0); du_window_focus(&u,1); assert(u.keys[mods[k]]);
        edge(mods[k],0); assert(!u.modifiers && !u.keys[mods[k]]);
        du_release(&u);
    }
    du_init(&u,pixels,640,480);
    struct du_widget *edit=du_add(&u,DU_EDIT,1,(struct du_rect){10,10,180,24},"original");
    struct du_widget *combo=du_add(&u,DU_COMBO,2,(struct du_rect){10,40,180,24},"original");
    combo->editable=1;
    edge(DU_KEY_LCTRL,1); du_focus(&u,1); edits(edit);
    du_focus(&u,2); edits(combo);
    edge(DU_KEY_RCTRL,1); edge(DU_KEY_LCTRL,0); assert(u.modifiers==DU_CTRL);
    chord_key(0x1e,'a'); assert(combo->anchor==0 && combo->cursor==strlen(combo->text));
    struct ciuki_input_event resync={.type=CIUKI_INPUT_RESYNC};du_input(&u,&resync);
    assert(!u.modifiers && !u.keys[DU_KEY_RCTRL]);
    chord_key(0x1e,'a'); assert(!strcmp(combo->text,"a"));
    du_release(&u);
    du_init(&u,pixels,640,480);
    struct du_textarea ta;assert(!du_ta_init(&ta,1024));
    assert(!du_ta_set_text(&ta,"original",8));
    du_add(&u,DU_TEXTAREA,3,(struct du_rect){10,10,200,80},"")->data=&ta;
    du_focus(&u,3);edge(DU_KEY_LCTRL,1);
    chord_key(0x1e,'a');assert(ta.anchor==0 && ta.cursor==ta.len);
    chord_key(0x2e,'c');assert(!strcmp(ta.text,"original"));
    chord_key(0x2d,'x');assert(!ta.len);
    chord_key(0x2f,'v');assert(!strcmp(ta.text,"original"));
    chord_key(0x2c,'z');assert(!ta.len);
    chord_key(0x10,'q');assert(!ta.len);
    edge(DU_KEY_LCTRL,0);chord_key(0x1e,'a');assert(!strcmp(ta.text,"a"));
    du_release(&u);du_ta_free(&ta);
    du_init(&u,pixels,640,480);
    edit=du_add(&u,DU_EDIT,1,(struct du_rect){10,10,180,24},"original");du_focus(&u,1);
    edge(DU_KEY_LCTRL,1);chord_key(0x1e,'a');
    struct ciuki_input_event firmware={.type=CIUKI_INPUT_TEXT,.source=2,.sequence=8,.generation=1,.code='a'};
    du_input(&u,&firmware);assert(!strcmp(edit->text,"original") && edit->anchor==0 && edit->cursor==8);
    firmware.sequence=firmware.generation=0;firmware.code=0xe9;
    du_input(&u,&firmware);assert(!strcmp(edit->text,"\xc3\xa9"));
    u.input_layout=DU_LAYOUT_IT;edge(DU_KEY_RALT,1);chord_key(0x1a,'[');
    assert(!strcmp(edit->text,"\xc3\xa9["));
    edge(DU_KEY_LCTRL,0);edge(DU_KEY_RALT,0);du_release(&u);
    puts("PASS fx-modkeys toolkit: dialog nesting, focus, pointer cancel, both modifier sides, edit/combo/textarea commands, firmware, AltGr, committed text and RESYNC");
    return 0;
}
