# Preparazione della ISO della beta, CiukiOS Update e decisioni del proprietario del 14–20 dicembre

- **Data:** 2026-12-14 – 2026-12-20
- **Tipo:** decisione, integrazione, correzione, prova QEMU
- **Versione/commit:** 1.0.0-beta.1
  - Integrazione: `wt/beta-img53L` da 98bf14935 a 08f83402e.
  - Prima versione candidata: sorgente f3f4aa762, immagine 44d7c2bc, ISO ac84e9c6 (676.849.664 byte).
- **Stato:** completato. La candidata del 19 dicembre è superata dalle decisioni del proprietario dello stesso giorno;
  il seguito è in [2026-12-23-03](2026-12-23-03-decisioni-integrazioni-21-23-dicembre.md).
- **Completa:** [2026-12-14-01](2026-12-14-01-pacchetti-upd13x-upd14c-iso-25-dicembre.md)

## Installazione e Setup

- **Dischi:**
  - CiukiOS si installa e si avvia da un disco SATA (AHCI); Setup elenca ogni disco e scrive solo quello scelto
    (fx-isosata);
  - ridimensionamento e spostamento FAT girano in FATRESZ, un programma GPL-3 separato avviato dal kernel, invece che
    nel codice GNU parted collegato al sistema (fx-isoresize);
  - il disco AHCI non si perde più al primo avvio. La scadenza del chiamante fabbricava l'errore HSM e faceva fallire i
    reset; ora c'è l'hardreset di libahci Linux v6.12 (fx-ahcieh) e IDENTIFY si completa come in libahci (fx-ahciqemu).
- **Copia e verifica di Setup:**
  - la copia falliva al primo file: l'aggiornamento finale degli attributi FAT su un descrittore in sola lettura
    chiedeva un permesso di metadati. Ora è autorizzato all'operazione SYSTEM di Setup (fx-isocopy);
  - i nomi corti FAT si generano come Windows 98, che toglie i punti intermedi (`LUA-54~1.8-T`, non `LUA-5~1.8-T`).
    Setup verifica gli alias come Windows (alias valido, unico, stessa base) e passa l'alias della sorgente come
    suggerimento; la richiesta dei cluster usa LBA assoluti (fx-isoalias round 1-4);
  - al primo avvio i giochi aspettano la verifica dell'immagine DOS fino a 600 s e poi passano alla scansione del
    desktop (fx-isofix2, fx-isofix3).
- **Desktop e periferiche:**
  - il desktop resta usabile quando un driver grafico manca, rifiuta o fallisce (fx-isofallback);
  - audio, rete, tastiera e mouse comuni qualificati sui percorsi di produzione (fx-isodevices).
- **Prove QEMU:** il 16 dicembre è passata la prima installazione completa dal CD (`setup-install-default`: copia,
  primo avvio a freddo, persistenza al secondo avvio; ISO a2a4919f), poi 3/3 casi: predefinito, secondo disco,
  installazione interrotta.

## Registri dei tester

- `CIUKILOG.ZIP` viene inviato automaticamente al modulo di segnalazione di ciukios.com quando il PC è in rete
  (fx-logupload).
- La raccolta dei registri è limitata e annullabile (fx-isocollect). Prima restava ferma al 100 %: il controllo della
  privacy lavorava senza limite.
- L'autotest della ISO aspetta l'accesso alla console (600 s, `no_logon`) prima del budget di 90 s del desktop
  (fx-isoselftest3).
- La sovrascrittura di `CIUKILOG.ZIP` sulla chiavetta lo riscriveva come `CIUKIL~1.ZIP` con LFN. Corretto da
  fx-fatalias: nomi corti come Windows 98 quando un file ne sostituisce un altro.

## Pacchetto pubblico e dimensione del CD

- **fx-isopkg (round 1-19):**
  - chiusura dei sorgenti corrispondenti;
  - firma OpenPGP dei checksum;
  - input dell'edizione Giochi;
  - audit dei sorgenti del rilascio: nessuna chiave segreta e nessun archivio non ispezionato; eccezioni fissate per
    hash.
