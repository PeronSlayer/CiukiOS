/* fx-ota ssh: host unit tests of the SSH lane's SDK-free pieces: the shell's
 * line discipline and argument splitting (apps/sshd/shell/line.c), the LAN
 * peer rule (port/ciuki_peer.c), scp's fnmatch (port/ciuki_scp_compat.c)
 * and the kernel's trial.cfg `ssh=1` parser (ciuki/system_settings.h).
 * Built and run by tests/host/test_sshd.py. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L   /* setenv (fx-sshchk item 8) */
#include "../../../apps/sshd/shell/shell.h"
#include <ciuki/system_settings.h>
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int ciuki_ssh_peer_allowed(uint32_t);
void ciuki_ssh_sanitize(char *text);
int ciuki_scp_name_allowed(const char *name);
void ciuki_ssh_log_line(int priority, const char *text) { (void)priority; (void)text; }

static int failures;
#define CHECK(x) do { if (!(x)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static int saved_in, saved_out;
static int in_pipe[2], out_pipe[2];
static void terminal_begin(const char *input)
{
    if (pipe(in_pipe) || pipe(out_pipe)) abort();
    saved_in = dup(0); saved_out = dup(1);
    dup2(in_pipe[0], 0); dup2(out_pipe[1], 1);
    if (write(in_pipe[1], input, strlen(input)) < 0) abort();
    close(in_pipe[1]);
}
static void terminal_end(char *echo, size_t capacity)
{
    close(out_pipe[1]);
    dup2(saved_in, 0); dup2(saved_out, 1);
    ssize_t n = read(out_pipe[0], echo, capacity - 1);
    echo[n > 0 ? n : 0] = 0;
    close(in_pipe[0]); close(out_pipe[0]); close(saved_in); close(saved_out);
}

static void test_line_discipline(void)
{
    struct shell s = {.user = "t", .peer = "-", .pty = true};
    char line[64], echo[256];
    /* Backspace removes, DEL removes, Ctrl-U kills, CR ends; ESC [ A ignored. */
    terminal_begin("ab\x7f" "c\x08" "de\x1b[Af\r");
    int n = shell_read_line(&s, line, sizeof(line));
    terminal_end(echo, sizeof(echo));
    CHECK(n == 4 && !strcmp(line, "adef"));
    CHECK(strstr(echo, "\b \b") && strstr(echo, "\r\n"));
    /* Ctrl-C cancels, Ctrl-D on an empty line ends. */
    terminal_begin("xyz\x03");
    n = shell_read_line(&s, line, sizeof(line));
    terminal_end(echo, sizeof(echo));
    CHECK(n == -2 && strstr(echo, "^C"));
    terminal_begin("\x04");
    n = shell_read_line(&s, line, sizeof(line));
    terminal_end(echo, sizeof(echo));
    CHECK(n == -1);
    /* Without a pty: raw line, no echo, LF ends. */
    s.pty = false;
    terminal_begin("scp -t /Documents/Updates\n");
    n = shell_read_line(&s, line, sizeof(line));
    terminal_end(echo, sizeof(echo));
    CHECK(n == 25 && !strcmp(line, "scp -t /Documents/Updates") && !echo[0]);
    /* Output: LF becomes CR LF on a pty only. */
    s.pty = true;
    terminal_begin("");
    shell_write(&s, "a\nb\n");
    terminal_end(echo, sizeof(echo));
    CHECK(!strcmp(echo, "a\r\nb\r\n"));
}

static void test_split(void)
{
    char text[] = "ciuki-update stage \"/Documents/Updates/a b.cup\" 'x' back\\ slash";
    char *argv[8];
    int argc = shell_split(text, argv, 8);
    CHECK(argc == 5);
    CHECK(!strcmp(argv[0], "ciuki-update") && !strcmp(argv[1], "stage"));
    CHECK(!strcmp(argv[2], "/Documents/Updates/a b.cup") && !strcmp(argv[3], "x") && !strcmp(argv[4], "back slash"));
    char many[] = "a b c d e f g h i";
    CHECK(shell_split(many, argv, 4) == -1);
    char empty[] = "   ";
    CHECK(shell_split(empty, argv, 8) == 0);
}

