# Download HTTPS, attesa idle delle VM DOS e candidato img42

- **Data:** 2026-11-12 13:45
- **Tipo:** correzione, integrazione, decisione

## Fatti

1. **Regressione dei download HTTPS** (caso `beta-download-large`, 32 MiB):
   - Il bisect `--first-parent` ha ristretto l'intervallo a 295eb10e2 (PASS) – e73d73a53 (FAIL).
   - Una build di 295eb10e2 con i soli tre file `sdk/netsurf/port` di fx-chunked fallisce: 6,6 MB in 90 s.
   - **Causa:** il read-ahead del testo cifrato in `tls.c`. Svuotava il socket in un buffer utente; i record bufferizzati non producevano più `POLLIN` e il ciclo dell'interfaccia attendeva il timer successivo.
   - **Correzione** (4aa8be8b7): il read-ahead è stato tolto e il ciclo a più record di `transfer()` resta.
   - Risultati su QEMU:
     - `beta-download-large`: 32 MiB in 67,6 s (img33: 85 s);
     - `beta-download-chunked`: 32 MiB in 97,3 s.
2. **Build img41** (717ee737a):
   - La prima build si fermava sul desktop. Mail and News collega il port TLS del browser, e il controllo dell'SDK rifiuta i simboli weak indefiniti dei suoi hook di test. Mail ora compila `tls.c` senza hook (`CIUKI_TLS_NO_TEST_HOOKS`).
   - Acceptance `acc-t23` sull'immagine 4e5fd443: 59 PASS, 7 FAIL, 18 NOT_RUN.
3. **Cause dei FAIL di img41:**

   | Caso | Causa | Esito |
   |---|---|---|
   | `acc-desktop-cd` | Benvenuto in CiukiOS (fx-bc-ux1) si apre a ogni accesso e tiene la tastiera. L'avviso AutoPlay si apre in secondo piano, quindi l'Invio del caso andava a Benvenuto. | Il caso ora chiude Benvenuto dopo l'avvio della sessione. Rerun PASS. |
   | `acc-dos-duke2` | Restava sulla schermata dei punteggi dopo l'uscita: due su due su img41, PASS sull'albero di integrazione senza fx-kfix-r7. fx-kfix-r7 aveva spostato la lettura del contatore degli eventi idle prima del polling dell'input, per ogni attesa. | Il polling idle ordinario legge di nuovo il contatore dopo l'input; solo il blocco NCB di NetBIOS passa la propria lettura (fb9dd4c1a). |
   | `acc-dos-blakestone` | Instabile. | Rerun PASS. |
   | `acc-install-terminal` | QEMU terminato da SIGSEGV. | Rerun PASS. |
   | `acc-dos-hocus` | Frame di gioco diverso dal checkpoint dopo il timer virtuale a tempo reale. | Ricalibrato su img41 e revisionato. |
   | `acc-dos-raptor` | Il checkpoint di gioco va ricalibrato e la sequenza di uscita della ricetta non esce dal menu. Fallisce allo stesso modo anche senza fx-kfix-r7. | Aperto. |
   | `acc-dos-shadowwarrior` | Il client DPMI esce con 4C01 prima del modo grafico. Lo stesso fallimento era comparso su img38; img39 e img40 arrivavano al gioco. | Aperto. |

   Shadow Warrior porta il volume C: da 512 MiB sotto la soglia di spazio insufficiente (10 % per volumi fino a 512 MiB, KB Q191824): circa 101 MB liberi prima del caso.
4. **Integrati dopo img41:**
   - fx-kfix2: watchpoint DPMI consegnati insieme al breakpoint di ritorno di Protected, punto di ritorno all'INT intercettato, `PeekNamedPipe` che blocca solo i byte copiati;
   - fx-w32gate8: l'host di test H1 risponde a `W32_APC` e passa `lpReserved` allo scaricamento dopo `ExitProcess`; il gate a 31 unit torna 31/31;
   - test host aggiornati: payload `RPCSS.EXE`, 56 builtin, limite di `wsock32` rimosso, stub `ciuki_netbios_preload`.
5. **img42** (fb9dd4c1a): la build è riuscita. `acc-dos-duke2`, `acc-dos-blakestone` e `acc-dos-hocus` passano.

## Decisioni

1. Il ramo di integrazione è congelato a fb9dd4c1a. Su questa build girano smoke e acceptance completa, e da essa si costruisce l'immagine hardware da 1 GiB per il ritorno del proprietario (12 novembre 22:00).
2. Raptor (uscita dal menu) e Shadow Warrior (4C01 prima della grafica) restano fallimenti noti di questa immagine e vengono registrati nel riepilogo della consegna.
