# Pacchetto upd13t: Grand Theft Auto III (SafeDisc 2 per la via NT, Direct3D 8, runtime DirectX 8.1), menu Start, selezione sul desktop, Half-Life, letture FAT concorrenti

- **Data:** 2026-12-08 – 2026-12-09
- **Tipo:** decisione, correzione, integrazione, verifica su hardware, analisi
- **Versione/commit:** 1.0.0-beta.1
  - `wt/beta-img53L`: 1d728f97b (upd13s, immagine bb885d41, installato al boot 156, identità 0ab395d0).
  - Integrazione: `wt/upd13t` 949537be1, immagine ef866115, pacchetto `upd13t.cup` (56,5 MB, identità di
    destinazione cdd49eb4). Installato al boot 159.
  - Rami di lavoro:
    - `wt/followups8`, `wt/comclean`, `wt/ddrawtop` (round 4-5);
    - `wt/redsuites3`, `wt/writeproof`, `wt/doswin`, `wt/gpuedges`, `wt/followups9`;
    - `wt/hlfps3`, `wt/deskselect`, `wt/startmenu` (round 1-2);
    - `wt/gta3` (round 1-3), `wt/safedisc` (round 1-5), `wt/fatrace`;
    - `wt/d3d89` (round 1-4), `wt/dxextras`, `wt/dsnotify`.
- **Stato:** installato; prima prova di Grand Theft Auto III con il disco originale eseguita (vedi sotto).
- **Completa:** [2026-12-08-01](2026-12-08-01-upd13s-cursore-e500-32bit-gta3.md)

## Prove sulla macchina di prova (upd13s, boot 156)

- **Grand Theft Auto III:**
  - l'installazione riesce (COM fuori processo di fx-oopcom);
  - `gta3.exe` viene rifiutato con `load check=import-thunk-alignment error=193`;
  - il menu Start mostra cartelle inattese.
- **Menu Start:** Programmi > Rockstar Games e la cima del menu mostrano solo «More... Open Folder» al posto di
  GTAIII e di Utility Sierra.
- **Desktop:** selezionando più icone il desktop si blocca: turni di 4,5 s e 5,7 s nella fase «pause».
- **Half-Life 1.0.0.5 italiano** (hl.exe del 22/11/1998, launcher WON): mediana 28 fps, p10 17, 34% dei secondi
  sopra 30 fps.

## Decisioni del proprietario

- **8 dicembre, 12:17:** la qualifica di Direct3D 8/9 viene anticipata a ora. Il piano del 20 ottobre la metteva
  dopo la beta.
- **8 dicembre, 14:55:** SafeDisc 2 è supportato. La protezione non viene aggirata, craccata né modificata:
  CiukiOS fornisce i servizi di sistema che usa. La regola N2/Q11 del contratto Win32 è aggiornata.
- **8 dicembre, 21:30:**
  - SafeDisc segue la via NT: per il titolo protetto CiukiOS risponde come Windows XP e fornisce un proprio
    servizio `\\.\Secdrv`. Non servono i byte del VMM di Windows 98 né l'anticipo di Win16.
  - È approvata una patch numerata al driver Mesa 7.11.2 Mach64.
  - DirectMusic usa una raccolta General MIDI libera inclusa nel sistema.
- **8 dicembre, 22:13:** il pacchetto upd13t contiene tutto ciò che serve a Grand Theft Auto III.
- **9 dicembre, 13:50:** il caso acc-indexed-ddraw-640 fallisce solo con 5 QEMU in parallelo. Il proprietario
  sceglie di installare subito e di cercare la causa in parallelo.
- **9 dicembre, 14:43:** ridimensionando una finestra, i suoi elementi si allargano come in Windows 98, per tutte
  le finestre.

## Correzioni

