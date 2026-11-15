# img52a sulla macchina di prova, img53 e prima immagine nel layout nativo

- **Data:** 2026-11-15
- **Tipo:** prova hardware, correzione, integrazione, decisione

## Fatti

1. **img52a** (identità 8cb3289c) installata via SSH alle 14:13 sulla macchina di prova. Pacchetto da 71 MB con la banca SoundFont GM rimandata (`--defer`), perché la preparazione del pacchetto completo falliva per spazio insufficiente su C: (-28).
2. **Difetti trovati con img52a e cause misurate dai registri:**
   - **Giochi DOS spariti.** img52a ha sostituito la base CiukiDOS `UNIFIED.IMG` (097f7967… → a0778117…, correzione H57). Al primo avvio di ogni titolo il kernel ha archiviato i C: DOS salvati dell'utente come `.BAK` (`game-data action=archive reason=identity-mismatch`) e li ha riaperti vuoti (`DUKE3D.BAT err=-2`). Gli archivi non sono stati cancellati.
   - **D: in sola lettura dal DOS.** Le viste dei dischi dell'host nelle sessioni DOS erano montate in sola lettura per contratto.
   - **Half-Life a schermo intero.** La richiesta 640x480x16 riceveva EBUSY con il proprietario dello schermo ancora a Quake III, già uscito. Le letture di 8 KiB servite dalla cache impiegavano 300-700 ms perché `fs_service()` cedeva la CPU dentro i lock della cache.
   - **Quake III.** Mesa scartava la pulizia del depth buffer: mancavano `haveDepthBuffer`/`haveStencilBuffer` nel loader Savage. Il mondo veniva rifiutato dal depth vecchio e i testi 2D si accumulavano sullo schermo.
   - **Desktop lento.** Il thread input/compositor della sessione girava a priorità base 7, sotto l'applicazione in primo piano (9-11). Un thread di Half-Life teneva per secondi un livello 15 ereditato da w32srv.
   - **Telegram.** La finestra si chiudeva subito: il client conteneva un parser vecchio che rifiutava il campo `sender_tid` aggiunto dal kernel.
   - **Tastiera.** IT tornava a EN da sola e al riavvio.
3. **Correzioni integrate in `wt/beta-img52`**, ognuna con test sul PC di sviluppo:
   - fx-t23lease, fx-t23q3, fx-t23desk, fx-savage2dq (comandi 2D Savage in coda come xf86-video-savage, ereditarietà di priorità chiusa alla risposta), fx-t23tg, fx-kbdlayout, fx-t23follow (overflow OPL3/MIDI, clear Mesa MGA/SiS, registro dei testi dei dialoghi Win32);
   - fx-dosrebase e fx-dosrebase2: basi CiukiDOS conservate in `/System/DOS/BASES`, giornali archiviati riaperti sulla loro base, scrittura dei dischi dell'host dal DOS tramite il gate di sicurezza dell'utente;
   - fx-w98func e fx-w98func2 (comportamenti di Windows 98), fx-explorer2 (Files), fx-w98ui (documento `docs/design/ciukios-design-language.md`, layout del Pannello di controllo), fx-cpfunc (modello Applica/OK/Annulla del Pannello di controllo);
   - correzioni di suite: Files Riprova/Annulla, casella Esegui, `storage_init` dopo un'enumerazione dei dischi fallita, test kernel/fs/sicurezza/Win32.
4. **img53** (layout 0, build 8f22d1af9): compilazione, smoke QEMU 4/4 e acceptance acc-desktop-cd, acc-accounts e acc-dos-doom superati. Pacchetto `img53.cup` da 88 MB, preparazione stimata in 309 MB. Resta come riserva e non è stato installato.
5. **Layout nativo.** L'esecutore della migrazione (`wt/fx-layout-exec2`) passa le matrici di interruzione di corrente campionate in avanti (3.117 punti) e all'indietro (2.894 punti) dopo la correzione E-10: una transizione OLD→ROLLBACK_REQUESTED lasciava il volume trattenuto. Non ha mai girato in un kernel reale.
6. **img53L** (`wt/beta-img53L` = img52 + layout nativo, `image_layout=1`): prima immagine che si avvia in QEMU con `[layout] system volume C: layout=1 generation=1 views=101`. Difetti trovati e corretti:
   - il builder non collocava `/WINDOWS/Profiles`, non vedeva `/System` nascosta e non rileggeva il DOS ai percorsi collocati;
   - il controllo `IF EXIST C:\TEMP\NUL` non era supportato nelle cartelle;
   - le cartelle profilo native non accettavano spazi;
   - libreg rifiutava le impostazioni del profilo nativo, bloccando StartUp e Benvenuto;
   - SSH leggeva home, chiavi e `trial.cfg` ai percorsi del layout 0;
   - il programma di test scriveva fuori linea ai percorsi logici e creava una `/WINDOWS` fisica, che il kernel rifiuta;
   - errori di link e di include.

   Aperto: i programmi nativi lanciati dal desktop (Files, Pannello di controllo) ricevono ENOENT.

## Decisioni

1. **Migrazione del disco installato: NO-GO.** Motivi: mai eseguita in un kernel reale, un difetto di sicurezza contro le interruzioni di corrente trovato lo stesso giorno, costo del piano che cresce più che linearmente, nessun avanzamento a schermo. Il proprietario sceglie un'immagine nuova nel layout nativo da scrivere sul disco, accettando la perdita dei dati di prova. La migrazione resta per i sistemi installati (lane fx-layoutx).
2. **Basi CiukiDOS:** quando un aggiornamento cambia `UNIFIED.IMG`, la base precedente viene conservata. Un giornale vuoto creato dopo l'archiviazione cede il posto al giornale archiviato. Un giornale con scritture dell'utente non viene mai sostituito automaticamente.
3. **Dischi dell'host nelle sessioni DOS:** scrivibili con i permessi dell'utente, come nelle sessioni MS-DOS di Windows 98. I percorsi di sistema protetti restano rifiutati.
4. **Nomi degli account con spazi:** le cartelle profilo native li accettano, come Windows XP. Restano rifiutati separatori, `..`, nomi di dispositivo e spazi o punti finali. Un login che la regola non può scrivere riceve `u<uid>`.
5. **Files:** Riprova/Annulla solo per file in uso, supporto protetto da scrittura e disco pieno. L'accesso negato termina l'elemento con l'errore normale, come in Windows 98.
6. **Direct3D su S3 Savage, SiS e ATI Rage 128** (proprietario): attivo con le capacità reali di combinazione delle texture dichiarate al gioco, come i driver Direct3D originali di Windows 98, senza emulazione software (lane fx-d3dcaps).
7. **Codice di design** (proprietario): il disegno visivo di Windows 98 non si copia alla lettera. CiukiOS ha un proprio codice di design con Ciuki Blue come predefinito; Windows 98 resta il riferimento per comportamento e usabilità.
8. **Consegna** (proprietario): nessuna fretta, un'unica immagine completa nel layout nativo nei prossimi giorni, dopo suite complete e acceptance completa in QEMU.
