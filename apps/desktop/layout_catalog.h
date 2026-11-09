/* SPDX-License-Identifier: MIT
 * Append-only internal layout catalog; Microsoft KLIDs, opaque USER HKLs. */
#ifndef CIUKI_LAYOUT_CATALOG_H
#define CIUKI_LAYOUT_CATALOG_H
#define CIUKI_LAYOUT_COUNT 19
#define CIUKI_LAYOUT_ALL ((1u << CIUKI_LAYOUT_COUNT) - 1u)
#define CIUKI_LAYOUTS(X) \
    X(US, "us", "English (United States)", "EN", 0x00000409u, 0x04090409u) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(IT, "it", "Italian", "IT", 0x00000410u, 0x04100410u) \
    X(GB, "gb", "United Kingdom", "EN", 0x00000809u, 0x08090809u) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(DE, "de", "German", "DE", 0x00000407u, 0x04070407u) \
    X(FR, "fr", "French", "FR", 0x0000040cu, 0x040c040cu) \
    X(ES, "es", "Spanish", "ES", 0x0000040au, 0x040a040au) \
    X(PT, "pt", "Portuguese", "PT", 0x00000816u, 0x08160816u) \
    X(CH_DE, "ch-de", "Swiss German", "DE", 0x00000807u, 0x08070807u) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(CH_FR, "ch-fr", "Swiss French", "FR", 0x0000100cu, 0x100c100cu) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(BE, "be", "Belgian French", "FR", 0x0000080cu, 0x080c080cu) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(NL, "nl", "Dutch", "NL", 0x00000413u, 0x04130413u) \
    X(SE, "se", "Swedish", "SV", 0x0000041du, 0x041d041du) \
    X(NO, "no", "Norwegian", "NO", 0x00000414u, 0x04140414u) \
    X(DK, "dk", "Danish", "DA", 0x00000406u, 0x04060406u) \
    X(FI, "fi", "Finnish", "FI", 0x0000040bu, 0x040b040bu) \
    X(CA_FR, "ca-fr", "Canadian French", "FR", 0x00001009u, 0x10090c0cu) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(LATAM, "latam", "Latin American", "ES", 0x0000080au, 0x080a080au) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(BR, "br", "Brazilian ABNT", "PT", 0x00000416u, 0x04160416u) /* l10n-ignore: shared data, msgid in l10n_shared.inc */ \
    X(US_INTL, "us-intl", "United States-International", "EN", 0x00020409u, 0xf0010409u) /* l10n-ignore: shared data, msgid in l10n_shared.inc */
#endif
