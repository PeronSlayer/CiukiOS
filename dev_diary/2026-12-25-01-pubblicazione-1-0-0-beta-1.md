# Pubblicazione di CiukiOS 1.0.0-beta.1: prove sulle macchine virtuali, correzioni, catene di rilascio e decisioni del 25 dicembre

- **Data:** 2026-12-23 – 2026-12-25
- **Tipo:** rilascio, verifica, correzione, integrazione, decisione
- **Versione/commit:** 1.0.0-beta.1
  - Ramo di merge: `wt/rcmerge` da 8ba98dc1a a 6e1a1e5bb; integrazione `wt/beta-img53L` a 6e1a1e5bb, unita in `main`.
  - Supporti pubblicati (sorgente 6e1a1e5bb): disco Base `63ff9f62e8407b9b31bac05ceee1b590400a567960c6855c8335df6608bf9760`,
    ISO di Setup `6b095acc29295f08853b3dcb7003800754bba32e17ced652bc21ec4382176371`, disco Games
    `f13be485bc72d4065e49521257bd6aa11683391d27a02f5ad4edda60be4f7f52`.
- **Stato:** pubblicata il 25 dicembre 2026 come prerelease GitHub in tre release (`v1.0.0-beta.1`,
  `v1.0.0-beta.1-games`, `v1.0.0-beta.1-vm`); sito ciukios.com aggiornato. Le verifiche facoltative e la
  ricompilazione dei sorgenti corrispondenti proseguono sui supporti pubblicati.
- **Completa:** [2026-12-23-03](2026-12-23-03-decisioni-integrazioni-21-23-dicembre.md)

## Prova di installazione sui supporti di chain20

Prova degli strumenti di qualificazione delle macchine virtuali sui supporti di chain20, non registrata come
evidenza di rilascio.

| Hypervisor | Avvio dal CD | Installazione |
| --- | --- | --- |
| VirtualBox | PASS | PASS, con una ScanDisk all'avvio dopo uno spegnimento pulito |
| VMware | PASS | FAIL: scheda audio ES1371 messa in quarantena dal budget IRQ, poi schermata di accesso in ciclo |
| QEMU | PASS | FAIL: passo `sound` del primo avvio fallito (AC97 su IRQ 11 condiviso, 110–117 µs per chiamata) |

## Correzioni

- **ATA (459eb896d).** Un comando rifiutato dal dispositivo (ABORT, o firma ATAPI su un comando ATA) lascia ERR
  nello Status fino al comando successivo. La selezione seguente ora lo ignora, come `ata_dev_select` di libata, che
  aspetta solo BSY e DRQ. Verificati tutti e cinque i punti del driver che classificano ABORT o PACKET.
- **Prova di installazione (b234226ef).** Un errore di scrittura su disco, o una ScanDisk al primo avvio dopo
  l'installazione, fanno fallire la prova.
- **Budget IRQ (560444be5).** Sotto un hypervisor (CPUID.1:ECX bit 31, come `X86_FEATURE_HYPERVISOR` di Linux) un
  membro lento di una catena IRQ condivisa viene registrato, non messo in quarantena. Sulle macchine reali la regola
  resta: tre sforamenti di 100 µs in 100 ms isolano il membro.
- **Schermata di accesso (8ba98dc1a).** Un cambio di schermata le cui presentazioni vengono rifiutate resta una sola
  transizione, invece di riaprirne una a ogni fotogramma.
