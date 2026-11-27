/* SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/input_text.h"
#include "../../../apps/desktop/input_vk.h"
#include "../../../apps/desktop/settings.h"
#include "../../../apps/desktop/settings_io.h"
#include "../../../apps/libdeskui/keymap.h"
#include "../../../apps/logon/keyboard.h"
#include "layout_vectors.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void virtual_keys(void)
{
    /* Pinned layout facts: Wine main_key_vkey_{qwertz,azerty}, plus the
     * existing Italian OEM assignment. These expectations do not come from
     * the production scan/VK table. */
    static const unsigned scans[]={0x0c,0x0d,0x1a,0x1b,0x27,0x28,0x29,0x2b,0x32,0x33,0x34,0x35};
    static const unsigned us[]={0xbd,0xbb,0xdb,0xdd,0xba,0xde,0xc0,0xdc,'M',0xbc,0xbe,0xbf};
    static const unsigned it[]={0xdb,0xdd,0xba,0xbb,0xc0,0xde,0xbf,0xdc,'M',0xbc,0xbe,0xbd};
    static const unsigned azerty[]={0xdb,0xbb,0xdd,0xba,'M',0xc0,0xde,0xdc,0xbc,0xbe,0xbf,0xdf};
    static const unsigned special[][2]={
        {0x146,3},{0x54,0x2c},{0x200,0x13},{0x11c,13},{0x11d,0x11},
        {0x135,0x6f},{0x137,0x2c},{0x138,0x12},{0x147,0x24},{0x148,0x26},
        {0x149,0x21},{0x14b,0x25},{0x14d,0x27},{0x14f,0x23},{0x150,0x28},
        {0x151,0x22},{0x152,0x2d},{0x153,0x2e},{0x15b,0x5b},{0x15c,0x5c},
        {0x15d,0x5d},{0x156,0},{0,0},{0x74,0},{0x56,0xe2},{0x57,0x7a},{0x58,0x7b}
    };
    for (unsigned layout=0;layout<CIUKI_LAYOUT_COUNT;layout++) {
        for (unsigned k=0;k<sizeof(special)/sizeof(special[0]);k++)
            assert(ciuki_input_vk(layout,special[k][0])==special[k][1]);
        if (layout==CIUKI_LAYOUT_US || layout==CIUKI_LAYOUT_GB || layout==CIUKI_LAYOUT_US_INTL ||
            layout==CIUKI_LAYOUT_IT || layout==CIUKI_LAYOUT_FR || layout==CIUKI_LAYOUT_BE) {
            const unsigned *expected=layout==CIUKI_LAYOUT_IT ? it :
                layout==CIUKI_LAYOUT_FR || layout==CIUKI_LAYOUT_BE ? azerty : us;
            for (unsigned k=0;k<sizeof(scans)/sizeof(scans[0]);k++)
                assert(ciuki_input_vk(layout,scans[k])==expected[k]);
        }
    }
    static const unsigned qwertz[]={CIUKI_LAYOUT_DE,CIUKI_LAYOUT_CH_DE,CIUKI_LAYOUT_CH_FR};
    for (unsigned k=0;k<sizeof(qwertz)/sizeof(qwertz[0]);k++) {
        assert(ciuki_input_vk(qwertz[k],0x15)=='Z');
        assert(ciuki_input_vk(qwertz[k],0x2c)=='Y');
    }
    static const unsigned azerty_layouts[]={CIUKI_LAYOUT_FR,CIUKI_LAYOUT_BE};
    for (unsigned k=0;k<sizeof(azerty_layouts)/sizeof(azerty_layouts[0]);k++) {
        unsigned layout=azerty_layouts[k];
        assert(ciuki_input_vk(layout,0x10)=='A' && ciuki_input_vk(layout,0x1e)=='Q');
        assert(ciuki_input_vk(layout,0x11)=='Z' && ciuki_input_vk(layout,0x2c)=='W');
        assert(ciuki_input_vk(layout,0x02)=='1' && ciuki_input_vk(layout,0x0b)=='0');
    }
    assert(ciuki_input_vk(CIUKI_LAYOUT_BR,0x73)==0xc1);
    assert(!ciuki_input_vk(CIUKI_LAYOUT_US,0x73));
    puts("PASS shared layout VKs: QWERTZ, AZERTY, OEM, ABNT, Apps, Break, SysRq and extended keys");
}

int main(int argc,char **argv)
{
    assert(argc==2);
    virtual_keys();
    struct logon_keyboard logon={DU_LAYOUT_US,-1};
    logon_keyboard_line(&logon,"keyboard_default=1\n");
    logon_keyboard_line(&logon,"keyboard=us\n");
    assert(logon_keyboard_layout(&logon)==DU_LAYOUT_IT);
    logon_keyboard_line(&logon,"keyboard_default=invalid\n");
    logon_keyboard_line(&logon,"keyboard_default=99\n");
    logon_keyboard_line(&logon,"keyboard_default= \n");
    assert(logon_keyboard_layout(&logon)==DU_LAYOUT_IT);
    logon=(struct logon_keyboard){DU_LAYOUT_US,-1};
    logon_keyboard_line(&logon," keyboard = it \r\n");
    assert(logon_keyboard_layout(&logon)==DU_LAYOUT_IT);
    logon_keyboard_line(&logon," keyboard_default = 0 \r\n");
    assert(logon_keyboard_layout(&logon)==DU_LAYOUT_US);
    puts("PASS fx-kbdlayout logon: explicit machine default wins in either record order, legacy and invalid input");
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
