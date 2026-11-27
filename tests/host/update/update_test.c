/* fx-ota: the pure half of the update agent (fs/update_manifest.c) and the
 * BearSSL signature check (fs/update_sign.c) on the host: manifest grammar,
 * path rules, payload offsets, trial settings, and real ECDSA P-256 DER
 * signatures made by openssl (tests/host/test_update_package.py drives it:
 * argv = manifest file, signature file, public point hex, optional package).
 * fx-delta-update: the cup=2 `file patch` grammar, the in-place rule and the
 * CDL1 decoder (fs/update_delta.c); `update_test --delta <base> <delta> <out>`
 * applies a delta file through the kernel's decoder for the Python suite.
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

    CHECK(!update_restart_path("/Programs/Telegram/Telegram"));
    CHECK(!update_restart_path("/System/Fonts/Unused.ttf"));
    CHECK(!update_restart_path("/System/Win32/shared.dll"));
    CHECK(!update_restart_path("/System/NetSurf/default.css"));
    CHECK(update_restart_path("/System/Win32/driver.sys"));
    CHECK(!update_restart_path("/WINDOWS/SYSTEM/unused.DLL"));
    CHECK(update_restart_path("/system/vmm.elf"));
    CHECK(!update_restart_path("/System/DOS/UNIFIED.IMG"));
    CHECK(update_restart_path("/System/Settings/trial.cfg"));
    CHECK(update_restart_path("/WINDOWS/SYSTEM/driver.vXd"));
    const char live[]="cup=1\nversion=x\nbase_image_sha256=unknown\nbase_identity="
        "8888888888888888888888888888888888888888888888888888888888888888\ntarget_identity="
        "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff\napply=live\nrestart_files=0\n"
        "file add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\n";
    CHECK(!update_manifest_parse(live,sizeof(live)-1,&h) && h.classified && !h.restart);
    char forged[sizeof(live)+16];strcpy(forged,live);char *path=strstr(forged,"/Programs/x");CHECK(path);
    strcpy(path,"/System/VMM.ELF\n");CHECK(update_manifest_parse(forged,strlen(forged),&h)<0);
    CHECK(update_manifest_parse(good, sizeof(good) - 1, &h) == 0);
    CHECK(h.restart && !h.classified);

    CHECK(h.cup == 1 && !strcmp(h.version, "1.0.1 test") && !strcmp(h.base_image, "unknown") && h.base_identity[0] == '8');
    CHECK(h.files == 4 && h.target_identity[63] == 'f');
    CHECK(!h.layout_migration);
    {   /* fx-layout-exec: the signed capability key; any other value is an unknown key */
