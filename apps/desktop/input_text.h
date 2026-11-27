/* SPDX-License-Identifier: MIT
 * Shared scan translation and per-context composition. No external symbols. */
#ifndef CIUKI_INPUT_TEXT_H
#define CIUKI_INPUT_TEXT_H
#include "keymap.h"
#include "layout_tables.h"
/* The desktop's numeric-Alt/Unicode commits have no hardware identity.
 * Firmware hardware events also use source 2, but retain the controller's
 * sequence/generation: their TEXT still belongs to the preceding make. */
static inline int ciuki_input_committed(unsigned source, unsigned sequence, unsigned generation)
{ return source==2 && !sequence && !generation; }
/* Index = scan code 0x00..0x39; 0 = no character. */
static const unsigned short ciuki_us_plain[0x3a] = {
    0, 0, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 0, 0,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 0, 0, 'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\', 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '};
static const unsigned short ciuki_us_shift[0x3a] = {
    0, 0, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 0, 0,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 0, 0, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '};
static const unsigned short ciuki_it_plain[0x3a] = {
    0, 0, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '\'', 0x00ec, 0, 0,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', 0x00e8, '+', 0, 0, 'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', 0x00f2, 0x00e0, '\\', 0, 0x00f9, 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '-', 0, '*', 0, ' '};
static const unsigned short ciuki_it_shift[0x3a] = {
    0, 0, '!', '"', 0x00a3, '$', '%', '&', '/', '(', ')', '=', '?', '^', 0, 0,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', 0x00e9, '*', 0, 0, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', 0x00e7, 0x00b0, '|', 0, 0x00a7, 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', ';', ':', '_', 0, '*', 0, ' '};

static inline unsigned ciuki_input_char(int layout, unsigned code, unsigned mods)
{
    if ((unsigned)layout>=CIUKI_LAYOUT_COUNT) return 0;
    if (layout>=2) return code<0x74 ? ciuki_layout_keys[layout-2][mods&7][code]&0x7fff : 0;
    int shift = (mods & CIUKI_KEYMAP_SHIFT) != 0;
    if (code == 0x56)   /* the ISO key between left Shift and Z */
        return layout == 1 ? (shift ? '>' : '<') : (shift ? '|' : '\\');
    if (code >= 0x3a) return 0;
    if (layout == 1 && (mods & CIUKI_KEYMAP_ALTGR)) {
        switch (code) {
        case 0x12: return 0x20ac;                       /* AltGr+E: euro sign */
        case 0x1a: return shift ? '{' : '[';            /* è */
        case 0x1b: return shift ? '}' : ']';            /* + */
        case 0x27: return '@';                          /* ò */
        case 0x28: return '#';                          /* à */
        case 0x29: return 0x00ac;                       /* \ key: not sign */
        default: return 0;
        }
    }
    if (mods & CIUKI_KEYMAP_ALTGR) return 0;
    unsigned ch = layout == 1 ? (shift ? ciuki_it_shift[code] : ciuki_it_plain[code]) : (shift ? ciuki_us_shift[code] : ciuki_us_plain[code]);
    if (mods & CIUKI_KEYMAP_CAPS) {
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        else if (ch >= 'A' && ch <= 'Z') ch += 32;
    }
    return ch;
}

static inline int ciuki_input_dead(int layout, unsigned code, unsigned mods)
{
    if (layout==1) return code==0x0d && (mods&CIUKI_KEYMAP_SHIFT) && !(mods&CIUKI_KEYMAP_ALTGR);
    return layout>=2 && layout<CIUKI_LAYOUT_COUNT && code<0x74 &&
        (ciuki_layout_keys[layout-2][mods&7][code]&CIUKI_LAYOUT_DEAD)!=0;
}

/* A pending accent is local to the caller and the current layout. */
static inline unsigned ciuki_input_compose_layout(int layout, unsigned *pending,
    unsigned ch, int dead, unsigned out[2])
{
    unsigned accent=*pending;
    if (!ch) return 0;
    *pending=0;
    if (accent) {
        if (ch==' ' || ch==accent) {out[0]=accent;return 1;}
        if (layout==1) {
            static const unsigned base[]={'a','e','i','o','u','A','E','I','O','U'};
            static const unsigned result[]={0xe2,0xea,0xee,0xf4,0xfb,0xc2,0xca,0xce,0xd4,0xdb};
            for (unsigned k=0;k<10;k++) if (ch==base[k]) {out[0]=result[k];return 1;}
        }
        for (unsigned k=0;k<sizeof(ciuki_layout_compositions)/sizeof(ciuki_layout_compositions[0]);k++) {
            const struct ciuki_layout_composition *c=&ciuki_layout_compositions[k];
            if (c->layout==(unsigned)layout && c->accent==accent && c->base==ch) {out[0]=c->result;return 1;}
        }
        out[0]=accent;
        if (dead) {*pending=ch;return 1;}
        out[1]=ch;return 2;
    }
    if (dead) {*pending=ch;return 0;}
    out[0]=ch;return 1;
}

/* fx-bksp: the characters of the keys whose character is a control
 * character in every layout, without Ctrl (the base and Shift columns of
 * the layout's virtual-key table, US kbdus.c aVkToWch*: VK_BACK '\b',
 * VK_TAB '\t', VK_RETURN '\r', VK_ESCAPE 0x1b, VK_CANCEL (Ctrl+Break)
 * 0x03). `code` is the public set-1 code (E0 keys | 0x100). Returns the
 * character, or -2 when the key is not one of them (the layout decides).
 * Ctrl chords go through ciuki_input_ctrl_vk. */
static inline int ciuki_input_control_key(unsigned code)
{
    switch (code) {
    case 0x0e: return 0x08;                        /* Backspace */
    case 0x0f: return 0x09;                        /* Tab */
    case 0x1c: case 0x11c: return 0x0d;            /* Enter, keypad Enter */
    case 0x01: return 0x1b;                        /* Esc */
    case 0x146: return 0x03;                       /* Ctrl+Break (VK_CANCEL) */
    default: return -2;
    }
}
/* fx-bksp round 2: the character of a Ctrl chord without Alt, from the
 * key's virtual key (in the active layout) and Shift, as Wine 10.0
 * win32u/input.c kbd_tables_vkey_to_wchar makes it: VK_A..VK_Z give
 * 0x01..0x1a with or without Shift; any other key takes the US table
 * (kbdus.c) after its virtual key is known, modification 2 (Ctrl) or 3
 * (Shift+Ctrl). Modification 2 exists in the three- and four-column rows:
 * VK_OEM_4 0x1b, VK_OEM_6 0x1d, VK_OEM_5 and VK_OEM_102 0x1c, VK_BACK
 * 0x7f, VK_ESCAPE 0x1b, VK_RETURN '\n', VK_SPACE ' ', VK_CANCEL 0x03
 * ('2', '6' and VK_OEM_MINUS are WCH_NONE there); modification 3 only in
 * the four-column rows: '2' 0x00, '6' 0x1e, VK_OEM_MINUS 0x1f. So the
 * Italian ù key (VK_OEM_5) gives 0x1c and the Italian \ key (VK_OEM_2)
 * none. Returns the character or -1 for none. */
static inline int ciuki_input_ctrl_vk(unsigned vk, int shift)
{
    if (vk >= 'A' && vk <= 'Z') return (int)(vk - 'A' + 1);
    if (shift) {
        switch (vk) {
        case '2': return 0x00;
        case '6': return 0x1e;
        case 0xbd: return 0x1f;                    /* VK_OEM_MINUS */
        default: return -1;
        }
    }
    switch (vk) {
    case 0xdb: return 0x1b;                        /* VK_OEM_4 */
    case 0xdd: return 0x1d;                        /* VK_OEM_6 */
    case 0xdc: case 0xe2: return 0x1c;             /* VK_OEM_5, VK_OEM_102 */
    case 0x08: return 0x7f;                        /* VK_BACK */
    case 0x1b: return 0x1b;                        /* VK_ESCAPE */
    case 0x0d: return 0x0a;                        /* VK_RETURN */
    case 0x20: return 0x20;                        /* VK_SPACE */
    case 0x03: return 0x03;                        /* VK_CANCEL */
    default: return -1;
    }
}

static inline unsigned ciuki_input_utf8(unsigned cp, char out[5])
{
    if(cp<128){out[0]=(char)cp;out[1]=0;return 1;}
    if(cp<2048){out[0]=(char)(0xc0|(cp>>6));out[1]=(char)(0x80|(cp&63));out[2]=0;return 2;}
    if(cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff)) {out[0]=0;return 0;}
    if(cp>=0x10000) {out[0]=(char)(0xf0|(cp>>18));out[1]=(char)(0x80|((cp>>12)&63));out[2]=(char)(0x80|((cp>>6)&63));out[3]=(char)(0x80|(cp&63));out[4]=0;return 4;}
    out[0]=(char)(0xe0|(cp>>12));out[1]=(char)(0x80|((cp>>6)&63));out[2]=(char)(0x80|(cp&63));out[3]=0;return 3;
}
#endif
