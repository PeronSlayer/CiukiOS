/* SPDX-License-Identifier: MIT
 * fx-bc-st2: ST-14 ACCOUNT/OWNER capture barrier and offline import, through
 * the production account service and store with the fault-injecting fakes. */
#include "fake.h"
#include "wire.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int create(struct acct_service *s, const char *name)
{
    struct acct_request q; struct acct_response r;
    fake_request(&q, ACCT_CREATE, s->db.generation, 0, name, "password1"); q.flags = ACCT_ENABLED; q.groups = ACCT_STANDARD;
    return fake_run(s, 1, &q, &r);
}
static void first_password(struct acct_service *s)
{
    struct acct_request q; struct acct_response r;
    fake_request(&q, ACCT_PASSWORD, s->db.generation, 1000, NULL, "newpass12");
    assert(!fake_run(s, 1, &q, &r));
}
static int find(const struct acct_db *d, const char *name)
{
    for (unsigned i = 0; i < d->count; ++i) if (!strcmp(d->records[i].name, name)) return (int)i;
    return -1;
}
static void broker(struct fake *f, struct acct_service *s, struct acct_subject *b)
{
    f->peers[5].subject.uid = 0; f->peers[5].subject.role = ACCT_ROLE_REGISTRY;
    f->peers[5].subject.group_count = 1; f->peers[5].subject.groups[0] = 544;
    assert(!s->store.kernel.retain_peer(s->store.kernel.ctx, 5, b));
}

static void barrier_case(void)
{
    struct fake f; fake_init(&f); struct acct_service s; fake_boot(&f, &s); first_password(&s);
    assert(!create(&s, "Bob"));
    struct acct_subject b, user; broker(&f, &s, &b);
    assert(!s.store.kernel.retain_peer(s.store.kernel.ctx, 1, &user));
    struct acct_recovery_capture c;
    /* An administrator's desktop is not the recovery broker. */
    assert(acct_recovery_freeze(&s, &user, &c) == -EPERM && !c.account && !c.barrier);
    f.owner_generation = f.owner_generation ? f.owner_generation : 1;
    assert(!acct_recovery_freeze(&s, &b, &c));
    assert(c.barrier && c.account_generation == s.db.generation && c.owner_generation == f.owner_generation);
    assert(c.volume == 1234 && !memcmp(c.sid, s.db.sid, 12));
    struct acct_db decoded; assert(!acct_decode(&decoded, 0, c.account, c.account_bytes));
    assert(decoded.generation == s.db.generation && decoded.count == s.db.count && find(&decoded, "Bob") >= 0);
    struct acct_recovery_owner o; assert(!acct_recovery_owner_decode(c.owner, c.owner_bytes, &o));
    assert(o.count == 4 && o.uid[3] == 1001 && !strcmp(o.root[3], "/Windows/Profiles/u000003e9"));
    assert(o.owner_generation == c.owner_generation && o.account_generation == c.account_generation);
    for (size_t i = 0; i < c.owner_bytes; ++i) {     /* every corrupted header/record byte */
        c.owner[i] ^= 0x80; struct acct_recovery_owner x;
        int e = acct_recovery_owner_decode(c.owner, c.owner_bytes, &x);
        assert(e == -EINVAL);
        c.owner[i] ^= 0x80;
    }
    assert(acct_recovery_owner_decode(c.owner, c.owner_bytes - 1, &o) == -EINVAL);
    /* The barrier: no account change while REGISTRY/FILES are captured. */
    assert(!acct_recovery_held(&s, &c));
    struct acct_recovery_capture second; assert(acct_recovery_freeze(&s, &b, &second) == -EBUSY && !second.account);
    uint64_t before = s.db.generation;
    assert(create(&s, "Carol") == -EAGAIN && s.db.generation == before);
    assert(!acct_recovery_thaw(&s, &c) && !s.recovery_barrier);
    acct_recovery_release(&s, &c);
    assert(!create(&s, "Carol") && s.db.generation > before);
    /* A generation change while held is incoherent: thaw reports EAGAIN and
     * opens the barrier; the broker retries the whole capture. */
    assert(!acct_recovery_freeze(&s, &b, &c));
    ++f.owner_generation;
    assert(acct_recovery_thaw(&s, &c) == -EAGAIN && !s.recovery_barrier);
    acct_recovery_release(&s, &c);
    /* Unfinished owner batch evidence refuses a capture. */
    fake_put(&f, "accounts.local", "x", 1);
    assert(acct_recovery_freeze(&s, &b, &c) == -EAGAIN && !c.account && !s.recovery_barrier);
    assert(!s.store.io.remove(s.store.io.ctx, "accounts.local"));
    /* A dead broker cannot freeze; release after revocation still frees. */
    assert(!acct_recovery_freeze(&s, &b, &c));
    f.peers[5].alive = 0;
    acct_recovery_release(&s, &c);
    assert(!s.recovery_barrier && !c.account);
    assert(acct_recovery_freeze(&s, &b, &c) == -ESRCH);
    s.store.kernel.release_peer(s.store.kernel.ctx, &b); s.store.kernel.release_peer(s.store.kernel.ctx, &user);
    acct_service_close(&s); fake_destroy(&f);
    puts("PASS account recovery barrier: broker-only freeze, coherent ACCOUNT/OWNER copies, management EAGAIN while held, incoherent thaw retried, unfinished intent refused");
}

