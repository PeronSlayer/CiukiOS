# Pacchetto upd12z: cartelle compresse come Windows XP, tastiera di Files come Esplora risorse, unità come Windows, installazione e misure dell'apertura di Files

- **Data:** 2026-11-30 / 2026-12-01
- **Tipo:** decisione, integrazione, correzione
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`, linea del pacchetto upd12z da 5a3217d68 a a1dfde05d
- **Stato:** completato (upd12z installato sulla macchina di prova)
- **Completa:** [2026-11-30-01](2026-11-30-01-upd12x-upd12y-tasto-bloccato-files-come-esplora-risorse.md)

## Decisione del proprietario

- 2026-11-30: tutto ciò che è in lavorazione entra in upd12z. Il pacchetto si ritarda invece di rimandare
  correzioni finite a un pacchetto successivo.
- Esauriti gli account dei lane, il lead completa da solo i round rimasti (explorerkeys r2, integfix11 r2,
  explorerperf r6), uno alla volta.

## Contenuto di upd12z (su upd12y, identità cda2702e)

| Lavoro | Commit | Contenuto |
| --- | --- | --- |
| fx-stuckfire r1-r2 | 9ca7a7e94, 6132a2380 | rilasci persi al ritorno a schermo intero, risincronizzazione degli stati Shift/Ctrl/Alt/Bloc come il VKD |
| fx-explorerperf r1-r6 | b73435d10 ... a1df5a478 | velocità di Files, cartelle compresse scrivibili come Windows XP |
| fx-explorerkeys r1-r2 | 4f945d270, 0e242eb62 | tastiera di Files come la *Windows 98 Keyboard Guide* |
| fx-integfix11 parte 2 e r2 | 499539b62, a594032c3 | suite host riallineate, rilascio dello stato wined3d, risveglio dello scrittore differito |
| fotogrammi italiani | f97b2f0f9, 88fa6d113, cdf4ee41b | 70 fotogrammi del pulsante Start, 5 fotogrammi ZIP, Registratore di suoni nella Guida e Controlli avanzati del Volume dopo fx-itterms, riesaminati |
| fx-winunits2 | dfe8989a2 (unito in 8c392a250) | dimensioni in KB/MB/GB come Windows in tutte le finestre con quantità di dati; byte esatti raggruppati dove Windows 98 li mostra |
| Combinazioni risparmio energia | dfe8989a2 | intestazioni delle colonne su due righe come Windows 98 SE |
| revisione italiana del Pannello di controllo | dfe8989a2 | nomi e descrizioni di Contrasto elevato tradotti, nomi del fuso orario in vigore come Windows 98 SE, coda di stampa in KB/MB, separatore decimale dell'utente |

## Decisioni del lead

### Cartelle compresse (fx-explorerperf round 4-6)

- **Fonti:** PKWARE APPNOTE.TXT (4.4.4 bit 11, Appendice D, 4.4.6, 6.1); Microsoft KB 306531; documentazione
  Win32 di SHFileOperation e del rendering differito degli appunti.
- Un lettore di un formato differito degli appunti aspetta il proprietario, fino ai 30 s di Windows; la coda dei
  messaggi durante l'attesa arriva a 10.000 come `USERPostMessageLimit`, oltre si scarta e si conta.
- Il trascinamento fuori da un archivio mostra subito l'immagine; l'estrazione parte quando la destinazione chiede i
  dati, con la finestra di copia.
- Le cartelle compresse sono scrivibili come in Windows XP: elimina, rinomina, nuova cartella, incolla e rilascio,
  Invia a > Cartella compressa, Nuovo > Cartella compressa. L'archivio si riscrive accanto a sé e si sostituisce con
  una sola rinomina; un'aggiunta piccola si accoda in una sola scrittura senza toccare i byte esistenti.
- Nomi nella code page OEM 437 quando bastano, altrimenti UTF-8 con il bit 11.
- Aggiungi password / Rimuovi password / Password necessaria con la cifratura PKWARE tradizionale.
- Nessun Annulla per le modifiche agli archivi, come Windows XP.
- Trascinamento tra cartelle dello stesso archivio: spostamento in una sola riscrittura, niente estrazione.
- **Differenza da Windows XP:** un rilascio su un'icona .zip del desktop apre una finestra di Files sulla cartella
  dell'archivio, che comprime con la finestra di avanzamento. Il desktop di CiukiOS non contiene il compressore ZIP.

### Tastiera di Files (fx-explorerkeys round 2)

- Invio apre tutti gli elementi selezionati, senza limiti, come Windows 98.
- I tasti premuti durante il caricamento di una cartella si conservano fino a 10.000, il limite della coda di Windows.
- Una cartella appena aperta non ha un elemento con il focus (come `nFocusedItem = -1` del ListView di Wine): nessun
  rettangolo tratteggiato finché non si usa la tastiera.
- Nel lettore musicale le frecce sinistra/destra tornano a spostare il brano: nelle viste Dettagli e negli alberi non
  sono più tasti di navigazione della lista.

### Scrittura differita (fx-integfix11 round 2)

- Il superamento del limite dei dati sporchi sveglia lo scrittore differito senza un checkpoint ordinato mentre un
  gruppo di scritture è aperto, come lo scrittore pigro di VCACHE in Windows 98. I checkpoint restano al limite di
  1 MiB di dati inizializzati, all'età, alla richiesta esplicita e al doppio del limite.

### Unità di misura (fx-winunits2)

- **Fonti:** Wine 10.0 `dlls/shlwapi/string.c` (tabella `bfFormats` di `StrFormatByteSizeW`); Microsoft KB 245436;
  le finestre di FORMAT e della pagina Proprietà di un'unità di Windows 98.
- Il formattatore comune passa all'unità successiva a 1000 come shlwapi: 1.024.000 byte sono 0,97 MB, 1016 MB sono
  0,99 GB; i valori si troncano.
- Il separatore decimale viene dalle Impostazioni internazionali dell'utente anche nei programmi che restano nel locale
  C (desktop, Pannello di controllo, Accessori, NetSurf, terminale): nuova funzione `__ciuki_user_decimal_point()` in
  libciuki, usata solo dai programmi su newlib.
- Finestre di copia, spostamento ed estrazione, velocità, download di NetSurf, Pulizia disco, Visualizzatore rapido,
  Visualizzatore log e dati di gioco usano il formattatore. Proprietà di file e cartelle, pagina dell'unità,
  Formattazione e Backup mostrano i byte esatti raggruppati come Windows 98 ("1,30 KB (1.340 byte)",
  "102.400 byte  100 KB"); prima la pagina dell'unità mostrava "0 MB" per 100 KB.
- Restano in byte o in unità tecniche: i campi tecnici, l'output del terminale e di SSH, la dimensione degli oggetti
  di WordPad.

### Revisione dei fotogrammi italiani del Pannello di controllo

- I 236 fotogrammi italiani del Pannello di controllo non erano stati ripinnati dopo fx-itterms: il test si fermava
  prima, al controllo di layout dell'etichetta di Risparmio energia. Revisione visiva di tutte le pagine; difetti
  trovati e corretti:
  - **Contrasto elevato**: in Accessibilità e nella procedura guidata i nomi delle combinazioni e le descrizioni dei
    colori restavano in inglese; ora si cercano nel catalogo del desktop, come in Proprietà - Schermo.
  - **Fuso orario corrente**: mostrava i nomi inglesi del registro. Windows 98 SE italiano li traduce (`Std`/`Dlt` di
    `timezone.inf`, per esempio "ora solare Europa occ."); il catalogo del Pannello di controllo porta i 78 nomi,
    62 dai supporti e 16 nello stesso stile per le zone che Windows 98 non ha.
  - **Coda di stampa**: la colonna Dimensione mostrava i byte e lo Stato "(0/4096)"; ora StrFormatByteSize e
    "inviati/totale" durante l'invio nella colonna Dimensione, come la coda di stampa di Windows; colonna "Stato".
  - **Separatore decimale dell'utente** anche nei ritardi di FiltroTasti, nel Registratore di suoni, nei margini di
    Imposta pagina e nella dimensione dei SoundFont MIDI.
- Sei fotogrammi italiani del Controllo volume, stantii dallo stesso cambio di termini, riesaminati e ripinnati.
- Resta da correggere: la procedura guidata Accesso facilitato scrive "0 dpi" quando non legge le impostazioni.

### Combinazioni risparmio energia

- Il termine "Alimentazione da rete elettrica" (fx-itterms) non stava nella colonna di 150 pixel. In
  `powercfg.cpl` (finestra 100) di Windows 98 SE italiano le intestazioni delle colonne sono testi statici su due
  righe (52x17 unità di finestra, SS_LEFT): CiukiOS usa la stessa disposizione in tutte le lingue, allinea in alto
  un'intestazione di una riga e sposta sotto le righe dei timer.

## Verifiche

- **upd12z di ripiego** (senza fx-winunits2; immagine ba6878936f7d4552, commit cef698fb3): avvio di prova 4/4, primi
  casi 5/5, acc-t23 65 PASS / 2 FAIL / 17 NOT_RUN, acc-installers 47 PASS / 1 FAIL. I fallimenti sono gli stessi di
  upd12y: fotogramma di gioco di Shadow Warrior e Raptor, uscita dell'installatore ghost-studio (1200 s, uguale dal
  27 novembre). NOT_RUN: calibrazioni IPX e installatori in sospeso, dati di Quake III inviati a parte.
- **upd12z completo** (immagine fd97d00ff33928ff, commit 640d9a24d): suite host della linea del pacchetto e di
  fx-winunits2 verdi sull'albero integrato (i quattro test che leggono i payload del desktop dopo la build);
  avvio di prova 4/4, primi casi 5/5 (Duke3D, DOOM, Keen 4, CD del desktop, Wolf3D). Pacchetto `upd12z.cup`
  38.495.966 byte, 82 file (70 patch), base upd12y cda2702e verificata, identità di destinazione 9f9f77ea.
- Fotogrammi ripinnati dopo revisione visiva in inglese e italiano:
  - `zip-encrypted` inglese: l'archivio protetto si apre e mostra i nomi, come Windows XP;
  - `fx-ntfswrite-r4-tints` e cinque fotogrammi ZIP italiani: manca il rettangolo del focus sulla prima riga, effetto
    della regola della cartella appena aperta; confrontati con i fotogrammi del ramo;
  - Files (estrazione, trasferimenti, Proprietà dell'unità, finestra di trasferimento del desktop): dimensioni in
    KB/MB/GB e byte esatti come Windows 98;
  - Pannello di controllo: 316 fotogrammi (236 italiani stantii da fx-itterms, Risparmio energia, Stampanti, MIDI,
    Contrasto elevato); Controllo volume: 8 fotogrammi italiani; Guida: Registratore di suoni.

- **Collaudo completo di upd12z** (immagine fd97d00ff33928ff): acc-t23 63 PASS / 4 FAIL / 17 NOT_RUN, acc-installers
  47 PASS / 1 FAIL. Fallimenti noti come upd12y: fotogramma di gioco di Shadow Warrior e Raptor, uscita
  dell'installatore ghost-studio. Due fallimenti nuovi rispetto all'upd12z di ripiego, tra due immagini che
  differiscono solo nelle applicazioni (nessuna modifica a kernel e VMM):
  - `acc-dos-games` (Warcraft II): l'Alt+Invio del test è arrivato durante il passaggio dal modo 3 al modo VESA
    101h; la VM non si è fermata entro `FS_PARK_MS` (250 ms) con sei QEMU in parallelo e, come prevede il
    modello del display (`docs/design/display-driver-model.md`: "a park timeout keeps the VM suspended"), è
    rimasta sospesa nella finestra. Ripetuto da solo: PASS.
  - `acc-install-cosmo`: fallisce anche da solo. L'installazione e la configurazione audio si completano; la
    sequenza calibrata a tempi fissi del passo `sound-setup` arriva una schermata avanti (la schermata
    "A game by" avanza da sola al titolo), l'Invio sul menu principale avvia una partita e Q/Y non tornano al
    DOS. Difetto della calibrazione (`expectation: null` su tutti i passi), non del prodotto.
- **Installazione**: pacchetto `upd12z.cup` installato via SSH l'1 dicembre alle 09:39 (avvio 99), identità
  9f9f77ea, build 640d9a24d356 senza modifiche locali, conferma riuscita, ripristino della versione precedente
  disponibile. Stato installato per il prossimo pacchetto: `build/base/upd12z/state.json`.
- **Prova sulla macchina di prova** (`ciuki-areatest run only=shell.files_folder_change`): parte funzionale
  superata (avvio di Files 291 ms, finestra completa 558 ms, entra/su/indietro 20-21 ms, chiusura 221 ms;
  cattura con dimensioni in KB come la vista Dettagli di Windows). Il controllo fallisce per l'animazione di
  apertura: 46 fotogrammi al secondo (minimo 50; 9 su upd12j), fotogramma più lungo 37,9 ms, avvio
  dell'animazione 226 ms dopo il primo fotogramma del programma. `core.logon_motion` fallisce come dalle
  prime prove: fotogramma più lungo 50 ms (soglia 20 ms; 470-540 ms da upd12r a upd12t).

## Misure dell'apertura di Files sulla macchina di prova

Dal log di rete dell'avvio 99: dal clic alla finestra mostrata 925 ms.

| Fase | Durata | Dettaglio |
| --- | --- | --- |
| avvio del processo | 297 ms | creazione e lettura dell'eseguibile (2,7 MB) 241 ms |
| primo fotogramma del programma | 401 ms | preparazione di deskui 308 ms (widget 59 ms, di cui barra degli strumenti 50 ms; lettura della cartella nel thread 113 ms), disegno 71 ms, copia 19 ms |
| comparsa | 226 ms | preparazione dell'animazione 206 ms con il dispositivo 3D chiuso (la calibrazione 3D è venuta dopo, apertura 89 ms) |

Il modello della macchina di prova (`deskaccel_test.c`, `animsmooth`) prevede per la stessa apertura 13 fotogrammi
a 63 fps e non conta il tempo di preparazione (`prep_us=0`); la sua finestra non porta i 1,7 MB di pixel che Files
invia con il primo fotogramma.

## Da fare

- Animazione di apertura: scomporre i 206 ms di preparazione sulla macchina di prova e ridurre i passaggi
  software sull'intera finestra (obiettivo: almeno 50 fotogrammi al secondo e avvio entro un refresh).
- Ricalibrare l'installatore di Cosmo con attese sulla schermata (titolo, menu principale) invece dei tempi fissi.
- Procedura guidata Accesso facilitato: "0 dpi" quando le impostazioni non si leggono.
