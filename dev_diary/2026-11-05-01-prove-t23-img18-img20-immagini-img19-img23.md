# Prove hardware di img18 e img20, immagini da img19 a img23

- **Data:** 2026-11-05 08:50
- **Tipo:** prova hardware, integrazione, verifica, decisione

## Fatti

1. **Prova di beta-img18 sull'hardware reale** (immagine hardware `ff2e9e22…`, log in `legacy/local/physical/ff2e9e22`).
   - Il sistema è più fluido e i programmi Win32 si aprono quasi subito.
   - Problemi segnalati dal proprietario:
     - l'installer di Quake III fa il log off alla fine;
     - Quake III e OpenGL vanno a circa 5 fps;
     - Warcraft II e Duke Nukem 3D sono lenti;
     - la chiavetta USB viene espulsa appena si caricano i file;
     - manca uno strumento di partizionamento: C: è di 512 MiB.
   - Dal log:
     - **Log off:** un `poll` del desktop esauriva i pool da 8/16 slot e restituiva ENOMEM. Il desktop terminava e la sessione veniva chiusa come crash.
     - **USB:** una richiesta annullata con budget zero diventava `invalid_csw` e il dispositivo veniva messo in quarantena.
     - **Quake III:** la verifica 3D della SuperSavage all'avvio veniva rifiutata, quindi giravano il rasterizzatore software e il presenter a copia.
     - **Warcraft II:** vincolato dal monitor (uscite CLI/STI/PUSHF/POPF e INT 21h/2Ch).

2. **Lavori integrati, da img19 a img23** (Codex `gpt-6.1-sol`, ognuno con review):
   - fx-t23-q3logoff, fx-t23-usbeject, fx-t23-w32start (protezione delle sezioni a lotti, rebind COW limitato);
   - fx-t23-perfdos (fast path per tempo, flag e mouse nel monitor);
   - fx-vme (VME con la semantica dei flag di Windows 98 e opzione per programma);
   - fx-dossched (priorità al VM DOS in primo piano, IRQ SB puntuali, coalescenza del PIT);
   - fx-dosvga (shadow VGA, palette a lotti);
   - fx-dpmi10 (0A00h);
   - fx-t23-perfgl, fx-swgl-sse (span SSE1/MMX esatti, da 2,17 a 2,28× sul replay 640×480);
   - fx-savage-probe2 (formato di destinazione MM485DC bit 31, diagnostica a stadi);
   - fx-diskmgmt (Gestione disco con atomicità a livello di tabella);
   - fx-acc18, fx-acc18b, fx-acc-lowdisk, fx-integ18, fx-integ18k, fx-integ19, fx-betadocs2.

3. **img19** (hardware `9670a97c…`). Prima delle 22:00 il proprietario ha autorizzato la consegna senza acceptance; suite e acceptance sono girate in parallelo.
   - La build si è fermata su due cose:
     - la qualifica del fork CiukiDOS, rigenerata dallo stage h57;
     - lo stub `dosvm_fullscreen_dac_write` mancante nell'harness della CPU guest.
   - **L'esplorazione dei giochi ha rivelato una regressione:** 5 titoli non tornavano al desktop e Blake Stone non produceva audio digitale. Cause (fx-acc19):
     - l'orologio PIT calibrato si fermava durante le attese BIOS/idle, quindi un break ritardato bloccava il tasto successivo;
     - fx-dosvga lasciava la VGA a schermo intero fuori dai fast path.

4. **Prova di img20 sull'hardware** (hardware `cd53a2ab…`, log in `legacy/local/physical/cd53a2ab`).
   - **USB:** corretto. Gli altri problemi restano.
   - **Verifica 3D:** scrive correttamente Z (`z=16384`, `outside_z=65535`), ma il colore e la copia valgono 00000000. Causa trovata da fx-t20-savage-color: i comandi di copia BCI usati dalla rilettura avevano l'ordine dei descrittori invertito (14c0/0d40).
   - **Schermo intero nativo:** `native_supersavage` rifiuta ogni ingresso a schermo intero (`result=-95`), anche su img18, quindi si usa il mode set firmware.
   - **SSE:** il percorso SSE era attivo; i frame registrati passano da 23 a 26.
   - **Warcraft II:** è un client DPMI ring 3, quindi VME non lo accelera.

5. **img21** (hardware `6c5c1eaa…`), **img22** (hardware `062078a3…`, con fx-t20-dospm) e **img23** (hardware `228c58a9…`, con fx-acc21).
   - Su img23 l'esplorazione dei giochi rientra al desktop per 17 titoli su 19.
   - Shadow Warrior e Wacky Wheels dipendono dalla ricetta:
     - in Shadow Warrior un nemico uccide il giocatore durante i 30 s di gioco scriptati;
     - in Wacky Wheels i tasti di gioco arrivano durante l'anteprima della pista e l'uscita finisce nella demo.
   - fx-swcal corregge solo queste due ricette. Le altre 18 restano identiche.

## Decisioni

1. **VME:** si segue Windows 95/98 sui Pentium.
   - VME è attivo per tutte le sessioni DOS, con la semantica nativa dei flag.
   - Proprietà > Avanzate ha l'opzione per disattivarlo per un singolo programma.
2. **PVI per i client DPMI** (fx-t20-dospm): solo per sequenze CLI…STI residenti, senza prefissi. POPF, IRET e i percorsi SS restano monitorati. È gated da CPUID e dall'opzione per programma.
3. **Gestione disco:** se una scrittura fallisce o manca la corrente, la tabella delle partizioni è o l'originale completa o la nuova completa. Le altre partizioni non vengono mai scritte. La destinazione resta non montabile anziché valida a metà.
4. **dosvga:** le porte AC/DAC che non si possono rileggere senza perdita restano intercettate, con lo stato nascosto in shadow. Il carico della palette VBE viene ridotto nel monitor, non concedendo l'accesso diretto alle porte.
5. **Schermo intero DOS sui pannelli LCD SuperSavage:** resta il mode set firmware. Non esiste una sequenza documentata per il pannello. Il costo misurato è nelle uscite del monitor, non nella presentazione.
6. **Revisioni ripetute con P2 marginali** (fx-acc21): l'integrazione avviene quando non restano P0 o P1. I P2 seguenti entrano nell'immagine successiva.