static void test_peers(void)
{
    CHECK(ciuki_ssh_peer_allowed(0x0a000202)); /* 10.0.2.2: QEMU user-mode host */
    CHECK(ciuki_ssh_peer_allowed(0xc0a80117)); /* 192.168.1.23 */
    CHECK(ciuki_ssh_peer_allowed(0xac100001)); /* 172.16.0.1 */
    CHECK(ciuki_ssh_peer_allowed(0xac1fffff)); /* 172.31.255.255 */
    CHECK(!ciuki_ssh_peer_allowed(0xac200001)); /* 172.32.0.1 */
    CHECK(!ciuki_ssh_peer_allowed(0xac0fffff)); /* 172.15.255.255 */
    CHECK(ciuki_ssh_peer_allowed(0x7f000001)); /* loopback */
    CHECK(!ciuki_ssh_peer_allowed(0x08080808)); /* 8.8.8.8 */
    CHECK(!ciuki_ssh_peer_allowed(0xc0a90101)); /* 192.169.1.1 */
}

static void test_fnmatch(void)
{
    CHECK(fnmatch("*.cup", "update-1.cup", 0) == 0);
    CHECK(fnmatch("*.cup", "update-1.bin", 0) != 0);
    CHECK(fnmatch("BOOT?.LOG", "BOOT1.LOG", 0) == 0);
    CHECK(fnmatch("BOOT?.LOG", "BOOT.LOG", 0) != 0);
    CHECK(fnmatch("[a-c]x", "bx", 0) == 0 && fnmatch("[!a-c]x", "bx", 0) != 0 && fnmatch("[!a-c]x", "dx", 0) == 0);
    CHECK(fnmatch("a\\*b", "a*b", 0) == 0 && fnmatch("a\\*b", "axb", 0) != 0);
    CHECK(fnmatch("", "", 0) == 0 && fnmatch("*", "", 0) == 0 && fnmatch("a", "", 0) != 0);
}

static void test_trial_parse(void)
{
    const char *on = "# trial\r\ntrial=1\r\nssh=1\r\nupdate_confirm=manual\r\n";
    const char *off = "trial=1\nssh=0\n";
    const char *spaced = "  ssh=1  \n";
    const char *prefix = "ssh=10\nsshd=1\nnetlog_ssh=1\n";
    CHECK(system_ssh_parse(on, strlen(on)));
    CHECK(!system_ssh_parse(off, strlen(off)));
    CHECK(system_ssh_parse(spaced, strlen(spaced)));
    CHECK(!system_ssh_parse(prefix, strlen(prefix)));
    CHECK(!system_ssh_parse("", 0));
    CHECK(system_ssh_parse("ssh=1", 5)); /* no final newline */
    /* fx-ota-rt: the shared file with the update lane's keys (design 6.1),
     * exactly as scripts/ciuki_ssh_setup.py writes it for the lead's trial. */
    const char *shared = "ssh=1\ntrial=1\nfatal_restart_seconds=60\nboot_watchdog_seconds=300\nupdate_confirm=desktop\n";
    CHECK(system_ssh_parse(shared, strlen(shared)));
    const char *update_only = "trial=1\nupdate_fallback_boots=3\nupdate_confirm=manual\nfatal_restart_seconds=10\nboot_watchdog_seconds=300\n";
    CHECK(!system_ssh_parse(update_only, strlen(update_only)));
    const char *ssh_last = "trial=1\nupdate_confirm=manual\nssh=1\n";
    CHECK(system_ssh_parse(ssh_last, strlen(ssh_last)));
}

/* Review item 2: the shell's path rule mirrors the kernel's SECRET/SEALED
 * classes and limits writes to /Documents and the profiles. */
