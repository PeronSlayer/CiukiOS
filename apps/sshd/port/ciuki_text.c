/* fx-ota ssh: log text hygiene. A remote command line is logged verbatim;
 * a newline or escape sequence inside it could forge a second record or
 * drive the operator's terminal, so every byte below 0x20 and 0x7f becomes
 * '.' before the line reaches the kernel log or SSH.LOG. No SDK dependency:
 * tests/host/sshd compiles this file on the host. SPDX-License-Identifier: MIT */
void ciuki_ssh_sanitize(char *text)
{
    if (!text) return;
    for (; *text; text++) {
        unsigned char c = (unsigned char)*text;
        if (c < 0x20 || c == 0x7f) *text = '.';
    }
}
