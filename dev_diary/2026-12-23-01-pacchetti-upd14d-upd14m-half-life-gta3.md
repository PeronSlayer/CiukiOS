# Pacchetti upd14d–upd14m sulla macchina di prova: Grand Theft Auto III supera il controllo SafeDisc del disco originale, Half-Life dal menu al gioco

- **Data:** 2026-12-15 – 2026-12-21
- **Tipo:** correzione, integrazione, verifica su hardware, analisi
- **Versione/commit:** 1.0.0-beta.1
  - Integrazione: `wt/beta-img53L`, sorgenti dei pacchetti da 677bca8d3 (upd14d) a 581006805 (upd14m).
- **Stato:** upd14m installato sulla macchina di prova (boot 206). upd14c non è stato installato: upd14d parte
  dalla stessa base (upd14b) e contiene il suo contenuto.
- **Completa:** [2026-12-14-01](2026-12-14-01-pacchetti-upd13x-upd14c-iso-25-dicembre.md)

## Pacchetti

| Pacchetto | Immagine | Base → destinazione | Contenuto | Installazione |
| --- | --- | --- | --- | --- |
| upd14d | b8af3c28 | d710c657 → 4e44fee0 | Corsie della ISO del 14–16 dicembre ([2026-12-23-02](2026-12-23-02-preparazione-iso-decisioni-14-20-dicembre.md)); fx-hlmenu9 round 1-6 (il presentatore di USER pubblica solo il disegno completo, diagnostica non bloccante); fx-gtasd round 1-4 e fx-gtaheap round 1-5 (diagnostica di SafeDisc 2 e dell'heap); fx-ahcieh (disco AHCI perso al primo avvio). 24,9 MB | 16 dicembre 10:38, boot 179 |
| upd14e | d49137aa | 4e44fee0 → 6dfac22f | fx-hlpaint round 1-2 (primitive dibdrv di Wine 10.0 per riempimenti e conversioni GDI, registro delle chiamate GDI per pagina, conteggio delle letture della memoria video); fx-gtantdll round 1-3 (PEB, dati del loader e voci dei moduli con il layout di Windows XP, ntdll nelle liste dei moduli); fx-isocollect. 8,15 MB | 16 dicembre 17:06, boot 181 |
| upd14f | 964ef362 | 6dfac22f → 3a4bfcfc | fx-hlpaint round 3-9 (pagine del menu pubblicate entro 200 ms, zone da ridisegnare contate per albero di finestre come in Wine); fx-gtantdll round 4-6 (ordinali e 188 esportazioni della ntdll di XP SP2, sequenza nativa di 29 coppie Nt/Zw); fx-fatalias round 1-7 (nomi corti come Windows 98 quando un file ne sostituisce un altro, nessun LFN per un nome 8.3 maiuscolo esatto, rinomina nel journal); correzioni per VirtualBox e VMware (fx-vmata, fx-vmps2, fx-vmvbe, fx-vmdma); testi di Setup (fx-setupui); fx-ahciqemu. 16,6 MB (80 file, 38 patch) | 17 dicembre 11:53, boot 184 |
| upd14g | a7aeda42 | 3a4bfcfc → 88535952 | fx-gtasysinfo (NtQuerySystemInformation come lo risponde Windows XP); fx-hlreturn round 1-3 (cambi di stato dello schermo di Half-Life nei livelli comuni: DirectDraw, USER, presentazione Mesa di opengl32; primo piano e attivazione di DirectInput); CiukiOS Update (fx-updatedist round 2-8); nomi dei programmi come Windows 98 SE in italiano (fx-itnames); il Terminale cerca un nome di programma in `C:\WINDOWS\COMMAND` e `C:\Programs` come cmd.exe; pagina Rete di Setup (fx-setupnet); fx-vmpolish; righe dello sweep host (fx-triui, fx-triwin32, fx-trifs, fx-trirel). 34,1 MB | 18 dicembre 10:31, boot 187 |
| upd14h | c70ed519 | 88535952 → df788978 | fx-hlreturn round 4-7 (finestra trattenuta fino al cambio di modo, una sola attivazione); fx-gtad3d round 1-3 (capacità WGL interrogate nel modo corrente, messaggi WineD3D, filmati MCI visibili sopra la finestra GL, arresto dell'acceleratore); fx-cfgloss round 1-2 (nomi di periferica DOS come Windows XP in ogni percorso Win32); fx-regcase (nomi del registro confrontati come Windows XP); fx-f9update round 1-5; fx-pagergrow round 1-2 (crescita del file di swap). 39,5 MB | 18 dicembre 22:27, boot 190 |
| upd14i | caa7fdfd | df788978 → 5d639c6c | fx-gtad3d round 4-6 (DirectShow: quartz risponde ai messaggi mentre attende, EC_COMPLETE come Windows XP); fx-d3dctx (record della scelta del provider Direct3D); fx-secfix; audit del rilascio (fx-relaudit); fx-hlspace; scenari di CiukiOS Update e caso di fx-cfgloss come gate di rilascio. 10,1 MB | 19 dicembre (registrato alle 10:33), boot 193 |
| upd14j | 04222f06 | 5d639c6c → da979076 | fx-fatchain (la FAT non ripubblica più un settore vecchio sopra dati nuovi dopo una cessione del turno); fx-logonstall; fx-gtamenu round 1-4; fx-glcost (heap privato di opengl32, testo di debug di Wine solo per i canali attivi); fx-drmrender (client render DRM accanto al titolare del lease); fx-secusers round 1-2 (recupero in modalità provvisoria e accesso automatico come XP); fx-noregister; fx-scstart (SetVolumeLabelA/W come Windows). 34,6 MB | 19 dicembre 19:09, boot 197 |
| upd14k | 23e9c9f3 | da979076 → 7c939802 | Aree della ISO del 19–20 dicembre: Radeon (fx-gpuradeon), NVIDIA (fx-gpunv), NDIS (fx-ndisfin), Win16 (fx-win16beta), Direct3D (fx-d3dbeta round 1-2), scrittura NTFS (fx-ntfsbeta, fx-ntfslog, fx-ntfsreparse); fx-hlperf2, fx-hlperf3, fx-hlfps, fx-cursorshm (GetCursorPos dalla memoria condivisa: chiamate al gate per fotogramma da 5 a 3), fx-gtatexconv, fx-restoreframe, fx-areafix, fx-isofollow. 68,5 MB | 20 dicembre 19:24, boot 200 |
| upd14l | f58618f4 | 7c939802 → 2762900f | fx-gtamenu2 (texture MANAGED fuori dal conto della memoria video, budget AGP delle texture, compatibilità DirectSound, perdita di texture in Mesa savage); fx-hlperf4 round 1-3 (caricamenti senza attese di crescita dello swap, chiamate file Win32 più economiche, invio dei comandi Savage più leggero). 11,3 MB (68 file, 34 patch) | 21 dicembre 09:34, boot 203 |
| upd14m | 28e7831d | 2762900f → 25f5ca9b | fx-gtaperf round 1-2 (stato delle texture di GTA III, mip compresse, array BGRA e copie divise, residenza ed espulsione delle texture Savage, diagnostica per la prova); fx-hlslow round 1-2 (caricamento delle tile sporche ordinato dai ticket dei lettori invece di svuotare il motore a ogni caricamento); `agp=1` in `display3d.cfg`. 32,7 MB | 21 dicembre 21:20, boot 206 |

- Ogni pacchetto è passato dall'avvio di prova (smoke 4/4) e dai cinque primi casi sulla propria immagine, con tre
  eccezioni:
  - upd14g: `acc-indexed-ddraw-640` è fallito una volta con cinque casi in parallelo; rifatto da solo, 2/2;
  - upd14h: primi casi saltati su decisione del proprietario;
  - upd14m: il caso icount dello smoke ha superato la scadenza per il carico dell'host. Sull'immagine di upd14l,
    con lo stesso carico, falliva allo stesso modo; avvio KVM superato, primi casi 5/5.
- La prima build di upd14k si è fermata su `acc-indexed-ddraw-640` (passo lost-1), una regressione vera: la prima
  riparazione del desktop dopo la fine di un lease durava 633 ms e oltre 1,3 s, contro 222 ms prima.
  - Causa: la scansione dei collegamenti, partita circa 150 ms dopo il lease, gonfiava i campioni di costo della
    riparazione.
  - Correzione (fx-restoreframe): scadenza di 500 ms a 1024x768, scansione trattenuta durante il ritorno del display.
  - Dopo la correzione: riparazione in 110-190 ms, primo fotogramma in 14-17 ms.
- A ogni installazione la sonda 3D al boot ha dato `qualified`, spesso dopo da uno a tre rinvii per budget
  (`budget_phase`).

## Prove sulla macchina di prova

### Grand Theft Auto III (SafeDisc 2.51.021, disco originale)

- **Boot 179 (upd14d):** uscita con 0xFEEDFACE, come prima.
  - Il record di `HeapAlloc(size=0x6f8756d0)`, cioè 1,87 GB, era già nei boot 174 e 176. Il valore è l'indirizzo
    di un blocco dello stesso heap usato come dimensione.
  - Dato nuovo: subito prima, SafeDisc chiama `GetModuleHandleA("Ntdll.dll")`, che restituisce 0x70000000 (la ntdll
    di Wine).
- **Boot 181 (upd14e):** ancora 0xFEEDFACE.
  - Dopo `GetModuleHandleA` il programma legge l'intestazione DOS di ntdll (lettura manuale dell'immagine).
  - Poi `HeapAlloc(..., 0x6f9d56d0)` fallisce con errore 8: di nuovo un indirizzo, con gli stessi 16 bit bassi del
    boot 179.
- **Boot 184 (upd14f):** causa trovata nel registro di ntdll.
  - La protezione scorre la tabella dei nomi esportati di ntdll e chiama `ZwQuerySystemInformation`.
  - `NtQuerySystemInformation` gestiva solo la classe 35. Per le altre rispondeva `STATUS_INVALID_INFO_CLASS` senza
    scrivere `ReturnLength`.
  - La richiesta di misura lasciava quindi nella variabile un valore vecchio (un indirizzo dell'heap), l'allocazione
    successiva falliva e il programma usciva con 0xFEEDFACE.
  - Corretto in upd14g da fx-gtasysinfo: classi di Wine 10.0 con il layout e il `ReturnLength` di Windows XP.
- **Boot 187 (upd14g):** protezione superata.
  - La classe 0x0b (elenco dei moduli) risponde `STATUS_INFO_LENGTH_MISMATCH` e poi successo; nessuna uscita
    0xFEEDFACE.
  - Il gioco carica i dati e inizializza Direct3D 8 tramite wined3d, ma sullo schermo non compare nulla.
  - Prima prova, con Half-Life aperto: Half-Life aveva portato lo schermo a 640x480 mentre wined3d interrogava i
    formati a 1018x741. Il DRM rifiuta le dimensioni oltre il framebuffer, quindi wined3d non trovava formati di pixel
    (corretto in opengl32: dimensione limitata al modo corrente).
  - Il primo errore dell'adattatore WineD3D, presente anche con GTA III da solo, era un avviso di Wine
    (`ORM_BACKBUFFER`), non un errore.
  - GTA III da solo:
    - modo 640x480x16 concesso;
    - filmato `Logo.mpg` decodificato a circa 20 fps per circa 25 s, ma schermo nero: la GDI del titolare del lease non
      veniva mostrata;
    - poi revoca dello schermo con un arresto del motore Savage di 8,7 s, thread principale fermo e finestra «Non
      risponde».
  - Corretto in upd14h da fx-gtad3d round 1-3.
- **Boot 190 (upd14h):** il filmato `Logo.mpg` si vede; dopo i filmati, schermo nero e cursore.
  - Con Termina operazione, il thread principale risultava in attesa di un evento da circa 151 s.
  - Causa: stallo tra il thread del gioco e la finestra del filmato (`WM_PARENTNOTIFY`, `WM_SETCURSOR`). quartz non
    rispondeva ai messaggi inviati mentre attendeva.
  - Corretto in upd14i da fx-gtad3d round 4-6.
- **Boot 193 (upd14i):** i filmati `Logo.mpg` e `GTAtitles.mpg` arrivano alla fine e si chiudono.
  - Modo 640x480x16; primo fotogramma Mesa in 169 ms; gioco a circa 25 fps, limitato dalla CPU (GPU occupata al 2 %).
  - Segnalazione del proprietario: lento, cursore fermo, schermo tutto bianco.
  - Profilo: 87 % del tempo nel gate delle chiamate di sistema. La finestra di traccia della protezione restava aperta
    per tutta la vita del gioco; in upd14j si chiude alla concessione dello schermo (fx-gtamenu).
- **20 dicembre, 02:14 (upd14j):** il gioco arriva alla schermata «Conversione texture» e si ferma; il menu è bianco e
  senza cursore.
  - `TXD.IMG` manca, quindi il gioco converte le texture.
  - `gta3.img` veniva riletto di continuo, circa 210 MB ogni 4 s e nessuna scrittura, per oltre 8 minuti.
  - In upd14k, fx-gtatexconv: letture posizionate a fine file e `ERROR_HANDLE_EOF` come Windows, record dei caricamenti
    di file.
- **Boot 200 (upd14k):** il gioco arriva al menu con lo sfondo bianco; «Nuova partita» resta sulla schermata di
  caricamento; niente audio.
  - Le texture MANAGED (512x512 e 128x128 X8R8G8B8) erano rifiutate con `D3DERR_OUTOFVIDEOMEMORY`. Il conto della
    memoria video di Wine 9 le confrontava con i 14,8 MB della Savage; Windows non rifiuta mai la creazione di una
    texture managed.
  - Lo stesso blocco di 67.584 byte di `txd.img` veniva riletto di continuo.
  - Miles apriva DirectSound e lo chiudeva senza creare buffer.
  - Corretto in upd14l da fx-gtamenu2.
- **Boot 203 (upd14l):** texture bianche (due riquadri nel menu, mani e pistole nelle scene) e circa 1 fps.
  - 625 ms per fotogramma, GPU 50 ms al secondo, limite CPU.
  - Profilo: memmove, memcmp e memcpy di msvcrt, trasformazione software di Mesa, `vbo_Vertex4f` in modo immediato.
  - Direct3D esponeva DXT1, ma Mesa upstream non espone `EXT_texture_compression_s3tc` su Savage3D, MX e IX.
  - Lavoro successivo: fx-gtaperf, in upd14m.
- **Boot 206 (upd14m, `agp=1`):** menu a 108-112 fps, nessuna creazione di texture fallita.
  - Dall'avvio al menu 184 s:
    - SafeDisc circa 80 s;
    - letture dal CD di 370-490 ms l'una (scansione di circa 70 file audio in 26 s);
    - `sfx.RAW` letto un cluster FAT alla volta (3,7 MB/s).
  - Sprite del menu bianchi: la coppia texenv COLOROP MODULATE / ALPHAOP SELECTARG1 veniva rifiutata e la texture
    spenta, quindi lo sprite era disegnato nel colore diffuso, bianco.
  - Lavoro successivo: fx-gtaload e fx-gtatexenv, integrati il 22 dicembre
    ([2026-12-23-03](2026-12-23-03-decisioni-integrazioni-21-23-dicembre.md)).

### Half-Life 1.1.1.0

- **Boot 179 (upd14d):** menu ancora disegnato a stadi.
  - Il paint-hold scade a 1870 ms con i pulsanti a metà; cancellazioni di 37-50 ms.
  - Un ridisegno completo dura 605 ms (37 disegni in 435 ms); il costo è in `gdi_dib_copy_rect` e `solid_rects_16`.
- **Boot 181 (upd14e):**
  - Il hold di 2201 ms scade; `SW_SHOWNORMAL` sulla finestra già visibile cancella tutto (85 ms).
  - Segue una pagina di 840 ms con 2197 chiamate GDI.
  - Il thread dell'animazione di comctl32 (38 ms per fotogramma) toglie al menu 172 ms.
- **Boot 184 (upd14f):** dal video del proprietario, sei difetti nei cambi di stato dello schermo:
  1. finestra nera «Console» sul desktop prima del 640x480;
  2. menu disegnato a pezzi;
  3. Carica partita: menu piccolo in alto a sinistra per circa 8 s nel modo 1024x768;
  4. schermata di caricamento parziale, metà e metà con il gioco;
  5. Esc dal gioco: rettangolo scuro, poi circa 12 s di schermo vuoto con scie del puntatore (800x600 → 640x480,
     presentazione GDI rifiutata);
  6. ritorno al modo del desktop e menu in una finestra 640x480 sul desktop.

  Lavoro successivo: fx-hlreturn nei livelli comuni, secondo la regola del gate della beta del 3 dicembre.
- **Boot 187 (upd14g):** tastiera ferma e sparo assente.
  - Causa: `config.cfg` vuoto. Half-Life 1.1.1.0 scrive ogni riga su `nul:` prima di tenerla. Il percorso veniva
    rifiutato (errore 87): 115 aperture fallite, file lasciato a 0 byte.
  - Ritardi misurati:
    - Carica partita 10,9 s: 6,7 s del motore, 3,0 s di crescita dello swap, 1,1 s di cambio di modo Savage, 0,2 s
      di GL;
    - Esc: due cambi di modo, circa 1,07 s.
  - Correzioni in upd14h: fx-cfgloss (nomi di periferica DOS come Windows XP) e fx-pagergrow (crescita dello swap
    senza attese sotto il lock dello spazio di indirizzi, crescita anticipata come NT). All'installazione di upd14h
    i `config.cfg` vuoti di `valve` e `dmc` sono stati cancellati.
- **Boot 190 (upd14h):** per il proprietario il gioco è giocabile e fruibile; chiede più fotogrammi al secondo.
  - 316 s di gioco: 303 limitati dalla CPU (26 fps, GPU occupata al 29 %), 13 dalla GPU (39 fps, 96 %).
  - Il thread principale passa circa metà del tempo nelle chiamate al kernel di ntdll e in USER32.
  - `config.cfg` riscritto (2.976 byte).
  - Lavoro successivo: fx-hlfps.
- **Boot 193 (upd14i):** Carica partita fa chiudere `hl.exe`.
  - Causa a monte: C: passa in sola lettura subito dopo una crescita dello swap. La catena FAT di un salvataggio
    finiva in un cluster libero.
  - Era un aggiornamento della FAT perso: un blocco pubblicato a metà, poi una cessione del turno; l'altro scrittore
    riscriveva una copia vecchia.
  - Correzione in upd14j: fx-fatchain.
  - Al boot 194 ScanDisk ha riparato C: in 30 s (1 catena persa recuperata, 1 voce non valida corretta). Poi l'accesso
    si è bloccato con «Your session could not be started»:
    - il servizio di condivisione teneva il turno di C: dentro la pubblicazione di una transazione;
    - lo scrittore della cache restava fermo.
  - Al boot 195 la sessione è partita in 3,98 s, senza stalli. Correzione in upd14j: fx-logonstall.
- **20 dicembre, 02:19 (upd14j):** giocabile, ma caricamenti lenti e molti blocchi con ripresa.
  - 20-40 fps; blocchi di 1,1-1,6 s ai cambi di livello.
  - ntdll al 41 %: tempo passato nel kernel.
  - Circa 150 coppie di allocazione e rilascio di pagine al secondo.
  - 8 crescite dello swap per 8,9 s al primo caricamento.
  - Correzioni in upd14k: fx-hlperf2 e fx-hlperf3.
- **Boot 200 (upd14k):** 357 s, di cui 318 con fotogrammi.
  - Mediana 31 fps, 10° percentile 14 fps, 134 s sotto i 30 fps.
  - Pause di 11,9, 7,2, 6,5, 5,9 e 4,3 s; una crescita dello swap bloccante di 8,3 s.
  - Caricamenti con 42.561 letture e 208.837 seek.
  - Correzione in upd14l: fx-hlperf4.
- **Boot 203 (upd14l):** caricamenti più veloci.
  - Nella stessa mappa (c1a2), i primi circa 12 s girano a 9-12 fps sia sul boot 200 (upd14k) sia sul boot 203.
  - È una fase lenta preesistente, non una regressione di upd14l. Lavoro successivo: fx-hlslow, in upd14m.
- **Boot 206 (upd14m):** 23 fps medi, limitati dalla CPU (circa 750 ms al secondo).
  - I cali vengono dalle attese prima del caricamento delle lightmap: 130-470 attese e 170-340 ms di thread di gioco
    fermo al secondo, 17-22 fps nelle scene con molte lightmap.
  - L'heap AGP sembrava pieno dal primo fotogramma, ma erano i segnaposto di `driAgeTextures` contati come memoria
    usata.
  - Lavoro successivo: fx-hllight, integrato il 22 dicembre ([2026-12-23-03](2026-12-23-03-decisioni-integrazioni-21-23-dicembre.md)).

### Autotest di area su upd14j (boot 197)

Avviato a distanza il 19 dicembre:

- Quake III: menu superato. Half-Life e Worms non provabili: nel lettore c'era il disco di GTA III.
- Nessuna regressione di upd14j. I difetti trovati sono stati corretti da fx-areafix, integrato in upd14k:
  - Termina operazione rispondeva errore 16: il desktop scambiava i programmi dell'autotest per sessioni dell'utente;
  - la cattura dello schermo rispondeva ENODEV: il monitor era in risparmio energetico;
  - solo 30 controlli su 256: il driver di prova si fermava dopo una pulizia fallita.

## Decisioni del proprietario sui pacchetti

- 16 dicembre 09:57: installare upd14d appena pronto. upd14c non viene installato.
- 17 dicembre 15:11: un solo pacchetto con GTA III e Half-Life insieme (upd14g). Alle 20:51: il pacchetto non aspetta i
  giri successivi di CiukiOS Update.
- 18 dicembre 13:53: all'installazione di upd14h si cancellano i `config.cfg` vuoti di Half-Life.
- 18 dicembre 21:46–21:48: pacchetto subito, senza i cinque primi casi (upd14h).
- 21 dicembre 14:14: `agp=1` sulla Savage per la prova di GTA III, scritto in `display3d.cfg` con upd14m
  ([2026-12-23-03](2026-12-23-03-decisioni-integrazioni-21-23-dicembre.md)).

## Riferimenti

- Validazioni sull'albero di integrazione: `docs/validation/fx-gtamenu2.md`, `fx-gtaperf.md`, `fx-hlperf4.md`,
  `fx-hlslow.md`, `fx-gtatexenv.md` (evidenze dei boot 200, 203 e 206).
- Storia del ramo `wt/beta-img53L` dal 14 al 21 dicembre (commit di fusione citati nella tabella).
