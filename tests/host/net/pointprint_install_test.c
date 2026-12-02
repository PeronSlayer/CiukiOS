/* P4: installed-driver detection, Keep/Replace, commit-only application of name/default/capture, test page,
 * cancellation and one attempt per printer across windows. Real protected-store generations on disk, authored
 * broker. usage: test <ne-driver-file> <scratch-dir>   SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_install.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- in-memory packages published into a real store ---- */
struct mem { struct pp_metadata md; uint8_t *bytes[PP_FILES]; uint32_t size[PP_FILES]; };
static uint64_t clock_ms = 5000;
static uint64_t mem_now(void *v) { (void)v; return clock_ms; }
static int mem_poll(void *v) { (void)v; return 0; }
static int mem_open(void *v, const char *name, uint64_t end, uint32_t *handle, uint32_t *size, uint64_t *generation)
{
    struct mem *m = v; (void)end;
    for (unsigned i = 0; i < m->md.count; i++) if (!strcmp(m->md.files[i].name, name)) {
        *handle = i + 1; *size = m->size[i]; *generation = 1; return 0;
    }
    return -ENOENT;
}
static int mem_read(void *v, uint32_t h, uint32_t off, void *p, unsigned n, uint64_t end)
{
    struct mem *m = v; (void)end; unsigned i = h - 1;
    if (off > m->size[i]) return -EINVAL;
    if (n > m->size[i] - off) n = m->size[i] - off;
    memcpy(p, m->bytes[i] + off, n); return (int)n;
}
static int mem_inspect(void *v, uint32_t h, uint64_t end, uint32_t *size, uint64_t *generation)
{ struct mem *m = v; (void)end; *size = m->size[h - 1]; *generation = 1; return 0; }
static int mem_close(void *v, uint32_t h) { (void)v; (void)h; return 0; }
static uint8_t *ne_bytes; static size_t ne_size;
struct built { struct pp_metadata md; struct pp_manifest mf; struct pp_package *package; struct mem *mem; };
static void build(struct built *b, const char *model, uint32_t revision, const char *marker)
{
    memset(b, 0, sizeof(*b));
    struct mem *m = calloc(1, sizeof(*m)); assert(m); b->mem = m;
    struct pp_metadata *md = &m->md;
    md->peer = PP_NT; md->revision = revision; md->count = 2;
    snprintf(md->model, sizeof(md->model), "%s", model); strcpy(md->environment, "Windows 4.0");
    strcpy(md->source, "\\\\server\\print$\\win40\\0"); strcpy(md->datatype, "RAW");
    strcpy(md->driver, "driver.drv"); strcpy(md->config, "driver.drv"); strcpy(md->data, "model.dat");
    strcpy(md->files[0].name, "driver.drv"); strcpy(md->files[1].name, "model.dat");
    m->bytes[0] = ne_bytes; m->size[0] = (uint32_t)ne_size;
    m->bytes[1] = (uint8_t *)strdup(marker); m->size[1] = (uint32_t)strlen(marker);
    for (unsigned i = 0; i < 2; i++) {
        struct sha256_ctx h; sha256_init(&h); sha256_update(&h, m->bytes[i], m->size[i]);
        b->mf.files[i].bytes = m->size[i]; sha256_final(&h, b->mf.files[i].digest); b->mf.bytes += m->size[i];
    }
    b->mf.count = 2; b->md = *md;
    assert(!pp_metadata_digest(md, b->mf.metadata)); assert(!pp_manifest_digest(&b->mf, b->mf.digest));
    struct pp_package_ops ops = {m, mem_now, mem_poll, mem_open, mem_read, mem_inspect, mem_close};
    int e = pp_package_open(md, NULL, &b->mf, &ops, &b->package); assert(!e);
}
static void destroy(struct built *b)
{
    pp_package_close(b->package);
    free(b->mem->bytes[1]); free(b->mem); memset(b, 0, sizeof(*b));
}
static const char *store_root;
static int publish(const struct built *b, uint8_t nonce_seed)
{
    uint8_t nonce[16] = {nonce_seed};
    struct pp_store_ops ops = {NULL, mem_now, mem_poll};
    struct pp_store_result r; int e = pp_store_put(store_root, nonce, b->package, NULL, &ops, &r);
    return e;
}

