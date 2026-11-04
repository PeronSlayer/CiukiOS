# Linea Beta: accettazione di img17, follow-up delle review e integrazione di img18

- **Data:** 2026-11-04 09:30
- **Tipo:** integrazione, verifica, decisione

## Fatti

1. **img17** (`e1def77ff`, standard `93a3ec4d…`, hardware `c849eb32…`).
   - La prima build si è fermata sul registro delle DLL Wine superiori. Dopo fx-beta-imm, comctl32 e riched20 importano l'imm32 scritto da noi invece degli stub W21. `wine_upper.py refresh-audit` ha portato le righe di decisione da 1647 a 1643. `check` passa.
   - Accettazione `acc-t23` su 64 casi raggiunti: 25 PASS, 27 FAIL, 12 NOT_RUN. I fallimenti appartengono a quattro classi.

2. **Classe 1: richieste di alimentazione e Log Off (7 casi).** I casi sono acc-safe-restart-shutdown, acc-installshield5, acc-accounts e i quattro acc-uninstall-*.
   - Il serial mostra `power list unavailable error=5`.
   - **Causa:** fx-acctcad rendeva permanente il primo `Access Denied` alla connessione del desktop al servizio W32SRV.
   - `registry_desktop()` ammette il desktop solo dopo che ha ottenuto la concessione di proprietario del display. Il diniego iniziale quindi non è definitivo.
   - Con la connessione disabilitata per sempre, la sequenza di alimentazione non riceveva l'elenco dei processi Win32 e chiedeva all'utente cosa fare.
   - **Correzione su img18** (`2c10fac62`): niente blocco permanente. Il watcher della console riprova con backoff da 1 a 30 secondi.

3. **Classe 2: audio DOS consegnato (19 casi acc-dos-*).** Fallisce solo il nuovo controllo `delivered-audio`: l'energia audio reale c'è, ma il serial non contiene record `[dos-output]`.
   - **Causa:** il logger partiva solo con il flag IF dell'host attivo. Il percorso del dispositivo virtuale gira invece sempre con gli interrupt disabilitati.
   - **fx-dosproof2:** pubblica i record dal task `vm-clock`, che ha IF attivo. La cattura dell'acceptance attende 20 s di campioni reali, perché sotto `-icount` il tempo virtuale scorre più lento del tempo dell'host.
   - **fx-dosproof3:** porta i record fuori da `vm-clock`. L'ammissione sulla UART non è più bloccante e i record scartati vengono contati.

4. **Classe 3: Raptor.** Il checkpoint di gameplay cade su un frame in movimento e il suo hash cambia a ogni esecuzione. Il gioco funziona. Va ricalibrato su un frame deterministico.

5. **Classe 4: `beta-download-small`.** Il fetch si completa (200, 1024 byte), ma il record `download event=create` non arriva. Da verificare su img18, che contiene fx-download2.

6. **NOT_RUN.**
   - **acc-quake3:** il play gate integrato da fx-beta-play-gate richiede un piano privato (`legacy/local/win32-play/workloads.json`, record play-11) e un osservatore nel guest che ancora non esisteva. L'osservatore è arrivato con la direttiva fx-playobs.
   - I dieci ruoli IPX e descent2 restano in attesa di calibrazione.

