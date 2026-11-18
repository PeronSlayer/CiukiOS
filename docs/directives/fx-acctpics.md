# fx-acctpics — 15 stock account pictures, a default picture for every account, shown everywhere (owner 2026-11-18 00:26)

Owner: "per le immagini profilo cercane 15 stock da Internet che possiamo integrare perché vedere le lettere mi sta sul cazzo".
Branch wt/acctpics from the integration branch wt/beta-img53L. Goes into the morning single update package.

## What exists
The account record already has a `picture` field: a relative path below a SYSTEM-maintained picture catalogue (`picture_root`).
It is validated by `acct_picture_syntax` and `picture_valid` in `apps/accounts/kernel_adapter.c` and changed with ACCT_PICTURE.
The Control Panel User Accounts page has "Change Picture" (CPA_PICTURE in `apps/control/accounts.inc`/`accounts_client.c`).
Find where `picture_root` points in the image, what the catalogue holds today (probably nothing), and who renders the picture
(probably nobody, hence letters).

## Deliverables
1. **15 stock pictures from the internet** that we may redistribute inside the OS image.
   - Prefer CC0 or Public Domain (Openverse with the CC0 filter, Wikimedia Commons PD/CC0, Pixabay/Pexels-licence images are acceptable too).
   - Subjects in the spirit of the Windows XP user tiles: friendly, recognisable at 48 px, varied. For example dog, cat,
     horse, fish, butterfly, duck, flower, leaf/nature, sunset or mountain, guitar, chess, football, car, airplane or rocket,
     retro computer.
   - No people's faces, no brands, no trademarks.
   - Download each original into its own scratch directory (untrusted data). Never run code from downloads.
   - Record for each picture: source URL, author, licence and download date in `assets/account-pictures/README.md`, and add the
     licence texts or notices as the repository's licence rules do (see `assets/icons/README.md` for the pattern).
   - Convert deterministically (a script under scripts/ only if the image build uses it; otherwise convert once and commit
     the outputs): square crop centred on the subject, sizes the UI needs (for example 96, 64, 48 and 32 px), in the format
     the renderer already loads. Keep the sizes small.
2. **Into the image catalogue:** install the pictures below `picture_root` with stable names; display names EN/IT.
3. **Default picture for every account:** an account with no picture (empty field) shows a deterministic catalogue picture
   chosen from its uid or name. The built-in accounts get fitting defaults; for example Guest gets a neutral one. The coloured
   letter must never appear again where a catalogue exists; it stays only as a last-resort fallback if the catalogue is
   missing. Decide whether the default is stored at account creation or computed at display. Existing installed accounts on
   the trial machine must get pictures after the update without a migration step, so computing at display is likely right.
4. **Shown everywhere an account appears:**
   - the Start menu header if there is one;
   - Control Panel User Accounts, including the Change Picture page as a grid of the 15 pictures with keyboard navigation;
   - "Switch user"/"Log off" dialogs.

   Provide one shared helper to get an account's picture bitmap at a given size, cropped round where the UI wants circles.
   **The logon screens are being redesigned in parallel by another lane (wt/logonui, `apps/logon/ui.c` and the new
   logon_screens files).** Do not edit `apps/logon/`. Expose the helper so the lead can hook it there with a one-line
   change, and document the call in the report.
5. Security: the picture path stays a catalogue-relative path validated as today; no user-supplied files.

## Tests and limits
- Host tests:
  - catalogue present and valid;
  - deterministic default per uid;
  - the helper at every size;
  - Change Picture grid layout EN/IT with no clipping;
  - accounts service picture validation still refuses bad paths.
- Render frames of the Change Picture grid and the User Accounts page to `build/codex/acctpics-frames/` and look at them;
  produce one contact sheet of the 15 pictures at 48 px.
- Image build inputs: make sure the image builder installs the catalogue (static image check if one exists).
- Host suites green (accounts, control, desktop UI). SDK build check with
  /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk.
- Heavy suites under `systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G` with `nice -n 15`. Never run them in
  /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L.
- No QEMU, no image builds, no git commits.
- Report to `build/codex/fx-acctpics-report.md`, including the helper API for the logon hook.