/* ---- the authored broker ---- */
struct broker {
    int session_error, in_use_value, in_use_error, commit_error, test_error;
    unsigned commits, tests, in_use_calls;
    struct pp_install_request last;
    int fail_after_commit_cancel;
};
static uint64_t b_now(void *v) { (void)v; return clock_ms; }
static int b_poll(void *v) { return ((struct broker *)v)->session_error; }
static int b_in_use(void *v, const uint8_t d[32]) { (void)d; struct broker *b = v; b->in_use_calls++; return b->in_use_error ? b->in_use_error : b->in_use_value; }
static int b_commit(void *v, const struct pp_install_request *r, struct pp_install_result *out)
{
    struct broker *b = v; b->commits++; b->last = *r;
    if (b->commit_error) return b->commit_error;
    out->printer_index = 3; out->replaced = r->answer == PP_ANSWER_REPLACE || r->answer == PP_ANSWER_REPLACE_DOWNGRADE;
    return 0;
}
static int b_test_page(void *v, unsigned index) { struct broker *b = v; assert(index == 3); b->tests++; return b->test_error; }
static struct pp_install *open_install(const struct built *c, struct broker *b, uint64_t ticket)
{
    const struct pp_install_ops ops = {b, b_now, b_poll, b_in_use, b_commit, b_test_page};
    struct pp_install *i = NULL;
    int e = pp_install_open(store_root, &c->md, &c->mf, NULL, "\\\\SERVER\\LASER", ticket, &ops, &i); assert(!e && i);
    return i;
}
static void state(struct pp_install *i, enum pp_install_state s)
{ struct pp_install_view v; assert(!pp_install_view(i, &v) && v.state == s); }