- **Grand Theft Auto III, caricatore (fx-gta3):**
  - il caricatore PE accetta la tabella di import allineata a 2 byte del wrapper SafeDisc 2.51.021, come Windows NT
    e Wine;
  - una tabella OriginalFirstThunk vuota usa l'IAT, come prescrive il contratto [F5]; la differenza da Wine 10.0
    è registrata;
  - il lettore dei driver di stampa limita il lavoro sugli import (256 moduli, 8192 simboli);
  - i segnalini di semina del menu Start stanno nelle cartelle delle impostazioni, non nel menu. Un utente
    Standard o Guest non riceve errori: il passo per macchina lo completa il primo amministratore.
- **SafeDisc 2 (fx-safedisc, round 1-5):**
  - pass-through CD MEDIA_CD_SCSI in PIO con buffer azzerato, svuotamento dei byte in eccesso come libata, START
    STOP UNIT solo per l'avvio del disco;
  - `WNASPI32.DLL` come quella di Windows 98 SE;
  - chiavi di registro CD-ROM del Configuration Manager di Windows 98 SE;
  - via NT:
    - risposta di versione XP e shim `secdrv@1` solo per `gta3.exe` con le sezioni del wrapper `stxt774` e
      `stxt371`;
    - servizio `\\.\Secdrv` in modalità utente in KERNEL32, con le risposte del driver 4.3.86 di XP;
    - `IOCTL_SCSI_PASS_THROUGH`;
  - per gli amministratori l'insieme completo dei comandi del lettore, come SPTI di XP;
  - TickCount di XP a 0x7FFE0320.
- **Direct3D 8/9 e DirectX 8.1 (fx-d3d89, fx-dxextras, fx-dsnotify):**
  - 21 DLL del runtime DirectX 8.1 da Wine 10.0 (DirectPlay 8 con `dpnhpast.dll`, DirectMusic), patch 0055 e 0056;
  - identità reale della scheda e memoria video dal kernel (`gl_adapter_query`): la SuperSavage dichiara 16 MB e
    supera la soglia di 12 MB di Grand Theft Auto III;
  - patch WineD3D W1-W11:
    - caps veritiere;
    - Flip di Direct3D 7 per copia nelle famiglie senza piano selezionato (bit ABI
      CIUKI_DRM_INFO_PRESENT_PLANE);
    - drawable alla profondità dello schermo;
    - limite di texture del Voodoo3;
  - le critical section del core allocano DebugInfo come Wine 10.0: prima ogni device WineD3D andava in errore a
    0x18 sul core reale;
  - `IVideoWindow::put_MessageDrain` in quartz per i filmati di Grand Theft Auto III;
  - patch `MACH64-0001-drawbuffer-retargets-draw-plane.patch` al driver Mesa 7.11.2 (approvata dal proprietario);
  - raccolta General MIDI `FluidR3_Ciuki.dls` (FluidR3, MIT, 21 MB);
  - livello DirectX dichiarato 4.08.01.0881: il setup di Grand Theft Auto III non chiede più DirectX 8.1;
  - DirectSound accetta fino a 100000 punti di notifica per buffer (prima 64 per processo: DirectMusic girava in
    tondo e si bloccava al rilascio).
- **Menu Start (fx-startmenu round 1-2):**
  - istantanea del menu con capienza maggiore e taglio per singola cartella;
  - cartella Start Menu dell'utente unita a quella di All Users;
  - le cartelle delle radici Start vengono lette prima di barre, Preferiti e Desktop.
- **Selezione sul desktop (fx-deskselect):**
  - i movimenti del mouse in coda vengono accorpati come WM_MOUSEMOVE di Windows;
  - la lettura dell'input si ferma dopo mezzo frame;
  - si ricaricano solo i riquadri delle icone cambiate.
  - Modello host: turno più lungo da 5.434 ms a 19,1 ms.
- **Half-Life (fx-hlfps3):**
  - GL_SGIS_multitexture sui contesti Mesa con due unità, come i driver Windows dell'epoca: il mondo è disegnato
    in una passata;
  - niente XCHG con lock nel percorso veloce GL su un processore.
- **Letture FAT concorrenti (fx-fatrace):** una creazione, rinomina o cancellazione era visibile in due
  pubblicazioni. Una lettura tra le due restituiva EILSEQ sul volume con nomi stretti (l'errore del primo accesso
  nel primo candidato upd13t), altrove il nome 8.3 al posto di quello vero. Ora un lettore vede la cartella prima o
  dopo la modifica.
