# Linea Beta: immagini da img13 a img16 e decisioni del proprietario sulla 1.0 Beta

- **Data:** 2026-11-03 21:30
- **Tipo:** integrazione, verifica, decisione

## Fatti

1. **Immagini di integrazione.**

   | Immagine | Commit | Standard | Hardware | Rami uniti |
   | --- | --- | --- | --- | --- |
   | img15 | `76a43ee7f` | `a43d4e1c…` | `92b85494…` | fx-3dquar, fx-endsave, fx-q3kernel, fx-bioquiet |
   | img16 | `dbc67398e` | `efc55365…` | `9038bc74…` | fx-dosaudioidle, fx-cdclose, fx-exitproc |

   La build di img15 si è fermata la prima volta su una chiamata `lstat` in `apps/desktop/master_storage.c`. La libc di CiukiOS non ha `lstat` e FAT32 non ha collegamenti simbolici. Il commit `76a43ee7f` usa `stat`.

2. **Accettazione `acc-t23` su img15:** 48 casi PASS, 0 FAIL, 14 NOT_RUN.
   - acc-quake3 passa dopo fx-q3kernel.
   - I 14 NOT_RUN sono tutti `gameplay_calibration_pending`:
     - quattro titoli in singolo;
     - dieci ruoli host IPX.
   - Su una prima esecuzione, acc-desktop-cd era fallito in modo intermittente. La causa era un blocco tra il lock del loader e il lock di USER all'uscita di un thread, corretto da fx-cdclose.

3. **Accettazione su img16, prima parte:** 33 PASS, 2 FAIL.
   - **acc-quake3 fallisce.** Il gioco va in crash nel thread principale (`c0000005`, EIP nell'eseguibile) subito dopo il nuovo record `[win32] exit-threads … terminated=1`. È la regressione di fx-exitproc: è l'unico `ExitProcess` con più thread di tutto il giro. Direttiva fx-exitq3.
   - **acc-accounts fallisce.** Dopo Ctrl+Alt+Del dalla sessione del secondo utente, Esc non riporta più alla sessione. Il record della vista di sicurezza precede l'ingresso nella console sicura. Direttiva fx-acctcad.

4. **fx-cdquarmsg** (`8225213a6`). Un lettore ottico o USB in quarantena ora viene segnalato come "stopped responding", non più come espulso o scollegato. Il nuovo tipo `CIUKI_MEDIA_USB_QUARANTINED` vale 4.

5. **Audit delle lacune per la beta** (`build/codex/beta-gap-audit.md`, Codex). Ha trovato 36 lacune, che dopo le decisioni del punto successivo sono state ridotte e raggruppate in 14 direttive `fx-beta-*`:
   - DirectPlay;
   - Winsock;
   - IMM;
   - download del browser;
   - prova su internet reale e rifiuto dei certificati;
   - Installazione applicazioni;
   - DirectInput;
   - DirectSound COM;
   - GLU32;
   - extender DOS e prova dell'audio consegnato;
   - DirectDraw a 8 bit;
   - audio CD durante i giochi;
   - gioco Win32 prolungato;
   - OpenGL Savage.

## Decisioni

1. **LAN party Windows.** Per ora sono accettate le prove LAN costruite apposta (`lan-t23`, `tests/win32/lan/`): il proprietario non procura gli installer originali. Sono quindi esclusi i casi di installazione da CD originale, di controllo del disco e con client commerciali.
2. **Venti giochi DOS.** Sono i venti titoli shareware o demo di `tests/dos-titles/games20.json`, e devono funzionare tutti.
3. **Release della 1.0 Beta: tre release, versione `1.0.0-beta.1`.**
   - Edizione con giochi: immagine completa con i venti titoli installati.
   - Edizione base: immagine canonica e ISO di Setup.
   - Pacchetti per VM (QEMU, VMware, VirtualBox, OVA) della sola edizione base.

   Si pubblicano solo quando la beta è pronta. L'edizione con giochi è una variante di build approvata dal proprietario; i test continuano a girare sull'immagine canonica. Il codice di confezionamento è la direttiva fx-relbeta.
4. **Lacune escluse dalla beta.** Le lacune che richiedono schede video non disponibili (Rage128, ViRGE, 3dfx) restano fuori.
