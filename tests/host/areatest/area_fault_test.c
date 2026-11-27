/* Route only a live self-test's claimed fault into its scratch transaction.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/desktop.h"
#include <ciuki/w32_diagnostics.h>
#include <ciuki/w32_core.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include "../../../apps/desktop/area_fault.h"
#include "../../../apps/areatest/launch_pid.h"
int desk_window_slot(const struct desktop *d,uint32_t window)
{return d->clients[1].window_id==window ? 1:-1;}
int main(void)
{
    assert(at_ui_log_pid("shell-open","/System/Win32/Fixtures/rtfm-console.exe",42,99)==42);
    assert(at_ui_log_pid("shell-open","/system/win32/fixtures/rtfm-console.exe",42,99)==42);
    assert(at_ui_log_pid("files","/System/Win32/Fixtures/rtfm-console.exe",42,99)==99);
    assert(at_ui_log_pid("shell-open","/other/program.exe",42,99)==99);
    assert(at_ui_log_pid("shell-open","/System/Win32/FixturesOther/program.exe",42,99)==99);
    static struct desktop d;
    struct ciuki_w32_fault fault={.kind=W32_REPORT_CRASH,.pid=42};strcpy(fault.exe,"rtfm-fault.exe");
    assert(!desk_area_fault(&d,&fault));
    d.areatest_scope.owner_pid=7;d.areatest_scope.owner_slot=0;
    d.clients[0].pid=7;d.clients[0].selftest=1;d.clients[1].pid=42;d.clients[1].window_id=55;d.clients[1].window=1;
    d.areatest_scope.count=1;d.areatest_scope.windows[0]=55;
    assert(desk_area_fault(&d,&fault));
    d.clients[0].selftest=0;assert(!desk_area_fault(&d,&fault));d.clients[0].selftest=1;
    d.clients[0].pid=8;assert(!desk_area_fault(&d,&fault));d.clients[0].pid=7;
    d.areatest_scope.windows[0]=56;assert(!desk_area_fault(&d,&fault));d.areatest_scope.windows[0]=55;
    fault.pid=43;assert(!desk_area_fault(&d,&fault));fault.pid=42;
    strcpy(fault.exe,"other.exe");assert(!desk_area_fault(&d,&fault));strcpy(fault.exe,"rtfm-fault.exe");
    fault.kind=W32_REPORT_NATIVE_FAULT;assert(!desk_area_fault(&d,&fault));
    puts("PASS fault sink authority and unrelated-crash preservation");
}
