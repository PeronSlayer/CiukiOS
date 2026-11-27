/* fx-b2acc: keys typed while a DOS Box boots its DOS reach the prompt.
 * acc-t23 run 97a28eb9 (acc-uninstall-dos): the runner typed "MD C:\GAME"
 * 1.6 guest seconds after the VM's creation; the FreeDOS kernel was inside
 * the two-second F5/F8 check of its CONFIG.SYS processing (kernel 2043
 * config.c: SkipLine calls GetBiosKey(SkipConfigSeconds), which asks INT 16h
 * 01h and fetches a waiting key with INT 16h 00h; SkipLine keeps it only
 * when it is F5 or F8), the M was fetched and dropped and COMMAND.COM ran
 * "D C:\GAME" ([dosvm] ifs-fail name=D.COM). A Windows 98 MS-DOS Prompt
 * starts at COMMAND.COM, so nothing typed while its window opens is lost.
 * Production: dosvm_boot, the 8042 and its type-ahead (dosvm_kbd.c), the ROM
 * INT 9 translation, the BIOS buffer and the DOSREADY record. Modeled: the
 * kernel's boot key check, at its two BIOS calls. No guest code runs.
 * FX_B2ACC_BASELINE builds the same checks against the code before the fix
 * (they fail: the check takes the M).
 * SPDX-License-Identifier: GPL-2.0-only */
