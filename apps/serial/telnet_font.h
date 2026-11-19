/* SPDX-License-Identifier: MIT
 * Telnet terminal font (NW-10, fx-gap61): Windows 98 Telnet's Terminal >
 * Preferences > Fonts... offers the fixed-pitch fonts (ChooseFont with
 * CF_FIXEDPITCHONLY) and the text colour; the terminal cell follows the face.
 * The built-in Inconsolata 12-pixel bitmap (9 points) is the default face;
 * installed TrueType faces whose OS/2 PANOSE proportion is "monospaced"
 * (bProportion 9) or whose 'i' and 'W' advances are equal are offered too. */
#ifndef CIUKI_TELNET_FONT_H
#define CIUKI_TELNET_FONT_H
#include "../libdeskui/deskui.h"
#define TELNET_FONT_FACES 32
#define TELNET_FONT_DEFAULT "Inconsolata"           /* l10n-ignore: font family name */
#define TELNET_FONT_DEFAULT_POINTS 9
#define TELNET_FONT_MIN_POINTS 6
#define TELNET_FONT_MAX_POINTS 20
struct ciuki_font_face;
struct telnet_face { char family[64], path[260]; unsigned style; };
struct telnet_font {
    struct telnet_face faces[TELNET_FONT_FACES]; unsigned count;
    struct ciuki_font_face *active;                 /* NULL: the built-in bitmap face */
    unsigned em, ascent;                            /* 26.6 em; whole-pixel ascent */
    int cell_w, cell_h;
};
void telnet_font_init(struct telnet_font *);
/* Adds the fixed-pitch TrueType faces of a directory (bounded); returns how many were added. */
unsigned telnet_font_scan(struct telnet_font *, const char *directory);
/* The family list for the Font dialog: the built-in face first. */
unsigned telnet_font_families(const struct telnet_font *, const char **out, unsigned cap);
int telnet_font_supported(const struct telnet_font *, const char *family, unsigned style);
/* Selects a face: 0, or -EINVAL (size/style), -ENOENT (no such face) with the old face kept. */
int telnet_font_apply(struct telnet_font *, const char *family, unsigned points, unsigned style);
void telnet_font_close(struct telnet_font *);
/* Draws one terminal byte (Latin-1) in a cell whose top-left corner is x, y. */
void telnet_font_draw(const struct telnet_font *, struct du_canvas *, int x, int y, unsigned char ch, uint32_t ink);
#endif