7. **Follow-up delle review Codex integrati in img18.**

   | Branch | Commit | Contenuto |
   | --- | --- | --- |
   | fx-exitq3b | `0d76c7520` | La detach di ExitProcess non libera niente che appartenesse a un thread morto; i peer ancora in chiusura vengono segnalati prima della detach. |
   | fx-exitq3c | `308d0c217` | Il flag di abbandono del contesto GL sopravvive al takeover e al rilascio del lock; la segnalazione dei peer procede a blocchi limitati. |
   | fx-rte200b | `6d69660ef` | Correzioni della review di Runtime error 200. |
   | fx-relbeta3 | `79585b7c0` | Geometria CHS della edizione Games e journal dei manager grandi. |
   | fx-dsound2, fx-download2, fx-dinput2 | `a19fd5855`, `f44ebdd39`, `ac6b5731a` | Correzioni delle rispettive review. |
   | fx-uninstall3 | `03ff316e5` | Una rimozione non consuma più il completamento di salvataggio di un'altra operazione. |
   | fx-winsock3 | `7b1bd1189` | Self-termination tramite un handle reale; una chiusura con linger rifiutata non tocca l'I/O in sospeso. |
   | fx-dplay3 | `1d3d4800c`, `798ddb12a` | Il trio DirectPlay è promosso dopo H1 eseguito davvero (`h1-load.json`: tre DLL `loaded`); i conteggi upper passano da 16 a 19. |
   | fx-accellost3 | `b73917110` | Uno stop sano a riposo ritira il proprio marker 3D. |
   | fx-dosproof2, fx-dosproof3 | `bff88596b`, `41f9da3a2` | Vedi punto 3. |
   | fx-playobs | `2aa7a512b` | Osservatore del gameplay nel guest, dopo quattro giri di review. |
   | fx-beta-wan2 | `0f93cd49c` | Correzioni del probe WAN. |
   | fx-betadocs | `46fc0314b` | Documentazione della beta. |

   **Correzioni delle review sui branch fx-os-*:** session2, fileops2/3/5, devices2, metaview2, viewexport2, filesnav2, terminal2, serial2, mdi2, dib2, textaccess2, help2 e symbols2.

8. **Conflitti semantici risolti nell'integrazione.**
   - **Opcode di protocollo:** fx-os-devices aveva assegnato 102 e 103 a `DESK_TOUCHPAD_QUERY/RESULT`. Gli stessi valori sono già usati, nello stesso spazio di parsing, da `DESK_V3_CURSOR_FILE` e `DESK_TEXT_CARET`. Il touchpad passa a 104 e 105.
   - **`du_ui`:** `text_caret` resta subito dopo `undo`, seguito da `key_wait`. La dimensione su i386 è 164116 byte e l'oracolo ABI è aggiornato.
   - **Righe perse:** una risoluzione aveva fatto perdere 79 righe di `test_network.py` (fx-beta-wan2). Il controllo le ha trovate e sono state ripristinate (`39ff3a7dc`).
   - **fx-os-devices2:** salvava i livelli di registrazione solo nel nuovo valore `RecordingLevels`. `audio_lines_load()` all'avvio legge invece `Recording` in `System\Audio`, quindi il livello della macchina sarebbe andato perso. Ora viene scritto anche il valore legacy della linea selezionata (`7f52baef4`).

## Decisioni

1. **Accesso negato al servizio W32SRV.** Il primo `Access Denied` del desktop non si rende permanente; si riprova con backoff limitato. Motivo: l'ammissione dipende dalla concessione di proprietario del display, che arriva dopo.

2. **Lock del Cestino e di Undo per la beta.**
   - Il lock è legato al proprietario, diventa stale alla sua morte e viene pulito al logon.
   - All'avvio il desktop rimuove solo i lock con proprietario morto, sul worker dei link (fx-os-fileops5).
   - La syscall kernel `CIUKI_SYS_UNLINK_OPEN` (fx-os-fileops4) resta fuori dalla 1.0.0-beta.1. Dopo tre giri di review il percorso di scrittura del filesystem aveva ancora un deadlock del turno di scrittura (P1).
   - La race al riavvio di w32srv nel mezzo di un takeover è documentata in `docs/design/file-operations.md` come limite noto.

3. **Esportazione di Viewer e degli accessori.** La sostituzione di un file usa il protocollo applicativo stage, backup e publish. Non si cambia il rename nativo di FAT. Se la scrittura viene revocata negli ultimi passi, i byte sopravvivono con il nome di backup o di stage.

4. **Driver senza offscreen.** Sei famiglie con `vram_rows=0` e il puntatore software di UniChrome restano la baseline esistente.