/* fx-layout R3-6: layout 1 names the folders after the logins. */
static void import_case(int layout)
{
    struct fake f; fake_init(&f); f.layout = layout; struct acct_service s; fake_boot(&f, &s); first_password(&s);
    assert(!create(&s, "Bob") && !create(&s, "Carol"));
    struct acct_subject b; broker(&f, &s, &b);
    if (!f.owner_generation) f.owner_generation = 1;
    struct acct_recovery_capture c; assert(!acct_recovery_freeze(&s, &b, &c));
    assert(!acct_recovery_thaw(&s, &c));
    uint8_t *saved = malloc(c.account_bytes); assert(saved); memcpy(saved, c.account, c.account_bytes);
    size_t saved_bytes = c.account_bytes;
    acct_recovery_release(&s, &c);
    /* After the backup: Bob changes password, Carol is deleted, Dave appears. */
    struct acct_request q; struct acct_response r;
    fake_request(&q, ACCT_PASSWORD, s.db.generation, 1001, NULL, "newpassword1"); assert(!fake_run(&s, 1, &q, &r));
    fake_request(&q, ACCT_DELETE, s.db.generation, 1002, NULL, NULL); assert(!fake_run(&s, 1, &q, &r));
    assert(!create(&s, "Dave"));
    struct acct_db current = s.db, next; struct acct_recovery_map map[ACCT_MAX]; unsigned count = 0;
    assert(!acct_store_load_watermarks(&s.store, current.sid));
    uint64_t high = s.store.high_generation; uint32_t high_uid = s.store.high_uid;
    /* A damaged ACCOUNT stream is refused before any reservation. */
    saved[100] ^= 1; assert(acct_recovery_plan(&s.store, &current, saved, saved_bytes, &next, map, &count) && !count);
    saved[100] ^= 1;
    /* fx-sfix-r7 (review P1): uids name accounts only inside one
     * installation; another installation's stream (another SID) is refused
     * before any reservation, never matched uid by uid. */
    struct acct_db foreign = current; foreign.sid[1] ^= 0x5a5au;
    assert(acct_recovery_plan(&s.store, &foreign, saved, saved_bytes, &next, map, &count) == -EXDEV && !count);
    assert(acct_recovery_import(&s.store, &foreign, saved, saved_bytes, &next, map, &count) == -EXDEV && !count);
    assert(!acct_recovery_import(&s.store, &current, saved, saved_bytes, &next, map, &count));
    /* G comes from the destination watermark, not from the archive. */
    assert(next.generation == high + 1 && next.next_uid > high_uid && !memcmp(next.sid, current.sid, 12));
    int bob = find(&next, "Bob"), carol = find(&next, "Carol"), cur_bob = find(&current, "Bob");
    assert(bob >= 0 && carol >= 0 && find(&next, "Dave") < 0);
    /* No older password comes back for a live account. */
    assert(acct_verify(&next.records[bob], "newpassword1") && !acct_verify(&next.records[bob], "password1"));
    assert(!memcmp(next.records[bob].verifier, current.records[cur_bob].verifier, 32));
    /* Carol's uid 1002 is retired: she returns with a fresh uid and root. */
    assert(next.records[carol].uid >= high_uid && next.records[carol].uid != 1002);
    assert(acct_verify(&next.records[carol], "password1"));
    unsigned mapped = 0;
    for (unsigned i = 0; i < count; ++i) if (map[i].source_uid == 1002) {
        /* Layout 1: her retired folder stays reserved, so the returning
         * account takes the approved uid suffix. */
        char root[64]; snprintf(root, 64, layout ? "/CiukiOS/Users/Carol-%08x" : "/Windows/Profiles/u%08x", next.records[carol].uid);
        assert(map[i].uid == next.records[carol].uid && !strcmp(map[i].root, root)); ++mapped;
    }
    assert(mapped == 1 && count == 5);
    /* Every planned root is the root OWNER committed (the profile restore
     * moves files there), and kept accounts keep theirs. */
    for (unsigned i = 0; i < count; ++i) {
        unsigned j = 0; while (j < f.profile_count && (f.profiles[j].uid != map[i].uid)) ++j;
        assert(j < f.profile_count && f.profiles[j].action != ACCT_OWNER_RETIRE && !strcmp(f.profiles[j].root, map[i].root));
    }
    if (layout) for (unsigned i = 0; i < count; ++i) if (map[i].source_uid == 1001) assert(!strcmp(map[i].root, "/CiukiOS/Users/Bob"));
    /* The store is coherent after the batch: the service restarts on it and
     * the watermarks never went down. */
    acct_service_close(&s);
    struct acct_store store = fake_store(&f); assert(!acct_service_open(&s, &store, 1));
    assert(s.db.generation == next.generation && find(&s.db, "Dave") < 0 && find(&s.db, "Carol") >= 0);
    assert(s.store.high_generation >= next.generation && s.store.high_uid >= next.next_uid);
    /* The same archive again (a retried restore) reserves another G. */
    current = s.db;
    assert(!acct_recovery_import(&s.store, &current, saved, saved_bytes, &next, map, &count));
    assert(next.generation == current.generation + 1);
    free(saved);
    s.store.kernel.release_peer(s.store.kernel.ctx, &b);
    acct_service_close(&s); fake_destroy(&f);
    printf("PASS account recovery import (layout %d): another installation's SID refused, destination G/uid watermarks, live credentials kept, retired uid remapped with its profile root, deleted-after-backup accounts retired, restart coherent\n", layout);
}

