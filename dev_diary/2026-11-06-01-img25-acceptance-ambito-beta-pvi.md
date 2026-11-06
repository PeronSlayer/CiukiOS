# img25: prova, acceptance, ambito completo della beta, decisione su PVI

- **Data:** 2026-11-06 02:45
- **Tipo:** prova hardware, verifica, decisione

## Fatti

1. **img25 sull'hardware reale** (immagine hardware `0855c176…`, standard `940c330e…`, ISO `8c61badf…`).
   - **Storm VIP di VME:** `vme_vip_gp` è sceso da 13932 a 15.
   - **Panic di boot in memoria bassa** (`vmm: no page for kernel table 1020`): corretto da fx-lowmem, che libera 3,16 MiB sotto i 16 MiB e aggiunge un controllo in build.
   - **Duke Nukem 3D resta vincolato dal monitor.**
     - Nessuna uscita prende il percorso lean o fast (`lean=0`, `fast=0`).
     - Ogni uscita costa da 23 a 31 µs e il monitor pesa tra 470 e 670 ‰.
     - La catena IRQ0 di DPMI 0302h, che passa da INT FEh ax=1046, costa 118 µs a chiamata.
     - `pm_flags` costa 445 ms per finestra.
   - Il proprietario segnala che anche le finestre Win32 sono lente e che l'installer di Half-Life disegna male gli elementi.
2. **Acceptance `acc-t23` di img25:** BLOCKED, con 42 PASS, 8 FAIL e 34 NOT_RUN.
   - Fallimenti:
     - Wolfenstein 3D: corretto in img26 da fx-acc25;
     - Duke Nukem 3D: cattura audio, corretta da fx-26-dukeaudio;
     - Shadow Warrior, Wacky Wheels, Hocus Pocus e Terminal Velocity: la calibrazione era fatta su un'immagine diversa;
     - Raptor: il frame di gioco non corrisponde;
     - il download NetSurf da 32 MiB finisce in `transport-error`.
   - 19 voci non correlate non sono girate perché dipendono dal download. Le calibrazioni mancanti e i ruoli IPX restano da fare.
3. **Ambito della beta 1.0** (decisione del proprietario, 2026-11-05 23:38).
   - Prima della beta vanno completate tutte le righe parziali o mancanti dell'inventario in Explorer, Accessibilità, compatibilità Win32, Rete (condivisione SMB, unità di rete, Risorse di rete), Pannello di controllo, Multimedia, DOS, risparmio energia, dischi e stampa.
   - Si aggiungono Win16, Direct3D tramite wined3d e la scrittura NTFS.
   - Questo sostituisce le decisioni del 2026-10-20 che rimandavano Win16 e wined3d a dopo la beta.
   - Direttive: fx-bc (12 lane) e fx-bc-big (4 lane).

## Decisioni

1. **Niente PVI senza restrizioni per i client DPMI** (fx-26-pvi3).
   - Con PVI completo, una sequenza PUSHF/CLI/POPF gira senza entrare nel monitor. Così il ripristino dell'IF virtuale dal FLAGS salvato non è più possibile: è la riparazione che Windows 95/98 fa intercettando la prima CLI.
   - Resta il modello già adottato (fx-t20-dospm): PVI solo per le sequenze CLI…STI dimostrate.
   - Il costo misurato sull'hardware sta nel prezzo di ogni uscita (23–31 µs). Si interviene lì e sulla catena IRQ0 (fx-claude-exitcost, fx-26-dpmichain).
   - Di fx-26-pvi3 entrano solo i test di regressione IRET/IRETD (528 scenari).
2. **Lane di rete (fx-bc nw1, nw2, pr).**
   - Le unità di rete passano da uno strato di provider di rete nel VFS, sul modello IFSMgr/MPR di Windows 98, con le mappature salvate per utente.
   - La condivisione usa la sicurezza a livello di condivisione di Windows 98, cioè password per condivisione, senza dominio. Le password stanno in un elenco per utente con hash, come il file PWL.
   - La stampa di rete passa dal client SMB.
3. **Gate dell'acceptance:** una voce dipende solo da ciò che le serve davvero, così un fallimento non nasconde voci non correlate (fx-acc26).
