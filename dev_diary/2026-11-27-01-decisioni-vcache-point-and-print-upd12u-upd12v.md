# Write-behind come VCACHE, Point and Print come Windows 98, aggiornamenti upd12u e upd12v

- **Data:** 2026-11-27
- **Tipo:** decisione, integrazione, correzione, aggiornamento della macchina di prova
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`; upd12u = build B4 649229d24 (immagine f0ef0899058fc58a);
  upd12v = build B5 e7353417b (immagine a32f8be9); integrazione f14c6835b
- **Stato:** in corso
- **Completa:** [2026-11-26-01](2026-11-26-01-pacchetto-b-collaudo-moduli-k2.md)

## Decisioni

- **Proprietario, disco:** i metadati FAT passano in write-behind come in VCACHE di Windows 98 (fx-vcache). Il
  progetto segue Windows 98 in cinque punti:
  - metadati in cache;
  - commit espliciti durevoli;
  - ordine di scrittura riparabile da ScanDisk;
  - unità rimovibili senza write-behind per impostazione predefinita;
  - impostazioni applicate al riavvio.
- **Proprietario, stampa:** Point and Print come Windows 98 (fx-pointprint): criteri di firma 0/1/2 con il valore
  predefinito di Windows 98, driver di stampa Win16 e PE, chiavi di registro di Windows 98. Il progetto è approvato;
  l'implementazione è in corso.
- **Proprietario, Half-Life:** la scelta del driver video viene corretta una sola volta, alla prima esecuzione dopo
  l'aggiornamento. La voce registry-once di `assets/win32/SHIMS.INI` imposta
  `EngineGLDriver=Default`, `EngineType=2` ed `EngineD3DDevice=Default`. Le scelte successive dell'utente restano.
- **Lead, base dei pacchetti:** la base di un pacchetto di aggiornamento è lo stato installato sulla macchina, non
  l'immagine di partenza. Lo stato installato comprende l'immagine, la demo di Quake III differita e la base DOS
  mantenuta. Si genera con `make_update.py build ... --state-out`. Il primo tentativo di upd12v sull'immagine nuda
  (3e43af29) è stato rifiutato per identità diversa dall'installato (cabcc4d8).
- **Lead, nomi dei simboli dei moduli:** gli import dei moduli CKM con nome oltre i 60 byte usano la sezione
  `.ckm.versions_ext`, come le extended modversions di Linux (fx-kmodext). `NOUVEAU61_LINK` resta attivo.
- **Lead, ridimensionamento Win32 (fx-w32resize):** il trascinamento resta gestito dal desktop. Una finestra che
  non risponde si può quindi spostare, come in Windows XP. Il valore predefinito "mostra contenuto durante il
  trascinamento" non cambia.

## Fatti

1. **Build B3:**
   - un import di 61 byte di INTEL.CKM superava il nome di versione dei moduli (60 byte, come `modversion_info`
     di Linux a 32 bit) e fermava la build: risolto con fx-kmodext, 18 moduli collegati e caricati;
   - la shell DOS compilata da sorgente (FreeCOM) richiedeva una nuova qualificazione del fork: eseguita con
     `tests/host/dos/run_unified_file.sh` su H57 (17 avvii).
2. **Panico in B3** (acc-safe-restart-shutdown, eip=0 durante il logon di rete):
   - causa: `network_logon_runtime.inc` (fx-netgaps) creava una `vfs_request` senza `.pause`, e
     `blk_request_wait` chiama `pause`;
   - correzione 649229d24: pausa di 1 ms come `storage_power`;
   - test di regressione in `tests/host/net/test_network_logon.py` su ogni `vfs_request` del kernel che imposta
     `.now` senza `.pause`. Il test fallisce prima della correzione e passa dopo.
3. **upd12u:**
   - build B4 649229d24, smoke 4/4;
   - collaudo: acc-t23 61 PASS / 6 FAIL / 17 NOT_RUN, acc-installers 44/4;
   - pacchetto da 129 MB su upd12t (3af2947b), con la demo di Quake III differita e la base DOS mantenuta
     (UNIFIED.IMG cambiata da fx-batchpause);
   - `make_update.py` (af6b24c72) esclude dalla base SFC rigenerata il catalogo nativo di Setup, che il builder
     copia dopo `stage_sfc`;
   - installato alle 12:25: avvio 84, identità cabcc4d8, 288/292 file più il kernel, moduli K2 caricati;
   - prove automatiche sul dispositivo verdi: timedemo e tasti di Quake III, nuovo file, backspace.
4. **upd12v**, installato alle 15:24 (avvio 86, identità 652ae528):
   - Worms:
     - audio assente perché `Play` sul buffer primario DirectSound veniva rifiutato; ora segue le regole del
       primario di Windows e di Wine;
     - crash a 1024x768 perché la cattura del mouse andava persa alla revoca del lease; ora viene mantenuta
       come in Windows.
   - Half-Life:
     - il launcher avviato dalla shell ottiene il primo piano;
     - il caricamento Glide senza scheda 3dfx viene rifiutato come in Windows;
     - attesa MCI corretta;
     - correzione una tantum del driver video.
   - `ciuki-run` passa gli argomenti come la finestra Esegui.
   - Collaudo mirato 10/10 PASS: accounts, desktop-cd, doom, safe-restart, disinstallazione DOS e Win32,
     InstallShield 5, download a blocchi, ShellExecute su cartella, Jazz2.
5. **Integrato dopo upd12v:**
   - fx-vcache:
     - barriere dell'installer Wise da 7013 a 1, flush da 8275 a 18;
     - controllo del file system pulito dopo la perdita di alimentazione;
     - suite host del file system 94/95 gruppi PASS più diskmgmt; l'unico rimanente era il budget di dimensione
       degli artefatti, portato a 450 MB.
   - fx-b4inst:
     - cache regionale di 250 ms;
     - configure USER nascosto dentro ShowWindow;
     - correzioni di fixture e runner.
   - fx-zipopen:
     - archivi ZIP senza limiti propri di CiukiOS, ZIP64 e lettura a flusso;
     - apertura tramite l'associazione del tipo di file, come Esplora risorse.
   - fx-w32resize: configure ritmati e accorpati durante il ridimensionamento, SIZEMOVE, nessuno stiramento.
   - fx-vcachefix: un processo veniva segnalato come terminato prima del rilascio di immagine, handle e cartella
     corrente. Il difetto c'era già ed è emerso con il write-behind; ora l'ordine è quello di ExitProcess di
     Windows.
   - fx-quiesce: record `writeback drained`; il runner lo attende prima di chiudere QEMU.
   - Documentazione della beta e dieci catture del README su main (bbd274d09).
6. **Collaudo B6** (d1c419921, immagine 2bcc4822):
   - acc-t23 61/6/17;
   - nuovi FAIL di cab-sfx e IExpress: DeleteFile error 5 e RemoveDirectory 170 subito dopo l'uscita del figlio,
     risolti da fx-vcachefix;
   - nuovo FAIL di download-cancel: file temporaneo ancora presente dopo la chiusura di QEMU, risolto da
     fx-quiesce;
   - collaudo interrotto alle 20:14 per l'aggiornamento e il riavvio della macchina host.

## Verifica

- upd12u e upd12v: identità verificate sulla macchina di prova dopo l'installazione.
- Lo stato installato di upd12v è rigenerato in `build/base/upd12v/state.json` (base cabcc4d8, target 652ae528):
  è la base del prossimo pacchetto.
- Le correzioni integrate dopo upd12v sono verificate con le suite host e i casi QEMU indicati; il collaudo
  completo di B6 non è terminato.

## Aperto

- Pacchetto upd12w:
  - lavoro da unire: integrazione f14c6835b più fx-w32wake (risvegli Win32 mirati, latch dell'input del lease e
    del PS/2) e fx-integfix10 (suite host aggiornate);
  - poi build B7 e collaudo completo, acc-t23 e acc-installers.
- fx-guestclock e la nuova calibrazione DOS.
- Lane in attesa che Codex torni disponibile (3 dicembre): ndis, gpuhist, nvvieux, r300, pointprint.
- Problemi aperti:
  - cattura del focus nella stessa applicazione;
  - chiusura DOS con errore di lazy write persistente;
  - risvegli multipli nel poll nativo;
  - fixture NE di `test_kernel_loader`;
  - limite di 64 buffer DirectSound in riproduzione;
  - esattezza della cache regionale da 250 ms.

## Riferimenti

- Microsoft, *Windows 98 Resource Kit*, capitolo sul file system (VCACHE, write-behind, ScanDisk)
- Linux `scripts/mod/modpost.c` ed extended modversions per `.ckm.versions_ext`
- `assets/win32/SHIMS.INI`, `scripts/make_update.py`, `tests/host/net/test_network_logon.py`