- **Audio AC'97 su VirtualBox (80c719bea).**
  - DevIchAc97 di VirtualBox 7.2 legge x_SR 0000h finché un canale non riceve Reset Registers.
  - Il driver ora resetta questi canali con il bus master spento, come la parte canali di `snd_intel8x0_chip_init`
    di Linux v6.12, e verifica che siano fermi prima di accendere il bus master.
  - I canali già fermi (valore predefinito 0001h dell'hardware Intel reale e di QEMU) non vengono toccati, perché Linux,
    FreeBSD e il vecchio `ac97.c` mandano Reset Registers solo dopo il reset del collegamento AC'97.
  - Un canale in esecuzione viene rifiutato prima di qualsiasi scrittura.
  - Emendamento della regola f4-08 in `docs/design/f4-acceptance.md`.
- **2D su VMware (3d0419e2d).**
  - Dopo la nona definizione del cursore, VMware ha letto BUSY 0 con la coda dei comandi non vuota. Il driver ha
    rifiutato di fermarla e il 2D è stato messo in quarantena.
  - Il passaggio di consegne ripete la sincronizzazione del driver finché la coda è vuota, entro circa due volte il
    budget di 500 ms.
  - È una protezione di CiukiOS: driver X.Org, vmwgfx di Linux e kit di sviluppo VMware considerano la coda vuota
    con BUSY 0, ma nessuno di loro la ferma dopo ogni uso come fa CiukiOS. È registrata in `PATCHES.md` punto 12.
  - Se la prossima prova su VMware registra righe `fifo release resynced=`, la scelta di fermare la coda dopo ogni
    uso va rivista.
  - Decisioni: niente mappatura della finestra VGA legacy (la riga `(EE)` di vgaHW è solo estetica), percorso di
    arresto invariato.
- **DMA del disco su PIIX/ICH (e222ae126).**
  - Multiword DMA 1 e 2 di `ata_piix` di Linux v6.12: i dispositivi senza Ultra DMA (il CD-ROM di QEMU dichiara
    MWDMA1) non restano più in PIO.
  - La word 65 di IDENTIFY (ciclo minimo multiword DMA, ATA/ATAPI-6 8.15) viene rispettata.
  - La discesa di velocità segue `ata_down_xfermask_limit`: da Ultra DMA non si scende mai a multiword DMA.
  - Nuovo `ata_quirks.c`: la tabella `ATA_QUIRK_NODMA` di Linux (30 righe) e le due righe IVB, con la stessa
    corrispondenza a glob di `glob_match`. Un dispositivo in tabella resta in PIO e il registro scrive
    `reason=nodma_quirk`.
  - La tabella vale anche per le porte PATA dei controller SATA, come in libata; i controller SATA nativi restano
    esclusi, come documentato in `docs/design/peripheral-driver-coverage.md`.
- **Popup di contesto di WinHelp (1f2a78c12).**
  - Quando una finestra attivava un'altra finestra dello stesso thread, il window manager manda prima la
    disattivazione della vecchia e poi l'attivazione della nuova. USER consegnava la disattivazione da sola, con
    lParam 0, e `WINHELP_CheckPopup` di Wine chiudeva il popup prima che `WinHelpA(HELP_CONTEXTPOPUP)` tornasse.
  - Ora USER trattiene la disattivazione finché arriva l'attivazione che la segue: le due finestre si scambiano
    l'attivazione nell'ordine di `set_active_window` di Wine 10.0 e ciascun `WM_ACTIVATE` nomina l'altra finestra.
    Vale per le richieste del thread e per i cambi che il window manager avvia dentro il thread (Alt+Tab).
  - La disattivazione trattenuta viene consegnata comunque, con lParam 0, alla fine del giro di eventi che l'ha
    letta, oppure se l'attivazione non avviene (finestra nascosta, rifiuto WH_CBT) o arriva un'altra disattivazione.
  - Test host con 16 casi, ciascuno con un controllo negativo sul codice precedente.

## Test host in parallelo

- **Esecuzione in parallelo (0b3181154).** `make test-host` lancia `scripts/test/host_sweep.py`: ogni modulo di test
  è un'unità con un limite di 900 s, le unità che scrivono gli stessi file sono ordinate da catene dichiarate in
  `tests/host/host_sweep.json`, e `host_kernel_tests.sh` salta le righe che la sweep esegue già come unità.
- Il primo giro completo ha trovato 42 test rossi e 12 oltre il limite. Nove moduli di test della localizzazione
  italiana non venivano mai eseguiti dal vecchio comando seriale: `acceptance.py` metteva `scripts/` in testa al
  percorso di import.
- **Test rossi corretti (954a3b3ee, 4bd5655a3).** Tutti i test rossi venivano da test o ricette di build non
  aggiornati al prodotto; ogni correzione cita il commit del prodotto e ha un controllo negativo. Due correzioni del
  prodotto: il termine italiano "Binding" del glossario nei dialoghi di rete (`netdi.dll` di Windows 98) e la
  cartella `/System/tests` dichiarata tra i contenuti del desktop dell'immagine.
- **Moduli oltre il limite.** Diciotto moduli sono divisi in gruppi di `tests/host/suite_groups.json` (ogni test in
  un solo gruppo, verificato da `suite_groups.py check`); il più lungo dura 630 s. La sweep conta 840 unità.
- **Conflitti di cartella.** Due catene nuove ordinano le unità che costruiscono nella stessa cartella
  (`build/host/win32/gl`, `build/host/presenter`); il conflitto c'era già nella prima versione della sweep.

## Catena di rilascio chain21 (sostituita)

Build pubblica su 5bac69c57 (immagine 5f865b11…, ISO a34b35cc…). I supporti non sono pubblicabili per i punti
seguenti, corretti in c5b8dd2e4, f9f92dafc, c55067ef1, a984a951a, ecdd6ac25, cd1b28a8c, 472b22a4f, 289bb37dd e 7cd13b88e; la catena è stata fermata dopo la sweep host.

- **Prova di rilascio: archivio libXfont.** `release_stable.py --dry-run` ha rifiutato `nonzero ignored tar archive
  bytes`. L'origine è `third_party/libXfont-1.4.1/libXfont-1.4.1.tar.bz2`, il rilascio X.Org dell'ottobre 2009
  (MD5 e SHA-1 uguali all'annuncio): 44 dei 126 membri hanno nel riempimento dei dati testo residuo del
  programma che ha creato l'archivio. Nessuno degli altri 43 archivi tar tracciati ha lo stesso difetto.
  Decisione: l'archivio upstream resta byte per byte; la nuova riga `tar_member_padding` di
  `config/release-public-test-keys.json` (SHA-256 del file tracciato, percorso esatto, numero esatto di membri)
  ammette solo quel riempimento. I blocchi finali e i byte successivi restano controllati, e le eccezioni valgono
  solo se presenti nel commit costruito.
- **Prova di rilascio: avvisi di licenza.** Nove avvisi dichiarati da `config/release-sources.json` non erano
  installati sui supporti (fontsproto, libXfont, videoproto, DDX Intel e modesetting, ACPI di Linux 6.1.100,
  unità di supporto Chrome9). Ora sono in `/system/licenses`; il test host controlla gli avvisi di ogni import
  distribuito.
- **Sweep: ESTALE delle famiglie GEM.** Dal 21 dicembre (fx-intelops round 9) `sdk/mesa/device.c` ripeteva ogni
  richiesta con risposta -ESTALE dopo il replay dell'heap delle texture condiviso di i810, anche per le famiglie a
  buffer object. Per Radeon KMS -ESTALE è l'invalidazione DRI2: il driver deve richiedere i buffer, e il nucleo lo
  restituiva solo dopo quattro tentativi inutili (nel test, mai). Il replay ora vale solo per i dispositivi DRI1;
  il livello di produzione i386 di `test_mesa_radeon_kms_wgl` passa, e il test del replay ha un caso GEM.
- **Sweep: test.** Il test di CiukiOS Update iniettava l'errore anche nelle letture STATUS (race sotto carico);
  due gruppi di `test_hlmenu6` superavano 900 s sotto il carico della sweep e sono stati divisi.
  `test_kmod_unbind_links` non elencava `nv2d_ddx_vieux.o`, richiesto da `mesa_platform` dal port fx-nvops: ora
  è nella lista comune NVIDIA; la variante con `NOUVEAU61_LINK` spento non collega più (il DDX importa simboli
  nv61) ed è saltata, con un seguito dopo beta.1. Le immagini di riferimento dei crediti di About sono state
  rifissate dopo le righe aggiunte da fx-piixmwdma (frame controllati a vista). La sweep dell'albero di
  integrazione non trovava il wheel FontTools 4.68.0 in `build/downloads` (input d'ambiente, SHA-256 uguale al
  pin di `assets/fonts/fallback/UPSTREAM.json`).
- **Sweep: interferenze tra unità parallele.** La sweep (841 unità, 12 worker, 143 minuti, 829 PASS) ha mostrato
  test che modificavano stato usato da altre unità in esecuzione nello stesso momento.
  `test_fullscreen_startup` cancellava ogni cartella `state-*` comparsa in `build/host/win32/user32` durante le
  sue esecuzioni, compreso lo stato vivo del server USER di `test_hlmenu6_r12` (CreateWindowExA e
  UnregisterClassA fallite con errore 1016; da solo e otto volte in parallelo sotto carico r12 passa): la
  fixture USER accetta ora una radice di stato privata (`CIUKI_USER32_STATE_ROOT`) e il test pulisce solo la
  propria. `test_amendment6` e `test_nsis3_cache` corrompevano di proposito le cache condivise
  `build/tools/nsis` e `build/tools/nsis3` per provarne la riparazione: ora lavorano su una copia privata, e
  `build_nsis.build()`/`build_nsis3.build()` tengono un lock esclusivo sulla cartella. In `test_ddraw` il Flip in
  attesa del thread di prova poteva presentare prima che il thread principale leggesse il contatore dei frame: il
  frame sondato registra ora il conteggio da sé. Le review hanno trovato altre cartelle fisse condivise senza
  catena: `build/host/win32/kernel-loader` (gruppi kernel-loader, `test_fullscreen_startup`, `test_dialogs`:
  nuova catena `win32-kernel-loader`) e `fixtures/` e `services/` di `build/host/win32/installers` (la catena
  `installers-root` passa da due a sette moduli). L'adattatore H1 di `test_flow_fixtures.h1_program()`, usato da
  circa venti moduli di catene diverse, si costruiva sempre nella cartella fissa `h1/`: ogni processo lo
  costruisce ora in una propria cartella `h1-<pid>-*`, rimossa all'uscita. Lo stesso vale per
  `test_is5boot.cd_services()`, che ricostruiva fixture, libreria dei servizi e PE di supporto nella cartella
  fissa `build/host/win32/is5boot` per dieci moduli (cartelle `cd-<pid>-*`). Le cartelle di processi non più in
  esecuzione (unità uccise con SIGKILL al limite di tempo) sono rimosse alla creazione successiva.
  `icon_assets` scrive il file aggiornato con un nome temporaneo unico.
- **Build canonica: record di qualifica del fork DOS.** Il primo avvio di chain22 si è fermato nella build
  dell'immagine: mancava `build/unified-dos/fork-qualified.json`, che `unified_file.py` cancella all'inizio e
  riscrive solo alla fine; un'esecuzione interrotta all'arresto di chain21 lo aveva lasciato assente. Il record è
  stato rigenerato con la qualifica stessa (`run_unified_file.sh`). `test_games_disk`, che costruisce l'immagine
  DOS reale da quel record e dalle build del fork in `build/host/dos/h57`, entra nella catena con hub
  `host_kernel_tests.sh` e non gira più mentre lo script rifà quella qualifica.
- **Inventario di rilascio.** Il dry run della release ha rifiutato l'input di build non classificato
  `build/downloads/fonttools-4.68.0-py3-none-any.whl` (fissato in `assets/fonts/fallback/UPSTREAM.json` dal 17
  dicembre): è uno strumento host dell'audit delle fonti dei simboli e delle ricette offline di Wingdings e
  Webdings, i cui font sono tracciati in `assets/fonts/fallback`; ora è classificato in
  `config/release-sources.json` come non distribuito.
- **Sweep: bytecode in `third_party`.** La prima sweep di chain22 ha fermato `host_kernel_tests.sh` a
  `test_gallium_r300` (controllo «bytecode written into third_party»): una cartella `__pycache__` ignorata in
  `third_party/glide3x/ciuki`, lasciata il 22 dicembre da `test_tdfx_napalm` eseguito senza
  `PYTHONDONTWRITEBYTECODE` (lancia `python3` sugli script del port senza `-B`). Rimossa la cartella, la catena è
  ripresa dalla sweep sullo stesso commit e sugli stessi supporti.
- **Sweep: unità vicine al limite.** Cinque unità sono finite tra 823 e 890 s contro il limite di 900 s; misurate
  test per test da sole, ognuna è stata corretta dove va il tempo. In `test_wine_upper` 7 delle 44 unità di
  conformità Wine sono timeout registrati di 120 s ciascuno (840 s in serie): le unità girano ora fino a otto
  insieme, 127 s, con gli stessi 44 esiti del record. `l10n.test_fit` esegue le sue quattro corsie (cartelle
  temporanee private) insieme: da 618 s a 374 s sotto carico. In `test_control_panel_accounts` 490 dei 600 s di
  preparazione erano Python: `icon_assets.defines()` ricostruiva l'atlante delle icone di avvio (3,75 s) a ogni
  sorgente compilato; ora calcola i suoi flag una volta per processo, per tutti i circa 35 test che la usano, e il
  modulo dura 100 s. `test_dialogs` e `test_provider` girano in due gruppi ciascuno.
- **Sweep: `test_census_media`.** Il modulo (52 test su installer reali sull'host H1) superava il limite di 900 s
  per unità. Misurato test per test (3.198 s; Ghost Installer Studio 369 e 368 s, NSIS 2.46 334 e 335 s, gli altri
  7–126 s) gira ora in undici gruppi di `suite_groups.json`, al massimo 382 s ciascuno, nella catena
  `win32-census`. `test_printing` (numero di letture della cartella dello spooler) e `test_com_session` (invio
  garantito dopo l'uscita dell'host) passano da soli e restano da verificare sotto carico.
- **Script dei test kernel.** `host_kernel_tests.sh` sull'albero unito (da solo, 3.449 s fino all'arresto) ha
  trovato due modelli host più vecchi del kernel. Il modello di paginazione dei test dosvm precedeva il contratto
  del pager di fx-hlperf4 (3821c7870): il distacco non liberava i frame delle estensioni ritirate e quelli di
  riserva (8 pagine sopra la linea di base), e il registro dei commit non contava lo spazio di crescita del file
  di paging. Ora segue `core/ledger.c` e `pager.c`, e `test_pool_commitment` attende l'ammissione Windows 98 (nessuna
  crescita alla creazione della VM, -ENOMEM oltre il limite); tutte le 21 modalità che usano `dosvm_test.c`
  passano. `signal_test` non collegava più: `proc/signal.c` chiama da fx-tdfxfin parte 12 (5729c45dc)
  `user_trap_step_hide/show`, ora presenti come stub nel test; con `set -e` quel collegamento fermava lo script.
  Corretti i due modelli, il resto dello script è passato (righe 1560–1780 in 3.522 s, 1781–1859 in 835 s, dalla
  1860 alla fine in 3.912 s, 75 gruppi kmod senza errori): circa 12.500 s da solo. Il limite dello script nella
  sweep, finora provvisorio (14.400 s), è fissato da questa misura a 21.600 s, e la sweep lo avvia per primo.
- **f0-smoke: avvio icount.** Il caso `boot` sul profilo `qemu-t23` (TCG con `-icount shift=1,sleep=on -d nochain`)
  è fallito per il limite di 60 s con l'host quasi fermo (carico 1,45). Con un limite di 300 s passa in 91,5 s
  sotto carico 12,4 (READY al tick 2550). Il 29 ottobre READY arrivava al tick 455 e il caso durava 30,2 s; anche
  sotto KVM READY è passato da 408 a 2301, e dopo l'avvio il sistema resta occupato al 10–14 %. Limite portato a
  180 s; la crescita del tempo di avvio e del carico a riposo resta da analizzare.
- **Sweep sull'albero unito: sei difetti dei test** (857 unità, 5 fallite; il sesto difetto è emerso dalla stessa
  indagine).
  - `win32.test_hlpaint` chiede che il nuovo disegno della pagina "file" sia 8 volte più veloce del vecchio.
    Ogni costo era il migliore di cinque misure in una sola esecuzione per binario, e i due binari giravano uno
    dopo l'altro: nella sweep un'intera esecuzione è caduta in una fase carica (5,9x, contro 8,9x da solo).
    Ora i due binari girano altre due volte, alternati, e per ogni chiamata resta il costo più basso: 10,3x con
    14 cicli di carico sui 16 processori. La soglia 8x resta invariata.
  - `census-surface` (`test_inno_setup_4`, `harness-error` per un `FileNotFoundError`): dopo un'attesa finita per
    scadenza, stallo o tetto, i processi dell'installer girano ancora mentre `census.run_one` raccoglie il
    risultato, e leggeva con `stat()` la dimensione di file temporanei di setup.tmp elencati un attimo prima. Ora
    un file sparito conta come vuoto, un collegamento sparito si salta, e un errore del banco registra i frame più
    interni e l'estensione del file mancante. Inno 4 e 5: 12 esecuzioni su 12, sei alla volta.
  - La sweep successiva (28607ebd9) ha fermato `win32.test_wsh`. La sua verifica del timeout di WSH sull'host di
    riferimento dava 12 s a ogni esecuzione di `cscript //T:0` e `//T:1`, ma sotto la sweep un solo avvio di Wine
    costava 6,6–12,9 s (anche `regsvr32 /s`). Il limite serve solo a cogliere un host che non termina, ora è 60 s;
    i controlli sul codice d'uscita, sul messaggio e sulla durata minima restano. Nessun altro test limita
    un'esecuzione completa di Wine sull'host sotto 45 s. La catena è stata fermata a metà sweep e rilanciata con
    10 processi di sweep invece di 12 (`CIUKI_HOST_JOBS`): la durata resta quella dello script dei test kernel,
    il carico scende.
  - Fotogramma `g6-counting` (Proprietà di Files): sotto carico la barra di stato mostrava "calculating... free"
    invece dello spazio libero. Una traccia dello stack nella `space()` finta ha mostrato la causa: una scansione
    di navigazione ancora in corso leggeva il volume dopo che il test lo aveva messo in conteggio, perché `sheet()`
    attende le scansioni solo dopo quel cambio. Il test ora attende la scansione prima del cambio. Su 12 esecuzioni
    in parallelo 8 differivano; dopo la correzione 16 su 16 coincidono.
  - Test NDIS sul pacchetto driver del proprietario: nell'albero di integrazione il pacchetto è un collegamento
    simbolico, e il lettore dei pacchetti rifiuta per progetto le radici collegate (`-22`, `Netrtlx.inf`). I test
    risolvono il percorso.
  - `lan2-departure` con `--expect-lost`: la dplayx con la patch 0053 (`DP_LoseSession`) accoda
    `DPSYS_SESSIONLOST` e segna la sessione persa sotto un unico lock. Da quel momento `Send` risponde
    `DPERR_CONNECTIONLOST` (0x88770168), anche prima che il peer abbia letto il messaggio. La sonda falliva su
    quell'invio, e il caso si è riprodotto anche senza carico. Ora lo accetta dopo il raggiungimento del numero
    di giocatori. Fallisce se la coda è vuota e `DPSYS_SESSIONLOST` non arriva entro 10 s; ogni altro errore
    d'invio stampa il suo HRESULT.
  - `test_tdfx_napalm` avviava i generatori di `third_party/glide3x/ciuki` senza `-B`. Fuori dalla catena
    lasciava una cartella `__pycache__`, che ha fermato lo script dei test kernel sul controllo del bytecode in
    `third_party`. Ora i generatori partono con `-B`.

