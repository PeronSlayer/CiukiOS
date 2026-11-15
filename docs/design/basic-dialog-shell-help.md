# Basic dialogs, folder preferences and Help (fx-gaps-b)

Research checked 2026-11-15 after `date -Iseconds` (02:07:56 +01:00).
Directive: [fx-gaps-b](../directives/fx-gaps-b.md); row IDs refer to the
[fundamental behaviour audit](basics-gap-audit.md).

## Sources and implementation decisions

- Windows 98 Resource Kit, read-only extraction `build/rskt/wrkappg_1.htm`,
  common Open/Save shortcuts: F5 refreshes the current folder. Preserve the
  typed filename, filter, view and selected identities while refreshing (D04).
- Microsoft [Windows Interface Guidelines, February 1995 preliminary edition](https://www.ics.uci.edu/~kobsa/courses/ICS104/course-notes/Microsoft_WindowsGuidelines.pdf),
  common dialogs and object interaction: file management belongs in the file
  picker. Reuse its existing nested prompts for rename and confirmed deletion;
  errors leave the picker and the selected object available for retry (D05).
- Microsoft [BROWSEINFO](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-browseinfoa)
  and [SHBrowseForFolder](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shbrowseforfoldera):
  namespace roots and optional typed selection/validation exist in shell 4.71;
  the later shell 5/6 dialog flags are outside the Windows 98 requirement.
  Native selection returns filesystem paths; virtual Computer is a navigation
  node with acceptance disabled. Root containment must be checked after path
  normalization, and a node's full name must never be silently truncated (D07–D09).
- Microsoft [CHOOSEFONT](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta):
  scripts must follow the selected font's supported character sets, and printer
  fonts depend on the selected printer. Never advertise an unavailable script
  or printer face (D11).
- Windows 98 Resource Kit `wrkc06_2.htm:242–285`: General/Custom folder style,
  single-click activation, global View preferences and My Documents redirection.
  Changing the document target changes the default destination and desktop
  object; it does not move the account profile or existing files (S02, S28–S30).
- Microsoft [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links):
  retain the existing link writer and object identity while adding Browse and
  explicit naming to New Shortcut (S09).
- Microsoft [Windows 98 SE General.txt, KB234856](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/234/856.HTM),
  Using Accessibility Shortcuts in Help: Options offers Back, Forward, Print,
  Refresh, Locate and left-pane visibility. History must retain scroll/selection
  in both directions; Print uses the existing printing service (Y01–Y02).
- Microsoft [WinHelp](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa):
  popup positioning is caller state, applied to the next popup, rather than
  silently accepted. Keep the native request authenticated through its existing
  desktop connection and preserve old request decoding (Y03).

No QEMU, image build or hardware qualification is part of this implementation
lane. Host evidence and remaining scope decisions are recorded in
`build/codex/fx-gaps-b-report.md`.

S11 uses a copied, read-only mounted-filesystem query (`MEDIA_GET_FILESYSTEM`)
rather than guessing from drive letter or transport. Microsoft
[GetVolumeInformation](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getvolumeinformationa)
defines the filesystem name as volume information. The existing GET_VOLUME is
restricted to removable/optical media, GET_FORMAT to formattable media; neither
can truthfully identify every mounted fixed FAT/NTFS volume. The new query reads
immutable mount metadata under the namespace lock, with no device I/O, reservation,
allocation or new panic path. An absent/stale mount returns an error; the UI shows
Unknown instead of an invented FAT name. All fields have ABI-oracle coverage.

D11 script availability uses the font's declared
[OpenType OS/2 code-page ranges](https://learn.microsoft.com/en-us/typography/opentype/spec/os2#cpr),
version 1 or later with the full 86-byte table. No script is inferred from the
family name or a handful of glyph probes. A native catalog distinguishes screen
and printer sources, filters the requested source, and returns the chosen charset.
Legacy callers without coverage metadata keep their existing Western choice.

S32 reads the optional SummaryInformation PIDSI_THUMBNAIL (VT_CF) from OLE
compound documents, rather than starting Office or interpreting document macros.
Microsoft [SummaryInformation](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-oleps/f7933d28-2cc4-4b36-bc23-8861cbcd37c4)
and [VtThumbnailValue](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-oshared/427efcef-f31c-4d9e-9e4e-d28ff9bb6e0b)
specify the Windows clipboard tag and WMF/EMF/JPEG representations. Reuse the
existing bounded compound-file reader and native metafile player; reject missing,
malformed, Macintosh and unsupported presentations, retaining the file icon.
The existing worker, input-byte limit, cache and unchanged-file checks still apply.

Office property-set WMF data also needs the legacy 16-bit METAFILEPICT wrapper
(8 bytes), not just the native clipboard wire wrapper (12 bytes). The upstream
[Apache POI Thumbnail reader](https://raw.githubusercontent.com/apache/poi/trunk/poi/src/main/java/org/apache/poi/hpsf/Thumbnail.java)
and its [thumbnail format notes](https://svn.apache.org/repos/asf/poi/site/publish/components/hpsf/thumbnails.html)
identify this layout and CF_DIB. The provider validates WMF headers before choosing
8/12/16-byte metadata layouts; handles are serialized placeholders, never followed.
DIB previews reuse the existing bounded native decoder after a pixel-budget check.
Microsoft [METAFILEPICT](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-metafilepict)
defines mapping/extents, and [MS-WMF mapping modes](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-wmf/2678f2fe-df2e-489d-83db-713a9f6397de)
explains their scaling. These are distinct from any document macro or embedded object.