static void test_paths(void)
{
    char norm[128];
    CHECK(!shell_path_normalize("/Documents//Updates\\x.cup", norm, sizeof(norm)) && !strcmp(norm, "/Documents/Updates/x.cup"));
    CHECK(shell_path_normalize("/Documents/../System/VMM.ELF", norm, sizeof(norm)) == -1);
    CHECK(shell_path_normalize("relative", norm, sizeof(norm)) == -1);
    /* SECRET / SEALED defaults of security_policy.c and the update lane's folders */
    CHECK(shell_path_protected("/System/Settings/users.dat"));
    CHECK(shell_path_protected("/system/security/ssh/dropbear_ed25519_host_key"));
    CHECK(shell_path_protected("/System/Registry/SYSTEM.DAT"));
    CHECK(shell_path_protected("/System/Logs/BOOT.LOG"));
    CHECK(shell_path_protected("/System/VMM.ELF") && shell_path_protected("/System/SFC.LST") && shell_path_protected("/CIUKILDR"));
    CHECK(shell_path_protected("/System/Update/PENDING") && shell_path_protected("/System/Rollback/System/VMM.ELF"));
    CHECK(shell_path_protected("/System/Settings/SSH/u000001f4/authorized_keys") && shell_path_protected("/System/Settings/trial.cfg"));
    CHECK(!shell_path_protected("/System/Settings/desktop.cfg") && !shell_path_protected("/Programs/terminal"));
    CHECK(!shell_path_protected("/System/Services2")); /* component match, not a string prefix */
    /* writes */
    CHECK(shell_path_writable("/Documents/Updates/pkg.cup") && shell_path_writable("/Documents/shot.bmp"));
    CHECK(shell_path_writable("/Windows/Profiles/u000001f4/Documents/x.bmp"));
    CHECK(!shell_path_writable("/Documents") && !shell_path_writable("/Windows/Profiles") && !shell_path_writable("/Windows/Profiles/u000001f4"));
    CHECK(!shell_path_writable("/System/VMM.ELF") && !shell_path_writable("/System/SFC.LST") && !shell_path_writable("/Programs/desktop"));
    CHECK(!shell_path_writable("/Documents/../System/VMM.ELF"));
    /* scp argument forms */
    const char *path, *why;
    char *up[] = {"-t", "/Documents/Updates/"};
    CHECK(shell_scp_allowed(2, up, &path, &why) && !strcmp(path, "/Documents/Updates/"));
    char *evil[] = {"-t", "/System/VMM.ELF"};
    CHECK(!shell_scp_allowed(2, evil, &path, &why));
    char *down[] = {"-f", "/System/Settings/users.dat"};
    CHECK(!shell_scp_allowed(2, down, &path, &why));
    char *downok[] = {"-f", "/Documents/shot.bmp"};
    CHECK(shell_scp_allowed(2, downok, &path, &why));
    char *both[] = {"-t", "-f", "/Documents/x"};
    CHECK(!shell_scp_allowed(3, both, &path, &why));
    char *opt[] = {"-pr", "-t", "/Documents/dir"};
    CHECK(shell_scp_allowed(3, opt, &path, &why));
    char *bad[] = {"-S", "/Documents/x"};
    CHECK(!shell_scp_allowed(2, bad, &path, &why));
}

/* Re-review B (lead decision 2026-11-09): the kernel is the boundary; these
 * defence-in-depth rules each failed on 853cc0aec. */