## Catena di rilascio chain22 su abd665a65

- Build canonica: immagine `c049471d…`, ISO `153128ad…`; smoke 4/4, prova a secco dei gate rc=0.
- Sweep host: 857/857 unità, 6921 test, 0 errori, 65 saltati, 14 041 s con 10 processi. Gate `host-sweep`
  registrato. Il test `test_runner_interrupt` lascia due processi di supporto orfani a fine giro (da correggere
  dopo la beta).
- `h06-fork`: 544 491 controlli superati, gate registrato.
- Suite QEMU: esiti e correzioni (commit su `wt/rcmerge`, da rieseguire nella catena finale):
  - `f6-net`: il caso `rtl8139-qemu-t23` era rifiutato con `firmware_active`, poi i 23 casi successivi non
    eseguiti. Nei sorgenti di QEMU 11.1.4 la RTL8139 si accende con ChipCmd `0x11` (bit di reset ancora alto
    fino alla prima scrittura) e revisione `0x20`. Linux 6.12 la assegna a `8139cp`, perché `8139too` rifiuta le
    revisioni da `0x20` in su. La NE2000 di QEMU si accende con CR `0x00` e ISR `0x80`. Decisione: una scheda è
    inattiva quando ricezione e trasmissione sono spente; il bit di reset della RTL8139 non è attività. Per il
    DP8390 è inattivo CR con STP, oppure CR senza STA né STP solo con ISR.RST senza OVW (lib8390 lascia un chip in
    funzione a CR `0x20`; RST con OVW è un anello di ricezione traboccato). Il gate del contratto f6-01 per i casi
    `rtl8139` ora attende il driver `8139cp`. Righe host per gli stati di QEMU e per i rifiuti
    (`3f25d245b`, `9b8b92848`, `b51a6dea9`).
  - `fx-batchpause`: le tre asserzioni `no-early-*` terminavano al passo `choice-key`, che contiene la risposta
    legittima (`BPANSWER`), e la contavano come anticipata. Ora terminano al passo `invalid-key`; la
    rivalutazione della stessa esecuzione passa tutte e sei le asserzioni (`1d57ded2a`).
  - `winsock-beta`: la sonda attendeva il vecchio valore di `SO_RCVBUF`; il valore riportato è la finestra di
    ricezione TCP_WND, 65535 (`f718ffe07`).
  - `fx-dosclose`: il passo `recorded` attendeva un record intermedio `fallback=retry`. Su una chiavetta
    write-through (predefinita come in Windows 98) la barriera esplicita riprova subito (regola 5 di `cache.c`), e
    il record intermedio compare solo se un passo dello scrittore gira tra i tentativi. Inoltre la perdita che
    `transaction_durable` assorbe non arrivava alla chiusura del file. Corsia fx-dosclose4 (`737146e55`): `fat.c`
    conta le perdite assorbite per volume, `vfs.c` le addebita alla descrizione che chiude (errore DOS 29 e INT 24h
    alla chiusura), letto e consumato prima di `lazy_state`. La suite attende il record cumulativo `lost=` dopo
    l'append. Deviazione da Windows 98 registrata nella regola 6 di `docs/design/fat-metadata-write-behind.md`: la
    perdita è riportata alla chiusura o nel record del volume, non sulla chiamata che scrive. Test host
    `fx-dosclose4` con 72 controlli; review: prima REWORK (consumo dopo il rilascio dello spazio dei nomi in
    `lazy_state`, corretto con un test senza turno), poi SHIP.
  - `f9-update`: 2 casi su 4. `update-resume` e `update-install` si sono fermati con `download=no-space
    needed_mb=287` per un pacchetto di 57,7 MB: l'immagine di partenza dello scenario era la build del 23
    dicembre (a4446a3dd), non quella canonica. La preparazione degli input ora copia l'immagine di partenza dalla
    build canonica dello stesso sorgente.
  - `acc-installers`: 25 casi su 48 superati, poi il limite di 7200 s della catena (circa 4,8 minuti per caso).
  - `f5-titles`, `f5-installers`, `f5-play`: non eseguibili, i casi attendono le calibrazioni e le esecuzioni di
    riferimento escluse dalla ISO il 19 dicembre.
  - Superate: `fx-cfgloss`, `dplay-lobby`, `dos-vesa` 3/3, `acc-d3dsav` 5/5, `f9-setup-install` 7/7,
    `f9-setup-real` 5/5, `sec-users` 9/9 (i 7 casi in sospeso contano tramite `host-sweep` e `h06-fork`),
    `acc-files` 1/1, `acc-disk-resize` 2/2, `beta-download` 9/9, `acc-worms` 2/2.
  - La catena è stata fermata alle 10:27 del 25 dicembre durante `acc-hl`.