/* The kernel-routed wire (ACCOUNTS ops 10..13) as the registry broker sends it. */
static int wire(struct acct_service *s, int endpoint, unsigned op, uint32_t part, uint32_t offset, uint32_t length,
                uint64_t token, struct acct_response *r)
{
    uint8_t body[32] = {0}; w32(body, 1); w32(body + 4, part); w32(body + 8, offset); w32(body + 12, length); w64(body + 16, token);
    int e = acct_submit_body(s, endpoint, 2, op, body, sizeof(body), s->db.generation, 0, r);
    if (!e) { assert(acct_work(s, r) == 1); e = r->error; }
    if (!e) { uint8_t reply[300]; size_t n = 0; assert(!acct_reply_body(2, op, r, reply, sizeof(reply), &n)); assert(n == r->body_bytes); }
    return e;
}
static void wire_case(void)
{
    struct fake f; fake_init(&f); struct acct_service s; fake_boot(&f, &s); first_password(&s);
    if (!f.owner_generation) f.owner_generation = 1;
    assert(!create(&s, "Bob"));
    f.peers[5].subject.uid = 0; f.peers[5].subject.role = ACCT_ROLE_REGISTRY;
    f.peers[5].subject.group_count = 1; f.peers[5].subject.groups[0] = 544;
    struct acct_response r;
    assert(wire(&s, 1, 10, 0, 0, 0, 0, &r) == -EPERM);              /* an administrator's desktop */
    uint8_t bad[32] = {0}; w32(bad, 1); w32(bad + 4, 1);
    assert(acct_submit_body(&s, 5, 2, 10, bad, 32, s.db.generation, 0, &r) == -EINVAL);
    assert(!wire(&s, 5, 10, 0, 0, 0, 0, &r) && r.body_bytes == 64);
    uint32_t account_bytes = a32(r.body + 4), owner_bytes = a32(r.body + 8); uint64_t token = a64(r.body + 16);
    assert(token && a64(r.body + 24) == s.db.generation && a64(r.body + 32) == f.owner_generation && a64(r.body + 40) == 1234);
    uint8_t account[ACCT_FILE_MAX], owner[ACCT_RECOVERY_OWNER_MAX];
    for (uint32_t at = 0; at < account_bytes;) {
        uint32_t n = account_bytes - at < 256 ? account_bytes - at : 256;
        assert(!wire(&s, 5, 11, 1, at, n, token, &r) && r.body_bytes == n); memcpy(account + at, r.body, n); at += n;
    }
    for (uint32_t at = 0; at < owner_bytes;) {
        uint32_t n = owner_bytes - at < 256 ? owner_bytes - at : 256;
        assert(!wire(&s, 5, 11, 2, at, n, token, &r)); memcpy(owner + at, r.body, n); at += n;
    }
    uint8_t expected[ACCT_FILE_MAX]; size_t en = 0; assert(!acct_encode(&s.db, 0, expected, sizeof(expected), &en));
    assert(en == account_bytes && !memcmp(expected, account, en));
    struct acct_recovery_owner o; assert(!acct_recovery_owner_decode(owner, owner_bytes, &o) && o.count == 4);
    assert(wire(&s, 5, 11, 1, account_bytes - 1, 2, token, &r) == -EINVAL);   /* past the end */
    assert(wire(&s, 5, 12, 0, 0, 0, token + 1, &r) == -EAGAIN);               /* a guessed token */
    assert(!wire(&s, 5, 12, 0, 0, 0, token, &r));
    assert(wire(&s, 1, 12, 0, 0, 0, token, &r) == -EPERM);
    assert(create(&s, "Carol") == -EAGAIN);
    assert(!wire(&s, 5, 13, 0, 0, 0, token, &r) && !s.recovery_barrier && !s.recovery.account);
    assert(!create(&s, "Carol"));
    /* A broker that died with the barrier held: it expires when idle. */
    assert(!wire(&s, 5, 10, 0, 0, 0, 0, &r)); token = a64(r.body + 16);
    assert(create(&s, "Dave") == -EAGAIN);
    f.now += ACCT_RECOVERY_IDLE_MS;
    assert(!create(&s, "Dave") && !s.recovery_barrier && !s.recovery.account);
    assert(wire(&s, 5, 13, 0, 0, 0, token, &r) == -EAGAIN);
    /* A freeze still held when the service closes is wiped by close. */
    assert(!wire(&s, 5, 10, 0, 0, 0, 0, &r));
    acct_service_close(&s); fake_destroy(&f);
    puts("PASS account recovery wire: ACCOUNTS ops 10..13 REGISTRY-only, paged immutable copies equal to accounts.db, token-bound, management waits, idle barrier expires, close wipes");
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    barrier_case();
    import_case(0);
    import_case(1);
    wire_case();
    return 0;
}
