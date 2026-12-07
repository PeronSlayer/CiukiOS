# Pacchetto upd13r: pagine di Half-Life, panic del cursore Mach64 sull'Armada E500, cambi di modo, write-combining dei Pentium II/III

- **Data:** 2026-12-07
- **Tipo:** correzione, integrazione, verifica su hardware, analisi
- **Versione/commit:** 1.0.0-beta.1
  - `wt/beta-img53L`:
    - 42ea8bde8 (upd13q, immagine e66c938f, installato al boot 147);
    - 9958bff9b (upd13r, immagine af9e7ac2, pacchetto da d52c0736 a fbc22cf7).
  - Rami di lavoro: `wt/modeset` (round 1-3), `wt/patwc` (round 1-2), `wt/hlmenu3` (round 1-2), `wt/e500cursor`
    (round 1-2), `wt/q3dm17`, `wt/upd13r` (correzioni del lead ai test).
- **Stato:** upd13q installato sulla macchina di prova (boot 147); upd13r pronto, installazione al via del
  proprietario.
- **Completa:** [2026-12-07-01](2026-12-07-01-upd13m-upd13q-e500-pannello.md)

## Prove sulla macchina di prova (upd13q, boot 147)

- **Quake III, 1024x768x16, 720 s:**
  - mediana 51 fps (boot 141, upd13n: 26); 82 % dei secondi a 30 fps o più;
  - prima mappa: 50-52 fps, limitati dalla GPU (`fence_poll` circa 667 ms al secondo);
  - q3dm17 con più bot: 15-22 fps, limitati dalla CPU (`submit_us` 170-253 ms al secondo).
- **Half-Life:**
  - il ritorno al desktop dal menu 640x480 ripristina il pannello (`step=panel-return`, `panel-regs`);
  - "Carica partita" e "Nuova partita" mostrano solo lo sfondo: la pagina (`#32770`, 640x480) viene creata,
    mostrata e legge i salvataggi, ma non arriva allo schermo.

## Armada E500 (boot 148, stesso disco)

- Fermo sulla schermata di avvio: panic del kernel, #PF in `MACH64.CKM` `ATIMach64LoadCursorImage`
  (`cr2=f856ec00`, task `display-marker`).
- Causa:
  - fx-e500vid (upd13o) accetta il desktop a 24 bpp, quindi il DDX e il cursore hardware partono sull'E500 per la
    prima volta;
  - il BIOS video dichiara 8 323 072 byte (127 x 64 KiB) su 8 MiB;
  - il glue limitava la memoria a quel valore e mappava la pagina 0x7EF000, mentre il DDX scrive l'immagine a
    0x7FFC00, secondo la regola di ATIPreInit.

## Correzioni in upd13r

- **fx-hlmenu3:**
  - una finestra posseduta da una finestra topmost diventa topmost sopra il proprietario, come in Windows (Microsoft
    Learn, "Window Features") e in Wine 10.0 (`link_window`);
  - la pagina di Half-Life nasceva sotto il launcher topmost e il filtro dei danni `uncovered()` (b462e1ad8)
    scartava tutti i suoi disegni sul percorso delle finestre residenti;
  - tutte le decisioni di copertura usano lo stesso ordine (`stacked_above`);
  - nuovi record limitati: `topmost-owned`, `exstyle-topmost-kept`, `resident-refused`.
- **fx-e500cursor:**
  - la pagina del cursore segue la regola di ATIPreInit (`m64_port_cursor_offset`);
  - controlli dopo l'avvio e prima di ogni scrittura; con una discrepanza si passa al cursore software;
  - stesso controllo per Rage 128 e Trident;
  - con il cursore software, Mach64, Trident e S3 ViRGE ricevono una finestra di indirizzi mai mappata invece di un
    oggetto del kernel.
- **fx-modeset:**
  - un solo SavageLeaveVT al ritorno da un lease della stessa dimensione del desktop, come xf86-video-savage 2.3.9;
  - mai durante un recupero, un riavvio o una diagnostica;
  - il ritorno dal menu 640x480 sul pannello mantiene l'ordine qualificato di fx-panelfix;
  - il cambio di modo via registri senza BIOS è stato studiato e non adottato: sul pannello il BIOS gestisce
    espansione e temporizzazioni e la via dei registri non è più rapida.
- **fx-patwc:**
  - sulle CPU Intel famiglia 6 modello < 15 il PAT non è programmato, come in Linux v6.1;
  - il write-combining della memoria video passa solo dagli MTRR;
  - `arch_phys_wc_add`/`del` dei port DRM usano gli MTRR del kernel, con conteggio degli usi;
  - le pagine RAM WC dei port DRM sono UC- su queste CPU.
- **fx-q3dm17:**
  - orologio dell'owner Savage senza divisioni a 64 bit (moltiplicazione e shift, come `cycles_2_ns`);
  - punto sicuro della scrittura WC ogni 256 parole;
  - `memcpy`/`memset` senza istruzioni stringa a lunghezza zero;
  - stima: da 20,2 a 20,5-20,9 fps su q3dm17;
  - ripartizione di un frame q3dm17 (49 ms): gioco e bot 13 ms, Mesa 8 ms, SAVAGE.CKM 10 ms, resto del kernel
    7,5 ms.
- **Test (correzioni del lead):**
  - `leasecompose_test.h` e `rendering_replay.c` seguono la ridipintura a fette del primo frame introdotta da
    fx-animoff (c907edbca);
  - i golden di About seguono i crediti aggiunti dal consolidamento GPU (105a41241).

## Decisioni del lead

- Si segue Linux per le pagine RAM WC sulle CPU con l'errata PAT (UC- invece di write-back con svuotamento della
  cache).
- La barriera per riga della scrittura WC della Savage resta: garantisce l'ordine dei comandi.
- Il raggruppamento degli indici nel DRM savage (proposta P1, modifica a upstream) richiede prima una traccia degli
  indici di Quake III e poi il proprietario.
- La finestra esclusiva DirectDraw topmost come in Windows/Wine va in una direttiva separata (fx-ddrawtop).

## Verifica

- Revisioni indipendenti:
  - SHIP: modeset (tre), patwc (due), e500cursor, q3dm17;
  - SHIP WITH FIXES, chiuso nel round 2: hlmenu3.
- Su `wt/upd13r`, suite delle aree integrate verdi:
  - Savage, display e presenter;
  - MTRR, PDE, fbdev, Voodoo e linuxdrm;
  - Mach64, Rage 128, Trident e S3 ViRGE;
  - stringhe e TSC, Mesa savage e latenza del kernel;
  - user32, dialoghi e lease del desktop, launcher.
- Build canonica pulita, smoke QEMU 4/4, primi 5 casi di accettazione.

## Riferimenti

- **Direttive:** `docs/directives/fx-modeset.md`, `fx-patwc.md`, `fx-hlmenu3.md`, `fx-e500cursor.md`, `fx-q3dm17.md`.
- **Validazione:** `docs/validation/fx-patwc.md`, `fx-e500cursor.md`, `fx-q3dm17.md`, `fx-mesasavage.md`.
