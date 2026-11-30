# Aggiornamenti upd12x e upd12y, tasto di fuoco bloccato nei giochi DOS, Files reso veloce e usabile da tastiera come Esplora risorse

- **Data:** 2026-11-29 / 2026-11-30
- **Tipo:** decisione, integrazione, correzione, aggiornamento della macchina di prova
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`: upd12x = 4d0596048 (immagine B12 a5783360), upd12y =
  6e2832ac2 (immagine B13 d6cb26d0); linea del pacchetto successivo upd12z: 5a3217d68 e seguenti
- **Stato:** in corso
- **Completa:** [2026-11-28-01](2026-11-28-01-upd12w-netsurf-flex-decisioni-sis-xserver.md)

## Aggiornamenti installati

| Aggiornamento | Data | Build | Immagine | Avvio | Identità | Contenuto |
| --- | --- | --- | --- | --- | --- | --- |
| upd12x | 2026-11-29 13:20 | 4d0596048 | a5783360 | 93 | 3f1f337c | upd12w, linea `wt/staging` (dosclose, deskfocus r3, irqchain r2-r3, ataerr, nvvieux, integfix10), correzioni di prodotto di integfix11 |
| upd12y | 2026-11-30 11:46 | 6e2832ac2 | d6cb26d0 | 96 | cda2702e | duke3dperf, egavideo, sbirq5 (Sound Blaster 16 su IRQ 5), openwith, itterms, upd12xfails, irq5fix |

- Prima di ogni installazione: build canonica, avvio di prova, primi casi di collaudo (DOS/4GW, Duke3D, DOOM,
  extender, installazione di Duke3D) e collaudo completo `acc-t23` / `acc-installers`.
- upd12y non ha introdotto fallimenti nuovi. Restano i fallimenti noti:
  - fotogramma di gioco di Shadow Warrior e Raptor (i tasti arrivano durante la demo iniziale);
  - uscita dell'installatore di Ghost Studio.
- Con upd12y la configurazione di Duke3D sulla macchina di prova è tornata a `BlasterInterrupt = 5`, la linea della
  scheda emulata.
- irq5fix corregge le configurazioni dei casi di collaudo, che usavano ancora l'IRQ 7.

## Diagnosi senza difetti del sistema

- **Duke Nukem (1991):** schermo illeggibile. La copia provata non conteneva i file di dati del gioco. Con l'episodio
  shareware completo il gioco funziona; nessuna correzione al sistema.

## Correzioni

### Tasto di fuoco bloccato nei giochi DOS (fx-stuckfire, 9ca7a7e94 e 6132a2380)

- **Difetto:** in Duke3D il fuoco a volte restava premuto, con il mouse e con la tastiera.
- **Causa principale:** i rilasci di tasti e pulsanti avvenuti durante il ritorno a schermo intero (722 ms) andavano
  persi.
- **Altre perdite di rilasci corrette:** nei percorsi della barra degli strumenti, della cattura del mouse e del
  controller 8042.
- **Decisioni del lead:**
  - Quando la VM riprende l'input, lo stato di Shift, Ctrl, Alt, Bloc Maiusc, Bloc Num e Bloc Scorr viene
    risincronizzato con i tasti fisici, come fa il VKD di Windows 98. Gli altri tasti e i pulsanti del mouse non
    vengono premuti di nuovo.
  - Il record di controllo dell'input (`input-audit`) si scrive a ogni ritorno a schermo intero e a ogni perdita del
    fuoco, non solo alla chiusura della VM. Così anche un registro che finisce con uno spegnimento mostra i conteggi.
  - I casi di collaudo dei giochi DOS falliscono se a fine sessione resta premuto un tasto o un pulsante, o se un
    rilascio è stato rifiutato o perso.

### Files veloce come Esplora risorse (fx-explorerperf, round 1-3: b73435d10, f7de9800b, 3bd39651a)

**Misure sul modello della macchina di prova**

| Misura | Prima | Dopo |
| --- | --- | --- |
| Apertura di Risorse del computer | 338 ms | 84-115 ms |
| Ritorno su una cartella già vista | 82 ms | 10-15 ms |
| Prima apertura di uno ZIP da 797 MB | 3-6 s | 156 ms |
| Spostamento dentro lo ZIP | 3-6 s | 7-11 ms |
| Scritture su disco per clic | 88 KB e una barriera | 0 |
| Tasto freccia | 60 ms | 4-6 ms |
| Prima apertura di una cartella da 4000 voci | 258-301 ms | 60-62 ms |

**Cause**

- Ogni elenco di uno ZIP riapriva l'archivio e riordinava le voci (`files_zip_list`).
- Cronologia, indirizzi digitati e viste venivano scritti su disco a ogni clic.
- A ogni tasto si rileggevano i collegamenti di Nuovo e Invia a.
- La cache delle icone veniva svuotata a ogni elenco.

**Decisioni del lead**

- Cronologia, indirizzi e viste si scrivono alla chiusura della finestra, come Esplora risorse.
- Le impostazioni si scrivono in modo differito, senza sincronizzazione, come il registro di Windows.
- I file aperti da una cartella compressa vengono estratti in sola lettura, come le cartelle compresse di Windows XP.
  Le copie estratte restano nella cartella Temp.
- Sopra le 2048 voci la lista mostra solo le righe visibili (lista virtuale, come il ListView di Windows), con
  ordinamenti incrementali. La cache delle cartelle tiene 8192 voci.
- L'elenco parziale di una cartella appare solo se la lettura dura più di 100 ms.

**Copia e trascinamento fuori da una cartella compressa, come Windows XP**

- La copia mostra la finestra di avanzamento con Annulla.
- Un Incolla o un rilascio fatto prima della fine dell'estrazione aspetta l'estrazione (rendering differito).
- Annulla rimuove solo le copie create in Temp da quella richiesta.

### Files usabile da tastiera come Esplora risorse di Windows 98 (fx-explorerkeys, round 1: 4f945d270)

- **Fonti:** *Windows 98 Keyboard Guide*, Appendice G del Windows 98 Resource Kit, e i controlli ListView e TreeView
  di Wine come riferimento del comportamento.
- **Tasti e comandi:**
  - frecce, pagine, Home e Fine; il fuoco è separato dalla selezione;
  - ricerca per nome digitando;
  - Invio, Backspace, Alt+frecce, da F2 a F6, Tab, Canc;
  - Ctrl+A/C/X/V/Z, Alt+Invio, Maiusc+F10;
  - tasti dell'albero, con espansione dal tastierino numerico;
  - ogni comando di menu ha il suo acceleratore e la lettera sottolineata;
  - i tasti premuti durante il caricamento si applicano alle righe nuove.
- **Decisioni del lead:**
  - Tab non passa dai pulsanti della barra degli strumenti di Files, come dice la *Keyboard Guide*; le barre degli
    altri programmi restano come prima.
  - Invio apre tutti gli elementi selezionati, senza limiti, come Windows 98.

## Da fare

- Pacchetto upd12z: upd12y con fx-stuckfire e Files (fx-explorerperf, fx-explorerkeys).
- Round 4 di fx-explorerperf, che segue Windows:
  - un programma che legge gli appunti durante un'estrazione aspetta il proprietario dei dati;
  - il trascinamento da una cartella compressa mostra subito l'immagine e si può rilasciare su qualsiasi
    destinazione;
  - si ridisegnano solo le righe cambiate;
  - va trovata la causa della variazione dei tempi di Risorse del computer.
