# fx-copyrace: il replay corto è una corruzione della memoria dell'host, blocco dell'immagine tolto

- **Data:** 2026-10-31 13:02
- **Tipo:** verifica, decisione
- **Sostituisce:** la decisione su fx-copyrace della voce [2026-10-31-01](2026-10-31-01-linea-beta-correzioni-prova-74f361b1.md)

## Fatti

1. **Il round 3 di fx-copyrace confuta l'ipotesi sul marcatore CSCOM.**
   - Frontiera e hash di un batch vengono catturati al congelamento. Cambiano solo al ritiro dello stesso batch, a `save_commit` (che un journal bufferizzato non raggiunge) o all'apertura.
   - `dos_save_freeze` restituisce `-FS_EAGAIN` mentre un batch è in scrittura.
2. **Test deterministico** (`snapshot_commit_during_writeback_test`).
   - Mentre un batch è in scrittura, il test tenta un commit sincrono, una seconda cattura, un drain lazy e una scrittura rifiutata per capacità.
   - Tutti vengono rifiutati e la frontiera non cambia. Il taglio di corrente che segue riproduce l'intero journal.
3. **I dati.**
   - Il journal fallito (`8d38b2ae…`) è lo stesso che producono tutte le run riuscite di `hard-cap-2048`: quei byte sono stati riprodotti per intero in 544 run, 64 delle quali con swap forzato.
   - Un solo bit invertito durante la lettura del journal riproduce esattamente le righe di beta-img5: `changed_bytes=0`, poi `validated=3594752 committed=12610560`.
4. **La workstation.**
   - Nel boot terminato alle 11:03 btrfs ha registrato `checksum verify failed` sui metadati, su entrambe le copie con lo stesso valore errato (`wanted 0xf6771b79 found 0xafbe01e8`). Il filesystem è passato in sola lettura.
   - Il contatore del dispositivo riporta `corrupt 4`.
   - Copie identiche ma sbagliate indicano un blocco già errato in memoria prima della scrittura.
5. **Controlli di test integrati** su `wt/integ-beta` (`ad1c9de0d`):
   - **H57:** riproduce una seconda volta un replay corto di un journal invariato e lo classifica `class=transient` o `class=deterministic`;
   - **fixture dei salvataggi:** verifica che ogni riapertura dopo un taglio di corrente convalidi almeno la frontiera committata;
   - **test deterministico** del punto 2.
6. **Verifica del lead.** Esito delle suite:

   | Suite | Esito |
   | --- | --- |
   | H57 `--deice` | 17/17 |
   | salvataggi persistenti | verde |
   | API file DOS | 7/7 |
   | filesystem | 69/69 |

   Sono le stesse suite verdi su fx-tfleak, con in più dosvm 20/20, audio 12/12 e latenza. fx-tfleak è integrato in `2e6de56eb`.

## Decisioni

- **Causa dei replay corti.** I replay corti della linea Beta sono attribuiti a corruzione della memoria dell'host. Il blocco dell'immagine è tolto.
- **Classificazione dei fallimenti di H57:**
  - `changed_bytes>0` o `class=transient`: problema dell'host;
  - `class=deterministic`, oppure replay completo con dati errati: bug di CiukiOS, che blocca l'immagine.
- **Prove dalla workstation.** Finché la RAM della workstation non è verificata con memtest86+, ogni fallimento isolato di acceptance o calibrazione su questa macchina viene rieseguito prima di valere come prova.
