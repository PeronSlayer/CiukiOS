# Pacchetto B: collaudo completo, cause trovate e moduli del kernel K2 nell'integrazione

- **Data:** 2026-11-26 (fino alle 02:20 del 2026-11-27)
- **Tipo:** decisione, integrazione, correzione, prova QEMU
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`; candidato B 785bdf3ce (immagine 97a4e40b2c9a5805);
  integrazione con K2 cf1d232a7
- **Stato:** in corso
- **Completa:** [2026-11-25-02](2026-11-25-02-decisioni-proprietario-integrazione-build.md)

## Decisioni

- **Proprietario, delega al lead:** per Trident Blade il renderer viene completato dentro Mesa 6.5.3, con le
  aggiunte di CiukiOS elencate come modifiche a upstream; lo stesso metodo vale per i740 e SiS 315/330 se non si
  trova un sorgente storico completo. Sul Voodoo2 resta la correzione del registro del chroma key.
- **Proprietario, pacchetto:** il pacchetto di aggiornamento è il candidato B, consegnato al mattino dopo il collaudo
  completo (acc-t23 e acc-installers) della notte.
- **Proprietario, conferma delle scelte del lead:**
  - soglia del kernel all'80 % del limite del loader (16 MiB) come ponte fino ai moduli K2;
  - patch 0002 del driver Mesa i915 per l'830M;
  - "Disattiva" offerto su ogni dispositivo, come in Gestione periferiche di Windows 98;
  - la demo di Quake III installata sulla macchina di prova resta: il pacchetto non la rimuove;
  - le scelte tecniche dei lane: renderer Trident, chroma Voodoo2, limitazione del flusso di comandi nel DDX R300,
    scritture mediate per i driver NDIS, condivisione dei buffer di nouveau con flink DRI2 come Linux.
- **Lead, conseguenze tecniche:**
  - `RADEON_KMS_LINK` è ritirato con K2: RADEON.CKM collega sempre l'oggetto KMS, mai VMM.ELF.
  - Pagine di codice ANSI dei driver NDIS: la tabella 1252 è condivisa tra kernel e kernel32, come la code page di
    sistema di Windows 98 per le lingue inglese e italiana.
  - GetTempPath dei programmi Win32 restituisce `C:\WINDOWS\TEMP\`, che il kernel associa alla cartella Temp
    dell'utente; i programmi nativi mantengono il loro percorso.

## Fatti

1. **Build canonica, interruzioni corrette:**
   - `round()` assente in msvcrt di Windows 98: aggiunta una funzione equivalente nella colla PE di Mesa;
   - l'audit ISA di `emms` ora accetta anche le funzioni `_ReadRGBASpan*` di Mesa;
   - stub `drm_prime_sg_to_dma_addr_array` duplicato in nouveau61, tolto perché lo strato DRM condiviso lo
     definisce;
   - la ricetta Voodoo carica `scripts/win32/voodoo.py` per percorso;
   - margine della mappa d'avvio ripristinato (fx-bootmap3);
   - nuovi file Voodoo/Glide e i sorgenti `linux-sata` assegnati ai componenti del CD.
2. **Cause trovate e corrette:**
   - schermo occupato dalla ricerca VESA (Shadow Warrior ora passa);
   - letture disco DOS trattenute 70–250 ms dalla priorità prestata dall'esecutore (classe P_DEVICE);
   - la finestra DOS si chiudeva dopo il primo programma del batch, così PMWPROOF non partiva mai: ora si chiude al
     prompt finale (INT 28h all'attesa reale dell'input);
   - ricerca per lettere negli elenchi diversa da Windows ("ciuki" selezionava un altro programma);
   - modificatori azzerati all'apertura di un dialogo da una scorciatoia Ctrl in NetSurf e nel toolkit;
   - "Aggiungi/Rimuovi" abilitato senza selezione;
   - spegnimento con un dialogo modale aperto: ora segue la fine sessione di Windows 98 (WM_QUERYENDSESSION a ogni
     finestra di primo livello, WM_ENDSESSION, dialogo "Termina operazione", AutoEndTasks e i timeout dal registro);
   - suite host del file system 92/92;
   - i frammenti paralleli di una suite di collaudo cancellavano le prove degli altri: ora ogni esecuzione tiene
     almeno 300 cartelle.
3. **Collaudo del candidato B (785bdf3ce, 97a4e40b2c9a5805):**
   - acc-t23: 61 PASS, 6 FAIL, 17 NOT_RUN. Disinstallazione Win32, annullamento download e DOS extender sono
     corretti dopo B. Raptor e Hocus Pocus aspettano l'orologio di gioco nel guest (fx-guestclock). Install Wolf3D
     aspetta la calibrazione.
   - acc-installers: 34 PASS, 14 FAIL. Cinque casi di spegnimento sono coperti da fx-endsession, unito dopo il
     collaudo. Gli altri casi sono installer che avviano programmi DOS o Win16, pipe DOS, riavvio, Wise32 e
     type-ahead, e sono in lavorazione.
4. **Integrazione dopo il collaudo:**
   - K2: ogni famiglia grafica è un modulo caricabile; 17 moduli, Disattiva su ogni bus, margine della mappa d'avvio
     di 5.541.888 byte;
   - fine sessione Windows 98.
   - I lane i915, NV04–NV2x e DDX nouveau ripartono sulla testa con K2. NOUVEAU61_LINK passa a True quando il 2D
     accelerato del DDX nouveau gira in produzione, condizione del proprietario del 25 novembre.
5. **Inventario delle funzioni della beta:** le righe sono state verificate sul codice. I gap reali sono assegnati
   a lane dedicati:
   - Win32: AttachThreadInput, DDE, SetLayout RTL, instradamento MIDI;
   - rete: PAC, connessione automatica Accesso remoto, cache offline, dominio NT, DFS, firma SMB;
   - Direct3D interrogato con altri oggetti DirectDraw vivi.

## Verifica

- Build e collaudo B: risultati riportati sopra; prove per caso in `build/test-runs/` fino alla chiusura dell'analisi.
- Integrazione con K2: build B2, smoke e collaudo completo in corso.

## Aperto

- Panico intermittente del VMM all'avvio della riproduzione automatica sotto carico: non riprodotto da solo; le
  prove ora restano conservate.
- Domanda al proprietario: Point and Print, cioè scaricare ed eseguire dal server di stampa i driver di stampante
  per Windows 98.
