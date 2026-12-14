# Italian UI terminology checked against Italian Windows 98 Second Edition (fx-itterms)

Status: lane `itterms` (owner decision 2026-11-09: a complete Italian locale with Windows 98 Italian terminology; directive
`docs/directives/fx-itterms.md`, work of 2026-11-29). Until this lane the catalogues followed secondary sources
(`localization.md` section 7). This file replaces them by the primary source: the **Italian Windows 98 SE installation
media** supplied by the owner (`third_party/mswin98se/Win98SE.iso`, ignored, never committed or redistributed).

## 1. Method

1. The lead extracted the media's CABs (`BASE4.CAB` set) and Setup INFs. This lane read, with a self-written PE/NE resource
   reader, the `STRINGTABLE`, `MENU`/`MENUEX` and `DIALOG`/`DIALOGEX` resources (language 0x0410, `LANG_ITALIAN`
   sublanguage `SUBLANG_ITALIAN`) of about 750 binaries: `shell32.dll`, `explorer.exe`, `user.exe` (NE), `comdlg32.dll`,
   `kernel32.dll`, the Control Panel applets (`main.cpl`, `deskw95.cpl`, `sysdm.cpl`, `timedate.cpl`, `intl.cpl`,
   `access.cpl`, `powercfg.cpl`, `mmsys.cpl`, `appwiz.cpl`, `netcpl.cpl`, `modem.cpl`, `inetcpl.cpl`), `netdi.dll`,
   `pifmgr.dll` (MS-DOS prompt properties), `mspaint.exe`, `wordpad.exe`, `notepad.exe`, `regedit.exe`, `defrag.exe`,
   `cleanmgr.exe`, `msconfig.exe`, `rsrcmtr.exe`, `scandskw.exe`, `scanregw.exe`, and the `[Strings]` sections of the INFs
   (program group and link names: `applets.inf`, `mmopt.inf`, `motown.inf`, `clip.inf`, `enable.inf`, `net.inf`,
   `mstask.inf`, `rna.inf`, `appletpp.inf`, `msbase.inf`, `shell.inf`). Only terms are recorded here, never whole Microsoft
   strings; the resource dumps lived in the worktree's `build/` and were deleted at the end.
2. Each term below was matched to an **exact resource string** (menu text, dialog control, string-table entry or INF
   `[Strings]` value) with accelerators, trailing colons, ellipses and tab suffixes ignored. The "Resource" column names
   the first such resource (file, kind and id). English terms are those of Windows 98 as shown by the same resource ids
   in the English product (the English media are not available; the Windows 98 Resource Kit text in `build/rskt` and
   the structure of the resources fix the correspondence).
3. Every `it.po` catalogue was checked against the table: where CiukiOS used a different term for the same concept, the
   catalogue was changed (status **changed**); where CiukiOS deliberately keeps its own wording, the reason is recorded
   (status **deliberate difference**, also in section 4).
4. `scripts/l10n.py check`, `lint`, the l10n host tests and the generated Control Panel search index
   (`apps/control/setting_search.py`) were re-run; see `build/codex/itterms-report.md` for the evidence of the run.

Windows 98 Italian is used with these conventions (checked in the resources): commands in the imperative (Apri, Salva);
errors impersonal ("Impossibile trovare il file"); instructions in the infinitive; `&?` for the Help menu; "Guida in
linea"; "periferica" (never "dispositivo") for *device*; "Registro di configurazione" for the *registry*; "Tipi di
carattere" for the *Fonts* folder and "Tipo di carattere" for a typeface; "Accesso facilitato" for *Accessibility*.

## 2. Glossary

