# fx-acctpics — stock account pictures, a default picture for every account

Directive: `docs/directives/fx-acctpics.md` (in git history) (owner, 2026-11-18). Host evidence
only; the QEMU and hardware records still to collect are listed at the end.

## What was there

- The account record already had `picture[96]`, a catalogue-relative path,
  checked by `acct_picture_syntax` (apps/accounts/codec.c) and by
  `picture_valid` (apps/accounts/kernel_adapter.c) against
  `ACCT_KERNEL_PICTURES` = `/System/Security/Pictures`.
- Nothing installed that folder, and `/System/Security` is a SECRET folder in
  the kernel policy (src/kernel/fs/security_policy.c, native layout
  `config/native-layout-policy.json`): no user process (Control Panel,
  desktop, LOGON_UI) could have read a picture kept there.
- Change Picture (CPA_PICTURE) always submitted the empty name and said "No
  account pictures are installed yet".
- Nobody drew a picture. The only account glyph is LOGON_UI's coloured
  initial (`apps/logon/ui.c` `user_glyph`). User Accounts showed text only;
  the desktop has no Start menu header (Windows 98 Start menu), its Log Off
  item and confirmation used the generic Tango log-out and question icons.

## Sources

- Windows XP keeps its stock pictures in `All Users\Application Data\
  Microsoft\User Account Pictures\Default Pictures`, readable by every user;
  administrators may add pictures there, and the User Accounts "Change the
  picture" page shows them as a grid; a new account got an initial picture
  chosen from that folder:
  <https://en.wikipedia.org/wiki/User_profiles_in_Microsoft_Windows>,
  <https://winhelponline.com/xp/restpics.htm>,
  <https://tweaks.com/windows/36741/add-your-own-user-account-pictures/>,
  <https://devblogs.microsoft.com/oldnewthing/20260909-00?p=112683>.
- QOI 1.0, the format libdeskui's icon store already decodes:
  <https://qoiformat.org/qoi-specification.pdf>.
- The pictures and their licences: `assets/account-pictures/README.md`
  (Wikimedia Commons file pages, CC0 1.0:
  <https://creativecommons.org/publicdomain/zero/1.0/legalcode>; Unsplash's
  and Pixabay's earlier CC0 periods are recorded per file from the Commons
  file pages' Wayback links and licence reviews).

## Decisions

1. **Catalogue folder `/System/Assets/AccountPictures`.** A PROGRAM folder
   (everyone reads, administrators and the installer write), like XP's
   All Users folder; one constant for the service
   (`ACCT_KERNEL_PICTURES`), libdeskui (`DU_ACCOUNT_PICTURE_ROOT`) and the
   image builder (`ACCOUNT_PICTURES`). Inside `/System/Assets`, so the files
   are in the System File Checker baseline and in every update package
   (`SFC_INCLUDE`/`UPDATE_INCLUDE` cover `/system/assets/`).
2. **Format.** One square QOI file per size: `<id>.qoi` (96 px) and
   `<id>.64.qoi`, `<id>.48.qoi`, `<id>.32.qoi`, Pillow Lanczos from the same
   crop; 60 files, about 540 KB. Converted once with
   `assets/account-pictures/convert.py` (the image build only copies and
   hash-checks them). Other sizes come from the next stored size through
   the icon store's integer area filter.
3. **Default picture computed at display time**, from the uid: Chess for
   CiukiAdministrator (500), Mountain for Guest (501), uid 1000 Dog and then
   the rest of the catalogue in a fixed order, cycling every 15 accounts
   (the first 15 accounts all differ). Nothing is stored, so accounts
   already installed on the trial machine get pictures with the update and
   without a migration; a later choice is stored as today in `picture`.
4. **A missing picture never stops the account database.** The service
   checked every stored picture's file at start-up (`pictures_valid` at
   resume) and refused the whole database with `-EIO` when one was missing:
   with an administrator-writable catalogue, deleting or renaming one
   picture would have locked every account out at the next boot. Resume now
   checks the path rule only (as the decoder already did); the file is
   still required when a picture is chosen (ACCT_PICTURE/UPDATE) and for a
   provisioning seed; the UI shows the uid's default for a missing file.
   Regression: `accounts_test service` (fails with the old service.c, the
   restart assertion).
5. **Security.** Still only catalogue-relative names (`acct_picture_syntax`,
   mirrored by `du_account_picture_syntax`, checked equal in the helper
   test); no user-supplied files and no browse button. The decoder accepts
   only square QOI files up to 256 px with an exact stream length.
6. **Letters stay only as a last resort**: `du_account_picture_draw` draws the
   initial on a uid colour only when no catalogue picture can be read.
7. **Where pictures show.** User Accounts (16 px picture on every row, a
   64 px picture of the selected account beside the list, 48 px in
   Properties, Change Picture as a 5 x 3 THUMBS grid of 64 px pictures with
   arrows/Home/End/type-ahead and Enter = OK); the desktop's Start menu
   "Log Off <name>..." item and the Log Off confirmation (the account's
   picture from one background ACCOUNTS LIST, `account_picture_query.c`,
   generic icon until the service answers); LOGON_UI through the helper,
   hooked by the lead (apps/logon belongs to wt/logonui).

## Host results

See `build/codex/fx-acctpics-report.md` for the suite numbers and frames.