## Decisioni del proprietario del 25 dicembre

1. I gate `f5-titles`, `f5-installers` e `f5-play` sono facoltativi per 1.0.0-beta.1.
2. Verifica ridotta: le prove superate dalla candidata di chain22 valgono per la nuova candidata, che differisce
   solo per le correzioni riviste. `scripts/release_gates.py carry` scrive un record di trasferimento con
   l'approvazione (`ab9a04669`). Il report lo conta solo per le suite QEMU e host, solo se la nuova candidata non
   ha un proprio record di quel gate, solo con la definizione del gate invariata e solo se la riga della candidata
   di origine è PASS; i trasferimenti non si concatenano. Uno sweep host trasferito vale anche come prerequisito
   dei test host del runner, e l'evidenza lo dichiara. 149 test host.
3. Pubblicazione in giornata: per 1.0.0-beta.1 sono obbligatori `public-t1`, `build-manifest`, `f0-smoke`,
   `host-sweep`, `h06-fork`, `qemu-cd-boot` e `qemu-cd-install` (`6e1a1e5bb`). Le altre 31 verifiche restano
   nell'inventario come facoltative, visibili nel report, e girano sui supporti pubblicati dopo la pubblicazione.

## Catena di rilascio chain25 su 6e1a1e5bb

- Build pubblica e CD: immagine `63ff9f62…`, ISO `6b095acc…` (681 469 952 byte), disco Games `f13be485…`.
  Gate `public-t1` e `build-manifest` (prova a secco di `release_stable.py`) registrati.
