# Pacchetto upd13g: Half-Life visibile, caricamento, cinematiche e frequenza di Quake III, front buffer sullo scanout

- **Data:** 2026-12-04
- **Tipo:** decisione, correzione, integrazione, verifica su hardware
- **Versione/commit:** 1.0.0-beta.1; `wt/upd13g` 743466697, `wt/beta-img53L` 7bef4623c; immagine ff7aa389
- **Stato:** upd13g installato sulla macchina di prova (identità a7ceb32a, boot 124); verifica dei giochi in attesa
- **Completa:** [2026-12-04-01](2026-12-04-01-probe-3d-savage-upd13e-upd13f.md)

## Difetti segnalati su upd13f (boot 122)

1. **Half-Life: schermo nero a 640x480x16.**
   - Il launcher disegnava normalmente, ma ogni frame veniva presentato solo spostando lo scanout sul buffer
     residente fuori schermo (`present2d method=flip row=480`).
   - Su upd13c, senza il primary residente di fx-hlaccel, lo stesso launcher era visibile.
2. **Quake III: caricamento in single player di circa 46 s.**
   - Circa 11 s di letture: circa 4000 coppie seek+read da 512 byte al secondo, circa 95 µs per chiamata.
   - Circa 21 s senza letture né disegno: circa 265 richieste al secondo al desktop (opcode 135).
3. **Quake III: cinematiche con l'audio ma senza immagine.**
4. **Quake III: frequenza instabile.** Il proprietario vuole 30 fps stabili a 1024x768 con dettagli medi. Nei secondi
   limitati dalla CPU: 27,7 fps a 800x600 e 20,7 a 1024x768. Il processo del desktop costava 4,8 e 8,4 ms per frame.

## Cause e correzioni

- **fx-hlblack (745cc7431).** Il difetto era nel presentatore comune di USER (`sdk/win32/user32/display.c`):
  - il front residente arrivava dopo che il primary era entrato nel back buffer in RAM, e `primary_swap` non caricava
    l'immagine prima di SHOW;
  - un primary tardivo riceveva solo il danno successivo;
  - una COPY da una finestra dimenticata dal kernel fermava il presentatore (`gdi-halted error=22`).

  La sequenza di flip della Savage è quella di `SavageDoAdjustFrame` di xf86-video-savage 2.3.9 ed è rimasta
  invariata.
- **fx-hlblack2 (01f26ab0b).** Il resto della stessa classe di difetti:
  - un primary residente tardivo parte come copia della riga 0;
  - DirectDraw carica il primary disegnato in RAM;
  - l'immagine di appoggio GDI segue le operazioni del motore, invece di rileggere tutta la superficie a ogni
    primitiva (fino a 468 ms);
  - le letture dalla VRAM avvengono a parole di 32 bit;
  - USER restituisce le finestre durante la composizione del desktop.
- **fx-q3load (85610a0d0).**
  - Seek e letture fino a un pezzo di relay, servite interamente dalla cache, girano sotto un solo blocco dello spazio
    dei nomi, con gli stessi controlli del percorso completo (lock di intervallo inclusi).
  - Un lock libero del filesystem si prende in una sezione, e il rilascio sveglia solo i task in attesa.
  - La finestra console nascosta di Quake III non chiede più il focus al desktop a ogni riga di log.
- **fx-q3fps30 (8ad7cea65).**
  - Un thread solo nel suo gruppo di input legge e aggiorna lo stato di input senza chiedere al desktop: il desktop
    imposta `CIUKI_USER_INPUT_PRIVATE` nelle risposte.
  - Le `recvfrom` vuote su socket datagram vengono risposte nel chiamante.
  - Al merge con fx-q3load, che usava lo stesso bit con il significato opposto (SHARED), è stata tenuta la variante
    PRIVATE: un thread conta come solo soltanto dopo la conferma del desktop.
- **fx-q3cin (da2c802ae).**
  - Con il mouse DirectInput acquisito in modo esclusivo, USER accodava anche `WM_LBUTTONDOWN`, che Windows in quel
    modo non genera. Quake III riceveva ogni clic due volte.
  - La voce Cinematiche partiva quindi due volte, e `ui_cinematics` rimetteva il menu sopra la cinematica.
  - Ora USER invia l'evento solo a DirectInput. Lo stato dei tasti del mouse resta aggiornato (diverso da Wine;
    accettato dal proprietario).
- **fx-q3scanout (dd1feee88).** Vedi la decisione sotto. La copia `SAVAGE_CMD_SWAP` di Mesa scrive lo scanout: una
  copia a schermo intero per frame invece di due. Mesa e il DRM savage di Linux restano invariati;
  `third_party/linux-savage-drm/PATCHES.md` registra solo i dati `front_offset`/`front_bd`.

## Decisione del proprietario (2026-12-04 15:52)

Per i 30 fps stabili a 1024x768, mentre un client GL tiene il lease esclusivo a schermo intero, il suo front buffer è
lo scanout, come nel modo esclusivo di Windows e nel DRI originale.

È stata respinta l'alternativa di presentare direttamente il back plane, saltando la chiamata di swap di Mesa, perché
devia dal codice originale.

Le altre famiglie mantengono il front privato o i flip. La stima, con fx-q3fps30, è di circa 26–27 fps a 1024x768:
il dato reale si legge dal log della macchina di prova.

## Verifica

- **Suite host delle aree, su `wt/upd13g`, tutte verdi:**
  - USER, GDI, DirectDraw, deskaccel, input;
  - presentatore (21 test in tre gruppi, cicli a schermo intero di tutte le famiglie);
  - Mesa savage, Mesa WGL, render3d owner e mesa_async, fbdev, owner Savage;
  - kmod (8 gruppi), ABI (5429 controlli), kernel_compile, regressioni VCACHE chaincache/w32write;
  - thread input, v3, lease input, lwIP fx-q3net.
- **Fallimenti osservati, non regressioni:**
  - `fullscreen_lifecycle_families` è fallito per mach64 e rage128 con dieci suite in parallelo
    (`RegisterClassA` errore 1016) e passa da solo;
  - `test_accellost` (matrox) e `display_driver_model` (`display_driver_test.c:412`) falliscono anche sulla base.
- **Build canonica:** immagine ff7aa389, commit 7bef4623c (hash dello strato Wine aggiornati).
- **QEMU:**
  - smoke 4/4;
  - primi casi 5/5: acc-files-resident, acc-desktop-cd, acc-accounts, acc-safe-restart-shutdown,
    acc-indexed-ddraw-640.
- **Pacchetto:** 82 file, 70 patch, 15,8 MB, base f3151717 → target a7ceb32a.
- **Macchina di prova:**
  - pacchetto installato, boot 124;
  - prova 3D: due tentativi rinviati per contesa (`budget_phase`), poi `result=qualified hardware=1` al terzo.
- **Non ancora verificato sull'hardware:** Half-Life visibile, tempi di caricamento, cinematiche, frequenza a
  1024x768.

## Riferimenti

- Direttive: `docs/directives/fx-hlblack.md`, `fx-hlblack2.md`, `fx-q3load.md`, `fx-q3fps30.md`, `fx-q3cin.md`,
  `fx-q3scanout.md`.
- Validazione: `docs/validation/fx-hlblack.md`, `fx-hlblack2.md`, `fx-q3load.md`, `fx-q3fps30.md`,
  `fx-q3cin.md`, `fx-q3scanout.md`.
