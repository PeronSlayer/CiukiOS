/* fx-ota ssh: no ioctl() on CiukiOS; the pty emulation (ciuki_pty.c) carries
 * the window size itself. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PORT_SYS_IOCTL_H
#define CIUKI_PORT_SYS_IOCTL_H
struct winsize { unsigned short ws_row, ws_col, ws_xpixel, ws_ypixel; };
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
int ioctl(int fd, unsigned long request, ...);
#endif
