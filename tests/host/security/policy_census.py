"""H13 (sec-k08) source-derived policy census.

derive(root) reads the published selectors from the sources, never from this
file: native syscall numbers (abi.h enum ciuki_syscall and CIUKI_SYS_W32),
call-101 operations (the security_syscall switch), call-99 services and
their sub-actions (the call-99 adapters), the call-101 channel services and
operations (channel.c max_op, the LOGON/OWNER/registry protocol headers),
device commands of call 69 (abi.h/input_abi.h command constants) and the VFS
access bits and policy kinds (fs/security_policy.h).

MAP gives each selector exactly one policy class and the test that covers it
as "file" (the file must name the selector's constant) or "file::marker".
check() reports selectors without a mapping, stale mappings and missing
markers; check_defaults() checks that each dispatcher's default denies.
"""
from pathlib import Path
import re

# ---- derivation ------------------------------------------------------------

def _read(root, name):
    return (Path(root) / name).read_text(errors='replace')


def _block(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


def syscalls(root):
    abi = _read(root, 'src/kernel/include/ciuki/abi.h')
    body = _block(abi, 'enum ciuki_syscall {', '};')
    names = re.findall(r'(CIUKI_SYS_\w+)\s*=\s*\d+', body)
    names += re.findall(r'enum ciuki_w32_syscall \{\s*(CIUKI_SYS_W32)\s*=', abi)
    return names


def call101(root):
    sec = _read(root, 'src/kernel/proc/security.c')
    body = _block(sec, 'int security_syscall(struct trap_frame *tf)', '\ndone:')
    body = body[body.index('switch (a.operation)'):]
    ops = set(re.findall(r'case (CIUKI_SECURITY_\w+)', body))
    # fx-sshcmd: operations 19..21 (the REMOTE session) have their own dispatcher.
    remote = _block(sec, 'static int remote_session_call(', '\n}\n')
    ops |= set(re.findall(r'a->operation == (CIUKI_SECURITY_\w+)', remote))
    ops |= {'CIUKI_SECURITY_REMOTE_SESSION_QUERY'} if '/* QUERY */' in remote else set()
    # fx-xf5 round 3: operation 22 (a handed file) has its own dispatcher too.
    ops |= set(re.findall(r'if \(a\.operation == (CIUKI_SECURITY_\w+)\) return service_file_call\(', sec))
    # fx-instacc round 4: operation 23 (the path check as an account) too.
    ops |= set(re.findall(r'if \(a\.operation == (CIUKI_SECURITY_\w+)\) return path_check_call\(', sec))
    # fx-instacc round 5: operation 24 (the restart pins' marking generation) too.
    ops |= set(re.findall(r'if \(a\.operation == (CIUKI_SECURITY_\w+)\) return path_pins_call\(', sec))
    return sorted(ops)


def call99(root):
    sysvc = _read(root, 'src/kernel/proc/syscalls_sysvc.c')
    rec = _read(root, 'src/kernel/proc/syscalls_recovery.c')
    body = _block(sysvc, 'int sysvc_syscall(', '\n}')
    ops = set(re.findall(r'case (CIUKI_RECOVERY_\w+)', body))
    ops |= set(re.findall(r'op [!=]= (CIUKI_RECOVERY_\w+)', rec))
    return sorted(ops)


def call99_actions(root):
    sysvc = _read(root, 'src/kernel/proc/syscalls_sysvc.c')
    jobs = _read(root, 'src/kernel/fs/sysvc_jobs.c')
    out = set(re.findall(r'r\.action [!=]= (CIUKI_SYSTEM_LOG_\w+)', sysvc))
    out |= set(re.findall(r'r\.scope [!=]= (CIUKI_SYSTEM_LOG_\w+)', sysvc))
    out |= set(re.findall(r'r->action [!=]= (CIUKI_DRIVER_PACK_\w+)', sysvc))
    out |= set(re.findall(r'r\.action [!=]= (CIUKI_BOOT_CONFIG_\w+)', sysvc))
    out |= set(re.findall(r'r\.action [!=]= (CIUKI_SYSTEM_SETTING_\w+)', sysvc))
    out |= set(re.findall(r'case (CIUKI_SYSTEM_SETTING_\w+)', jobs))
    components = _read(root, 'src/kernel/proc/syscalls_components.inc')
    out |= set(re.findall(r'r->action\s*[!=]=\s*(CIUKI_COMPONENT_\w+)', components))
    out |= set(re.findall(r'job [!=]= (CIUKI_SYSTEM_JOB_\w+)', jobs))
    out |= set(re.findall(r'r->action\s*[!=]=\s*(CIUKI_SYSTEM_FONT_\w+)', sysvc))
    return sorted(out)


def channel(root):
    """(service, operation) pairs: max_op bounds; servers' names where published."""
    abi = _read(root, 'src/kernel/include/ciuki/abi.h')
    services = {int(v): n for n, v in re.findall(r'#define CIUKI_SECURITY_SERVICE_(AUTH|ACCOUNTS|OWNER|REGISTRY|LOGON|W32SRV|DESKTOP) (\d+)u', abi)}
    ch = _read(root, 'src/kernel/proc/channel.c')
    bounds = re.search(r'static const uint32_t max_op\[\]=\{([^}]*)\}', ch).group(1).split(',')
    bounds = [int(b.strip().rstrip('uU'), 0) for b in bounds]
    out = []
    for number, name in sorted(services.items()):
        limit = bounds[number]
        if limit == 0xffffffff:
            if name == 'REGISTRY':
                proto = _read(root, 'sdk/private/registry_protocol.h')
                for block in re.findall(r'enum \{([^}]*)\}', proto):
                    if 'RB_NATIVE_READ' in block or 'RB_CHECKER_LIST' in block:
                        out += [f'REGISTRY:{n}' for n in re.findall(r'(RB_[A-Z0-9_]+)', block)]
            else:
                out.append(f'{name}:framed')     # passthrough bound: no framed operation is served
        else:
            out += [f'{name}:{op}' for op in range(1, limit + 1)]
    return out


DEVCTL = re.compile(r'#define ((?:AUDIO|MIXER|NET|COM|DISK|INPUT|LPT|MEDIA|CIUKI_SETUP|DISPLAY_GET|SESSION|CIUKI_DIR)_\w+)\s+'
                    r'(0x(?:4[1-9a-d][0-9a-fA-F]{2}|5301|434f01[0-9a-fA-F]{2}|4c5001[0-9a-fA-F]{2}|5354[0-9a-fA-F]{4}))u\b')


def devctl(root):
    text = _read(root, 'src/kernel/include/ciuki/abi.h') + _read(root, 'src/kernel/include/ciuki/input_abi.h')
    return sorted(set(n for n, _ in DEVCTL.findall(text)))


def vfs(root):
    h = _read(root, 'src/kernel/fs/security_policy.h')
    access = re.findall(r'\b(POLICY_[A-Z0-9_]+)=\d+u\b', _block(h, 'enum policy_access {', '};'))
    kinds = re.findall(r'\bPOLICY_[A-Z0-9_]+\b', _block(h, 'enum policy_kind {', '};'))
    return access, kinds


def derive(root):
    access, kinds = vfs(root)
    return {'syscall': syscalls(root), 'call101': call101(root), 'call99': call99(root),
            'call99-action': call99_actions(root), 'channel': channel(root), 'devctl': devctl(root),
            'vfs-access': access, 'vfs-kind': kinds,
            'component-action': re.findall(r'(CP_COMPONENT_(?:REMOVE|ADD))=\d+',
                _read(root, 'apps/control/components.h'))}

# ---- policy classes ---------------------------------------------------------
ANY = 'anyone'                         # public or own-process data, bounded copies
OWN = 'own process/session'            # own fds, memory, threads, children
PATH = 'path policy (VFS access check on the resolved object)'
FD = 'retained description rights (checked at open, O(1) warm)'
GRANT = 'session grant (display/input/audio owner of the live session)'
ADMIN = 'administrator (live credential) or SYSTEM'
SYSTEM = 'SYSTEM role only'
LOGON = 'LOGON role only'
SETUP = 'SYSTEM Setup role in Setup boot'
RESERVED = 'reserved: ENOSYS'
DENY = 'deny'

# ---- the map ----------------------------------------------------------------
PROC = 'tests/host/proc/proc_test.c'
FILES = 'tests/host/proc/files_test.c'
FENF = 'tests/host/security/file_enforcement_test.c'
DESK = 'tests/host/proc/desktop_test.c'
CRED = 'tests/host/security/credentials_test.c'
SVC = 'tests/host/security/system_services_test.c'
DEV = 'tests/host/security/devices_test.c'
H13N = 'tests/host/security/system_services_test.c::H13 native'
H13C = 'tests/host/security/registry_adapter_test.c::H13 channels'
POL = 'tests/host/security/owner_policy_test.c'

LWIP = 'tests/host/lwip/'
MAP = {
    'component-action': {
        'CP_COMPONENT_REMOVE': (ADMIN + '; live query before every file; catalogue-bound SYSTEM mutation and verification',
                                'tests/host/desktop/components_test.c::CP_COMPONENT_REMOVE'),
        'CP_COMPONENT_ADD': (ADMIN + '; matching catalogue and checked CD hashes; SYSTEM mutation and verification',
                             'tests/host/desktop/components_test.c::CP_COMPONENT_ADD'),
    },
    'syscall': {
        'CIUKI_SYS_EXIT': (OWN + ' (F0)', PROC + '::task_exit'),
        'CIUKI_SYS_YIELD': (OWN + ' (F0)', 'tests/host/proc/report_routing_test.c::task_yield'),
        'CIUKI_SYS_DEBUG_WRITE': (OWN + ' (F0, bounded copy)', 'tests/host/test_report_routing.py::src/kernel/core/syscall.c'),
        'CIUKI_SYS_PROBE_REPORT': (OWN + ' (F0, controller framing)', 'tests/host/test_report_routing.py::src/kernel/core/syscall.c'),
        'CIUKI_SYS_SLEEP_MS': (OWN + ' (F0, bounded)', 'tests/host/proc/signal_test.c::CIUKI_SYS_SLEEP_MS'),
        'CIUKI_SYS_PROBE_QUERY': (OWN + ' (F0, own test request)', 'tests/host/test_report_routing.py::src/kernel/core/syscall.c'),
        **{f'CIUKI_SYS_RESERVED_{n}': (RESERVED, H13N + '::unknown syscall') for n in range(6, 16)},
        'CIUKI_SYS_SPAWN': (OWN + '; the child inherits, never elevates (k01)', CRED + '::proc_spawn'),
        'CIUKI_SYS_WAITPID': (OWN + ' (children)', PROC + '::proc_waitpid'),
        'CIUKI_SYS_GETPID': (ANY, PROC + '::->pid'),
        'CIUKI_SYS_GETPPID': (ANY, PROC + '::ppid'),
        'CIUKI_SYS_THREAD_CREATE': (OWN, PROC + '::proc_thread_create'),
        'CIUKI_SYS_THREAD_EXIT': (OWN, PROC + '::proc_thread_exit'),
        'CIUKI_SYS_TLS_SET': (OWN, PROC + '::proc_tls_set'),
        'CIUKI_SYS_WAIT_WORD': (OWN + ' (own memory)', PROC + '::proc_wait_word'),
        'CIUKI_SYS_WAKE_WORD': (OWN + ' (own memory)', 'tests/host/native_samples_host.c::CIUKI_SYS_WAKE_WORD'),
        'CIUKI_SYS_MMAP': (OWN + ' (W^X)', PROC + '::ua_mmap'),
        'CIUKI_SYS_MUNMAP': (OWN, PROC + '::ua_munmap'),
        'CIUKI_SYS_MPROTECT': (OWN + ' (W^X)', PROC + '::ua_mprotect'),
        'CIUKI_SYS_BRK': (OWN, PROC + '::ua_brk'),
        'CIUKI_SYS_OPEN': (PATH, FENF),
        'CIUKI_SYS_READ': (FD, FENF),
        'CIUKI_SYS_WRITE': (FD, FENF),
        'CIUKI_SYS_PREAD': (FD, H13N + '::CIUKI_SYS_PREAD'),
        'CIUKI_SYS_PWRITE': (FD, H13N + '::CIUKI_SYS_PWRITE'),
        'CIUKI_SYS_LSEEK64': (FD, FILES),
        'CIUKI_SYS_CLOSE': (OWN, FENF),
        'CIUKI_SYS_FSTAT': (FD, FILES),
        'CIUKI_SYS_STAT': (PATH + ' (read)', H13N + '::CIUKI_SYS_STAT'),
        'CIUKI_SYS_GETDENTS': (FD + ' (filtered listing)', FENF),
        'CIUKI_SYS_MKDIR': (PATH + ' (add)', FENF),
        'CIUKI_SYS_RMDIR': (PATH + ' (remove)', FENF),
        'CIUKI_SYS_RENAME': (PATH + ' (both endpoints)', FENF),
        'CIUKI_SYS_UNLINK': (PATH + ' (remove)', FENF),
        'CIUKI_SYS_DUP': (OWN + '; rights never grow', FILES + '::file_dup'),
        'CIUKI_SYS_DUP2': (OWN + '; rights never grow', FILES + '::dup2'),
        'CIUKI_SYS_FCNTL': (OWN + '; rights never grow', FILES + '::file_fcntl'),
        'CIUKI_SYS_FSYNC': (FD, FILES),
        'CIUKI_SYS_FTRUNCATE': (FD + ' (write)', FENF),
        'CIUKI_SYS_GETCWD': (OWN, FILES),
        'CIUKI_SYS_CHDIR': (PATH + ' (traverse)', H13N + '::CIUKI_SYS_CHDIR'),
        'CIUKI_SYS_CLOCK_GETTIME': (ANY, FILES + '::file_clock'),
        'CIUKI_SYS_NANOSLEEP': (ANY, FILES),
        'CIUKI_SYS_SIGACTION': (OWN, 'tests/host/proc/signal_test.c::sigaction'),
        'CIUKI_SYS_SIGPROCMASK': (OWN, 'tests/host/proc/signal_test.c::proc_sigprocmask'),
        'CIUKI_SYS_KILL': ('own uid/session or administrator; PID 1, SYSTEM and desktop groups protected (k04)', 'tests/host/proc/signal_test.c::proc_signal_kill'),
        'CIUKI_SYS_SIGRETURN': (OWN, 'tests/host/proc/signal_test.c::proc_signal_sigreturn'),
        'CIUKI_SYS_UNAME': (ANY, FILES),
        'CIUKI_SYS_SURFACE_CREATE': (OWN, DESK + '::surface_create'),
        'CIUKI_SYS_SURFACE_MAP': (OWN, DESK + '::surface_create'),
        'CIUKI_SYS_SURFACE_INFO': (OWN, DESK),
        'CIUKI_SYS_SURFACE_REOPEN': ('own complete writable surface mapping only; foreign/read-only/partial refused', DESK),
        'CIUKI_SYS_PRIORITY': ('own threads; other native process: same user or administrator, SYSTEM for SYSTEM, never PID 1; raise above normal: administrator; reads public; compositor/device class kept (fx-threadprio)', PROC + '::test_priority'),
        'CIUKI_SYS_PRESENT': (GRANT, DESK + '::present'),
        'CIUKI_SYS_INPUT_READ': (GRANT, DESK + '::input_read'),
        'CIUKI_SYS_CHANNEL_PAIR': (OWN, DESK + '::channel_pair'),
        'CIUKI_SYS_CHANNEL_SEND': (OWN + '; framed service peers retained (k01)', H13C + '::acct_sys_channel_send'),
        'CIUKI_SYS_CHANNEL_RECV': (OWN, DESK + '::channel_recv'),
        'CIUKI_SYS_THREAD_JOIN': (OWN, PROC + '::proc_thread_join'),
        'CIUKI_SYS_THREAD_DETACH': (OWN, PROC + '::proc_thread_detach'),
        'CIUKI_SYS_DISPLAY_INFO': (ANY + ' (copied inventory)', DESK + '::display_info'),
        'CIUKI_SYS_THREAD_KILL': (OWN, 'tests/host/proc/signal_test.c::proc_signal_thread_kill'),
        'CIUKI_SYS_DEVCTL': ('per device command (devctl family)', DEV),
        'CIUKI_SYS_PROC_LIST': (ANY + ' (bounded nonsecret summaries)', PROC + '::proc_list('),
        'CIUKI_SYS_PROC_TERMINATE': ('own uid/session or administrator; PID 1/SYSTEM/desktop group protected', H13N + '::CIUKI_SYS_PROC_TERMINATE'),
        'CIUKI_SYS_DOSVM': ('own session VM: capability, owner key and immutable uid/session (k05)', 'tests/host/dosvm_test.c::CIUKI_DOSVM_'),
        # sec-k08b K8-7: POLICY is the user's disk timer, not machine settings.
        'CIUKI_SYS_POWER': ('actions: live session or SYSTEM logon; disk POLICY administrator or live session desktop; machine settings administrator via call99', 'tests/host/security/power_policy_test.c::power_record_call'),
        'CIUKI_SYS_DISPLAY': (GRANT + '; machine defaults administrator', DESK),
        'CIUKI_SYS_LAUNCH_MARK': ('status anyone; markers own-session compositor/child', 'tests/host/proc/launch_test.c::proc_launch_mark'),
        'CIUKI_SYS_DEVICES': (ANY + ' (copied inventory)', 'tests/host/devices_test.c::devices_query'),
        'CIUKI_SYS_DISPLAY_ACCEL': (GRANT, DESK),
        'CIUKI_SYS_SOCKET': ('own socket/session; no low-port privilege', LWIP + 'stack_test.c'),
        'CIUKI_SYS_BIND': ('own socket/session; no low-port privilege', LWIP + 'amendment.inc'),
        'CIUKI_SYS_CONNECT': ('own socket/session', LWIP + 'amendment.inc'),
        'CIUKI_SYS_LISTEN': ('own socket/session', 'tests/host/win32/offline_test.c'),
        'CIUKI_SYS_ACCEPT': ('own socket/session', LWIP + 'stack_test.c'),
        'CIUKI_SYS_SENDTO': ('own socket/session', LWIP + 'stack_test.c'),
        'CIUKI_SYS_RECVFROM': ('own socket/session', LWIP + 'stack_test.c'),
        'CIUKI_SYS_SHUTDOWN': ('own socket/session', 'tests/host/win32/offline_test.c'),
        'CIUKI_SYS_SOCKNAME': ('own socket/session', LWIP + 'amendment.inc'),
        'CIUKI_SYS_SOCKOPT': ('own socket/session', LWIP + 'amendment.inc'),
        'CIUKI_SYS_POLL': ('own descriptors', LWIP + 'sdk_test.c'),
        'CIUKI_SYS_RESOLVE4': ('own resolver request', LWIP + 'sdk_test.c'),
        'CIUKI_SYS_NETCTL': ('GET anyone; SET/RENEW/RELEASE administrator (k04)', LWIP + 'netctl.inc'),
        'CIUKI_SYS_GETENTROPY': (ANY + '; EAGAIN unseeded', LWIP + 'sdk_test.c'),
        'CIUKI_SYS_W32': ('Win32 personality; per-family checks (k06)', 'tests/host/security/win32_isolation_test.inc::H13 win32'),
        'CIUKI_SYS_TIME': ('GET anyone; SET_ZONE/LOCAL/UTC/ACKNOWLEDGE administrator (k04)', 'tests/host/proc/localtime_test.c::CIUKI_TIME_SET_ZONE'),
        'CIUKI_SYS_FILE_INFO': (PATH + ' (GET read, SET metadata)', H13N + '::CIUKI_SYS_FILE_INFO'),
        'CIUKI_SYS_RECOVERY': ('per service (call99 family)', SVC),
        'CIUKI_SYS_NET_INFO': ('config/stats/routes anyone; sockets filtered by uid/session (k04)', LWIP + 'raw.inc'),
        'CIUKI_SYS_SECURITY': ('per operation (call101 family)', SVC),
        # fx-bc-ax8 round 4: one global \\.\pipe\ namespace as in NT (no per-session
        # pipe namespace); each end is bound to the subject that opened it.
        'CIUKI_SYS_NPIPE': ('live process; global pipe names; own ends only', 'tests/host/proc/npipe_test.c::npipe_security'),
        # fx-gap61 w32r3: one global \\.\mailslot\ namespace as in Windows; each end is
        # bound to the subject that opened it (reader: server end, writers: client ends).
        'CIUKI_SYS_MAILSLOT': ('live process; global mailslot names; own ends only', 'tests/host/proc/mailslot_test.c::mailslot_security'),
        # fx-kmod K1 (KM13): the driver control request; the kernel owns the request after submission.
        'CIUKI_SYS_DRIVER_CONTROL': ('administrator or SYSTEM (as call99 SETTING); QUERY/CANCEL the same', 'tests/host/kmod_request_test.c::kmod_request_call'),
        # fx-ndis round 31 (lead decision 4): an NDIS driver's NdisMRegisterDevice control device;
        # handles are bound to the opening process (EBADF for any other) and closed at its exit.
        'CIUKI_SYS_NDIS_DEVICE': ('administrator or SYSTEM (as call 106); handles bound to the opening process',
                                  'tests/host/ndis/r31_control_device.inc::r31_ioctl(k,8,buffered,in,2,out,2,&io)==-EBADF'),
        'CIUKI_SYS_ISA_DEVICE': ('any live process: copied inventory/Resources reads; live administrator or SYSTEM: forced/automatic boot settings',
                               'tests/host/ndis/isa_syscall_test.c::main'),
        # fx-cardbus: the PC Card sockets; Stop as USB safe removal (lead decision, round 2 item 4).
        'CIUKI_SYS_PCCARD': ('QUERY any live process; STOP the interactive session or SYSTEM (as USB safe removal)', 'tests/host/pcmcia/syscall_test.c::STOP for the interactive session or SYSTEM'),
        'CIUKI_SYS_BLOCK_JOB': ('private invocation grant: only the kernel-selected worker task; bounded journal I/O, revoked on completion',
                                'tests/host/security/resize_helper_test.inc::test_resize_helper'),
    },
    'call101': {
        'CIUKI_SECURITY_QUERY_SELF': (ANY, CRED + '::security_args(1)'),
        'CIUKI_SECURITY_QUERY_PROCESS': ('own uid and session, administrator, or SYSTEM; never SYSTEM targets', H13N + '::CIUKI_SECURITY_QUERY_PROCESS'),
        'CIUKI_SECURITY_QUERY_PEER': ('holder of the live endpoint', CRED + '::security_args(3)'),
        'CIUKI_SECURITY_SESSION_CREATE': (LOGON, H13N + '::CIUKI_SECURITY_SESSION_CREATE'),
        'CIUKI_SECURITY_SPAWN_CREDENTIAL': (LOGON, H13N + '::CIUKI_SECURITY_SPAWN_CREDENTIAL'),
        'CIUKI_SECURITY_SESSION_END': (LOGON, H13N + '::CIUKI_SECURITY_SESSION_END'),
        'CIUKI_SECURITY_SESSION_QUERY': ('own session, LOGON or SYSTEM', CRED + '::security_args(7)'),
        'CIUKI_SECURITY_SESSION_LAUNCH': (LOGON, H13N + '::CIUKI_SECURITY_SESSION_LAUNCH'),
        'CIUKI_SECURITY_LAUNCH_POLL': (LOGON, H13N + '::CIUKI_SECURITY_LAUNCH_POLL'),
        'CIUKI_SECURITY_SECURE_ENTER': (LOGON, H13N + '::CIUKI_SECURITY_SECURE_ENTER'),
        'CIUKI_SECURITY_SECURE_LEAVE': (LOGON + '; one-use cookie', H13N + '::CIUKI_SECURITY_SECURE_LEAVE'),
        'CIUKI_SECURITY_SERVICE_CONNECT': ('fixed role endpoints (security_service_allowed); peer retained', H13C + '::CIUKI_SECURITY_SERVICE_CONNECT'),
        'CIUKI_SECURITY_SERVICE_ACCEPT': ('the registered server role', CRED + '::extended_call(server,13'),
        'CIUKI_SECURITY_SERVICE_CANCEL': ('the requesting endpoint, before first dequeue', CRED + '::extended_call(t,14'),
        'CIUKI_SECURITY_SERVICE_LISTEN': ('the registered server role; readiness re-checks the role (fx-acceptwake)', CRED + '::extended_call(at,15'),
        'CIUKI_SECURITY_REGISTRY_CACHE_QUERY': ('any live process; no session id, no flags; reports the registry cache readiness bits (fx-regcache)',
                                                'tests/host/security/registry_adapter_test.c::CIUKI_SECURITY_REGISTRY_CACHE_QUERY'),
        'CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH': ('SYSTEM role with a registry cache bit only; begin/commit pair, EBUSY while writing (fx-regcache)',
                                                  'tests/host/security/registry_adapter_test.c::CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH'),
        'CIUKI_SECURITY_SPAWN_REMOTE': ('SYSTEM hops of the SSH service lineage only; sessionless Administrators+Users template of the authenticated uid; pipe-only fd map; audited (fx-ota ssh); session_id: a REMOTE session of the calling connection only (fx-sshcmd)',
                                        CRED + '::test_security_remote_spawn'),
        # fx-sshcmd (docs/design/ssh-admin.md 5.7): the REMOTE logon session.
        'CIUKI_SECURITY_REMOTE_SESSION_CREATE': ('SYSTEM process of the SSH service lineage; sessionless Administrators+Users template, account checked in the store; one per connection, CIUKI_SECURITY_REMOTE_SESSION_MAX in all; audited',
                                                 CRED + '::test_security_remote_session'),
        'CIUKI_SECURITY_REMOTE_SESSION_END': ('the creating connection, LOGON or PID 1; SIGTERM then SIGKILL after the grace; audited',
                                              CRED + '::remote_end_call'),
        'CIUKI_SECURITY_REMOTE_SESSION_QUERY': ('own session, administrator or SYSTEM; reports the ACTIVE console session and its user',
                                                CRED + '::remote_query_call'),
        # fx-xf5 round 3: an open file handed over a service link (RegLoadKey's hive in the caller's context).
        'CIUKI_SECURITY_SERVICE_FILE': ('GIVE: the client end of a live service link, its own local regular file only; TAKE: the server end of the accepted link; the description keeps its opener rights (sec-k03)',
                                        'tests/host/security/registry_adapter_test.c::CIUKI_SECURITY_SERVICE_FILE'),
        # fx-instacc round 4: the kernel's resolved decision for a path as an account (the registry broker's WININIT/RunOnce work).
        'CIUKI_SECURITY_PATH_CHECK': ('a live SYSTEM process with the REGISTRY role only; decision only as the given account with its committed profile (never uid 0), no grant, no retained subject; PIN fences the granted object against every other caller',
                                      'tests/host/security/file_enforcement_test.c::CIUKI_SECURITY_PATH_CHECK'),
        # fx-instacc round 5 (D2): the restart pins' marking generation.
        'CIUKI_SECURITY_PATH_PINS': ('a live SYSTEM process with the REGISTRY role only; BEGIN/COMMIT release pins the broker no longer marks, nothing else',
                                     'tests/host/security/file_enforcement_test.c::CIUKI_SECURITY_PATH_PINS'),
    },
    'call99': {
        'CIUKI_RECOVERY_STATUS': (ANY + '; authority bit from the credential', DEV),
        'CIUKI_RECOVERY_REPORT': (ANY, DEV),
        'CIUKI_RECOVERY_SCAN_PROGRESS': (ANY + '; Skip/Start require administrator and storage broker permission', DEV),
        # fx-hangdiag: the previous start's end and this start's lockup counts (read-only).
        'CIUKI_RECOVERY_HANG': (ANY + '; read-only report of the hang detectors (fx-hangdiag)', DEV),
        # fx-hangdiag2: the qualification's deliberate lockup; storage stopped first, ENODEV without an armed TCO.
        'CIUKI_RECOVERY_HANG_PROVOKE': (ADMIN + '; deliberate lockup ended by the TCO reset (fx-hangdiag2)', DEV),
        'CIUKI_RECOVERY_TASK_DUMP': (ADMIN + '; Administrators membership or uid 0 with session id 0; task-state dump (fx-hungdump)', DEV),
        'CIUKI_RECOVERY_SET': (ADMIN, DEV),
        'CIUKI_RECOVERY_ENABLE': (ADMIN, DEV),
        'CIUKI_RECOVERY_SCANDISK': (ADMIN + '; system volume through the SYSTEM broker', DEV),
        'CIUKI_RECOVERY_BOOT_CONFIG': (ADMIN, SVC),
        'CIUKI_RECOVERY_LOG': ('per action/scope', SVC),
        'CIUKI_RECOVERY_DRIVER_PACK': (ADMIN, SVC),
        'CIUKI_RECOVERY_SFC_RESTORE': (ADMIN, SVC),
        'CIUKI_RECOVERY_COMPONENT': (ADMIN + '; SYSTEM catalogue-bound mutation and verification state', SVC),
        'CIUKI_RECOVERY_JOB': ('any live session subject or SYSTEM', SVC),
        'CIUKI_RECOVERY_SETTING': (ADMIN, SVC),
        'CIUKI_RECOVERY_FONT': (ADMIN + '; frozen caller source, fixed install store, protected system fonts', SVC + '::test_fonts'),
        # fx-census: fx-ota update packages; every action (STATUS too) checked by sysvc_admin before the agent runs.
        'CIUKI_RECOVERY_UPDATE': (ADMIN + '; every action, STATUS included; package read as the caller (fx-ota); STAGE refuses any '
                                  'path inside /System/Update/Cache (fx-updatedist round 3: the download is staged only by op 18 STAGE)',
                                  SVC + '::test_census_refusals'),
        # fx-updatedist: the Automatic Updates download cache and accepted feeds in the sealed /System/Update.
        'CIUKI_RECOVERY_UPDATE_CACHE': ('INFO: ' + ANY + '; FEED/BEGIN/WRITE/CLEAR: ' + ADMIN + ', or a live session member of Users who is not a Guest; '
                                        'STAGE: ' + ADMIN + '; only the configured channel, update-key-signed feeds (no lower sequence), at BEGIN only '
                                        'the package the accepted feed offers to this computer, verified when complete; STAGE only the expected package '
                                        'the feed still offers, under the update flag; CLEAR of a complete offered download: ' + ADMIN + '; '
                                        'REPAIR of a damaged record of accepted feeds: ' + ADMIN + '; FEED refuses an expired feed by the valid kernel '
                                        'clock; a damaged record keeps a sequence floor (fx-updatedist)',
                                        SVC + '::test_update_cache_admission'),
    },
    'call99-action': {
        'CIUKI_SYSTEM_FONT_INSTALL': (ADMIN, SVC + '::test_fonts'),
        'CIUKI_SYSTEM_FONT_CHECK': (ADMIN, SVC + '::test_fonts'),
        'CIUKI_SYSTEM_FONT_REMOVE': (ADMIN, SVC + '::test_fonts'),
        'CIUKI_SYSTEM_FONT_NOTIFY': (ADMIN, SVC + '::test_fonts'),
        'CIUKI_SYSTEM_FONT_AUTHORIZE': (ADMIN, SVC + '::test_fonts'),

        'CIUKI_BOOT_CONFIG_SET': (ADMIN, SVC),
        'CIUKI_SYSTEM_LOG_LIST': ('MACHINE administrator; USER own profile', SVC),
        'CIUKI_SYSTEM_LOG_READ': ('MACHINE administrator; USER own profile', SVC),
        'CIUKI_COMPONENT_REMOVE': (ADMIN + '; sealed catalogue, preserve modified files, SYSTEM verification update', SVC),
        'CIUKI_COMPONENT_ADD': (ADMIN + '; source read as caller, sealed size/hash, SYSTEM verification update', SVC),
        'CIUKI_SYSTEM_LOG_APPEND': ('MACHINE administrator (SCANDISK/SFC only); USER own profile', SVC),
        'CIUKI_SYSTEM_LOG_REPLACE': ('USER own profile; MACHINE never', SVC),
        'CIUKI_SYSTEM_LOG_MACHINE': (ADMIN, SVC),
        'CIUKI_SYSTEM_LOG_USER': ('own profile (kernel-resolved)', SVC),
        'CIUKI_DRIVER_PACK_INSTALL': (ADMIN, SVC),
        'CIUKI_DRIVER_PACK_REMOVE': (ADMIN, SVC),
        'CIUKI_SYSTEM_JOB_STARTUP_REPORT': ('any live session subject or SYSTEM', SVC),
        'CIUKI_SYSTEM_SETTING_SET': (ADMIN, SVC),
        'CIUKI_SYSTEM_SETTING_HWPROFILES': (ADMIN, SVC),
        'CIUKI_SYSTEM_SETTING_PERFORMANCE': (ADMIN, SVC),
        'CIUKI_SYSTEM_SETTING_ACCEL_RETRY': (ADMIN, SVC),
        'CIUKI_SYSTEM_SETTING_CLOCK': (ADMIN + ' (sec-k08, S2-5)', SVC),
        'CIUKI_SYSTEM_SETTING_IPX_FRAME': (ADMIN, SVC + '::test_settings'),
        'CIUKI_SYSTEM_SETTING_POWER': (ADMIN + ' (sec-k08, U4-6)', SVC),
        # fx-census: physical CiukiDOS boot inputs and the update trial configuration (sysvc_setting_set).
        'CIUKI_SYSTEM_SETTING_DOS_CONFIG': (ADMIN + '; sealed /System/DOS/CONFIG.SYS', SVC + '::CIUKI_SYSTEM_SETTING_DOS_CONFIG,"FILES=99'),
        'CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC': (ADMIN + '; sealed /System/DOS/AUTOEXEC.BAT', SVC + '::CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC,"CALL C:\\\\EVIL'),
        'CIUKI_SYSTEM_SETTING_DOS_BOOT': (ADMIN + '; sealed one-shot DOSBOOT.CFG', SVC + '::setting(refused[i],CIUKI_SYSTEM_SETTING_DOS_BOOT'),
        'CIUKI_SYSTEM_SETTING_TRIAL': (ADMIN + '; trial.cfg read by update_boot.c (fx-ota)', SVC + '::setting(refused[i],CIUKI_SYSTEM_SETTING_TRIAL'),
        # fx-agpport: the 3D hardware-path switches read at boot by system_settings.c.
        'CIUKI_SYSTEM_SETTING_DISPLAY3D': (ADMIN + '; display3d.cfg read by system_settings.c (fx-agpport)', SVC + '::setting(refused[i],CIUKI_SYSTEM_SETTING_DISPLAY3D'),
        # fx-hangdiag2: the hang detectors' switches read at boot by system_settings.c.
        'CIUKI_SYSTEM_SETTING_WATCHDOG': (ADMIN + '; watchdog.cfg read by system_settings.c (fx-hangdiag2)', SVC + '::setting(refused[i],CIUKI_SYSTEM_SETTING_WATCHDOG'),
        # fx-cardbus round 2: the PC Card Global Settings read at boot by system_settings.c.
        'CIUKI_SYSTEM_SETTING_PCCARD': (ADMIN + '; pccard.cfg read by system_settings.c (fx-cardbus)', SVC + '::setting(refused[i],CIUKI_SYSTEM_SETTING_PCCARD'),
        # fx-updatedist: the Automatic Updates settings read by the per-session agent.
        'CIUKI_SYSTEM_SETTING_UPDATES': (ADMIN + '; update.cfg read by the Automatic Updates agent (fx-updatedist)', SVC + '::setting(refused[i],CIUKI_SYSTEM_SETTING_UPDATES'),
    },
}

# Channel services (call-101 SERVICE_CONNECT, framed by channel.c). Connect
# rules: security.c security_service_allowed; per-operation role/authority
# checks are the servers' (ACCOUNT, OWNER, LOGON coordinator, registry broker).
ACC = 'tests/host/security/accounts_test.c'
LGN = 'tests/host/security/logon_service_test.c'
OWN_T = 'tests/host/security/system_owner_test.c'
AUTH_ROLE = 'connect: SYSTEM LOGON/LOGON_UI only; '
ACCOUNTS_ROLE = 'connect: anyone; '
OWNER_ROLE = 'connect: SYSTEM ACCOUNT/Setup only; '
LOGON_ROLE = 'connect: SYSTEM LOGON_UI/ACCOUNT or the session DESKTOP; '
MAP['channel'] = {
    'AUTH:1': (AUTH_ROLE + 'LIST (public names)', 'tests/host/security/fake.c::ACCT_LIST'),
    'AUTH:2': (AUTH_ROLE + 'AUTH with a LOGON challenge', ACC + '::ACCT_AUTH'),
    'AUTH:3': (AUTH_ROLE + 'UNLOCK of the locked session owner', ACC + '::ACCT_UNLOCK'),
    'AUTH:4': (AUTH_ROLE + 'ENROLL_VERIFY', ACC + '::ACCT_ENROLL_VERIFY'),
    'AUTH:5': (AUTH_ROLE + 'BEGIN/CHALLENGE (LOGON relay)', 'tests/host/security/round2_test.c::ACCT_CHALLENGE'),
    'AUTH:6': (AUTH_ROLE + 'AUTOLOGON (ready tuple only)', ACC + '::ACCT_AUTOLOGON'),
    'AUTH:7': (AUTH_ROLE + 'ENROLL_PLAN', 'tests/host/security/round2_test.c::ACCT_ENROLL_PLAN'),
    'AUTH:8': (AUTH_ROLE + 'ENROLL_SOURCE (LOGON)', 'tests/host/security/account_controls_test.inc::ENROLL_SOURCE'),
    'ACCOUNTS:1': (ACCOUNTS_ROLE + 'LOOKUP (public)', 'tests/host/security/fake.c::ACCT_LOOKUP'),
    'ACCOUNTS:2': (ACCOUNTS_ROLE + 'own PASSWORD with the old one', ACC + '::ACCT_PASSWORD'),
    'ACCOUNTS:3': (ACCOUNTS_ROLE + 'CREATE: administrator', ACC + '::h13_accounts'),
    'ACCOUNTS:4': (ACCOUNTS_ROLE + 'UPDATE: administrator; own picture only for others (U4-5)', ACC + '::h13_accounts'),
    'ACCOUNTS:5': (ACCOUNTS_ROLE + 'DELETE: administrator, never self/built-in', ACC + '::h13_accounts'),
    'ACCOUNTS:6': (ACCOUNTS_ROLE + 'LIST (filtered)', 'tests/host/security/fake.c::ACCT_LIST'),
    'ACCOUNTS:7': (ACCOUNTS_ROLE + 'STATUS of the caller\'s own operation id', 'tests/host/security/round2_test.c::ACCT_STATUS'),
    'ACCOUNTS:8': (ACCOUNTS_ROLE + 'PROFILE: own, administrator, LOGON', ACC + '::ACCT_PROFILE'),
    'ACCOUNTS:9': (ACCOUNTS_ROLE + 'RESERVE (durable operation id)', 'tests/host/security/fake.c::ACCT_RESERVE'),
    **{f'OWNER:{n}': (OWNER_ROLE + name, POL + '::' + name) for n, name in enumerate(
        ('OWNER_PREPARE', 'OWNER_COMMIT', 'OWNER_ABORT', 'OWNER_STATUS', 'OWNER_CHECKPOINT', 'OWNER_COMPACT',
         'OWNER_RESERVE'), 1)},
    **{f'OWNER:{n}': (OWNER_ROLE + name + ' (ACCOUNT\'s binding queries)', OWN_T + '::query operations') for n, name in enumerate(
        ('OWNER_IDENTITY', 'OWNER_GENERATION', 'OWNER_BINDING', 'OWNER_ROOT_OCCUPIED', 'OWNER_SNAPSHOT',
         'OWNER_RECOVER_ORPHANS', 'OWNER_CHECKPOINT_FLOOR'), 8)},
    'LOGON:1': (LOGON_ROLE + 'AUTH_OUTCOME: ACCOUNT only', LGN + '::AUTH_OUTCOME'),
    'LOGON:2': (LOGON_ROLE + 'LOCK_EVENT: LOGON_UI only', LGN + '::LGN_OP_LOCK_EVENT'),
    'LOGON:3': (LOGON_ROLE + 'POWER_EVENT: LOGON_UI only', LGN + '::LGN_OP_POWER_EVENT'),
    'LOGON:4': (LOGON_ROLE + 'BEGIN_AUTH: LOGON_UI only', LGN + '::LGN_OP_BEGIN_AUTH'),
    'LOGON:5': (LOGON_ROLE + 'SESSION_LOCK: same-session DESKTOP only', LGN + '::LGN_OP_SESSION_LOCK'),
    'LOGON:6': (LOGON_ROLE + 'SUBMIT_AUTH: LOGON_UI only', LGN + '::LGN_OP_SUBMIT_AUTH'),
    'LOGON:7': (LOGON_ROLE + 'ENROLL_PLAN: LOGON_UI only', 'tests/host/security/logon_ui_test.c::LGN_OP_ENROLL_PLAN'),
    'LOGON:8': (LOGON_ROLE + 'UI_STATE: LOGON_UI only', LGN + '::LGN_OP_UI_STATE'),
    'LOGON:9': (LOGON_ROLE + 'SESSION_EVENT: same-session DESKTOP only', LGN + '::LGN_OP_SESSION_EVENT'),
    'LOGON:10': (LOGON_ROLE + 'ENROLL_SOURCE relay: LOGON_UI only', 'tests/host/security/logon_ui_test.c::LGN_OP_ENROLL_SOURCE'),
    'REGISTRY:RB_NATIVE_READ': ('connect: anyone; machine roots readable, Users root the caller\'s own', 'tests/host/security/registry_adapter_test.c::RB_NATIVE_READ'),
    'REGISTRY:RB_NATIVE_PAGE': ('anyone (as READ)', 'tests/host/security/win32_broker_test.c::RB_NATIVE'),
    'REGISTRY:RB_NATIVE_BEGIN': (ADMIN + '; never the Users root', H13C + '::RB_NATIVE_BEGIN'),
    'REGISTRY:RB_NATIVE_PART': (ADMIN + '; never the Users root', H13C + '::RB_NATIVE_PART'),
    'REGISTRY:RB_NATIVE_COMMIT': (ADMIN + ', rechecked at commit', H13C + '::RB_NATIVE_COMMIT'),
    'REGISTRY:RB_NATIVE_ABORT': ('own staged stream', 'tests/host/security/registry_adapter_test.c::RB_NATIVE_BEGIN'),
    'REGISTRY:RB_MACHINE_ID': (ANY + ' (machine SID, volume, account generation)', 'tests/host/win32/wine/h1_transport.c::RB_MACHINE_ID'),
    'REGISTRY:RB_WIN32': ('HKCU own hive; HKLM writes administrator; HKU other users denied (k06)', 'tests/host/security/win32_broker_test.c::RB_WIN32'),
    'REGISTRY:RB_WIN32_BEGIN': ('as RB_WIN32 (staged)', 'tests/host/win32/service_transport_test.c::RB_WIN32_COMMIT'),
    'REGISTRY:RB_WIN32_PART': ('as RB_WIN32 (staged)', 'tests/host/win32/service_transport_test.c::RB_WIN32_COMMIT'),
    'REGISTRY:RB_WIN32_COMMIT': ('as RB_WIN32', 'tests/host/win32/service_transport_test.c::RB_WIN32_COMMIT'),
    'REGISTRY:RB_WIN32_READ': ('own staged reply', 'tests/host/win32/service_transport_test.c::RB_WIN32_READ'),
    'REGISTRY:RB_CHECKER_LIST': (ADMIN, 'tests/host/security/registry_checker_test.c::RB_CHECKER_LIST'),
    'REGISTRY:RB_CHECKER_BACKUP': (ADMIN, 'tests/host/security/registry_checker_test.c::RB_CHECKER_BACKUP'),
    'REGISTRY:RB_CHECKER_RESTORE': (ADMIN + '; applied at the broker\'s next start', 'tests/host/security/registry_checker_test.c::RB_CHECKER_RESTORE'),
    'REGISTRY:RB_CHECKER_FIX': (ADMIN, 'tests/host/security/registry_checker_test.c::FIX'),
    'REGISTRY:RB_CHECKER_DAILY': ('any session (SYSTEM job, once a day)', 'tests/host/security/registry_checker_test.c::RB_CHECKER_DAILY'),
    'REGISTRY:RB_CHECKER_STATUS': ('any session', 'tests/host/security/registry_checker_test.c::RB_CHECKER_STATUS'),
    'W32SRV:framed': ('connect: own session only (same credential); no framed operation is served', H13C + '::CIUKI_SECURITY_SERVICE_W32SRV'),
    # fx-sshcmd: the same-user console bridge; served by the console desktop.
    'DESKTOP:framed': ('connect: a member of the console session or of a REMOTE session of the console user only; refusals audited; the desktop defines its operations',
                       CRED + '::CIUKI_SECURITY_SERVICE_DESKTOP'),
}

# Device commands (call 69). Rights on the open device fd are always required.
AUD = 'tests/host/audio/audio_test.c'
MED = DEV
MAP['devctl'] = {
    # fx-census: endpoint selection is per open description (capture: read-only fd; playback/MIDI: own unconfigured stream).
    'AUDIO_CAPTURE_SELECT': ('own description (capture fd, before reservation)', AUD + '::AUDIO_CAPTURE_SELECT'),
    'AUDIO_PLAYBACK_SELECT': ('own stream (audio fd, before configuration)', AUD + '::AUDIO_PLAYBACK_SELECT'),
    'AUDIO_MIDI_SELECT': ('own stream (audio fd, before the first byte)', 'tests/host/audio/second_set_test.inc::AUDIO_MIDI_SELECT'),
    **{n: ('own stream (audio fd); capture exclusive', AUD + '::' + n) for n in (
        'AUDIO_GET_CAPS', 'AUDIO_SET_FORMAT', 'AUDIO_GET_STATUS', 'AUDIO_SET_GAIN', 'AUDIO_DRAIN', 'AUDIO_RESET',
        'AUDIO_REFILL_READ', 'AUDIO_GET_PRODUCER', 'AUDIO_SET_PRODUCER_TARGET', 'AUDIO_CAPTURE_CAPS', 'AUDIO_CAPTURE_START', 'AUDIO_CAPTURE_ACQUIRE',
        'AUDIO_CAPTURE_RELEASE', 'AUDIO_SET_SOURCE', 'AUDIO_MIDI_WRITE')},
    'AUDIO_GET_CAPS': ('own stream (audio fd)', 'tests/host/desktop/sound_runtime_test.c::AUDIO_GET_CAPS'),
    'AUDIO_CAPTURE_READ': ('exclusive capture owner', 'tests/host/audio/voice_test.inc::AUDIO_CAPTURE_READ'),
    'AUDIO_CAPTURE_STOP': ('exclusive capture owner', 'tests/host/audio/voice_test.inc::AUDIO_CAPTURE_STOP'),
    'AUDIO_NOTIFY_SOUND': ('own audio stream; kernel supplies caller pid', AUD + '::AUDIO_NOTIFY_SOUND'),
    **{n: ('designated desktop only (mixer fd; SoundSentry session routing)', AUD + '::' + n)
       for n in ('MIXER_GET_SOUND', 'MIXER_REPORT_SOUND', 'MIXER_SET_SENTRY')},
    'MIXER_GET_MASTER': (ANY + ' (mixer fd)', AUD + '::MIXER_GET_MASTER'),
    'MIXER_GET_DIAGNOSTICS': (ANY + ' (mixer fd)', AUD + '::MIXER_GET_DIAGNOSTICS'),
    'MIXER_REFRESH_MASTER': (ANY + ' (mixer fd)', AUD + '::MIXER_REFRESH_MASTER'),
    'MIXER_SET_MASTER': ('designated desktop or SYSTEM with the control fd; session value not persisted to the machine (k04)', AUD + '::MIXER_SET_MASTER'),
    'MIXER_ENUM_ENDPOINT': (ANY + ' (mixer fd, admitted ports only)', AUD + '::audio_endpoint_control'),
    'MIXER_GET_DEFAULTS': (ANY + ' (mixer fd, session preferences)', AUD + '::audio_defaults_control'),
    'MIXER_GET_MIDI_MAP': (ANY + ' (mixer fd, session MIDI scheme)', AUD + '::MIXER_GET_MIDI_MAP'),
    'MIXER_MIDI_INPUT': (OWN + ' (mixer fd; independent exclusive RX owner, bounded copied bytes)',
                          'tests/host/audio/audiomore_test.c::midi_input_control(&rx,&rx)==-EACCES'),
    'MIXER_SET_MIDI_MAP': ('designated desktop or SYSTEM with the control fd; session MIDI scheme (fx-midicustom)', AUD + '::MIXER_SET_MIDI_MAP'),
    'MIXER_SET_DEFAULTS': ('designated desktop or SYSTEM, transient session preferences', AUD + '::MIXER_SET_DEFAULTS'),
    # fx-midisf: one system synth renderer; clients only reach it through their own MIDI streams/VMs.
    'MIXER_SYNTH_CONTROL': ('designated desktop or SYSTEM (mixer fd); one renderer, copied bounded events', AUD + '::MIXER_SYNTH_CONTROL'),
    'MIXER_GET_LINE': (ANY + ' (mixer fd)', AUD + '::ciuki_mixer_line'),
    'MIXER_SET_LINE': ('designated desktop or SYSTEM; playback needs control fd, recording accepts observer (k04)', AUD + '::ciuki_mixer_line'),
    'NET_GET_STATE': (ANY + ' (net fd, copied state)', FILES + '::NET_GET_STATE'),
    # fx-idlework2: change serials only (no facts); the facts stay behind their own calls' checks.
    'SESSION_GET_EVENTS': (ANY + ' (session fd, copied change serials)', FILES + '::SESSION_GET_EVENTS'),
    # fx-idlework2: FindFirstChangeNotification twin; the description's own READ right (sec-k03).
    'CIUKI_DIR_WATCH': ('directory fd with the READ right (description rights, sec-k03)', FILES + '::CIUKI_DIR_WATCH'),
    'NET_QUERY_DRIVER_PACK': (ANY + ' (net fd, copied qualification)', H13N + '::NET_QUERY_DRIVER_PACK'),
    # fx-census: interface counters are public (GetIfEntry); the provider router is per logon session and
    # its machine policy (SET) administrator-only, the remote password change the caller's own identity.
    'NET_GET_COUNTERS': (ANY + ' (net fd, copied interface counters)', 'tests/host/net/net_test.c::NET_GET_COUNTERS'),
    'NET_PROVIDER_CONTROL': ('own logon session (network identity of the caller; other sessions ENOENT)',
                             'tests/host/net/network_profile_test.c::network_mapping_control(&vfs,other,&q)==-ENOENT'),
    'NET_LOGON_CONTROL': ('sealed SYSTEM ACCOUNT prepares/cancels; SYSTEM LOGON binds authenticated uid/session; QUERY own live uid/session',
                          'tests/host/net/network_logon_runtime_test.c::NET_LOGON_CONTROL'),
    # fx-pointprint: Point and Print reads act as the caller's own logon session (retained subject checked before
    # and after; a revoked or ended subject is EACCES, no output); they grant no install or machine-write right.
    'NET_PRINT_DISCOVER': ('own logon session (retained subject; revoked subject EACCES, malformed target EINVAL, inert metadata only)',
                           'tests/host/net/pointprint_router_test.c::network_print_control(v,active,q)==-EACCES'),
    'NET_PRINT_SOURCE': ('own logon session (descriptor owned by the opener; foreign or stale descriptor EINVAL, read-only snapshot reads)',
                         'tests/host/net/pointprint_native_test.c::network_print_source_control(client,&vfs,q)==-EINVAL'),
    # fx-bc-nw3: one NCB for the caller's own NetBIOS environment (its /dev/net description);
    # another environment's commands cannot be cancelled or read.
    'NET_NETBIOS': (ANY + ' (net fd; own NetBIOS environment, copied buffers)',
                    'tests/host/net/netbios_test.c::submit(a, foreign) == NB_CANOCCR'),
    'NET_PROVIDER_ADMIN': ('GET live subject; SET ' + ADMIN + '; PASSWORD the caller\'s own network identity',
                           'tests/host/net/network_policy_test.c::network_admin_control(&v,&user,&q)==-EPERM'),
    **{n: ('own-session port owner (COM fd, generation)', 'tests/host/com_test.c::' + n) for n in (
        'COM_GET_OWNER', 'COM_GET_STATUS', 'COM_SET_LINE', 'COM_SET_MODEM')},
    'COM_GET_LINE': ('own-session port owner (COM fd, generation)', 'tests/host/dosvm_uart_seams.inc::COM_GET_LINE'),
    'COM_CLEAR_ERRORS': ('own-session port owner (COM fd, generation)', 'tests/host/win32/hlutils/comm_test.c::COM_CLEAR_ERRORS::ClearCommError'),
    'COM_SET_MOUSE': (ADMIN + ' (machine input binding, k04)', 'tests/host/com_test.c::COM_SET_MOUSE'),
    # fx-gap61 w32r2: PurgeComm, TransmitCommChar (writer only), SetCommMask and WaitCommEvent on the
    # caller's own port lease; the wait is cancelled by thread/process termination.
    **{n: ('own-session port owner (COM fd, generation)', 'tests/host/com_test.c::' + n) for n in (
        'COM_PURGE', 'COM_SET_EVENTS', 'COM_WAIT_EVENT')},
    'COM_IMMEDIATE': ('own-session port owner with write access (COM fd, generation)',
                      'tests/host/com_test.c::COM_IMMEDIATE::-EACCES'),
    # fx-gap61 w32r3: the DCB special characters (EvtChar -> EV_RXFLAG, XonChar, XoffChar).
    'COM_SET_CHARS': ('own-session port owner with write access (COM fd, generation)',
                      'tests/host/com_test.c::COM_SET_CHARS::-EACCES'),
    'COM_GET_CHARS': ('own-session port owner (COM fd, generation)', 'tests/host/com_test.c::COM_GET_CHARS'),
    # fx-gap61 w32r4: overlapped COM ReadFile/WriteFile steps (W32 file service only; GENERIC_READ/WRITE
    # by direction, pinned user buffer) and the CancelIo/CloseHandle wake of the caller's own lease.
    'COM_TRANSFER': ('own-session port owner with read or write access by direction (COM handle, generation)',
                     'tests/host/com_test.c::COM_TRANSFER::com_transfer_user(&d,&t,cancelled)==-EBADF'),
    'COM_CANCEL': ('own-session port owner (COM handle, generation)', 'tests/host/com_test.c::COM_CANCEL'),
    'DISK_GET_INFO': (ANY + ' (copied geometry)', 'tests/host/libdisk_test.c::DISK_GET_INFO'),
    'DISK_GET_PATH': (ADMIN + ' (bounded controller path/ports; actual issuer)', DEV + '::DISK_GET_PATH'),
    'DISK_LEASE_STATE': (ANY + ' (bounded lease state)', 'tests/host/proc/disk_test.c::DISK_LEASE_STATE'),
    'DISK_LEASE_ACQUIRE': (SETUP, DEV + '::DISK_LEASE_ACQUIRE'),
    'DISK_LEASE_RELEASE': ('current lease holder', DEV + '::DISK_LEASE_RELEASE'),
    'DISK_FLUSH': ('current lease holder', 'tests/host/proc/disk_test.c::DISK_FLUSH'),
    'DISK_PUBLISH': (SETUP, 'tests/host/proc/disk_test.c::DISK_PUBLISH'),
    'DISK_SET_PHASE': (SETUP, 'tests/host/fs/test_format.c::DISK_SET_PHASE'),
    'DISK_RECHECK': (SETUP, 'tests/host/libdisk_test.c::DISK_RECHECK'),
    'DISK_PARTITION_ACQUIRE': (ADMIN + '; table-only lease preserving mounted/system extents', DEV + '::DISK_PARTITION_ACQUIRE'),
    'DISK_PARTITION_FORMAT': (ADMIN + '; lease holder, exact unmounted non-system FAT extent', 'tests/host/fs/test_diskmgmt.c::DISK_PARTITION_FORMAT'),
    'DISK_PARTITION_INFO': (ADMIN + '; exact extent, copied FAT family/label only', 'tests/host/fs/test_diskmgmt.c::DISK_PARTITION_INFO'),
    'DISK_PARTITION_RESIZE': (ADMIN + '; lease holder, exact unmounted non-system FAT extent, journalled power-loss-safe apply (fx-diskresize)', 'tests/host/fs/test_diskresize_stack.c::DISK_PARTITION_RESIZE'),
    'DISK_PARTITION_RESCAN': (ADMIN + '; lease holder, exact selected extent; system disk requires restart', 'tests/host/fs/test_diskmgmt.c::DISK_PARTITION_RESCAN'),
    'INPUT_HID_GET_CAPS': (GRANT + ' (input owner)', 'tests/host/usb/hid_abi_test.c::INPUT_HID_GET_CAPS'),
    'INPUT_HID_GET_STATE': (GRANT + ' (input owner)', 'tests/host/usb/hid_abi_test.c::INPUT_HID_GET_STATE'),
    'INPUT_HID_CALIBRATE': (GRANT + '; persistent machine calibration unsupported for users', 'tests/host/security/input_devices_test.c::INPUT_HID_CALIBRATE'),
    'INPUT_JOY_CONTROL': (GRANT + '; persistent mutation EOPNOTSUPP for users', 'tests/host/security/input_devices_test.c::INPUT_JOY_CONTROL'),
    'INPUT_TOUCHPAD_GET': (GRANT + ' (cached touchpad policy)', 'tests/host/security/input_devices_test.c::INPUT_TOUCHPAD_GET'),
    'INPUT_TOUCHPAD_SET': (GRANT + ' (transient personal touchpad policy)', 'tests/host/security/input_devices_test.c::INPUT_TOUCHPAD_SET'),
    'INPUT_KEYBOARD_SET': (GRANT + ' (transient keyboard state)', DEV + '::INPUT_KEYBOARD_SET'),
    'INPUT_POINTER_GET': (GRANT + ' (active input owner; copied screen hotspot only)', 'tests/host/security/logon_service_test.c::INPUT_POINTER_GET'),
    'INPUT_POINTER_SET': (GRANT + ' (active input owner; generation and screen bounds)', 'tests/host/security/logon_service_test.c::INPUT_POINTER_SET'),
    'INPUT_FORCE_CONTROL': (GRANT + ' (input owner; force feedback of the owned device)', 'tests/host/security/input_devices_test.c::INPUT_FORCE_CONTROL'),
    'INPUT_POINTER_TRACK': (GRANT + ' (live input owner; generation, screen, hotspot, speed and clip bounds; fx-t31-ui)', 'tests/host/desktop/pointer_track_test.c::INPUT_POINTER_TRACK'),
    'INPUT_LEASE_ROUTE': (GRANT + ' (active session desktop, not the trusted grant; the holder must own the active present lease, live Win32, same session; fx-dinputdirect)', 'tests/host/security/logon_service_test.c::INPUT_LEASE_ROUTE'),
    'LPT_GET_CONFIG': ('own-session port owner (LPT fd)', 'tests/host/lpt_test.c::lpt_devctl'),
    'LPT_GET_STATUS': ('own-session port owner (LPT fd)', FILES + '::LPT_GET_STATUS'),
    'LPT_SET_CONFIG': ('writable port owner', 'tests/host/lpt_test.c::LPT_SET_CONFIG'),
    'LPT_INIT': ('writable port owner', 'tests/host/lpt_test.c::lpt_devctl'),
    **{n: (ANY + ' (copied media inventory)', FILES + '::' + n) for n in (
        'MEDIA_GET_STATE', 'MEDIA_GET_VOLUME', 'MEDIA_GET_BLOCKERS', 'MEDIA_GET_LABEL', 'MEDIA_CD_POSITION')},
    'MEDIA_GET_SPACE': (ANY + ' (copied media inventory)', 'tests/host/fs/test_storage_namespace.c::MEDIA_GET_SPACE'),
    'MEDIA_GET_FILESYSTEM': (ANY + ' (copied mounted-filesystem name)', 'tests/host/fs/test_storage_namespace.c::MEDIA_GET_FILESYSTEM'),
    'MEDIA_GET_NTFS_STATUS': (ANY + ' (copied mount state)', DEV + '::MEDIA_GET_NTFS_STATUS'),
    'MEDIA_GET_FORMAT': (ANY + ' (format progress)', H13N + '::MEDIA_GET_FORMAT'),
    'MEDIA_GET_CONVERT': (ANY + ' (conversion progress)', H13N + '::MEDIA_GET_CONVERT'),
    'MEDIA_GET_FORMAT_STATUS': (ANY + ' (format progress)', DEV + '::MEDIA_GET_FORMAT_STATUS'),
    'MEDIA_GET_PAGER': (ANY + ' (copied pager state)', 'tests/host/proc/pwst_test.c::MEDIA_GET_PAGER'),
    'MEDIA_IMAGE_MOUNT': ('live retained subject; source read authorization and immutable image pin', 'tests/host/fs/test_isomount.c::MEDIA_IMAGE_MOUNT'),
    'MEDIA_IMAGE_LIST': ('live retained subject; copied globally mounted optical state', 'tests/host/fs/test_isomount.c::MEDIA_IMAGE_LIST'),
    'MEDIA_CD_STATE': (ANY + ' (copied state)', DEV + '::MEDIA_CD_STATE'),
    'MEDIA_CD_INFO': (ANY + ' (copied state)', 'tests/host/atapi_test.inc::MEDIA_CD_INFO'),
    'MEDIA_CD_TOC': (ANY + ' (copied state)', 'tests/host/atapi_test.inc::MEDIA_CD_TOC'),
    **{n: ('live local interactive credential or SYSTEM (Guest admitted)', 'tests/host/atapi_test.inc::' + n) for n in (
        'MEDIA_CD_READ_AUDIO', 'MEDIA_CD_TRAY', 'MEDIA_CD_PLAY', 'MEDIA_CD_PAUSE')},
    'MEDIA_CD_REMOVAL': ('live local interactive credential or SYSTEM; per-device XP class lock count', DEV + '::MEDIA_CD_REMOVAL'),
    **{n: ('live local interactive credential or SYSTEM; closed XP optical class commands and file-object counts', DEV + '::' + n) for n in (
        'MEDIA_CD_CLASS_PACKET', 'MEDIA_CD_EJECTION', 'MEDIA_CD_MCN', 'MEDIA_CD_POLICY')},
    'MEDIA_CD_SCSI': ('live local interactive credential or SYSTEM (Guest admitted); read-only MMC command list (fx-safedisc), '
                      'the full command set for an administrator or SYSTEM (fx-safedisc round 4, Windows XP SPTI)',
                      DEV + '::MEDIA_CD_SCSI'),
    'MEDIA_SAFE_REMOVE': ('live local interactive credential or SYSTEM (Guest admitted)', DEV + '::MEDIA_SAFE_REMOVE'),
    'MEDIA_FLOPPY_LOAD': ('live local interactive credential or SYSTEM', 'tests/host/fs/test_storage_namespace.c::MEDIA_FLOPPY_LOAD'),
    'MEDIA_SET_LABEL': ('Guest denied; Users removable; administrator fixed/system', DEV + '::MEDIA_SET_LABEL'),
    'MEDIA_FORMAT': (ADMIN + '; system volume through the SYSTEM broker', DEV + '::MEDIA_FORMAT'),
    'MEDIA_CONVERT': (ADMIN + '; system volume through the SYSTEM broker', DEV + '::MEDIA_CONVERT'),
    'MEDIA_CANCEL_FORMAT': (ADMIN + '; system volume through the SYSTEM broker', DEV + '::MEDIA_CANCEL_FORMAT'),
    'MEDIA_DEFRAG_ANALYZE': (ADMIN + '; system volume through the SYSTEM broker', DEV + '::MEDIA_DEFRAG_ANALYZE'),
    'MEDIA_DEFRAG_STEP': (ADMIN + '; system volume through the SYSTEM broker', DEV + '::MEDIA_DEFRAG_STEP'),
    'MEDIA_FLOPPY_READ': (ADMIN + ' (raw floppy snapshot)', DEV + '::MEDIA_FLOPPY_READ'),
    'MEDIA_FLOPPY_WRITE': (ADMIN + ' (raw floppy snapshot)', DEV + '::MEDIA_FLOPPY_WRITE'),
    'CIUKI_SETUP_FAT_QUERY': (SETUP + '; READ on the retained object', FILES + '::CIUKI_SETUP_FAT_QUERY'),
    'CIUKI_SETUP_FAT_ATTRIB': (SETUP + '; metadata on the retained object', FILES + '::CIUKI_SETUP_FAT_ATTRIB'),
    'CIUKI_SETUP_FAT_CREATE': (SETUP + '; creation policy on the retained parent', 'tests/host/libsetup_security.c::CIUKI_SETUP_FAT_CREATE'),
    'CIUKI_SETUP_FAT_VERIFY_ALIAS': (SETUP + '; READ on the retained object', 'tests/host/libsetup_security.c::CIUKI_SETUP_FAT_VERIFY_ALIAS'),
    'CIUKI_SETUP_CLOCK_SET': (SETUP, 'tests/host/libsetup_test.c::CIUKI_SETUP_CLOCK_SET'),
    'CIUKI_SETUP_NET_QUERY': (SETUP, DEV + '::CIUKI_SETUP_NET_QUERY'),
    'DISPLAY_GET_MONITOR': (GRANT + ' (display fd)', 'tests/host/display_test.c::display_monitor_query'),
    'DISPLAY_GET_REFRESH': (GRANT + ' (display fd)', 'tests/host/display_test.c::display_refresh_query'),
    'DISPLAY_GET_CAPTURE': ('the SSH service lineage (security_sshd_lineage: SYSTEM service hops, then administrator-credential children); bounded banded snapshot (fx-ota ssh)',
                            'tests/host/display_capture_system_test.c::display_capture_system'),
}

# VFS: the access bits every adapter (native, Win32, DOS) asks policy_check
# for, and the label kinds. Unknown bits and kinds deny every subject (H13).
MAP['vfs-access'] = {
    'POLICY_READ': ('read data/list', POL + '::POLICY_READ'),
    'POLICY_EXEC': ('execute/map executable', 'tests/host/security/owner_names_test.c::POLICY_EXEC'),
    'POLICY_TRAVERSE': ('traverse a directory', 'tests/host/security/installer_store_test.c::POLICY_TRAVERSE'),
    'POLICY_WRITE': ('write/truncate data', POL + '::POLICY_WRITE'),
    'POLICY_ADD': ('create an entry in a directory', POL + '::POLICY_ADD'),
    'POLICY_REMOVE': ('delete an entry', POL + '::POLICY_REMOVE'),
    'POLICY_RENAME': ('rename/move an entry', POL + '::POLICY_RENAME'),
    'POLICY_META': ('attributes and times', POL + '::POLICY_META'),
}
MAP['vfs-kind'] = {
    'POLICY_PUBLIC': ('everyone reads; administrators write', H13N + '::POLICY_PUBLIC'),
    'POLICY_ROOT': ('volume root: Standard users add creator-owned entries (Q7); Guest none', H13N + '::POLICY_ROOT'),
    'POLICY_PROGRAM': ('everyone reads; administrators write', H13N + '::POLICY_PROGRAM'),
    'POLICY_SECRET': (SYSTEM, H13N + '::POLICY_SECRET'),
    'POLICY_SEALED': ('everyone reads; SYSTEM writes', H13N + '::POLICY_SEALED'),
    'POLICY_PROFILES': ('profile container: everyone lists, only SYSTEM changes it', H13N + '::POLICY_PROFILES'),
    'POLICY_PROFILE': ('owner and administrators', H13N + '::POLICY_PROFILE'),
    'POLICY_SHARED': ('Users and administrators; Guest read-only', H13N + '::POLICY_SHARED'),
    'POLICY_CREATOR': ('creator-owner full control, others read/execute (Q7)', H13N + '::POLICY_CREATOR'),
    'POLICY_REMOVABLE': ('Users read/write; Guest read-only', H13N + '::POLICY_REMOVABLE'),
    'POLICY_READONLY': ('read-only for everyone (EROFS)', H13N + '::POLICY_READONLY'),
    'POLICY_RECYCLERS': ('managed RECYCLER parent: stat/traverse; Standard users add their own uid directory, administrators enumerate; Guest cannot add', H13N + '::POLICY_RECYCLERS'),
    'POLICY_RECYCLE': ('managed private bin: matching uid and administrators read/write; Guest read-only; uid root pinned', H13N + '::POLICY_RECYCLE'),
    'POLICY_LEGACY_BIN': ('managed legacy RECYCLED: SYSTEM and administrators only', H13N + '::POLICY_LEGACY_BIN'),
    'POLICY_DENY': (DENY + ' (every subject, SYSTEM included)', H13N + '::POLICY_DENY'),
}

# ---- checks -----------------------------------------------------------------

def _reference(root, ref, selector):
    """"file" names the selector; "file::m1::m2" names every marker."""
    path, *markers = ref.split('::')
    file = Path(root) / path
    if not file.is_file():
        return f'{selector}: test file {path} does not exist'
    text = file.read_text(errors='replace')
    for marker in markers or [selector.split(':')[-1]]:
        if marker not in text:
            return f'{selector}: {path} does not contain "{marker}"'
    return None


def check(root, derived):
    problems = []
    for family, selectors in derived.items():
        table = MAP.get(family, {})
        seen = set()
        for s in selectors:
            if s in seen:
                problems.append(f'{family}: {s} derived twice')
            seen.add(s)
            if s not in table:
                problems.append(f'{family}: {s} has no policy/test mapping')
                continue
            policy, ref = table[s]
            if not policy:
                problems.append(f'{family}: {s} has no policy class')
            p = _reference(root, ref, s)
            if p:
                problems.append(f'{family}: {p}')
        for s in table:
            if s not in seen:
                problems.append(f'{family}: stale mapping {s} (no longer in the sources)')
    for family in MAP:
        if family not in derived:
            problems.append(f'{family}: mapped family not derived')
    return problems


def check_defaults(root):
    """Each dispatcher's default branch denies; kernel and server bounds agree."""
    r = lambda n: _read(root, n)
    need = [
        ('src/kernel/core/syscall.c', 'r = file_syscall(tf) ? (int32_t)tf->eax : desktop_fd_syscall(tf) ? (int32_t)tf->eax : proc_syscall(tf);',
         'native default routes file -> desktop fd -> process'),
        ('src/kernel/proc/syscalls_proc.c', 'default: return -ENOSYS;', 'proc_syscall default ENOSYS'),
        ('src/kernel/proc/security.c', 'if (a.operation < 1 || a.operation > CIUKI_SECURITY_PRINT_CONSENT) return -EINVAL;', 'call 101 range'),
        ('src/kernel/proc/security.c', 'if (input.link.service<1 || input.link.service>CIUKI_SECURITY_SERVICE_PRINT) return -EINVAL;', 'call 101 service range'),
        ('src/kernel/proc/syscalls_sysvc.c', 'default: return 0;', 'call 99 SYSTEM services: unknown op not serviced'),
        ('src/kernel/proc/syscalls_recovery.c', 'if (op != CIUKI_RECOVERY_SET && op != CIUKI_RECOVERY_ENABLE) return -EINVAL;', 'call 99 remaining ops EINVAL'),
        ('src/kernel/fs/sysvc_jobs.c', 'default: return -EINVAL;', 'SETTING unknown'),
        ('src/kernel/fs/sysvc_jobs.c', 'if (job != CIUKI_SYSTEM_JOB_STARTUP_REPORT) return -EINVAL;', 'JOB unknown'),
        ('src/kernel/proc/syscalls_sysvc.c', '} else e = -EINVAL;', 'LOG unknown action'),
        ('src/kernel/proc/channel.c', 'if (!h[4] || h[4]>max_op[c->service]) return -EOPNOTSUPP;', 'channel max_op'),
        ('src/kernel/proc/syscalls_file.c', 'file_fd_object(p, (int32_t)tf->ebx) ? -ENOTTY : -EBADF;', 'devctl default'),
        ('src/kernel/drivers/media_dev.c', 'default: return -ENOTTY;', 'media devctl default'),
        ('src/kernel/drivers/net_dev.c', 'if (op != NET_GET_STATE) return -ENOTTY;', 'net devctl default'),
        ('src/kernel/fs/security_policy.c', 'if (!s || !access || (access&~POLICY_ALL)) return -EACCES;', 'VFS unknown access bits'),
        ('src/kernel/fs/security_policy.c', 'if (l->kind>POLICY_DENY) return -EACCES;', 'VFS unknown label kind'),
        ('apps/registry/broker.c', 'if(op!=RB_NATIVE_READ&&op!=RB_NATIVE_PAGE&&op!=RB_NATIVE_COMMIT)return -EOPNOTSUPP;', 'broker native unknown'),
        # fx-w32fix round 4: anchored on win32_stream's own tail; since round 3 the parked-request
        # functions sit between it and rb_exchange.
        ('apps/registry/broker.c', 'if(at+take==total){free(l->reply);l->reply=NULL;l->reply_bytes=0;}return 0;\n    }\n    return -EOPNOTSUPP;\n}',
         'broker Win32 stream unknown'),
        ('apps/logon/coordinator.c', 'if (!l->operation || l->operation>LGN_OP_ENROLL_SOURCE) { (void)lgn_reply(g,i,-EOPNOTSUPP,NULL,0); return; }', 'LOGON unknown op'),
        ('apps/accounts/protocol.c', 'if(!op || (service==1?op>8:op>9)) return -EOPNOTSUPP;', 'ACCOUNT unknown op'),
    ]
    problems = [f'{n}: missing "{t[:70]}" ({why})' for n, t, why in need if t not in r(n)]
    # The kernel's max_op and each server's own bound name the same last operation.
    bounds = {s.split(':')[0]: 0 for s in channel(root)}
    for s in channel(root):
        name, _, op = s.partition(':')
        if op.isdigit():
            bounds[name] = max(bounds[name], int(op))
    lgn = int(re.search(r'#define LGN_OP_ENROLL_SOURCE (\d+)u', r('apps/logon/logon_proto.h')).group(1))
    owner_last = re.search(r'OWNER_RECOVER_ORPHANS, OWNER_CHECKPOINT_FLOOR', r('src/kernel/fs/owner_system.h'))
    if bounds.get('AUTH') != 8 or bounds.get('ACCOUNTS') != 9:
        problems.append(f'channel.c max_op AUTH/ACCOUNTS {bounds.get("AUTH")}/{bounds.get("ACCOUNTS")} differ from protocol.c 8/9')
    if bounds.get('LOGON') != lgn:
        problems.append(f'channel.c max_op LOGON {bounds.get("LOGON")} differs from LGN_OP_ENROLL_SOURCE {lgn}')
    if bounds.get('OWNER') != 14 or not owner_last:
        problems.append('channel.c max_op OWNER differs from the OWNER query table (14)')
    # The range check names the last operation, CIUKI_SECURITY_PATH_PINS (24, fx-instacc round 5).
    if len(call101(root)) != 24:
        problems.append(f'security_syscall serves {len(call101(root))} operations, its range check says 24')
    problems += check_unknown_probes(root)
    return problems


# fx-census: the H13 "unknown selector" probes in system_services_test.c
# must stay unknown. A lane that assigns the probed number (call 99 op 13
# became CIUKI_RECOVERY_UPDATE, SETTING 9 became DOS_BOOT, call 101 op 15
# SERVICE_LISTEN) silently turns a default-branch probe into a malformed
# request to a served operation; the census reports it instead.
PROBES = 'tests/host/security/system_services_test.c'


def _defines(root, names):
    text = _read(root, 'src/kernel/include/ciuki/abi.h') + _read(root, 'src/kernel/include/ciuki/input_abi.h')
    out = {}
    for n in names:
        m = re.search(r'#define ' + n + r'\s+(0x[0-9a-fA-F]+|\d+)u?\b', text)
        if m:
            out[n] = int(m.group(1), 0)
    return out


def served_values(root):
    """Numeric values of the served selectors, per probed dispatcher."""
    abi = _read(root, 'src/kernel/include/ciuki/abi.h')
    body = _block(abi, 'enum ciuki_syscall {', '};')
    native = {int(v) for n, v in re.findall(r'(CIUKI_SYS_\w+)\s*=\s*(\d+)', body) if not n.startswith('CIUKI_SYS_RESERVED_')}
    native |= {int(v) for v in re.findall(r'enum ciuki_w32_syscall \{\s*CIUKI_SYS_W32\s*=\s*(\d+)', abi)}
    actions = call99_actions(root)
    jobs = _read(root, 'src/kernel/fs/sysvc_jobs.c')
    settings = sorted(set(re.findall(r'case (CIUKI_SYSTEM_SETTING_\w+)', jobs)))
    return {
        'unknown_nr': native,
        'unknown_101': set(_defines(root, call101(root)).values()),
        'unknown_99': set(_defines(root, call99(root)).values()),
        'setting': set(_defines(root, settings).values()),
        'job': set(_defines(root, [a for a in actions if a.startswith('CIUKI_SYSTEM_JOB_')]).values()),
        'devctl': set(_defines(root, devctl(root)).values()),
    }


def probe_values(text):
    """The literal selector numbers the H13 harness expects to be unknown."""
    out = {}
    for name in ('unknown_nr', 'unknown_101', 'unknown_99'):
        m = re.search(r'static const uint32_t ' + name + r'\[\]\s*=\s*\{([^}]*)\}', text)
        out[name] = [int(v.strip().rstrip('uU'), 0) for v in m.group(1).split(',') if v.strip()] if m else None
    out['setting'] = [int(v, 0) for v in re.findall(r'\bsetting\(&\w+,\s*(0x[0-9a-fA-F]+|\d+)\s*,', text)]
    out['job'] = [int(v, 0) for v in re.findall(r'\bjob\(&\w+,\s*(0x[0-9a-fA-F]+|\d+)\s*,', text)]
    out['devctl'] = [int(v, 0) for v in re.findall(r'CIUKI_SYS_DEVCTL,\s*[^,]+,\s*(0x[0-9a-fA-F]+)u', text)]
    return out


def check_unknown_probes(root, text=None):
    text = _read(root, PROBES) if text is None else text
    served = served_values(root)
    problems = []
    for family, values in probe_values(text).items():
        if values is None:
            problems.append(f'{PROBES}: probe list {family} not found')
            continue
        for v in values:
            if v in served[family]:
                problems.append(f'{PROBES}: {family} probe {v:#x} is a served selector, not an unknown one')
    return problems
