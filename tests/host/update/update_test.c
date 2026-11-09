/* fx-ota: the pure half of the update agent (fs/update_manifest.c) and the
 * BearSSL signature check (fs/update_sign.c) on the host: manifest grammar,
 * path rules, payload offsets, trial settings, and real ECDSA P-256 DER
 * signatures made by openssl (tests/host/test_update_package.py drives it:
 * argv = manifest file, signature file, public point hex, optional package).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static const char good[] =
    "cup=1\nversion=1.0.1 test\ncreated=2026-11-09T00:00:00Z\n"
    "base_image_sha256=unknown\n"
    "base_identity=89abcdef89abcdef89abcdef89abcdef89abcdef89abcdef89abcdef89abcdef\n"
    "target_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
    "file replace 4951488 44ead247f86cba73547fb56ee248efc7982e946a95489ee0073b1d3597396afa /System/VMM.ELF\n"
    "file add 10 0000000000000000000000000000000000000000000000000000000000000001 /WINDOWS/COMMAND/ciuki-update\n"
    "file remove 0 - /Programs/oldtool\n"
    "file replace 318 0000000000000000000000000000000000000000000000000000000000000002 /System/SFC.LST\n";

static void test_manifest(void)
{
    struct update_header h; struct update_entry e;
    CHECK(update_manifest_parse(good, sizeof(good) - 1, &h) == 0);
    CHECK(h.cup == 1 && !strcmp(h.version, "1.0.1 test") && !strcmp(h.base_image, "unknown") && h.base_identity[0] == '8');
    CHECK(h.files == 4 && h.target_identity[63] == 'f');
    CHECK(update_manifest_entry(good, sizeof(good) - 1, &h, 0, &e) == 0 && e.action == UPDATE_REPLACE && e.size == 4951488 &&
          !strcmp(e.path, "/System/VMM.ELF") && e.payload_offset == 0 && e.sha256[0] == 0x44 && e.sha256[31] == 0xfa);
    CHECK(update_manifest_entry(good, sizeof(good) - 1, &h, 1, &e) == 0 && e.action == UPDATE_ADD && e.payload_offset == 4951488);
    CHECK(update_manifest_entry(good, sizeof(good) - 1, &h, 2, &e) == 0 && e.action == UPDATE_REMOVE && e.size == 0 && e.payload_offset == 4951498);
    CHECK(update_manifest_entry(good, sizeof(good) - 1, &h, 3, &e) == 0 && e.payload_offset == 4951498 && !strcmp(e.path, "/System/SFC.LST"));
    CHECK(update_manifest_entry(good, sizeof(good) - 1, &h, 4, &e) == -2);
    CHECK(update_payload_total(good, sizeof(good) - 1, &h) == 4951488 + 10 + 318);
    /* malformed variants */
    const char *bad[] = {
        "cup=2\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\n",
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\n",
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n", /* no files */
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x", /* no final LF */
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 00 /Programs/x\n", /* short hash */
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile remove 5 - /Programs/x\n", /* remove with size */
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\nversion=late\n", /* header after files */
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /System/Update/x\n", /* forbidden */
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /System/../x\n",
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x.cup\n",
        "cup=1\nversion=x\ncreated=y\nbase_image_sha256=zz\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\n",
    };
    /* L3: base_identity=any is no longer accepted */
    const char any_id[] = "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=any\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\n";
    CHECK(update_manifest_parse(any_id, sizeof(any_id) - 1, &h) < 0);
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        int r = update_manifest_parse(bad[i], strlen(bad[i]), &h);
        if (r == 0) fprintf(stderr, "accepted bad manifest %u\n", i);
        CHECK(r < 0);
    }
    /* unknown header keys are tolerated (newer tools), the signature covers them */
    const char extra[] = "cup=1\nversion=x\ncreated=y\nnote=hello\nbase_image_sha256=unknown\nbase_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\ntarget_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\nfile add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\n";
    CHECK(update_manifest_parse(extra, sizeof(extra) - 1, &h) == 0 && h.files == 1);
}
static void test_paths(void)
{
    const char *ok[] = { "/System/VMM.ELF", "/Programs/desktop", "/Windows/System/USER32.DLL", "/System/Win32/a b.dll", "/System/SFC.LST", "/System/BUILD.TXT" };
    const char *no[] = { "System/VMM.ELF", "/System/", "/System//x", "/System/./x", "/System/..", "/System\\x", "/System/Update/PENDING",
                         "/System/Rollback/System/VMM.ELF", "/System/Security/users.dat", "/System/Registry/SYSTEM.DAT", "/System/Settings/trial.cfg",
                         "/Windows/Profiles/Alberto/x", "/Documents/x", "/BOOT.CFG", "/CIUKILDR", "/System/VMM.ELF.cup", "/System/Logs/BOOT.LOG",
                         "/System/Drivers/x", "/System/DOSBOOT.CFG", "/System/a*b", "/System/a:b", "/System/update/x", "/system/rollback",
                         /* M3: the real loader configuration, FAT alias names, trailing dot/space, root-level files */
                         "/System/BOOT.CFG", "/system/boot.cfg", "/System/VMM~1.ELF", "/SYSTEM~1/Update/x", "/Programs/desktop.", "/Programs/desktop ",
                         "/Programs/ desktop", "/Programs/x./y", "/VMM.ELF" };
    for (unsigned i = 0; i < sizeof(ok) / sizeof(*ok); i++) { if (!update_path_allowed(ok[i])) fprintf(stderr, "refused %s\n", ok[i]); CHECK(update_path_allowed(ok[i])); }
    for (unsigned i = 0; i < sizeof(no) / sizeof(*no); i++) { if (update_path_allowed(no[i])) fprintf(stderr, "allowed %s\n", no[i]); CHECK(!update_path_allowed(no[i])); }
    char long_path[200]; memset(long_path, 'a', sizeof(long_path)); long_path[0] = '/'; long_path[199] = 0;
    CHECK(!update_path_allowed(long_path));
}
static void test_trial(void)
{
    struct update_trial t;
    const char cfg[] = "trial=1\nupdate_fallback_boots=3\nupdate_confirm=manual\nfatal_restart_seconds=10\nboot_watchdog_seconds=300\n";
    CHECK(update_trial_parse(cfg, sizeof(cfg) - 1, &t) && t.trial && t.fallback_boots == 3 && t.confirm_manual &&
          t.fatal_restart_seconds == 10 && t.boot_watchdog_seconds == 300);
    /* the lead's decision: netlog keeps netlog.cfg; a foreign key is refused here */
    const char foreign[] = "trial=1\nnetlog_collector=192.168.1.10:514\n";
    CHECK(!update_trial_parse(foreign, sizeof(foreign) - 1, &t));
    const char plain[] = "trial=0\n";
    CHECK(update_trial_parse(plain, sizeof(plain) - 1, &t) && !t.trial && t.fallback_boots == 2 && !t.confirm_manual && !t.fatal_restart_seconds);
    const char comments[] = "# trial configuration\r\n\r\ntrial=1\r\nupdate_confirm=desktop\r\n";
    CHECK(update_trial_parse(comments, sizeof(comments) - 1, &t) && t.trial && !t.confirm_manual);
    const char *bad[] = { "trial=2\n", "trial=1", "update_fallback_boots=0\n", "update_fallback_boots=10\n", "update_confirm=maybe\n",
                          "boot_watchdog_seconds=5\n", "fatal_restart_seconds=99999\n", "nonsense\n", "trial=1\n\x01=x\n" };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) { if (update_trial_parse(bad[i], strlen(bad[i]), &t)) fprintf(stderr, "accepted trial %u\n", i); CHECK(!update_trial_parse(bad[i], strlen(bad[i]), &t)); }
    CHECK(update_trial_parse("", 0, &t) && !t.trial);
    /* fx-ota-rt (img34 QEMU: "[update] trial.cfg invalid error=-22; defaults"):
     * the exact file scripts/ciuki_ssh_setup.py writes with the lead's trial
     * lines (--trial-cfg fatal_restart_seconds=60 boot_watchdog_seconds=300
     * update_confirm=desktop; test_sshd.py checks the script still produces
     * these bytes). The SSH lane's `ssh` key belongs to the shared file. */
    const char ssh_setup[] = "ssh=1\ntrial=1\nfatal_restart_seconds=60\nboot_watchdog_seconds=300\nupdate_confirm=desktop\n";
    CHECK(update_trial_parse(ssh_setup, sizeof(ssh_setup) - 1, &t) && t.trial && !t.confirm_manual &&
          t.fatal_restart_seconds == 60 && t.boot_watchdog_seconds == 300 && t.fallback_boots == 2);
    const char ssh_off[] = "trial=1\r\nssh=0\r\n";
    CHECK(update_trial_parse(ssh_off, sizeof(ssh_off) - 1, &t) && t.trial);
    const char *ssh_bad[] = { "ssh=2\n", "ssh=\n", "ssh=10\n", "sshd=1\n", "ssh =1\n", "update_fallback_boots=8\n" };
    for (unsigned i = 0; i < sizeof(ssh_bad) / sizeof(*ssh_bad); i++) CHECK(!update_trial_parse(ssh_bad[i], strlen(ssh_bad[i]), &t));
    /* `ciuki-update trial on` defaults plus the carried-over ssh line. */
    const char trial_on[] = "trial=1\nupdate_fallback_boots=2\nupdate_confirm=manual\nfatal_restart_seconds=10\nboot_watchdog_seconds=300\nssh=1\n";
    CHECK(update_trial_parse(trial_on, sizeof(trial_on) - 1, &t) && t.trial && t.confirm_manual);
    CHECK(update_trial_parse("update_fallback_boots=7\n", 24, &t) && t.fallback_boots == 7);
}
static void test_hex(void)
{
    uint8_t d[32]; char hex[65];
    for (unsigned i = 0; i < 32; i++) d[i] = (uint8_t)(i * 8 + 1);
    CHECK(update_hex(d, 32, hex, sizeof(hex)) == 0 && !strncmp(hex, "010911", 6) && strlen(hex) == 64);
    uint8_t back[32]; CHECK(update_unhex(hex, back, 32) == 0 && !memcmp(back, d, 32));
    hex[3] = 'g'; CHECK(update_unhex(hex, back, 32) < 0);
    CHECK(update_hex_text("00ff", 4) && !update_hex_text("00fg", 4) && !update_hex_text("00ff0", 4));
    CHECK(update_hex(d, 32, hex, 10) < 0);
}
static long slurp(const char *path, unsigned char **out)
{
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    *out = malloc((size_t)n + 1); if (fread(*out, 1, (size_t)n, f) != (size_t)n) n = -1; fclose(f);
    return n;
}
static void test_signature(const char *manifest_path, const char *sig_path, const char *pub_hex)
{
    unsigned char *m, *sig; long mn = slurp(manifest_path, &m), sn = slurp(sig_path, &sig);
    CHECK(mn > 0 && sn > 0);
    uint8_t q[65]; CHECK(update_unhex(pub_hex, q, 65) == 0 && q[0] == 4);
    CHECK(update_verify_signature_key(m, (size_t)mn, sig, (size_t)sn, q, 65) == 0);
    m[0] ^= 1; CHECK(update_verify_signature_key(m, (size_t)mn, sig, (size_t)sn, q, 65) == -84); m[0] ^= 1;   /* EILSEQ */
    sig[sn - 1] ^= 1; CHECK(update_verify_signature_key(m, (size_t)mn, sig, (size_t)sn, q, 65) == -84); sig[sn - 1] ^= 1;
    q[10] ^= 1; CHECK(update_verify_signature_key(m, (size_t)mn, sig, (size_t)sn, q, 65) != 0); q[10] ^= 1;
    CHECK(update_verify_signature_key(m, (size_t)mn, sig, 0, q, 65) == -22);                     /* EINVAL */
    CHECK(update_verify_signature_key(m, (size_t)mn, sig, 81, q, 65) == -22);
    /* The built-in key (update_key.h) differs from the test key: the test signature must fail there. */
    CHECK(update_verify_signature(m, (size_t)mn, sig, (size_t)sn) == -84);
    free(m); free(sig);
}
/* A package file: header, manifest, signature with the given key, then the
 * payload offsets against the files' hashes. */
