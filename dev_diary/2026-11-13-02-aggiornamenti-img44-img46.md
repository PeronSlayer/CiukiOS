# Aggiornamenti img44, img45b e candidato img46 per la macchina di prova

- **Data:** 2026-11-13 / 2026-11-14 01:10
- **Tipo:** integrazione, prova hardware, correzione, decisione

## Fatti

1. **img44** (ramo `wt/beta-img44`): installata via SSH con un unico pacchetto `.cup`. Contiene:
   - temi (Ciuki Blue di nuovo identico all'originale, temi completi);
   - trascinamento delle icone del desktop;
   - lingua: `LC_ALL=C` non è più una scelta di lingua dell'interfaccia;
   - Task Manager (didascalia UTF-8 rifiutata).
2. **img45b** (ramo `wt/beta-img45`, dd6a10f74): installata via SSH alle 21:17, identità 0c6cf4b0. Contiene:
   - Task Manager;
   - risveglio dello scrittore di storage per Warcraft II;
   - EDID e inventario completo delle modalità per desktop, Win32 e VBE delle VM DOS;
   - finestra portante di Quake III;
   - adattamento dei testi italiani;
   - hook dei payload privati.

   Prove: 7/7 casi chiave.
   - Duke Nukem II è passato da solo; in parallelo con altri tre QEMU fallisce per tempi, perché il gioco gira a tempo reale e la ricetta usa attese fisse.
   - Due correzioni durante l'acceptance:
     - la finestra Benvenuto all'accesso non prende più il primo piano a un programma già attivo;
     - i lease Win32 scalati preferiscono le modalità a colori diretti alla 640x480x8, sulla quale il DirectDraw indicizzato 320x200 perdeva la connessione al desktop.
3. **Difetti trovati sulla macchina di prova con img45b:**
   - **Accelerazione 2D/3D spenta** (`port_claim_failed`): la sonda del pannello (fx-edid) prenota 3b0-3e0 prima di `sti()`. Lì la sequenza activate/quiesce/release del registro non può girare, quindi la prenotazione resta per tutta la sessione; falliscono anche le prenotazioni di Savage VGA e LPT1.
   - **Desktop fermo per 21 s** con input e lavoro in attesa (stessa classe di fx-deskstall2), poi spegnimento forzato.
   - **Accesso impossibile dopo lo spegnimento forzato:**
     - Esc al messaggio di ScanDisk lascia C: in sola lettura;
     - w32srv non salva `SERVICE.CRS` e chiude la sessione;
     - il logon ritorna alla schermata di benvenuto senza spiegazione.
   - **Orologio di sistema avanti di 3590 s** (UTC uguale all'ora locale): un client di messaggistica privato apre la connessione TCP ma il server ignora i messaggi fuori dalla sua finestra temporale; dal PC di sviluppo, con l'orologio corretto, lo stesso client si collega.
   - **Collegamenti dei payload privati mancanti**: `make_update` include solo le radici SFC e scartava i `.lnk` del desktop e del menu Avvio.
   - **Files**: Rinomina e il nome di Nuova cartella falliscono come errore di I/O. La connessione al servizio di registro è rifiutata (Win32 5) e il codice la convertiva in `-EIO`.
   - **Account utente**: pannello disegnato a coordinate fisse; in italiano il testo copre il pulsante Password di rete e i nomi sono troncati.
4. **img46** (ramo `wt/beta-img46`) = img45b più:
   - fx-deskstall2, fx-gllost, fx-panelports;
   - fx-timezone, fx-regrelease, fx-progicon;
   - fx-commondesktop: collegamenti installati all'avvio da `/System/Assets/shell-links`, nessun nuovo formato di pacchetto;
   - fx-scandiskskip, fx-filesops;
   - fx-accountsui: pannello sul modello Utenti di Windows 98/2000 e controllo di sovrapposizioni e troncamenti su 395 finestre per lingua.

   Prove:
   - l'integrazione ha richiesto cinque correzioni di collegamento tra rami: include di Task Manager, link di NetSurf, stub del logon, ordine dello splash, componente del CD;
   - build canonica, smoke 4/4, 7/7 casi chiave (acc-accounts con la ricetta aggiornata al nuovo pannello).
5. **Staging di img46 rifiutato** (`malformed manifest`): la versione con il suffisso `-dirty` era di 51 caratteri e l'agente installato accetta al massimo 47. Nulla è stato scritto sulla macchina, che resta su img45b. Ora `make_update` rifiuta le versioni troppo lunghe.

## Decisioni

1. **Un solo pacchetto di aggiornamento per consegna**, costruito sull'identità installata (richiesta del proprietario). Un formato di pacchetto che l'agente installato non legge non è ammesso: per questo fx-commondesktop è stato rifatto con l'installazione all'avvio.
2. **Cestino:** un cestino privato per utente e per volume, secondo il modello NT (`RECYCLER\<utente>`), perché CiukiOS applica utenti di classe XP; il `RECYCLED` di Windows 98 resta per i volumi FAT rimovibili senza proprietari.
3. **Skip di ScanDisk:** volume scrivibile con l'indicazione di volume sporco conservata, come Windows 98; la sola lettura resta per le corruzioni dimostrate.
4. **Fuso orario predefinito** per le macchine in italiano: Europe/Rome con RTC in ora locale; la migrazione all'avvio non sposta l'ora visibile.
5. Il prossimo pacchetto è per il 14 novembre alle 9:00 e comprende img46 più i rami notturni (fx-fatdirgrowth, fx-idlewatch, fx-sntp, fx-recyclebin) dopo la revisione incrociata.
