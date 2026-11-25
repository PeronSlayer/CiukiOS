# Pacchetti upd12s e upd12t sulla macchina di prova: pannello LCD, accelerazione, Worms e Half-Life

- **Data:** 2026-11-24
- **Tipo:** correzione, analisi hardware, integrazione, decisione
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`; upd12s target 20982dea su base upd12r 8335db5f;
  upd12t identità 3af2947b su base upd12s; upd12u f16c8d57 costruito e non installato
- **Stato:** completato (upd12t installato; correzioni successive unite nel ramo di integrazione)

## Fatti

1. **upd12s installato (boot 76).** Quake III partiva in software (`[gl] target_unqualified`, apertura Mesa
   `EACCES`). Non era una regressione del pacchetto: il panic di Half-Life del boot 73 era avvenuto durante il
   cambio modo 2D del Savage, il marcatore DM8 era rimasto "attempt retained" e dal boot 74 l'accelerazione Savage
   risultava disattivata. Dopo il ripristino dell'accelerazione (boot 77) il Savage è stato sondato e il 3D
   considerato affidabile: q3timedemo 30,6 fps in hardware.
2. **Accelerazione (fx-glacc).** Politica a due fallimenti come il rilevamento dei dispositivi di Windows 98
   (ASD): un tentativo fallito non disattiva da solo l'accelerazione, una seconda conferma sì; un panic estraneo per
   avvio non conta. Strumento `ciuki-accel` per stato e ripristino da terminale.
3. **Pannello LCD spento durante il timedemo.** Il gioco proseguiva con lo schermo spento: dopo il cambio modo il
   BIOS lasciava spento il pannello. Correzione fx-panelbios: sincronizzazione con il BIOS tramite VBE 4F14h
   sottofunzione 0003h e controllo dello stato del pannello a ogni cambio modo; unita con le correzioni della
   revisione.
4. **upd12t installato.** Risultati del proprietario: StarCraft "gira molto bene"; Worms con menu migliore e
   partita rapida fluida, ma introduzione che sfarfalla e mouse che "schizza" nella visuale di gioco; Half-Life senza
   panic, menu disegnato male prima di comporsi, caricamento lento, gioco a 14–25 fps, Alt+F4 senza effetto.
5. **Cause trovate e corrette dopo upd12t (unite nel ramo di integrazione).**
   - Sfarfallio di Worms (fx-wormsflick): `Flip` sulla superficie primaria ruotava i tre buffer della catena
     invece di scambiare solo front e target come Windows, quindi ogni tre frame tornava un buffer vecchio
     (20 Hz). La palette ora si carica insieme al suo frame al ritorno verticale (record ABI
     `W32_DISPLAY_FRAME_RETRACE`). Due revisioni Codex: 4 punti chiusi con test.
   - Mouse di Worms (fx-wormsmouse, sette giri): `SetCursorPos` mandava solo `DESK_V3_WARP` al desktop e mai
     alla route del kernel, quindi ogni `WM_MOUSEMOVE` portava tutta la distanza dal centro. Ora il warp passa
     dalla route, i record di movimento vengono riaccodati come in Wine (`merge_mousemove`), il WINDOW_AT risponde
     nello stesso turno del warp e `WindowFromPoint` segue lo z-order del desktop senza cache negativa.
   - Lentezza di Half-Life (fx-hlperf): circa cinque round trip al desktop per frame (warp e
     `DESK_V3_POINTER`/ClipCursor ripetuto); user32 non manda più puntatori identici. Il valore `bound=gpu` era un
     artefatto dello stimatore. Il registro usa una cache di `RegCreateKeyEx` invalidata per timbro. Alt+F4 ignorato
     è il comportamento di Windows con un gioco a schermo intero: l'autotest esce dal menu.
   - Errore 87 negli installatori (instacc r9): il validatore dei record di spawn rifiutava
     `W32_SPAWN_EXPLICIT_IMAGE`, quindi falliva ogni `CreateProcess` con `lpApplicationName` (regressione nel solo
     ramo di integrazione, non in upd12t).
   - Revoca del lease durante una transazione DRM (fx-revokebusy): la revoca attende la fine della transazione.
   - Logon (fx-logonframe): il frame da circa 480 ms del self-test `core.logon_motion` era una richiesta LOGON
     sincrona dal ciclo di disegno; ora invii asincroni con ritentativo e risposte raccolte nei tick successivi.
   - DirectPlay su LAN: la partenza di un giocatore chiudeva la sessione; `TCP_MAXRTX` 6, lan-t23 5/5 PASS.

## Decisioni

- **Proprietario:** un solo pacchetto completo dopo il rientro, verificato prima della consegna; nessun pacchetto
  intermedio e nessuna azione sulla macchina di prova durante l'assenza (dal 24/11 sera, due giorni).
- **Proprietario:** il puntatore del mouse nei giochi deve essere gestibile in ogni visuale (correzione wormsmouse).
- **Lead:** upd12u (f16c8d57) è superato e non va installato; il prossimo pacchetto parte dalla base upd12t
  (3af2947b).

## Verifica

- upd12s: smoke 4/4, acc-desktop-cd due volte, acc-dos-doom PASS; upd12t: smoke 4/4, acc-desktop-cd due volte,
  acc-dos-doom, lan-t23 DirectPlay TCP/IPX PASS.
- Sulla macchina di prova: q3timedemo 30,6 fps hardware (boot 77); prove manuali del proprietario su upd12t.
- Correzioni successive: suite host mirate (ddraw, user32, display, presenter, lease, logon) e revisioni Codex di
  conformità al progetto chiuse prima del merge.

## Riferimenti

- `docs/validation/fx-panelbios.md`, `fx-glacc.md`, `fx-wormsflick.md`, `fx-wormsmouse.md`, `fx-hlperf.md`,
  `fx-logonframe.md`
- Voce precedente: [2026-11-24-01](2026-11-24-01-integrazione-notturna-upd12r.md)