static void test_package(const char *package_path, const char *pub_hex)
{
    unsigned char *p; long n = slurp(package_path, &p);
    CHECK(n > 16 && !memcmp(p, UPDATE_MAGIC, 4));
    uint32_t m = (uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
    uint32_t s = (uint32_t)p[8] | (uint32_t)p[9] << 8 | (uint32_t)p[10] << 16 | (uint32_t)p[11] << 24;
    uint32_t pl = (uint32_t)p[12] | (uint32_t)p[13] << 8 | (uint32_t)p[14] << 16 | (uint32_t)p[15] << 24;
    CHECK((long)(16 + m + s + pl) == n);
    uint8_t q[65]; CHECK(update_unhex(pub_hex, q, 65) == 0);
    CHECK(update_verify_signature_key(p + 16, m, p + 16 + m, s, q, 65) == 0);
    struct update_header h; CHECK(update_manifest_parse((const char *)p + 16, m, &h) == 0);
    CHECK(update_payload_total((const char *)p + 16, m, &h) == pl);
    for (unsigned i = 0; i < h.files; i++) {
        struct update_entry e; CHECK(update_manifest_entry((const char *)p + 16, m, &h, i, &e) == 0);
        if (e.action == UPDATE_REMOVE) continue;
        uint8_t d[32]; sha256(p + 16 + m + s + e.payload_offset, e.size, d);
        if (memcmp(d, e.sha256, 32)) fprintf(stderr, "payload hash mismatch: %s\n", e.path);
        CHECK(!memcmp(d, e.sha256, 32));
    }
    printf("package: files=%u payload=%u version=%s\n", h.files, pl, h.version);
    free(p);
}
int main(int argc, char **argv)
{
    test_manifest(); test_paths(); test_trial(); test_hex();
    if (argc >= 4) test_signature(argv[1], argv[2], argv[3]);
    if (argc >= 5) test_package(argv[4], argv[3]);
    printf("update_test: %u failures\n", failures);
    return failures != 0;
}
