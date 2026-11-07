# Immagini da img27b a img28b, decisioni di integrazione

- **Data:** 2026-11-07 11:40
- **Tipo:** integrazione, verifica, decisione

## Fatti

1. **Da img27b a img28b:** le catene QEMU (smoke, primo caso di acceptance `acc-desktop-cd`, calibrazioni DOS) hanno trovato difetti, tutti corretti alla fonte prima della consegna:
   - limite di thread per processo (logoff, self-test, worker di pulizia);
   - collisione ABI tra lane;
   - import di `RegisterClassA` mancante nel caricamento Win32;
   - salvataggio lento;
   - ritorno di EXEC sotto PMODE/W;
   - unità CD E: assente in CiukiDOS.
2. **Build:**
   - simboli weak non definiti negli ELF delle app: sostituiti da definizioni weak predefinite (`cp_job_overflow`, `cp_network_*`) con un flag esplicito del provider;
   - componenti CD mancanti per `/System/Win16`, `WSCRIPT.EXE`, `CSCRIPT.EXE`, `TWAIN_32.DLL`, `/system/boot`, file di CiukiDOS unificato e `/system/rescue`;
   - SDK da rigenerare a ogni modifica di `abi.h`;
   - DES di BearSSL compilato due volte nel Pannello di controllo;
   - ISO di Setup oltre il limite precedente.
3. **img28b consegnata:** immagine hardware `8755af9aaf6cfd8b…`, standard `27a7f6b6114fcae6…`, ISO di Setup `a33ce41c80433832…`. Build canonica, smoke, `acc-desktop-cd` e calibrazione di keen4 passati prima della consegna. Calibrazioni e acceptance completa in corso sulla stessa immagine.
4. **Suite host su img28:** suite kernel e suite filesystem eseguite sul tree integrato. Abi e filesystem verdi. Tre passi della suite kernel erano rossi (API file DOS, Trident Blade, dispositivi della sicurezza). Rieseguiti uno per uno sulla testa di `wt/beta-img28` (`1e6ccc733`), sono passati tutti e tre.

## Decisioni

1. **Thread:** `CIUKI_PROCESS_THREAD_MAX` passa da 16 a 64. Il limite di 16 impediva la creazione del worker di pulizia al riavvio e allo spegnimento.
2. **Priorità di primo piano:** il boost vale per l'intero processo in primo piano, non per il solo thread della finestra, come per il quantum di primo piano di Windows.
3. **Supporto della ISO di Setup:** CD-R da 80 minuti, limite di 360000 settori (`scripts/build_cd.py`, `docs/design/cd-setup-plan.md`).
4. **Installer dei giochi DOS:** i file degli installer vengono messi sul CD di Setup e i casi di prova li eseguono dall'unità E:, come un CD reale.
5. **CiukiDOS:** l'unità CD appare come E: anche nelle sessioni CiukiDOS.
6. **Ricette di gioco:** l'esplorazione automatica produce bozze; il lead le promuove solo dopo la revisione delle catture.
