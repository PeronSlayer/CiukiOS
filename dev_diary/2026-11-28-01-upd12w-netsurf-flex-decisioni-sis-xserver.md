# Aggiornamento upd12w, causa del crash di NetSurf (flex 2.7.9), decisioni su SiS 315 e sul server X, difetti DOS e Files segnalati

- **Data:** 2026-11-28
- **Tipo:** decisione, integrazione, correzione, aggiornamento della macchina di prova
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`, build 4a6ad47c8 (immagine B11 70fecba3), installata come
  upd12w (identità 0958a863, avvio 90); linea successiva `wt/staging` 206c64fd4
- **Stato:** in corso
- **Completa:** [2026-11-27-01](2026-11-27-01-decisioni-vcache-point-and-print-upd12u-upd12v.md)

## Decisioni

- **Proprietario, SiS 315:** la grammatica dei comandi 3D del SiS 315 si ricava dal driver Windows di SiS
  (`sisgl.dll`), per interoperabilità, perché il chip non ha un driver Mesa completo da portare. Il lead applica lo
  stesso metodo all'Intel i740 (driver Intel PV4.0) e al Trident Blade/CyberBlade XP (ICD Trident).
- **Proprietario, server X:** il driver 2D xddx resta sul server X.Org 1.7.7. Il protocollo DRI2 versione 4 non viene
  introdotto.
- **Lead, interrupt condivisi (fx-irqchain):** il rilevatore di linee bloccate copia `note_interrupt` di Linux 6.12
  (`kernel/irq/spurious.c`):
  - finestra di 100.000 interrupt;
  - conteggio ripartito dopo 100 ms di pausa;
  - disattivazione sopra 99.900 non gestiti;
  - poi polling della linea ogni 100 ms, così i dispositivi su quella linea continuano a funzionare.
  Il record `[irq] quarantined mode=poll` significa "linea disattivata, dispositivi in polling".
- **Lead, errori di disco:**
  - Un volume FAT resta scrivibile dopo un errore di I/O, come in Windows 98 (fx-dosclose).
  - I settori di metadati persi restano in cache fino allo smontaggio, al massimo 128.
  - Gli errori ATA/SATA sono trattati per singola richiesta, come in libata di Linux 6.12 (fx-ataerr): un settore
    illeggibile fa fallire solo la sua richiesta, il canale resta utilizzabile, e i reset e la riduzione di velocità
    seguono `ata_eh_speed_down`.
- **Lead, AGP:** il valore predefinito `agp=auto` vale per famiglia di chip. L'i740 parte con AGP attivo; il modo
  (2x con SBA dove bridge e scheda concordano) e il budget delle texture seguono il driver Intel (`vgartd.vxd`,
  `gfxdd32.dll`). Il Savage resta invariato (AGP spento per impostazione predefinita).
- **Lead, Trident Blade/XP:**
  - i limiti di setup, la polarità della scrittura Z e il codice dei poligoni seguono l'ICD Trident, anche per l'i1;
  - i modelli DSTN (8420, 8520) e Ai1 (8600, 8620) restano sulla grammatica Blade, come in X.Org.

## Correzioni

- **Toolchain:**
  - Le versioni fissate degli strumenti sono state riqualificate dopo l'aggiornamento dell'host (6232fc181): clang/lld/llvm
    23.1.5, wrc 11.22, gcc r501, coreutils.
  - Il ritorno temporaneo a clang 23.1.4 (a99698702) è stato annullato (f2d3e2fd0).
- **NetSurf:** il crash all'avvio non dipendeva dal compilatore. Con flex 2.7.9, il lexer dei filtri di libnslog
  liberava due volte lo stesso buffer: `nslog_filter_from_text` rendeva corrente un buffer che `filter__scan_string`
  aveva già reso corrente. La patch NetSurf 0070 corregge il punto (fx-nsheap, 69106bef7).
- **Prove in modalità test:** un avvio di prova che apre un volume in scrittura avvia anche il writer di storage in
  background (fx-quiesce2, 61d2d9bd7). In questo modo i casi di download dell'accettazione trovano il record di
  drenaggio.

## Integrazione

- **Integrazione `wt/beta-img53L`:**
  - fx-w32wake;
  - fx-irqchain round 1 (037a7a782);
  - fx-pollherd (65ee654b8, round 2);
  - fx-deskfocus round 2;
  - fx-nsheap;
  - fx-quiesce2;
  - classi del layout nativo e schema dei log (4a6ad47c8).
- **Linea `wt/staging` (prossimo pacchetto):**
  - fx-dosclose round 1–3;
  - fx-deskfocus round 3;
  - fx-irqchain round 2–3;
  - fx-ataerr round 1–2;
  - fx-nvvieux round 11–12;
  - fx-integfix10 (704724430): suite host di nuovo verdi sull'integrazione, 33 cause trovate.

## Prove

- **Accettazione dell'immagine B11** (build 4a6ad47c8):
  - `acc-t23`: 62 superati, 5 falliti, 17 saltati. I falliti sono quattro giochi DOS già noti (Shadow Warrior, Raptor,
    Hocus Pocus, Blake Stone); `install-duke3d` è passato alla ripetizione.
  - `acc-installers`: 47 superati, 1 fallito (già noto).
  - Le sonde `registry` di fx-irqchain sono superate sui tre profili.
- **upd12w:** installato sulla macchina di prova; dopo il riavvio l'identità installata è 0958a863, all'avvio 90.

## Difetti segnalati su upd12w

- **Duke Nukem 3D in una cartella profonda di Documenti:**
  - sintomi: errore DOS/4GW 1007 con il nome del programma troncato (`DUKE3H`);
  - causa: la chiamata LFN 7160h rifiuta i percorsi lunghi (errore -36), e il percorso di EXEC e il nome del programma
    nell'ambiente vengono troncati;
  - lavoro: lane fx-doslongpath, audit della classe con i limiti di Windows 98 (260 caratteri per le chiamate LFN,
    67 byte per la directory corrente, 128 byte per il percorso di EXEC).
  - Correzione nella linea `wt/staging` (a95df033d), con quattro cause:
    - 7160h CL=01h limitava il percorso corto a 67 byte e rispondeva con l'errore 87;
    - il `$P` di FreeCOM superava un buffer di 66 byte;
    - `ENV_KEEPFREE` del kernel FreeDOS era scritto in decimale (83) invece che 0x83 come upstream;
    - il terminatore di truename finiva un byte oltre il buffer di 128 byte.

    Ora tutte le chiamate 71xxh accettano fino a 260 caratteri e oltre il limite rispondono con l'errore 3. Le patch
    sono la 0002 del kernel e la 0003 di FreeCOM. La directory corrente lunga per sessione, come quella che IFSMgr
    tiene in Windows 98, è il lavoro del round 2.
  - Lo stesso gioco in un percorso corto parte; l'uscita successiva per `DUKE3D.GRP` non trovato è corretta, perché il
    file non è presente nella cartella del gioco. L'apertura di `DUKE3D.ETX` seguita dalla chiusura dell'handle FFFFh
    è il comportamento di DOS/4GW, e CiukiDOS risponde con l'errore 6 come MS-DOS.
- **Estrazione di uno ZIP grande da Files:**
  - sintomi: chiudendo la finestra non resta alcuna indicazione di avanzamento; dopo l'estrazione Files resta occupato
    in migliaia di richieste al desktop;
  - lavoro: lane fx-extractprogress, finestra di avanzamento con Annulla per ogni operazione lunga, come
    SHFileOperation/IProgressDialog.
- **Taglia/Incolla di cartelle rifiutato come "in uso":**
  - sintomi: il rifiuto colpisce le cartelle dell'utente, mentre una cartella nuova si sposta e si rinomina
    normalmente dalla shell remota; il registro del job di Files non riporta il codice d'errore;
  - altro difetto trovato nella stessa prova: il comando `REN` della shell remota mette il nuovo nome nella cartella
    corrente invece che accanto alla sorgente;
  - lavoro: lane fx-inuse, con la ricerca di chi tiene le cartelle (handle e directory correnti dopo la fine di un
    processo o di una VM DOS, pin del namespace).
- **Duke Nukem 3D completo, test audio del Setup:**
  - sintomo: DOS/4GW si ferma con l'errore 2002 "transfer stack overflow on interrupt 0Fh";
  - causa: la sessione DOS ha consegnato di nuovo l'IRQ 7 della Sound Blaster emulata prima dell'EOI del gestore
    precedente, fino a 23 livelli annidati;
  - lavoro: lane fx-dukeirq, che porta il PIC virtuale alla semantica dell'8259A e di VPICD di Windows 98 per ogni
    IRQ virtuale;
  - configurazione: in `DUKE3D.CFG` l'IRQ della Sound Blaster passa da 5 a 7, come la scheda emulata
    (`BLASTER=A220 I7 D1 H5 T6`).
