# Find: On the Internet and People (fx-shell-gaps5 B)

## Sources and decisions

The Windows 98 Resource Kit, chapter 22, `wrkc22_3.htm`, sections
"LDAP Support" and "Finding People on the Internet", says Start > Find >
People and Outlook Express's Find People both launch Wabfind.dll to search
the local Address Book or configured directory services. `wrkc22_4.htm`,
"Using the Address Book", describes contact creation and editing.
The owner's extracted copies under `build/rskt` were read without modification.
Microsoft's [About Windows Address Book](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/wab/-wab-overview)
confirms Windows 98 supplies Wab.exe, local contact storage, editing and
search, with the user's database in Application Data.

Microsoft's [WebBrowser.GoSearch](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.webbrowser.gosearch)
documents a separately configurable default search page in Internet Options.
This later API documents the browser setting; it is not evidence that the
modern control existed on Windows 98. CiukiOS already has Internet Properties
and a shared durable `internet.cfg`, so add a search URL to that existing
private format and General page, independent of the home page.

[DuckDuckGo's non-JavaScript search documentation](https://duckduckgo.com/duckduckgo-help-pages/features/non-javascript)
links its Lite search page. Choose `https://lite.duckduckgo.com/lite/` as
the default: a search form without a JavaScript dependency. Only absolute
HTTP(S) search pages with a host and no whitespace/control characters are
accepted. Existing configuration files without the new key use the default.
The desktop launcher worker reads the current setting on every Find Internet
launch and passes the URL as one NetSurf argument. Malformed or unreadable
settings produce the normal launch failure; a missing file uses defaults.
No disk access is added to shell menu handling.

People uses the existing Files executable's `people:` entry point, with a
dedicated Find People window and the shared native widgets. It provides a
name filter, a name/e-mail/phone results list and New, Save and Delete contact
actions. The private, versioned UTF-8 TSV store is `contacts.tsv` under
`<USERPROFILE>/Application Data/CiukiOS/Address Book`. No profile means a
visible error and no shared fallback store. Fields reject control characters;
name is required; bounds are 128 contacts and 95/159/63 bytes respectively.
Name search is an ASCII case-insensitive substring match; non-ASCII UTF-8
bytes match literally. An empty filter lists all contacts. Changes reload
under a store-directory lock and use an fsynced temporary file plus rename,
so simultaneous windows cannot silently replace another window's changes.

This is the directive's minimal local address book, not the WAB binary format
or API. WAB import, LDAP, Outlook Express/e-mail/news and full WAB integration
remain NW-9 gaps. Computer is absent from the Find menu while NetBIOS browsing
and network file services remain absent (NW-12); the existing Win+Ctrl+F
unavailable message remains separate from Files, Internet and People.

## Host evidence

The implementation report at `build/codex/fx-findnet-report.md` records exact
commands and outcomes for menu routes, launcher URL resolution, Internet
Properties and durable address-book storage/search/UI. Guest and hardware
qualification belong to the lead; no image is built for this worktree.
