# Pacchetti upd12i–upd12n: terminale SSH completo, AGP attivo, disco esteso, Quake III più veloce

- **Data:** 2026-11-20 / 2026-11-21
- **Tipo:** decisione, correzione, integrazione, analisi hardware
- **Versione/commit:** 1.0.0-beta.1, integrazione `wt/beta-img53L` fino a dc66d4e46

## Fatti

1. **Pacchetti sulla macchina di prova:** upd12i (b768d41c), upd12j (dc333585, build 1dd6a41d7), upd12k (cf9ecf44),
   upd12l (d44cde08, build 14e547fde), upd12m (bc230d58, build 22b79d987), upd12n (70a5bc3c, build dc66d4e46).
2. **Difetti trovati sulla macchina di prova e cause:**
   - Aggiornamento rifiutato con -28 pur con spazio libero: dopo la riparazione di ScanDisk all'avvio il volume restava
     senza censimento dei cluster liberi e `fat_free_estimate()` dava 0. Ora il censimento segna lo stato noto, la
     stima non vale mai 0 e ScanDisk scrive in FSInfo il conteggio esatto.
   - Panico del kernel (vettore 14 in `identity_change`, task storage-writer): uno slot delle descrizioni VFS era
     visibile in uso senza nodo. Gli slot cambiano stato sotto un solo lock, i percorsi esterni al lock dello spazio
     dei nomi lo prendono, l'apertura pubblica l'handle solo a operazione completa.
   - Quake III restava vivo dopo la chiusura: il self-test usava il vecchio percorso di Termina operazione e il
     revoke del lease falliva con -16 mentre il gioco disegnava. Il self-test chiude con Alt+F4 e, se compare il
     dialogo "non risponde", preme Termina operazione; la presa dello schermo attende fino a 500 ms il job 3D in corso.
   - "No more processes" sulle sessioni SSH era EAGAIN della cattura dello schermo, non la tabella dei processi
     piena; una sessione che non può partire ora restituisce al client il motivo e lo stato 127.
   - Una richiesta di self-test ripartiva dopo ogni riavvio entro 600 s perché il desktop ricordava l'ultima
     richiesta solo in memoria; ora è registrata su disco prima di partire, gira una sola volta e una alla volta.
   - Percorso di Worms nel self-test, falso `desktop_not_restored` per un contatore che andava sotto zero e dialogo
     "non risponde" rimasto aperto dopo l'uscita del programma: corretti.
3. **Terminale e SSH:** la sessione SSH esegue il prompt dei comandi nativo (`/WINDOWS/COMMAND/cmd`) invece della
   shell di servizio, con tutti i comandi di compatibilità degli script. Nuovi comandi sugli stessi fornitori della
   GUI: TASKLIST/TASKKILL, SYSTEMINFO, NET USER/LOCALGROUP/SHARE/CONFIG, SC, SCHTASKS, PROGRAMS, XCOPY, CLEANMGR,
   PRINTERS, STARTUP, DISPLAY3D, BOOTCFG, POWERCFG, SHUTDOWN con le opzioni di Windows, LOGOFF, DISKPART, CHKDSK,
   DEFRAG, FSUTIL, DIR /S, RD /S, DELTREE, completamento con Tab e formato di DIR come in Windows. Il kernel crea una
   sessione di accesso remota per ogni connessione (operazioni 19–21, servizio 7); quando l'amministratore remoto è
   l'utente della console, START e le impostazioni passano dal desktop della console. Una revisione indipendente ha
   trovato sette punti (sessioni in chiusura che bloccavano i nuovi accessi, diritti nel periodo di grazia, rifiuti
   non segnalati, ponte servito a console bloccata, avvio di collegamenti e programmi dal ponte, membri contati solo
   al poll, identità di rete mai rilasciate): tutti corretti. Stand-by e ibernazione da SSH passano dal percorso
   energetico di sistema in ogni stato della console. Il servizio del registro tiene caricati i profili di tutti gli
   utenti che servono. scp copia cartelle intere per gli amministratori.
4. **Disco:** sulla macchina di prova C: (FAT32, 10023 MB) è stata estesa con DISKPART a 59 GB; il ridimensionamento
   al riavvio è durato circa 80 s con giornale, 2192 record e sei prove OWNER ricollocate; CHKDSK pulito. L'audit a
   questa dimensione ha trovato un difetto: il giornale prendeva i cluster liberi dall'inizio del volume e un volume
   con molti buchi rifiutava l'estensione; ora usa i tratti liberi più lunghi. Riduzione FAT32 vietata sotto 65.525
   cluster (sotto quel valore la specifica la classifica FAT16); il loader ripete il giornale a blocchi di 62 settori
   con INT 13h AH=42h/43h. Ogni build ha un proprio numero di serie del volume e una propria firma del disco MBR.
