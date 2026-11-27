# Private payloads

Directive fx-privpayload (2026-11-13). The owner keeps some closed-source
programs outside git. The canonical image build installs them when, and only
when, a manifest for them is present on the build workstation. The mechanism is
generic: the tracked code, tests and documents never name a private program.

## Discovery

`scripts/private_payloads.py` reads `<ROOT>/legacy/local/payloads/*/payload.json`.

- `legacy/local/` is git-ignored and never published (AGENTS.md, legacy
  archive). A payload directory may be a symlink to a folder elsewhere on the
  disk; the symlink is followed.
- Directories whose name starts with `.` are ignored, so a payload can be
  disabled by renaming its directory.
- `CIUKI_PRIVATE_PAYLOADS=<directory>` replaces the default directory. A
  relative value is resolved from the repository root.
  `CIUKI_PRIVATE_PAYLOADS=none` disables discovery.
- If the directory is missing or holds no manifest, the build is unchanged:
  no file, no directory, no `build-manifest.json` key, no stage folder.

`scripts/build_image.py` calls the hook in `build_with_stage`
(`add_private_payloads`). The call comes after built-in payload selection
and before the ELF strip, so a private native ELF is
installed without DWARF like every other program.

## Manifest, schema version 1

```json
{
  "schema_version": 1,
  "name": "example-app",
  "files": [
    {"source": "example", "path": "/Programs/example"},
    {"source": "example.ico", "path": "/Programs/example.ico"}
  ],
  "start_menu": [
    {"label": "Example Application", "folder": "", "target": "/Programs/example", "arguments": "",
     "directory": "/Programs", "icon": "/Programs/example.ico", "icon_index": 0}
  ],
  "desktop": [
    {"label": "Example Application", "target": "/Programs/example", "arguments": "",
     "directory": "/Programs", "icon": "/Programs/example.ico", "icon_index": 0}
  ]
}
```

The build refuses a manifest that breaks any of these rules, and stops with
an error that names the payload.

| Field | Rule |
| --- | --- |
| keys | Only the keys above. An unknown key fails the build. `start_menu` and `desktop` are optional, and a manifest needs at least one file or shortcut. |
| `schema_version` | The integer `1`. |
| `name` | `[a-z0-9][a-z0-9-]{0,31}`, unique across manifests. |
| `files[].source` | Relative to the manifest's directory. No absolute path, no `..` or `.` component, no backslash. After symlinks are followed it must be a regular file. |
| `files[].path` | An absolute image file path below `/Programs/`. See the allowed prefixes below. |
| `label` | A FAT long file name: no `\ / : * ? " < > \|`, no control characters (C0, DEL, C1), no leading or trailing space, no trailing dot. At most 63 UTF-8 bytes, because `struct desk_launch_record.label` is `char[64]` (`apps/desktop/shell_link.h`). |
| `target`, `directory`, `icon` | A POSIX path (`/Programs/x`) or a drive path (`C:\Programs\x` or `C:/Programs/x`), below the field capacity (260 bytes with the terminator). `target` is required; `directory` and `icon` default to `""`. |
| `arguments` | UTF-8 without control characters, at most 1023 bytes. Default `""`. |
| `icon_index` | A signed 32-bit integer. Default `0`. |
| `start_menu[].folder` | `""` puts the link directly in Programs. Otherwise one or two FAT long-name components separated by `/`. The desktop scans `Start Menu\Programs` three levels deep (`apps/desktop/desktop.c` `links_depth`). |

### Allowed image paths

Files go only below `/Programs/`, the native program store. That prefix is
part of the SFC-like `/programs/` update set and of the `system` component of
`config/cd-components.json`. The build refuses these paths:

- any path outside `/Programs/`, which covers `/system`, `/System`,
  `/WINDOWS`, `/Documents` and `/Games`;
- `/Programs/Installers/`, the protected installer store
  (`scripts/q3a_demo.py`, user-security-contract 8.3);
- a path that matches any other Setup component or optional-component entry
  of `config/cd-components.json`, such as `/Programs/tcc`. Such a file would
  join that component;
- printable ASCII only, at most 159 characters, the limit of
  `scripts/make_update.py check_path`, so an opt-in update can carry every
  file;
- a path that collides with a built-in payload, a directory or another
  payload. FAT names are compared case-insensitively. This includes a file
  below another file.

### Shortcuts

Each `start_menu[]` entry writes
`/WINDOWS/Start Menu/Programs/<folder>/<label>.lnk`. Each `desktop[]` entry
writes `/WINDOWS/Desktop/<label>.lnk`.

- The Start menu's folder mode shows the file name, so the file name is
  exactly `<label>.lnk`.
- The desktop lists `.lnk` files of `/Windows/Desktop` as link icons,
  labelled from the link's label field (`apps/desktop/shell.c`, cached
  installed links; `apps/desktop/desktop.c` `links_roots`).
- Both folders are All Users locations. sec-user-05 merges them into every
  profile.
- A link placed in `StartUp` runs at logon like any StartUp link.

The bytes use the CiukiOS `.lnk` v3 format (`desk_link_encode`):

- the magic `CIUKLNK3`;
- the header `<Ii5II>`: show = 1, the signed icon index, the five field
  lengths and hotkey = 0;
- then label, target, arguments, directory and icon, in UTF-8 with no NULs;
  4096 bytes at most.

The encoder is `scripts/q3a_demo.py shell_link`, extended with optional
`arguments`, `icon` and `icon_index` keywords. Its earlier output is
unchanged.

