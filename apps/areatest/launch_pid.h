/* CUI fixtures own their exit record, the Terminal owns their window.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_LAUNCH_PID_H
#define CIUKI_AREATEST_LAUNCH_PID_H
#include <stdint.h>
#include <string.h>
#include <strings.h>
static inline uint32_t at_ui_log_pid(const char *program,const char *argument,uint32_t launched,uint32_t window_pid)
{
    static const char fixtures[]="/System/Win32/Fixtures/";
    return launched && !strcmp(program,"shell-open") && !strncasecmp(argument,fixtures,sizeof(fixtures)-1) ? launched:window_pid;
}
#endif