#define HEX64 "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define NATIVE_HEAD "cup=1\nversion=x\ncreated=y\nbase_image_sha256=unknown\nbase_identity=" HEX64 "\ntarget_identity=" HEX64 "\n"
#define NATIVE_FILE "file add 1 0000000000000000000000000000000000000000000000000000000000000001 /Programs/x\n"
        static const char native[] = NATIVE_HEAD "capability=layout-migration=nlm1\n" NATIVE_FILE;
        static const char other[] = NATIVE_HEAD "capability=layout-migration=nlm2\n" NATIVE_FILE;
        static const char late[] = NATIVE_HEAD NATIVE_FILE "capability=layout-migration=nlm1\n";
        struct update_header n;
        CHECK(update_manifest_parse(native, sizeof(native) - 1, &n) == 0 && n.layout_migration && n.files == 1);
        CHECK(update_manifest_parse(other, sizeof(other) - 1, &n) == 0 && !n.layout_migration);
        CHECK(update_manifest_parse(late, sizeof(late) - 1, &n) != 0);
    }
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
    const char *ok[] = { "/System/VMM.ELF", "/Programs/desktop", "/Windows/System/USER32.DLL", "/System/Win32/a b.dll", "/System/SFC.LST", "/System/BUILD.TXT", "/System/Assets/shell-links/public.lst",
                         "/System/Assets/shell-links/private/a.lnk",
                         "/CiukiOS/System/Applications/desktop/desktop", "/CiukiOS/System/Compat/Windows/SYSTEM/USER32.DLL" };
    const char *no[] = { "System/VMM.ELF", "/System/", "/System//x", "/System/./x", "/System/..", "/System\\x", "/System/Update/PENDING",
                         "/System/Rollback/System/VMM.ELF", "/System/Security/users.dat", "/System/Registry/SYSTEM.DAT", "/System/Settings/trial.cfg",
                         "/Windows/Profiles/Alberto/x", "/Documents/x", "/BOOT.CFG", "/CIUKILDR", "/System/VMM.ELF.cup", "/System/Logs/BOOT.LOG",
                         "/System/Drivers/x", "/System/DOSBOOT.CFG", "/System/a*b", "/System/a:b", "/System/update/x", "/system/rollback",
                         /* M3: the real loader configuration, FAT alias names, trailing dot/space, root-level files */
                         "/System/BOOT.CFG", "/system/boot.cfg", "/System/VMM~1.ELF", "/SYSTEM~1/Update/x", "/Programs/desktop.", "/Programs/desktop ",
                         "/Programs/ desktop", "/Programs/x./y", "/VMM.ELF", "/System/Settings/ShellLinks/state0",
                         /* fx-layout R3-8: the layout-1 backing spellings of the excluded objects */
                         "/CiukiOS/Users/CiukiUser/Desktop/x", "/CiukiOS/Shared/Documents/x", "/CiukiOS/System/Settings/trial.cfg",
                         "/CiukiOS/System/Security/users.dat", "/CiukiOS/System/Update/PENDING", "/CiukiOS/System/Rollback/x",
                         "/ciukios/system/boot.cfg", "/CiukiOS/System/Registry/SYSTEM.DAT", "/CiukiOS/Shared/AppData/x" };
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
        /* fx-delta-update: a patch's payload is its delta, signed by its own hash */
        const uint8_t *want = e.action == UPDATE_PATCH ? e.delta_sha256 : e.sha256;
        uint8_t d[32]; sha256(p + 16 + m + s + e.payload_offset, update_entry_payload(&e), d);
        if (memcmp(d, want, 32)) fprintf(stderr, "payload hash mismatch: %s\n", e.path);
        CHECK(!memcmp(d, want, 32));
    }
    unsigned patches = 0;
    for (unsigned i = 0; i < h.files; i++) { struct update_entry e; if (!update_manifest_entry((const char *)p + 16, m, &h, i, &e) && e.action == UPDATE_PATCH) patches++; }
    printf("package: files=%u payload=%u version=%s cup=%u patches=%u\n", h.files, pl, h.version, h.cup, patches);
    free(p);
}
/* ---- fx-delta-update ---- */
#define H64(c) c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c c
static const char patch_manifest[] =
    "cup=2\nversion=1.0.2 test\ncreated=2026-11-10T00:00:00Z\nbase_image_sha256=unknown\n"
    "base_identity=89abcdef89abcdef89abcdef89abcdef89abcdef89abcdef89abcdef89abcdef\n"
    "target_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
    "file replace 100 " H64("1") " /System/VMM.ELF\n"
    "file patch 54607872 " H64("2") " 54607872 " H64("3") " 23811 " H64("4") " /System/DOS/UNIFIED.IMG\n"
    "file add 10 " H64("5") " /Programs/x y\n"
    "file replace 318 " H64("6") " /System/SFC.LST\n";
