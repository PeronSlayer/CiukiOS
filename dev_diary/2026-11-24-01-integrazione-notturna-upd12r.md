# Integrazione notturna verso la beta, upd12r sulla macchina di prova e cause trovate

- **Data:** 2026-11-24
- **Tipo:** integrazione, correzione, prova QEMU, analisi hardware, decisione
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`, upd12r target 8335db5f (build 710c8242e) su base upd12q cda62ba2
- **Stato:** in corso (pacchetto unico upd12s in preparazione)

## Fatti

1. **Integrazione della notte.** Uniti nel ramo di integrazione, ciascuno con controllo delle righe perse, oracolo
   ABI, riferimento API e suite mirate: redsd, descent2, w32gate, cdx, mmfm, xf5, betacases, xf6, uismall,
   wormsplay, mail r1–r4, cxnlclass, alttab r1–r2, cxcderr, cxrevcd, cxrevsr08, cxrtw32dos, cxrtstnw r2–r3,
   cxmmgaps, gldemo2 r1–r2, xprocwin r2–r7, cxrevdisp, accmisc, accdos r1–r2, d3dsav r13–r14, instacc r1,
   cxf4ntfs, cxsmb, scperf r1, dplaylan r1–r3 con la ri-registrazione del set Wine (winerec), hungdump,
   cxaccfix2, cxaccrun, redssys, redsui, redsw32, deskspin, cxnlclass2. Conflitti risolti nelle worktree delle
   lane (gldemo2 con picfreeze, alttab con wormsplay, xprocwin, d3dsav, cxrtstnw); l'inventario aveva righe
   W32-2…5 e XF-1…6 duplicate da merge precedenti, consolidate.
2. **Cause trovate e corrette.**
   - Collaudo DOS su QEMU senza snapshot audio: la riduzione dei record del 22/11 (D2) valeva anche per la linea
     seriale; ora vale solo per boot log, log di rete e black box (`klog_wire`). doom, quake, wolf3d, rott e
     acc-dos-games passano.
   - Notepad16 terminato al primo lampeggio del cursore: il WM_TIMER con TIMERPROC nativo veniva riconvertito in
     un relay verso lo stub W16NAT; ora lo stub torna alla sua procedura (come Wine `WINPROC_AllocProc16`).
   - DirectPlay: la fixture LAN usava `DirectPlayCreate(NULL)` (rifiutato da Windows e Wine); il dplayx di
     Wine 10.0 non implementava il lato host del join DirectPlay 4. Patch Wine 0050 (join), 0051 (DELETEPLAYER),
     0052 (traffico di gruppo), 0053 (KEEPALIVE, migrazione host, SESSIONLOST); set upper ri-registrato con due
     build identiche (dplayx e2497e08, dpwsockx 1acc4a10; H0/H1 31/31; 44 unità di conformità invariate).
   - Gate Wine stretto: il SIGSYS segnalato dalle lane Codex veniva dalla loro sandbox; eseguito dal lead sul
     ramo integrato: 31/31 unità, 224.887 test, 79 fallimenti grezzi tutti nelle esclusioni registrate.
   - Avvio Win32 lento nel collaudo (acc-desktop-cd 3 volte su 4): al primo logon la creazione di circa 70
     collegamenti del menu Start avviava 22 scansioni consecutive, ognuna costosa nel kernel (mappatura delle viste
     native quadratica, maiuscole Unicode in tabella anche per l'ASCII). Ora una scansione per raffica, in attesa
     durante la creazione e durante l'avvio di un programma; viste sigillate O(1). Sulla macchina di prova la
     scansione dura 4,5 s per 100 voci; su QEMU (icount, ospite a 0,47× sotto carico) 46 s.
   - StarCraft: frame 8 bpp convertiti pixel per pixel con una tabella identità e copia del kernel sotto il lock
     DirectDraw; ora copia diretta per rettangoli, lock libero, attesa di pacing rimossa dal FRAME, PeekMessage a
     coda vuota leggero. Sulla macchina di prova: present medio da 8,5 a 2,7 ms, massimo da 52 a 19 ms.
   - Graphics Demo: la claim 3D parcheggiata rifiutava ogni present del desktop; ora il present CPU la prende in
     prestito e il desktop disegna con la CPU quando il motore è occupato.
   - Warcraft II, cursore a scatti: il gioco usa VBE 101h a banchi; la copia verso il pannello girava nel worker
     del display, che la VM (82 % della CPU, ~9.700 INT 21h 2Ch al secondo) lasciava partire solo ogni ~100 ms
     (19 aggiornamenti al secondo). Ora il worker ha un turno limitato ogni 10 ms; record `vm_perf_mouse`.
   - Quake III, tasti e uscita nella prova automatica: il desktop ripristinava come iconica una finestra nascosta
     dal programma (la console di Q3) su una richiesta di attivazione; ora una finestra nascosta non si attiva mai
     (Wine `can_activate_window`).
   - Installer: iexpress (copia dal CD con attributo di sola lettura, pulizia come DelNode), nsis3 (il runner
     leggeva gli hive dal percorso precedente a sec-k06), progman (percorso Temp del caso).
3. **Diagnostica nuova.** Rilevatore di task bloccati sul modello Linux `hung_task` con dump dello stato dei task
   (Alt+SysRq+T/W, `ciuki-ps --wait` via SSH, chiamata 99 op 17); i record di panic portano contesto e stack del
   kernel; i timeout del collaudo sono misurati in tempo dell'ospite, con dump al timeout.
4. **upd12r sulla macchina di prova** (boot 73, 08:45). Prove automatiche: file nuovo, Backspace, Quake III
   timedemo 30,5 fps (minimo 30,2) PASS. Prove a mano del proprietario senza CD: tutte positive. Con i CD:
   - Half-Life arriva in gioco (prima mappa, 97 s), poi panic del kernel "sync: blocking operation outside
     thread context". Causa dimostrata sul binario: fx-cxrevdisp (correzione da revisione della notte) aveva
     spostato la risposta di ammissione 3D in sezioni a interrupt disattivati, dove Savage e Unichrome prendono il
     kmutex di fbdev; riprodotta su host e corretta (fx-hlpanic).
   - Worms: intro centrata ma con sfarfallio, click in ritardo, dopo Quick Play schermo nero con `wa.exe` al 95 %
     della CPU mentre il generatore del terreno `landgen.exe` era già terminato; in analisi (fx-wormsmatch).
   - StarCraft: leggermente più fluido, non ancora come un gioco normale (vedi sopra; il mouse dei giochi a schermo
     intero senza DirectInput passa ancora dal desktop: fx-scperf round 3).
5. **Collaudo QEMU della notte.** lan-t23 eseguito per la prima volta: i tre casi IPX passano; i casi DirectPlay
   attendono le fixture rigenerate nell'immagine. f4-media NTFS: i casi presupponevano NTFS in sola lettura (aggiornati
   al contratto di scrittura). acc-t23 parziale e rilanci mirati: desktop-cd, DOS, win16-install, netsurf-site-2,
   installer iexpress e nsis3 PASS.

## Decisioni

- **Proprietario:** nessun pacchetto intermedio; un unico upd12s con le correzioni di Half-Life, Worms, StarCraft,
  Warcraft II, Quake III e la scelta delle icone del desktop.
- **Proprietario:** sul desktop la cartella dell'installatore di Quake III non deve comparire (rimossa dal desktop
  condiviso della macchina di prova); le icone di sistema si scelgono una a una come in Windows XP (Proprietà
  schermo, "Icone del desktop"; `HideDesktopIcons` per utente; "Mostra icone del desktop" nel menu del desktop).
- **Proprietario:** il carico privato di gioco prolungato perso il 15/11 va ricreato (fatto, solo nella cartella
  privata; il gate ora attende il run di riferimento su QEMU).
- Restart journal (WININIT/RunOnce in una sessione protetta): implementati secondo il contratto di sicurezza, ma
  tre revisioni di conformità hanno trovato difetti; restano fuori dai pacchetti finché una revisione non è pulita.
  Il caso `acc-installer-restart` resta un fallimento noto.
- DirectPlay: rimozione automatica dei giocatori persi solo nelle sessioni KEEPALIVE, come Windows; alla partenza
  dell'host senza MIGRATEHOST la sessione termina (DPSYS_SESSIONLOST, DirectX 6 e successivi).
- Le lane Codex non possono eseguire LeakSanitizer né l'adattatore H1 i386 nella loro sandbox: li riesegue il lead.
- Le esecuzioni complete delle suite host usano al più 3 moduli in parallelo: con 6 si sono avute collisioni di
  fixture e lock scambiate per difetti.

## Verifica

Host: suite mirate verdi a ogni unione; corsa completa sul ramo integrato con i rossi corretti nelle lane redsui,
redssys, redsw32; classificazione native-layout a 0 righe non classificate prima della build di upd12r. QEMU
sull'immagine di upd12r: smoke 4/4, acc-desktop-cd due volte, acc-dos-doom. Macchina di prova: vedi Fatti 4. Non
ancora provati sull'hardware: le correzioni di Half-Life (panic), Warcraft II, Quake III (console), StarCraft round 2.

## Riferimenti

`docs/validation/fx-accdos.md`, `fx-accmisc.md`, `fx-dplaylan.md`, `fx-winerec.md`, `fx-w32gate.md`,
`fx-deskspin.md`, `fx-hungdump.md`, `fx-scperf.md`, `fx-gldemo2.md`, `fx-war2cur.md`, `fx-q3tab.md`,
`fx-hlpanic.md`, `fx-instacc.md`, `fx-cxdeskicons.md`, `docs/design/user-security-contract.md`,
`docs/design/directplay.md`; Wine 10.0 (`win32u/window.c`, `user.exe16/message.c`, `dplayx`), Linux
`kernel/hung_task.c`, Microsoft Learn (CreateProcess, DeleteFile, CopyFile, WM_TIMER).
