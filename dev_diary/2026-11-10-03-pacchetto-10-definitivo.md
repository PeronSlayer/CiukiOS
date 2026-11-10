# Pacchetto 10 definitivo: 3D, riavvii, finestre di dialogo, logon, impostazioni per utente, OPL3, EMS, aggiornamenti delta

- **Data:** 2026-11-10 18:12
- **Tipo:** prova hardware, integrazione, verifica, decisione

## Fatti

1. **3D sul T23 (Savage IX), aggiornamenti SSH da 4 a 8:**
   - il test minimo rinviato per contesa all'avvio viene ripetuto con successo;
   - con il metodo della decisione 2026-11-10-02 il 3D risulta qualificato in 640x480, 1024x768 e 800x600;
   - Quake III sceglie il percorso hardware, ma il contesto veniva abbandonato prima del primo disegno (0 triangoli): opengl32 trattava come guasto permanente ogni stato che il codificatore non esprime (nebbia, texture grandi) e il kernel bloccava l'intero contesto in software al primo rifiuto;
   - fx-gl-fallback: uno stato rifiutato viene disegnato dalla CPU solo per quel disegno, come il `Fallback` dei driver classici di Mesa; il contesto resta in hardware.
2. **Riavvii:**
   - il reset con 0CF9h per primo bloccava il T23 nel riavvio che segue l'applicazione di un aggiornamento, quindi è stato ripristinato l'ordine precedente (impulso 8042, 0CF9h, triple fault);
   - il riavvio dal desktop si fermava dopo la fase «bootstat», eseguita a disco fermo; ora non attende più il proprio lock;
   - ogni fase dello spegnimento lascia un record leggibile all'avvio successivo.
3. **Metodo dei driver (fx-trust-hw):** gli oracoli di precisione di tutte le famiglie GPU, del Maestro e della VGA del DOS ora sono diagnostica, sotto flag spenti per impostazione predefinita.
4. **Interfaccia:**
   - le finestre di dialogo native sono finestre proprie dell'applicazione che le apre (modello Windows 98): annidate, modali e senza pulsante nella barra delle applicazioni;
   - menu, elenchi a discesa e descrizioni comandi possono uscire dalla finestra;
   - le schermate di logon e disconnessione non attendono più 2 s (trusted_ms 2150 sul T23, primo fotogramma stimato in circa 40 ms).
5. **Impostazioni per utente (fx-settings-save 1 e 2):**
   - schema sonoro del tema, opzioni Internet, formati internazionali, menu Avvio, documenti recenti, Files, WordPad, CiukNote, Paint, Operazioni pianificate e aspetto Win32 vengono salvati nel profilo dell'utente, con migrazione al primo uso;
   - «Applica» non perde più l'intero tema se un elemento fallisce.
6. **Suoni e DOS:**
   - **OPL3 adattivo:** sintesi esatta quando la CPU è libera, DBOPL a 24 kHz interpolata sotto carico, che costa circa il 51-53 % della sintesi esatta;
   - **EMS:** INT 67h risolto con una sola uscita, riscrivendo solo le finestre cambiate;
   - **Warcraft II:** nella riproduzione della demo non usa l'EMS; il tempo va nelle uscite per i flag in modalità protetta e nel polling delle porte SB/OPL (fx-wc2-pmflags in corso).
7. **Aggiornamenti delta (cup=2, CDL1):**
   - il cambiamento italiano di `UNIFIED.IMG` diventa un delta di 92 324 byte;
   - lo spazio richiesto scende da circa 165 MB a circa 52 MB;
   - sono stati corretti cinque difetti del sistema di aggiornamento.
8. **Verifica del pacchetto 10:**
   - build `18373caf5`, smoke su 4 profili;
   - suite host complete sul ramo e suite mirate dopo le ultime unioni;
   - prova QEMU end-to-end sullo stato esatto del T23 (8, 9a, 10a, 10b, 10c → identità 982b2c54) superata alle 18:09.

## Decisioni

1. **OPL3 (decisione del proprietario):** «Leggera, automatica».
2. **Contenuto del pacchetto 10:** comprende tutto il lavoro della giornata, per richiesta del proprietario.
3. **Formato del pacchetto 10:** è ancora a file interi, perché il kernel installato non legge i delta. Il disco DOS italiano arriverà come delta nel pacchetto successivo.

## Riferimenti

- Direttive: `fx-t34-reboot`, `fx-trust-hw`, `fx-gl-fallback`, `fx-owned-dialogs`, `fx-owned-dialogs-2`, `fx-logon-latency`, `fx-settings-save`, `fx-settings-save-2`, `fx-opl3-adaptive`, `fx-wc2-ems`, `fx-wc2-pmflags`, `fx-delta-update`.
- Validazione: i documenti omonimi in `docs/validation/` (ramo `wt/beta-img34it`).