### Shell

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| Start (button) | Start | explorer.exe string 578 | **changed** to the Windows 98 term (fx-itterms) |
| Start menu | menu Avvio | shell32.dll string 9104 | same |
| Programs | Programmi | explorer.exe menu 204 | same |
| Favorites | Preferiti | shell32.dll string 9106 | same |
| Documents (Start menu item) | Dati recenti | explorer.exe menu 204 | **changed** to the Windows 98 term (fx-itterms) |
| Settings | Impostazioni | explorer.exe menu 204 | same |
| Find | Trova | shell32.dll dialog 1062 | same |
| Help | Guida in linea | shell32.dll menu 357 | same |
| Run | Esegui | shell32.dll dialog 1003 | same |
| Suspend | Sospendi | shell32.dll dialog 1064 | not used: CiukiOS has no Suspend item (Stand by and Hibernate only) |
| Log Off | Disconnetti %s | shell32.dll menu 247 | same |
| Shut Down | Chiudi sessione | shell32.dll dialog 1064 | same |
| Shut Down Windows (dialog) | Fine della sessione di lavoro | shell32.dll dialog 1064 | **deliberate difference**: CiukiOS keeps Chiudi sessione di CiukiOS |
| Shut down (option) | Arresta il sistema | shell32.dll dialog 1064 | same |
| Restart (option) | Riavvia il sistema | shell32.dll dialog 1064 | same |
| Restart in MS-DOS mode (option) | Riavvia il sistema in modalità MS-DOS | shell32.dll dialog 1064 | **deliberate difference**: CiukiDOS mode (project rule) |
| Stand by | Standby | shell32.dll dialog 1064 | same |
| Hibernate | Sospensione | powercfg.cpl dialog 100 | same |
| Folder Options | Opzioni cartella | explorer.exe menu 204 | same |
| Taskbar options (title) | Opzioni barra delle applicazioni | explorer.exe dialog 6 | same |
| Cascade Windows | Sovrapponi le finestre | explorer.exe menu 205 | **changed** to the Windows 98 term (fx-itterms) |
| Tile Windows Horizontally | Affianca le finestre orizzontalmente | explorer.exe menu 205 | **changed** to the Windows 98 term (fx-itterms) |
| Tile Windows Vertically | Affianca le finestre verticalmente | explorer.exe menu 205 | **changed** to the Windows 98 term (fx-itterms) |
| Minimize All Windows | Riduci a icona tutte le finestre | explorer.exe menu 205 | same |
| Minimize All (undo item) | Riduci tutto a icona | explorer.exe string 537 | **changed** to the Windows 98 term (fx-itterms) |
| Click here to begin | Fare clic per iniziare | explorer.exe string 533 | same |
| My Computer | Risorse del computer | shell32.dll string 9216 | same |
| Network Neighborhood | Risorse di rete | shell32.dll string 9108 | same |
| Recycle Bin | Cestino | shell32.dll string 8964 | same |
| Entire Network | Intera rete | webvw.dll, HTML resource of the Network Neighborhood view: "sull'intera rete" (the capitalised folder title itself is registry data, not in the resources read) | **changed** to the Windows 98 term (fx-itterms) |
| Windows Explorer | Esplora risorse | explorer.exe string 509 | same |
| Desktop | Desktop | shell32.dll string 4162 | same |
| StartUp (folder) | Esecuzione automatica | msconfig.exe dialog 105 | same |
| Accessories | Accessori | actmovie.exe string 3 | same |
| System Tools | Utilità di sistema | applets1.inf [Strings] DiskToolTop_DESC | same |
| Games | Giochi | dinput.dll string 5263 | same |
| Entertainment | Svago | unregmp2.exe string 36 | same |
| Multimedia | Multimedia | mmsys.cpl string 4867 | same |
| Communications | Comunicazioni | appletpp.inf [Strings] COMM_DESC | same |
| MS-DOS Prompt | Prompt di MS-DOS | applets.inf [Strings] MSDOSPrmpt_DESC | **deliberate difference**: Prompt di CiukiDOS (project rule) |
| Empty Recycle Bin | Svuota Cestino | shell32.dll menu 227 | same |
| Restore (recycle bin) | Ripristina | shell32.dll dialog 1075 | same |
| Find: Files or Folders | File o cartelle | shell32.dll menu 229 | same |
| Find: Computer | Computer | shell32.dll menu 229 | same |
| Cut (item menu) | Taglia | shell32.dll string 33560 | same |
| Create Shortcut | Crea collegamento | shell32.dll menu 199 | same |
| Delete | Elimina | shell32.dll string 4146 | same |
| Rename | Rinomina | shell32.dll menu 216 | same |
| Properties | Proprietà | shell32.dll menu 216 | same |
| Send To | Invia a | shell32.dll menu 223 | same |
| Paste Shortcut | Incolla collegamento | shell32.dll menu 215 | same |
| Invert Selection | Inverti selezione | shell32.dll menu 216 | same |
| Select All | Seleziona tutto | shell32.dll menu 217 | same |
| Large Icons | Icone grandi | shell32.dll string 33577 | same |
| Small Icons | Icone piccole | shell32.dll string 33578 | same |
| List | Elenco | shell32.dll string 33579 | same |
| Details | Dettagli | shell32.dll dialog 1073 | same |
| Customize this Folder | Personalizza cartella | shell32.dll string 6476 | same |
| Arrange Icons | Disponi icone | shell32.dll menu 215 | same |
| Auto Arrange | Disposizione automatica | shell32.dll menu 215 | same |
| Line Up Icons | Allinea icone | shell32.dll menu 215 | same |
| Refresh | Aggiorna | shell32.dll string 5297 | same |
| by Name | Per nome | shell32.dll menu 221 | same |
| by Type | Per tipo | shell32.dll menu 221 | same |
| by Size | Per dimensione | shell32.dll menu 221 | same |
| by Date | Per data | shell32.dll menu 221 | same |
| Map Network Drive | Connetti unità di rete | shell32.dll menu 203 | same |
| Disconnect Network Drive | Disconnetti unità di rete | shell32.dll menu 225 | same |
| Format | Formatta | shell32.dll menu 247 | same |
| Eject | Espelli | shell32.dll menu 247 | same |
| History | Cronologia | shell32.dll string 9123 | same |
| Briefcase | Sincronia file | shell32.dll menu 250 | **changed** to the Windows 98 term (fx-itterms) |
| Pause Printing | Interrompi stampa | shell32.dll menu 353 | **changed** to the Windows 98 term (fx-itterms) |
| Set as Default | Imposta come predefinita | shell32.dll menu 353 | same |
| Use Printer Offline | Usa stampante non in linea | shell32.dll menu 353 | same |
| Purge Print Documents | Elimina documenti in stampa | shell32.dll menu 353 | same |
| Cancel Printing | Annulla stampa | shell32.dll menu 357 | same |
| Confirm File Delete | Conferma eliminazione file | shell32.dll dialog 1011 | same |
| Confirm File Replace | Conferma sostituzione file | shell32.dll dialog 1014 | same |
| Confirm Folder Delete | Conferma eliminazione cartella | shell32.dll dialog 1012 | same |

