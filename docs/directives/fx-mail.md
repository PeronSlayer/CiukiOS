# fx-mail — e-mail client complete: TLS, SMTP AUTH, IMAP, MIME (inventory NW-9, beta item 10) (2026-11-23 01:00)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-mail (branch wt/mail). No commits, no QEMU,
no image builds. Not in tonight's package.

State (docs/design/os-feature-inventory.md NW-9, partly stale after the net7 lanes; read docs/design/*mail* and the
"Mail and News" program in the Start menu): POP3/SMTP/NNTP exist in the Terminal and a native Mail and News program
exists; TLS/SMTP authentication, IMAP, MIME composition/rendering and parts of the graphical client are reported
missing. First measure the real state in the tree, then complete it as an Outlook Express 5-class client:
1. TLS for POP3S/IMAPS/SMTPS and STARTTLS, with the system's certificate store (the browser's TLS stack and
   certificates, not a second copy); SMTP AUTH (PLAIN, LOGIN, CRAM-MD5); IMAP4rev1 (folders, flags, UID fetch, IDLE if
   cheap, offline cache).
2. MIME: multipart/alternative and mixed rendering (plain and HTML through the NetSurf renderer already in the tree),
   attachments save/open, quoted-printable/base64, RFC 2047 headers, charset conversion; composition with attachments.
3. Prefer porting complete upstream code over writing new protocol code (owner rule: complete upstream components, no
   piecemeal reimplementation) — evaluate libetpan / GMime-class C libraries or the parts NetSurf already ships, record
   the choice and licence, list every change to upstream code.
4. Host tests against local fixture servers (TLS with test certificates), golden frames of the client reviewed by eye,
   l10n (Italian), classification of new files. Report build/codex/fx-mail-report.md with what the lead verifies in QEMU.

## Lead decisions on round 1 (2026-11-23 01:20) — round 2

Round 1 committed (merged after the upd12o package). D2 (keep the existing protocol code from fx-bc-net7): accepted —
it is in the tree, tested and on BearSSL; no second stack. D3 (CRAM-MD5 first without TLS, PLAIN first inside TLS):
confirmed. D4 (temporary attachment copies in the session temp folder, cleared with it): accepted.
1. D1 HTML mail through NetSurf: implement your three-step plan — an embedded NetSurf view mode for mail with
   JavaScript off, no network fetches (remote images/CSS blocked, with Outlook Express' "show blocked content" bar),
   cid: parts from the message; the host browser rebuild needed for it is allowed in this worktree. Inline images.
2. IMAP IDLE (when the server advertises it) and periodic checking for POP3/IMAP (Tools > Options interval, as OE).
3. CRAM-MD5 for IMAP (AUTHENTICATE CRAM-MD5) and APOP / AUTH CRAM-MD5 for POP3; KOI8-R/U and the CJK charsets
   (libparserutils/iconv tables from the same pinned sources; if NetSurf lacks them, the upstream tables it uses).
4. Rerun test_mail, browser/NetSurf host suites touched, l10n, frames reviewed; report.
