# Audit dei gap verso la beta, decisioni D1–D5 e integrazione del 22 novembre

- **Data:** 2026-11-22
- **Tipo:** analisi, decisione, integrazione, analisi hardware
- **Versione/commit:** 1.0.0-beta.1 (in preparazione), integrazione `wt/beta-img53L`; audit sul commit 08716d3a9
- **Stato:** completato (il lavoro prosegue nella voce 2026-11-23-01)

## Fatti

1. **Audit dei gap (fx-betagap2, sola lettura):** stima di 4–5 settimane (circa 80 giorni-lane, 61 più il 30 % per giri
   di revisione, conflitti di integrazione e regressioni trovate sulla macchina di prova) per una `1.0.0-beta.1`
   qualificata, con data intorno al 18–28 dicembre 2026. Il collo di bottiglia non è l'implementazione ma l'evidenza
   seriale, che non si accorcia con più lane:
   - `acc-t23` (83 casi) non è verde dall'immagine img43 (13/11: 63 PASS, 3 FAIL, 18 NOT_RUN);
   - `lan-t23` non ha mai prodotto un risultato dal vivo;
   - restano 21 calibrazioni (6 piani di gioco, 5 installatori, 10 coppie IPX host/join), una QEMU alla volta;
   - l'edizione Games e la ISO di Setup non sono mai state costruite sul layout nativo.
   Tabella ordinata in 19 voci nel rapporto (sezione 6); la sezione 7 elenca le decisioni D1–D7.
2. **Integrazione del giorno (140 commit circa sul ramo di integrazione):** uniti w32fix (r1–r4), xprocwin r1, folderids,
   ntfswrite r1–r5, hlacc3 r1–r3, anim3d r3–r5, bigfolders r1–r4, rtfm r1–r4, syscolor r1–r5, nestdlg r1–r2,
   renameedit r1–r2, d3dsav r1–r3, bootmap, hangdiag2, usbstick r2–r5, schtasks r1–r3, sshchk r5–r8, q3cpu r4–r8,
   animfluid r3–r5, t23logs r1–r3, gamesquit r1–r4, winerecord, redswin32, redsmisc, redsa, redsb, suitereds,
   nlclass6/7. Ogni unione con `lost-lines.py` e oracolo ABI.
3. **Cause trovate (difetti veri):**
   - Regressione Win32 dell'integrazione (`acc-desktop-cd`: la prima finestra Win32 non compariva in 60 s): w32srv
     troncava il diario degli atomi (`SERVICE.CRD`) a ogni checkpoint e su FAT ogni troncamento forza un flush; 10
     `atom_add` delle classi predefinite costavano 27 s su 28. Ora il diario si svuota a 64 KB e i file sono riscritti
     sul posto (27 flush diventano 0). I `lease refused -3` nei log erano disconnessioni normali.
   - Cartella Start di Half-Life assente dopo l'installazione: lo script `_ISDEL` cancellava l'engine IS5 in
     esecuzione e `_WUTL951.DLL`, l'unica via per cartelle e collegamenti. Il kernel ora rifiuta cancellazione,
     rinomina e scrittura di EXE/DLL caricati (errore 5, come NT fastfat).
   - Controllo CD di Half-Life in QEMU: legge `valve.ico` e una lista cifrata in `Localize.cab` con dimensioni file e
     durate delle tracce audio via MCI; il lettore di QEMU (ide-cd) non espone tracce audio, quindi il controllo non è
     provabile in QEMU. Sulla macchina di prova con il disco originale passava già (log di upd6).
   - Quake III non si chiudeva e HL "non rispondeva" (log dei tre avvii della macchina di prova): il prompt OK/Annulla
     di HL, modeless e senza owner, restava sullo schermo dopo `EndDialog` perché user32 nascondeva solo i modali
     (corretto da Wine 10.0); Termina operazione rifocalizzava il gioco (lease, cambio modo 640x480) prima di
     ucciderlo, ora non più. La memoria non era la causa (321 MB liberi). "Non risponde" compare ora solo dopo 5 s
     senza messaggi come in Windows; il boot log copre tutto l'avvio (rotazione); una C: pulita non richiede ScanDisk.
   - Worms, colori dell'intro sbagliati nelle catture: erano giusti a schermo; gli indici a 8 bit erano letti come
     RGB332. Le catture usano ora la palette del DAC (6 bit per VGA, 8 bit per DOS).
   - Il controllo dell'account del servizio registro andava fatto una volta per collegamento come in NT (HL 2,04 s
     a 0); i 3,9 s dopo i filmati di HL erano il dialogo del launcher.
   - Chiavetta USB da 64 GB: nessun evento di collegamento dopo il boot (hot-plug UHCI non visto). Il worker USB
     smetteva dopo circa 1,2 s; ora poll da 250 ms per controller, mass storage come Linux `usb-storage`, exFAT dal
     driver Linux 6.12 in lettura e scrittura, FORMAT exFAT con exfatprogs 1.4.5, NTFS ed exFAT montati.
   - Build dell'integrazione fallita al controllo della mappa di avvio (margine 2.088.960 byte, sotto 2 MB) dopo
     ntfswrite e hlacc3: lo stato per famiglia GPU/AGP/rete era in BSS (74 oggetti statici da 16 KB o più, 3,43 MB).
     fx-bootmap lo alloca al probe come Linux: kernel 1,77 MB più piccolo, margine 3,86 MB.
   - Rinomina sul desktop con area di testo distorta: riquadro fisso di una riga sopra l'etichetta ancora disegnata;
     ora un editor opaco che cresce e va a capo, con etichetta nascosta e ridisegno (desktop, cartelle, Files,
     albero Sfoglia).
   - Simboli weak non definiti nei programmi libdeskui (`desk_anim3d_*`, `desk_accel_timing_due`, `desk_fd_guard`)
     rifiutati dal checker SDK: regola fissa, sempre una definizione weak vuota nel compositor.
