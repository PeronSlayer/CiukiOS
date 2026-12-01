# Files residente come Esplora risorse di Windows 98, priorità dell'animazione dall'inizio, pacchetto upd13

- **Data:** 2026-12-01
- **Tipo:** decisione, integrazione, correzione, prova QEMU
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L` da a1dfde05d a db61cc279
- **Stato:** completato (upd13 installato sulla macchina di prova); l'autotest completo è nella voce successiva
- **Completa:** [2026-12-01-01](2026-12-01-01-upd12z-cartelle-compresse-tastiera-files-unita-windows.md)

## Decisioni del proprietario

- 12:41: Files resta in memoria dopo la prima apertura e ogni nuova finestra di cartella si apre nello stesso
  programma, come Esplora risorse di Windows 98 (proposta B, dopo la misura dei 925 ms dell'apertura di Files su
  upd12z).
- 13:00: tutto il lavoro su Files va in un pacchetto appena finito, senza aspettare altri lavori.
- 14:25: il pacchetto si installa direttamente sulla macchina di prova; dopo l'avvio va fatto l'autotest completo di
  tutte le funzioni, con la registrazione di ogni irregolarità, anche grafica.

## Fonti

- Raymond Chen, *The Old New Thing*, 25 marzo 2011: una richiesta di finestra di Explorer passa alla copia di
  Explorer già in esecuzione, e la copia lanciata termina.
- ReactOS `dll/win32/browseui/desktopipc.cpp`: `SHCreateFromDesktop` consegna la richiesta al processo del desktop
  (`WM_EXPLORER_OPEN_NEW_WINDOW` con un pacchetto in memoria condivisa); `SHOpenFolderWindow` apre ogni finestra in un
  thread con il proprio ciclo di messaggi.
- Microsoft, *Windows 2000 Registry Reference*, DesktopProcess: i componenti di Explorer sono thread di un solo
  processo `Explorer.exe`.

## Files residente (fx-filesresident)

- Il desktop avvia il primo Files per una finestra di cartella come processo residente della sessione. Il kernel
  passa nei messaggi solo superfici e capi di pipe anonime, mai un capo di canale (`channel.c pipe_attachment`).
  Per questo Files eredita all'avvio, con le mappature dello spawn, la connessione di controllo (fd 4) e 8 canali di
  scorta per le finestre (fd 5–12), con l'argomento `--host-fds=4,5,8`.
- Le aperture di cartella successive (nessun argomento, percorso o nome di cartella speciale, `--select`, `--explore`,
  `--open`) arrivano al processo residente: il desktop ammette un canale di scorta come connessione di quel processo e
  invia `FOLDER_WINDOW` (codice 140) con gli argomenti e il numero del canale. A scorta esaurita il residente esce dal
  ruolo e chiude con l'ultima finestra; il lancio successivo avvia un nuovo residente.
- Il residente esce dal ruolo all'inizio di disconnessione, riavvio, spegnimento e modalità CiukiDOS, e quando
  cambiano risoluzione, tastiera, fuso orario, formati, lingua o percorsi del profilo. Un nuovo lancio avvia un
  processo nuovo.
- Le altre modalità di Files (Proprietà, Trova, strumenti disco, azioni sui file, autotest) restano un processo per
  finestra. Lo stesso vale per gli scenari scriptati e i banchi di prova, che lanciano senza il lanciatore in
  background.
- **Differenza da Windows 98:** un solo thread di interfaccia serve tutte le finestre del processo
  (`du_windows_wait`). libdeskui ha stato di processo e i programmi nativi non hanno TLS del compilatore. Il lavoro
  lento resta sui thread esistenti (cartelle, icone, copie, ZIP). Se una finestra occupa il thread di interfaccia, le
  altre del processo aspettano la fine di quel turno.
- Il trasporto degli appunti resta sulla finestra aperta da più tempo. Alla sua chiusura i formati differiti vengono
  resi (come WM_RENDERALLFORMATS) e il trasporto passa alla finestra più recente.
- Con Files residente, un pacchetto che sostituisce `/Programs/files` lo trova in uso e chiede il riavvio, come la
  sostituzione di Explorer in Windows.

### Difetti trovati dal collaudo QEMU `acc-files-resident` e corretti

1. Il primo progetto passava capi di canale nei messaggi: la prima finestra perdeva la connessione (`EBADF`).
   Sostituito con i canali ereditati.
2. La connessione di controllo occupava uno slot client e spostava la numerazione degli slot attesa dai test di
   avvio. Ora il desktop tiene solo il proprio capo in invio, prende il PID dal risultato dello spawn e dimentica il
   processo quando lo raccoglie.
3. Files scartava in silenzio ogni finestra instradata: controllava il testo degli argomenti sull'intero blocco e
   `desk_utf8_valid` rifiuta i separatori NUL. Ora controlla parola per parola e registra ogni rifiuto.

## Priorità dell'animazione dall'inizio (fx-animprep)

- Su upd12z (avvio 99) la preparazione dell'animazione di apertura di Files è durata 206 ms, alla priorità
  ordinaria del desktop, mentre il processo Files si avviava allo stesso livello. Il desktop ora chiede la priorità dei
  fotogrammi quando l'animazione parte, non dal primo turno di movimento.
- Non adottato: presentare la fine di questa apertura come righe invece che dalla memoria video. Nel modello host il
  fotogramma finale passa da 8,4 a 21,7 ms e supera il periodo di aggiornamento. Il caricamento a fette durante il
  movimento resta da fare.

## Verifiche

- Suite host: desktop (49 test, comprese la simulazione completa e il modello nativo), toolkit (52), Files
  (explorerperf, tasti, prestazioni, cartelle grandi), accelerazione del desktop (9), apertura (2), appunti, modello
  finestre, raccolta log, ABI (du_window 10104 byte), opcode unici, cataloghi, classificazione del layout nativo,
  protocollo del client Telegram privato.
- QEMU su immagine d8d1929a (commit db61cc279): smoke 4/4; `acc-files-resident`, `acc-desktop-cd`, `acc-accounts`,
  `acc-safe-restart-shutdown` PASS. Tempi dal clic alla finestra in `acc-files-resident`:

  | Apertura | Tempo |
  | --- | --- |
  | primo Files, avvio del processo | 800 ms |
  | seconda finestra nello stesso processo | 449 ms |
  | terza, dopo la chiusura di tutte le finestre | 370 ms |

## Pacchetto upd13

- `upd13.cup` su upd12z (identità 9f9f77ea): 56 file, 50 patch, 13,6 MB, identità di arrivo ad159f19.
- Installato sulla macchina di prova alle 18:03, avvio 101, identità ad159f19, versione
  1.0.0-beta.1+build.db61cc279c2c.
- Il collaudo completo `acc-t23` e `acc-installers` su QEMU prosegue in parallelo.
