# Pacchetti upd12o, upd12p, upd12q sulla macchina di prova: difetti dei giochi, cause e integrazione notturna

- **Data:** 2026-11-23
- **Tipo:** correzione, integrazione, analisi hardware, decisione
- **Versione/commit:** 1.0.0-beta.1; upd12o target c385568b (immagine aa926f0b), upd12p d6bc6b50 (build 24aac5493), upd12q cda62ba2 (build su 246ff51e6)
- **Stato:** completato (l'integrazione notturna prosegue nella voce 2026-11-24-01)

## Fatti

1. **Pacchetti installati sulla macchina di prova (tutti su base upd12n 70a5bc3c, poi a catena):**
   - **upd12o** (c385568b, `.cup` da 85 MB, 191 file e 47 patch, boot 62): il lavoro integrato del 22/11 (w32fix,
     folderids, ntfswrite, hlacc3, anim3d, bigfolders, rtfm, syscolor, nestdlg, renameedit, d3dsav r1–r3, bootmap,
     hangdiag2, usbstick, descent2 r1). Smoke 4/4, `acc-desktop-cd`, `acc-indexed-ddraw-640`, `acc-d3dsav` d3d7 e
     d3d8-in-finestra PASS (d3d8 a schermo intero FAIL per l'ordine dei passi del caso, non regressione),
     `acc-disk-extend-big` PASS col caso corretto. Quake III timedemo 30,9 fps (era 26,8 su upd12n), menu 35 fps.
   - **upd12p** (d6bc6b50, boot 65): q3exit r1–r3, wormsdd r1–r2, bksp r1–r2, scinst, hlnew r1–r2, deskitems, q3keys,
     classificazione native-layout. Prova: Q3 menu PASS, timedemo PASS con uscita pulita, HL menu PASS.
   - **upd12q** (cda62ba2): le correzioni del pomeriggio (picfreeze r1–r2, scrun, hlcursor, glqual, ejectui, dosblack,
     bright, animsmooth, cxfpu, cxkeys, cxdesk, cxnoaccel, fd_guard) tranne war2intro. Prova: file nuovo sul desktop
     PASS, Backspace PASS, Quake III timedemo 30,7 fps con uscita pulita; StarCraft si installa e si gioca;
     lo slider della luminosità agisce in tempo reale; Quake III tasti ok. Quake III `q3.keys` resta "probe_unproven"
     (la sonda non prova, l'uscita avviene via Termina operazione).
2. **Difetti segnalati e cause (da rapporti di lane):**
   - **Quake III, uscita e schermo spazzatura (upd12o):** due chiusure DRM concorrenti (reap del worker e stop del
     revoke) non serializzate; regressione di q3cpu r6 (marker shadow dopo la chiusura DRI1). Il ripiego VESA
     falliva perché il servizio 3D in quarantena teneva l'aperture `e8000000`. Fix: `drm.c` serializzato, il
     servizio in quarantena con idle provato rilascia le claim (tutte le famiglie), retire Savage solo con prova
     di idle completa. La revisione di Codex ha trovato 2 P1 (reap su client già liberato, OPEN non serializzato con
     il teardown), corretti in r3.
   - **Quake III, tasti rimasti premuti:** la regola Alt-chord di `desk_shell_key` consumava i rilasci di
     Spazio/S/M/Tab/Esc/F4/F6 dopo qualunque scorciatoia Alt (in tutta la sessione). Il kernel era bilanciato
     (46 pressioni, 46 rilasci). Non è una regressione: vale dal 12/10. I rilasci dovuti ora arrivano al focus;
     DirectInput tiene le transizioni in caso di overflow.
   - **Half-Life, Nuovo gioco con rettangolo nero e "non risponde":** `NtContinue` di un CONTEXT solo FLOAT (ogni
     unwind SEH) caricava la FPU a zero (FCW 0000, MXCSR 0) perché `fpu_w32_import` testava `W32_CONTEXT_EXTENDED`
     (0x10020), il cui bit i386 è sempre vero: ogni eccezione smascherata e `c000008f` alla prima operazione inexact.
     Latente da f5-03/f5-05, esposto da w32crash (già in upd12n). Fix più difesa del kernel, e dopo la
     revisione (cxfpu) il FXSAVE ha precedenza su FloatSave e un FCW zero non scarta più lo stato scelto. Il
     ripiego su `3dfxgl.dll` (glide2x assente) veniva da un lease USER32 rifiutato per finestra non in primo piano;
     3dfxgl è ora un valore di registro del profilo.
   - **Half-Life con il CD (upd12q):** il controllo CD passa (il launcher carica `hw.dll`). Fallisce
     `GL_Init` di hw.dll: `wglGetProcAddress("glBindTextureEXT")` restituiva NULL su un contesto Mesa perché la
     tabella aveva solo gli export di `extensions.json` e i 497 nomi di WineD3D; hw.dll chiamava `Sys_Error` e il
     launcher mostrava la stringa 428 ("modalità OpenGL non supportata"). Il contesto non veniva cancellato, da cui
     i report con 0 fotogrammi. Fix (fx-hlcd2): `wglGetProcAddress` copre tutto il glapi statico di Mesa (1292
     nomi, 50 alias di export di opengl32). Unito nell'integrazione; nel pacchetto upd12r.
   - **Half-Life, cursore assente nel menu:** il desktop sopprimeva `CURSOR_MOVE` fidandosi del tracker del kernel,
     che sulla macchina di prova non muove mai (da fx-gamecursor, 20/11): puntatore fermo in 639,479. Corretto.
   - **Worms (upd12o):** la classificazione D3D all'avvio instradava a Wine ogni modulo con costanti `IID_IDirect3D`
     (DirectX2D.dll di Worms le ha senza usarle) e andava in `c000008f` (stessa FPU). Ora decide la
     `QueryInterface(IID_IDirect3D*)` come in Windows; revisione: clipper tra dispositivi, identità COM e replay
     fallito corretti.
   - **Worms (upd12q), intro fuori schermo, click senza effetto, blocco (fx-wormsplay):** DirectX2D prende il livello
     esclusivo sulla finestra WAGame (popup 1024x768) e imposta 640x480x8; il nostro DirectDraw non ridimensionava
     la finestra (Windows e Wine sì), quindi le finestre di dialogo MFC si centravano sul vecchio owner (intro a
     -80,-77, menu a -5,-3). Sotto lease `SPI_GETWORKAREA` escludeva ancora la barra da 24 px. La schermata successiva
     non veniva mai mostrata (il ciclo modale MFC mostra il dialogo solo con coda vuota); la causa radice non è
     accertata dal log ed è stata strumentata (`[user32] dialog-hidden`); ~350 round trip al secondo verso w32srv
     da fx-xprocwin 06ba8e1b2. Il blocco: Alt+F4 invia SC_CLOSE al frame disabilitato e il nostro DefWindowProc
     inviava comunque WM_CLOSE (Windows e Wine lo ignorano), MFC distruggeva il frame e wa.exe lo richiamava; il
     dialogo di crash si apriva come avviso in secondo piano sotto il T17 a schermo intero del programma. Corretti
     (unito nella notte). Worms con CD: assente nel test di upd12p.
   - **StarCraft, installatore:** `exp1:Error 2 file not found` alla scelta cartella: la shell32 Wine espandeva
     `%USERPROFILE%\Desktop` come `C:\Users\<utente>\Desktop` inesistente e `SHGetDesktopFolder` dava
     `E_UNEXPECTED`; patch Wine 0049, riparazione di Shell Folders al logon, record `[win32] file-fail`.
   - **StarCraft, CD mancante:** `GetVolumeInformation` dava `FILE_UNICODE_ON_DISK` anche ai CD; il controllo di
     Storm (`(flags&4) ^ cluster liberi ^ byte/settore ^ nome fs ^ tipo drive`, atteso 0x1f00 o 0x805) dava 0x1f04
     e finiva in "Errore in un file dati". Un CD ora risponde solo `FILE_READ_ONLY_VOLUME` come Wine 10.0; stessa
     classe per DOS INT 21h 71A0h (BX 4002h) e seriale 9x ISO 9660. I `GetFileInformationByHandle error=6` erano
     `GetFileType(NULL)` del runtime C, risposta corretta. Una copia corrotta di un file d'installazione sembrava un
     difetto di lettura CD: il disco era uscito dal lettore (cassetto aperto) e scp aveva riempito col buffer
     stantio; nessun difetto di lettura (fx-cdread).
   - **Backspace negli installatori:** `apps/desktop/input.c` (fx-layouts, 29/10) sostituiva con 0 i caratteri di
     controllo, quindi `WM_DEADCHAR 0` invece di `WM_CHAR 8`. Stessa classe: Esc e tastierino senza testo, Ctrl+lettera
     digitava la lettera, buffer del testo mai liberato (errore 1816), accoppiamento solo per hwnd+time. Ora
     TranslateMessage compone il carattere dal tasto, come Windows.
   - **Nuovo file sul desktop, rinomina sulla voce sbagliata:** `desktop_icon_sort` spostava `active` solo con
     Auto Arrange: editor e focus seguono ora il nome. La voce condivisa dell'installatore bundled non si
     elimina: un utente standard la nasconde dal proprio desktop, un amministratore la elimina.
   - **Cartella Pictures e grafica bloccata (upd12o/p/q):** il desktop chiudeva il descrittore della superficie e il
     present falliva con `errno=9` (`present failed`), poi `display=refused` per sempre mentre kernel e SSH
     restavano vivi. In upd12q la causa vera degli stalli (fx-picfreeze r3) è il frame di recupero rifatto sul motore
     (`restore_cpu_frame` mai impostato) e i rifiuti di ammissione ritentati all'infinito; l'`errno 9` era stantio
     (kernel che rifiuta senza impostarlo). Ora il watchdog non resetta su `EBUSY`, le chiusure hanno un guard di fd
     e un record kernel `desc-release`; le acceptance falliscono su `present failed`, `display-watchdog` e
     `display=refused`. Chi chiuda il descrittore resta non identificato nelle fasi r1–r2.
   - **Schermo nero a schermo intero DOS (Quake DOS) e pannello spento:** il pannello restava scuro anche dopo
     la chiusura del gioco e dopo un riavvio a caldo (si riaccendeva solo con lo spegnimento completo). Il registro
     che l'ha spento non è identificato e non è attribuibile a un commit tra upd12n e upd12p; il vuoto del codice è del
     7/11: SR31 (bit 4, abilitazione pannello piatto), SR0D e le dimensioni pannello non erano salvati né ripristinati
     e nessuno riaccendeva il pannello. Fix: `ciuki_panel_savage_power()` (come `SavageDPMS` di X.Org e
     `savagefb_blank`), riaccensione al boot, al grant, al ritorno dal DOS, guardia estesa a SR0D, SR31, SR39,
     SR61, SR66, SR69, SR6E, record `[dosvm] fullscreen_scanout`.
   - **Slider della luminosità:** il comando `\CMOS` (funzione 2, comandi 4/5) cambia solo la copia NVRAM del
     firmware (CMOS 6Ch); il livello vivo del pannello è il registro EC 31h. Il DSDT del T23 non ha
     `_BCL/_BCM/_BQC/HBRV`. fx-brightset aveva copiato il modo UCMS_STEP di Linux 6.12 che per questo modello non
     viene mai registrato. Ora la sequenza è quella di ibm-acpi 2.6.16 / thinkpad-acpi modo 3: `\CMOS` più
     scrittura del registro 31h a ogni passo, con selezione `ucms+ec` solo se EC e NVRAM concordano. Verificato
     dal proprietario: l'effetto è immediato.
   - **Intro di Warcraft II a circa 1 fps:** non è un difetto: la demo shareware 1.20 ha come intro un video Smacker
     da 1326 fotogrammi a 12 fps in cui 1293 fotogrammi non cambiano e 33 portano un'immagine (23 cambi in 110 s,
     "slide show version of the Intro movie" nel README). Sul modello T23 il player mantiene i 12 fps d'autore;
     nessuna modifica di runtime.
   - **Graphics Demo, desktop e puntatore bloccati:** passando dal TinyGL al percorso Mesa della Savage, la claim 3D
     restava parcheggiata per tutta la durata (controlli ogni fotogramma sotto `SAVAGE3D_MESA_HOLD_US`, swap senza
     copia), il kernel rifiutava ogni percorso del desktop (present CPU, puntatore hardware, `CACHE_EPOCH`) e il
     desktop trasformava ogni `EBUSY` in un frame di recupero a schermo intero (15 schermi ogni 2 s,
     `pointer_retries=616`). Latente da fx-gldemo/glwindow; il watchdog di picfreeze lo ha reso permanente.
     Fix: `render3d_claim_parked()`, `grant_present` che attende il job fino a 20 ms, frame CPU quando l'OFFSCREEN
     dà `EBUSY`. Unito nella notte dopo la risoluzione del conflitto con picfreeze r3 (un solo percorso di frame CPU).
   - **Alt+Tab da Quake III, quadrato grigio:** nessun codice minimizzava la finestra del gioco (800x600
     `WS_POPUP`) dopo la revoca del lease; il desktop componeva la superficie mai dipinta. Fix (fx-alttab):
     `desk_v3_lease_minimize/restore`, anche per tasto Windows e Ctrl+Esc, bit `DESK_V3_LEASE_KEEP_WINDOW`
     (DDSCL_NOWINDOWCHANGES). Unito nella notte insieme a fx-wormsplay (finestra esclusiva dimensionata al modo).
   - **Trascinamento finestre a scatti:** stalli del present con EBADF, stessa causa di picfreeze r3 (sopra).
   - **Notifica "Graphics/2D acceleration":** non deve più comparire; il fatto resta come record nel log
     (cxnoaccel, unito).
3. **Misure:** Quake III timedemo 26,8 fps (upd12n), 30,9 (upd12o), 30,7 (upd12q); menu 35 fps. HL: 26 s di
   filmati d'apertura (solo Esc li salta, come su Windows), 6,2 s di attesa del servizio registro (corretti a
   7 s dalla finestra al menu). StarCraft: present `path=convert` a 8 bpp medio 8,5 ms, massimo 52 ms (lane fx-scperf).
4. **Integrazione notturna (22:40–23:05):** uniti nel ramo di integrazione redsd r2, descent2, w32gate (solo
   documenti), cdx, mmfm, xf5, betacases, xf6 (libzip in Files), uismall, wormsplay, mail r1–r4, cxnlclass; già in
   giornata q3exit, wormsdd, bksp, hlnew, q3keys, scinst, deskitems, scrun, ejectui, hlcursor, glqual, picfreeze r1–r3,
   dosblack, bright, animsmooth, cxfpu, cxkeys, cxdesk, cxnoaccel, war2intro, cxrows. Conflitti risolti nelle
   worktree (gldemo2 con picfreeze r3, alttab con wormsplay, d3dsav r12 con xprocwin r6); classificazione
   native-layout: 26 non classificati e 4 obsoleti in attesa del passaggio finale prima di upd12r.
5. **Beta, avanzamento:** nuovi lavori lanciati (inventario): XF-5 (RegLoadKey/SaveKey/ReplaceKey), XF-6 (ZIP), CD-3/8/9,
   MM-3/MM-7/FM-30, descent2 (blocco all'uscita MPU-401: ACK dopo il reset che esce dalla modalità UART, regola
   confermata dal manuale Roland), posta (CRAM-MD5, IMAP IDLE, HTML via NetSurf senza JS, SPA), caso
   `acc-uninstall-bundled` e Win16 su immagine canonica. Lane Codex: w32gate (31 unità del gate Wine), xf6, cdx,
   mmfm, uismall, poi revisioni di display, hardware, giochi.

## Decisioni

- **Proprietario:** nessun rollback di upd12o: resta installato sulla macchina di prova e tutti i difetti si
  correggono in un unico pacchetto, provato giocando davvero sulla macchina di prova (via SSH) prima della consegna.
  Lezione registrata: per i pacchetti con modifiche a driver e giochi servono prove su hardware (Q3 timedemo e
  uscita, HL Nuovo gioco, Worms in partita), non solo QEMU e suite host.
- **Proprietario:** le prove con CD si fanno un disco alla volta e il proprietario viene avvisato prima di ogni prova.
- **Proprietario:** la notifica "Graphics/2D acceleration" non va più mostrata.
- **Proprietario:** correzioni in un solo pacchetto (upd12p); la build con la sola correzione q3exit è servita come
  controllo anticipato, senza installazione.
- gpt-6.2-sol rifiutato dal server per l'account ChatGPT (`model_not_found`, codex-cli 0.159.3): Codex resta su
  `gpt-6.1-sol`.
- Dopo il carico dell'host (14 lane) il numero massimo di job Codex è stato ridotto, poi riportato a 7.
- Stato DEVICENOTRESET per `Reset` in finestra su Direct3D confermato (come Windows).

## Verifica

Macchina di prova: upd12o boot 62, upd12p boot 65, upd12q boot 70 (cda62ba2); i giochi (Q3, HL, Worms) sono stati
provati con il self-test e dal proprietario. Misure: sezione Fatti. QEMU: smoke 4/4 su ogni build
consegnata; `f4-media` su aa926f0b: `safe-remove-usb` PASS, `ntfs-compressed-qemu-t23` legge il file giusto (120000 B,
SHA coerente con mkntfs) ma il caso NTFS è obsoleto: presuppone un volume in sola lettura mentre NTFS è montato in
lettura/scrittura dal 6/11 (aggiornamento del caso in lavorazione). `war2-ems` DOS in timeout: banco host (il tempo
guest non avanza nei burst VGA), non il prodotto. Host: hostfull6 su aa926f0b, rossi corretti nelle lane redsc e
redsd; i rimasti sono d'ambiente o in lavorazione. Non provati sull'hardware: gli ultimi merge della sera (gldemo2,
alttab, hlcd2, wormsplay, picfreeze r3, scperf); la riaccensione del pannello dopo schermo intero DOS; il controllo CD di HL con il disco originale e l'avvio con la nuova tabella
WGL.

## Riferimenti

`docs/validation/fx-q3exit.md`, `fx-q3keys.md`, `fx-hlnew.md`, `fx-wormsdd.md`, `fx-wormsplay.md`, `fx-bksp.md`,
`fx-scinst.md`, `fx-scrun.md`, `fx-hlcd2.md`, `fx-glqual.md`, `fx-dosblack.md`, `fx-war2intro.md`,
`docs/design/power-display.md` ("ThinkPad panel level: \CMOS plus EC register 31h"), `docs/design/mesa-drm-port.md`
("fx-q3exit amendment", "fx-gldemo2 amendment"); fonti: Wine 10.0 `signal_i386.c`, Linux 6.12 `thinkpad_acpi.c`,
`ibm_acpi.c` 2.6.16, X.Org `savage_driver.c` (`SavageDPMS`), Microsoft Learn (SetCooperativeLevel, tastiera).
