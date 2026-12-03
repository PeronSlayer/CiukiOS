/* fx-kmod K2, lane unbind: the display marker worker begins a stub's keyed
 * attempt before the module loads (docs/design/kernel-modules.md KM8, KM11,
 * section 6 "the display BEGIN precedes the load"); the loaded driver's own
 * attempt_begin then BEGINs the same key. Before K2 that second BEGIN read
 * the worker's marker as a retained attempt of an earlier boot (the K1
 * display lane's "changes needed"). display_attempt_adopt offers exactly
 * that key, for one BEGIN, while the marker is still the one this boot
 * began. Production drivers/video/attempt.c on the display_attempt_test.c
 * storage model. Build: scripts/test/host_kmod_tests.sh (lane k2-unbind,
 * -DDISPLAY_ATTEMPT_HOST). SPDX-License-Identifier: GPL-2.0-only */
#define main display_attempt_main
#include "display_attempt_test.c"
#undef main

void display_attempt_host_boot(void);   /* attempt.c, DISPLAY_ATTEMPT_HOST */
static int key_begin(bool *previous)
{ return display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,false,previous,NULL); }
static int key_clear(void)
{ return display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,true,NULL,NULL); }
static void fresh_boot(void) { reset(); display_attempt_host_boot(); }

int main(void)
{
    bool previous;
    /* Without the offer (the code before K2): the driver's BEGIN of the key
     * the worker holds open reads previous=true, a retained attempt. */
    fresh_boot();
    assert(!key_begin(&previous) && !previous && commits==1 && size_of(KEY));
    assert(!key_begin(&previous) && previous);
    puts("PASS kmod attempt adopt: without the offer the driver's own BEGIN of the worker's key reads previous (the K1 defect)");

    /* With the offer: the driver's BEGIN is its own fresh BEGIN; nothing is
     * written; its CLEAR settles the marker; the offer was for one BEGIN. */
    fresh_boot();
    assert(!key_begin(&previous) && !previous && commits==1);
    display_attempt_adopt("s3savage",0x5333,0x8c2e,true);
    unsigned c=commits, w=writes;
    previous=true;
    assert(!key_begin(&previous) && !previous && commits==c && writes==w && size_of(KEY));
    assert(!key_begin(&previous) && previous);   /* one BEGIN only: a second reads the attempt again */
    assert(!key_clear() && !size_of(KEY) && display_attempts_open()==0);
    puts("PASS kmod attempt adopt: the offered key's next BEGIN is the driver's fresh BEGIN (previous=false, nothing written), once");

    /* Another key is never adopted; the offered one still is afterwards. */
    fresh_boot();
    assert(!key_begin(&previous) && !previous);
    display_attempt_adopt("s3savage",0x5333,0x8c2e,true);
    assert(!display_attempt_marker(&storage,"other",0x5333,0x8c2e,NULL,false,&previous,NULL) && !previous);
    assert(!display_attempt_marker(&storage,"other",0x5333,0x8c2e,NULL,false,&previous,NULL) && previous);
    assert(!key_begin(&previous) && !previous);
    assert(!key_clear());
    assert(!display_attempt_marker(&storage,"other",0x5333,0x8c2e,NULL,true,NULL,NULL));
    puts("PASS kmod attempt adopt: another key keeps its retained-attempt behaviour; the offer names one key");

    /* The worker's attempt ended (adopt off), or its CLEAR came first: no offer. */
    fresh_boot();
    assert(!key_begin(&previous) && !previous);
    display_attempt_adopt("s3savage",0x5333,0x8c2e,true);
    display_attempt_adopt("s3savage",0x5333,0x8c2e,false);
    assert(!key_begin(&previous) && previous);
    fresh_boot();
    assert(!key_begin(&previous) && !previous);
    display_attempt_adopt("s3savage",0x5333,0x8c2e,true);
    assert(!key_clear() && !size_of(KEY));
    unsigned before=commits;
    assert(!key_begin(&previous) && !previous && commits==before+1 && size_of(KEY));   /* a real, written BEGIN */
    assert(!key_clear());
    puts("PASS kmod attempt adopt: adopt off or the worker's CLEAR ends the offer; a later BEGIN is written as usual");

    /* A marker left by an earlier boot is never adopted: it is a retained
     * attempt (Automatic Skip Driver), and the offer refuses a key this boot
     * did not begin. */
    fresh_boot();
    assert(!key_begin(&previous) && !previous);
    reboot(); display_attempt_host_boot();      /* the machine restarted with the marker on disk */
    display_attempt_adopt("s3savage",0x5333,0x8c2e,true);
    assert(!key_begin(&previous) && previous);
    puts("PASS kmod attempt adopt: an earlier boot's marker is not adopted (retained, as before)");
    printf("kmod attempt adopt: 0 failures\n");
    return 0;
}
