# img55: correzioni della notte e immagine da 1 GiB

- **Data:** 2026-11-17
- **Tipo:** correzione, integrazione, prova QEMU, decisione

## Fatti

1. **fx-q3lease2 (Savage):** la glue del DDX trattava come errore ogni risposta del BIOS diversa da 004Fh; il BIOS del pannello risponde 014Fh per alcune modalità elencate e xf86-video-savage le ignora. Ogni ScreenInit di un'applicazione falliva, tre errori disattivavano il fornitore nativo e Quake III finiva in finestra. Corretto come nel driver originale; un errore pulito ricade sul VBE del firmware per la stessa richiesta; `framebuffer_absent` durante una transazione di modalità è un rinvio, non una quarantena; ogni passo che fallisce scrive `[savage-ddx] step=...`. Le aree statiche del DDX (567 KB di BSS) sono allocate all'avvio del driver: il kernel rientra nel controllo della mappa d'avvio. Il blocco del 16/11 alle 23:45 al ritorno da DOS VESA non ha una causa dimostrata: le attese del broker firmware sul ritorno ora scadono dopo circa 8 s con un registro.
2. **fx-dosvesa:** MTRR write-combining per la LFB VESA con fino a 8 intervalli (15532032 byte = 6 intervalli), intera memoria VESA prestata al gioco (4F07 senza copie, flip contati), porte 3DAh e DAC dirette per il proprietario a schermo intero come in Windows 98.
3. **fx-diskresize:** un ScanDisk saltato con Esc esegue comunque il controllo in sola lettura e monta C: in scrittura se coerente; la schermata di accesso offre "Esegui ScanDisk ora" e "Riavvia e ripara"; il loader scarta i tasti premuti prima del messaggio. Gestione disco: Ridimensiona/Sposta dal ridimensionatore FAT di GNU parted 3.6 (`third_party/parted-fatresize/`), applicazione con journal resistente alle interruzioni di corrente (318 interruzioni simulate), C: ridimensionato solo all'avvio successivo.
4. **fx-resizeowner:** dopo un ridimensionamento riuscito (QEMU) l'archivio OWNER restava chiuso (`-5`): le prove dei record indicano le cartelle con il primo cluster e parted rinumera i cluster. Le prove OWNER e il timbro della base DOS sono rilocati dentro il journal; la deframmentazione non sposta le cartelle indicate da OWNER; lo spostamento dell'inizio di C: è rifiutato.
5. **fx-safefirst:** blocco intermittente al primo avvio in modalità provvisoria: una lettura in corso del verificatore dell'immagine DOS (priorità idle) bloccava la pubblicazione su C: per oltre 350 s; OWNER op=2 scadeva e l'accesso mostrava "non disponibile". Le attese su un lettore in corso ora gli prestano la priorità (meccanismo f1-98); gli account rispondono EAGAIN mentre la preparazione è in corso e l'accesso mostra la preparazione degli account.
6. **fx-hostgreen, fx-deskgreen:** suite host aggiornate alle modifiche volute; difetto corretto nella finestra di arresto (Hibernate e Help con la stessa lettera H, ora Hibernate usa I); 12 fotogrammi di riferimento registrati di nuovo dopo confronto visivo (fx-cpia3, fx-orbz).
7. **CiukiGram:** accesso con codice QR nel client privato (auth.exportLoginToken, encoder Nayuki QR-Code-generator 1.8.0).
8. **img55** (`wt/beta-img53L` 47aafe067): immagine hardware da 1 GiB (C: 1023 MiB) ac5d20ad…, std 87d0d615…. Suite host del kernel senza gruppi falliti, suite del file system superata; acceptance acc-safe-restart-shutdown (3 volte), acc-accounts, acc-desktop-cd, acc-installshield5, acc-dos-duke3d, acc-dos-quake e acc-disk-resize superate; sull'immagine hardware, avvii dopo interruzione di corrente con e senza Esc: C: in scrittura, accesso disponibile.

## Decisioni

- I record del file system legati alla disposizione fisica (cluster, LBA) vengono rilocati nella stessa transazione del ridimensionamento; quelli che non possono esserlo fanno rifiutare il ridimensionamento.
- Uno ScanDisk saltato non rende mai il sistema inutilizzabile (comportamento di Windows 98).

## Da verificare sull'hardware

Quake III a schermo intero con 3D sul Savage, Duke Nukem 3D VESA, ritorno da DOS a schermo intero, scansione del codice QR.
