/* fx-dosc: a user's desktop DOS Box (no Games title) keeps its C: in the
 * production journal, namespace DOS_SAVE_DESKTOP under PROFILE(uid), as a
 * Windows 98 MS-DOS Prompt writes the disk. A second window while the first
 * holds the journal keeps a transient overlay named outside the G0K* pattern;
 * kernel-internal VMs never open it; a read-only system volume leaves C:
 * read-only; a long-used C: (an index page per 1024-sector range, 1 MiB)
 * still passes the creation resident bound. Journal format, persistence
 * across reopen, isolation and archives: dos/persistent_saves_test.c.
 * Included by dosvm_test.c after dosvm_identity_test.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
static void test_desktop_c(void)
{
    empty();
    memset(fake_proc, 0, sizeof(fake_proc));
    for (unsigned i = 0; i < 3; i++) { fake_proc[i].pid = 10 + i; fake_proc[i].state = PROC_LIVE; }
    fake_identity(1, true, true);
    struct dos_identity standard; CHECK(!dos_identity_capture(&standard, &fake_proc[1]));
    /* A desktop window's configuration (dosvm_client.c CREATE): unified
     * base, no title, the window's default commitment. */
    struct dosvm_config config = {.base = "C:\\SYSTEM\\DOS\\UNIFIED.IMG", .kernel = CIUKI_DOSVM_UNIFIED,
                                  .disable_file_bridge = true, .identity = &standard};
    static const char dir[] = "C:\\Windows\\Profiles\\u000003e9\\Settings\\DOS\\";
    static const char store[] = "C:\\Windows\\Profiles\\u000003e9\\Settings\\DOS\\G0K2";
    uint8_t sector[512], got[512];
    unsigned opens = desktop_opens, deleted = deletes, kept = desktop_kept;

    /* A fresh journal holds more than the transient index's 1024 sectors. */
    desktop_store = DESKTOP_FRESH; desktop_spread = 0;
    struct dosvm *v = 0;
    CHECK(!dosvm_create(&config, &v) && v->persistent && v->overlay_open && !v->overlay_created);
    CHECK(desktop_opens == opens + 1 && !strcmp(v->overlay_path, desktop_path) &&
          !strncmp(v->overlay_path, store, sizeof(store) - 1) && strlen(v->overlay_path) == sizeof(store) - 1 + 64 + 4);
    CHECK(v->save.quota == DOS_SAVE_DESKTOP_QUOTA && !v->save.rows && v->save.sealed);
    v->started=true; v->save_lazy_next=g_ticks+DOSVM_SAVE_INTERVAL_MS;
    uint32_t initial_frontier=v->save.committed;
    for (uint32_t i = 0; i < DOSVM_OVERLAY_SECTORS + 64; i++) {
        memset(sector, (int)(i * 7 + 1), sizeof(sector));
        CHECK(!dosvm_disk_write(v, 4096 + i, sector));
    }
    CHECK(v->save.rows == DOSVM_OVERLAY_SECTORS + 64 && v->sector_count == v->save.rows && !v->save.full);
    CHECK(v->save.committed==initial_frontier && v->save.pending==DOSVM_OVERLAY_SECTORS+64);
    unsigned notified=lazy_notifications;
    g_ticks=v->save_lazy_next-1; dosvm_tick(); dosvm_client_poll();
    CHECK(lazy_notifications==notified && v->save.committed==initial_frontier);
    g_ticks++; dosvm_tick(); dosvm_tick();
    CHECK(lazy_notifications==notified+1 && v->save.committed==initial_frontier);
    v->fullscreen_parked=true; dosvm_client_poll(); v->fullscreen_parked=false;
    CHECK(!v->save.pending && !v->save.sealed &&
          v->save.committed==initial_frontier+(DOSVM_OVERLAY_SECTORS+64)*1024u+512u);
    uint32_t lazy_frontier=v->save.committed;
    g_ticks=v->save_lazy_next; dosvm_tick(); dosvm_client_poll();
    CHECK(v->save.committed==lazy_frontier); /* a clean interval costs no marker */
    memset(sector, (int)(DOSVM_OVERLAY_SECTORS * 7 + 1), sizeof(sector));
    CHECK(!dosvm_disk_read(v, 4096 + DOSVM_OVERLAY_SECTORS, got) && !memcmp(got, sector, sizeof(got)));
    struct dosvm_ledger ledger; dosvm_snapshot(&ledger); CHECK(ledger.overlay_rows == v->save.rows);
    destroy(v, false);
    /* An orderly close seals the journal and keeps it: nothing is deleted. */
    CHECK(v->save.sealed && !v->info.data_loss && deletes == deleted && desktop_kept == kept + 1);
    CHECK(desktop_kept_bytes == (long)(v->save.committed) && v->save.committed > (DOSVM_OVERLAY_SECTORS + 64) * 1024u);
    empty();

    /* Second window while the first holds it: transient VM<gen>.COW in the
     * same private directory, never a G0K* name, the old 1024-sector bound. */
    desktop_store = DESKTOP_IN_USE;
    CHECK(!dosvm_create(&config, &v) && !v->persistent && v->overlay_open && v->overlay_created);
    char transient[DOS_IDENTITY_PATH];
    snprintf(transient, sizeof(transient), "%sVM%08x.COW", dir, v->info.key.generation);
    CHECK(desktop_opens == opens + 2 && !strcmp(v->overlay_path, transient) && !strstr(v->overlay_path, "\\G0K"));
    memset(sector, 0x3c, sizeof(sector));
    for (uint32_t i = 0; i < DOSVM_OVERLAY_SECTORS; i++) CHECK(!dosvm_disk_write(v, 8192 + i, sector));
    CHECK(dosvm_disk_write(v, 8192 + DOSVM_OVERLAY_SECTORS, sector) == -ENOSPC);
    destroy(v, false); CHECK(deletes == deleted + 1 && desktop_kept == kept + 1); empty();

    /* A read-only system volume: C: is read-only, no transient file. */
    desktop_store = DESKTOP_READ_ONLY;
    CHECK(!dosvm_create(&config, &v) && v->persistent && !v->overlay_open && !v->overlay_created);
    CHECK(dosvm_disk_write(v, 4096, sector) == -FS_EROFS && !dosvm_disk_read(v, 0, got));
    destroy(v, false); CHECK(deletes == deleted + 1); empty();

    /* A long-used C:: rows in every 1024-sector index range (256 pages,
     * 1 MiB) still fit the window's resident bound at creation. */
    desktop_store = DESKTOP_FRESH; desktop_spread = DOS_SAVE_SECTORS / 1024u;
    CHECK(!dosvm_create(&config, &v) && v->persistent && v->overlay_open);
    CHECK(v->save.index_pages == DOS_SAVE_SECTORS / 1024u && v->save.rows == DOS_SAVE_SECTORS / 1024u);
    CHECK(v->info.resident <= v->info.commitment);
    printf("fx-dosc desktop C: full index %u pages, resident=%u KiB commitment=%u KiB\n",
           v->save.index_pages, v->info.resident >> 10, v->info.commitment >> 10);
    destroy(v, false); CHECK(desktop_kept == kept + 2); empty();
    desktop_spread = 0;

    /* fx-relbeta2: the Games edition's 256 MiB C: in the persistent journal.
     * The space is the disk (the Base 128 MiB keeps DOS_SAVE_SECTORS and its
     * journal bytes); the upper half reads, writes and reads back, and the
     * desktop bound stays one 1 KiB record per sector. Before the fix the
     * journal refused every sector from 128 MiB on with -EINVAL, reads too. */
    managed_test_sectors = 524288u; bundled_bytes = 524288u * 512u;
    desktop_store = DESKTOP_FRESH;
    CHECK(!dosvm_create(&config, &v) && v->persistent && v->overlay_open && v->disk_sectors == 524288u);
    CHECK(v->save.sectors == 524288u && v->save.quota == 524288u * 1024u);
    v->started = true; v->save_lazy_next = g_ticks + DOSVM_SAVE_INTERVAL_MS;
    for (uint32_t lba = DOS_SAVE_SECTORS; lba < 524288u; lba += 524288u - DOS_SAVE_SECTORS - 1u) {
        memset(sector, (int)(lba % 251u), sizeof(sector));
        CHECK(!dosvm_disk_read(v, lba, got));
        CHECK(!dosvm_disk_write(v, lba, sector) && !dosvm_disk_read(v, lba, got) && !memcmp(got, sector, sizeof(got)));
    }
    CHECK(dosvm_disk_read(v, 524288u, got) == -EINVAL && dosvm_disk_write(v, 524288u, sector) == -EINVAL);
    CHECK(v->save.rows == 2);
    destroy(v, false); CHECK(v->save.sealed && !v->info.data_loss && desktop_kept == kept + 3); empty();
    managed_test_sectors = DOSVM_SECTORS; bundled_bytes = DOSVM_SECTORS * 512u;

    /* A kernel-internal VM (no user caller) never opens the desktop journal. */
    config.identity = 0;
    CHECK(!dosvm_create(&config, &v) && v->identity.system && !v->persistent && v->overlay_created);
    CHECK(desktop_opens == opens + 5); /* + the fx-relbeta2 256 MiB window */
    snprintf(transient, sizeof(transient), "C:\\SYSTEM\\DOS\\VM%08x.COW", v->info.key.generation);
    CHECK(!strcmp(v->overlay_path, transient));
    destroy(v, false); empty();

    /* RO attributes, refused authorization and policy retry exhaustion are
     * not namespace-sharing conflicts: refuse creation, no transient C:. */
    config.identity = &standard;
    deleted = deletes; kept = desktop_kept;
    for (unsigned failure = DESKTOP_RO_JOURNAL; failure <= DESKTOP_BUSY; failure++) {
        desktop_store = failure;
        int error = failure == DESKTOP_BUSY ? -FS_EBUSY : -FS_EACCES;
        CHECK(dosvm_create(&config, &v) == error && !v);
        CHECK(deletes == deleted && desktop_kept == kept);
        CHECK(strstr(last_refusal_log, "stage=disk") && strstr(last_refusal_log, "step=desktop-c"));
        empty();
    }
    puts("PASS desktop C: read-only journal/refused subject/EBUSY propagate without transient fallback");
    desktop_store = DESKTOP_IN_USE;
    dos_identity_release(&standard); CHECK(fake_subject[1].refs == 0);
    memset(fake_proc, 0, sizeof(fake_proc));
    puts("PASS fx-dosc desktop C:: own journal in PROFILE\\Settings\\DOS (namespace 0, 256 MiB), >1024 sectors, sealed and kept at close; second window transient VM<gen>.COW; read-only volume; full index within the resident bound; internal VMs transient");
}