5. **Grafica Savage:** il DMA dei comandi e dei vertici resta spento come in X.Org (commit 4629f97, savage_driver.c
   1597–1602) e in Mesa (savage_xmesa.c 506–507) sulle SuperSavage; si usa il DMA simulato del DRM Linux. Il controllo
   di flusso del BCI segue Linux. Per l'AGP mancava il bus master sul ponte PCI-AGP (pci_enable_device): aggiunto, con
   blocco delle letture AGP finché le pagine non sono pronte e ritorno automatico ad agp=0 se un avvio con AGP non si
   completa. Con agp=1 sulla macchina di prova: nessun blocco, apertura 256 MB, modo 1x come il default AGPMode di X.Org.
6. **Prestazioni di Quake III:** il timedemo è passato da 20,0 a 27,1 fps (27,2 con agp=1) con l'assembly x86, MMX,
   3DNow! e SSE di Mesa 7.11.2 scelto a runtime con CPUID, la ricerca dei segmenti dell'heap in tempo logaritmico e
   copie di memoria a parole. In partita il limite è la CPU (gioco ~524 ms/s, worker del display ~293 ms/s). Integrati
   dopo la misura: l'heap di ntdll di Wine 10.0 portato per intero, il controllo Savage eseguito nel thread del
   chiamante con una sola copia (tipo DRM CONTROL_REF, 10) e nuovi record `[3d] submit` e `[3d] prof64`.
7. **Interfaccia:** transizioni della schermata di accesso, passaggio dall'accesso al desktop a strisce in 216 ms,
   animazioni delle finestre che scalano e dissolvono l'immagine della finestra stessa (percorso CPU: la Savage non ha
   stretch blit 2D, savage_bci.h 52–61). Le pause di circa 1 s all'avvio della sessione erano il backup giornaliero di
   Registry Checker sul thread del desktop, ora su un worker.
8. **Self-test dei giochi su upd12n:** Quake III menu 23 fps e timedemo 26,8 fps, Half-Life fino al menu, Worms
   Armageddon: tutti PASS; Worms non si chiude con Alt+F4 e richiede Termina operazione. `core.logon_motion` resta
   FAIL (due fotogrammi, uno da 111 ms).

## Decisioni

- **Proprietario, 21/11:** tutto deve essere possibile dal terminale SSH, con parità completa rispetto alla GUI.
- **Proprietario, 21/11:** la macchina di prova è un computer di test; le operazioni rischiose (partizioni,
  ridimensionamenti, cambi di driver) si eseguono direttamente, senza copie di sicurezza o prove preliminari come
  condizione.
- **Proprietario, 21/11:** upd12n consegnato con il lavoro già integrato; il resto va in upd12o.
- Nome della sessione dei processi fuori da ogni accesso: `Services`, come la sessione 0 di Windows da Vista.
- L'attivazione dell'ibernazione è un'impostazione del computer modificabile solo dagli amministratori; `/F` su
  SHUTDOWN /H e stand-by salta la richiesta ai programmi.
- La chiusura automatica del prompt AutoPlay al cambio di focus è stata tolta: non è comportamento di Windows.
- Il numero di serie di un volume già installato non cambia al primo avvio, come Windows con i dischi clonati.

## Verifica

Macchina di prova: misure e self-test riportati sopra, su upd12m e upd12n. QEMU: boot smoke 4/4 su ogni build
consegnata. Host: suite mirate verdi a ogni integrazione; la corsa completa delle suite sull'albero integrato ha
lasciato moduli rossi, in parte per l'ambiente e il carico, in parte reali (replay GPU senza gli helper glwindow,
golden di rendering, gruppi FAT in sola lettura), in correzione. Non provati sull'hardware: il terzo giro delle
animazioni, il controllo Savage nel thread del chiamante, la ripresa da stand-by richiesta via SSH.

## Riferimenti

`docs/design/ssh-admin.md`, `docs/validation/fx-sshcmd.md`, `docs/validation/fx-sshdisk.md`,
`docs/validation/fx-savageagp.md`, `docs/validation/fx-q3cpu.md`, `docs/validation/fx-q3stab.md`,
`docs/validation/fx-animfluid.md`, `docs/validation/fx-diskresize.md` (emendamenti 2 e 3),
`docs/validation/fx-sshchk.md`, `docs/design/window-animations.md`.
