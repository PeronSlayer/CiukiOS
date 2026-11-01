# Linea Beta: integrazioni del 31 ottobre e della notte, immagine img6, memoria convenzionale CiukiDOS

- **Data:** 2026-11-01 06:47
- **Tipo:** integrazione, modifica, verifica, decisione

## Fatti

1. **Immagine beta-img5.**
   - **Dati dell'immagine:** `ee36794b…`, build `ad1c9de0d`.
   - **Smoke:** passato.
   - **acc-t23:** 25 PASS, 12 FAIL e 22 NOT_RUN.
     - Nove fallimenti sono calibrazioni DOS legate all'immagine precedente. La ricalibrazione ha legato a `ee36794b` 16 titoli di gioco su 20 (ramo `wt/dos-cal`, unito come `b9bfc304a`).
     - Gli altri fallimenti sono `acc-quake3`, Warcraft II e il passo Guest di `acc-accounts`.
   - **Suite host:** desktop, win32, kernel e test DOS fallivano già prima delle integrazioni descritte qui.
2. **Unioni su `wt/integ-beta`.** Ogni ramo è stato verificato nel proprio worktree, unito e controllato con `lost-lines.py`, senza righe perse. I conflitti in `tests/host/dosvm_test.c` erano soltanto aggiunte e sono stati risolti tenendo entrambe le parti.

   | Ramo | Contenuto |
   | --- | --- |
   | fx-mpurec | La diagnostica audio scriveva i record MPU e MIDI solo in modalità verbose, perché un'uscita anticipata li saltava |
   | fx-logonfs | Logon, disconnessione e arresto a schermo intero |
   | fx-accuninst | Verifica di Installazione applicazioni; rimozione dei titoli DOS e di quelli inclusi; nuovi casi `acc-uninstall-win32`, `acc-uninstall-bundled` e `acc-uninstall-dos` |
   | fx-war2ret | A schermo intero, la porta 3DAh viene intercettata quando il bit di ritraccia della scheda cambia a ogni lettura |
   | fx-accguest | Tasti di scelta rapida (mnemonici Alt) in Account utente |
   | fx-q3io | Vedi il punto 3 |
   | fx-raptorkbd | Nelle regioni CLI tracciate IF resta azzerato per 64 passi; un IRQ pendente a STI viene consegnato dopo l'istruzione successiva |
   | fx-jazznp | Solo diagnostica: record `[dpmi] exit`, primo record per vettore, conteggi `suppressed=` |
   | fx-verifyinput | I tasti premuti nel menu Start durante la ricostruzione di Programmi vengono trattenuti e poi riprodotti in ordine |
   | fx-hostgreen | Vedi il punto 4 |
   | fx-dosmem | Vedi il punto 5 |

3. **fx-q3io.**
   - **Il problema.** Le letture casuali di Quake III percorrevano fino a 11.413 collegamenti FAT, ciascuno con un accesso alla cache.
   - **Letture, risolte.** `link_next` ora decodifica tutti i collegamenti del settore FAT già trattenuto, e `fat_share_append` estende l'indice dopo un'aggiunta in coda.
   - **Altre modifiche.** `memcpy`, `memset` e `memmove` del kernel usano le istruzioni stringa i686.
   - **WriteFile, non risolto.** Il costo di circa 540 ms per chiamata è spiegato dal modello host solo per circa un quinto. Il resto sta nel codice che le fixture host sostituiscono.
   - **Diagnostica aggiunta.** Il kernel scrive i record `[win32] write-cost` e `file-cost` divisi per fase, da leggere alla prossima esecuzione di `acc-quake3`.
4. **fx-hostgreen.**
   - **Correzione di prodotto.** In `dos_unified.c`, `frame_rd` richiedeva solo che il frame dei registri fosse scrivibile; ora lo richiede leggibile e scrivibile. Il controllo di lettura si era perso nell'unione fx-quakeopen/fx-lfn.
   - **Nei test.** Stub e sorgenti mancanti, `SETUP.LST` nella fixture CD, fixture del self-test rigenerate e marcate sintetiche.
   - **Cache PE di Wine non aggiornata.** I test del loader e di Wine upper la saltano, indicando come rimedio `make upper`.
   - **Rimasti aperti:** la soglia di memoria DOS (punto 5) e `tmpfile()` della libc dell'SDK.
5. **fx-dosmem.**
   - **La regressione.** Il blocco al prompt CiukiDOS era sceso da 8ED2h a 8E56h paragrafi, sotto la soglia di 8E80h. La cronologia attribuisce la perdita a due rami:

     | Commit | Ramo | Crescita |
     | --- | --- | --- |
     | `d4c085e0f` | fx-dosdrive | tabella di 26 DPB × 61 byte nei dati del kernel, più 295 byte di codice |
     | `cc9e4ebe4` | fx-dosdrive | 8 byte di codice |
     | `7e951ae01` | fx-lfn2 | 96 byte residenti di `CIUKIDF.SYS` |

   - **Le correzioni.**
     - La tabella DPB viene allocata al bind come dati di sistema DOS: in UMB con DOS=UMB, come fa FreeDOS con `DOSDATA=UMB`, altrimenti in memoria convenzionale.
     - `CIUKIDF.SYS` passa da 78h a 61h paragrafi.
     - La copia di ritorno di 122Bh restituisce solo AX e DX.
   - **Il risultato.** Il blocco al prompt è 8ED4h. Il margine di Wolfenstein 3-D è 57.712 byte. H56 (408 controlli), H57, memoria DOS, file API, salvataggi, extender e dosvm passano.
6. **Immagine beta-img6.**
   - **Dati dell'immagine:** `fce5692b…`, build `aab0ed025`, cioè beta con i rami del punto 2 tranne fx-dosmem.
   - **H57:** 17 gruppi su 17.
   - **Build e smoke:** passati.
   - **acc-t23:** in corso.

## Decisioni

1. **Soglia di memoria DOS invariata.** `PROMPT_FLOOR`, `WOLF3D_MIN_BLOCK` e `MARGIN` non cambiano: la regressione si corregge nel codice.
2. **Riduzione dei registri in 122Bh accettata.** Le sottofunzioni 08h, 09h, 0Dh, 0Eh e 11h definiscono risultati solo in AX, DX o nel buffer, e il carry passa dal codice di ritorno.
3. **Nome della scheda.** In Installazione applicazioni la scheda "Windows Setup" diventa "CiukiOS Setup", con la stessa regola di "CiukiDOS mode" (direttiva fx-cpwrap). I nomi dei tipi di programma e delle API Win32 restano.
4. **Salto dei test con cache non aggiornata.** È accettato per le copie della cache PE nei worktree; la build canonica verifica gli hash di `config/wine-upper.json`.
5. **Ordine delle prossime immagini.** fx-dosmem, fx-tmpfile e fx-cpwrap entrano nell'immagine successiva a img6. La nuova calibrazione dei giochi DOS si fa su quella immagine, non su img6.

## Aperti

- fx-tmpfile: `tmpfile()` restituisce EBADF.
- fx-cpwrap: etichette delle icone spezzate a metà parola. È in corso.
- fx-fstext: testo a schermo intero su QEMU, un carattere ogni due celle.
- Errore 16 allo spegnimento sull'hardware: servono i log del disco.
- Calibrazioni di Jazz, Raptor, Descent II e Wacky Wheels.
- La causa del costo di WriteFile.
