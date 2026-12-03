/* Strong launch seam for the production desktop launcher harness only.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/shell_link.h"
int customize_launch_result=15;
struct desk_launch_record customize_launched;
/* fx-doslongpath round 2: the MS-DOS folder length the launcher reports for a
 * refused launch (win32_launch.c desk_w32_dos_folder_over). */
int customize_dos_folder;
#ifndef DESK_BROWSER_BROKER_TEST
int ciuki_win32_shell_launch(const struct desk_launch_record *record)
{ customize_launched=*record;return customize_launch_result; }
int desk_w32_dos_folder_over(const struct desk_launch_record *record,char *out,size_t cap)
{ (void)record;if(cap)out[0]=0;return customize_dos_folder; }
/* Ordinary launcher tests model a registered optional broker. The dedicated
 * browser replay instead links win32_native.c and its real start result. */
struct desktop;
int desk_w32_start(struct desktop *d) { (void)d;return 0; }
#endif
