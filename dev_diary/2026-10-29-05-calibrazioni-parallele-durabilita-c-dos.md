# Calibrazioni DOS in parallelo, durabilità del C: dei programmi DOS, correzioni dell'acceptance 11b

- **Data:** 2026-10-29 23:44
- **Tipo:** modifica, verifica, decisione

## Fatti

1. **Blocco dell'intero ospite con Quake III (acc-quake3).** Era un ciclo nella coda dei pronti dello scheduler.
   - `priority_update` ricollegava un task scelto da `rq_pop`: in quel momento è ancora `T_READY` ma è già scollegato dalla coda.
   - La correzione (`535a79ae3`) ricollega solo i task davvero in coda (`rq_linked`).
   - Test di regressione: `producer_dispatch_relink_test` in `tests/host/kernel_latency_test.c`.
2. **Altre correzioni del round 3 sull'integrazione 11b:**
   - **VGA:** la verifica dei registri VGA a schermo intero legge solo il Misc Output (`9924106bf`). Su QEMU 3C3h non è leggibile; fx-acc3fix aggiunge la capacità `readable_enable` del bus.
   - **Spegnimento:** con EBUSY il coordinatore di logon riprova ogni 250 ms, fino a 5 s, e controlla con QUERY che lo spegnimento avanzi (`48c3ff2f8` e fx-acc3fix).
   - **CD Player:** chiude senza segnalare errori MCI e apre di default la prima unità (`d5a8cac15`, `4aec83cb0`).
   - **Autotest:** il controllo "SKIP senza motivo" è passato a `finish()`, e `desktop.start` riporta i tempi della sessione (`70a2e6832`).
   - Con l'immagine `89c2f278…` l'autotest passa e il blocco di Quake III non si ripete.
3. **fx-acc-round4 (`5ec00bf56`, emendamento 1 `d4e59cf14`).**
   - Le modifiche all'elenco finestre di w32srv vengono salvate dopo 2 s, come Windows 98 fa invecchiare le scritture del registro. Prima la fase delle scorciatoie dell'installer di Quake III aspettava due svuotamenti dell'intera unità per ogni modifica.
   - Il menu Programs unisce la cartella Start Menu personale.
   - Dalla revisione Codex (emendamento 1):
     - uno svuotamento fallito trattiene la chiusura ordinata;
     - `RegFlushKey` garantisce solo gli hive del registro;
     - l'attesa di 250 ms di un present è una scadenza in tempo trascorso;
     - i gruppi di Programs con lo stesso nome vengono uniti.
   - Il lead ha rieseguito i test con il rilevamento dei leak: broker 4, registro 19, Programs 8, acceptance e user32 72, display 24, script dosvm. Tutti verdi.
4. **fx-w32audio (`f1f1f83fc`).**
   - Il worker audio Win32 si sveglia per eventi (riempimento, timer, cambi di stream) invece di interrogare ogni millisecondo.
   - Nel modello, la sua quota di CPU scende dal 37–60 % al 12–13 %.
   - La revisione Codex ha trovato due problemi:
     - le soglie del produttore f1-101 (1.536/1.792 frame) non sono raggiungibili con una coda di 512 frame;
     - alla priorità 2, il replay sotto carico dà 112 interruzioni in 43 s.
   - L'emendamento 1 è implementato: obiettivi raggiungibili per ogni produttore e priorità 15, come i thread di mixing di Wine 10.0. Codex riporta zero interruzioni nei 272 casi di clock e nel replay sotto carico. La verifica del lead con il rilevamento dei leak è in corso.
5. **Ridenominazione.** L'opzione di spegnimento è "Restart in CiukiDOS mode" (`e9b05a262`).
6. **Calibrazioni degli installer DOS (20 titoli).**
   - **La staging sul disco annidato non è possibile.** Il vero `UNIFIED.IMG` è troncato: il file è di 54.607.872 byte, mentre la partizione termina a 134.217.728. Inoltre, dopo fx-dosc il C: del desktop è la base più il journal per utente.
   - **Supporti e estrazione (fx-calstage).** I supporti vanno in `D:\SYSTEM\MEDIA\<ID>`, e l'estrazione legge `dos_games.desktop_c()`, cioè base più journal.
   - **Primo lotto in parallelo** (immagine `89c2f278…`): nessun albero installato. I journal contenevano pochi dati committati, per esempio descent 68.608 byte e duke3d 282.624.
   - **Prima causa:** si committava solo al flush del provider o al sigillo, quindi l'arresto forzato perdeva l'installazione.
   - **Seconda causa:** una scrittura DOS di più di qualche KB su C: rende il volume in sola lettura. Il seriale riporta `[storage] readonly reason=transaction_durability`, poi `write_error`. In `cache.c` `barrier()` marca `durability_lost` anche per la scadenza della richiesta stessa, e `fat.c` `transaction_durable()` revoca il gate di scrittura per ogni errore diverso da EROFS. La scadenza è quella della richiesta INT 21h, cioè `DOS_FILE_BUDGET_US` = 2 s.
   - Con duke2 lanciato da solo, senza altri ospiti, la copia di 1 MB fallisce allo stesso modo: il guasto non dipende dal carico.