static void typeahead_int9(struct dosvm *v)
{
    for (unsigned spin = 0; v->kbd.count && spin < 4096; spin++) CHECK(!dosvm_kbd_bios(v));   /* the ROM INT 9, one byte each */
    CHECK(!v->kbd.count && !dosvm_keyboard_refresh(v));
}
/* GetBiosKey(timeout >= 0): 1 and the key when one waited (it is fetched). */
static unsigned typeahead_boot_key(struct dosvm *v, uint16_t *key)
{
    typeahead_int9(v);
    if (!v->key_count) return 0;                                   /* INT 16h 01h: ZF set */
    *key = v->keyboard[v->key_head];                               /* INT 16h 00h */
    uint16_t head = (uint16_t)(0x1E + ((v->key_head + 1u) % 16u) * 2u);
    CHECK(!dosvm_write(v, 0x41A, &head, 2) && !dosvm_keyboard_refresh(v));
    return 1;
}
static void typeahead_type(struct dosvm *v, const char *letters)
{
    /* Upper-case letters as the acceptance runner types them: Shift down, letter, Shift up. */
    static const struct { char c; uint8_t scan; } map[] = {{'M',0x32},{'D',0x20},{'C',0x2E},{'G',0x22},{'A',0x1E},{'E',0x12}};
    for (; *letters; letters++) for (unsigned i = 0; i < ARRAY_SIZE(map); i++) if (map[i].c == *letters) {
        CHECK(dosvm_kbd_event(v, 0x2A, 1) && dosvm_kbd_event(v, map[i].scan, 1) &&
              dosvm_kbd_event(v, map[i].scan, 0) && dosvm_kbd_event(v, 0x2A, 0));
    }
}
static void test_typeahead(void)
{
    uint16_t key = 0;
    /* 1: typed during the boot key check, then DOS reports ready. */
    struct dosvm *v = create(); CHECK(!dosvm_boot(v) && v->info.state == DOSVM_BOOTING && !v->info.dos_ready);
    typeahead_type(v, "MD");
    unsigned taken = typeahead_boot_key(v, &key);
    if (taken) fprintf(stderr, "fx-b2acc type-ahead: the boot key check took %04x (the typed M)\n", key);
    CHECK(!taken);                                                 /* before the fix: 1, key 324d */
#ifndef FX_B2ACC_BASELINE
    CHECK(v->kbd.ahead_count == 8 && v->kbd.ahead_events == 8 && !v->kbd.ahead_open && !v->kbd.stats.drops);
#endif
    g_ticks += 1500; line(v, "DOSREADY 05.00 free=8000 C\r"); CHECK(v->info.dos_ready);
#ifndef FX_B2ACC_BASELINE
    {   /* loaded at that moment, every byte once and in order */
        static const uint8_t bytes[] = {0x2A,0x32,0xB2,0xAA,0x2A,0x20,0xA0,0xAA};
        CHECK(v->kbd.ahead_open && !v->kbd.ahead_count && v->kbd.count == sizeof(bytes));
        for (unsigned i = 0; i < sizeof(bytes); i++) CHECK(v->kbd.bytes[(v->kbd.head + i) % DOSVM_KBD_BYTES] == bytes[i]);
    }
#endif
    typeahead_int9(v);
    CHECK(v->key_count == 2 && v->keyboard[v->key_head] == 0x324D && v->keyboard[(v->key_head + 1) % 16] == 0x2044);   /* "MD" at the prompt */
    /* Ready: later keys are not held. */
    CHECK(dosvm_kbd_event(v, 0x1E, 1) && v->kbd.count == 1 && dosvm_kbd_event(v, 0x1E, 0) && v->kbd.count == 2);
    destroy(v, true); empty();
#ifndef FX_B2ACC_BASELINE
    /* 2: the kernel's own boot keys answer as before: F8 with nothing waiting is not held. */
    v = create(); CHECK(!dosvm_boot(v));
    CHECK(dosvm_kbd_event(v, 0x42, 1) && v->kbd.count == 1 && !v->kbd.ahead_count);
    CHECK(typeahead_boot_key(v, &key) == 1 && key == 0x4200);
    CHECK(dosvm_kbd_event(v, 0x42, 0));
    /* A letter waits; F5 typed after it keeps its place behind it. */
    typeahead_type(v, "A"); CHECK(dosvm_kbd_event(v, 0x3F, 1) && dosvm_kbd_event(v, 0x3F, 0));
    CHECK(v->kbd.ahead_count == 6 && !typeahead_boot_key(v, &key));
    /* 3: something blocks for keyboard input before DOSREADY (a question
     * the boot asks: idle_wait_since opens the type-ahead): the keys typed
     * so far are its answer, in order. */
    dosvm_kbd_ahead_open(v);
    CHECK(v->kbd.ahead_open && !v->kbd.ahead_count && !v->info.dos_ready);
    typeahead_int9(v);
    CHECK(v->key_count == 2 && v->keyboard[v->key_head] == 0x1E41 && v->keyboard[(v->key_head + 1) % 16] == 0x3F00);
    destroy(v, true); empty();
    /* 4: more than the queue holds. Half of it is kept for breaks, so every
     * make that waits can be released: all 254 keys go down (127 ordinary,
     * then 127 extended), 128 makes wait, the rest are refused and counted,
     * and the 128 releases all fit. Order kept at DOSREADY. */
    v = create(); CHECK(!dosvm_boot(v));
    static uint16_t down[DOSVM_KBD_AHEAD]; unsigned accepted = 0, refused = 0;
    for (unsigned code = 1; code < 0x180; code++) {
        if (!(code & 127) || (code & 0x80)) continue;
        if (dosvm_kbd_event(v, code, 1)) down[accepted++] = (uint16_t)code; else refused++;
    }
    CHECK(accepted == DOSVM_KBD_AHEAD / 2 && refused == 254 - DOSVM_KBD_AHEAD / 2 && down[0] == 1 && down[127] == 0x101);
    for (unsigned i = 0; i < accepted; i++) CHECK(dosvm_kbd_event(v, down[i], 0));
    CHECK(v->kbd.ahead_count == DOSVM_KBD_AHEAD && v->kbd.ahead_dropped == refused && v->kbd.stats.drops == refused && !v->kbd.count);
    line(v, "DOSREADY 05.00 free=8000 C\r");
    CHECK(v->info.dos_ready && !v->kbd.ahead_count && v->kbd.count == 2 * (127 + 2));
    for (unsigned i = 0; i < 127; i++) {
        CHECK(v->kbd.bytes[(v->kbd.head + i) % DOSVM_KBD_BYTES] == i + 1);
        CHECK(v->kbd.bytes[(v->kbd.head + 129 + i) % DOSVM_KBD_BYTES] == (0x80 | (i + 1)));
    }
    CHECK(v->kbd.bytes[(v->kbd.head + 127) % DOSVM_KBD_BYTES] == 0xE0 && v->kbd.bytes[(v->kbd.head + 128) % DOSVM_KBD_BYTES] == 0x01 &&
          v->kbd.bytes[(v->kbd.head + 256) % DOSVM_KBD_BYTES] == 0xE0 && v->kbd.bytes[(v->kbd.head + 257) % DOSVM_KBD_BYTES] == 0x81);
    destroy(v, true); empty();
    /* 5: a VM that does not boot a DOS (created ready by its owner) never waits. */
    v = dpmi_vm(false);
    CHECK(v->kbd.ahead_open && dosvm_kbd_event(v, 0x1E, 1) && v->kbd.count == 1 && !v->kbd.ahead_count);
    destroy(v, true); empty();
#endif
    puts("fx-b2acc DOS Box type-ahead: keys typed while DOS boots wait for DOSREADY or the first keyboard wait, F5/F8 pass, order and breaks kept, bounded PASS");
}
