# img53M e img54, driver grafici completi e aggiornamenti della sera

- **Data:** 2026-11-16
- **Tipo:** prova hardware, integrazione, decisione

## Fatti

1. **img53M** consegnata alle 12:25 e **img54** alle 15:42 (layout nativo 1, `wt/beta-img53L`; hw deece5e6…, std 8c3e0e6b…, identità avviata d5d3cc3b). Entrambe le immagini hardware sono state costruite a 512 MiB invece di 1 GiB: C: si è riempito durante gli aggiornamenti (152 MB liberi).
2. **Difetti segnalati sulla macchina di prova e corretti nel ramo di integrazione:** Duke Nukem 3D in SVGA (blocco con audio in loop, poi "playback failed"), Warcraft II disegnato male, risoluzioni dei giochi DOS limitate, lentezza del prompt DOS in finestra, Half-Life (pulsante Start sopra l'installer, scelta della cartella, modalità video), Quake III lento in partita, cursore che non lampeggia in alcuni campi, sezione Sfondi del Pannello di controllo, menu dell'icona di Telegram che chiudeva il programma, orologio e fuso orario.
3. **Integrazione grafica completa (fx-integgfx):** driver VESA, livello di servizi del server X condiviso (`xddx`, header di xorg-server 1.7.7), ViRGE e driver Savage completo da xf86-video-savage 2.3.9 al posto del codice proprio.
4. **Aggiornamenti via SSH:** upd2 (91 file, kernel incluso) applicato alle 23:29 sull'identità 8d4b5c2d; il desktop è partito con `mode_driver=s3savage`. Correzione degli account (fx-ownertimeout, da1a741cf) integrata per un secondo pacchetto.
5. **Dopo upd2, sulla macchina di prova:** Quake III in finestra e lento (richiesta 640x480 rifiutata `-5` tre volte dal DDX Savage, poi accelerazione in quarantena), Duke Nukem 3D VESA 800x600 lento e con sfarfallio, blocco totale alle 23:45 al ritorno da un gioco DOS VESA a schermo intero, poi accesso rifiutato dopo il riavvio (ScanDisk saltato, C: in sola lettura). Registri copiati dal disco collegato al PC in `legacy/local/physical/crash-2026-11-16-2350/`.
6. **CiukiGram:** nome "CiukiGram Messaging", sottotitolo "Unofficial Telegram Client"; il codice di accesso non arrivava (il server lo invia solo nell'app, `type=app`, senza SMS).

## Decisioni

- **Integrazione completa dei driver grafici** (proprietario): ogni famiglia di schede usa il driver Mesa completo, il modulo DRM Linux e il driver 2D X.Org, eliminando il codice proprio; stessa regola per le altre GPU generiche.
- **Immagini hardware sempre da 1 GiB** (`--image-mib 1024`), come deciso per img42.
- **Correzioni come aggiornamenti SSH** quando non serve un'immagine nuova; un'immagine nuova solo a problemi risolti (proprietario, 23:51).
- **Gestione disco deve modificare le partizioni esistenti** (proprietario, 23:49).
- **Accesso con codice QR** in CiukiGram (proprietario, 23:33).
- **Verifica sull'hardware dei percorsi dei driver** prima di consegnare un pacchetto: i test QEMU non esercitano la scheda Savage.