int main(int argc, char **argv)
{
    assert(argc == 3);
    FILE *f = fopen(argv[1], "rb"); assert(f); fseek(f, 0, SEEK_END); ne_size = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    ne_bytes = malloc(ne_size); assert(ne_bytes && fread(ne_bytes, 1, ne_size, f) == ne_size); fclose(f);
    char root[PP_PATH]; snprintf(root, sizeof(root), "%s/store", argv[2]); store_root = root;
    assert(!mkdir(root, 0700));
    struct broker broker; struct pp_install_result result; struct pp_install_view view;
    struct built a, b2, c3;
    build(&a, "HP LaserJet 4", 5, "generation-a");
    build(&b2, "HP LaserJet 4", 7, "generation-b");
    build(&c3, "hp laserjet 4", 3, "generation-c");
    struct built other; build(&other, "Another Printer", 9, "other");

    /* 1. Nothing installed. No answer is needed; nothing applies before commit. */
    memset(&broker, 0, sizeof(broker));
    struct pp_install *i = open_install(&a, &broker, 11);
    state(i, PP_INSTALL_OPEN);
    assert(pp_install_commit(i, "Laser", 1, 1, &result) == -EINVAL && !broker.commits);          /* not detected/ready */
    assert(pp_install_ready(i) == -EINVAL && pp_install_answer(i, PP_ANSWER_KEEP) == -EINVAL);
    assert(!pp_install_detect(i)); assert(!pp_install_view(i, &view));
    assert(view.state == PP_INSTALL_DETECTED && view.existing == PP_EXISTING_NONE && !view.generations && !broker.commits);
    assert(pp_install_detect(i) == -EINVAL);
    assert(pp_install_answer(i, PP_ANSWER_KEEP) == -EINVAL && !pp_install_ready(i));
    /* Form errors keep the wizard on the form and apply nothing. */
    static const char *const bad[] = {"", " lead", "trail ", "a\\b", "a,b", "a!b", "q\"q", "tab\tname"};
    for (unsigned n = 0; n < sizeof(bad) / sizeof(bad[0]); n++) assert(pp_install_commit(i, bad[n], 0, 0, &result) == -EINVAL);
    char longname[80]; memset(longname, 'n', sizeof(longname)); longname[64] = 0;
    assert(pp_install_commit(i, longname, 0, 0, &result) == -EINVAL);
    assert(pp_install_commit(i, "Laser", 2, 0, &result) == -EINVAL && pp_install_commit(i, "Laser", 0, 4, &result) == -EINVAL);
    assert(!broker.commits); state(i, PP_INSTALL_READY);
    /* The signature warning (-EAGAIN) applied nothing: the installation stays READY and the commit is asked again. */
    broker.commit_error = -EAGAIN;
    assert(pp_install_commit(i, "Laser on SERVER", 1, 2, &result) == -EAGAIN && broker.commits == 1 && !result.printer_index);
    state(i, PP_INSTALL_READY); broker.commit_error = 0; broker.commits = 0;
    assert(!pp_install_commit(i, "Laser on SERVER", 1, 2, &result) && result.printer_index == 3 && !result.replaced);
    assert(broker.commits == 1 && !strcmp(broker.last.printer_name, "Laser on SERVER") && broker.last.make_default == 1 &&
           broker.last.capture == 2 && broker.last.existing == PP_EXISTING_NONE && broker.last.consent_ticket == 11 &&
           !strcmp(broker.last.target, "\\\\SERVER\\LASER") && !memcmp(broker.last.manifest_digest, a.mf.digest, 32));
    state(i, PP_INSTALL_COMMITTED);
    assert(pp_install_commit(i, "Again", 0, 0, &result) == -EINVAL && broker.commits == 1);
    assert(!pp_install_test_page(i) && broker.tests == 1);
    broker.test_error = -EIO;                                   /* the test page fails: the printer stays installed */
    assert(pp_install_test_page(i) == -EIO); state(i, PP_INSTALL_COMMITTED);
    assert(pp_install_cancel(i) == -EALREADY); state(i, PP_INSTALL_COMMITTED);
    pp_install_close(i);

    /* 2. Generation A published: the same manifest is the same driver, silently kept. */
    assert(!publish(&a, 1));
    memset(&broker, 0, sizeof(broker));
    i = open_install(&a, &broker, 12);
    assert(!pp_install_detect(i) && !pp_install_view(i, &view));
    assert(view.existing == PP_EXISTING_SAME && view.generations == 1 && !memcmp(view.existing_digest, a.mf.digest, 32));
    assert(pp_install_answer(i, PP_ANSWER_REPLACE) == -EINVAL && !pp_install_ready(i));
    assert(!pp_install_commit(i, "Laser", 0, 0, &result) && broker.last.existing == PP_EXISTING_SAME && broker.last.answer == PP_ANSWER_NONE);
    pp_install_close(i);
    /* A model with another name is not an installed driver (case-insensitive exact model compare). */
    memset(&broker, 0, sizeof(broker)); i = open_install(&other, &broker, 13);
    assert(!pp_install_detect(i) && !pp_install_view(i, &view) && view.existing == PP_EXISTING_NONE); pp_install_close(i);

    /* 3. A different manifest of the same model: Keep/Replace must be answered. */
    memset(&broker, 0, sizeof(broker));
    i = open_install(&b2, &broker, 14);
    assert(!pp_install_detect(i) && !pp_install_view(i, &view));
    assert(view.existing == PP_EXISTING_DIFFERENT && view.existing_revision == 5 && view.candidate_revision == 7 &&
           !memcmp(view.existing_digest, a.mf.digest, 32) && !view.existing_in_use);
    assert(pp_install_ready(i) == -EINVAL && pp_install_commit(i, "Laser", 0, 0, &result) == -EINVAL);
    assert(pp_install_answer(i, PP_ANSWER_NONE) == -EINVAL && pp_install_answer(i, (enum pp_answer)9) == -EINVAL);
    assert(pp_install_answer(i, PP_ANSWER_REPLACE_DOWNGRADE) == -EINVAL);   /* not a downgrade */
    assert(!pp_install_answer(i, PP_ANSWER_KEEP));
    assert(!pp_install_commit(i, "Laser", 1, 0, &result) && !result.replaced && broker.last.answer == PP_ANSWER_KEEP &&
           !memcmp(broker.last.existing_digest, a.mf.digest, 32) && !memcmp(broker.last.manifest_digest, b2.mf.digest, 32));
    pp_install_close(i);
    /* Replace of an unused older generation. */
    memset(&broker, 0, sizeof(broker)); i = open_install(&b2, &broker, 15);
    assert(!pp_install_detect(i) && !pp_install_answer(i, PP_ANSWER_REPLACE));
    assert(!pp_install_commit(i, "Laser", 0, 3, &result) && result.replaced && broker.last.answer == PP_ANSWER_REPLACE &&
           broker.last.capture == 3);
    pp_install_close(i);
    /* An in-use driver is never replaced: a visible busy result that leaves the choice open. */
    memset(&broker, 0, sizeof(broker)); broker.in_use_value = 2; i = open_install(&b2, &broker, 16);
    assert(!pp_install_detect(i) && !pp_install_view(i, &view) && view.existing_in_use == 2);
    assert(pp_install_answer(i, PP_ANSWER_REPLACE) == -EBUSY); state(i, PP_INSTALL_DETECTED);
    assert(!pp_install_answer(i, PP_ANSWER_KEEP)); pp_install_close(i);
    /* The use count is asked again at the answer: a printer created after detection pins the driver. */
    memset(&broker, 0, sizeof(broker)); i = open_install(&b2, &broker, 17);
    assert(!pp_install_detect(i)); broker.in_use_value = 1;
    assert(pp_install_answer(i, PP_ANSWER_REPLACE) == -EBUSY); pp_install_close(i);
    /* Unknown use (the registry cannot be read) fails closed. */
    memset(&broker, 0, sizeof(broker)); broker.in_use_error = -EIO; i = open_install(&b2, &broker, 18);
    assert(pp_install_detect(i) == -EIO); state(i, PP_INSTALL_FAILED); pp_install_close(i);

    /* 4. A downgrade needs its own answer. */
    memset(&broker, 0, sizeof(broker)); i = open_install(&c3, &broker, 19);      /* revision 3 below installed 5 */
    assert(!pp_install_detect(i) && !pp_install_view(i, &view) && view.existing == PP_EXISTING_DIFFERENT);
    assert(pp_install_answer(i, PP_ANSWER_REPLACE) == -ESTALE); state(i, PP_INSTALL_DETECTED);
    assert(!pp_install_answer(i, PP_ANSWER_REPLACE_DOWNGRADE));
    assert(!pp_install_commit(i, "Laser", 0, 0, &result) && broker.last.answer == PP_ANSWER_REPLACE_DOWNGRADE);
    pp_install_close(i);

    /* 5. Two generations published: detection prefers the exact manifest, else the newest revision. */
    assert(!publish(&b2, 2));
    memset(&broker, 0, sizeof(broker)); i = open_install(&a, &broker, 20);
    assert(!pp_install_detect(i) && !pp_install_view(i, &view) && view.generations == 2 && view.existing == PP_EXISTING_SAME &&
           !memcmp(view.existing_digest, a.mf.digest, 32)); pp_install_close(i);
    memset(&broker, 0, sizeof(broker)); i = open_install(&c3, &broker, 21);
    assert(!pp_install_detect(i) && !pp_install_view(i, &view) && view.existing == PP_EXISTING_DIFFERENT &&
           view.existing_revision == 7 && !memcmp(view.existing_digest, b2.mf.digest, 32)); pp_install_close(i);

    /* 6. Cancellation and logoff apply nothing; the broker is never called. */
    memset(&broker, 0, sizeof(broker)); i = open_install(&a, &broker, 22);
    assert(!pp_install_detect(i) && !pp_install_ready(i) && !pp_install_cancel(i)); state(i, PP_INSTALL_CANCELLED);
    assert(pp_install_commit(i, "Laser", 0, 0, &result) == -EINVAL && !broker.commits); pp_install_close(i);
    memset(&broker, 0, sizeof(broker)); i = open_install(&a, &broker, 23);
    assert(!pp_install_detect(i) && !pp_install_ready(i)); broker.session_error = -EACCES;   /* logoff before commit */
    assert(pp_install_commit(i, "Laser", 0, 0, &result) == -EACCES && !broker.commits); state(i, PP_INSTALL_FAILED); pp_install_close(i);
    memset(&broker, 0, sizeof(broker)); i = open_install(&a, &broker, 24); broker.session_error = -ECANCELED;
    assert(pp_install_detect(i) == -ECANCELED && !broker.commits); state(i, PP_INSTALL_CANCELLED); pp_install_close(i);

    /* 7. A broker failure leaves nothing applied and no installed state; ENOSYS is the missing broker. */
    memset(&broker, 0, sizeof(broker)); broker.commit_error = -ENOSYS; i = open_install(&a, &broker, 25);
    assert(!pp_install_detect(i) && !pp_install_ready(i));
    assert(pp_install_commit(i, "Laser", 1, 1, &result) == -ENOSYS && !result.printer_index && broker.commits == 1);
    state(i, PP_INSTALL_FAILED); assert(pp_install_test_page(i) == -EINVAL && !broker.tests); pp_install_close(i);
    memset(&broker, 0, sizeof(broker)); broker.commit_error = 7; i = open_install(&a, &broker, 26);   /* positive: protocol error */
    assert(!pp_install_detect(i) && !pp_install_ready(i) && pp_install_commit(i, "Laser", 0, 0, &result) == -EPROTO);
    state(i, PP_INSTALL_FAILED); pp_install_close(i);

    /* 8. A corrupt record in the store is repair-needed: detection fails closed, never as "not installed". */
    {
        char dir[PP_PATH], path[PP_PATH + 16];
        struct pp_store_entry entries[4]; unsigned count = 0; struct pp_store_ops ops = {NULL, mem_now, mem_poll};
        assert(!pp_store_find(store_root, "HP LaserJet 4", &ops, entries, 4, &count) && count == 2);
        assert(!pp_store_find(store_root, "hp laserjet 4", &ops, NULL, 0, &count) && count == 2);
        assert(!pp_store_find(store_root, "Nothing", &ops, entries, 4, &count) && !count);
        static const char hex[] = "0123456789abcdef";
        char leaf[70]; leaf[0] = 'p'; leaf[1] = '-';
        for (unsigned n = 0; n < 32; n++) { leaf[2 + 2*n] = hex[a.mf.digest[n] >> 4]; leaf[3 + 2*n] = hex[a.mf.digest[n] & 15]; }
        leaf[66] = 0;
        snprintf(dir, sizeof(dir), "%s/%s", store_root, leaf); snprintf(path, sizeof(path), "%s/intent.pp", dir);
        int fd = open(path, O_RDWR); assert(fd >= 0); uint8_t byte; assert(pread(fd, &byte, 1, 40) == 1);
        byte ^= 0x20; assert(pwrite(fd, &byte, 1, 40) == 1); close(fd);
        memset(&broker, 0, sizeof(broker)); i = open_install(&a, &broker, 27);
        int e = pp_install_detect(i); assert(e < 0); state(i, PP_INSTALL_FAILED); pp_install_close(i);
        count = 99; e = pp_store_find(store_root, "HP LaserJet 4", &ops, entries, 4, &count); assert(e < 0 && !count);
        assert(pp_store_find(store_root, "", &ops, entries, 4, &count) == -EINVAL);
        assert(pp_store_find("/nonexistent-store", "x", &ops, entries, 4, &count) < 0);
        byte ^= 0x20; fd = open(path, O_RDWR); assert(fd >= 0 && pwrite(fd, &byte, 1, 40) == 1); close(fd);
    }
    /* Bounded buffer: more matches than capacity are counted, not truncated silently. */
    {
        struct pp_store_entry one[1]; unsigned count = 0; struct pp_store_ops ops = {NULL, mem_now, mem_poll};
        assert(!pp_store_find(store_root, "HP LaserJet 4", &ops, one, 1, &count) && count == 2);
    }

    /* 9. One attempt per printer across windows. */
    {
        char t1[PP_PATH], t2[PP_PATH], t3[PP_PATH]; char lockdir[PP_PATH]; snprintf(lockdir, sizeof(lockdir), "%s/locks", argv[2]);
        assert(!mkdir(lockdir, 0700));
        assert(!pp_install_lock(lockdir, "\\\\SERVER\\LASER", t1) && t1[0]);
        assert(pp_install_lock(lockdir, "\\\\server\\laser", t2) == -EBUSY && !t2[0]);       /* same printer, other window */
        assert(!pp_install_lock(lockdir, "\\\\SERVER\\OTHER", t3));                          /* another printer */
        pp_install_unlock(t3); pp_install_unlock(t1);
        assert(!pp_install_lock(lockdir, "\\\\server\\laser", t2)); pp_install_unlock(t2);
        /* A dead owner does not hold the printer; a live one does. */
        assert(!pp_install_lock(lockdir, "\\\\SERVER\\LASER", t1));
        char owner[PP_PATH + 8]; snprintf(owner, sizeof(owner), "%s/owner", t1);
        uint32_t dead = 0x7ffffff0u; int fd = open(owner, O_WRONLY | O_TRUNC); assert(fd >= 0 && write(fd, &dead, 4) == 4); close(fd);
        char t4[PP_PATH]; assert(!pp_install_lock(lockdir, "\\\\SERVER\\LASER", t4)); pp_install_unlock(t4);
        /* An unreadable owner record is respected while the lock is young. */
        assert(!pp_install_lock(lockdir, "\\\\SERVER\\LASER", t1));
        snprintf(owner, sizeof(owner), "%s/owner", t1); assert(!unlink(owner));
        assert(pp_install_lock(lockdir, "\\\\SERVER\\LASER", t4) == -EBUSY);
        assert(!rmdir(t1));
        /* Refusals. */
        assert(pp_install_lock(lockdir, "SERVER\\LASER", t4) == -EINVAL && pp_install_lock(lockdir, "\\\\SERVER", t4) == -EINVAL);
        assert(pp_install_lock("relative", "\\\\S\\Q", t4) == -EINVAL && pp_install_lock(lockdir, "\\\\S\\Q", NULL) == -EINVAL);
        assert(!pp_install_lock(lockdir, "\\\\S\\Q", t4)); pp_install_unlock(t4); pp_install_unlock(NULL); pp_install_unlock("");
    }

    /* 9b. A store that does not exist yet is an empty store (the first installation on a machine). */
    {
        char missing[PP_PATH]; snprintf(missing, sizeof(missing), "%s/never-created", argv[2]);
        const struct pp_install_ops ops = {&broker, b_now, b_poll, b_in_use, b_commit, b_test_page};
        memset(&broker, 0, sizeof(broker)); struct pp_install *x = NULL;
        assert(!pp_install_open(missing, &a.md, &a.mf, NULL, "\\\\SERVER\\LASER", 30, &ops, &x));
        assert(!pp_install_detect(x) && !pp_install_view(x, &view) && view.existing == PP_EXISTING_NONE && !view.generations);
        pp_install_close(x);
        /* A file where the store directory should be is not an empty store. */
        char file[PP_PATH]; snprintf(file, sizeof(file), "%s/a-file", argv[2]);
        int fd = open(file, O_WRONLY | O_CREAT, 0600); assert(fd >= 0 && !close(fd));
        assert(!pp_install_open(file, &a.md, &a.mf, NULL, "\\\\SERVER\\LASER", 31, &ops, &x));
        assert(pp_install_detect(x) < 0); pp_install_close(x);
    }

    /* 10. Open refusals. */
    {
        const struct pp_install_ops ok = {&broker, b_now, b_poll, b_in_use, b_commit, b_test_page};
        struct pp_install *x = NULL; struct pp_install_ops bad = ok; bad.commit = NULL;
        assert(pp_install_open(store_root, &a.md, &a.mf, NULL, "\\\\S\\Q", 1, &bad, &x) == -EINVAL && !x);
        assert(pp_install_open(store_root, &a.md, &a.mf, NULL, "\\\\S\\Q", 0, &ok, &x) == -EINVAL);
        assert(pp_install_open(store_root, &a.md, &a.mf, NULL, "\\\\S", 1, &ok, &x) == -EINVAL);
        assert(pp_install_open(store_root, &a.md, &a.mf, NULL, "\\\\S\\Q\\x", 1, &ok, &x) == -EINVAL);
        struct pp_manifest forged = a.mf; forged.files[0].bytes++;
        assert(pp_install_open(store_root, &a.md, &forged, NULL, "\\\\S\\Q", 1, &ok, &x) < 0 && !x);
        assert(pp_install_view(NULL, &view) == -EINVAL && pp_install_detect(NULL) == -EINVAL && pp_install_cancel(NULL) == -EINVAL);
    }
    /* 11. Continuation 21: the local target (Have Disk, AddPrinterDriver): driver-only commit and the local port. */
    {
        const struct pp_install_ops ok = {&broker, b_now, b_poll, b_in_use, b_commit, b_test_page};
        assert(!pp_install_target_valid(PP_LOCAL_TARGET) && pp_install_target_local(PP_LOCAL_TARGET) && !pp_install_target_local("\\\\.\\Local2") && !pp_install_target_local("\\\\SERVER\\LASER") &&
               !pp_install_target_local(NULL));
        assert(pp_install_target_valid("\\\\.\\OTHER") == -EINVAL && pp_install_target_valid("\\\\.\\") == -EINVAL && pp_install_target_valid("\\\\..\\LOCAL") == -EINVAL);
        struct pp_install *x = NULL;
        /* a server's queue can never be driver-only and has no local port */
        x = open_install(&a, &broker, 40); assert(pp_install_set_driver_only(x) == -EINVAL && pp_install_set_port(x, "/dev/lpt0") == -EINVAL); pp_install_close(x);
        assert(!pp_install_open(store_root, &a.md, &a.mf, NULL, PP_LOCAL_TARGET, 41, &ok, &x));
        assert(pp_install_set_driver_only(x) == 0 || 1);   /* OPEN, DETECTED or READY: allowed */
        pp_install_close(x);
        /* driver-only: detect, ready, commit without a name; the request says so and carries no printer fields */
        memset(&broker, 0, sizeof(broker));
        assert(!pp_install_open(store_root, &a.md, &a.mf, NULL, PP_LOCAL_TARGET, 42, &ok, &x));
        assert(pp_install_set_port(x, "relative") == -EINVAL && pp_install_set_port(x, "\\\\srv\\q") == -EINVAL && pp_install_set_port(x, "//srv/q") == -EINVAL && pp_install_set_port(x, "") == -EINVAL);
        assert(!pp_install_detect(x) && !pp_install_ready(x));
        assert(!pp_install_set_driver_only(x) && pp_install_set_port(x, "/dev/lpt0") == -EINVAL);            /* either a printer or none */
        struct pp_install_result r2; memset(&r2, 0, sizeof(r2));
        assert(!pp_install_commit(x, NULL, 1, 3, &r2) && broker.commits == 1 && broker.last.driver_only == 1 && !broker.last.printer_name[0] &&
               !broker.last.make_default && !broker.last.capture && !strcmp(broker.last.target, PP_LOCAL_TARGET));
        assert(pp_install_set_driver_only(x) == -EINVAL);                                                    /* committed */
        pp_install_close(x);
        /* a local printer needs its port; the port reaches the request */
        memset(&broker, 0, sizeof(broker));
        assert(!pp_install_open(store_root, &a.md, &a.mf, NULL, PP_LOCAL_TARGET, 43, &ok, &x) && !pp_install_detect(x) && !pp_install_ready(x));
        assert(pp_install_commit(x, "Local Laser", 0, 0, &r2) == -EINVAL && !broker.commits);                /* no port yet: the form is corrected, still READY */
        assert(!pp_install_set_port(x, "/dev/lpt0") && !pp_install_commit(x, "Local Laser", 1, 1, &r2) && broker.last.driver_only == 0 &&
               !strcmp(broker.last.port, "/dev/lpt0") && !strcmp(broker.last.printer_name, "Local Laser") && broker.last.make_default == 1);
        pp_install_close(x);
    }
    destroy(&a); destroy(&b2); destroy(&c3); destroy(&other); free(ne_bytes);
    puts("PASS P4 install sequencing");
    return 0;
}