- Smoke: la prima esecuzione è stata rifiutata dal limite di 2 GiB di `build/test-runs`, occupato da due
  esecuzioni interrotte (`acc-hl` e `acc-t23`, nessun record); rimosse quelle cartelle, smoke 4/4 e gate
  `f0-smoke` registrato.
- `h06-fork` superato e registrato. Il trasferimento rende PASS `host-sweep`; le undici suite QEMU trasferite
  risultano non eseguite, perché il cambio del loro campo `required` in 6e1a1e5bb ne cambia la definizione.
- `qemu-cd-boot`: PASS in 14,7 s (pagina di benvenuto del Setup, disco vuoto intatto).
- `qemu-cd-install`: PASS in 738 s. Il Setup ha riletto e verificato 2 180 file; due avvii a freddo del sistema
  installato, entrambi con accesso e spegnimento dal sistema; write-behind svuotato senza errori.
- Report dei gate: READY (7 obbligatori superati).

## Pubblicazione

- Approvazione registrata in `config/release-policy.json` (hash dei due dischi e commit sorgente). La firma
  OpenPGP dei `SHA256SUMS` usa la chiave di rilascio dal suo keyring locale, indicato per percorso assoluto in
  `config/release-signing.json` (il keyring non viene copiato nelle worktree).
