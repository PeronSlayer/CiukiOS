# Integrazione del round 7 di fx-bc, revisioni incrociate e regressione dei download

- **Data:** 2026-11-12 00:45
- **Tipo:** integrazione, revisione, decisione

## Fatti

1. **Rami integrati** in `wt/beta-img34it` dal 10 novembre 22:15 al 12 novembre 00:15:
   - fx-q3-savage, fx-duke-t23;
   - i rami del round 7 (`docs/directives/fx-bc-round7.md`): nw3, axq, dos2, w32q (round 4-6), nw4, dos3, nw5,
     ax8 (con le named pipe), st2 (due round), dospipe, oleoop, nw6, w16c (due round), ax9, q3gate, acc1, ux1,
     net7 (round 3 e 4).
   - Ogni ramo ha il suo rapporto in `docs/validation/fx-bc-<ramo>.md`.
2. **Difetti trovati in integrazione e corretti:**
   - img38: nessun programma DOS partiva. Gli stub ROM di NetBIOS sovrascrivevano l'area DFV2 (1C00-1C3F) della pagina
     ROM F1. Gli stub sono stati spostati a 1C70-1C92 (IPX a 1C60-1C66), con asserzioni statiche contro `DFV2_END`
     (a4fceeeac).
   - Lo spostamento lasciava l'operando del CALL FAR del trampolino di post NetBIOS a 1C48. Ora usa
     `DOSVM_NETBIOS_POST_SLOT`, con un'asserzione sulla disposizione (0dd74b88f).
   - La guardia della mappa di avvio (2 MiB di margine sotto i 16 MiB) mancava di 16 KiB. `fault_vfs` delle sonde
     F2 ora è allocato dinamicamente invece di stare nel BSS.
   - Il frame di `main` del desktop era 4236 byte, sopra il limite di 4 KiB. Le tabelle di poll sono diventate
     statiche.
   - Per l'unione dei rami sono stati corretti alcuni test host: il numero di builtin del loader, la regex di
     `test_boot_modes`, `resources_test` (valori derivati da `DESK_CLIENTS`) e la dichiarazione weak di
     `dosvm_netbios_detach` nel test di durabilità.
3. **Revisioni incrociate.** Codex è senza quota fino al 12 novembre 23:34, quindi le revisioni le hanno fatte
   agenti Claude:
   - kernel del round 7: un P0 (già corretto, punto 2), tre P1 e sei P2. Tra i P1:
     - il comando privato `NB_PRELOAD` è accessibile da un NCB DOS;
     - le letture e scritture delle named pipe non ricontrollano lo stato dell'anello dopo `ua_pin`;
     - il peek usa un puntatore non trattenuto.
   - Recovery, Update e USER:
     - due P0: un secondo restore e un crash durante l'importazione al primo avvio bloccano il logon;
     - P1: collisione del bit di stile `DESK_V3_BORDER`/`DESK_OWNED_NOACTIVATE`, `HTTRANSPARENT` assente nel
       hit test, set di ripristino scrivibili una sola volta, restore da un'altra installazione (SID diverso),
       set su supporti condivisi.
   - Le correzioni sono in corso in `wt/fx-kfix-r7` e `wt/fx-sfix-r7`.
4. **Regressione dei download HTTPS** (caso `beta-download-large`):
   - i download grandi e chunked scorrono a circa 74 KB/s (circa 54 pacchetti/s), senza errori della NIC e senza
     ripiego su polling;
   - il server di prova chiude la connessione dopo 85 s;
   - l'ultima immagine buona è img33 (791536eb1); a4fceeeac è già difettosa;
   - è in corso un bisect `--first-parent`. Per i commit che non costruiscono il CD si testa l'immagine disco già
     prodotta, perché il CD si costruisce dopo l'immagine.

## Decisioni

1. **Thunk universali** (`UTRegister`): si comportano come su Windows NT, con FALSE ed
   `ERROR_CALL_NOT_IMPLEMENTED`, perché i processi Win32 di CiukiOS non condividono lo spazio di indirizzi Win16
   (`docs/validation/fx-bc-w16c.md`).
2. **Versione delle DLL a 16 bit:** il timbro è 4.10.2222, quello di Windows 98 Second Edition secondo la KB 206071
   di Microsoft.
3. **AC-4 (High Contrast):**
   - la riga è chiusa come completata sull'host;
   - i colori degli schemi vengono dai record di `hivedef.inf` di ReactOS, perché nessuna fonte primaria pubblica
     riporta i record binari di Windows 98;
   - l'uguaglianza con un registro di Windows 98 installato resta un limite di qualifica.
4. **Benvenuto al primo avvio:** si apre dal valore Run `Welcome`, come `[Registry.Welcome]` di Windows 98
   (Resource Kit, appendice D).
5. **Nessuna immagine hardware prima del ritorno del proprietario (12 novembre 22:00).** L'immagine completa da
   1 GiB si prepara dopo le ultime integrazioni, con build canonica, smoke e acceptance.
