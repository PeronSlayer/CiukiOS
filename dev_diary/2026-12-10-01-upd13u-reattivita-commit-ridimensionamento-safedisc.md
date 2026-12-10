# Pacchetto upd13u: reattività del desktop e della UI, commit con crescita del file di paging, ridimensionamento come Windows 98, SafeDisc round 6-9

- **Data:** 2026-12-09 – 2026-12-10
- **Tipo:** correzione, integrazione, analisi, verifica
- **Versione/commit:** 1.0.0-beta.1
  - Base installata: upd13t (identità cdd49eb4, boot 159).
  - Integrazione: `wt/upd13u`. Build dell'immagine 5175ede8 al commit 4d0e374c3. Dopo la build sono cambiati solo
    test e classi native-layout (dcabacdf3, 9f622ae7f).
  - Pacchetto `upd13u.cup`: 39,4 MB, identità di destinazione 817d8a21.
  - Rami di lavoro:
    - `wt/ptdesk`;
    - `wt/commitwait` (round 1-2);
    - `wt/resize` (round 1-2);
    - `wt/uiperf` (round 1-3);
    - `wt/safedisc` (round 6-9).
- **Stato:** pacchetto pronto; installazione al via del proprietario.
- **Completa:** [2026-12-09-01](2026-12-09-01-upd13t-gta3-safedisc-d3d8-fat.md)

## Analisi sulla macchina di prova (upd13t, boot 159)

### Desktop e UI

Fatto il confronto con il boot 156 (upd13s) usando i record `[desktop] turn-cost`, con una regressione ai minimi
quadrati su frame e pixel.

- **Costo per frame:** fuori dall'installer è uguale a upd13s. Tutta la crescita viene dall'installer Wise
  dell'aggiornamento di Half-Life:
  - la barra di avanzamento mandava un messaggio di danno e una presentazione per rettangolo, circa 1.500 messaggi
    ogni 2 s;
  - il desktop era occupato al 73%;
  - in gdi32 un riempimento a coordinate rovesciate veniva disegnato pixel per pixel.
- **Apertura di File su Immagini:** 1.048 ms dal clic. Di questi, 479 ms sono di preparazione dell'animazione
  (227 ms in un solo passo sincrono), 222 ms di avvio a freddo e 344 ms di primo disegno. Le righe arrivano dopo
  altri 328 ms.
- **Preparazione delle animazioni di apertura:** 332-455 ms.
- **Selezione multipla sul desktop (fx-deskselect):** non è la causa. Con e senza, QEMU dà lo stesso costo per pixel.

### Half-Life 1.1.1.0

- `vgui2.dll` (SizeOfImage 0x348000, `.data` di 3,2 MB virtuali) viene rilocata attraverso la cache delle immagini.
- Il clone della sezione chiedeva 840 pagine di commit con `ledger_commit` senza aspettare la crescita del file di
  paging. Il commit veniva rifiutato e il kernel scriveva l'etichetta generica `relocation-base-collision`.
- Senza la DLL, GameUI.dll andava in errore a +0xAAAB.
- Il file di paging è cresciuto solo dopo il crash.
- L'avviso «Out of memory» era falso: il file di paging poteva ancora crescere fino a 1 GB.

## Correzioni

- **Ridisegno dopo un ritorno da DirectDraw (fx-ptdesk):**
  - Il tasso con cui viene riparato uno schermo perso non viene più bloccato da un solo frame interrotto.
  - Un campione oltre il doppio del tasso segna un possibile stallo; un campione più economico sostituisce il tasso,
    al massimo dimezzandolo per frame.
  - Il segno vale solo durante la riparazione di uno schermo perso, per una restrizione del lead: senza, il refocus
    di un raise nel modello del T23 passava da 14,25 a 18,67 ms.
  - Nuovi record `[desktop] repair`, `icon-retry` e `links-scan why=`.
- **Commit e file di paging (fx-commitwait):**
  - Una sola regola di ammissione (`ciuki/commit.h ledger_admit`): se il commit viene rifiutato e il chiamante può
    dormire, si aspetta la crescita del file di paging e si riprova, come fa Windows 98 con il file di swap dinamico
    (Resource Kit cap. 26).
  - La usano le sezioni Win32, VirtualAlloc, il pool delle VM DOS, i moduli del kernel e lwIP.
  - Il pager si sveglia appena il margine scende sotto un'estensione.
  - I fallimenti hanno nomi veri (`commit`, `copy`, `map`, `relocate`).
  - LoadLibrary rende l'errore 8 per un commit rifiutato.
  - La call 76 conta anche la parte del file di paging che può ancora crescere.
  - Correzioni della revisione:
    - i moduli ammettono il commit prima del lock;
    - KUSER_SHARED_DATA è in una sola sezione;
    - un fault aspetta senza tenere né view né lock.
- **Ridimensionamento (fx-resize, decisione del proprietario del 9 dicembre):**
  - Livello comune di libdeskui con bordi proporzionali e regole di tipo WM_SIZE; maniglia nella barra di stato.
  - Il flag `DESK_CONFIGURE_MAXIMIZED` è il valore 2 sul messaggio di ridimensionamento.
  - 7 finestre diventano ridimensionabili; 33 pagine del Pannello di controllo seguono la finestra.
  - Correzioni della revisione:
    - il flag di massimizzazione veniva letto come conferma: un programma con la coda piena si chiudeva;
    - l'anteprima dei caratteri;
    - la vista HTML di Mail;
    - la maniglia di 16 px.
