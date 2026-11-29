"""fx-upd12xfails round 2: every system service survives a send to a vanished peer.

The kernel posts SIGPIPE to a thread that sends on a channel or pipe whose
other end has gone (src/kernel/proc/channel.c channel_send and
channel_pipe_rw), or on a socket without MSG_NOSIGNAL (src/kernel/net/lwip/
sockets.c), before returning EPIPE, as POSIX write()/send() specify. The
default action ends the process: w32srv died so in acc-installer-gentee
fcac7276 (round 1). Services started by PID 1 (logon, logon-ui, accounts,
registry, sshd) start with every signal at its default; services the desktop
starts (printspool, netshare --serve) inherit its ignored SIGPIPE
(src/kernel/proc/process.c proc_prepare), which must not be what keeps them
alive. Each service therefore ignores SIGPIPE as the first statement of its
main, as wineserver (server/main.c) and Dropbear (svr-main.c commonsetup) do.

Each case compiles the service's production main on the host, with SIGPIPE
reset to its default and every external function the file calls (the
service's own modules and the Ciuki runtime; the C library stays real)
replaced by a stub. The first stub reached does what the kernel does on the
service's first send to a peer that has gone: it raises SIGPIPE, and the
process must survive it (exit 0, not status -13). Before the fix every case
ended with -13.

The failed send itself is handled by each service's existing code (logon:
lgn_reply retires the link; logon-ui: client_send closes it; accounts:
deliver_reply's error releases the peer; registry: close_client; printspool:
the notification channel is retired, test_printspool_notify below; netshare:
MSG_NOSIGNAL and disconnect). Host only; no QEMU, no runner lock.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SCRATCH = ROOT / 'build/host/service-sigpipe'
INCLUDES = ['-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'sdk/libreg/include'),
            '-I', str(ROOT / 'sdk/private'), '-I', str(ROOT / 'apps/libdeskui'), '-I', str(ROOT / 'apps/desktop'),
            '-I', str(ROOT / 'sdk/win32/include'), '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')]
# service: (production main source, argv after the program name)
SERVICES = {
    'logon': ('apps/logon/main.c', []),
    'logon-ui': ('apps/logon/ui_main.c', []),
    'accounts': ('apps/accounts/main.c', []),
    'registry': ('apps/registry/main.c', []),
    'printspool': ('apps/printers/spool.c', []),
    'netshare': ('apps/netshare/main.c', ['--serve']),
    'ciuki-shell': ('apps/sshd/shell/main.c', []),   # the SSH session's shell helper (sshd itself: test_sshd.py)
}
# The service main is compiled in a unit that sees the host <signal.h>; the
# guest ABI header's integer SIG_* values (ciuki/abi.h) are replaced by the
# host's handler constants, as tests/host/win32/server_loop_test.c does.
WRAPPER = '''#include <signal.h>
#include <stdio.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
#undef SIG_ERR
#undef SIG_DFL
#undef SIG_IGN
#define SIG_ERR ((__sighandler_t)-1)
#define SIG_DFL ((__sighandler_t)0)
#define SIG_IGN ((__sighandler_t)1)
/* Round 3: the ignore can be made to fail (probe_fail), through signal() and sigaction(). */
extern int probe_fail;
__sighandler_t probe_signal(int, __sighandler_t);
int probe_sigaction(int, const struct sigaction *, struct sigaction *);
#define signal probe_signal
#define sigaction(s, a, o) probe_sigaction((s), (a), (o))
#define main service_main
#include "%s"
'''
PROBE = '''#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int service_main(int, char **);
/* The first external call of the service: the kernel's answer to its first
 * send on a channel whose peer has gone (channel.c: SIGPIPE, then EPIPE). */
int probe_fail;
static int calls;
__sighandler_t probe_signal(int sig, __sighandler_t h)
{
    if (probe_fail && sig == SIGPIPE) { errno = EINVAL; return SIG_ERR; }
    return signal(sig, h);
}
int probe_sigaction(int sig, const struct sigaction *a, struct sigaction *o)
{
    if (probe_fail && sig == SIGPIPE) { errno = EINVAL; return -1; }
    return sigaction(sig, a, o);
}
static void probe(const char *name)
{
    if (probe_fail) {
        /* Failed ignore: the service logs it and goes on to its real work, so a
         * second external call (or the log line on stderr) must follow. */
        printf("call-%%d %%s\\n", ++calls, name);
        fflush(stdout);
        if (calls >= 2) { printf("PASS %s continued after a failed SIGPIPE ignore\\n"); fflush(stdout); _exit(0); }
        return;
    }
    struct sigaction now;
    if (sigaction(SIGPIPE, NULL, &now)) _exit(3);
    printf("first-call %%s sigpipe=%%s\\n", name, now.sa_handler == SIG_IGN ? "ignored" : "default");
    fflush(stdout);
    raise(SIGPIPE);
    printf("PASS %s survived SIGPIPE\\n");
    fflush(stdout);
    _exit(0);
}
%s
int main(void)
{
    probe_fail = %d;
    if (signal(SIGPIPE, SIG_DFL) == SIG_ERR) return 2;   /* the default a PID 1 service starts with */
    char *argv[] = {"%s"%s, NULL};
    int argc = (int)(sizeof(argv) / sizeof(argv[0])) - 1;
    service_main(argc, argv);
    if (probe_fail) {   /* the stubs return garbage: a service that reached its first call has continued */
        if (!calls) { puts("FAIL the service main returned after a failed SIGPIPE ignore"); return 5; }
        printf("PASS %s continued after a failed SIGPIPE ignore\\n"); return 0;
    }
    puts("FAIL the service main returned before any external call");
    return 4;
}
'''
# A guest-only runtime prototype the host include order hides stays an external call: a stub.
PROBE_OWN = {'probe_fail', 'probe_signal', 'probe_sigaction'}   # defined by the probe itself
COMPILE = ['clang', '-std=gnu17', '-D_GNU_SOURCE', '-O0', '-g', '-w', '-fno-builtin', '-Wno-implicit-function-declaration']


def libc_symbols():
    """Symbols the host C library provides: they stay real."""
    names = set()
    for library in ('libc.so.6', 'libm.so.6'):
        path = subprocess.run(['clang', '-print-file-name=' + library], capture_output=True, text=True,
                              check=True).stdout.strip()
        if not Path(path).is_file():
            continue
        out = subprocess.run(['nm', '-D', '--defined-only', path], capture_output=True, text=True, check=True).stdout
        names |= {line.split()[-1].split('@')[0] for line in out.splitlines() if line.split()}
    return names


class ServiceSigpipeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        missing = [tool for tool in ('clang', 'nm') if not shutil.which(tool)]
        if missing:
            raise unittest.SkipTest('missing ' + ', '.join(missing))
        SCRATCH.mkdir(parents=True, exist_ok=True)
        cls.libc = libc_symbols()

    def run_service(self, name, fail=0):
        source, args = SERVICES[name]
        with tempfile.TemporaryDirectory(prefix=name + '-', dir=SCRATCH) as scratch:
            scratch = Path(scratch)
            wrapper = scratch / 'service.c'
            wrapper.write_text(WRAPPER % (ROOT / source))
            obj = scratch / 'service.o'
            built = subprocess.run([*COMPILE, *INCLUDES, '-I', str((ROOT / source).parent), '-c', str(wrapper), '-o', str(obj)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, name + ': ' + built.stderr[-3000:])
            undefined = subprocess.run(['nm', '-u', str(obj)], capture_output=True, text=True, check=True).stdout
            stubs = sorted({m[1] for m in re.finditer(r'^\s*U (\S+)$', undefined, re.M)} - self.libc - PROBE_OWN)
            self.assertTrue(stubs, name + ': the service calls no module of its own')
            body = ''.join('void %s(void) { probe("%s"); }\n' % (s, s) for s in stubs)
            extra = ''.join(', "%s"' % a for a in args)
            probe = scratch / 'probe.c'
            probe.write_text(PROBE % (name, name, body, fail, name, extra, name))
            binary = scratch / 'service'
            subprocess.run([*COMPILE, '-c', str(probe), '-o', str(scratch / 'probe.o')], check=True,
                           capture_output=True, text=True)
            subprocess.run(['clang', str(obj), str(scratch / 'probe.o'), '-o', str(binary), '-lm'], check=True,
                           capture_output=True, text=True)
            # Its own directory as the working directory: a service main may create paths.
            return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30, cwd=scratch,
                                  env={'PATH': '/usr/bin:/bin'})

    def check_failed_ignore(self, name, calls=1):
        """Owner policy (round 3): a failed SIGPIPE ignore is logged and the service continues."""
        result = self.run_service(name, fail=1)
        output = result.stdout[-2000:] + result.stderr[-2000:]
        self.assertEqual(result.returncode, 0, output)
        self.assertIn('call-%d ' % calls, result.stdout)
        self.assertIn('PASS %s continued after a failed SIGPIPE ignore' % name, result.stdout)
        return result

    def test_failed_ignore_logon(self):
        self.assertIn('call-1 lgn_log_ciuki', self.check_failed_ignore('logon', calls=2).stdout)

    def test_failed_ignore_logon_ui(self):
        self.assertIn('call-1 lgn_log_ciuki', self.check_failed_ignore('logon-ui', calls=2).stdout)

    def test_failed_ignore_accounts(self):
        self.assertIn('call-1 acct_sys_log', self.check_failed_ignore('accounts', calls=2).stdout)

    def test_failed_ignore_registry(self):
        self.assertIn('call-1 acct_sys_log', self.check_failed_ignore('registry', calls=2).stdout)

    def test_failed_ignore_printspool(self):
        self.assertIn('[printspool] start-failed stage=sigpipe', self.check_failed_ignore('printspool').stderr)

    def test_failed_ignore_netshare(self):
        self.assertIn('[netshare] start-failed stage=sigpipe', self.check_failed_ignore('netshare').stderr)

    def check(self, name):
        result = self.run_service(name)
        output = result.stdout[-2000:] + result.stderr[-2000:]
        self.assertNotEqual(result.returncode, -13, name + ' was ended by SIGPIPE: ' + output)
        self.assertEqual(result.returncode, 0, output)
        self.assertRegex(result.stdout, r'first-call \S+ sigpipe=ignored')
        self.assertIn('PASS %s survived SIGPIPE' % name, result.stdout)

    def test_logon(self):
        self.check('logon')

    def test_logon_ui(self):
        self.check('logon-ui')

    def test_accounts(self):
        self.check('accounts')

    def test_registry(self):
        self.check('registry')

    def test_printspool(self):
        self.check('printspool')

    def test_netshare_serve(self):
        self.check('netshare')

    def test_ssh_shell_helper(self):
        self.check('ciuki-shell')

    def test_printspool_notify(self):
        """The spooler's one plain channel (to the desktop) after its peer has gone."""
        with tempfile.TemporaryDirectory(prefix='print-notify-', dir=SCRATCH) as scratch:
            binary = Path(scratch) / 'print-notify'
            subprocess.run(['clang', '-std=gnu17', '-D_GNU_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-macro-redefined',   # ciuki/abi.h after the host headers, as in the image's other host tests
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *INCLUDES,
                            str(ROOT / 'tests/host/print_notify_test.c'), str(ROOT / 'apps/printers/spool_notify.c'),
                            str(ROOT / 'apps/desktop/protocol.c'), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-2000:])
        self.assertIn('PASS printspool notify', result.stdout)
        self.assertEqual(result.stderr.count('[printspool] notify-failed error=32'), 1, result.stderr[-2000:])


if __name__ == '__main__':
    unittest.main()
