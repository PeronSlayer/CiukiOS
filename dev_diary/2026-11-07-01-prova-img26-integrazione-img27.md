# Prova di img26, integrazione delle lane della beta in img27

- **Data:** 2026-11-07 00:45
- **Tipo:** prova hardware, integrazione, verifica, decisione

## Fatti

1. **img26 sull'hardware reale** (immagine hardware `22238e8a…`, standard `78cbff59…`, log in `legacy/local/physical/22238e8a`). Il proprietario riporta prove andate male, riavvio e spegnimento compresi. Dai log:
   - **3D:** la verifica a dimensione piena falliva con `-5`, metteva in quarantena il motore e faceva perdere anche il percorso minimo, che img25 qualificava. Causa: un'attesa del motore di circa 1,3 ms contro una pulizia 640×480 più lunga.
   - **DOS:** con Duke Nukem 3D il percorso lean non veniva mai preso (`lean=0 fast=0 reason=idle`). Causa: alcuni ritorni del polling della tastiera via IRET VME non nativo e l'ordine degli IRQ.
   - **Win32:** il servizio console rifiutava la connessione del desktop prima dell'attivazione del display, e il validatore dei record rifiutava LISTEN.
   - **Desktop:** i blocchi da 500–700 ms cadevano tutti in una sessione DOS a schermo intero, in cui il desktop riceve il 5 % della CPU; il polling delle cartelle la consumava.
   - **Riavvio e spegnimento:** il worker di pulizia non si poteva creare (`-11`, limite di 16 thread del processo), e la verifica hash dell'immagine DOS partiva durante la chiusura della sessione.
2. **Acceptance di img26:** 47 PASS, 21 FAIL, 16 NOT_RUN.
   - Sei fallimenti sono riavvio e spegnimento, sei sono calibrazioni da rifare, tre sono download.
   - **logoff e self-test:** limite di 16 thread.
   - **DirectDraw indicizzato:** mancava `WM_ACTIVATEAPP(FALSE)` prima della perdita della superficie con Alt+Tab.
   - **Estensori DOS:** PMODE/W legge CR0 in V86 e non c'era emulazione.
   - **Download con permesso negato:** nei boot di prova il volume di sistema non era vincolato alla policy.
3. **Lane della beta (fx-bc):** tutte e 16 hanno raggiunto uno stato committato e revisionato. Unite in img27 insieme alle correzioni fx-t26 e fx-acc27:
   - w32a, w32b, fm1, fm2, pwst, d3d, pr, mm, nw2, nw1, ax, dos, ntfsw;
   - w16rt e w16ui, uniti in un solo ramo;
   - acc26 rounds 2–3.
   Le suite host integrate hanno trovato difetti reali, corretti alla fonte:
   - lock di namespace senza limite in `vn_handle` e `vn_open` (nw1);
   - icona Risorse di rete senza chiave di posizione (nw2);
   - log del deframmentatore cercato a ogni mount, con il mount lazy da 517 letture (pwst con fx-diskmgmt2);
   - export CLP dei metafile senza modalità di mapping (pr);
   - collisioni di opcode e azioni ABI tra lane.
4. **Codex** ha esaurito il credito il 2026-11-06 alle 15:32, fino al 12 novembre. Implementazione e review sono passate ad agent Claude Opus.
5. **img27** (hardware `ee9d918e…`, standard `e80d3ed8…`): build canonica, T1 e smoke QEMU passati su `qemu-t23` e `qemu-desktop-2002`.
   - La ISO di Setup non era generata, perché `/System/Win16` non aveva un componente; corretto dopo la build.
   - Nella suite kernel finale restano due passi rossi (inventario delle sezioni con interrupt disattivati, test dei dispositivi), in correzione.

## Decisioni

1. **3D:**
   - un blocco reale del motore viene azzerato con la sequenza CR66 del vendor e addebitato al 3D, non al 2D;
   - un fallimento opzionale non toglie mai il percorso minimo qualificato;
   - se falliscono entrambi i reset, il disegno del desktop via CPU riprende solo quando il lavoro bloccato riguardava esclusivamente memoria 3D fuori schermo, come X.Org savage.
2. **FAT, contratto C2:** l'ordine dati → catena FAT → voce di directory resta, ma applicato a lotti di estensione tramite write-behind, sul modello del lazy writer di VCACHE di Windows 98. Su 32 MiB i flush sono passati da 80,09 a 2,125 per MiB.
3. **Modalità CiukiDOS reale:** come in Windows 98, "Riavvia in modalità CiukiDOS" esegue uno spegnimento pulito, imposta una selezione di avvio una tantum nel loader, avvia CiukiDOS in modalità reale con i file del programma e al termine torna a CiukiOS.
4. **Unione delle lane:**
   - **stampa:** si tiene il modello LPT di pr, con sopra il FIFO ECP di dos; il recupero dei lavori di stampa è quello di pr;
   - **General MIDI:** si tiene il motore di mm, con sopra le 36 voci su due OPL3 e i controller di dos;
   - **Condivisione:** quella di nw2;
   - **Registratore di suoni:** quello di mm;
   - **Connetti/Disconnetti unità di rete:** nel menu Strumenti di fm1, con i dialoghi di nw1.
5. **ABI:** `CIUKI_POWER_END_SESSION` diventa 12 e il suo annullamento 13; `MEDIA_GET_PAGER` diventa 0x4d25.
6. **Loader:** la riserva di 512 byte resta. Il codice è stato ridotto di 120 byte.
7. **Alt+Tab con un solo programma a schermo intero:** porta al desktop. Windows 98 resterebbe sul programma; si accetta per permettere sempre il ritorno al desktop.
8. **Stampa di rete:** non ancora collegata. Le chiamate sono predefinite weak che restituiscono `ENETDOWN`, con un flag esplicito `cp_network_provider`. Il collegamento tra la stampa di pr e il client SMB di nw1 va in img28.
