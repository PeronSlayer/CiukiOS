/* The kernel's display recovery notices, English and Italian (display.c).
 * fx-chromerec Part 10 (owner decision 2026-12-22): the localized text of
 * every recovery screen lives here. The kernel has no message catalog
 * (docs/design/localization.md: kernel messages are not marked) and a
 * recovery transaction never reads the disk, so the two supported UI
 * languages are compiled in. Latin-1 bytes, never UTF-8: console.c converts
 * them to code page 437 for VGA text cells and draws bytes 160-255 from the
 * Latin-1 glyphs of the console font on a frame. Code page 437 has no
 * capital accented vowels: the Italian text uses only lower-case ones
 * (\xe8 = e grave, CP437 8Ah). Every line is at most 80 columns.
 * Italian wording follows the Windows 98 Italian edition ("Impossibile ...",
 * "Premere ... per ...") and the desktop catalog's "Ripristino dello
 * schermo" (apps/desktop/po/it.po, msgid "Display recovery").
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RECOVERY_TEXT_H
#define CIUKI_RECOVERY_TEXT_H
/* The recovery ladder's VGA text notice, the held DOS session's text step
 * and its frame notice (display.c recovery_text). */
static const char recovery_text_english[]="CiukiOS display recovery\n\n"
    "Graphics could not be restored. Your session is still running.\n"
    "Press F5 to retry graphics. Keyboard input and SSH remain active.\n";
static const char recovery_text_italian[]="CiukiOS - Ripristino dello schermo\n\n"
    "Impossibile ripristinare la grafica. La sessione \xe8 ancora in esecuzione.\n"
    "Premere F5 per riprovare. La tastiera e le connessioni SSH restano attive.\n";
/* fx-sessionr3 H: the orphaned lease's notice, English and Italian together.
 * No session exists behind this screen (its profile is closed), so no
 * language is known; the two supported UI languages fit on one screen. */
static const char recovery_text_orphan[]="CiukiOS display recovery - Ripristino dello schermo\n\n"
    "The session has ended and graphics could not be restored.\n"
    "Restart the computer with its power or reset button.\n\n"
    "La sessione \xe8 terminata e non \xe8 stato possibile ripristinare la grafica.\n"
    "Riavviare il computer con il pulsante di accensione o di reset.\n";
#endif
