// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *  libata-core.c - helper library for ATA
 *
 *  Copyright 2003-2004 Red Hat, Inc.  All rights reserved.
 *  Copyright 2003-2004 Jeff Garzik
 */
/* Ciuki adaptation (fx-piixmwdma round 2) of two Linux v6.12 sources:
 *  - drivers/ata/libata-core.c (pinned in third_party/linux-sata):
 *    __ata_dev_quirks[] (lines 3947-4218), the rows whose quirks change PATA
 *    transfer-mode selection or DMA use: ATA_QUIRK_NODMA (lines 3948-3978)
 *    and ATA_QUIRK_IVB (lines 4063-4066); ata_dev_quirks() (lines 4220-4242):
 *    the first matching row wins, its model and optional firmware revision
 *    glob-matched against ata_id_c_string() of IDENTIFY words 27-46 and 23-26
 *    (lines 1108-1119: byte-swapped, trailing spaces removed).
 *  - lib/glob.c glob_match() ("Dual MIT/GPL"), all of it:
 *    https://github.com/torvalds/linux/blob/v6.12/lib/glob.c
 * Every other row is left out; docs/design/peripheral-driver-coverage.md
 * (fx-piixmwdma round 2) lists them and the reason. The users are
 * ata_chipset.c (ata_dev_xfermask's NODMA clause, ata_is_40wire) and
 * ata.c. Original notices in docs/licenses/ata-chipset-NOTICES.txt. */
#include <ciuki/kernel.h>
#include <ciuki/ata.h>
#include "../../shared/ata_identity.h"

/* lib/glob.c glob_match(): shell-style matching of the entire string, like
 * !fnmatch(pat, str, 0); metacharacters ?, *, [ and \, classes complemented
 * by a leading !, an opening bracket without a close matched literally. */
bool ata_glob_match(const char *pat, const char *str)
{
    /*
     * Backtrack to previous * on mismatch and retry starting one
     * character later in the string.  Because * matches all characters
     * (no exception for /), it can be easily proved that there's
     * never a need to backtrack multiple levels.
     */
    const char *back_pat = 0, *back_str = 0;

    /*
     * Loop over each token (character or class) in pat, matching
     * it against the remaining unmatched tail of str.  Return false
     * on mismatch, or true after matching the trailing nul bytes.
     */
    for (;;) {
        unsigned char c = (unsigned char)*str++;
        unsigned char d = (unsigned char)*pat++;

        switch (d) {
        case '?':       /* Wildcard: anything but nul */
            if (c == '\0')
                return false;
            break;
        case '*':       /* Any-length wildcard */
            if (*pat == '\0')   /* Optimize trailing * case */
                return true;
            back_pat = pat;
            back_str = --str;   /* Allow zero-length match */
            break;
        case '[': {     /* Character class */
            if (c == '\0')      /* No possible match */
                return false;
            bool match = false, inverted = (*pat == '!');
            const char *class = pat + inverted;
            unsigned char a = (unsigned char)*class++;

            /*
             * Iterate over each span in the character class.
             * A span is either a single character a, or a
             * range a-b.  The first span may begin with ']'.
             */
            do {
                unsigned char b = a;

                if (a == '\0')  /* Malformed */
                    goto literal;

                if (class[0] == '-' && class[1] != ']') {
                    b = (unsigned char)class[1];

                    if (b == '\0')
                        goto literal;

                    class += 2;
                    /* Any special action if a > b? */
                }
                match |= (a <= c && c <= b);
            } while ((a = (unsigned char)*class++) != ']');

            if (match == inverted)
                goto backtrack;
            pat = class;
            }
            break;
        case '\\':
            d = (unsigned char)*pat++;
            __attribute__((fallthrough));
        default:        /* Literal character */
literal:
            if (c == d) {
                if (d == '\0')
                    return true;
                break;
            }
backtrack:
            if (c == '\0' || !back_pat)
                return false;   /* No point continuing */
            /* Try again from last *, one character later in str. */
            pat = back_pat;
            str = ++back_str;
            break;
        }
    }
}