### Files

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| Name (column) | Nome | shell32.dll dialog 1066 | same |
| In Folder (column) | Nella cartella | shell32.dll string 8977 | same |
| Size (column) | Dimensione | shell32.dll dialog 1041 | same |
| Type (column) | Tipo | shell32.dll dialog 1040 | same |
| Modified (column) | Modificato | shell32.dll string 8980 | **changed** to the Windows 98 term (fx-itterms) |
| Comment (column) | Commento | shell32.dll dialog 1072 | same |
| Path (column) | Percorso | shell32.dll dialog 1040 | same |
| Date Deleted (column) | Data di eliminazione | shell32.dll string 8986 | **changed** to the Windows 98 term (fx-itterms) |
| Attributes (column) | Attributi | shell32.dll dialog 1041 | same |
| Created (properties) | Data creazione | shell32.dll dialog 1041 | **changed** to the Windows 98 term (fx-itterms) |
| Last modified (properties) | Ultima modifica | shell32.dll dialog 1041 | **changed** to the Windows 98 term (fx-itterms) |
| Last accessed (properties) | Ultimo accesso | shell32.dll dialog 1041 | **changed** to the Windows 98 term (fx-itterms) |
| Contents (folder properties) | Contenuto | shell32.dll dialog 1044 | **changed** to the Windows 98 term (fx-itterms) |
| MS-DOS name | Nome MS-DOS | shell32.dll dialog 1041 | same |
| Read-only | Sola lettura | shell32.dll dialog 1041 | same |
| Hidden | Nascosto | shell32.dll dialog 1041 | same |
| Archive | Archivio | shell32.dll dialog 1041 | same |
| System | Sistema | shell32.dll dialog 1041 | same |
| Used space | Spazio utilizzato | shell32.dll dialog 1080 | same |
| Free space | Spazio disponibile | shell32.dll dialog 1080 | same |
| Capacity | Capacità | shell32.dll dialog 1080 | same |
| 3.5-inch floppy | Floppy da 3,5 pollici | shell32.dll string 9393 (substring) | **changed** to the Windows 98 term (fx-itterms) |
| Removable disk | Disco rimovibile | shell32.dll string 9391 | same |
| Hard disk | Disco rigido | sysdm.cpl dialog 1741 | same |
| Quick View (File menu command, window title) | Anteprima | Help topic `windows.chm` "Per visualizzare un file in anteprima" ("Scegliere Anteprima dal menu File", window "Anteprima"); `insoview.dll` strings 2 and 10 | **changed** to the Windows 98 term (fx-itterms round 2; was Visualizzazione rapida) |
| Up (Explorer toolbar button, Up One Level) | Cartella superiore | `windows.chm` "fcab_look_at_files" (the button's alt text "pulsante cartella superiore"); `comdlg32.dll` string 702 | **changed** (fx-itterms round 2; was Livello superiore; the toolbar label itself stays "Su": the toolbar text of Explorer is in `browseui.dll`/`shdocvw.dll` bitmaps and strings that the media do not carry as text) |
| Search (Explorer bar button) | Cerca | `windows.chm` ("pulsante Cerca", "barra di Explorer Cerca"); `shdoclc.dll` dialog 3211 | same |
| Find > People | Contatti... (menu), Trova contatti (window) | `wab9x50.inf` `STR_PEOPLE` and `STR_FIND_PEOPLE`; `wab32res.dll` dialog 139; `msoeres.dll` menu 104 | **changed** (fx-itterms round 2; was Persone / Trova persone) |

### Control Panel

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| Control Panel | Pannello di controllo | shell32.dll string 4161 | same |
| Add/Remove Programs | Installazione applicazioni | appwiz.cpl string 2001 | same |
| Add New Hardware | Installazione nuovo hardware | sysdm.cpl dialog 156 | same |
| Accessibility Options | Accesso facilitato | access.cpl string 1 | **changed** to the Windows 98 term (fx-itterms) |
| Accessibility Wizard | Impostazione guidata Accesso facilitato | accwiz.exe dialog 109 | **changed** to the Windows 98 term (fx-itterms) |
| StickyKeys | Tasti permanenti | access.cpl dialog 201 | same |
| FilterKeys | Filtro tasti | access.cpl dialog 201 | same |
| ToggleKeys | Segnali acustici | access.cpl dialog 201 | same |
| SoundSentry | Segnali visivi | access.cpl dialog 202 | same |
| High Contrast | Contrasto elevato | access.cpl dialog 204 | same |
| MouseKeys | Controllo puntatore | access.cpl dialog 205 | same |
| SerialKeys | Periferica alternativa | access.cpl dialog 203 | **changed** to the Windows 98 term (fx-itterms) |
| Date/Time | Data e ora | timedate.cpl dialog 1 | **changed** to the Windows 98 term (fx-itterms) |
| Time zone (tab) | Impostazione fuso orario | timedate.cpl dialog 1 | **deliberate difference**: CiukiOS tab is Fuso orario |
| Daylight saving | ora legale | timezone.inf [Strings] GMT_PLUS_00_A_DAYLIGHT (substring) | same |
| Display | Schermo | shell32.dll dialog 14371 | same |
| Background | Sfondo | shell32.dll dialog 14374 | same |
| Screen Saver | Screen saver | deskw95.cpl dialog 150 | same |
| Appearance | Aspetto | deskw95.cpl dialog 152 | same |
| Settings (display) | Impostazioni | explorer.exe menu 204 | same |
| Screen area | Area dello schermo | deskw95.cpl dialog 159 | same |
| Colors | Colori | deskw95.cpl dialog 159 | same |
| Color palette | Tavolozza dei colori | deskw95.cpl dialog 153 | same |
| Refresh rate | Frequenza di aggiornamento | deskw95.cpl dialog 160 | same |
| Font size | Dimensione caratteri | deskw95.cpl dialog 153 | same |
| Fonts (folder) | Tipi di carattere | comdlg32.dll string 1280 | **changed** to the Windows 98 term (fx-itterms) |
| Keyboard | Tastiera | main.cpl string 102 | same |
| Mouse | Mouse | shell32.dll dialog 14374 | same |
| Buttons | Pulsanti | main.cpl dialog 100 | same |
| Pointers | Puntatori | main.cpl dialog 101 | same |
| Double-click speed | Velocità doppio clic | main.cpl dialog 100 | same |
| Pointer speed | Velocità puntatore | main.cpl dialog 103 | same |
| Pointer trails | Traccia mouse | main.cpl dialog 103 | same |
| Regional Settings | Impostazioni internazionali | intl.cpl dialog 104 | same |
| Sounds | Suoni | mmsys.cpl string 4869 | same |
| Multimedia | Multimedia | mmsys.cpl string 4867 | same |
| Modems | Modem | acctres.dll dialog 104 | same |
| Passwords | Password | acctres.dll dialog 107 | same |
| Power Management | Risparmio energia | sysdm.cpl dialog 532 | same |
| Power schemes | Combinazioni risparmio energia | powercfg.cpl dialog 100 | same |
| Power Meter | Misuratore alimentazione | powercfg.cpl dialog 102 | same |
| Turn off monitor | Spegni il monitor | powercfg.cpl dialog 100 | **changed** to the Windows 98 term (fx-itterms) |
| Turn off hard disks | Disattiva i dischi rigidi | powercfg.cpl dialog 100 | **changed** to the Windows 98 term (fx-itterms) |
| Low battery alarm | Avviso livello di carica batterie basso | powercfg.cpl dialog 103 | **changed** to the Windows 98 term (fx-itterms) |
| Critical battery alarm | Avviso batterie quasi scariche | powercfg.cpl dialog 103 | **changed** to the Windows 98 term (fx-itterms) |
| AC power | Alimentazione da rete elettrica | powercfg.cpl dialog 100 | **changed** to the Windows 98 term (fx-itterms) |
| Battery power | Alimentazione a batterie | powercfg.cpl dialog 100 | **changed** to the Windows 98 term (fx-itterms) |
| Users | Utenti | dvdplay.exe dialog 146 | same |
| Network | Rete | shell32.dll dialog 1076 | same |
| Internet Options | Opzioni Internet | browselc.dll string 12915 | same |
| Game Controllers | Periferiche di gioco | gcdef.dll string 5760 | same |
| Telephony | Telefonia | tapiui.dll string 8 | same |
| Device Manager | Gestione periferiche | sysdm.cpl dialog 505 | same |
| Hardware Profiles | Profili hardware | sysdm.cpl dialog 102 | same |
| Performance | Prestazioni | shell32.dll dialog 14371 | same |
| Virtual memory | Memoria virtuale | sysdm.cpl dialog 2500 | same |
| Resources | Risorse | sysdm.cpl dialog 1323 | same |
| device | periferica | atmui.dll string 10247 | **changed** to the Windows 98 term (fx-itterms) |
| Registry | Registro di configurazione | regedit.exe menu 103 | **changed** to the Windows 98 term (fx-itterms) |
| Registry Editor | Editor del Registro di configurazione | regedit.exe string 16 | **changed** to the Windows 98 term (fx-itterms) |
| Registry Checker | Controllo del Registro di Windows | scanregw.exe dialog 101 | **deliberate difference**: Controllo del Registro di configurazione (product name) |
| System Configuration Utility | Utilità di configurazione di sistema | msconfig.exe string 1 | **changed** to the Windows 98 term (fx-itterms) |
| Disk Defragmenter | Utilità di deframmentazione dischi | defrag.exe string 339 | same |
| Disk Cleanup | Pulitura disco | shell32.dll dialog 1006 | same |
| ScanDisk | ScanDisk | msinfo.inf [Strings] SCANDISK_NAME | same |
| Resource Meter | Misuratore risorse | rsrcmtr.exe dialog 100 | **changed** to the Windows 98 term (fx-itterms) |
| Scheduled Tasks | Operazioni pianificate | mstask.inf [Strings] SHELL_NAME | same |
| Dial-Up Networking | Accesso remoto | accwiz.exe string 3117 | same |
| Wizard (setup wizard) | Installazione guidata | appwiz.cpl dialog 100 (substring) | same |

### Dialogs

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| Open | Apri | shell32.dll menu 233 | same |
| Save As | Salva con nome | shell32.dll string 9022 | same |
| Look in | Cerca in | shell32.dll dialog 1066 | same |
| File name | Nome file | shell32.dll dialog 1060 | same |
| Files of type | Tipo file | comdlg32.dll dialog 1536 | same |
| Open as read-only | Apri in sola lettura | comdlg32.dll dialog 1547 | same |
| Up One Level (file dialog) | Cartella superiore | comdlg32.dll string 702 | **changed** to the Windows 98 term (fx-itterms) |
| Create New Folder | Crea nuova cartella | comdlg32.dll string 703 | same |
| Find | Trova | shell32.dll dialog 1062 | same |
| Match whole word only | Parola intera | comdlg32.dll dialog 1540 | **changed** to the Windows 98 term (fx-itterms) |
| Match case | Maiuscole/minuscole | shell32.dll menu 303 | same |
| Direction | Direzione | comdlg32.dll dialog 1540 | same |
| Find Next | Successivo | comdlg32.dll dialog 1540 | same |
| Replace | Sostituisci | comdlg32.dll dialog 1541 | same |
| Replace All | Sostituisci tutto | comdlg32.dll dialog 1541 | same |
| Font (dialog) | Carattere | shell32.dll dialog 14372 | same |
| Font (name label) | Tipo di carattere | comdlg32.dll dialog 1543 | **changed** to the Windows 98 term (fx-itterms) |
| Font style | Stile | comdlg32.dll dialog 1543 | same |
| Size (points) | Punti | comdlg32.dll dialog 1543 | **changed** to the Windows 98 term (fx-itterms) |
| Effects | Effetti | comdlg32.dll dialog 1543 | same |
| Strikeout | Barrato | comdlg32.dll dialog 1543 | same |
| Underline | Sottolineato | comdlg32.dll dialog 1543 | same |
| Color | Colore | comdlg32.dll dialog CHOOSECOLOR | same |
| Sample | Esempio | comdlg32.dll dialog 1543 | same |
| Script | Scrittura | comdlg32.dll dialog 1543 | **changed** to the Windows 98 term (fx-itterms) |
| Hue | Tonalità | comdlg32.dll dialog CHOOSECOLOR | **changed** to the Windows 98 term (fx-itterms) |
| Saturation | Saturazione | comdlg32.dll dialog CHOOSECOLOR | **changed** to the Windows 98 term (fx-itterms) |
| Luminosity | Luminosità | comdlg32.dll dialog CHOOSECOLOR | **changed** to the Windows 98 term (fx-itterms) |
| Define Custom Colors | Definisci colori personalizzati | commdlg.dll dialog CHOOSECOLOR | same |
| Add to Custom Colors | Aggiungi ai colori personalizzati | comdlg32.dll dialog CHOOSECOLOR | same |
| Print | Stampa | shell32.dll menu 356 | same |
| Printer | Stampante | shell32.dll menu 357 | same |
| Where (printer location) | Percorso | shell32.dll dialog 1040 | **changed** to the Windows 98 term (fx-itterms) |
| Print range | Intervallo di stampa | comdlg32.dll dialog 1538 | **changed** to the Windows 98 term (fx-itterms) |
| All | Tutto | comdlg32.dll dialog 1538 | same |
| Pages | Pagine | comdlg32.dll dialog 1538 | same |
| Selection | Selezione | comdlg32.dll dialog 1538 | same |
| Number of copies | Numero copie | comdlg32.dll dialog 1538 | **changed** to the Windows 98 term (fx-itterms) |
| Collate | Fascicola | comdlg32.dll dialog 1538 | same |
| Print to file | Stampa su file | comdlg32.dll dialog 1538 | same |
| Page Setup | Imposta pagina | comdlg32.dll dialog 1546 | same |
| Paper (group) | Foglio | comdlg32.dll dialog 1539 | **changed** to the Windows 98 term (fx-itterms) |
| Size (paper) | Formato | comdlg32.dll dialog 1539 | **changed** to the Windows 98 term (fx-itterms) |
| Source (paper) | Alimentazione | comdlg32.dll dialog 1539 | same |
| Orientation | Orientamento | comdlg32.dll dialog 1539 | same |
| Portrait | Verticale | comdlg32.dll dialog 1539 | same |
| Landscape | Orizzontale | comdlg32.dll dialog 1539 | same |
| Margins | Margini | comdlg32.dll dialog 1546 | same |
| Left / Right / Top / Bottom | Sinistro / Destro / Superiore / Inferiore | comdlg32.dll dialog 1546 | same |
| Colors (names): Maroon | Bordeaux | comdlg32.dll string 1041 | **changed** to the Windows 98 term (fx-itterms) |
| Colors (names): Navy | Blu scuro | comdlg32.dll string 1044 | **changed** to the Windows 98 term (fx-itterms) |
| Colors (names): Lime | Verde limone | comdlg32.dll string 1050 | **changed** to the Windows 98 term (fx-itterms) |
| Colors (names): Silver | Grigio chiaro | comdlg32.dll string 1048 | **changed** to the Windows 98 term (fx-itterms) |
| Colors (names): Teal | Verde acqua | comdlg32.dll string 1046 | same |
| Colors (names): Aqua | Azzurro | comdlg32.dll string 1054 | same |
| Colors (names): Fuchsia | Fucsia | comdlg32.dll string 1053 | same |
| Colors (names): Olive | Verde oliva | comdlg32.dll string 1043 | same |

### Applications

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| Notepad | Blocco note | notepad.exe dialog 12 | same |
| Search (Notepad menu) | Cerca | shell32.dll dialog 1051 | same |
| Word Wrap | A capo automatico | wordpad.exe dialog 159 | same |
| Time/Date | Ora/Data | notepad.exe menu 1 | same |
| WordPad Insert > Date and time | Data e ora | timedate.cpl dialog 1 | same |
| Paste Special | Incolla speciale | wordpad.exe menu 4 | same |
| Clear (WordPad) | Cancella | explorer.exe dialog 9 | same |
| Ruler | Righello | wordpad.exe menu 4 | same |
| Format Bar | Barra di formattazione | wordpad.exe menu 4 | same |
| Bulleted list | Elenco puntato | wordpad.exe menu 4 | same |
| Calculator | Calcolatrice | calc.exe dialog 101 | same |
| Paint | Paint | mspaint.exe string 57344 | same |
| Flip/Rotate | Capovolgi/Ruota | mspaint.exe menu 2 | same |
| Clipboard Viewer | Visualizzatore Appunti | clipbrd.exe string 100 | same |
| CD Player | Lettore CD | cdplayer.exe dialog 104 | same |
| Sound Recorder | Registratore di suoni | sndrec32.exe dialog 100 | same |
| Volume Control | Controllo volume | azt16c.drv string 70 | same |
| Media Player | Lettore multimediale | mplayer.exe string 100 | same |
| Character Map | Mappa caratteri | charmap.exe dialog CHARMAP | same |
| Phone Dialer | Connessione telefonica | acctres.dll string 40220 | **changed** to the Windows 98 term (fx-itterms) |
| Magnifier | Magnifier | magnify.exe dialog 103 | **changed** to the Windows 98 term (fx-itterms) |
| Task Manager | Gestione attività | no Windows 98 equivalent (the Windows 98 Close Program dialog is user.exe dialog 11 "Termina operazione") | **deliberate difference**: no Windows 98 equivalent |
| End Task | Termina operazione | user.exe dialog 11 | same |
| Wait (not responding dialog) | Attendi | user.exe dialog 11 | same |
| Not responding | non risponde | rasapi32.dll string 2150 (substring) | same |
| Registry export | Esporta file del Registro di configurazione | regedit.exe string 33 | **changed** to the Windows 98 term (fx-itterms) |

### DOS session

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| Program (tab) | Programma | shell32.dll dialog 14368 | same |
| Font (tab) | Tipo di carattere | comdlg32.dll dialog 1543 | **changed** to the Windows 98 term (fx-itterms) |
| Memory (tab) | Memoria | shell32.dll dialog 14370 | same |
| Screen (tab) | Schermo | shell32.dll dialog 14371 | same |
| Misc (tab) | Altre | shell32.dll dialog 14374 | **changed** to the Windows 98 term (fx-itterms) |
| Working directory | Directory di lavoro | shell32.dll dialog 14368 | **changed** to the Windows 98 term (fx-itterms) |
| Close on exit | Chiudi all'uscita | shell32.dll dialog 14368 | same |
| Allow screen saver | Consenti screen saver | shell32.dll dialog 14374 | same |
| Quick edit | Modifica rapida | shell32.dll dialog 14374 | same |
| Fast pasting | Incolla rapido | shell32.dll dialog 14374 | same |
| Full-screen | Schermo intero | shell32.dll dialog 14371 | same |
| Window | Finestra | shell32.dll dialog 14371 | same |
| Exclusive mode | Modalità esclusiva | shell32.dll dialog 14374 | same |
| Conventional memory | Memoria convenzionale | shell32.dll dialog 14370 | same |
| Expanded memory (EMS) | Memoria espansa (EMS) | shell32.dll dialog 14370 | same |
| Extended memory (XMS) | Memoria estesa (XMS) | shell32.dll dialog 14370 | same |
| Hotkeys | Tasti di scelta rapida | shell32.dll dialog 1040 | same |

### Network

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| Network password | Password di rete | digest.dll dialog 101 | same |
| Client for Microsoft Networks | Client per reti Microsoft | netcli.inf [Strings] VREDIR_HELP ("Il client per reti Microsoft ...") | same |
| Workgroup | Gruppo di lavoro | netdi.dll dialog 800 | same |
| Computer name | Nome computer | shell32.dll dialog 1069 | same |
| Computer description | Descrizione computer | netdi.dll dialog 800 | same |
| Identification (tab) | Identificazione | netdi.dll dialog 800 | same |
| Configuration (tab) | Configurazione | shell32.dll dialog 14369 | same |
| Access Control (tab) | Controllo di accesso | netdi.dll dialog 1600 | not used: CiukiOS has no share-level access control tab |
| Adapter | Scheda | deskw95.cpl dialog 512 | same |
| Protocol | Protocollo | netdi.dll string 11101 | same |
| Service | Servizio | netdi.dll string 11301 | same |
| Binding | Binding | netdi.dll dialog 1000 | **changed** to the Windows 98 term (fx-itterms) |
| File and printer sharing | Condivisione di file e stampanti | netdi.dll dialog 100 | same |
| Network adapter | scheda di rete | msdet.inf [Strings] net | same |

### Accounts

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| User name | Nome utente | acctres.dll dialog 2204 | same |
| Password | password | acctres.dll dialog 107 | same |
| Logon (noun) | accesso | decpsmw4.dll dialog SNMP_ADD | same |
| Log on to Windows | Accesso a Windows | netdi.dll string 11006 | same |
| Change Password | Cambia password | conf.exe dialog 20132 | same |
| Permissions | Autorizzazioni | inetcplc.dll string 4779 (substring) | **changed** to the Windows 98 term (fx-itterms) |

### Messages

| English (Windows 98) | Italian Windows 98 SE | Resource (Italian media) | CiukiOS |
|---|---|---|---|
| This program has performed an illegal operation and will be shut down | Questo programma ha eseguito un'operazione non valida e sarà terminato | kernel32.dll string 105 | same (CiukiOS says verrà chiuso) |
| Cannot find the file | Impossibile trovare il file | mmsys.cpl string 5404 | same |
| Not enough memory | Memoria insufficiente | shell32.dll string 9357 | same |
| Enter the name of the program (Run) | Immettere il nome del programma, della cartella, del documento o della risorsa Internet che si desidera aprire. | shell32.dll dialog 1003 | **deliberate difference**: own wording of the same prompt |
| File already exists. Replace the file? | Sostituire il file? | wordpad.exe string 136 (substring) | same |
| Click OK to continue | Fare clic su | vdoplstr.dll string 259 (substring) | same |
| Safe mode | Modalità provvisoria | user.exe string 521 | same |

## 3. Further findings that are not table rows

- Windows 98 Italian names the *Start button* "Start" and the *menu* "menu Avvio" ("fare clic sul pulsante Start",
  `hypertrm.dll` string 711; "menu Avvio", `explorer.exe` dialog 9); the earlier glossary row `Start -> Avvio` was wrong
  and `apps/desktop/shell.c` carried the same wrong claim in a comment.
- The Start menu's *Documents* item is "Dati recenti" (`explorer.exe` menu 204); "Documenti" is *My Documents*
  (`shell32.dll` string 9324).
- The Windows 98 Italian CD AutoPlay switch is only the check box "Notifica inserimento automatico" (`iosclass.dll`
  dialog 1323); "Esecuzione automatica" is the StartUp folder (`shell32.dll` string 9088).
- File properties: "Data creazione:", "Ultima modifica:", "Ultimo accesso:" (`shell32.dll` dialog 1041), the details
  column is "Modificato" (`shell32.dll` string 8980), the deleted-items column "Data di eliminazione" (string 8986).
- Printing dialogs (`comdlg32.dll` dialogs 1538, 1539, 1546): "Percorso:" (printer location), "Intervallo di stampa",
  "Numero copie", group "Foglio", "Formato:" and "Alimentazione:".
- The MS-DOS prompt property sheet (`pifmgr.dll`): tabs Programma, Tipo di carattere, Memoria, Schermo, Altre; "Directory
  di lavoro", "Incolla rapido", "Modalità MS-DOS" (CiukiOS: "modalità CiukiDOS").

## 4. Where CiukiOS deliberately differs

| Windows 98 Italian | CiukiOS | Reason |
|---|---|---|
| Prompt di MS-DOS, modalità MS-DOS, Riavvia il sistema in modalità MS-DOS | Prompt di CiukiDOS, modalità CiukiDOS | project rule: "CiukiDOS mode", never "MS-DOS mode" (the DOS file-type names "Programma MS-DOS" keep Windows' name: they describe a file format) |
| Fine della sessione di lavoro (Shut Down dialog title) | Chiudi sessione di CiukiOS | CiukiOS names its product in the title; the buttons keep Windows' words |
| Impostazione fuso orario (tab) | Fuso orario | CiukiOS's tab text is short; the concept term "fuso orario" is the same |
| (no Task Manager in Windows 98) Gestione attività | Gestione attività | the Windows NT/2000 term is the established Italian name; the Windows 98 dialog "Termina operazione" is kept for the button |
| Controllo del Registro di Windows (Registry Checker) | Controllo del Registro di configurazione | product name without "Windows"; "Registro di configurazione" is the Windows 98 term |
| Esecuzione automatica (StartUp folder) | also used for AutoPlay | Windows 98 has no named AutoPlay feature (its check box is "Notifica inserimento automatico"); no better established term |
| Time zone list in Setup | Windows 98 region wording where the zone exists there; the CiukiOS zone set | the zone set is CiukiOS's (`ciuki/tzdata.h`, 60 zones with the IANA rules in force; it includes Marquesas, Kathmandu, Yangon, Nuku'alofa, Kiritimati, West Central Africa and a separate UTC, absent from Windows 98, which has 65 differently grouped entries); the Italian region words are Windows 98's (section 5.4); the "(GMT+hh:mm)" prefix keeps the shared English form instead of "(GMT + h.mm h)" |
| Sospensione (hibernate) | Sospensione | same term as `powercfg.cpl` dialog 105; "Sospendi" is Windows 98's *Suspend* item, which CiukiOS does not have |
| Original Location column "Posizioni originali" (`shell32.dll` string 8985) | Posizione originale | Windows' plural is a column group label; CiukiOS's column names one location |
| Run dialog text (`shell32.dll` dialog 1003) | own wording of the same prompt | same concept and terms (programma, cartella, documento, risorsa Internet); CiukiOS wording kept |

Not found in the media and therefore left as the lane found it (recorded, not guessed): the Italian names of features
that Windows 98 never had (accounts UI of XP, Network and Sharing, the browser, Mail and Music apps, the Update
program, Setup's CiukiOS-specific pages). Those keep the Microsoft Italian style of `localization.md` section 1.3 and
the vocabulary above.

## 5. Round 2 (2026-11-29, lead decisions; same media)

Sources added in this round: the Windows 98 Help in the media (`*.chm`: `windows.chm`, `common.chm`, `getstart.chm`,
`w98basic.chm`, `mstask.chm`, `access.chm`, `wordpad.chm`, `dialer.chm`, ... about 360 HTML topics, read as text), the
message tables (`RT_MESSAGETABLE`) of `kernel32.dll` and `mswsock.dll`, `timezone.inf`, `wab9x50.inf`, `wab32res.dll`.
Counts below are occurrences of the phrase in the extracted resources and in the Help text.

### 5.1 Start button (round 2 asked for "Avvio"; the media say "Start"; round 3 decided media-exact "Start")

The Italian media name the button **Start** (`explorer.exe` string 578; the Help says "fare clic sul pulsante Start"
344 times) and the menu **menu Avvio** (47 times in the Help, 45 in resources; "menu Start" 4 and 2). "Pulsante Avvio"
(4 times, all in ScanDisk/Backup) is the Avvio push button of those programs. The catalogues keep **Start**
(button) and **menu Avvio** (menu), as after round 1; reverting to "Avvio" is the 15 `desktop`/`accessories` entries of
the round-1 diff. Round 3 (lead/owner, 2026-11-29 16:37): "Start" is final, media-exact; no "Avvio" entry is to be
reinstated for the button (the remaining "Avvio" strings are the menu, "Avvio veloce" = Quick Launch, "Startup" and
"Avvio di ..." = starting).

### 5.2 Registry

"Registro di configurazione" is the Windows 98 name (201 resource hits including `regedit.exe` menu 103, 39 in the Help);
"registro di sistema" also occurs (50 resource hits in third-party driver DLLs and `wordpad.exe`; 2 in the Help). No
"Registro di sistema" is left in the tree.

### 5.3 Briefcase, Phone Dialer, Magnifier

| English | Italian Windows 98 | Resource |
|---|---|---|
| Briefcase | Sincronia file | Help `windows.chm` ("utilizzare Sincronia file", 30 occurrences), `net.inf` `Briefcase_Desc`, `shell32.dll` menu 250 |
| Phone Dialer | Connessione telefonica | Help `dialer.chm`/`windows.chm` (7 occurrences: "Utilizzo di Connessione telefonica per effettuare chiamate dal computer"), `appletpp.inf` `DIALER_DESC`, `dialer.exe` |
| Magnifier | Magnifier | Help (42 occurrences), `enable.inf` `MAGNIFY_NAME`, `magnify.exe` dialog 100 |

Paint's zoom tool has no name in the Paint resources (`mspaint.exe` has only menu "Zoom" and string 638 "Ingrandisci");
Paint's tool name "Lente di ingrandimento" stays, as it names a tool, not the accessibility utility.

### 5.4 Setup time-zone list

Source: `timezone.inf` of the Italian media (65 zones, `[Strings]` `GMT_*_DESC`). CiukiOS words follow it where the zone
exists there: Eniwetok, Kwajalein (date line); Is. Midway, Samoa; Pacifico (USA e Canada); Fuso occ./cen./or. (USA e
Canada); Bogotà; Atlantico (Canada); Medioatlantico; Is. di Capo Verde; Ora di Greenwich; Dublino, Edimburgo,
Lisbona, Londra; Vilna; Cairo; Mosca, S. Pietroburgo; Abu Dhabi, Muscat; Bombay, Calcutta, Madras, Delhi; Urumchi;
Seoul; Is. Salomone, Nuova Caledonia. Zones Windows 98 does not have keep the previous standard Italian name
(Isole Marchesi, Kathmandu, Yangon (Rangoon), Nuku'alofa, Isola Kiritimati, Africa centro-occidentale, Ora universale
coordinata). The Control Panel Date/Time list shows the English labels of `ciuki/tzdata.h` (it does not use the
Setup catalogue): reported as a gap, not changed here.

### 5.5 Explorer words from the Help

| English | Italian Windows 98 | Evidence | CiukiOS now |
|---|---|---|---|
| Up (button) | Cartella superiore | Help topic "Esplorare il contenuto del computer": alt text of the toolbar button "pulsante cartella superiore"; `comdlg32.dll` string 702 | menu and Organize button "Cartella superiore"; the toolbar label "Su" kept (no text for it in the media) |
| Quick View | Anteprima | Help topic "Per visualizzare un file in anteprima"; `insoview.dll` | Anteprima (all catalogues; "Visualizzazione rapida" kept as a search keyword) |
| Search (Explorer bar) | Cerca | Help ("barra di Explorer Cerca", "pulsante Cerca") | same |
| Find (Start menu) | Trova | Help ("scegliere Trova, quindi File o cartelle") | same |
| Find > People | Contatti | `wab9x50.inf` `STR_PEOPLE`, `STR_FIND_PEOPLE` | Contatti... / Trova contatti |

### 5.6 Other terms found by the Win32 DLL and errno comparison

| Item | Was | Now | Evidence |
|---|---|---|---|
| WAB "Nickname" | Soprannome | Alternativo | `wab32res.dll` (name page: Nome, Secondo nome, Cognome, Visualizzato, Alternativo) |
| WAB "Display" | Visualizza | Visualizzato | same |
| e-mail | e-mail | posta elettronica (341 occurrences against 12 "e-mail") | `wab32res.dll`, `acctres.dll`, Help |
| Enter Network Password (caption) | Immissione password di rete | Password di rete | `mprserv.dll` dialog 1 |
| Image file (resource errors 1812-1815) | file di immagine; ID di lingua | file immagine; ID di linguaggio | `kernel32.dll` message table 1812-1815 |
| E_ABORT, E_UNEXPECTED text | Operazione interrotta; Errore irreparabile | Operazione terminata; Errore inatteso | `kernel32.dll` message table 0x80004004, 0x8000FFFF |
| errno device (ENXIO, ENODEV, ENOTTY) | Dispositivo | Periferica | `kernel32.dll` messages 29-31, `mswsock.dll` 10053, 10065 |
| EDEADLK | Deadlock evitato | Stallo evitato | `kernel32.dll` message 1131 |
| ENETDOWN | Rete non attiva | Rete inattiva | `mswsock.dll` 10039 |
| ECONNRESET | reimpostata | ripristinata | `mswsock.dll` 10037 |
| ETIMEDOUT | Tempo scaduto | Tempo esaurito | `mswsock.dll` 10033 |
| EDQUOT | Quota del disco superata | Limite del disco superato | `mswsock.dll` 10020 |

Deliberately kept: errno "Accesso negato" (`kernel32.dll` message 5, same), "cartella" for directory in the errno table
(Windows 98's Winsock table says "directory", its shell says "cartella"), "Computer remoto non raggiungibile" (Winsock:
"Host non raggiungibile"), message 120 (the media text is the Win9x "valid only in Win32 mode" sentence; CiukiOS keeps a
generic text), the sentence structure of the other 30 `FormatMessage` strings (same terms; only the word order and
articles differ from the media text, which is not copied here).

### 5.5 Round 3: time-zone labels in the Control Panel

Decision 2026-11-29 16:37: Date/Time shows the 60 zone labels in Italian as Windows 98 does (`timedate.cpl`'s list;
source `timezone.inf` as in 5.4), keeping the Windows 98 city names (e.g. "Bombay, Calcutta, Madras, Delhi"). The
Control catalogue carries the same 60 msgids and msgstr as Setup's (`apps/control/datetime.inc` `dt_zone_names`,
`dt_zone_label`; "&" spelled "and" in the key as in Setup). The toolbar label "Su" stays (no media text).
The "Current time zone: ..." line still prints the kernel's standard/daylight zone names (`ciuki/tzdata.h`), which are
English Windows registry names.

### 5.6 Round 4 (2026-12-01, lead): names of the zone in force, High Contrast names in Accessibility

- **Current time zone.** Italian Windows 98 SE localises the standard and daylight names of every zone: `timezone.inf`
  writes `Std`/`Dlt` from its `[Strings]` (for example `W. Europe` → "ora solare Europa occ." / "ora legale Europa
  occ."; `Central Europe` → "ora solare Eur. Cen."; `Pacific` → "Pacifico (ora solare)"). The Control catalogue now
  carries the 78 standard/daylight names of `ciuki/tzdata.h` (`dt_zone_time_names` in `apps/control/datetime.inc`), and
  the "Current time zone: %s" line translates the name. 62 names are the media's terms (key `<name>` of the English
  registry name `<name> Standard Time` / `<name> Daylight Time`). 16 zones do not exist in Windows 98; their names are
  CiukiOS's, in the same style: Argentina, Azerbaigian, Bangladesh, Capo Verde, fuso cen. (Messico), Isole della Linea,
  Isole Marchesi, Myanmar, Nepal, Pakistan, Tonga, Turchia, Africa centro-occ. ("ora solare ..."), "ora universale
  coordinata" for UTC, and "UTC-02"/"UTC-11" unchanged. The terminal's `TZUTIL` keeps the English identifiers (command
  output, as in Windows).
- **High Contrast schemes.** The Accessibility page and the Accessibility Wizard listed the scheme names and colour
  descriptions in English although the Desktop catalogue translates them (`apps/desktop/l10n_shared.inc`, "Contrasto
  elevato nero", "Bianco su nero, selezione viola"): the two display sites looked the strings up in the Control
  catalogue. They now use the Desktop domain (`D_("desktop", ...)`), as Display Properties does; the stored scheme name
  stays the English identifier.
- **Power Schemes column headers.** "Alimentazione da rete elettrica" (round 1, `powercfg.cpl` dialog 100) did not fit the
  150-pixel column. In that dialog the headers are two-line static texts (52x17 dialog units, `SS_LEFT`); the Power
  Schemes tab now gives the headers two lines in every language (top-aligned, the timer rows below them).
