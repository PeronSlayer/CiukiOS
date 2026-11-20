# Metodo per aree, pacchetti upd12a–upd12f e integrazione di upd12h

- **Data:** 2026-11-19 / 2026-11-20
- **Tipo:** decisione, correzione, integrazione, analisi hardware

## Fatti

1. **Pacchetti sulla macchina di prova:** upd12a (6bb6c059), upd12b (5aa45cc4), upd12c (5d2ebc6c), upd12d (a92b2aa0), upd12e (da2b6d17), upd12f (950da066, build 9d1552db1).
2. **Difetti riportati sulla macchina di prova e cause trovate:**
   - Quake III: il percorso del mouse dei giochi non si armava (INPUT_LEASE_ROUTE assente dal dispatch devctl, poi rifiuto EBUSY per i lease nativi); opengl32 usava una struttura di lease da 7 parole dove USER ne scrive 8; il worker 3D Savage interrogava FIFO e fence in attesa attiva; dopo un cambio di risoluzione il dispositivo Mesa restava legato al lease revocato. Su upd12f il cambio di risoluzione funziona e il gioco è limitato dalla GPU.
   - Stand-by: con AH=53h il carry dell'APM indica successo; la ripresa USB segue Linux 6.12 (reset e nuova enumerazione); il PIRQ UHCI resta attivo. Su upd12e la ripresa funziona.
   - Installazione applicazioni leggeva l'intero registro Uninstall per ogni cartella; ora una lettura per scansione. Programmi predefiniti è un'applet vera.
   - I pacchetti di aggiornamento non installavano mai /System/AreaTest, /System/Win16, HH.EXE, WINHLP32.EXE, WSCRIPT.EXE, TWAIN_32.DLL, DOS4GW.EXE e le licenze (fuori da SFC_INCLUDE/INCLUDE); aggiunti.
   - L'autotest per aree non riceveva la richiesta: il desktop passava un solo argomento, scartato per i programmi senza file o pagina; ora la richiesta viaggia su argv completo.
   - Avvio delle sessioni DOS (80 s Warcraft II, 7,6 s Duke Nukem 3D): la selezione dell'archivio dei salvataggi confrontava ogni file della base a ogni avvio; ora legge al massimo 256 KiB. INT 21h/1Ah/33h di un client DPMI con gestore proprio vanno direttamente al gestore come in Windows 98.
   - Installer di Worms (VB5) e di GTA III (InstallShield 6): crash c000000d a ntdll+0x1c00a; il kernel rifiutava il contesto di ripresa delle eccezioni quando i campi Dr0–Dr7 non usati contenevano byte di stack. Ora si applicano solo le parti indicate dai flag, come NtContinue e Wine 10.0.
   - Stub InstallShield 3 a 16 bit di Worms: rientro del gestore della finestra del logo dentro DefWindowProc per ogni evento del mouse; i pacchetti del mouse sono convertiti al ritiro dei messaggi e il ponte USER Win16 conta l'annidamento per livello di callback.
   - Worms a schermo nero: LoadImage ignorava LR_CREATEDIBSECTION (DXMfc.dll scartava le stelle e wa.exe divideva per zero); il client rifiutava i lease a 8 bpp; un processo in crash teneva il lease. Corretti; modalità Savage 8 bpp nativa con ritorno al VBE.
   - Half-Life: errore MCI 296 dal decodificatore Cinepak che rifiutava i fotogrammi con riempimento (ora iccvid di Wine 10.0 con patch di robustezza); pulsanti del launcher invisibili perché RedrawWindow dipingeva i figli prima del genitore senza WS_CLIPCHILDREN e la regione da aggiornare traboccava (ora come Wine 10.0); gdi32 usa il motore dibdrv di Wine 10.0.
   - Spegnimento bloccato su "Saving your settings" (intermittente): il PID 1 poteva girare senza cedere la CPU mentre il passaggio della console lo risvegliava.
   - Slider della luminosità assente: l'indirizzo NVRAM ThinkPad era contato male (6Ch); la luminosità si imposta con la sequenza \CMOS del DSDT del T23 (mailbox NVS e SMI F5h), abilitata solo dopo la prova di rilettura all'avvio.
3. **Integrazione in `wt/beta-img53L`** (stanotte): aree shell, icone e cache delle icone, menu contestuale del menu Start, Files (quattro giri), browser (quattro giri), animazioni delle finestre e trascinamento con sovrapposizione dei blit Savage, Win32 core (giri 2–4), rete (giri 2–4), accessori, sessione e alimentazione (giri 2–3 con emendamento del contratto di sicurezza e due revisioni indipendenti), Win16, giochi DirectDraw a 8 bpp, port Mesa completi Radeon, Mach64, 3dfx e nouveau (identificativi di famiglia 6–10), DDX X.Org per Mach64 e 3dfx, sezioni del presenter per ogni operazione DRM delle famiglie DRI1 (l'apertura su Rage 128, Radeon e Mach64 andava in panico per un'uscita dal presenter senza possederlo).
4. **Lavoro mai integrato** trovato nei worktree e recuperato: wormsinst, instwin16, instwin16b, instengines (giro 1, in parte superato), hlacc, browser (round 5 JS e charset, patch rinumerate 0064–0065), instengines2 (giro 3).
5. **Suite host sull'albero integrato:** suite kernel, Win32, rete, accessori, famiglie Mesa e i cinque test di rendering Savage lunghi superati; classificazione native-layout senza voci da classificare.

## Decisioni

- **Proprietario, 19/11:** lavoro per area dell'inventario (audit e correzione completa di ogni area con dati reali), niente correzioni per singolo sintomo; verifica sulla macchina di prova con l'autotest per aree prima di ogni consegna.
- **Proprietario, 20/11:** upd12h è il pacchetto definitivo di questo giro e si consegna quando tutte le lane in corso sono risolte, senza limite di tempo.
- **Proprietario, 20/11:** per NVIDIA si portano ora, senza modifiche, tutte le unità di nouveau (Linux 3.3, con TTM) usate dal 3D e si escludono modesetting, esecuzione del BIOS video e gestione energetica (eccezione esplicita alla regola 3 dei driver); il modulo completo resta nel piano per quando sarà disponibile una scheda NVIDIA reale.
- **Proprietario, 19/11:** i file di sessione HyperTerminal `.ht` non sono supportati; il programma lo dice con un messaggio.
- Il lease di un gioco in crash viene rilasciato subito e l'errore compare sul desktop (deviazione da Windows 98 richiesta dal proprietario).
- Una sessione chiusa a forza resta CLOSING finché il fence dello schermo e il contenimento delle VM DOS non sono completi; gli avanzi sono contati e oltre i limiti l'accesso chiede il riavvio.

## Da verificare sull'hardware

Autotest per aree completo su upd12h; Half-Life con il CD (motore OpenGL hardware dopo Nuovo gioco); installer e gioco di Worms; avvio e video di Warcraft II; trascinamento e animazioni; NetSurf su Wikipedia; slider della luminosità; spegnimento ripetuto; Armada E500 (Mach64 2D e 3D).