/* struct ata_dev_quirks_entry: model_num, model_rev (0: any), quirks.
 * The rows keep Linux's order and spelling; tests/host/ata_piix_sources_test.py
 * compares them with the pinned table. */
struct ata_quirk_row { const char *model, *rev; unsigned quirks; };
static const struct ata_quirk_row ata_quirk_rows[] = {
    /* Devices with DMA related problems under Linux */
    { "WDC AC11000H",                    0,          ATA_QUIRK_NODMA },
    { "WDC AC22100H",                    0,          ATA_QUIRK_NODMA },
    { "WDC AC32500H",                    0,          ATA_QUIRK_NODMA },
    { "WDC AC33100H",                    0,          ATA_QUIRK_NODMA },
    { "WDC AC31600H",                    0,          ATA_QUIRK_NODMA },
    { "WDC AC32100H",                    "24.09P07", ATA_QUIRK_NODMA },
    { "WDC AC23200L",                    "21.10N21", ATA_QUIRK_NODMA },
    { "Compaq CRD-8241B",                0,          ATA_QUIRK_NODMA },
    { "CRD-8400B",                       0,          ATA_QUIRK_NODMA },
    { "CRD-848[02]B",                    0,          ATA_QUIRK_NODMA },
    { "CRD-84",                          0,          ATA_QUIRK_NODMA },
    { "SanDisk SDP3B",                   0,          ATA_QUIRK_NODMA },
    { "SanDisk SDP3B-64",                0,          ATA_QUIRK_NODMA },
    { "SANYO CD-ROM CRD",                0,          ATA_QUIRK_NODMA },
    { "HITACHI CDR-8",                   0,          ATA_QUIRK_NODMA },
    { "HITACHI CDR-8[34]35",             0,          ATA_QUIRK_NODMA },
    { "Toshiba CD-ROM XM-6202B",         0,          ATA_QUIRK_NODMA },
    { "TOSHIBA CD-ROM XM-1702BC",        0,          ATA_QUIRK_NODMA },
    { "CD-532E-A",                       0,          ATA_QUIRK_NODMA },
    { "E-IDE CD-ROM CR-840",             0,          ATA_QUIRK_NODMA },
    { "CD-ROM Drive/F5A",                0,          ATA_QUIRK_NODMA },
    { "WPI CDD-820",                     0,          ATA_QUIRK_NODMA },
    { "SAMSUNG CD-ROM SC-148C",          0,          ATA_QUIRK_NODMA },
    { "SAMSUNG CD-ROM SC",               0,          ATA_QUIRK_NODMA },
    { "ATAPI CD-ROM DRIVE 40X MAXIMUM",  0,          ATA_QUIRK_NODMA },
    { "_NEC DV5800A",                    0,          ATA_QUIRK_NODMA },
    { "SAMSUNG CD-ROM SN-124",           "N001",     ATA_QUIRK_NODMA },
    { "Seagate STT20000A",               0,          ATA_QUIRK_NODMA },
    { " 2GB ATA Flash Disk",             "ADMA428M", ATA_QUIRK_NODMA },
    { "VRFDFC22048UCHC-TE*",             0,          ATA_QUIRK_NODMA },
    /* Devices which get the IVB wrong */
    { "QUANTUM FIREBALLlct10 05",        "A03.0900", ATA_QUIRK_IVB },
    /* Maybe we should just add all TSSTcorp devices... */
    { "TSSTcorp CDDVDW SH-S202[HJN]",    "SB0[01]",  ATA_QUIRK_IVB },
};

unsigned ata_id_quirks(const uint8_t id[512])
{
    char model[41], rev[9];
    if (!id) return 0;
    ata_identity_decode(model, id, 27, 40);
    ata_identity_decode(rev, id, 23, 8);
    for (unsigned i = 0; i < ARRAY_SIZE(ata_quirk_rows); i++) {
        const struct ata_quirk_row *q = &ata_quirk_rows[i];
        if (ata_glob_match(q->model, model) && (!q->rev || ata_glob_match(q->rev, rev)))
            return q->quirks;
    }
    return 0;
}