static void test_review_b(void)
{
    const char *path, *why;
    /* Dispatch is case-insensitive like the /Programs lookup: SCP is scp. */
    CHECK(shell_name_equal("SCP", "scp") && shell_name_equal("Ciuki-Run", "ciuki-run") && !shell_name_equal("scpx", "scp"));
    CHECK(!shell_name_equal("sc", "scp") && shell_name_equal("", ""));
    /* fx-sshchk item 8 (supersedes review B's /Documents-only rule for -r): an administrator downloads
     * any folder the kernel lets them read, recursively too (Windows' C$); protected paths stay refused. */
    char *rsys[] = {"-r", "-f", "/System"};
    CHECK(shell_scp_allowed(3, rsys, &path, &why));
    char *rprog[] = {"-rf", "/Programs"};
    CHECK(shell_scp_allowed(2, rprog, &path, &why));
    char *rsierra[] = {"-r", "-f", "/SIERRA"};
    CHECK(shell_scp_allowed(3, rsierra, &path, &why));
    char *rsecret[] = {"-r", "-f", "/System/Security"};
    CHECK(!shell_scp_allowed(3, rsecret, &path, &why));
    char *rup[] = {"-r", "-t", "/SIERRA"};   /* round 3 decision 3: uploads too, anywhere not protected */
    CHECK(shell_scp_allowed(3, rup, &path, &why));
    char *rpf[] = {"-t", "/Program Files/Game"};
    CHECK(shell_scp_allowed(2, rpf, &path, &why) && shell_path_uploadable("/") && shell_path_uploadable("/Games/save.dat"));
    char *rupsec[] = {"-r", "-t", "/System/Security/x"};
    CHECK(!shell_scp_allowed(3, rupsec, &path, &why) && !strcmp(why, "protected destination"));
    char *ruphive[] = {"-t", "/CiukiOS/Users/CiukiUser/USER.CRG"};
    CHECK(!shell_scp_allowed(2, ruphive, &path, &why));
    CHECK(!shell_path_uploadable("/System/VMM.ELF") && !shell_path_uploadable("/Windows/Profiles/u000003e8/Settings/Registry/x") &&
          !shell_path_uploadable("/Documents/../System/VMM.ELF") && !shell_path_uploadable("/System/Update/x"));
    char *rdoc[] = {"-r", "-f", "/Documents/shots"};
    CHECK(shell_scp_allowed(3, rdoc, &path, &why));
    char *rprof[] = {"-r", "-t", "/Windows/Profiles/u000001f4/Documents"};
    CHECK(shell_scp_allowed(3, rprof, &path, &why));
    char *rnative[] = {"-r", "-t", "/CiukiOS/Users/CiukiUser/Documents"}; /* img53L */
    CHECK(shell_scp_allowed(3, rnative, &path, &why));
    char *rnsys[] = {"-r", "-f", "/CiukiOS/System/Security"};
    CHECK(!shell_scp_allowed(3, rnsys, &path, &why));
    /* fx-sshchk item 8: the legacy scp line keeps a path with spaces whole; quotes and "\ " as a shell reads them */
    {
        char line1[] = "scp -r -f /Program Files", line2[] = "scp -f \"/Program Files/a b.txt\"", line3[] = "scp -p -t -- /Program\\ Files/x";
        char line4[] = "scp -f C:\\CiukiOS\\Users\\CiukiUser\\Documents\\T23Backup", line5[] = "scp -f '/x y' ", line6[] = "scp -t";
        char *v[8];
        CHECK(shell_scp_split(line1, v, 8) == 4 && !strcmp(v[0], "scp") && !strcmp(v[1], "-r") && !strcmp(v[2], "-f") && !strcmp(v[3], "/Program Files"));
        CHECK(shell_scp_split(line2, v, 8) == 3 && !strcmp(v[2], "/Program Files/a b.txt"));
        CHECK(shell_scp_split(line3, v, 8) == 4 && !strcmp(v[2], "-t") && !strcmp(v[3], "/Program Files/x"));
        CHECK(shell_scp_split(line4, v, 8) == 3 && !strcmp(v[2], "C:\\CiukiOS\\Users\\CiukiUser\\Documents\\T23Backup"));
        CHECK(shell_scp_split(line5, v, 8) == 3 && !strcmp(v[2], "/x y"));
        CHECK(shell_scp_split(line6, v, 8) == 2);
        char out[512];
        CHECK(!shell_scp_path("C:\\CiukiOS\\Users\\CiukiUser\\Documents\\T23Backup", out, sizeof(out)) && !strcmp(out, "/CiukiOS/Users/CiukiUser/Documents/T23Backup"));
        CHECK(!shell_scp_path("C:/SIERRA", out, sizeof(out)) && !strcmp(out, "/SIERRA"));
        CHECK(!shell_scp_path("c:", out, sizeof(out)) && !strcmp(out, "/"));
        CHECK(!shell_scp_path("D:\\Games\\a.txt", out, sizeof(out)) && !strcmp(out, "/mnt/d/Games/a.txt"));
        CHECK(!shell_scp_path("/Program Files", out, sizeof(out)) && !strcmp(out, "/Program Files"));
        CHECK(shell_scp_path("C:\\x\\..\\System", out, sizeof(out)) == -1);
        setenv("HOME", "/CiukiOS/Users/CiukiUser", 1);
        CHECK(!shell_scp_path("~/Documents", out, sizeof(out)) && !strcmp(out, "/CiukiOS/Users/CiukiUser/Documents"));
        CHECK(!shell_scp_path(".", out, sizeof(out)) && !strcmp(out, "/CiukiOS/Users/CiukiUser"));
        CHECK(!shell_scp_path("Documents/T23Backup", out, sizeof(out)) && !strcmp(out, "/CiukiOS/Users/CiukiUser/Documents/T23Backup"));
        unsetenv("HOME");
        CHECK(shell_scp_path("Documents", out, sizeof(out)) == -1 && shell_scp_path("~", out, sizeof(out)) == -1);
        char *rprofile[] = {"-r", "-f", out};
        CHECK(!shell_scp_path("C:\\CiukiOS\\Users\\CiukiUser\\Documents\\T23Backup", out, sizeof(out)) && shell_scp_allowed(3, rprofile, &path, &why));
    }
    char *tnative[] = {"-t", "/CiukiOS/Shared/Documents/pkg.cup"};
    CHECK(shell_scp_allowed(2, tnative, &path, &why));
    /* No '\\', ':' or '..' component in any argument. */
    CHECK(!shell_argument_clean("/Documents/..\\..\\System\\VMM.ELF") && !shell_argument_clean("C:/System"));
    CHECK(!shell_argument_clean("/Documents/../System") && !shell_argument_clean("..") && !shell_argument_clean("a/.."));
    CHECK(shell_argument_clean("/Documents/a..b/x.cup") && shell_argument_clean("-t") && shell_argument_clean("..."));
    char *drive[] = {"-t", "C:/Documents"};
    CHECK(!shell_scp_allowed(2, drive, &path, &why));
    /* The scp record name `C0644 4 ..\\..\\System\\VMM.ELF` (scp.c sink, patch 0002). */
    CHECK(!ciuki_scp_name_allowed("..\\..\\System\\VMM.ELF") && !ciuki_scp_name_allowed("C:VMM.ELF"));
    CHECK(!ciuki_scp_name_allowed("a/b") && !ciuki_scp_name_allowed("..") && !ciuki_scp_name_allowed("."));
    CHECK(!ciuki_scp_name_allowed("") && !ciuki_scp_name_allowed("x\ny") && !ciuki_scp_name_allowed("x\x7fy"));
    CHECK(ciuki_scp_name_allowed("update-1.cup") && ciuki_scp_name_allowed("..cup") && ciuki_scp_name_allowed("a b.bmp"));
    /* Kernel-protected names the old list missed (security_policy.c). */
    CHECK(shell_path_protected("/Windows/USER.CRG.0") && shell_path_protected("/windows/system.crg"));
    CHECK(shell_path_protected("/Windows/Profiles/u000003e8/USER.CRG") && shell_path_protected("/Windows/Profiles/u000003e8/user.crg.1"));
    CHECK(shell_path_protected("/Windows/Profiles/u000003e8/Settings/Registry/x") &&
          shell_path_protected("/Windows/Profiles/u000003e8/Settings/Restart"));
    CHECK(!shell_path_protected("/Windows/Profiles/u000003e8/Settings/desktop.cfg"));
    CHECK(shell_path_protected("/System/HWPROF.CFG") && shell_path_protected("/System/DOSBOOT.CFG") &&
          shell_path_protected("/System/SFC.PND") && shell_path_protected("/System/SFC.PNT") && shell_path_protected("/System/SFC.CPN"));
    CHECK(shell_path_protected("/System/Settings/performance.cfg") && shell_path_protected("/System/Settings/clock.cfg") &&
          shell_path_protected("/System/Settings/accel.cfg") && shell_path_protected("/System/Settings/ACCEL-S3.CFG"));
    CHECK(!shell_path_writable("/Windows/Profiles/u000003e8/USER.CRG"));
    /* img53L: the native layout's physical spellings follow the same rules. */
    CHECK(shell_path_writable("/CiukiOS/Users/CiukiUser/Documents/shot.bmp"));
    CHECK(shell_path_writable("/CiukiOS/Shared/Documents/Updates/pkg.cup"));
    CHECK(!shell_path_writable("/CiukiOS/Users") && !shell_path_writable("/CiukiOS/Users/CiukiUser"));
    CHECK(!shell_path_writable("/CiukiOS/System/Settings/x.cfg") && !shell_path_writable("/CiukiOS/Shared/Start Menu/x.lnk"));
    CHECK(shell_path_protected("/CiukiOS/Users/CiukiUser/Settings/Registry/x") &&
          shell_path_protected("/ciukios/users/CiukiUser/USER.CRG"));
    CHECK(!shell_path_protected("/CiukiOS/Users/CiukiUser/Settings/desktop.cfg"));
    CHECK(shell_path_protected("/CiukiOS/System/Security/x") && shell_path_protected("/CiukiOS/System/Settings/SSH/u000003e8/authorized_keys") &&
          shell_path_protected("/CiukiOS/System/VMM.ELF") && shell_path_protected("/CiukiOS/System/Compat/Windows/USER.CRG") &&
          shell_path_protected("/CiukiOS/System/Applications/setup/x") && shell_path_protected("/CiukiOS/System/PROGRA~1"));
    CHECK(!shell_path_protected("/CiukiOS/System/Settings/desktop.cfg") && !shell_path_protected("/CiukiOS/Users/CiukiUser/Documents"));
    CHECK(!shell_path_writable("/CiukiOS/Users/../System/VMM.ELF"));
    /* 8.3 aliases of system names. */
    CHECK(shell_path_protected("/System/Settings/PERFOR~1.CFG") && shell_path_protected("/SYSTEM/SYSBCK~1"));
    CHECK(!shell_path_protected("/Documents/REPORT~1.TXT"));
}

