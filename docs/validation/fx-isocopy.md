# Setup COPY metadata authorization

Research checked on 2026-12-14, before changing the kernel path.

## Sources and decision

- [Microsoft CSIDL documentation](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  identifies COMMON_DOCUMENTS as the All Users document repository and
  distinguishes it from the common Desktop and application data.
- [Microsoft Gaming with Least-Privileged User Accounts](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/gaming-with-least-privileged-user-accounts)
  describes XP's shared document data and recommends installing machine data
  with appropriate permissions. It also distinguishes NTFS permissions from
  FAT32, which does not provide that protection itself.
- [Microsoft LocalSystem Account](https://learn.microsoft.com/en-us/windows/win32/services/localsystem-account)
  describes a machine service identity, independent of the logged-on user,
  with access to system objects. This supports separating privileged
  provisioning from the final ordinary user's rights; it does not specify
  the internal XP OS Setup copy algorithm.
- Additional corroboration: Microsoft Windows XP Professional Resource Kit,
  [Customizing the Installations](https://flylib.com/books/en/2.922.1.17/1/)
  (mirror of the vendor book), “Using Cmdlines.txt”: Setup customization
  runs before any interactive user logs on; default-user settings are
  distinct from first-logon GuiRunOnce actions. Together with COMMON_DOCUMENTS
  and LocalSystem documentation this supports machine-context provisioning,
  rather than assigning shared content to the first interactive account.
  It does not establish a special bypass of read-descriptor grants.
- Windows 98 Resource Kit, chapter 2, `wrkc02_5.htm`, “Step Three: Copying
  Windows 98 Files to Your Computer”, and chapter 9, `wrkc09_1.htm`,
  “Shared-Resource Security”, read from the owner's read-only extraction at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/`. The former describes Setup
  populating the installation before restart; the latter describes network
  pass-through/share security. Win98 must not be described as using NT's
  LocalSystem/NTFS local ACL provisioning model. No private text is copied.

Binding CiukiOS contracts are `native-layout-contract.md`, “Security labels”
(Shared/Documents is SHARED, common Desktop/Start Menu are PROGRAM), and
`user-security-kernel.md`, “Rule table”, “Enforcement points and retained
handles”, and “Devices, administration and authority migration”. These
require Users to modify shared data, Guest to read it, protected anchors to
stay protected, and Setup metadata operations to require the live SYSTEM
Setup role, its noninherited capability and Setup boot.

The implementation must treat Setup's restricted FAT attribute operation
as a privileged operation on an identified retained object, independently
of a read-only description's general data/metadata grant. Recheck META
against the current subject and actual resolved object within the Setup
handler's mutation reservation. Keep the description's READ admission,
normal data/metadata grants, volume write gates, lease, object identity,
mount/chain generation and attribute type checks. No change to ordinary
users' policy or on-disc ownership is needed.

## Evidence

The host regression extends the real libsetup transaction harness with the
production process credentials, POSIX namespace, file descriptions, devctl
dispatcher and Setup FAT adapter. During installation the newly published
destination has no installed policy binding, exactly as
`storage_publish_locked` publishes it: the production unmanaged-volume
policy permits SYSTEM writes. The native policy is installed for the
post-copy Users/Guest/anchor assertions. ACCOUNT remains responsible for
promoting the origin-2 seed to private profile ownership on installed boot.

Exact commands, before/after results, affected manifest paths and remaining
lead checks are recorded in `build/codex/isocopy-report.md`.

The before-fix transaction reproduced class 4, errno 13, phase COPY and
`CiukiOS/Shared/Documents/Developer/API/ciuki-abi.h.txt`. The refusal is
`file_description_authorize_locked` in `proc/fdtable.c`: the condition
`access & ~d->granted` denies META on the read description opened by
`sdk/libsetup/native.c:n_attrib`. The devctl dispatcher requested that grant
before entering the role/boot-gated Setup handler. Data copy and sync had
already succeeded; this is final attribute application, not directory
creation or a SHARED policy denial.

After the scoped fix, the complete selected plan from the lead's existing
ISO (SHA-256 `03f6b81a2928aa5deb2480af90d17d0c8d5c7f568f080378b960245c8bc07057`)
passed: 2,147 files, 365,002,592 payload bytes, final file/directory
attributes and raw SHA-256 verification. All 2,147 file and 93 directory
attribute operations would encounter the same old refusal. The synthetic
native transaction also checks installed Users/Guest rights, protected
anchors, unchanged general READ-handle grants, boot/role/capability/uid
denials, generation/type validation and the P5 read-only seal. Its installed
user checks reopen the clean volume using the production FAT write gate;
they do not execute an installed kernel boot.
