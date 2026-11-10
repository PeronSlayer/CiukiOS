# Prova di img34 sul T23, correzioni notturne, aggiornamento via SSH in tre pacchetti

- **Data:** 2026-11-10 07:40
- **Tipo:** prova hardware, integrazione, verifica, decisione

## Fatti

1. **Prova di img34 in inglese sul T23** (immagine hardware `242560ce…`, accesso SSH e log via rete attivi):
   - **falso panic all'avvio:** il controllo di avvio (300 s) è scattato perché i fotogrammi del desktop composti dal motore 2D non passavano mai dal kernel, quindi l'avvio non risultava completato. Corretto: il primo fotogramma di ogni generazione video è presentato dalla CPU. Il controllo è stato disattivato sul T23 via SSH (`ciuki-update trial on boot_watchdog_seconds=0`);
   - **3D rifiutato a ogni modo video:**
     - giro 1: il campo «livello mip massimo» valeva 15 per le texture senza mipmap, come se esistessero altri livelli; ora vale 0, come in Mesa (RE046-B pp. 190-191);
     - giro 2: il riferimento del controllo di precisione segue la regola misurata sul chip: bias LOD S4.4 di +0,625 livelli, arrotondamento per difetto, nessuna fusione tra livelli; il confronto D24S8 accetta il punto di campionamento spostato di 1/8 di pixel (SUBPIXEL_Y di Mesa); è stata tolta la tolleranza di posizione;
     - ogni correzione ha una regressione che fallisce sul codice precedente;
   - **Duke3D:**
     - la VMM risponde direttamente a INT 21h 3Fh/42h sui file IFS: caricamento dei livelli, blocco DOS/4GW da 753 a 383 µs;
     - con una sola VM DOS attiva l'orologio virtuale gira in linea: vm-clock dal 3,2 % allo 0,3 %;
     - il carico della sintesi OPL3 in software (8,5 %) resta;
   - **scheda di rete:** il superamento del budget di interruzione passa al polling del worker invece di mettere la scheda in quarantena;
   - **libc:** `ciuki_spawn` ripete la chiamata su EINTR.
2. **Ramo di aggiornamento `wt/beta-img34it`:** img34, lingua italiana (7663 stringhe, lint a zero), 3D giri 1-2, correzioni Duke3D. Le suite host complete hanno trovato, e sono stati corretti:
   - la riga `[dosvm] clock` scritta a ogni rapporto superava il budget delle righe periodiche; ora è scritta solo quando i contatori cambiano;
   - due test di latenza del desktop non definivano `_()`;
   - l'oracolo ABI di `setup_plan` (1212 byte con la lingua);
   - il controllo delle collisioni di simboli di logon segnalava le definizioni weak del runtime intl;
   - FreeCOM italiano assente dai componenti del CD;
   - hash delle DLL Win32 ricompilate.
   La build canonica `391d7e131` (immagine `62e41086…`) ha passato lo smoke su 4 profili e il caso acc-desktop-cd.
3. **Spazio:** il pacchetto unico da 106 MB non entra nel volume da 512 MiB dell'immagine di base (116 MB liberi). Lo staging richiede il pacchetto più il doppio del suo contenuto. Il file più grande è `UNIFIED.IMG` (55 MB, cambiato solo per il FreeCOM italiano).
4. **Aggiornamento diviso, verificato in QEMU** su una copia del disco di base `242560ce…`:
   - tre pacchetti firmati da 10, 21 e 20 MB, con le identità 6413fdaf → 9cc5e956 → 05314a58 → 528d22de;
   - ognuno è stato messo in staging, applicato, riavviato e confermato;
   - il ripristino del terzo riporta a 05314a58 (21 file);
   - riapplicato il terzo, nessun panic.

## Decisioni

1. **Aggiornamenti divisi:**
   - `make_update.py --defer` mantiene la versione di base dei percorsi indicati e rigenera `SFC.LST` (l'identità) per l'insieme di file intermedio;
   - `--state-out` scrive l'insieme installato come base del pacchetto successivo;
   - `ciuki_deploy.py` svuota il pacchetto caricato dopo lo staging, perché la shell remota non ha un comando di cancellazione.
2. **Il disco DOS italiano (`UNIFIED.IMG`) non entra nell'aggiornamento del T23:** le sessioni DOS mantengono il prompt inglese finché il volume non ha spazio sufficiente (immagine nuova o partizione più grande). `/system/dos/` non fa parte dell'identità SFC.
3. **La lingua dell'interfaccia sul T23** si sceglie dal Pannello di controllo (Opzioni internazionali, Lingua di visualizzazione, attiva dal logon successivo). L'aggiornamento non cambia l'impostazione della macchina.

## Riferimenti

- Validazione: `docs/validation/fx-t34-3d.md`, `docs/design/savage-3d-architecture.md` §10 (ramo `wt/beta-img34it`).
- Strumenti: `scripts/make_update.py`, `scripts/ciuki_deploy.py` (commit `30637486e`).