/* Review item 6: control characters never reach the log. */
static void test_sanitize(void)
{
    char text[] = "cmd ciuki-status\n[sshd] forged line\x1b[2Jend\x7f";
    ciuki_ssh_sanitize(text);
    CHECK(!strchr(text, '\n') && !strchr(text, 0x1b) && !strchr(text, 0x7f));
    CHECK(!strncmp(text, "cmd ciuki-status.[sshd] forged line.[2Jend.", 42));
    /* C1 controls (0x80-0x9f; 0x9b is CSI on an 8-bit terminal); 0xa0 and up stay. */
    char c1[] = "a\x9b" "2Jb\x85" "c\x80\x9f\xa0\xe9";
    ciuki_ssh_sanitize(c1);
    CHECK(!strcmp(c1, "a.2Jb.c..\xa0\xe9"));
    char italian[]="à è é ì í ò ó ù ú À È É Ì Ò Ù ’ « »";
    ciuki_ssh_sanitize(italian);
    CHECK(!strcmp(italian,"à è é ì í ò ó ù ú À È É Ì Ò Ù ’ « »"));
    char encoded_c1[]="a\xc2\x9b" "2J\xc2\x85";
    ciuki_ssh_sanitize(encoded_c1);
    CHECK(!strcmp(encoded_c1,"a..2J.."));
}

int main(void)
{
    test_paths();
    test_review_b();
    test_sanitize();
    test_line_discipline();
    test_split();
    test_peers();
    test_fnmatch();
    test_trial_parse();
    if (failures) { fprintf(stderr, "sshd port test: %d failures\n", failures); return 1; }
    printf("sshd port test: PASS\n");
    return 0;
}