static void test_patch_manifest(void)
{
    struct update_header h; struct update_entry e;
    CHECK(update_manifest_parse(patch_manifest, sizeof(patch_manifest) - 1, &h) == 0 && h.cup == 2 && h.files == 4);
    CHECK(update_manifest_entry(patch_manifest, sizeof(patch_manifest) - 1, &h, 1, &e) == 0 && e.action == UPDATE_PATCH &&
          e.size == 54607872u && e.base_size == 54607872u && e.delta_size == 23811u && e.payload_offset == 100 &&
          e.sha256[0] == 0x22 && e.base_sha256[31] == 0x33 && e.delta_sha256[5] == 0x44 && !strcmp(e.path, "/System/DOS/UNIFIED.IMG"));
    CHECK(update_entry_payload(&e) == 23811u);
    /* the payload counts the delta, not the file it rebuilds */
    CHECK(update_manifest_entry(patch_manifest, sizeof(patch_manifest) - 1, &h, 2, &e) == 0 && e.payload_offset == 100 + 23811 &&
          !strcmp(e.path, "/Programs/x y") && e.base_size == 0 && e.delta_size == 0);
    CHECK(update_manifest_entry(patch_manifest, sizeof(patch_manifest) - 1, &h, 3, &e) == 0 && e.payload_offset == 100 + 23811 + 10);
    CHECK(update_payload_total(patch_manifest, sizeof(patch_manifest) - 1, &h) == 100 + 23811 + 10 + 318);
    /* cup=1 never carries a patch (an older agent's grammar); cup=3 is newer than this agent */
    char text[sizeof(patch_manifest)];
    memcpy(text, patch_manifest, sizeof(text)); text[4] = '1';
    CHECK(update_manifest_parse(text, sizeof(text) - 1, &h) == -22);
    memcpy(text, patch_manifest, sizeof(text)); text[4] = '3';
    CHECK(update_manifest_parse(text, sizeof(text) - 1, &h) == -22 && h.cup == 3);
    const char *bad[] = {
        /* delta smaller than its header */
        "file patch 5 " H64("2") " 5 " H64("3") " 15 " H64("4") " /Programs/x\n",
        /* a missing field: the path would be read as the delta hash */
        "file patch 5 " H64("2") " 5 " H64("3") " 20 /Programs/x\n",
        "file patch 5 " H64("2") " 5 " H64("3") " 20 " H64("4") "\n",
        "file patch 5 " H64("2") " x " H64("3") " 20 " H64("4") " /Programs/x\n",
        "file patch 5 " H64("2") " 5 " H64("z") " 20 " H64("4") " /Programs/x\n",
        "file patch 5 " H64("2") " 5 " H64("3") " 20 " H64("4") " /System/Update/x\n",
    };
    const char head[] = "cup=2\nversion=x\ncreated=y\nbase_image_sha256=unknown\n"
        "base_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
        "target_identity=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n";
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        char m[1024]; snprintf(m, sizeof(m), "%s%s", head, bad[i]);
        int r = update_manifest_parse(m, strlen(m), &h);
        if (r == 0) fprintf(stderr, "accepted bad patch line %u\n", i);
        CHECK(r < 0);
    }
    /* the in-place rule: 8 MiB and up, never the files the loader reads */
    CHECK(update_in_place("/System/DOS/UNIFIED.IMG", 54607872u) && !update_in_place("/System/DOS/UNIFIED.IMG", (8u << 20) - 1));
    CHECK(update_in_place("/System/DOS/UNIFIED.IMG", 8u << 20));
    CHECK(!update_in_place("/CiukiOS/System/VMM.ELF",64u << 20) && !update_in_place("/CiukiOS/System/DOS/KERNEL.SYS",64u << 20));
    CHECK(!update_in_place("/System/VMM.ELF", 64u << 20) && !update_in_place("/system/dos/kernel.sys", 64u << 20));
}
/* An in-memory delta/base/target for the decoder. */
struct mem { const uint8_t *delta, *source; uint32_t delta_bytes; uint8_t out[256]; uint32_t used; int fail_at; };
static int mem_delta(void *c, uint32_t at, void *buf, uint32_t n) { struct mem *m = c; memcpy(buf, m->delta + at, n); return 0; }
static int mem_source(void *c, uint32_t at, void *buf, uint32_t n) { struct mem *m = c; memcpy(buf, m->source + at, n); return 0; }
static int mem_sink(void *c, const void *buf, uint32_t n)
{
    struct mem *m = c;
    if (m->fail_at >= 0 && m->used + n > (uint32_t)m->fail_at) return -5;
    if (m->used + n > sizeof(m->out)) return -27;
    memcpy(m->out + m->used, buf, n); m->used += n; return 0;
}
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static int run_mem(struct mem *m, const uint8_t *delta, uint32_t n, uint32_t source_bytes, uint32_t target, uint8_t digest[32])
{
    m->delta = delta; m->delta_bytes = n; m->used = 0;
    struct update_delta_io io = { .ctx = m, .delta_bytes = n, .source_bytes = source_bytes, .delta = mem_delta, .source = mem_source, .sink = mem_sink };
    uint8_t buf[16]; struct sha256_ctx h; sha256_init(&h);
    int e = update_delta_apply(&io, target, buf, sizeof(buf), &h);
    sha256_final(&h, digest);
    return e;
}
static void test_delta(void)
{
    static const uint8_t base[41] = "0123456789abcdefghijklmnopqrstuvwxyzABCD";   /* 40 bytes used */
    /* target = base[10..30) + "NEW!" + base[0..10): COPY 20 @10, ADD 4, COPY 10 @0 */
    uint8_t d[64]; uint32_t n = 0;
    memcpy(d, "CDL1", 4); put32(d + 4, 40); put32(d + 8, 34); put32(d + 12, 3); n = 16;
    put32(d + n, 0x80000000u | 20); put32(d + n + 4, 10); n += 8;
    put32(d + n, 4); memcpy(d + n + 4, "NEW!", 4); n += 8;
    put32(d + n, 0x80000000u | 10); put32(d + n + 4, 0); n += 8;
    static const uint8_t want[] = "abcdefghijklmnopqrstNEW!0123456789";
    struct mem m = { .source = base, .fail_at = -1 }; uint8_t digest[32], expect[32];
    sha256(want, 34, expect);
    CHECK(run_mem(&m, d, n, 40, 34, digest) == 0 && m.used == 34 && !memcmp(m.out, want, 34) && !memcmp(digest, expect, 32));
    /* a dry run (no sink) hashes the same bytes */
    { struct update_delta_io io = { .ctx = &m, .delta_bytes = n, .source_bytes = 40, .delta = mem_delta, .source = mem_source, .sink = 0 };
      m.delta = d; uint8_t buf[16]; struct sha256_ctx h; sha256_init(&h);
      CHECK(update_delta_apply(&io, 34, buf, sizeof(buf), &h) == 0); sha256_final(&h, digest); CHECK(!memcmp(digest, expect, 32)); }
    /* refusals: every one before a byte moves past a bound */
    CHECK(run_mem(&m, d, n, 41, 34, digest) == -22);                 /* base of another size */
    CHECK(run_mem(&m, d, n, 40, 35, digest) == -22);                 /* another target size */
    CHECK(run_mem(&m, d, n - 1, 40, 34, digest) == -22);             /* truncated */
    uint8_t x[80]; memcpy(x, d, n); x[n] = 0;
    CHECK(run_mem(&m, x, n + 1, 40, 34, digest) == -22);             /* bytes after the last op */
    memcpy(x, d, n); put32(x + 20, 31);                              /* COPY 20 @31: past the base */
    CHECK(run_mem(&m, x, n, 40, 34, digest) == -22);
    memcpy(x, d, n); put32(x + 16, 0x80000000u | 0);                 /* zero length */
    CHECK(run_mem(&m, x, n, 40, 34, digest) == -22);
    memcpy(x, d, n); put32(x + 16, 0x80000000u | 30);                /* longer than the target left */
    CHECK(run_mem(&m, x, n, 40, 34, digest) == -22);
    memcpy(x, d, n); put32(x + 12, 2);                               /* fewer ops than bytes */
    CHECK(run_mem(&m, x, n, 40, 34, digest) == -22);
    memcpy(x, d, n); put32(x + 12, UPDATE_DELTA_OPS_MAX + 1);
    CHECK(run_mem(&m, x, n, 40, 34, digest) == -22);
    memcpy(x, d, n); x[0] = 'X';
    CHECK(run_mem(&m, x, n, 40, 34, digest) == -22);
    memcpy(x, d, n); put32(x + 24, 0x7fffffffu);                     /* ADD longer than the delta */
    CHECK(run_mem(&m, x, n, 40, 34, digest) == -22);
    /* the sink's error comes back as it is */
    m.fail_at = 22; CHECK(run_mem(&m, d, n, 40, 34, digest) == -5); m.fail_at = -1;
}
/* --delta <base> <delta> <out>: the kernel decoder over files (stdio). */
struct files { FILE *delta, *source, *out; };
static int f_read(FILE *f, uint32_t at, void *buf, uint32_t n) { return fseek(f, (long)at, SEEK_SET) || fread(buf, 1, n, f) != n ? -5 : 0; }
static int f_delta(void *c, uint32_t at, void *buf, uint32_t n) { return f_read(((struct files *)c)->delta, at, buf, n); }
static int f_source(void *c, uint32_t at, void *buf, uint32_t n) { return f_read(((struct files *)c)->source, at, buf, n); }
static int f_sink(void *c, const void *buf, uint32_t n) { return fwrite(buf, 1, n, ((struct files *)c)->out) == n ? 0 : -5; }
static int apply_files(const char *base, const char *delta, const char *out)
{
    struct files f = { fopen(delta, "rb"), fopen(base, "rb"), fopen(out, "wb") };
    if (!f.delta || !f.source || !f.out) { fprintf(stderr, "cannot open files\n"); return 2; }
    fseek(f.delta, 0, SEEK_END); fseek(f.source, 0, SEEK_END);
    struct update_delta_io io = { .ctx = &f, .delta_bytes = (uint32_t)ftell(f.delta), .source_bytes = (uint32_t)ftell(f.source),
                                  .delta = f_delta, .source = f_source, .sink = f_sink };
    uint32_t sb, tb, ops;
    int e = update_delta_header(&io, &sb, &tb, &ops);
    static uint8_t buf[4096]; struct sha256_ctx h; sha256_init(&h);
    if (!e) e = update_delta_apply(&io, tb, buf, sizeof(buf), &h);
    uint8_t d[32]; char hex[65]; sha256_final(&h, d); update_hex(d, 32, hex, sizeof(hex));
    fclose(f.delta); fclose(f.source); fclose(f.out);
    printf("delta: result=%d bytes=%u ops=%u sha256=%s\n", e, tb, ops, hex);
    return e != 0;
}
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0); /* retain diagnostics if LSan cannot exit in the sandbox */
    if (argc == 5 && !strcmp(argv[1], "--delta")) return apply_files(argv[2], argv[3], argv[4]);
    test_manifest(); test_paths(); test_trial(); test_hex(); test_patch_manifest(); test_delta();
    if (argc >= 4) test_signature(argv[1], argv[2], argv[3]);
    if (argc >= 5) test_package(argv[4], argv[3]);
    printf("update_test: %u failures\n", failures);
    return failures != 0;
}
