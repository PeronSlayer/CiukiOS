/* fx-kmod K2, lane unbind: Savage's lockup reporter (hangdiag_display_reporter,
 * docs/design/kernel-modules.md KM10.6 step 9, KM10.7.1 row "hangdiag
 * hd.display") is registered with the register lease at the production
 * start and withdrawn by the provider's own settled stop, so an unbinding
 * module never relies only on the display class's clear; a stop that fails
 * keeps it (the binding stays QUARANTINED, the module loaded). The
 * production s3savage/owner.c through the savage2d_test.c harness. That
 * file renames and restores `main` itself (for fbdev_test.c), so this test
 * runs from a constructor and exits before the harness's own main.
 * Build: scripts/test/host_kmod_tests.sh (lane k2-unbind, as
 * tests/host/test_savage_owner.py). SPDX-License-Identifier: GPL-2.0-only */
#include "savage2d_test.c"

static hd_display_report reporter;
static unsigned reporter_sets, reporter_clears;
void hangdiag_display_reporter(hd_display_report fn)
{
    reporter = fn;
    if (fn) reporter_sets++; else reporter_clears++;
}
static void production_start(void)
{
    boot_fixture_accel(false); g_boot.display.tag = CBI_DISPLAY_TAG;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration == &engine.ops && engine.active && engine.cpu_safe && !engine.quarantined && reg_claim >= 0);
}
__attribute__((constructor)) static void kmod_savage_reporter_main(void)
{
    production_start();
    CHECK(reporter == hang_report && reporter_sets == 1 && !reporter_clears);
    /* The settled stop releases the register lease and withdraws the reporter. */
    CHECK(!acceleration->stop(acceleration->ctx));
    CHECK(reg_claim < 0 && !reporter && reporter_clears == 1);
    finish();
    puts("PASS kmod savage reporter: registered with the register lease at start, withdrawn by the settled stop itself");
    /* A start again registers again (a mode change, a reload). */
    production_start();
    CHECK(reporter == hang_report && reporter_sets == 2);
    /* A stop whose idle proof fails keeps the engine's state and the reporter:
     * the binding stays QUARANTINED and the module loaded, so the pointer still
     * names code that is there. */
    m.dead = true;
    int e = acceleration->stop(acceleration->ctx);
    CHECK(e && reporter == hang_report && reporter_clears == 1);
    m.dead = false;
    puts("PASS kmod savage reporter: a failed stop keeps the reporter (binding quarantined, module loaded)");
    printf("kmod savage reporter: %u failures\n", failures);
    fflush(stdout);
    exit(failures ? 1 : 0);   /* the harness's main (the whole Savage suite) is test_savage_owner.py's */
}
