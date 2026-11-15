# fx-rfix-ui research and repair decisions

Research checked on 2026-11-15, before implementation. The repair directive
supersedes the earlier SSH refusal requirement: SSH remains key-only.

- Microsoft's [MS-SAMR account constraints](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-samr/e270cd0a-5295-41be-9e89-2c3dc3a39536)
  specify account-name character limits. UTF-8 bytes and characters must be
  counted separately. Existing account names must remain usable at logon.
- [Unicode 16.0 CaseFolding.txt](https://www.unicode.org/Public/16.0.0/ucd/CaseFolding.txt)
  defines common and simple case mappings for the whole scalar range. Use
  its C/S mappings for locale-independent account-name equality, including
  Greek accented letters and supplementary-plane scripts.
- Microsoft's [list-view documentation](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview)
  describes label editing for selected items. A delayed click must not
  restart an editor already opened explicitly; editing must remain safe
  after trimming and a refused rename.
- [SHGetFolderPath](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha)
  documents creation of missing special folders. Retain the existing
  profile repair and run desktop acceptance against the production shell,
  Files model and retained-subject filesystem policy in both languages.
- [RFC 2104 section 2](https://www.rfc-editor.org/rfc/rfc2104#section-2)
  and [RFC 8018 section 5.2](https://www.rfc-editor.org/rfc/rfc8018#section-5.2)
  define HMAC and PBKDF2 over password octets. Character validation precedes
  hashing of the exact UTF-8 bytes; do not normalize or truncate a password.

LOGON's PASSWORD notification must refresh the authoritative account state,
including removal. Offline recovery repair must update ACCT_BLANK together
with the verifier so the Control Panel and logon agree about that state.

Implementation decisions:

- Passwords count Unicode scalars, with 512-byte private fields accommodating
  127 four-byte scalars plus NUL. Management v3 is 1208 bytes; SUBMIT_AUTH v3
  is 1104 bytes. Management v1/v2 and ACCOUNT AUTH v2 remain decodable.
  Short-password management digests retain exactly the canonical v2 bytes;
  existing durable receipts and stored PBKDF2 verifiers therefore keep their
  meaning. Long UTF-8 passwords use a canonical v3 digest.
- LOGON preserves its request queue in place on connection and drains failed
  requests individually. Reentrant admission during failure draining returns
  ESRCH. This avoids three stack frames above 4 KiB after widening secrets;
  no memory limit or queue capacity changes.
- Names use the full Unicode 16.0 default simple folding table (C/S), retaining
  the existing locale-independent, scalar-by-scalar comparison contract.
  Folding is not normalization or full multi-scalar expansion.
- Username field widening is pending a lead decision: the current 32-byte
  database, ACCOUNT, LOGON and SDK fields cannot hold every permitted
  20-character UTF-8 name. This part of accounts2 finding 6 remains open.
  Existing 21–31-byte names can now be typed at logon; creation still applies
  its separate 20-character limit.

The local Resource Kit was also checked directly at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkc08_7.htm` and
`wrkc09_1.htm` document optional minimum-length/alphanumeric policies;
`wrkc18_2.htm` documents blank-password logon; `wrkc07_3.htm` documents
profile creation; `wrkc10_7.htm` documents long file names. These are the
owner's read-only media and no text or media is redistributed.

The older [TechNet password FAQ](https://technet.microsoft.com/library/cc512606.aspx),
[password overview](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2008-r2-and-2008/hh994558(v=ws.10)),
[KB Q130589 mirror](https://techshelps.github.io/MSDN/KB/Source/win95x/q130589.htm)
and [KB Q132618 mirror](https://jeffpar.github.io/kbarchive/kb/132/Q132618/)
named by the lane records were requested but inaccessible during this repair.
They are not claimed as newly verified evidence. The accessible Microsoft
[blank-password policy](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-10/security/threat-protection/security-policy-settings/accounts-limit-local-account-use-of-blank-passwords-to-console-logon-only)
describes an account restriction; preserving key-only SSH here follows the
lead's explicit CiukiOS exception, not an inferred Microsoft exception.

The original lane directives were read in their retained worktrees because
they are absent from this integrated worktree. Their validation documents,
including the lead's SSH amendment, were also read.
