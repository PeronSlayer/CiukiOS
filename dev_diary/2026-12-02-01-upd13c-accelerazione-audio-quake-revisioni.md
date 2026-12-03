# Pacchetto upd13c: accelerazione che torna dopo un blocco, attese del driver senza fermare la CPU, Quake III, Worms, animazioni a una cadenza per fotogramma, revisioni incrociate e integrazione

- **Data:** 2026-12-02 – 2026-12-03
- **Tipo:** decisione, verifica su hardware, correzione, integrazione
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L` da 2dfce996f a b5170738b (pacchetto) e db7d46ed6 (impronte
  di frame dei test); rami di lavoro `wt/upd13c`, `wt/u13*`
- **Stato:** pacchetto upd13c costruito e collaudato (host, build canonica, smoke QEMU, primi casi); installazione sulla
  macchina di prova in attesa del via del proprietario
- **Completa:** [2026-12-01-03](2026-12-01-03-strisce-arcade-tutti-i-temi-correzioni-upd13b.md)

## upd13b sulla macchina di prova

- upd13b installato (identità 3bd6ad16) e autotest completo: 118 controlli falliti, 86 di animazione (fotogrammi
  sotto la cadenza, fotogrammi lenti) e 32 funzionali, di cui 8 eseguiti per la prima volta.
- Difetti segnalati dal proprietario durante la prova: trascinamento delle finestre non più fluido dopo un programma 3D;
  Worms che si chiude durante una partita; installer di Quake III che mostra un riquadro nero; audio del menu di
  Quake III a scatti; schermata grigia con l'eseguibile 1.32c; ricerca dei server di Quake III che termina il gioco;
  Proprietà di un'icona che apre Files con un errore e "Trova destinazione" che non apre il percorso; notifiche che non
  si chiudono; perdita dell'accelerazione grafica; sfondo lento all'avvio; frequenza di Quake III sotto i 30 fotogrammi.

## Cause trovate

- Trascinamento: dopo la restituzione della cache 3D il motore 2D Savage rifiuta con EAGAIN i trasferimenti verso la
  cache fuori schermo; il percorso a lotti non verificava di nuovo le scritture. Il primo rifiuto ora azzera la cache,
  come `ExaOffscreenSwapIn` di EXA.
- Worms: un overrun della tastiera PS/2 (00h/FFh) faceva una risincronizzazione globale dell'input che annullava la
  cattura del mouse del gioco; il clic destro arrivava alla finestra del menu, con la tabella dei suoni non ancora
  caricata.
- Ricerca dei server: Quake III non azzera `sin_zero` e l'ABI nativa rifiutava i byte riservati non nulli (EINVAL).
- Schermata grigia: la console d'errore di Quake III (Sys_Error) restava sotto la finestra OpenGL a schermo intero
  presentata in modo diretto.
- Accelerazione persa: un blocco del motore 3D lasciava una chiusura rifiutata in ciclo (circa 70 000 righe di
  registro) e il recupero aspettava un cambio di modo.
- Audio: una sospensione di 89 ms nella chiusura del contesto 3D (`udelay` nel percorso Savage) mentre il desktop teneva
  il presentatore.
- Frequenza: dopo il riavvio forzato del mattino il marcatore di tentativo aveva spento la lettura dello stato dalla
  pagina d'ombra; con l'ombra 45,7 fotogrammi medi (avvio 107), senza 33,5 (avvio 109), con `hw_read` al 30,5 % dei
  campioni. Lo stato d'ombra è stato riattivato con `ciuki-update display3d shadow=auto`.
- Sfondo: la cache dello sfondo decodificato non veniva mai trovata (`source=miss`), 6,4 s di decodifica all'avvio 109.

## Decisioni

- Decisione del proprietario: i programmi standard di Windows (Blocco note, WordPad, Paint e gli altri) avviano i
  programmi CiukiOS.
- Decisione del proprietario: l'audio va corretto alla causa, non con un adattamento graduale. Il decadimento del
  margine audio in sessione resta solo come rete di sicurezza (`AUDIO_LEAD_VERIFY_MS` 20 s).
- Decisione del proprietario: le notifiche si chiudono dopo il loro tempo anche senza input.
- Decisione del lead, console d'errore dei giochi: come in Windows 98 una finestra della sessione sopra il drawable a
  schermo intero viene composta dal desktop nel modo video tenuto; la presentazione diretta riprende quando il drawable
  torna in cima. I comandi OpenGL durante la pausa non arrivano a Mesa come errore (Mesa savage chiama `exit` su un
  invio fallito): le attese di sincronizzazione sono completate localmente e la chiusura viene ritentata.
- Decisione del lead, immagini ISO montate: visibili a tutte le sessioni come un'unità CD, come Mount-DiskImage di
  Windows 8 e le unità virtuali di Daemon Tools; smonta l'utente che ha montato o un amministratore.
- Decisione del lead, stampanti: una vecchia stampante senza indicazione di provenienza con Letter passa una volta al
  formato regionale (A4 in italiano), perché CiukiOS non chiedeva il formato quando le stampanti venivano aggiunte.
- Decisione del lead: il marcatore di tentativo spegne una funzione solo con un guasto registrato; un riavvio senza
  prova di guasto la lascia attiva e una funzione spenta viene riprovata dopo una sessione pulita.
- Decisione del proprietario, 3 dicembre 00:15 circa (opzione A): upd13c parte con le correzioni della macchina di prova;
  consolidamento GPU, i740 e NDIS nel pacchetto successivo. La stampa Point and Print era inclusa solo se l'unione fosse
  risultata pulita: non lo era (oltre 18 moduli host rotti) ed è stata tolta da upd13c.

## Lavoro e revisioni

- 14 lane Codex dal ramo del pacchetto (glerror, q3net, wormscrash, stockapps, kstall, savagehang, deskprops, wallcache,
  stwin32, demoshield, isomount, stfiles, q3fps, usspell) più le correzioni del lead (motore 2D, titoli stretti della
  cornice arcade senza puntini a metà parola, righe di AutoPlay compattate, notifiche, testi "CiukiOS").
- Ogni lane ha avuto una revisione Codex in sola lettura: 3 accettate con ritocchi, 11 bloccate con difetti veri (per
  esempio: la chiusura dei file cambiata per la rete di Quake III rompeva i programmi esistenti, ora c'è un'operazione
  SOCKOPT separata e CLOSE resta com'era; i figli nativi di CreateProcess non avevano il canale del desktop; REGEDIT
  importava nel registro sbagliato; un processo padre che usciva chiudeva la console del figlio).
- Lane di correzione `u13*` con secondi e terzi giri di revisione per glerror, savage, anim e stockapps; animazioni:
  31 scenari su 31 entro un periodo di aggiornamento sul modello di costo della macchina di prova, recupero da un
  guasto della GPU entro un periodo.
- Driver Savage (u13savage): una chiusura non transitoria è definitiva; dopo un blocco il recupero del 2D riqualifica
  un servizio 3D nuovo senza cambio di modo; attese d'ombra DDX, scritture BCI a blocchi e letture VRAM in chiusura
  condividono il budget di attesa del proprietario; registrazione facoltativa di un flusso di comandi di Quake III
  (`ciuki-update display3d capture=N`) per misurare i 30 fotogrammi sulla macchina.
- Due lane d'integrazione (u13integ, u13integ2) per i test host dell'albero integrato; perdite di memoria solo nei
  fixture delle animazioni (u13leak).

## Correzioni emerse solo con la build per la macchina

- `desk_receive` a 4740 byte di stack contro il limite di 4096 dell'SDK: i due buffer di percorso sono statici.
- `sched_yield` assente nella libc nativa (chiusura ritentata di Mesa): attesa di 1 ms con `nanosleep`, `Sleep(0)` nel
  runtime PE.
- `wr_load_hive` e `wr_directory_init` con due server del registro sullo stack: ora in memoria allocata.

## Verifiche

- Suite host complete sull'albero finale: i moduli rossi sono identici alla base upd13b o dipendono dall'ambiente
  (moduli eseguibili solo come script, output di build); i quattro che richiedono la build (emoji, logon, giochi DOS,
  guida Wine) passano sul worktree del pacchetto. LeakSanitizer attivo sulle suite delle animazioni dopo la correzione
  dei fixture.
- Build canonica: immagine 7c2be5d5, commit b5170738b; 10 moduli host dipendenti dalla build superati.
- Smoke QEMU 4/4; primi casi superati: acc-accounts, acc-desktop-cd, acc-files-resident, acc-safe-restart-shutdown.
  acc-quake3 non eseguito: richiede la demo di Quake III, esclusa dall'immagine.
- Pacchetto `upd13c.cup` 52 MB, 174 file di cui 76 patch, base 3bd6ad16, destinazione f0bd14ec.
- Impronte di frame dei test (43 in 9 test) aggiornate dopo revisione visiva: titoli lunghi senza strisce, ortografia
  americana.

## Verifica della beta

- Verifica dei mancanti alla beta completa sull'albero di upd13c: 351 righe d'inventario, 332 complete sugli host, 11
  parziali, 8 mancanti, nessuna ancora provata su un'immagine; data di pianificazione di 1.0.0-beta.1 intorno al
  1 febbraio 2027 (18 gennaio – 19 febbraio), al posto della stima di dicembre. Il collo di bottiglia sono le porte
  complete dei driver per ogni famiglia di schede grafiche.

## Ancora aperto

- Installazione di upd13c e autotest completo sulla macchina di prova.
- 30 fotogrammi stabili di Quake III da confermare sulla macchina (cattura del flusso di comandi, confronto con Linux).
- Point and Print (lane u13pp2), consolidamento GPU (round 6 completato), i740 (completata) e NDIS round 34 (parti 1-4
  completate) per il pacchetto successivo.
