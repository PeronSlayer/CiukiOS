# Acceptance dell'integrazione 11b, build canonica dell'integrazione 12, rami ripresi

- **Data:** 2026-10-29 17:52
- **Tipo:** integrazione, verifica, decisione

## Fatti

1. **Acceptance acc-t23 sull'integrazione 11b** (immagine `48e75507…`, build `7097b4fb5`).
   - Smoke verde.
   - Verdetto BLOCKED: PASS 5, PASS* 1, FAIL 3, NOT_RUN 50.
   - Passano:
     - CD (standard, sequenza di volume 0, Joliet, unità vuota);
     - giochi DOS dal menu;
     - i due siti NetSurf;
     - riavvio e spegnimento dalla modalità provvisoria;
     - InstallShield 5.
   - I 50 NOT_RUN sono i casi per titolo dei 20 giochi DOS: aspettano la calibrazione degli installer.
2. **acc-quake3: blocco dell'intero ospite.**
   - Quake III arriva al primo fotogramma (`present_lease=first-frame`).
   - Circa 130 righe dopo la seriale si ferma: nessuna statistica periodica di 60 s per 7 minuti.
   - Lo schermo resta identico prima e dopo console, `quit` e Alt+F4.
   - Nella run precedente sull'integrazione 11 (`7726b439`) la stessa sequenza continuava e il gioco usciva normalmente.
   - Le modifiche del round 2 (risposta ai ping durante la creazione delle finestre, svuotamento della seriale prima di un reset) sono in user mode o nel solo percorso di reset.
   - Restano aperti, dallo stesso caso:
     - l'installer non risponde (87 righe);
     - l'avvio dal menu Start supera i 180 s.
3. **acc-accounts.**
   - CD Player, avviato all'inizio del caso come primo programma Win32, alla chiusura con Alt+F4 mostrava una finestra di errore MCI ("The specified device is not open or is not recognized by MCI").
   - La finestra prendeva il fuoco a User Accounts e il passo di cambio password andava in timeout.
   - Correzione (d5a8cac15): la chiusura non segnala più l'errore, come il CD Player di Windows.
4. **acc-selftest.** Il parser rifiutava la SKIP di `power.thinkpad_ec`: il motivo arriva nella continuazione `part=2`. I controlli a schermo intero giravano quando c'era solo la schermata di logon (`owner_pid=0`); il desktop della sessione partiva durante `dos.window`.
   - Correzioni (70a2e6832):
     - il motivo di una SKIP vale anche nella continuazione;
     - `desktop.start` attende la sessione che possiede il display e la registra (`session`, `session_ms`);
     - senza sessione i controlli a schermo intero sono SKIP `no_session`;
     - il motore DIB software senza driver nativo è SKIP `no_driver`.
   - Resta un difetto reale: `dos.fullscreen_13h` esce con `fullscreen_transport_fault registers=1` (EIO) e torna in finestra; 101h passa.
5. **Integrazione 12: prima build canonica dopo i merge del pomeriggio.** La build di destinazione ha un limite di 4 KiB per frame; le build host no, e alcuni rami non erano mai stati compilati per la destinazione. Correzioni del lead:
   - `fallback_config` di libfont: lista SystemLink sullo heap (c0fc04dcc);
   - verifica dell'SDK: accetta solo i tre riferimenti deboli opzionali al registro di libfont, ogni altro simbolo indefinito resta un errore (cd7d30c9c);
   - `links_thread`: scansione dei collegamenti fuori dal frame (8b58e6d9e);
   - console Win32: buffer di snapshot (16 KiB) e di copia sullo heap;
   - profilo DOS:
     - con le impostazioni della modalità MS-DOS un profilo occupa circa 2,6 KiB;
     - le copie in caricamento, salvataggio e import PIF sono sullo heap;
     - il piano della modalità MS-DOS è statico in `dosbox` e sullo heap nella pagina Avanzate (e89025933);
   - icona di Quick View nella mappa e inventario delle icone rigenerato;
   - il test delle icone legge le etichette condizionali introdotte da fx-desk-arrange (falliva anche su main).
6. **DLL Wine riusate.** La patch Wine 0017 di fx-comdlg2 ha ricostruito le 22 DLL riusate. Le prove di caricamento H1 non erano eseguibili nel sandbox di Codex, quindi nel record nessuna risultava qualificata e `make apps` si fermava. Il lead rifà la qualifica sull'integrazione 12 in questo ordine:
   1. build in cache;
   2. programmi di conformità;
   3. test di caricamento H0/H1;
   4. `record-evidence`.
7. **Rami ripresi.**
   - **fx-topmost:** merge con l'integrazione 12 fatto dal lead (c6b62825c). `DESK_SET_WINDOW_FLAGS` diventa l'opcode 101 dopo 97–100. Le finestre console restano nella banda normale e disponibili per le disposizioni delle finestre (`desk_arrangeable`).
   - **fx-cursors** (WM-21, fc3da171c): completato da un agente Claude Opus. Opcode desktop 102. Il limite di `desktop.cfg` passa a 64 KiB per tutti i lettori.
   - **f7-30 (backend 3D VIA Unichrome):** il round 1 del 26 ottobre era rimasto senza commit nel worktree; ora è 4da262988. La revisione ha dato esito "merge con correzioni", senza problemi di sicurezza della memoria. Restano da fare, nella direttiva f7-30-r2:
     - qualifica in background (f7-13);
     - allegati residenti (f7-15) invece della rilettura completa a ogni job;
     - pool delle texture non fisso a 2 MiB;
     - limite di lavoro con la formula del servizio;
     - budget derivati da Q2.
   - **fx-msi:** round 1 parziale salvato sul ramo (9685c321b), non da unire. Restano aperti la decisione sull'interfaccia del servizio MSI di sistema e 168 import bloccanti. Non entra nella 1.0 Beta.
   - **Strumento di calibrazione degli installer DOS** (63846902d): host verde. Dalla lettura del codice risulta che una sessione DOS del desktop scrive su un overlay temporaneo di 1024 settori (512 KiB), cancellato a fine sessione. Il contratto unificato invece indica C: come FAT16 privato e scrivibile dell'utente. La direttiva fx-dosc verifica i fatti e rende C: persistente come in Windows 98 se non lo è.

## Decisioni

- I controlli del self-test che dipendono dal display attendono la sessione di logon e non registrano più come rifiuto l'assenza della sessione. Su `qemu-t23` (con autologon) una SKIP `no_session` resta un fallimento perché non è nell'elenco consentito.
- Le DLL Wine riusate si qualificano solo con le prove H0/H1 eseguite sulla build combinata; non si ripristinano a mano i flag di qualifica precedenti.
