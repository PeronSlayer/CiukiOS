# Pacchetti upd13x–upd14c, prima ISO della beta il 25 dicembre, sito ciukios.com

- **Data:** 2026-12-11 – 2026-12-14
- **Tipo:** correzione, integrazione, analisi, decisione
- **Versione/commit:** 1.0.0-beta.1
  - Integrazione: `wt/beta-img53L`, ultimo commit 5a64a638f (immagine cd1f6460, ISO Setup e6d5f50f).
- **Stato:** upd14b installato sulla macchina di prova (boot 176); upd14c pronto, non installato.
- **Completa:** [2026-12-10-02](2026-12-10-02-upd13v-cambi-di-modo-finestre-win32-savage-bios.md)

## Pacchetti

| Pacchetto | Immagine | Base → destinazione | Contenuto | Installazione |
| --- | --- | --- | --- | --- |
| upd13x | 7423b5c5 | 695d6e7a → a75038a8 | fx-hlmenu5 round 1-2 (ingresso al menu dopo una partita, pagine e filmati disegnati al loro posto), fx-modeseam round 2, SafeDisc round 12-13 (traccia limitata dei processi Secdrv), correzioni di fx-integ13v | 11 dicembre 10:27, boot 167 |
| upd13y | 17bdd4ad | a75038a8 → f1659e95 | SafeDisc round 14-16 (porta di debug come Windows XP) | 11 dicembre 21:32, solo GTA III su richiesta del proprietario |
| upd13z | 269d9d02 | f1659e95 → 524d2616 | fx-hlmenu6 round 1-10 (clic al menu dopo la partita, pagina pubblicata solo completa), SafeDisc round 17 (contesto dell'eccezione di `int 1` come XP) | 12 dicembre 10:16, boot 171 |
| upd14a | b4fae39a | 524d2616 → 819b5367 | fx-hlmenu6m (misura per pagina e profilo del disegno), SafeDisc round 18-21 (richieste del lettore CD come XP) | 13 dicembre, boot 174 |
| upd14b | 9c454885 | 819b5367 → d710c657 | fx-hlmenu7 (bitmap a 16 bit senza conversione per pixel, copia delle sole zone cambiate), SafeDisc round 22-23 (insieme delle IOCTL CD/DVD di XP, registro di ogni richiesta) | 13 dicembre 20:48, boot 176 |
| upd14c | cd1f6460 | d710c657 → 04f88dc6 | fx-hlmenu8 round 1-2, SafeDisc round 27-28, fx-setupcd round 1-3, componente radeon-firmware nei mappatori del Setup, fx-setupshow round 1-2, record Wine/DirectX 8.1 | pronto, in attesa del via |

Ogni pacchetto è passato da smoke 4/4 e primi casi 5/5 sulla propria immagine. Su upd14c anche la prova reale del Setup CD (`setup-cd-real`) passa: `[display] legacy-first-present ... result=0` e `[setup] first-frame elapsed_ms=2182 result=0`.

## Prove sulla macchina di prova

- **Half-Life (menu).**
  - Boot 167: dopo il ritorno al menu i clic andavano alla finestra di gioco minimizzata (`route=minimized`).
  - Boot 171: pagine del menu in ritardo fino a 2,5 s.
  - Boot 174: circa l'80 % del tempo di una pagina era in una conversione GDI da 16 a 32 bit pixel per pixel.
  - Boot 176: una pagina si disegna in 20–100 ms, ma il thread del menu passa la maggior parte del tempo in attesa mentre l'animazione del logo e il lettore dei filmati consumano CPU in conversioni. La finestra del gioco resta visibile sul desktop per 1,1 s prima del cambio di modo. È l'oggetto di fx-hlmenu8.
- **Grand Theft Auto III (SafeDisc 2.51.021, disco originale).**
  - Boot 167: messaggio "debugger rilevato"; `NtQueryInformationProcess` classe 7 rispondeva "non supportata".
  - Boot 169: uscita con 0xFEEDFACE dopo circa 6 s, 59 comandi 0x3F a Secdrv.
  - Boot 171: richiesta IOCTL al lettore CD non gestita.
  - Boot 174: logo Rockstar North, poi uscita.
  - Boot 176: resta senza risposta `IOCTL_SCSI_GET_INQUIRY_DATA` (0x0004100c); una lettura di 64 KiB da D: resta ferma 2,7 s prima che SafeDisc chiuda. Coperti in upd14c da SafeDisc round 27-28.

## Decisioni del proprietario

- 11 dicembre: un solo pacchetto con Half-Life completo dopo le revisioni dei round 4 e 5; poi, alle 20:42, pacchetto con il solo GTA III (upd13y).
- 13 dicembre: nessun pacchetto con GTA III incompleto (pkgB44 fermato).
- 14 dicembre 11:36: la prima ISO della beta esce il **25 dicembre 2026**, con quello che c'è e quello che si completa in questi giorni. La priorità è il supporto dell'hardware generico. Questa data sostituisce la stima del 1° febbraio 2027 dell'audit del 2 dicembre; il 3D completo per ogni famiglia grafica non è più un requisito della ISO.
- 14 dicembre: il sito ciukios.com è pubblicato dal proprietario sul suo server Plesk. I testi del sito, del CHANGELOG e dei documenti seguono la skill `no-ai-slop` (petergyang/no-ai-slop, licenza MIT); il sito collega il repository GitHub.

## Sito ciukios.com

- Sorgenti in `~/Desktop/CiukiDEV/ciukios-web`, fuori dal repository. Due edizioni (moderna HTML5 e classica HTML 4.01 per i browser d'epoca), italiano e inglese, 16 pagine generate da `tools/build.py`.
- `site/.htaccess` replica su Apache 2.4 la politica di smistamento di `server/routing.py`: browser d'epoca sull'edizione classica in HTTP, browser moderni su HTTPS. Provato su Apache 2.4.72 in locale con 23 richieste.
- Le schermate vengono dall'immagine cd1f6460 su QEMU (`qemu-desktop-2002`), sette slot compreso il Setup.
- Il server manda ancora un 301 da HTTP a HTTPS a tutti i browser (impostazione di Plesk), quindi i browser d'epoca non raggiungono ancora l'edizione classica.

## Corsie dei driver grafici

Il 14 dicembre sono riprese le corsie fermate il 3 dicembre dal limite di Codex: radeonops, nvops e intelops hanno unito `wt/beta-img53L` (599 commit). intelops ha risolto i conflitti (1fcc19445); restano i punti i810 DRI1, UXA e OpRegion della sua direttiva, in pausa per la priorità della ISO. tdfxops e chromeops sono committate e in coda.

## Riferimenti

- `CHANGELOG.md` su `wt/beta-img53L`, sezione "Beta line, changes from 2026-11-28 to 2026-12-14".
- Audit per la ISO del 25 dicembre: `build/lead-scratch/iso1225-audit.md` (in corso).
