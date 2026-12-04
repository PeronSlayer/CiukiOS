# Prova di qualificazione 3D Savage: regressione su upd13d, correzioni upd13e e upd13f

- **Data:** 2026-12-03 – 2026-12-04
- **Tipo:** correzione, verifica su hardware
- **Versione/commit:** 1.0.0-beta.1; `wt/beta-img53L` 36249dd5c (fx-savprobe, upd13e) e d3639f544 (fx-savprobe2, upd13f)
- **Stato:** completato (upd13f installato sulla macchina di prova, 3D qualificato)
- **Completa:** [2026-12-02-01](2026-12-02-01-upd13c-accelerazione-audio-quake-revisioni.md)

## Fatti

- **upd13d** (identità 280df448) installato sulla macchina di prova (Savage/IX-MV 5333:8c2e).
  - Ai boot 116 e 117 ogni prova di qualificazione 3D terminava con `minimum ... error=-110` e
    `result=blocked reason=engine_probe`.
  - Quake III riceveva `[gl] mesa phase=open result=refused error=-13` e girava in software (`path=convert`).
  - Su upd13c la stessa prova falliva all'avvio ma si qualificava al primo cambio di modo.
- **upd13e** (fx-savprobe, 36249dd5c; identità 1b411ea3, boot 120).
  - Una finestra di CPU di 1 ms completata in ritardo, o un motore che lavora oltre 20 ms, non è più un errore
    -110: le finestre in ritardo vengono contate (`[3d] probe windows late= max_us=`). Al boot 120: 14 finestre in
    ritardo, massimo 141 ms.
  - La prova non si qualificava ancora, per tre motivi:
    - un solo nuovo tentativo per avvio;
    - la prelazione da parte di altri task non era riconosciuta come contesa;
    - il marcatore BEGIN di un tentativo precedente non veniva mai cancellato.
- **upd13f** (fx-savprobe2, d3639f544; immagine 09235849, identità f3151717, boot 122).
  - Fino a 6 nuovi tentativi per worker, a 10 s l'uno dall'altro.
  - Ogni sforamento di fase (`budget_phase`) su un motore ripristinato e inattivo è contesa: il marcatore viene
    cancellato e la prova riprovata.
  - Una qualificazione cancella il BEGIN di un tentativo precedente.
  - Boot 122: primo tentativo `phase=contended reason=budget_phase retry=1`, poi `result=qualified hardware=1` in
    93 ms. Quake III apre Mesa (`[gl] mesa phase=open result=opened`) con presentazione diretta.

## Verifica

- Suite host Savage (owner, savprobe, background, transport, qualificazione, mesa_savage), testerlogs, selftest e
  area_selftest verdi su d3639f544.
- `display_driver_model` rosso a `display_driver_test.c:412` (`fbdev_accel_validate`), identico allo sweep di
  upd13d: preesistente.
- Build canonica, smoke QEMU 4/4 e primi casi 4/4 sull'immagine 09235849; prova su hardware ai boot 120 e 122.

## Riferimenti

- `docs/directives/fx-savprobe.md`
- `docs/validation/fx-savprobe.md`, con la sezione del lead su upd13e/fx-savprobe2.