7. **Requisiti degli installer, ricavati dalle esecuzioni** (step file committati in `ab710e311`):
   - gli installer ZIP-SFX Apogee/3D Realms rinominano il proprio archivio nella cartella sorgente, quindi i supporti vengono copiati in `C:\MEDIA\<DIR>`;
   - un comando per passo, perché il buffer BIOS da 15 tasti trabocca;
   - Descent ha un prefisso `C:\` fisso;
   - De-ICE chiede unità, percorso e conferma;
   - BLASTER è impostato con I7;
   - ogni sequenza termina con EXIT. Lo strumento conta come completo un arresto ordinato dopo l'EXIT finale: motivo di stop 0, pulizia senza perdita di dati, journal sigillato.
8. **fx-dosc-commit (`2d52088d2`, nell'integrazione 11b `4426be3ce`).**
   - Le scritture di un programma DOS su C: vengono committate circa 3 s dopo l'ultima scrittura.
   - Vengono committate subito alla chiusura DOS o FCB di un file scritto e alle chiamate INT 21h 0Dh, 68h e 6Ch con commit.
   - Il lead ha rieseguito con il rilevamento dei leak: salvataggi persistenti, C: del desktop 13, identità DOS 487.507 controlli, sezione dosvm. Tutti verdi.
   - La revisione Codex ha trovato due P1, assegnati all'emendamento 1:
     - i commit espliciti girano ancora sotto il budget di 2 s della richiesta DOS;
     - lo svuotamento pigro può committare un aggiornamento FAT incompleto (una sola copia della FAT scritta).
9. **fx-dosfit (`d12e6169b`, nell'integrazione 12).**
   - La finestra DOS ridotta ad "Adatta" usa un filtro a copertura d'area da 480 a 452 righe, in aritmetica intera, così `=`, `.` e `:` restano leggibili. 100 % e 125 % restano invariati.
   - La revisione ha trovato che la normalizzazione VESA 800×600 scarta ancora righe e colonne prima del filtro; è assegnata all'emendamento 1.
10. **Integrazione 10.**
    - Build `9dd8a64f…`; suite render3d e gl verdi.
    - Lo smoke è fallito solo per la scadenza monotona dell'host, con 5 ospiti QEMU attivi; tutti i predicati di avvio sono passati.
    - f7-bgqual: 9 famiglie 3D verdi su 10; il test Radeon ha un fallimento in esame.

## Decisioni

1. **Calibrazioni in parallelo** (proprietario, 2026-10-29). Le calibrazioni QEMU indipendenti girano 6 alla volta, ognuna in uno scope da 1,5 GiB.
   - Ogni calibrazione tiene uno slot del runner (`SLOT_MAX` 8).
   - Il budget degli artefatti è di 2 GiB per slot.
   - La pulizia salta le esecuzioni attive.
   - Non si ricostruisce un'immagine su cui poggiano overlay in uso.
2. **Nome della modalità DOS** (proprietario, 2026-10-29). La modalità DOS di CiukiOS si chiama "CiukiDOS mode" e mai "MS-DOS mode", perché non è il DOS di Microsoft.
3. **Durabilità del C: dei programmi DOS**, sul modello di VCACHE di Windows 98.
   - Commit pigro entro circa 3 s: l'intervallo è una politica di CiukiOS.
   - Commit sincroni alla chiusura e alle chiamate di commit, come il default documentato da Microsoft (KB 247485).
   - Sigillo a ogni arresto ordinato.
4. **Una scadenza o una cancellazione di richiesta non è un guasto del dispositivo** (direttiva fx-wgate, in corso). Non revoca il gate di scrittura, non marca la durabilità come persa e non fa fallire il journal DOS. Solo un errore del dispositivo lo fa. Si verifica tutta la classe dei punti in `src/kernel/fs/` e `src/kernel/vm/`.
5. **Supporti delle calibrazioni.** I supporti degli installer stanno sulla vista D: di sola lettura.
   - I titoli il cui installer rinomina i propri file li copiano prima su C:, come un utente con un archivio shareware scaricato.
   - I casi di installazione dell'acceptance si allineano al `promote` delle calibrazioni riviste.
