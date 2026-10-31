# Linea Beta: immagine di prova 74f361b1, correzioni della prova e delle calibrazioni DOS

- **Data:** 2026-10-31 12:32
- **Tipo:** integrazione, modifica, verifica, decisione

## Fatti

1. **Immagine di prova del 30 ottobre (richiesta dal proprietario).** È costruita dalla linea Beta `wt/beta-img` `84acc7afc` (integ-beta `35466a4e7` più gli hash wine):
   - immagine standard `bfb587cd…`, con lo smoke verde;
   - immagine hardware `74f361b1…`;
   - ISO di Setup `149dfac2…`.
2. **Problemi della prova su hardware reale** e relative correzioni, tutte integrate su `wt/integ-beta`:
   - **Desktop lento, copia fissa del cursore, mode set che fallisce con EIO.** Dopo una sonda 3D Savage fallita, l'accelerazione restava spenta per tutta la sessione, il cursore hardware congelato e ogni mode set successivo rifiutato. fx-accellost (`9184240c4`) toglie questo latch.
   - **Setup della demo di Quake III che non risponde, CPU all'80–100 %.**
     - Letture: il setup apre, posiziona, legge e chiude l'archivio da 46 MB a ogni accesso, e ogni volta veniva ripercorsa la catena FAT. Con fx-chainwalk round 1 (`87d4551d0`) le descrizioni della stessa identità condividono le run FAT verificate. I round 2–3 (`13f146823`) fanno lo stesso per le riaperture DOS/IFS, per i file frammentati e per la deframmentazione.
     - Scritture: ogni WriteFile costava circa 540 ms (530 chiamate, 302 s in acc-t23 `4dada0fc`), soprattutto CPU del kernel. Con fx-w32write (`2414690e4`) la cache dei blocchi tiene gli slot sporchi in liste proprie, e una WriteFile fino a 128 KiB è una sola transazione FAT.
   - **Rumore nel log su disco.** Con fx-t23noise round 1–2 (`663d857d7`, `aa9abfe78`) attendono solo le statistiche elencate, per al massimo 10 s, e i metadati restano entro 10 s dai dati.
3. **Regressione dell'avvio e correzione.**
   - L'immagine della linea Beta `f3fbac42` andava in panic all'avvio con `vmm: no page for kernel table 1016`.
   - Causa: la BSS del kernel era cresciuta di 204 KiB per la finestra di settori FAT incorporata in ogni `struct blkdev`, e le tabelle del kernel non stavano più sotto i 16 MiB.
   - Correzione: la finestra viene allocata solo per i provider DOS logici (`8ae7bf11a`).
