/* SPDX-License-Identifier: MIT
 * Host adapter: expected export of the retained, validated T-boot report.
 * Match bundle.c's line_out/feed framing, including 4096-byte continuations.
 * No guest output is used to generate the expected result.
 */
#include "bundle.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    static struct hr_identity identity;
    static char line[4096], out[4 * sizeof(line) + 64];
    struct hr_scrub_counts counts = {0};
    struct hr_scrub_state state = {0};
    size_t used = 0;
    int continuation = 0, c;
    if (argc != 3 || hr_identity_add(&identity, HR_ID_USER, argv[1]) ||
        hr_identity_add(&identity, HR_ID_COMPUTER, argv[2])) return 1;
    while ((c = getchar()) != EOF) {
        /* feed() flushes a full piece only when more input precedes LF. */
        if (c != '\n' && used == sizeof(line)) {
            size_t written = 0;
            if (hr_scrub_piece(&identity, &state, continuation, line, used,
                               out, sizeof(out), &written, &counts) ||
                fwrite(out, 1, written, stdout) != written || putchar('\n') == EOF) return 1;
            used = 0; continuation = 1;
        }
        if (c == '\n') {
            size_t written = 0, n = used;
            if (n && line[n - 1] == '\r') n--;
            if (hr_scrub_piece(&identity, &state, continuation, line, n,
                               out, sizeof(out), &written, &counts) ||
                fwrite(out, 1, written, stdout) != written || putchar('\n') == EOF) return 1;
            used = 0; continuation = 0;
        } else line[used++] = (char)c;
    }
    if (used) {
        size_t written = 0;
        if (hr_scrub_piece(&identity, &state, continuation, line, used,
                           out, sizeof(out), &written, &counts) ||
            fwrite(out, 1, written, stdout) != written || putchar('\n') == EOF) return 1;
    }
    return ferror(stdin) || fflush(stdout) == EOF;
}