- **Reattività (fx-uiperf, round 1-3):**
  - user32 manda al massimo 4 rettangoli di danno per finestra per frame. 135.748 casi casuali, nessun pixel perso.
  - gdi32 usa il percorso del rettangolo per i riempimenti a coordinate rovesciate.
  - File:
    - mostra subito le righe;
    - riusa gli elenchi delle cartelle padre e fa un solo elenco dei drive;
    - prende dal desktop le impostazioni di visualizzazione.
  - Le animazioni partono al clic dall'istantanea (modello di `AnimateWindow`). Sul percorso 3D, quando partirebbe
    più tardi, il movimento usa la CPU.
  - Il processo di File resta residente dalla quiete di sessione, come Explorer in Windows 98. Parte dopo StartUp e
    il primo frame, mai al logon, con 3 tentativi per sessione.
  - Il lavoro di preparazione del frame non dipende dal numero di finestre.
  - L'avviso di memoria compare solo se il file di paging non può crescere.
  - Correzioni della revisione:
    - un avviso di memoria che andava perso;
    - una scena vecchia dopo un'apertura sul percorso 3D;
    - il gate dell'host File;
    - limiti di test ripristinati.
- **SafeDisc 2, via NT (round 6-9):**
  - Record anti-debug e Secdrv; KUSER_SHARED_DATA con la disposizione di XP; WIN.INI come in Windows 98.
  - Lock USER/GDI non conteso in linea. Export con una chiamata nelle prime 8 istruzioni: user32 da 65,3% a 24,1%,
    gdi32 da 80,7% a 27,0%, kernel32 47,9% (SafeDisc rifiuta dal 60%, bug Wine 10273 e 27349).
  - Per i processi con la risposta di versione XP:
    - OutputDebugString lascia l'errore 2;
    - WriteProcessMemory scrive nelle proprie pagine execute-only (dal round 8 lo fa il kernel, senza cambiare la
      protezione);
    - int 2Dh/2Eh;
    - `int3` lascia Context.Eip sul byte int3 con 3 parametri, come KiDebugHandler di NT.
  - I processi figli ereditano gli shim di livello tramite `__COMPAT_LAYER`, come in Windows XP (KB 286705). Nella
    prima prova il motore e il figlio di pulizia di SafeDisc giravano come Windows 98.
  - WIN.INI è un dato utente nel catalogo dei componenti (campo `user_data`).
  - Correzione della revisione del round 8: uno stallo in WriteProcessMemory contro un unmap. Ora la view occupata
    risponde subito -EBUSY, come MiDoMappedCopy di NT.

## Decisioni del lead

- Sono state accettate queste decisioni delle corsie, tutte conformi al modello di Windows 98:
  - fx-uiperf D1, animazione al clic;
  - D2, File residente;
  - D4, avviso solo se lo swap non può crescere;
  - D5, 4 rettangoli;
  - attesa di un refresh per la scena dietro una finestra che si apre.
- Le modifiche ai test che allentavano i controlli sono state respinte e i limiti ripristinati.
- Il margine di kernel32 sotto la soglia di SafeDisc è accettato per la prossima prova.
- WriteProcessMemory su pagine read-only in un processo NT resta all'errore 299 finché un record non mostra un titolo
  che lo usa.
- Le pagine applet del Pannello di controllo e di Operazioni pianificate crescono con la finestra, perché il
  proprietario ha indicato «tutte». In Windows 98 i fogli di proprietà sono fissi. La conferma è chiesta al
  proprietario.

## Verifiche

- **Suite host delle aree integrate su `wt/upd13u`:**
  - ABI, audit delle ammissioni, kernel32/kernel core, prologue, gdi32, user32;
  - loader, kernel loader, registro, ntdevice/shims, seed di WIN.INI, payload privati;
  - resize, deskaccel, deskopen, mailbox, compositor, turncost, File, avviso memoria, taskbar, window model, deskui,
    componenti, inventario native-layout, accettazione host.
  - Rosso preesistente registrato: `test_tasks_case_replay`.
  - Il controllo sul parent congelato di animhw2 non compila: errore preesistente.
- **Revisioni indipendenti** di ogni corsia: tutte con esito «da unire dopo le correzioni». Tutte le correzioni
  richieste sono integrate.
- **QEMU:**
  - Build canonica dell'immagine 5175ede8, ricostruzione pulita (dirty=0). Smoke 4/4.
  - Primi casi 5/5, con acc-files-resident dopo la correzione della sua aspettativa per il File residente.
  - acc-indexed-ddraw-640 passa con 5 QEMU in parallelo: 11 riparazioni dopo i lease in 270-761 ms, nessuna riga
    ancora dovuta dopo 1 s.

## Aperto

- **Prova sulla macchina di prova:**
  - Record da leggere:
    - `[desktop] turn-cost` durante un installer;
    - `[files] folder click_to_rows_us`;
    - `[desktop] animate-time prep_us` con `prep_split_us`;
    - `[desktop] repair`;
    - `[pager] grow` prima del caricamento di `vgui2.dll` di Half-Life 1.1.1.0;
    - `site=prologue-share`, `inherited=` e i record anti-debug di Grand Theft Auto III.
- **Lavori successivi:**
  - le parti di File in libdeskui (lettura dell'atlante della toolbar, copia del primo frame);
  - le superfici del kernel azzerate in modo pigro per preparare a fette i buffer di animazione;
  - il predittore di avvio del percorso 3D;
  - il ridisegno dell'installer;
  - Telnet, Visualizzatore Appunti e Graphics Demo nel ridimensionamento.

## Riferimenti

- **Direttive:** `docs/directives/fx-ptdesk.md`, `fx-uiperf.md`, `fx-commitwait.md`, `fx-resize.md`,
  `fx-safedisc.md` (round 6-9).
- **Validazione:** `docs/validation/fx-ptdesk.md`, `fx-uiperf.md`, `fx-commitwait.md`, `fx-resize.md`,
  `fx-safedisc.md`.