- **fx-relaudit:** l'audit legge anche i cabinet e gli archivi `ar`; i percorsi dell'host sono tolti dai binari Mesa,
  Glide e Wine (prefix-map).
- **fx-isogates:** inventario dei gate di rilascio con evidenze legate agli hash. Il 19 dicembre gli scenari di
  CiukiOS Update (`f9-update`) e il caso di `config.cfg` di Half-Life (fx-cfgloss) diventano gate QEMU obbligatori.
- **Dimensione:**
  - la build del 15 dicembre si è fermata: ISO di 380.139 settori, oltre il limite del CD-R da 80 minuti (360.000
    settori, 737 MB). La chiusura dei sorgenti aggiungeva circa 57 MB;
  - decisione del proprietario: sorgenti più snelli sul CD;
  - fx-isosize:
    - extent ISO condivisi per i componenti (2.109 file) e per le licenze;
    - riserva zero sul volume di avvio, che resta in sola lettura;
    - dizionario xz da 64 MiB;
    - toolchain Open Watcom e archivi shareware come prerequisiti fissati per hash;
  - risultato: 327.677 settori (671 MB, margine 9 %). La candidata del 19 dicembre misura 676.849.664 byte.
- **fx-isoclean:** il programma Hello è tolto; demo, gfxdemo, libc_smoke e sectest sono nascosti in `/System/tests`.

## Macchine virtuali (17 dicembre)

- **VirtualBox 7.2:**
  - il loader rifiutava tutti i modi VBE, il sistema restava in modo testo e Setup si fermava;
  - fx-vmvbe: rilettura dei modi, ripristino del modo testo VGA a ogni errore, `mode=` letto per primo.
- **VMware:**
  - la programmazione dei tempi IDE del PIIX4 veniva rifiutata e disco e CD finivano in quarantena;
  - fx-vmata: PIO invece della quarantena;
  - fx-vmdma: rilettura dei tempi solo diagnostica come in Linux `ata_piix` v6.12, miglior PIO, retrocessione da DMA a
    PIO dopo un errore;
  - fx-vmps2: reset del mouse PS/2 con i tempi di libps2 di Linux v6.12; un errore del mouse non disattiva più la
    tastiera.
- **Dopo le correzioni l'installazione si completa:**
  - VirtualBox: 2.147 file; desktop, Start, Giochi, Hearts e DOOM funzionano;
  - VMware: installazione in 6 minuti in UDMA2, DOOM a schermo intero.
