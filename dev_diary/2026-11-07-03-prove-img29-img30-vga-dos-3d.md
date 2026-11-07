# Prove di img29 e img30, accesso diretto alla VGA per il DOS a schermo intero, qualificazione 3D

- **Data:** 2026-11-08 00:05
- **Tipo:** prova hardware, integrazione, verifica, decisione

## Fatti

1. **Blocco della workstation (2026-11-07 14:04):** durante l'acceptance di img28b il computer di sviluppo si è bloccato senza OOM, MCE o oops nel journal. Il commit in scrittura in quel momento ha lasciato sei oggetti git vuoti e il ramo `wt/beta-img29` puntava a uno di essi. Ripristino: oggetti vuoti rimossi, ramo riportato all'ultimo commit del reflog, commit rifatto; `git fsck` pulito. Stesso quadro della RAM instabile già registrata il 2026-10-31.
2. **img29** (immagine hardware `de346273…`, standard `98eecb69…`), prova del proprietario: accelerazione 2D e 3D fallita, giochi DOS non a schermo intero e lenti. Dal log:
   - la prova 3D a dimensione piena falliva sul quarto scenario (256 triangoli) perché il limite di 20 ms per l'intera lista la interrompeva a metà di un triangolo, senza il comando finale;
   - dopo il reset il motore era fermo, ma il controllo di inattività più severo di quello di X.Org lo dichiarava bloccato e spegneva anche il 2D;
   - con l'acceleratore in quarantena, la richiesta di registri del driver di modalità falliva e ogni richiesta DOS a schermo intero restava in finestra.
3. **img30** (immagine hardware `18cc885e…`, standard `14ccc19d…`): contiene le correzioni fx-t29 (liste 3D in finestre chiuse da fence, test di reset di X.Org, schermo intero tramite il BIOS video quando l'acceleratore è in quarantena). Prova del proprietario: Duke Nukem 3D e Quake III con gli stessi problemi di sempre. Dal log:
   - Duke Nukem 3D entra a schermo intero tramite il BIOS video, ma ogni accesso ai registri VGA esce dalla VM: `vga_io exits=125096 us=971009` per finestra, 117176 sulla porta 3C4h;
   - la prova 3D a 640×480 viene rifiutata per un pixel sul bordo di un triangolo, quella a 1024×768 si blocca, la rivalidazione prima di Quake III va in timeout: Quake III gira senza 3D hardware.
4. **Suite host sul tree integrato:** la suite kernel si fermava al primo passo rosso del ciclo di storage, quindi la parte successiva non era mai stata eseguita. Corretti alla fonte 14 passi rossi, di cui tre nel codice del sistema: percorsi con tre o più barre iniziali di nuovo locali (POSIX), record `[storage] free_count ... source=background` ripristinato, sonda f2 allineata alla scrittura differita. Resta lenta la prova Warcraft II con EMS (tempo speso nel look-ahead DAC), indipendente dalle unioni di img27–img29.
5. **img31** (immagine hardware `1f1b670c…`, standard `2d5e55b9…`): build, smoke, primo caso dell'acceptance e calibrazione di Keen 4 passati. La revisione del 3D ha chiesto due correzioni prima della consegna.

## Decisioni

1. **DOS a schermo intero:** come il VDD di Windows 98, la VM che possiede lo schermo tramite il BIOS video accede direttamente ai registri VGA del sequencer, del controller grafico, dell'attribute controller e del DAC. Ad ogni uscita lo stato viene riletto dalla scheda prima di riattivare l'intercettazione. I registri CRTC (3B4h/3B5h, 3D4h/3D5h) restano intercettati e filtrati a CR00h–CR18h, quindi i blocchi S3 CR38h/CR39h non raggiungono mai la scheda. I registri estesi del sequencer S3 vengono salvati all'ingresso e ripristinati prima del ritorno al desktop. Sulla sequenza registrata di img30 le uscite VGA scendono da 125720 a 140 su 125722 cicli.
2. **Schermo intero con acceleratore in quarantena:** il conflitto sulla richiesta dei registri seleziona il BIOS video (`refusal=accelerator-lease`) invece di rifiutare.
3. **3D:**
   - lo scenario di prova a 256 triangoli non ha più vertici sul bordo esatto di campionamento; il modello di riferimento non cambia;
   - le attese di fence del 3D hanno un limite di 500 ms (Linux savage: 1 s e 5 s); dopo 20 ms l'attesa deve cedere il processore;
   - la rivalidazione prima di un gioco conta il tempo del motore, non il tempo in cui il processore serve altri thread;
   - un guasto 3D contenuto nella memoria fuori schermo non spegne il 2D se il 2D supera inattività e autotest; il desktop disegnato dal processore continua anche con stato `07c00000`, scelta di CiukiOS e non regola del produttore.
4. **Acceptance:** l'acceptance di un'immagine superata viene fermata appena esiste la candidata successiva; la prova completa gira solo sulla candidata.
