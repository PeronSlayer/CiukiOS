/* SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/input_text.h"
#include "../../../apps/desktop/settings.h"
#include "../../../apps/desktop/settings_io.h"
#include "../../../apps/libdeskui/keymap.h"
#include "layout_vectors.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc,char **argv)
{
    assert(argc==2);
    for (unsigned k=0;k<sizeof(source_layouts)/sizeof(source_layouts[0]);k++) {
        const struct layout_identity *r=&source_layouts[k];
        const struct ciuki_layout_info *info=ciuki_keymap_info(r->layout);
        assert(info && info->klid==r->klid && info->hkl==r->hkl && !strcmp(info->code,r->code));
    }
    for (unsigned k=0;k<sizeof(source_chars)/sizeof(source_chars[0]);k++) {
        const struct layout_character *r=&source_chars[k];
        assert(ciuki_keymap_char((int)r->layout,r->scan,r->mods)==r->cp);
        assert(du_keymap((enum du_layout)r->layout,r->scan,r->mods)==r->cp);
        assert(ciuki_input_dead((int)r->layout,r->scan,r->mods)==(int)r->dead);
        const struct ciuki_layout_info *info=ciuki_keymap_info(r->layout);
        assert(info && ciuki_keymap_layout(info->code)==(int)r->layout);
        assert(ciuki_keymap_hkl(info->hkl)==(int)r->layout);
        if (r->dead) {
            unsigned pending=0,out[2];
            assert(!ciuki_input_compose_layout((int)r->layout,&pending,r->cp,1,out));
            assert(pending==r->cp);
            assert(ciuki_input_compose_layout((int)r->layout,&pending,' ',0,out)==1 && out[0]==r->cp && !pending);
            pending=r->cp;
            assert(ciuki_input_compose_layout((int)r->layout,&pending,'1',0,out)==2 && out[0]==r->cp && out[1]=='1');
        }
    }
    for (unsigned k=0;k<sizeof(source_pairs)/sizeof(source_pairs[0]);k++) {
        const struct layout_pair *r=&source_pairs[k];unsigned pending=r->accent,out[2];
        assert(ciuki_input_compose_layout((int)r->layout,&pending,r->base,0,out)==1);
        assert(out[0]==r->result && !pending);
    }
    assert(!ciuki_keymap_char(-1,30,0) && !ciuki_keymap_char(19,30,0));
    assert(!ciuki_keymap_char(18,0x200,0) && !ciuki_keymap_info(19));
    static struct ciuki_settings a,b,back;
    cfg_defaults(&a);cfg_defaults(&b);
    assert(!cfg_keyboard_add(&a,CFG_KEYS_DE));
    assert(!cfg_keyboard_add(&a,CFG_KEYS_US_INTL));
    assert(cfg_keyboard_add(&a,CFG_KEYS_DE)<0);
    a.keyboard_default=a.keyboard=CFG_KEYS_US_INTL;
    a.layout_switch=CFG_SWITCH_CTRL_SHIFT;a.language_indicator=0;
    assert(cfg_keyboard_next(&a,1)==CFG_KEYS_US && cfg_keyboard_next(&a,-1)==CFG_KEYS_DE);
    assert(!cfg_keyboard_replace(&a,CFG_KEYS_DE,CFG_KEYS_FR));
    assert(cfg_keyboard_replace(&a,CFG_KEYS_FR,CFG_KEYS_US)<0);
    assert(!cfg_keyboard_remove(&a,CFG_KEYS_US) && !cfg_keyboard_remove(&a,CFG_KEYS_IT));
    assert(!cfg_keyboard_remove(&a,CFG_KEYS_FR) && cfg_keyboard_remove(&a,CFG_KEYS_US_INTL)<0);
    b.keyboard=b.keyboard_default=CFG_KEYS_IT;b.layout_switch=CFG_SWITCH_NONE;
    char path[512],temp[512],text[CFG_TEXT_MAX];size_t n;
    for(int user=0;user<2;user++) {
        struct ciuki_settings *s=user ? &b : &a;
        snprintf(path,sizeof(path),"%s/user%d.cfg",argv[1],user);
        snprintf(temp,sizeof(temp),"%s/user%d.new",argv[1],user);
        n=cfg_format(s,text,sizeof(text));assert(n && !cfg_write_at(path,temp,text,n));
        memset(text,0,sizeof(text));assert(!cfg_read_at(path,text,sizeof(text),&n));
        cfg_defaults(&back);assert(!cfg_parse(&back,text,n));
        assert(back.keyboard==s->keyboard && back.keyboard_default==s->keyboard_default);
        assert(back.keyboard_mask==s->keyboard_mask && back.layout_switch==s->layout_switch);
        assert(back.language_indicator==s->language_indicator);assert(!unlink(path));
    }
    assert(a.keyboard_mask==(1<<CFG_KEYS_US_INTL) && b.keyboard_mask==3);
    assert(cfg_input_set(&a,1,CFG_KEYS_US)<0 && cfg_input_set(&a,12,0)<0);
    assert(cfg_input_set(&a,11,3)<0 && !cfg_input_set(&a,11,CFG_SWITCH_NONE));
    cfg_defaults(&back);
    assert(!cfg_parse(&back,"keyboard=it\n",12) && back.keyboard_default==CFG_KEYS_IT);
    const char *invalid="keyboard_mask=0\nkeyboard_default=19\nlayout_switch=3\nlanguage_indicator=2\n";
    assert(cfg_parse(&back,invalid,strlen(invalid))==4);
    puts("PASS fx-layouts: every source cell, dead composition, installed list, independent per-user files and invalid settings");
    fflush(stdout);
    return 0;
}
