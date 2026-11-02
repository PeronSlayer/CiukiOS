# Linea Beta: immagini da img7 a img12, prove su hardware reale e correzioni

- **Data:** 2026-11-02 11:43
- **Tipo:** integrazione, modifica, verifica, decisione

## Fatti

1. **Immagini consegnate al proprietario per la prova su hardware reale.** Ogni immagine è passata dallo smoke QEMU prima della consegna.

   | Immagine | Commit | Hardware | Standard | ISO di Setup |
   | --- | --- | --- | --- | --- |
   | img7 | `5a658e0b4` | `d4798fc8…` | `21110573…` | `b04a7815…` |
   | img8 | `1e349e267` | `712f000a…` | `f2c0384f…` | `c0bf989b…` |
   | img9 | `b050bc06f` | `93d20d3f…` | `02395c2c…` | `d44d94b7…` |
   | img10 | `d918d2267` | `37de1f06…` | `43cc51c9…` | `79f87015…` |

2. **Cause trovate nei log delle prove (`BOOT.LOG` sul disco della macchina di prova).** Ogni causa è diventata una direttiva in `docs/directives/`.

   | Direttiva | Sintomo | Causa |
   | --- | --- | --- |
   | fx-fatscan | Scritture lente | Ogni scrittura FAT32 riscandiva la FAT per cercare cluster liberi: 243 ms per una scrittura di 14 KB. Dopo la correzione un installer legge 4 voci FAT invece di 11.490. |
   | fx-q3vbe | Quake III a schermo nero | Dopo l'attivazione Savage la chiamata VBE 4F02h del BIOS andava in timeout, e la quarantena bloccava poi ogni cambio di modo |
   | fx-fsload | Carico della CPU con un gioco DOS | Desktop, log di avvio (40 MB per sessione) e lavoro dei dispositivi consumavano CPU mentre un gioco DOS girava a schermo intero |
   | fx-port61 | Ritardi del BIOS allungati di circa 66 volte | Nella VM firmware il bit 4 della porta 61h cambiava a ogni lettura invece che ogni 15,085 µs |
   | fx-exitcost | Uscite VM costose | Un'uscita VM DOS costava sul P-III da 77 a 91 volte l'host: 8,1 µs una lettura di stato OPL, 23 µs un PUSHF |
   | fx-savage3d | Quake III a circa 2 fps | La sonda 3D Savage non è mai passata nelle prove: `budget_phase`, `engine_probe`, `scratch`, `mode_changed`, `marker_clear`, `state_unreadable`. MM48584 legge `ffffffff` sulla SuperSavage IX/C, e nessun driver di riferimento lo rilegge. Quake III girava quindi con l'OpenGL software. |
   | fx-q1track | Quake DOS lento | DJGPP Quake usa INT 31h 0900h/0901h e il tracker di ritorno DPMI restava armato per tutta la partita: 27.793 uscite di debug ogni 5 s |
   | fx-tlb | Uscite VM costose sul P6 | Il kernel non usava pagine globali né pagine da 4 MiB |