4. **Difetti trovati dalle calibrazioni DOS, corretti:**
   - **fx-irqstack (ESPFIX, `3643167fa`).** Un IRET verso uno stack ring 3 a 16 bit lasciava la metà alta di ESP. Gli handler IRQ dell'Apogee Sound System (Duke Nukem 3D, Shadow Warrior, SNDSETUP di Rise of the Triad) andavano in fault. Ora ESP viene preparato con il selettore GDT 58h prima dell'IRET.
   - **fx-dpmi21 (`eb824a980`).** INT 21h in modo protetto viene tradotto secondo le MS-DOS API Extensions for DPMI Hosts 0.04, così Borland RTM (Jazz Jackrabbit) riceve selettori validi per InDOS, SDA e PSP.
   - **fx-cdslash (`f7ca652b7`).** CHDIR verso un percorso che termina con la barra inversa (`C:\JAZZ\`) lascia il guest in `C:\JAZZ`.
   - **MPU-401 UART-only (`61755ffb4`).** Ogni byte di dati va all'uscita MIDI, come la porta MPU della SB16 e `mpu401=uart` di DOSBox. Il record `[vm-audio] mpu` (`d472a6661`) descrive il traffico MPU quando 256 accessi passano senza note-on. Il primo record di attività General MIDI (`b7e8743ee`) ora compare a ogni avvio.
   - **fx-keyhold (`4a7408202`, `416d53c0e`).** Il rilascio di un tasto aspetta 120 ms di tempo del VM dopo che il guest ha letto la pressione, così Cosmo vede i tasti anche su un VM rallentato.
   - **fx-egablank (`38c6e4117`).** Un trasferimento BIOS VGA a schermo intero scrive solo ciò che il servizio ha cambiato. Un page flip o una dissolvenza della palette non lasciano più il VGA senza modo valido.
   - **fx-biomquit (`3e040ec8c`).** Una finestra EMS non mappata mostra la memoria bassa del VM. Il rilascio di un handle copia prima lì i byte della finestra mappata (uscita di Bio Menace).
   - **fx-modex (`25db69bee`).** INT 10h in modo protetto (palette, stringhe) passa dal buffer di trasferimento DPMI, così i colori di Jazz Jackrabbit sono corretti. Lo scorrimento a passi di 4 pixel del pel panning in 256 colori è una deviazione nota di QEMU (`d0c2e2535`).
   - **fx-dosvm-beta1 (`364c81846`).**
     - Le letture DOS non finiscono più in INT 24h per la lentezza dell'host o del VM.
     - Il C: privato tiene i suoi ultimi due settori FAT. Una lettura a freddo vicino alla fine di un file da 26 MB scende da 12.723 a 50 letture FAT (fault di lettura di Shadow Warrior).
     - Il tempo speso negli interrupt software conta per il PIT. In un ciclo INT 33h, IRQ0 passa da 77 a 559 al secondo (musica OPL di Keen 4).
     - Ogni byte di tastiera arriva una sola volta e in ordine, anche attraverso i cambi di focus e di schermo intero.
     - INT 21h/31h mantiene residente un client in modo protetto (Jazz).
     - 0500h riporta 64 KiB in meno della memoria libera, così l'ultima allocazione di Terminal Velocity ci sta.
   - **fx-dosreveal (`28a0416e0`).** Una finestra DOS il cui programma gira ma non ha ancora disegnato dopo 60 s viene mostrata invece di fallire.
5. **fx-tfleak (`d7dcc8006`).**
   - **Il difetto.** Duke Nukem 3D usciva a metà livello con `[dpmi] exception n=01` a profondità 0 (calibrazione `5dd86ddd` su `847d5a3b`). Il punto è `TS_SetTaskRate` dell'Apogee Sound System, che tiene l'immagine dei flag (`pushfd; pop eax; cli`) in ESI attraverso due chiamate con la propria coppia CLI/POPFD. Con IRQ 0 pendente, il limite F3-15 riattivava l'IF virtuale dentro la regione. Il CLI interno armava allora una nuova immagine e dimenticava quella in registro, e il TF del monitor arrivava al client.
   - **La correzione:**
     - un'immagine dimenticata con il TF ancora dentro lascia un token che reclama un passo non posseduto entro 1 s;
     - l'ingresso di IRQ e callback ritira un'immagine caricata prima di salvare il frame;
     - un PUSHF eseguito a passo toglie il TF dalla copia;
     - un client che si esegue a passo tramite i propri frame di eccezione conserva i propri passi.
   - **Test host.** `dosvm_tfleak_test.inc` dà 24 fallimenti su 44 sul codice precedente e 0 su 44 con la correzione.
   - **Contratto.** L'emendamento del contratto DPMI è accettato con la finestra dei token di 1 s.
6. **Autotest su hardware reale (fx-selftest2, `b4bd6949e`).** L'autotest controlla le funzioni di base che un OS funzionante deve mantenere. Su QEMU i controlli `desktop.frame_time` e `system.idle` vengono saltati con motivo `emulator`; la lista di acceptance comprende i 40 controlli (`57079b827`).
7. **Calibrazioni DOS.**
   - **Installazioni:** 20 titoli su 20 promossi.
   - **Gameplay promosso o ricollegato all'immagine:** DOOM, Heretic, Blake Stone, Hexen, Bio Menace, Quake (musica registrata come CD audio), Descent e Commander Keen 4.
   - **Runner:** il client QMP ritenta EAGAIN entro la scadenza della risposta invece di interrompere la run (`5e8ac747a`).
8. **Durabilità del journal (fx-copyrace).**
   - **Controllo H57** (`5d8a963e5`). Prima del replay controlla i byte committati del journal e verifica che il replay sia completo. Così ogni ricorrenza viene classificata: guasto della memoria dell'host, bug del journal, oppure bug di FAT/IFS.
   - **La recidiva.** Nella catena di beta-img5, `hard-cap-2048` riporta `changed_bytes=0` (journal integro) e `validated=3594752` su `committed=12610560`. Il replay si ferma alla frontiera di un evento `lazy-defer reason=capacity`.

## Decisioni

- **Obiettivo della Beta (proprietario, 30 ottobre 2026).** La 1.0 Beta deve funzionare al pari di un sistema operativo completo. Le funzioni di base hanno la precedenza sulle nuove funzioni, e l'autotest su hardware reale le verifica automaticamente.
- **Attribuzione di fx-copyrace ritirata.** Alle 08:43 del 31 ottobre le due ricorrenze precedenti erano state attribuite a un guasto della memoria dell'host. Il caso `hard-cap-2048` è invece un bug del journal o del replay, secondo la classificazione del controllo stesso, quindi quell'attribuzione è ritirata. La prossima immagine resta bloccata finché il difetto non è corretto. Ipotesi in esame: il marcatore CSCOM di un batch congelato porta `previous` e il digest del momento del congelamento, mentre un drain di capacità o un commit sincrono fa avanzare la frontiera.
- **Emendamento fx-tfleak accettato.** Resta un limite documentato: il primo passo di un client che imposta il TF con il proprio POPF, mentre un'immagine è armata o un token è recente, viene preso dall'host. Nessun gioco calibrato si esegue a passo da solo.
