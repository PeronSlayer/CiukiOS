# Immagine pulita di prova con volume di sistema da 1 GiB e scrittura di C: prima dei servizi d'avvio

- **Data:** 2026-11-10 20:46
- **Tipo:** decisione, correzione, verifica

## Fatti

1. **Spazio sul T23:**
   - sul volume di sistema da 512 MiB, con i giochi installati, la preparazione degli aggiornamenti esauriva lo spazio (ENOSPC);
   - il pacchetto 10 era stato diviso in nove parti per questo motivo.
2. **Opzione dell'immagine:** `scripts/build_image.py --image-mib N` (512–4096) costruisce un'immagine hardware più grande, con il volume FAT32 pari all'immagine meno il primo MiB. L'immagine canonica resta da 512 MiB.
3. **Difetto trovato con l'immagine da 1 GiB:**
   - un volume FAT32 oltre 1 048 576 settori viene montato in sola lettura finché il controllo d'integrità in background non apre la sessione di scrittura;
   - su C: il primo avvio degli account (`bootstrap.sid`) e la chiave host di sshd ricevevano EROFS circa 1 s prima dell'apertura, e nessuno dei due riprova;
   - risultato: nessun utente CiukiUser e nessun accesso SSH.
   - La stessa immagine a 512 MiB si avviava correttamente, quindi il difetto dipendeva solo dalla dimensione e valeva per ogni installazione su una partizione più grande.
4. **Correzione (`src/kernel/fs/mount.c`, commit `c44737dda`):**
   - il volume di sistema C: completa i passi del controllo d'integrità durante il montaggio, prima dei servizi d'avvio, e crea la cartella dei log;
   - gli altri volumi mantengono il controllo in background;
   - in QEMU con 1 GiB servono 33 passi e 206 ms.
5. **Verifica:**
   - build canonica;
   - smoke su 4 profili superato;
   - avvio dell'immagine hardware da 1 GiB: volume in scrittura, archivio degli account creato, SSH attivo dopo 30 s, 158 295 cluster liberi da 4 KiB (circa 618 MiB).

## Decisioni

1. **Immagine di prova da 1 GiB (richiesta del proprietario):** l'immagine hardware del T23 viene riscritta un'ultima volta con il volume di sistema da 1 GiB e il contenuto del pacchetto 11. Gli aggiornamenti successivi arrivano come pacchetti delta via SSH.
2. **Volume di sistema:** come in Windows 98, il volume d'avvio è scrivibile prima che parta qualsiasi servizio.

## Riferimenti

- Ramo `wt/beta-img34it`, commit `d76118d9d` (opzione dell'immagine) e `c44737dda` (correzione).