3. **Correzioni unite nelle immagini di integrazione.**

   | Immagine | Commit | Rami uniti |
   | --- | --- | --- |
   | img8 | `1e349e267` | fx-emmhigh (CIUKIEMM.SYS caricato con DEVICEHIGH), fx-deskfull (etichetta completa dell'icona selezionata) |
   | img9 | `b050bc06f` | fx-fatscan, fx-q3vbe, fx-fsload, fx-port61 |
   | img10 | `d918d2267` | fx-duke2ready, fx-savage3d, fx-exitcost, fx-q1track |
   | img11 | `bea1773dc` | fx-tlb, fx-menuhold |
   | img12 | `7518b37d9` | fx-acc10a, fx-acc10b |

   - **fx-duke2ready.** "GET READY" in Duke Nukem II è la schermata di caricamento del livello, non un difetto. Il passo `enter` della calibrazione aspetta ora 50 invece di 10.
   - **fx-tlb.**
     - Le mappature del kernel portano il bit globale (CPUID PGE).
     - I blocchi interi di RAM E820 con un solo tipo MTRR usano pagine da 4 MiB (CPUID PSE).
     - CR4.PGE viene azzerato prima del reset (errata Pentium III E68/E101).
     - Nuovo record `[mm] tlb`.
4. **fx-menuhold: tasti persi nel menu Start.**
   - **Sintomo.** Su img10 la ricalibrazione dei giochi DOS ha legato solo 4 titoli su 16. Ogni esecuzione fallita riportava `menu snapshot held=3 replayed=1`.
   - **Causa.** Un Ctrl+Esc premuto durante il caricamento del menu non veniva trattenuto e chiudeva il menu fuori ordine. I tasti trattenuti andavano persi, e i successivi aprivano l'icona Pictures del desktop.
   - **Correzione.**
     - Una volta trattenuto un tasto, ogni evento di tastiera successivo entra nella stessa coda e viene riprodotto in ordine, anche dopo la chiusura del menu.
     - L'icona Pictures appare solo se la cartella esiste nel profilo.
     - Files elenca C:\ quando la cartella iniziale manca.
   - **Verifica.** Su img11 e su img12 la ricalibrazione ha legato 16 titoli su 16.
5. **fx-acc10a e fx-acc10b: casi di acc-t23 falliti su img10.**
   - **Disinstallazione Win32.** `W32_F_MKDIR` su un nome esistente restituiva 80 invece di 183 (`ERROR_ALREADY_EXISTS`, come Windows e Wine). L'installer NSIS di prova si fermava su `CreateDirectory $INSTDIR` e usciva con 2.
   - **Account.** Il cambio password del Guest riusciva, ma era registrato come `op=update`. Un UPDATE con un solo selettore ora registra l'operazione stessa.
   - **Quake III.** Durante l'installazione il desktop girava a vuoto sulle scadenze di ping delle finestre nascoste e usava il 52 % della CPU. Una sola funzione, `desk_ping_tracked`, decide ora sia il ping sia la scadenza.
   - **Runner di test.** Dopo un SIGTERM troppo breve `check-volume.raw` restava montato e la cancellazione falliva con EBUSY. Il runner dà ora 10 s al demone e stacca con `fusermount3 -u -z` l'esportazione rimasta montata.
6. **Accettazione di img10** (`43cc51c9`, 4 slot): verdetto BLOCKED con 29 PASS, 19 FAIL e 14 NOT_RUN. I fallimenti DOS dipendono da fx-menuhold; gli altri sono descritti al punto 5.
7. **Accettazione di img11** (`084c6d20`): fermata dopo 3 casi. `run.py` rifiuta di proseguire mentre gira la build di un'immagine, e in quel momento girava la build di img12. Dei casi eseguiti, `acc-desktop-cd` e `acc-dos-games` sono passati; `acc-quake3` è fallito.
8. **img12.**
   - **Dati dell'immagine:** standard `d234abfa…`, hardware `79c9966e…`, ISO `d13456c2…`.
   - **Verifiche passate:** test host verdi, compresi i test del runner; smoke passato; 16 calibrazioni su 16 legate al primo tentativo (commit `0239cb99e`).
   - Gli hash di `kernel32.dll` e `version.dll` in `config/wine-upper.json` sono quelli prodotti dalla build (commit `fea1efa9e`).

## Decisioni

- **Builds e suite QEMU non si sovrappongono.** Prima di build, smoke e accettazione la catena di un'immagine aspetta che sull'host non giri nessun'altra suite QEMU e nessuna build. Motivo: `run.py` rifiuta i casi mentre gira una build (punto 7).
- **Ricalibrazioni DOS 3 alla volta.** Si fanno con 3 QEMU in parallelo e un tentativo di riserva per titolo. Con 6 QEMU più le suite host il percorso del menu Start falliva per carico.
- **Correzioni per classe.** I fallimenti dell'accettazione si correggono nel prodotto. Un caso di prova si cambia solo quando contraddice il comportamento documentato.

## Aperti

- Prova su hardware reale di fx-savage3d (record `[3d] probe`), di fx-tlb (`[mm] tlb`) e dei record `vm_perf_phase`.
- Accettazione completa di img12, in corso.
- fx-oplpoll: i loop di attesa sullo stato OPL costano un'uscita VM per lettura.
- fx-swpresent: il present software costa circa 200 ms di CPU del kernel per fotogramma 640×480×32 sotto TCG.
- Quattro titoli non ancora calibrati: Jazz Jackrabbit, Raptor, Descent II, Wacky Wheels.
- Casi IPX.
- Causa delle attese dell'installer di Quake III: i nuovi record `[win32] activity longest=` la diranno al prossimo giro.
