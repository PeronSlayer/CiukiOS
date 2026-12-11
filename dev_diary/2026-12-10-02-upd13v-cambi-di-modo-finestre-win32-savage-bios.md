# Pacchetto upd13v: cambi di modo da modo a modo, stili delle finestre Win32, BIOS Savage, SafeDisc round 10-11

- **Data:** 2026-12-10
- **Tipo:** correzione, integrazione, analisi, decisione
- **Versione/commit:** 1.0.0-beta.1
  - Base installata: upd13u (identità 817d8a21).
  - Integrazione: `wt/upd13u` al commit 2ad344289. Build dell'immagine 47280f16 (dirty=0).
  - Pacchetto `upd13v.cup`: 34,0 MB, identità di destinazione 695d6e7a.
- **Stato:** installato sulla macchina di prova alle 20:36 (boot 164), 3D qualificato al boot.
- **Completa:** [2026-12-10-01](2026-12-10-01-upd13u-reattivita-commit-ridimensionamento-safedisc.md)

## Contenuto

- **Cambi di modo (fx-modeseam round 1-2):**
  - un programma a tutto schermo passa da un modo all'altro direttamente, senza tornare al desktop in mezzo (modello
    di ChangeDisplaySettings di Windows 98);
  - un secondo lease dello stesso titolare sostituisce quello attivo invece di essere rifiutato con EBUSY.
- **BIOS Savage (fx-biosfast round 1-2):** il BIOS video Savage usa l'I/O VGA nativo e lo schermo viene pulito prima
  del cambio di modo.
- **Cornici delle finestre Win32:**
  - WS_THICKFRAME, WS_MINIMIZEBOX e WS_MAXIMIZEBOX decidono se una finestra si ridimensiona e quali pulsanti mostra,
    come in Windows 98;
  - nuovi bit di protocollo `DESK_V3_FIXED`, `DESK_V3_NOMINBOX`, `DESK_V3_NOMAXBOX`.
- **SafeDisc round 10-11:**
  - tracciamento limitato dei controlli;
  - informazioni sui processi come su XP (ProcessBasicInformation, creatore in Toolhelp, priorità NT, mappature per
    sessione).
- **UI (fx-uiperf round 4-5):**
  - icone della toolbar caricate per immagine;
  - primo frame senza copia;
  - primo scan di File dopo l'handshake del desktop;
  - superfici del kernel azzerate al primo tocco.
- **Ordine del repository (fx-hygiene):** direttive di lavori chiusi tolte dall'albero (restano nella storia git), indici
  di `docs/` riscritti.

## Decisioni

- **Proprietario, 20:01:** «fammelo avere ora il pacchetto». upd13v è stato installato con fx-modeseam round 2,
  nonostante l'esito «non spedire» della seconda revisione indipendente. I due difetti gravi riguardavano percorsi
  d'errore rari:
  - un self-test con ingresso fallito;
  - una sostituzione fallita dopo il cambio di proprietà con fallback firmware fallito.

  Sono stati corretti nel round 3.

## Incidente di build

- La pulizia dei file del lead aveva cancellato `build/host/dos/h57` nel worktree di build.
- Lì ci sono i record delle due build del fork DOS H57, richiesti da `build/unified-dos/fork-qualified.json`; la build
  dell'immagine si è fermata.
- H57 è stato rigenerato. Il controllo quakeopen non linkava più: `dos_file_vm.c` usa `iso9660_ops` dopo fx-isomount.
  `src/kernel/fs/iso9660.c` è stato aggiunto ai sorgenti FS di `tests/host/dos/unified_binding.py` (2ad344289).

## Analisi del boot 164

### Half-Life 1.1.1.0 (pid 37)

- I cambi di modo sono diretti: 4 concessioni, 1 revoca all'uscita, nessun passaggio dal desktop in mezzo.
- Segnalazione del proprietario, 20:39: lampi nel menu anche durante le cinematiche introduttive; al ritorno al menu
  dopo una partita gli elementi lampeggiano e i clic non funzionano.
- Cause trovate nel log:
  - **ritorno al menu:**
    - un'attesa nera, poi `[input] lease route=disarmed holder=37 reason=compose ... cover=0`;
    - dopo la sostituzione in loco a 640x480 la rotta d'ingresso non viene più riarmata, quindi i clic vanno al
      desktop;
  - **pagine del menu (`#32770`):** a ogni pagina mostrata o nascosta seguono `route=disarmed reason=desktop`,
    `lease-expose` e un nuovo arm;
  - **paint-hold:** scadenze tra 768 e 1658 ms (una di 38410 ms);
  - **finestra del menu (hwnd 68621):** mostrata ripetutamente con `requested=5` e poi `requested=1`;
  - **filmati introduttivi:** girano in finestre `CiukiAVIWindow` mentre il lease a 640x480 è attivo.
- Lavoro successivo: fx-hlmenu5.

### Grand Theft Auto III

- Segnalazione del proprietario, 20:38: il gioco non parte ancora.
- `SAFEDISC_ERROR_<n>` è il nome di una mappatura con il PID del gioco in esadecimale (0x22 = 34), non un codice
  d'errore.
- Anche nei record protect i PID sono esadecimali: `pid-22` è il gioco stesso (34), non il servizio di aggiornamento.
  La lettura precedente del lead era sbagliata.
- Il controllo che fa fallire l'avvio resta sconosciuto. Lavoro successivo: round 12, una traccia limitata di import,
  eccezioni e tempi.

## Verifiche

- Suite host delle aree integrate su `wt/upd13u`. Dopo i merge sono state corrette alcune prove e alcuni file
  generati:
  - lo schema dei log, l'API reference e le classi native-layout;
  - la copia SDK di `present_abi.h`;
  - la costante ABI `DESK_V3_STYLES`;
  - le aspettative di `test_acceptance` e di acc-files.
- Smoke 4/4, primi casi 5/5.

## Riferimenti

- **Validazione:** `docs/validation/fx-modeseam.md`, `fx-biosfast.md`, `fx-safedisc.md`, `fx-uiperf.md`.
