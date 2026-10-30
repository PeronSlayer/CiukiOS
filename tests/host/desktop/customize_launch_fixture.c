/* Strong launch seam for the production desktop launcher harness only.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/shell_link.h"
int customize_launch_result=15;
struct desk_launch_record customize_launched;
int ciuki_win32_shell_launch(const struct desk_launch_record *record)
{ customize_launched=*record;return customize_launch_result; }
