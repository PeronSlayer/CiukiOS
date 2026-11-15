# fx-accounts2: user accounts that just work, simple passwords allowed

Directive `docs/directives/fx-accounts2.md` (owner, 2026-11-14 23:34): on the
trial machine (Italian UI) the owner could not create a user and could not
set a simple password. Binding owner decision: password rules like Windows
XP Home / Windows 98, any password of 0..127 characters, a blank password
only for console logon, no complexity, history or expiry rule, PBKDF2 kept.

## Sources

- Microsoft Learn, [Accounts: Limit local account use of blank passwords to
  console logon only](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-10/security/threat-protection/security-policy-settings/accounts-limit-local-account-use-of-blank-passwords-to-console-logon-only):
  "a local account must have a nonblank password to be used to perform an
  interactive or network logon from a remote client"; it "doesn't affect
  interactive logons that are performed physically at the console"; the
  effective default for client computers is Enabled (the policy exists
  since Windows XP).
- Microsoft TechNet, [Frequently Asked Questions About
  Passwords](https://technet.microsoft.com/library/cc512606.aspx), and the
  archived [Passwords technical overview](https://learn.microsoft.com/fi-fi/previous-versions/windows/it-pro/windows-server-2008-r2-and-2008/hh994558(v=ws.10)):
  the logon and change-password dialogs accept passwords up to 127
  characters.
- Microsoft Windows 98 Resource Kit (owner's media, `build/rskt/`, read in
  place): `wrkc08_7.htm` lists "Minimum Windows password length" and
  `wrkc09_1.htm` "Require an alphanumeric Windows 98 logon password" and
  "Require a minimum Windows 98 logon password length" as optional system
  policies; `wrkc18_2.htm` describes logging on with a blank password
  ("simply click OK") and notes that an administrator can require a minimum
  length "to prevent automatic logon using blank passwords". By default
  Windows 98 has no length or complexity rule.
- [MS-SAMR] 3.1.1.6 [Attribute Constraints for Originating
  Updates](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-samr/e270cd0a-5295-41be-9e89-2c3dc3a39536):
  a user's sAMAccountName has at most 20 characters, at least one non-blank
  character, does not end with '.', and contains no 0x00-0x1F character and
  none of `" / \ [ ] : | < > + = ; ? , *`. Spaces and other letters
  (accented ones included) are allowed. Names compare case-insensitively.
- RFC 2104 section 2 (HMAC): a key longer than the hash block (64 bytes for
  SHA-256) is first hashed. RFC 8018 section 5.2 (PBKDF2), already used.
- Unicode 16.0 chapter 3, table 3-7: well-formed UTF-8 (native CiukiOS text
  is UTF-8, `docs/validation/fx-accents.md`).
- `docs/design/user-security-contract.md` row "Administrator execution": a
  Run as administrator credential prompt is deferred (no UAC-like prompt
  exists in the design).

## Root causes found

1. **Creating any enabled account failed on the ready image.** The trial
   image is the ready image: CiukiUser (uid 1000, administrator) has no
   password and logs on automatically (`READY_BLANK`). `acct_validate`
   requires that account to be the only enabled one (`ready && enabled !=
   1`), so CREATE with "account enabled" (what User Accounts always sends)
   and turning on Guest or any other account failed with EINVAL until
   CiukiUser got a password. The page then showed the generic name/password
   message. Renaming CiukiUser or changing its type was refused (EPERM,
   "give this account a password first").
2. **Password rule 8..63** in the service (`acct_password_valid(p,0)`), the
   Control Panel client (`n<8 || n>63`), LOGON enrollment, Setup and every
   message, against the owner's decision.
3. **Name rule `[A-Za-z0-9_-]{1,31}`** in the service, LOGON (the Welcome
   list even dropped records whose name failed it), Setup and SSH; no
   spaces or accented letters.
4. **Blank passwords**: an enabled account needed a password set
   ("Give the account a password before turning it on"); there was no
   Remove Password; the public "blank logon" hint existed only for
   `READY_BLANK`; SSH never checked for blank accounts.
5. **One generic EINVAL message** for every name or password problem.

## Decisions

- **Password rule** (`apps/accounts/account_rules.h`, one header for the
  service, LOGON, LOGON_UI, Control Panel, Setup and SSH): 0..127 bytes of
  printable UTF-8 (no C0/C1 control, no DEL, no noncharacter), NUL inside a
  128-byte field. Printable ASCII is one byte per character, so 127
  characters as in Windows XP; accented letters count two bytes. Verifiers
  stay PBKDF2-HMAC-SHA-256, 10000 iterations, 16-byte salt. HMAC now hashes
  keys longer than 64 bytes (RFC 2104), so passwords up to 63 bytes keep
  their exact old verifiers (hashlib oracles for 8-byte, 127-byte and blank
  passwords in `test_accounts.py`).
- **Name rule**: MS-SAMR's: 1..20 characters, at most 31 bytes of UTF-8 (the
  stored field is 32 bytes; only a 20-character name with more than eleven
  accented letters exceeds it and gets the "too long" reason), no controls,
  none of `" / \ [ ] : ; | = , + * ? < >`, no leading/trailing blank (pages
  trim), not ending with '.', reserved names unchanged, unique by a simple
  case folding (ASCII, Latin-1, Latin Extended-A, basic Greek and
  Cyrillic). Stored records and lookups accept the older 21..31-byte names
  so an existing database still loads; only CREATE/RENAME, Setup and
  enrollment of a new name apply the 20-character limit. Profile folders
  stay `/Windows/Profiles/u<uid hex>`: filesystem-safe whatever the name,
  and a rename moves nothing.
- **Blank passwords**: a blank password is a verifier of the empty password
  plus the record flag `ACCT_BLANK` (32); `READY_BLANK` stays the first-boot
  automatic-logon account. Every LIST/LOOKUP marks blank accounts with the
  public flag 4 (`ACCT_PUBLIC_BLANK_LOGON`): the Welcome screen logs them on
  with a click/Enter (existing LOGON path, session marked blank: no Lock
  until a password exists), User Accounts shows "This account has no
  password" and Remove Password, the network services refuse them. Turning
  on an account without a verifier gives it the empty password (Windows XP
  accounts need no password); accounts still to be converted from the old
  user list are not turned on.
- **Automatic logon**: like Windows XP, which skips the Welcome screen only
  while a single account without a password exists, a second enabled
  account, or renaming CiukiUser or changing its type, ends the automatic
  logon (`ACCT_AUTO_RETIRED`); CiukiUser keeps its empty password and logs
  on from the Welcome screen.
- **Network logon**: SSH (`apps/sshd/port/ciuki_auth.c`) refuses an account
  with the blank mark and logs "logon refused for <name>: the account has
  no password; accounts without a password log on only at the computer
  itself (set a password in Control Panel > User Accounts)". File sharing
  (`apps/netshare`) is Windows 98 share-level security (share passwords,
  MS-NLMP LM), not an account logon, so the account rule does not apply to
  it; no other network service authenticates CiukiOS accounts.
- **Standard users**: the design has no Run as administrator prompt, so Add
  stays disabled and the page says "Only a computer administrator can add,
  remove or change other accounts. To do it, log off and log on as an
  administrator."; the service refuses the change anyway (EPERM).
- **Messages**: the client checks the name and the confirmation before any
  request and the page shows one reason per rule (too long, forbidden
  character, in use or reserved, passwords differ, password not usable);
  every text is in the Italian catalogue.
- **Wire**: secrets are 128-byte fields. Management version 2 (440 bytes:
  name[32]@48, old[128]@80, new[128]@208, picture[96]@336, id@432) carries
  passwords; version 1 (312 bytes) stays valid for every operation, so the
  libc, Win32, registry and SSH LOOKUP/PROFILE clients keep their layout.
  The RESERVE digest is SHA-256 of the wire operation and the canonical
  version-2 body, whatever version arrived. SUBMIT_AUTH is version 2 (336
  bytes, secret[128]@80, new_secret[128]@208); the LOGON-to-ACCOUNT AUTH
  body is 400 bytes. No kernel ABI or public SDK structure changed.
- **Win32 names**: `GetUserNameA/W` and `LookupAccountSidA/W` convert the
  UTF-8 account name to the ANSI code page (1252) or UTF-16, as Windows
  converts SAM names.

## Limits kept on purpose

- The 31-byte stored name field (a larger field would change the database
  record, every account wire record and the LOGON protocol).
- The legacy G32 Users page (`apps/control/users.inc`, interim desktop
  without LOGON, never shown in a kernel profile session) is unchanged.
- No password expiry, history, lockout policy or Run as administrator.

## Lead amendment 2026-11-15 02:40 — SSH and blank passwords

The CiukiOS SSH server has no password authentication (`DROPBEAR_SVR_PASSWORD_AUTH 0` in
`apps/sshd/port/localoptions.h`): only an enabled administrator's authorized public key logs on. The
Windows XP policy "Limit local account use of blank passwords to console logon only" restricts logons
that *present* a blank password; a key logon presents none, so a blank account password grants nothing
over SSH. The lookup therefore does not refuse blank-password administrators (`ciuki_auth.c`), which also
keeps the update path to the trial machine working while its CiukiUser account has no password.
`tests/host/sshd/auth_test.c` asserts the key-only lookup; `tests/host/test_sshd.py` pins the disabled
password method. Any statement above that SSH refuses such accounts is superseded by this note.