The `.lnk` files are generated under the image build's stage
(`<stage>/private-payloads/<name>/`), never in the payload's source folder.
The build also adds every ancestor folder of the files and shortcuts to the
image directory set. `populate_payloads` creates each folder once, without
regard to case.

### Boot installation and updates (fx-commondesktop round 2)

`install()` also writes a private UTF-8 link catalogue and hash-named copies
under `/System/Assets/shell-links/`. The image builder separately writes the
public catalogue. Fresh images keep the original shared-folder links too.
Every private staging record is marked private, excluded from SFC/BUILD
identity and skipped by update/CD distribution unless explicitly opted in.
No private link name enters the public catalogue. Empty staging directories
contain no private metadata or payload bytes.

The privileged kernel boot step reconciles catalogues before logon. Its
sealed `/System/Settings/ShellLinks` state records names and last installed
hashes, so deleted, renamed, modified and colliding user links are preserved.
Updated or retired links change only while still matching the installed
hash. See `ciukios-update.md`, Shared shell links, for rollback and bounds.
These are ordinary cup=1/2 update files under the pre-existing Assets root;
updates never target the shared shell folders directly.

## Evidence in build-manifest.json, without host paths

With at least one payload, the build marks the following records with
`"private": true`:

- every `payloads[]` record of a private file or shortcut;
- every fx-12 `native_elf[]` record of a private file.

These records hold image paths and hashes only. `payload_records` stores
path, sha256, size and attributes. The strip records store path, hashes and
sizes. A host source path never enters the manifest.

The build also writes this key:

```json
"private_payloads": [
  {"name": "example-app",
   "files": ["/Programs/example", "/Programs/example.ico"],
   "start_menu": ["/WINDOWS/Start Menu/Programs/Example Application.lnk"],
   "desktop": ["/WINDOWS/Desktop/Example Application.lnk"],
   "directories": []}
]
```

`directories` lists the folders that only this payload created, such as a
new Start menu folder. The Setup CD uses it to leave those folders off the
medium.

Private payloads are not system files:

- `/System/SFC.LST`, the installed identity used by updates, leaves them out.
- The `/System/BUILD.TXT` `build_manifest_id` leaves them out too. An image
  with private payloads therefore has the same system identity as the same
  build without them.

**How to verify that an image is free of private payloads:** its
`build-manifest.json` has no `private_payloads` key, and no record carries
`"private": true`. `private_payloads.found(manifest)` checks both.

## Distribution: nothing leaves this workstation unless asked

| Consumer | Default | Opt-in |
| --- | --- | --- |
| `scripts/build_cd.py` (Setup CD) | Private records, and the folders only they created, are skipped. The eligibility check never sees them. | `--with-private-payloads`: the files and shortcuts go on the medium, assigned to the `system` component in code (no catalogue row). `cd-manifest.json` then carries `private_payloads` and the boot-image records are marked `"private": true`. |
| `scripts/make_update.py build` (update packages) | Private records are left out of the file set. A default update never adds or removes a private file or link; its local state retains previous private ownership evidence. | `--with-private-payloads`: files and staged shell-link catalogues/objects join the existing INCLUDE set. Previous manifest/state records support replacement and removal. Image sidecars require a matching image hash. The default output name ends in `-private.cup`, and state marks private records. |
| `scripts/ciuki_deploy.py` | As make_update. | `--with-private-payloads`, passed through to make_update. |
| `scripts/release_stable.py` | Refuses a disk, CD or Games manifest with private payloads. | None. |
| `scripts/build_games_edition.py` | Refuses a base manifest with private payloads. | None. |
| `scripts/package_windows_portable.py` | Refuses when a `build-manifest.json` beside `--image` declares private payloads. | None. |
| `scripts/push_release.py` | No change. It publishes only the portable bundle, which the check above guards, and never reads an F0 manifest. | None. |

When the Setup CD is built beside the image and the image has private
payloads, the image manifest's `cd` record also gets
`"private_payloads": "skipped"` or `"included"`.

**To build a releasable image**, run the canonical build with
`CIUKI_PRIVATE_PAYLOADS=none`, or with no manifest in
`legacy/local/payloads/`.

## Tests

`tests/host/test_private_payloads.py` covers:

- discovery: absent directory, override, `none`, a symlinked payload, hidden
  folders;
- the schema refusals;
- the shortcut bytes, decoded in Python and by the desktop's own
  `desk_link_decode` (`tests/host/private_payloads/link_decode.c`);
- the records and metadata, the ELF strip, and the SFC and identity
  exclusion;
- the Setup CD selection and eligibility, update packages, and the release
  refusals.

`tests/host/test_release_stable.py` adds three refusal cases.


## Acceptance prerequisites

An acceptance case can declare `private_payloads`, a nonempty list of absolute
`/Programs/` file paths required in its test image. Before boot the runner uses
this checkout's normal discovery rules and validates the local manifests and
source files. Missing or invalid payloads produce `not_run`; the runner never
copies or installs them. `CIUKI_PRIVATE_PAYLOADS` selects the same directory as
for the image build, including relative paths and the explicit `none` opt-out.
Use that same setting when building the local test image. A local manifest
alone does not establish that an existing image contains the files: launch and
installation evidence must still pass on the selected image. Such images stay
private and are refused by public release packaging.

The reserved `/Programs/Installers/` store is unavailable to private manifests;
use another directory below `/Programs/` and launch its executable from Run.
Keep the manifest and original installer bytes outside tracked files.