4. **Funzioni completate:** scrittura NTFS (indici in record MFT secondari, `$MFT` che cresce, file compressi LZNT1 da
   ntfs3, COMPACT, FSCTL di compressione); cartelle di qualsiasi dimensione in Files e nei dialoghi (FindNextFile
   O(1) nel kernel, liste virtuali, 50.000 voci); dialoghi modali annidati in libdeskui; Win32/Win16 che seguono lo
   schema colori attivo; animazioni di finestre massimizzate con il motore 3D di Mesa/Savage (chiusura entro circa
   19 ms invece di 205); watchdog NMI/TCO con rapporto al boot (`WATCHDOG` da terminale); trigger SCHTASKS
   ONSTART/ONLOGON/ONIDLE; wined3d sulla Savage (D3D7/8/9 senza errori GL, S3TC via libtxc_dxtn).
5. **Prove QEMU:** `acc-disk-extend-big` PASS (C: da 10023 MB estesa a 64 GB, fsck pulito, 16.744.203 cluster, SHA-256 di
   2620 file); `acc-desktop-cd` e `acc-indexed-ddraw-640` PASS dopo la correzione di w32srv e sull'immagine con
   bootmap (382f030d); `acc-d3dsav-d3d8` PASS, `acc-d3dsav-d3d7` FAIL (d3dsav.exe non classificato come client D3D,
   blocco del percorso di ripiego), corretto in d3dsav r2–r3; `acc-hl-play` fino al controllo CD (limite sopra).
6. **Suite host:** la corsa completa dell'integrato (hostfull5) ha dato 60 moduli rossi, in parte per il carico
   (NetSurf: build condivisa concorrente), in parte reali (CREDITS senza brotli, frame 2152 oltre 2048, `Fax:`
   non tradotto, fixture storage, oracolo ABI non aggiornato dopo bigfolders); divisi in lane dedicate, in
   correzione.

## Decisioni

- **D1 (proprietario):** le famiglie GPU non ancora complete secondo la regola 3 (Intel i915, Radeon R300+, VMware
  SVGA3D, il resto di Unichrome, otto porting DDX) **non bloccano** la beta. La beta contiene la Savage (qualificata
  su hardware) più otto famiglie validate su host; il resto è lavoro di 1.0. Motivazione: nessuna di queste famiglie
  è qualificabile senza schede fisiche che non esistono nel parco di prova; renderle bloccanti aggiungerebbe 6–10
  settimane di una sola lane (3–5 settimane totali in più sulla stima).
- **D2:** i gemelli QEMU sono accettati come secondo giocatore LAN e come secondo PC. Motivazione: esiste una sola
  macchina fisica e l'obiettivo del 3/11 (`lan-t23`) già prevedeva i pari virtuali.
- **D3/D4:** solo test LAN costruiti apposta (fixture): nessuna sessione multigiocatore con i client originali e
  nessun DirectPlay IPX misto Windows/CiukiOS. Motivazione: il misto richiede una cattura di riferimento su un
  Windows con licenza (lavoro L, solo fisico).
- **D5:** le 9 righe d'inventario escluse per decisione e BT-15 (disinstallare il sistema) restano escluse.
- **Lead:** l'immagine canonica di prova è da 1 GB (Half-Life non si installa su 512 MB: "spazio libero
  insufficiente"); l'immagine da 512 MB non vale come evidenza per HL.
- **Proprietario:** upd12o completo il mattino dopo, senza pacchetto intermedio nella notte.
- **Proprietario:** HL dal CD originale va provato solo sulla macchina di prova (l'ide-cd di QEMU non espone le tracce
  audio che il controllo del disco misura).
- Regola di processo: nessun merge nell'integrazione mentre gira una build o una suite; ogni build è seguita da
  smoke, `acc-desktop-cd` e una calibrazione prima di consegnare il comando di installazione.
- Il SetSysColors dei programmi Win32 vale per la sessione e non si salva (come Microsoft e Wine); la direttiva
  chiedeva di salvarlo.
- Opzioni cartella: "nascondi file protetti" nasconde i file con attributo nascosto E sistema, come Windows.

## Verifica

Host: suite mirate verdi a ogni unione; corsa completa hostfull5 con i rossi sopra, riesecuzione isolata in corso.
QEMU: vedi punto 5. Macchina di prova: la sessione del 21/11 sera (boot 57–59) è stata riletta dai log (`BOOT`,
`BOOT1`, `BOOT2`, SSH, ScanDisk, blackbox); nessun pacchetto nuovo installato il 22/11 (upd12n resta installato). Non
provato: lo stesso giorno non c'è stato alcun avvio su hardware con il lavoro integrato; gli esiti della stima
(4–5 settimane) sono una proiezione del rapporto, non una misura.

## Riferimenti

`build/codex/beta-gap-audit-2026-11-22.md` (locale, non pubblicato; sezioni 0, 6, 7), `docs/validation/fx-w32fix.md`,
`docs/validation/fx-hlacc3.md`, `docs/validation/fx-usbstick.md`, `docs/validation/fx-bootmap.md`,
`docs/validation/fx-t23logs.md`, `docs/validation/fx-renameedit.md`, `docs/validation/fx-ntfswrite.md`,
`docs/design/window-animations.md`.