- **Notte del 7-8 dicembre:**
  - fx-followups8;
  - fx-comclean (patch Wine 0054: rilascio dei riferimenti di un client COM morto);
  - fx-ddrawtop (popup della pagina topmost del gioco);
  - fx-redsuites3;
  - fx-writeproof (audit di 23 famiglie video);
  - fx-doswin (giochi DOS VBE in finestra sull'E500);
  - fx-gpuedges;
  - fx-followups9.

## Decisioni del lead

- Il probe del registro all'avvio identifica i lettori CD da IDENTIFY, senza l'INQUIRY in pass-through.
  - Bisezione con QEMU sul caso acc-indexed-ddraw-640 (il ridisegno del desktop dopo il secondo ritorno da
    DirectDraw era lento): testa con l'INQUIRY FAIL 2/2; senza la parte driver ATA/CD di SafeDisc PASS 3/3; con il
    solo INQUIRY disattivato PASS.
  - Il meccanismo è da trovare (fx-ptdesk).
  - Senza l'INQUIRY il caso passa da solo (2/2) e fallisce con 5 QEMU in parallelo (1/1).
- Gli exe «no-CD» richiesti dal proprietario non sono stati cercati: aggirano la protezione. Per Half-Life è stata
  usata la patch ufficiale WON 1.1.1.0 in versione italiana (archive.org, hash corrispondenti ai metadati), che
  toglie il controllo del CD.

## Verifiche

- **Suite host delle aree integrate su `wt/upd13t`:**
  - loader, censimento, pointprint, kernel32, kernel loader (in sequenza);
  - ATA in tutte le famiglie, WNASPI32, ntdevice, shims, sicurezza, registro;
  - audio, Direct3D/ddraw, user32, Mach64, dxredist;
  - menu Start, desktop, gruppi FAT.
  - Rossi preesistenti registrati: iconaudit test_frames, deskstall2 frame_debt.
- **Build e QEMU:** build canonica dell'immagine ef866115 con CD di Setup; smoke 4/4; primi casi 4/5 (il caso
  ddraw-640 come sopra).
- **Macchina di prova, boot 159:**
  - deploy riuscito, `[3d] probe result=qualified` sulla SuperSavage;
  - Half-Life: mediana 32 fps, p10 17, 74% dei secondi sopra 30 fps (prima 28, 16, 34%).
- **Grand Theft Auto III con il disco originale:**
  - la via NT parte come progettato: shim `version@1(xp),secdrv@1`, `drvmgt.dll` `Setup`, `\\.\Secdrv` aperto;
  - il motore `_de4acf.tmp` e il figlio di pulizia `_f51e43.tmp` partono;
  - poi la protezione mostra «È stato rilevato un debugger».
  - Entrambi i processi non trovano `C:\WINDOWS\WIN.INI`.

## Aperto

- SafeDisc round 6:
  - registrare ogni controllo anti-debug e ogni richiesta Secdrv;
  - KUSER_SHARED_DATA con la disposizione di Windows XP (gli offset 0-23 contengono oggi la struttura di
    CiukiOS);
  - `C:\WINDOWS\WIN.INI` come in Windows 98.
- fx-ptdesk: perché l'INQUIRY all'avvio rallenta il ridisegno dopo il secondo ritorno da DirectDraw, e il residuo
  sotto carico.
- fx-resize: ridimensionamento di tutte le finestre come Windows 98.
- Half-Life 1.1.1.0: prova dopo l'aggiornamento ufficiale.
- Lavori successivi:
  - fx-fatreplace: finestra di sostituzione dell'atomic-save, rinomina su due settori, riparazione dei residui
    LFN in ScanDisk;
  - menu Start round 3;
  - budget condiviso del walk degli import nei loader;
  - limiti preesistenti di 64 buffer wave e 64 voci;
  - regola di build per generare `FluidR3_Ciuki.dls`;
  - flip veri per famiglia;
  - D3D7 sul modello H1 (`stage=zformat`).