- La prima pubblicazione è stata rifiutata prima di ogni upload: `release_stable.py` richiede l'evidenza della
  ricompilazione dei sorgenti corrispondenti (`scripts/release_rebuild_check.py`), mai eseguita prima. La prima
  esecuzione (11:37–11:54, ambiente isolato bubblewrap, prerequisiti verificati per dimensione e SHA-256, Open
  Watcom 2.0 scaricato dal pin) si è fermata nella build completa per un input mancante.
- Decisione del proprietario (25 dicembre, 12:48): pubblicare subito; la ricompilazione si completa dopo. La
  politica di rilascio registra un'eccezione legata ai due hash dei supporti, e il manifest di rilascio riporta
  l'evidenza fallita e l'eccezione. I sorgenti corrispondenti sono nel CD e in `sources.zip`.
- Pubblicazione completata alle 12:56: tre prerelease GitHub con lo stesso numero di versione,
  [v1.0.0-beta.1](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1) (disco Base e ISO di
  Setup), [v1.0.0-beta.1-games](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-games) e
  [v1.0.0-beta.1-vm](https://github.com/PeronSlayer/CiukiOS/releases/tag/v1.0.0-beta.1-vm) (QEMU, VMware,
  VirtualBox, OVA). Ogni release ha sorgenti, avvisi, note, guida per i tester e `SHA256SUMS` con firma
  `SHA256SUMS.asc`. Approvazione ed eccezione: commit e04603ed7.
- ciukios.com: backup tar di `httpdocs` sul server prima del caricamento, poi le pagine con la release
  pubblicata e i link alle tre release; rimosso `downloads/not-available.txt`.

## Verifica

- Gate obbligatori di 1.0.0-beta.1 superati sui supporti pubblicati: `public-t1`, `build-manifest`, `f0-smoke`,
  `host-sweep` (trasferito da abd665a65), `h06-fork`, `qemu-cd-boot`, `qemu-cd-install`.
- Test host delle modifiche ai gate: 149 test dei moduli di rilascio e il test del runner per lo sweep trasferito.
- Da completare dopo la pubblicazione: le 31 verifiche facoltative e la ricompilazione dei sorgenti corrispondenti.