- **Difetti di Setup e del primo accesso:**
  - testi, nomi ATA grezzi, spunte della copia, lettera dell'unità, scheda di rete non trovata;
  - corretti da fx-setupui, fx-setupnet (l'intestazione della richiesta dei dispositivi veniva azzerata) e
    fx-vmpolish.

## CiukiOS Update (17–18 dicembre)

Richiesta del proprietario del 17 dicembre: aggiornamenti per chi scarica la ISO, in rete e con un pacchetto dal sito.
fx-updatedist, round 1-8:

- feed firmato su `ciukios.com/updates/beta` e pacchetti da ogni rilascio pubblico;
- programma «CiukiOS Update» e aggiornamenti automatici sul modello di Windows Me; doppio clic su un `.cup`; comandi
  in SSH;
- installazione riservata agli amministratori:
  - nessun «esegui come amministratore»: si accede come amministratore;
  - gli utenti standard scaricano nella cache condivisa, come in Windows Me;
- feed valido 90 giorni; il feed si firma di nuovo nella procedura di rilascio;
- HTTP accettato, perché la firma protegge il contenuto;
- pavimento anti-rollback per canale ed elenco dei feed accettati con controllo per riga;
- reset da amministratore; scrittura atomica di `FEED.TXT` e `FEED.SIG`;
- cartella degli aggiornamenti segreta su entrambi i layout del disco.

Con fx-f9update:

- la libc converte i percorsi `X:\` (emendamento del contratto del sottoinsieme POSIX);
- Posta sostituisce con `_` i caratteri vietati da Windows nei nomi degli allegati ricevuti, come Outlook Express.

## Aree aggiunte alla ISO il 19–20 dicembre

Dopo le decisioni del proprietario del 19 dicembre (sotto):

- **Radeon (fx-gpuradeon):**
  - R100-R4xx con gestione energetica ferma al profilo predefinito;
  - IGP RS100-RS300 con la prova della memoria rubata via E820 e `ati-agp`.
- **NVIDIA (fx-gpunv), NV04-NV4x:**
  - minor render su nv2d;
  - ritmo del vblank e del page flip;
  - UMA di nForce e IGP con la regola condivisa della memoria rubata;
  - standby e ripresa NV30/NV40.
- **Direct3D:**
  - fx-drmrender: client render DRM accanto al titolare del lease, come i render node di Linux v6.1
    (`DRM_RENDER_ALLOW`). La schermata delle capacità ora esiste su ogni famiglia a buffer object; prima la sonda HAL
    di WineD3D veniva rifiutata su tutte;
  - fx-d3dbeta: vertex shader su G400/R200, Alt+Tab e cambio di modo su ogni confine, una sola sonda delle capacità per
    processo e generazione.
- **NDIS (fx-ndisfin):** miniport NDIS 5 con il pacchetto dei driver, Card Services completi, ID delle PC Card di
  Windows 98.
- **Win16 (fx-win16beta):**
  - programmi Win16 in gruppi propri, NE 2000h;
  - OLE1, COMM e driver installabili;
  - TOOLHELP;
  - FormatMessage da Wine;
  - SHELL.400 e SHELL.401.
- **NTFS:**
  - fx-ntfsbeta: cancellazione, rinomina ed etichette su volumi reali; Files mostra il motivo dei montaggi in sola
    lettura;
  - fx-ntfslog: replay di `$LogFile` portato da Linux v6.12 `fs/ntfs3` (`fslog.c`), eseguito prima del montaggio in
    scrittura; i volumi ibernati restano in sola lettura come in ntfs3;
  - fx-ntfsreparse: giunzioni e collegamenti simbolici seguiti come Windows, con un limite di 40 passi (ELOOP).
- **Build:** dopo la fusione di NDIS la build canonica si è fermata tre volte; tutte e tre le cause sono corrette:
  - ordine di link di kernel32: ora topologico, la definizione precede gli esterni deboli di MinGW;
  - `scan.c` mancante nel Pannello di controllo;
  - hook NDIS deboli non dichiarati facoltativi nel controllo dell'SDK.

## Candidata del 19 dicembre

- Sorgente f3f4aa762: immagine 44d7c2bc, ISO ac84e9c6, che entra nel CD.
  - Avvio di prova 4/4, edizione Giochi ee27e249.
  - Prova a vuoto del rilascio superata, audit compresi.
- **Gate passati:** `acc-d3dsav` 5/5, `acc-files` 1/1, `acc-disk-resize` 2/2, `acc-worms` 2/2, `beta-download` 9/9.
- **Gate falliti:**
  - `acc-hl`: Invio sulla pagina finale dell'installatore di Half-Life non chiudeva il programma (fx-hlfinish). Prima
    l'installatore rifiutava per spazio, perché l'immagine canonica da 512 MiB ha circa 107 MiB liberi; ora il caso
    allarga il disco a 1 GiB (fx-hlspace);
  - `sec-users`, prova nuova mai passata in QEMU: passi vecchi rispetto al Pannello di controllo attuale e due difetti
    veri, il recupero in modalità provvisoria e l'accesso automatico dopo la password (fx-secfix, fx-secusers);
  - `f9-update`: il guest legge l'orologio come ora locale e QEMU lo dà in UTC, così il certificato di prova risultava
    nel futuro. I certificati di prova ora valgono da un giorno prima;
  - `f9-setup-install`: caso del secondo disco fallito (spegnimento oltre 600 s, causa non provata).
- **`acc-starcraft`:** l'installatore usciva con codice 1 perché la copia d'installazione usata dalla prova era
  danneggiata, non per un difetto del sistema. SetVolumeLabelA/W sono ora implementate come Windows (fx-scstart).
- La catena è stata fermata alle 15:16: la candidata era superata dalle decisioni del proprietario.

## Decisioni del proprietario

- **15 dicembre:**
  - 10:53: congelamento della candidata e prove finali appena tutte le aree della ISO sono unite e verdi, senza
    aspettare il 20 dicembre;
  - 13:07: sorgenti più snelli sul CD, invece di un download separato dei sorgenti o di una ISO più grande del CD;
  - 18:17: i programmi di prova restano fuori dalla vista dell'utente nella ISO pubblica.
- **17 dicembre:**
  - 10:53: sistema di aggiornamento per chi scarica la ISO, da cui CiukiOS Update;
  - 18:36: la casella dell'invio automatico dei registri resta spuntata.
- **18 dicembre:**
  - 12:34: il registro confronta i nomi come Windows (tabella delle maiuscole di XP per unità UTF-16, nessuna lettera
    speciale diventa ASCII), da cui fx-regcase;
  - 22:47: la ISO da pubblicare si fa appena GTA III si avvia ed è giocabile; le correzioni fatte nel frattempo vanno
    negli aggiornamenti. Superata il giorno dopo.
- **19 dicembre:**
  - 09:44: niente «Registra ora» nel Benvenuto: il sistema è gratuito e non c'è un server di registrazione
    (fx-noregister);
  - 15:09–15:16, direttive vincolanti per la ISO:
    1. Half-Life e GTA III giocabili bene sulla macchina di prova;
    2. accelerazione 3D hardware sulle GPU più comuni: Radeon, Intel, NVIDIA;
    3. driver di rete NDIS;
    4. Win16, Direct3D e scrittura NTFS;
    5. calibrazioni DOS saltate per ora;
    6. prova di StarCraft saltata (`acc-starcraft` facoltativo: 37 gate obbligatori su 38); i difetti
       dell'installatore si correggono dai registri dei tester;
    7. tutto ciò che è in corso si finisce e va nella ISO; dopo la ISO, solo pacchetti di aggiornamento;
    8. niente prove inutili, meno giri possibile;
  - 18:15: System VM e driver VxD dopo la ISO; replay di `$LogFile` NTFS nella ISO;
  - 19:32: giunzioni e collegamenti simbolici NTFS seguiti come in Windows;
  - 20:29: approvato il CRC degli ID delle PC Card (la forma `PCMCIA\Produttore-Prodotto-Crc` che elencano quasi
    tutti gli INF di rete di Windows 98). Il comportamento è ricavato dai file di debug del DDK, per compatibilità;
    la provenienza è registrata in `docs/design/ndis-fullmac-host.md`, parte 18.

## Sito ciukios.com

- 15 dicembre: pubblicato il modulo che riceve i registri inviati dai sistemi dei tester. Accetta archivi controllati
  fino a 48 parti; le copie per e-mail oltre 25 MB sono divise in parti.
- 17 dicembre:
  - pagina «Aggiornamenti», in italiano e in inglese, nelle edizioni moderna e classica;
  - regole del percorso `/updates/`: GET e HEAD, http e https, Range, nessun reindirizzamento;
  - pagina Privacy;
  - chiave pubblica di firma del rilascio, anche nel repository (`docs/keys`, 9aa8e3014).

## Riferimenti

- Documenti sull'albero di integrazione: `docs/validation/fx-scstart.md`, `docs/design/wine9-direct3d-port.md`,
  `docs/design/ndis-fullmac-host.md` (parte 18), `docs/release-process.md`, `config/release-gates.json`.
- Linux v6.12 `fs/ntfs3/fslog.c`, `drivers/ata/libahci.c`, `drivers/ata/ata_piix.c`, `drivers/input/serio/libps2.c`;
  Linux v6.1 DRM render node (`DRM_RENDER_ALLOW`).
- Storia del ramo `wt/beta-img53L` dal 14 al 20 dicembre (commit di fusione di ogni corsia).
