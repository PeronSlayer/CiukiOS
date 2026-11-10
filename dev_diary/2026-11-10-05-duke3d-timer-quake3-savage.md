# Duke3D: timer virtuale a tempo reale e modalità Screen Buffered; Quake III in hardware sul Savage

- **Data:** 2026-11-10 23:15
- **Tipo:** prova hardware, correzione, decisione

## Fatti

1. **Duke3D sul T23 (pacchetto 10, identità 982b2c54, avvio 48):**
   - segnalazioni del proprietario:
     - in alcuni punti rallentano il gioco e la musica;
     - a volte la pistola appare trasparente;
   - l'audio non ha avuto underrun durante il gioco e la VM ha ricevuto il 65-74 % della CPU.
2. **Causa dei rallentamenti:**
   - il timer virtuale della VM DOS (`dosvm_pit_sync`) avanzava solo mentre il guest era in esecuzione o il monitor gestiva il suo I/O;
   - si fermava durante il resto del lavoro del monitor e mentre giravano altri task, perciò scorreva al 68-76 % del tempo reale;
   - il tempo di gioco di Duke3D (task a 120 Hz) e la musica OPL usano lo stesso interrupt del timer, quindi rallentavano insieme;
   - le altre ipotesi misurate sulle stesse finestre sono minori (1-4 % o pochi ms ogni 5 s): tick uniti o in ritardo, `rm_int` vettore FE, `vga_io`, `host_irq`.
3. **Correzione (fx-duke-t23):**
   - il timer virtuale segue il tempo reale mentre la VM non è parcheggiata, come l'8254, DOSBox e Windows 9x;
   - il vecchio orologio resta come minimo per intervallo e l'eventuale anticipo viene restituito;
   - la gestione dei tasti tenuti premuti mantiene il vecchio orologio;
   - nel replay con i carichi del T23 il timer passa dal 45-72 % al 100 % del tempo reale.
4. **Causa della pistola trasparente:**
   - con `ScreenMode = 0` (modo chain del motore Build) il gioco ruota 4 pagine e attende il ritracciamento verticale solo con 2 pagine (`ENGINE.C` del 1995);
   - a 200-287 fotogrammi al secondo disegna nella pagina visibile.
   - La VM passa direttamente all'adattatore le scritture dell'indirizzo di inizio pagina e lascia la porta 3DAh all'hardware, quindi non è la causa.
5. **Quake III sul Savage (fx-q3-savage):**
   - scissor in hardware, come `savage_emit_clip_rect_s4` di Linux;
   - dimensione massima delle texture calcolata dalla memoria, come `driCalculateMaxTextureLevels` di Mesa: 512 sul T23;
   - GL_CLAMP gestito come in Mesa;
   - trasferimenti a fette da 200 ms che riprendono dal punto raggiunto, con perdite di contesto non permanenti.
   - Il replay degli stati che il T23 rifiutava dà 199 triangoli sulla GPU e 0 sulla CPU.

## Decisioni

1. **Duke3D: il disco dei giochi genera `ScreenMode = 2` (Screen Buffered):**
   - il fotogramma viene disegnato in memoria e copiato intero, come nell'installazione già usata per i 20 giochi;
   - il percorso hardware della VGA resta invariato, secondo il metodo dei driver del 2026-11-10 (fidarsi dell'hardware).
2. **Integrazione:** entrambe le correzioni sono nel ramo `wt/beta-img34it` (`571800816`, `663a9a415`) e andranno nell'immagine completa che il proprietario riceverà al suo ritorno.

## Riferimenti

- Direttive `fx-duke-t23` e `fx-q3-savage`.
- Validazioni `docs/validation/fx-duke-t23.md` e `docs/validation/fx-q3-savage.md` (ramo `wt/beta-img34it`).
