# Pacchetto upd13l: Half-Life gioca l'Addestramento, costo di Quake III misurato, profilo CPU del ponte OpenGL

- **Data:** 2026-12-05 – 2026-12-06
- **Tipo:** correzione, decisione, verifica su hardware, analisi
- **Versione/commit:** 1.0.0-beta.1
  - `wt/beta-img53L` 370c20f90 (upd13l, immagine 7b37944b).
  - Rami di lavoro `wt/hlstep` (0af1978c5), `wt/q3cpu3` (c532a3ad7), `wt/upd13l`.
- **Stato:** upd13l installato sulla macchina di prova (boot 133, identità 175bf995) e provato dal proprietario.
- **Completa:** [2026-12-05-01](2026-12-05-01-upd13h-e500-upd13k.md)

## upd13k sulla macchina di prova (boot 131)

- **Confermato:**
  - l'Addestramento di Half-Life parte (fx-hltrain);
  - il cursore del lease di Half-Life è promosso a cursore hardware;
  - nessuna attesa sul lock di USER;
  - la prova 3D Savage si qualifica dopo i rinvii per contesa (fx-savprobe3);
  - `[time] step=boot rtc_valid=1`.
- **Difetto, Half-Life:** il gioco esce al primo passo nell'Addestramento.
  - Nel log: `[3d] mesa control_error command=1 error=-22` (CMDBUF rifiutato, `partial=0`) dopo un upload di
    texture, poi `exit code=00000001` al frame 88.
  - Il driver Mesa savage termina il processo su un command buffer rifiutato (`savageFlushCmdBufLocked`).
- **Quake III**, 1024x768, dettagli normali, 16 bit, misurato sui record `[3d] second` con 10 frame o più:

  | | upd13g (boot 124) | upd13k (boot 131) |
  | --- | --- | --- |
  | fps, mediana | 33 | 28 |
  | fps, p10 | 26 | 19 |
  | secondi a 30 fps o più | 63 % | 43 % |

## upd13l

- **fx-hlstep (difetto upstream di Mesa 7.11.2):**
  - `savageUpdateRegister_s4/_s3d` mette temporaneamente `oldRegs.texAddr` a `0xffffffff` come marcatore di
    riemissione.
  - Se il command buffer si riempie a metà aggiornamento, `savageEmitOldRegs` salva il marcatore come stato da
    ripristinare dopo una perdita di contesto.
  - `savage_verify_texaddr` del DRM Linux rifiuta quell'indirizzo con `-EINVAL`.
  - La nostra glue perde il contesto a ogni ioctl, quindi il caso è frequente.
  - **Decisione del proprietario (5 dicembre):** correggere Mesa. Nella copia salvata il marcatore viene sostituito
    dal valore reale del registro. La modifica è elencata in `docs/validation/fx-mesasavage.md`.
  - Ogni sito `-EINVAL` del percorso CMDBUF scrive un record diagnostico, limitato in frequenza:
    `[3d] mesa refusal` e `[3d] mesa refusal-buffer`.
- **fx-q3cpu3:**
  - credito FIFO esatto (MM48C60, come `savage_bci_wait_fifo_s4` di Linux) per i feed che non attendono: il burst è
    ammesso intero come fa `BEGIN_BCI(n)`;
  - nuovi record `[3d] store` (costo degli store diretti, in coda e in attesa) e `[3d] prof-regions` (campioni per
    regione da 1 MiB: eseguibile, DLL, gate, kernel);
  - misura: 55 ns per parola negli store diretti e 99 ns attraverso la coda. Il calo da 33 a 28 fps dipende dalla
    scena, non da un ramo;
  - guadagno stimato: al massimo 1 ms per frame.
- **Proposta non applicata:** mappare la finestra BCI write-combining (circa 2 ms per frame) devierebbe da Linux,
  che non mappa così l'MMIO. Resta in attesa della decisione del proprietario.
- **Verifica:**
  - 19 suite delle aree: Savage, Mesa, render3d, presentatore, latenza, kmod, q3perf, testerlogs, ABI;
  - il test `q3perf3 driver_records` non compilava dal 4 dicembre: corretto dal lead (a707b5f67);
  - build 7b37944b, smoke QEMU 4/4, primi casi 5/5;
  - pacchetto 5,9 MB, base 309120c1 → 175bf995, installato il 5 dicembre alle 18:39.

## Prova del proprietario su upd13l (boot 133)

- Il netlog è completo: 12.693 righe, nessuna mancante.
- **Half-Life:**
  - giocato nell'Addestramento: 1832 frame, 490.548 draw, `rejected=0 control_errors=0`, nessun record
    `refusal`, uscita con codice 0;
  - fps: mediana 28, p10 23, 30 % dei secondi a 30 o più. Su upd13k erano circa 21-22.
- **Quake III:** aperto per 16 s, 106 frame nel menu. Nessun dato di gioco.
- **Profilo CPU di Half-Life:** 46 s di gioco, 37.816 campioni a circa 1 kHz.

  | regione | quota |
  | --- | --- |
  | opengl32.dll (ponte WGL e Mesa savage) | 41 % |
  | motore hw.dll | 18 % |
  | user32 e ntdll | 8 % |
  | kernel | 28 % |
  | di cui store BCI di SAVAGE.CKM | 13 % |
  | di cui memcpy e memcmp del kernel | 3 % |

- **Simboli principali di opengl32:**
  - `gl_lock`/`gl_unlock` (lock globale a ogni chiamata GL);
  - `cost` (interrogazione del costo dopo ogni chiamata);
  - `tid()` (id del thread chiesto al servizio a ogni chiamata);
  - i thunk per chiamata e lo switch di dispatch.
- **Causa:** la Mesa del build PE era single-thread, quindi il ponte serializzava ogni chiamata e rifaceva il
  make-current.
- **Decisione:** direttiva fx-glfast. Una chiamata sul contesto corrente del thread va direttamente in Mesa, come
  fanno opengl32 di Windows e la glapi di Mesa con i thread.

## Riferimenti

- Direttive: `docs/directives/fx-hlstep.md`, `fx-q3cpu3.md`, `fx-glfast.md`.
- Validazione: `docs/validation/fx-hlstep.md`, `fx-q3cpu3.md`, `fx-mesasavage.md`.
