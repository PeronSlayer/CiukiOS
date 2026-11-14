/* fx-ota ssh: log text hygiene and scp record names. No SDK dependency:
 * tests/host/sshd compiles this file on the host. SPDX-License-Identifier: MIT */

#include "text_utf8.h"
#include <string.h>

/* A remote command line is logged verbatim; a newline or escape sequence
 * inside it could forge a second record or drive the operator's terminal, so
 * every byte below 0x20 and from 0x7f to 0x9f (DEL and the C1 controls, which
 * a terminal in an 8-bit mode reads as CSI and friends) becomes '.' before the
 * line reaches the kernel log or SSH.LOG. Recognise printable UTF-8 scalars
 * first: their continuation bytes are not standalone C1 controls. */
void ciuki_ssh_sanitize(char *text)
{
    if (!text) return;
    size_t left=strlen(text);
    while(left) {
        int span=ssh_text_span((const unsigned char *)text,left);
        if(span>0) { text+=span;left-=(size_t)span;continue; }
        unsigned char c = (unsigned char)*text;
        if (c < 0x20 || (c >= 0x7f && c <= 0x9f) ||
            (c==0xc2 && left>1 && (unsigned char)text[1]>=0x80 && (unsigned char)text[1]<0xa0)) *text = '.';
        text++;left--;
    }
}

/* The name of an scp C or D record (Dropbear's sink refuses only '/', "."
 * and ".."). The CiukiOS kernel's path parser also treats '\' as a separator
 * and "X:" as a drive (src/kernel/fs/path.c), so `C0644 4 ..\..\System\VMM.ELF`
 * would leave the target folder: such names, and control bytes, are refused
 * here as well. The kernel's file policy under the administrator credential
 * stays the boundary; this keeps transfers inside the requested folder. */
int ciuki_scp_name_allowed(const char *name)
{
    if (!name || !*name) return 0;
    if ((name[0] == '.' && !name[1]) || (name[0] == '.' && name[1] == '.' && !name[2])) return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':' || *p < 0x20 || *p == 0x7f) return 0;
    return 1;
}
