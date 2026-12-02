# Autotest completo di upd13, sincronizzazione di CiukiGram (upd13a), cornice "Strisce arcade" per tutti i temi e correzioni dell'autotest (upd13b)

- **Data:** 2026-12-01 – 2026-12-02
- **Tipo:** decisione, verifica su hardware, correzione, integrazione
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L` da db61cc279 a 2dfce996f (91111af2f cornice e correzioni,
  834c92469 impronte Wine, 2dfce996f catture di Unità di rete)
- **Stato:** pacchetto upd13b costruito e collaudato (host, QEMU, primi casi); installazione sulla macchina di prova in
  attesa (macchina non raggiungibile alle 04:05)
- **Completa:** [2026-12-01-02](2026-12-01-02-files-residente-come-esplora-risorse-upd13.md)

## Decisioni del proprietario

- 18:43: correggere la sincronizzazione delle chat di CiukiGram e mandare il pacchetto appena pronto.
- 18:45: rendere più bella la parte superiore di tutte le finestre (il tema di CiukiOS), con un aspetto retrò ma
  moderno; proposte con mockup.
- 19:40: scelta la proposta E, "Strisce arcade".
- 22:52: realizzare il tema e correggere anche i difetti trovati dall'autotest.
- 23:00: adattare anche gli altri temi, con uniformità e senza dimensioni diverse da un tema all'altro.

## Autotest completo di upd13 sulla macchina di prova

- Avvio 101, run 64319f93, 31 minuti: 78 controlli superati, 109 falliti (82 per l'animazione di apertura sotto i
  50 fotogrammi al secondo o con fotogrammi lenti, 27 funzionali), 137 catture.
- Il registro dei difetti, con causa, classe e azione per ognuno e i 22 riscontri grafici e di testo, è in
  `docs/validation/t23-upd13-areatest.md`.
- Durante l'esecuzione il CD di Half-Life era nel lettore e la sua richiesta AutoPlay è rimasta aperta dalle 18:11 alle
  18:27; il CD di Worms Armageddon non c'era.
- Regressione di upd13: `cx3.folder_lifecycle`. La finestra di cartella aperta da una finestra osservata dall'autotest
  andava al Files residente; ora ha un processo suo (`launch_files_private`).
- Regressione dopo upd12t: `input.backspace`. Il copia e incolla nel campo EDIT Win32 di prova non incolla niente
  (testo "abc123" invece di "abcabc123"). Causa ancora aperta; da upd13b user32 registra ogni SetClipboardData e
  GetClipboardData fallita con formato e codice d'errore.

## CiukiGram (upd13a)

- Client privato: all'avvio di ogni connessione chiede al server la prima pagina dell'elenco delle chat (senza toccare
  il segnalibro della cache); `updates.differenceTooLong` ricarica l'elenco e riprende; un errore di
  `updates.getDifference` riparte da `updates.getState`.
- upd13a installato alle 19:05 (avvio 103, identità 323bc787). Verificato sulla macchina: elenco ricaricato alla
  connessione, getDifference in 3 blocchi (31 messaggi, 151 aggiornamenti), le chat del giorno nell'elenco.

## Cornice "Strisce arcade" (fx-arcade)

Fonti e riferimenti: i cinque mockup locali (A attuale, B Ciuki Blue 2, C linguetta, D Gel 2002, E Strisce arcade);
la proposta E è il CSS registrato in `docs/design/ciukios-design-language.md` sezione 9.

- Un solo pittore per tutte le cornici (`theme.c paint_frame`): barra del titolo di 24 px, titolo in maiuscolo
  spaziato (Inter 12 SemiBold, 1 px), icona di 16 px, blocco di quattro strisce diagonali (nocciola di Ciuki, ambra,
  corallo, verde acqua) prima dei pulsanti, pulsanti piatti di 18 px con contorno chiaro e glifi di 9 px a tratto
  doppio (Chiudi corallo al passaggio), cornice di 1 px, angoli di 2 px, ombra netta a gradino di 4 px (3 px nei
  menu). Le aree di clic dei pulsanti non cambiano.
- Ciuki Blue: barra blu notte (#1c3047 → #19283f); inattiva grigio ardesia (#56677a → #4a5a6c, testo #e1e7ec)
  con strisce grigie al 35 %. Il fondo della barra attiva era #14243a nella proposta: in RGB565 coincide con lo
  sfondo della console del kernel (#10243c) e il controllo della schermata d'avvio lo contava come console, quindi è
  #19283f (più di 8 unità e un passo RGB565 di distanza). L'inattiva della proposta (#5d6e80, testo #c9d3dc) dava
  3,45:1 di contrasto; con i valori nuovi è 4,66:1 anche a 16 bit (minimo del test 4,5:1).
- Platinum: la stessa cornice con la barra platino chiara, contorni scuri e strisce colorate.
- Schemi di Windows 98 (pagina Aspetto) e temi del desktop: la stessa cornice con i loro colori. Gli schemi portano
  solo i colori: misure e caratteri sono quelli della skin, su tre livelli (normale, "(grande)" × 3/2,
  "(molto grande)" × 2). Prima ogni schema portava le misure di Windows 98 (barre da 18 a 23 px, bordi da 1 px,
  titoli da 8 a 14 punti).
- Contrasto elevato (skin o schema con la faccia 3D nera o bianca): barra a tinta unita, senza strisce, angoli e ombra;
  pulsanti invertiti al passaggio.
- Un aspetto salvato con i colori della cornice precedente (Ciuki Blue, bordo inattivo di Platinum) passa ai nuovi
  colori; gli elementi cambiati dall'utente restano.
- Documentazione: `docs/design/ciukios-design-language.md` (palette, forma, sezione 9).

## Correzioni dell'autotest (upd13b)

| Dove | Correzione |
| --- | --- |
| Password, Installazione modem | "CiukiOS" al posto di "Windows"; i dialoghi TAPI usano il carattere dei dialoghi di Windows 98 (DS_SETFONT 8 pt) invece del grassetto di sistema; Annulla, Fine, Chiudi, Aggiungi tradotti |
| Informazioni su CiukiOS, Prestazioni | separatore decimale delle impostazioni internazionali |
| Gestione attività | memoria in MB |
| Pannello di controllo | la "&" dei nomi nel percorso non diventa una sottolineatura |
| Imposta pagina, Paint, WordPad | A4 predefinito con il sistema di misura metrico (`CIUKI_USER_METRIC`, libciuki); il controllo RichEdit di user32, compilato senza le intestazioni della libreria C, resta in Letter (la pagina la dà il chiamante) |
| Lettore CD | tradotto; Riproduzione continua e Ordine casuale come caselle di controllo |
| Registratore di suoni | Origine come elenco a discesa |
| Mappa caratteri | Carattere e Sottoinsieme Unicode come elenchi a discesa (prima colonne tagliate) |
| Composizione telefonica | finestra alta quanto gli 8 pulsanti di selezione rapida |
| Account utente | stato della password su due righe |
| Guida | un paragrafo che continua con un numero non va più a capo |
| Aggiornamento CiukiOS | barra vuota senza installazioni in corso |
| Periferiche di gioco | nessun "Modifica rifiutata" all'apertura senza periferica |
| Opzioni Internet | pagine sulla barra di schede del foglio; Certificati e Classificazioni tengono selezionata Contenuto, Accesso remoto Connessioni |
| Accesso facilitato guidato | solo Indietro, Avanti e Annulla della procedura; ogni pagina si applica subito e Annulla ripristina subito, come la procedura di Windows 98 (prima i cambi si salvavano solo con l'Applica del foglio disegnato sotto) |
| Proprietà unità > Strumenti | pulsanti allineati alle sezioni, descrizione di Backup |
| Gestione disco | vista grafica con una riga per disco e blocchi di partizione con nome, dimensione e file system |

Restano aperti (registro di validazione): incolla Win32, stampa da WordPad e PIF (processo uscito senza finestra),
conflitti in Informazioni di sistema, voce del menu Start senza icona, uscita dal menu di Half-Life, animazione di
NetSurf, primo menu Start lento, `xf.bitmaps`, `cx5.dos_idle`, `cx2.mdi`, animazioni sotto i 50 fotogrammi al secondo.

## Verifiche

Test host, tutti sul codice di 91111af2f:
- Prima batteria (196 moduli, 23:32): 160 verdi, 36 rossi. Cause:
  - include di `sizefmt.h` mancante in WordPad e Paint;
  - test rimasti indietro da upd13: funzione `poll` statica accanto a `<poll.h>`, aiutanti di `du_window_wait` non
    estratti, appunti non collegati nel test della Guida, testo di `--areatest-undo`, nome del formato degli appunti
    non marcato;
  - test da aggiornare alla cornice nuova.
- Corretti dai test:
  - il fondo della barra attiva (sopra);
  - il contrasto della barra inattiva (sopra);
  - `rich.c` dentro user32: senza le intestazioni della libreria C la build canonica si sarebbe fermata;
  - la procedura guidata di Accesso facilitato che non salvava più;
  - la scheda attiva delle sottopagine di Opzioni Internet.
- Seconda batteria (189 moduli, 01:09–02:10): tutti verdi.
- 26 moduli fuori dal desktop che compilano file cambiati: 23 verdi. DirectDraw: corretto (`poll`); la Guida Win32
  passa al giro dopo la build.
- Impronte delle catture riallineate: 2244 in 48 file, più 3 a mano.
  - Control Panel: la visita ora passa per le 7 schede di Opzioni Internet.
  - Windows Standard: icone normali e grandi ora diverse per i livelli di misura.
  - Icone del desktop in italiano: le impronte erano già superate e le etichette sono state controllate.
  - Ricontrollo senza registrazione: 6/6 verdi.

Build e prove:
- Build canonica 830f099b (commit 2dfce996f).
- Moduli che richiedono la build: verdi, con l'eccezione sotto.
  - Unità di rete: catture riallineate (commit 2dfce996f).
  - Guida CHM nel runtime Win32 H1 (`whole_viewer.c:98`): la finestra del visualizzatore non nasce, perché
    `sdk/win32/help/help_browser.c HH_BrowserCreate` (coppia di canali e avvio di `/Programs/netsurf`) fallisce nel
    runtime di prova. Il percorso non è toccato da upd13b; il difetto resta aperto.
- Smoke QEMU (boot, normal-boot T23 e desktop 2002) superato.
- Primi casi superati: `acc-accounts`, `acc-desktop-cd`, `acc-files-resident`, `acc-safe-restart-shutdown`.
- Pacchetto `upd13b.cup`: 24,8 MB (74 file, 62 come differenze), base 323bc787, arrivo 3bd6ad16.
