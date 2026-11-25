# La beta diventa la versione per i tester: supporto base su tutto l'hardware 1998–2004 e 3D per ogni scheda video

- **Data:** 2026-11-25
- **Tipo:** decisione, analisi, integrazione
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L` (f9f99b42b al momento della voce); immagine di collaudo
  e1452a33 (build c4ceefb9b)
- **Stato:** in corso
- **Sostituisce:** la decisione D1 della voce [2026-11-22-01](2026-11-22-01-audit-beta-decisioni-integrazione.md)

## Decisioni

- **Proprietario (00:30):** la beta 1.0 deve supportare anche hardware diverso dalla macchina di prova. Scelta:
  supporto base (avvio, 2D, audio, rete, dischi, USB) su ogni classe di PC di `docs/design/hardware-baseline.md`
  (desktop 1998–2004 e il secondo portatile qualificato) **e** 3D hardware completo per ogni famiglia di schede
  video, secondo la regola 3 di AGENTS.md (driver Mesa completo + modulo DRM Linux completo + driver 2D X.Org).
  Questo annulla D1 del 22/11 (le famiglie GPU non bloccavano la beta).
- **Proprietario:** la beta è la versione da distribuire ai tester, che la provano sui propri PC e mandano i log.
  Servono quindi raccolta dei log in un solo ZIP con filtro della privacy, un percorso di raccolta anche quando il
  sistema non si avvia (Ripristino del CD di Setup, modalità provvisoria, avvio con registrazione diagnostica) e le
  istruzioni per segnalare un problema. La destinazione delle segnalazioni resta da decidere
  (segnaposto `[REPORT-DESTINATION]`).
- **Lead, versioni di riferimento (dall'audit della matrice hardware, fx-cxhwmatrix):** Mesa 7.11.2 classico dove
  il chip era ancora supportato; Mesa 21.3.9 Gallium per R300/R4xx, NV30/NV40, VMware SVGA3D e i915 gen3; moduli
  Linux 6.1.100 (nouveau 3.3 per NV04–NV2x, un solo proprietario per scheda); driver X.Org nelle release indicate
  dalla matrice, sul framework condiviso xddx (header del server 1.7.7). I chip senza motore 3D (Cirrus GD54xx,
  primi Mach64) non ricevono 3D e lo dichiarano. Le famiglie senza una coppia upstream completa vanno alla ricerca
  delle sorgenti storiche, mai a una programmazione dei registri inventata.
- **Lead, piattaforma GPU comune (fx-gpuplat):** una DLL PE per famiglia; mappature dei buffer lato client;
  la proprietà dei modi segue la release del driver X.Org (intel 2.21.15 e nouveau 1.0.1 KMS: il modulo fornisce i
  modi; ati 6.14.6 e vmware UMS: gli oggetti KMS non vengono mai attivati); softpipe accanto al renderer software
  esistente; un verificatore CiukiOS dove upstream non ne ha (i915 gen2/3, nouveau prima di NV50); W^X per la
  memoria eseguibile; firmware nella cartella di sistema dedicata.
- **Lead, audio (dall'audit fx-audioqual):** i motori che sono sottoinsiemi adattati (EMU10K1/Audigy, Trident
  4DWave, ES1371) si sostituiscono con il porting completo del driver Linux; si aggiungono ES1938, Aureal Vortex e
  l'ISA PnP/AWE delle Sound Blaster 16; nForce MCP04/CK804/MCP51 vengono ammessi come fa upstream (supera il rifiuto
  di f1-107); instradamento AC'97 per ICH6/ICH7/ESB, 440MX e AMD-768/8111 dai datasheet e da Linux.
- **Lead, raccolta log (fx-testerlogs giro 2):** la funzione di copia non filtrata del Ripristino non è più
  raggiungibile dai tester; i nomi nudi dei programmi restano nei rapporti di crash (servono a riconoscere il gioco);
  sulle destinazioni non FAT l'archivio prende il nome libero successivo (`CIUKILnn.ZIP`) invece di sostituire.

## Fatti

1. **Piattaforma GPU comune, giri 1–3 uniti:** core Gallium di Mesa 21.3.9, strato `linuxdrm` (ioctl, file DRM,
   GEM, gestori di memoria e VMA, fence), TTM compilato una volta da Linux 6.1.100, servizio pagine/DMA/I/O, AGP,
   IRQ/vblank, caricatore firmware.
2. **Famiglie in corso, risultati nel modello host:** R300/R4xx primo triangolo disegnato (verificatore CS
   upstream → IB → CP con microcodice); VMware SVGA3D con presentazione via GPU (blit dell'oggetto schermo) e
   xf86-video-vmware 13.4.0 come proprietario 2D; Voodoo4 ammesso, Voodoo5 solo sul chip principale; Banshee e
   Velocity ammessi con Mesa tdfx + Glide3x h5; Rage 128 con CCE asincrono e ciclo dei buffer DMA upstream (due
   difetti upstream contenuti nella glue: primo buffer liberato troppo presto, ring riempito esattamente).
3. **Uniti nella notte:** driver di rete SiS 900, nForce (forcedeth) e RTL8169 da Linux 6.1.100; ATA AMD; driver
   X.Org SiS; controllo swap WGL (lato client); registro hardware leggibile dalle macchine (`config/hardware-support.json`,
   93 famiglie, 657 ID); raccolta log giro 2 (12 punti della revisione chiusi); audit dei motori audio; ricerca sulle
   famiglie GPU senza coppia upstream (`docs/design/gpu-source-archaeology.md`: nessuna nuova coppia completa,
   ViRGE parziale); qualifica PPP/PPTP/DCC (59 testimoni, 0 FAIL) e tempo reale.
4. **Integrazione dei driver X.Org:** otto porting fatti in parallelo (r128 6.12.1, trident 1.4.0, i740 1.3.6,
   cirrus 1.5.3, mga 2.0.1, nv 2.1.17, openchrome 0.6.0, intel 2.21.15) hanno esteso ognuno per conto proprio il
   server xddx condiviso; due hanno importato newlib 4.5.0 in cartelle diverse. Vengono fusi in un unico framework in
   una lane dedicata prima di continuare i sei porting non ancora completi.
5. **Collaudo sull'immagine e1452a33 (profilo qemu-t23):** 51 casi; falliscono raptor, shadowwarrior e sei
   installatori DOS. Causa degli installatori: l'osservatore applicava il ritaglio del desktop anche a una sessione
   DOS a schermo intero, quindi i cambi del prompt nelle righe escluse non venivano visti (corretto, fx-cxdosinst);
   Quake richiede una nuova calibrazione del momento in cui l'estrazione LHA è finita. Quake III e i casi IPX sono
   NOT_RUN in attesa di calibrazione.

## Verifica

- Dopo i merge: riferimento API, oracolo ABI, manifest del self-test (righe NW-11…13 duplicate da un merge,
  consolidate), classi del layout nativo 0/0, suite lwIP, Setup, raccolta log, registro hardware, calibrazione DOS
  (71 test) verdi.

## Riferimenti

- `build/codex/cxhwmatrix-report.md` (matrice), `docs/design/gpu-platform-complete.md`,
  `docs/design/gpu-source-archaeology.md`, `docs/validation/fx-audioqual.md`, `docs/validation/fx-testerlogs.md`,
  `docs/validation/fx-cxdosinst.md`
