# Decisioni e integrazioni del 21–23 dicembre: Intel, 3dfx, VIA UniChrome e Chrome9, lightmap di Half-Life, data della prima ISO pubblica

- **Data:** 2026-12-21 – 2026-12-23
- **Tipo:** decisione, integrazione, correzione
- **Versione/commit:** 1.0.0-beta.1
  - Integrazione: `wt/beta-img53L` da 8a2c892c7 (fx-intelops) a a4446a3dd.
  - Build di controllo: immagine 97ff05de (sorgente 8a5977aeb) e immagine 4b26f849 (sorgente a4446a3dd).
- **Stato:** integrazioni completate; fx-chromerec in revisione. La prima ISO pubblica, 1.0.0-beta.1, esce il
  25 dicembre 2026.
- **Completa:** [2026-12-23-01](2026-12-23-01-pacchetti-upd14d-upd14m-half-life-gta3.md),
  [2026-12-23-02](2026-12-23-02-preparazione-iso-decisioni-14-20-dicembre.md)

## Decisioni del proprietario

- **21 dicembre 10:28: nessuna rotazione dello schermo su VIA.**
  - È il comportamento del driver upstream attuale e di Windows 98.
  - xf86-video-openchrome 0.6.0 ha gli hook shadow della rotazione a NULL, rimossi in b2479a38. Solo la 0.2.904 aveva
    un aggiornamento via CPU con ShadowFB.
- **21 dicembre 14:14:**
  - **Chrome9.** Il 3D di VIA Chrome9 è il driver Gallium Chrome9 scritto per Mesa 26.2.2, riportato sul core
    Gallium 21.3.9 che le altre famiglie già condividono (emendamento della parte 3 di fx-chromeh6). L'alternativa era
    un secondo core Gallium 26.2.2.
  - **Savage.** `agp=1` sulla Savage per la prova di GTA III: scritto in `display3d.cfg` e installato con upd14m.
- **22 dicembre: lightmap di Half-Life caricate in ordine dalla GPU.** Registrato come deviazione in
  `third_party/mesa-7.11.2/CORE-PATCHES.md` e `third_party/linux-savage-drm/PATCHES.md`.
  - Il kernel non aspetta più che il motore abbia finito di leggere una texture prima di riscriverla.
  - La CPU scrive i texel in un anello di appoggio nella memoria della scheda.
  - Il motore 2D della Savage li copia nella texture dentro il flusso dei comandi, dopo i lettori.
  - È lo schema con cui Mesa i915 carica una texture occupata (`intel_tex_subimage.c`, `intelEmitCopyBlit`).
  - Motivazione: Mesa 7.11.2 savage aspetta il motore prima di ogni caricamento sporco (`savagetex.c` 1039-1049).
    Su upd14m questo fermava Half-Life per 170-340 ms al secondo.
- **22 dicembre 10:01:**
  1. le texture di profondità di Chrome9 senza LLVM restano rifiutate, come nella build upstream senza LLVM.
     Upstream le campiona solo tramite llvmpipe; senza LLVM risponde `GL_OUT_OF_MEMORY`;
  2. il controllo del proprietario in `via_mem_free` resta, come aggiunta del modello di sicurezza di CiukiOS. Un
     client libera solo i propri blocchi di memoria video; Linux non ha questo controllo;
  3. approvate due correzioni di correttezza al codice upstream:
     - l'uso dopo il rilascio in `viaSwapOutWork` di `via_tex.c` (Mesa 7.11.2);
     - la patch 0009 del core Gallium, la scansione NIR dei draw anche senza LLVM;
  4. il testo della console di recupero del kernel è localizzato (anche in italiano) e scelto dalla lingua del sistema.
     L'implementazione è nella corsia fx-chromerec, in revisione.
- **23 dicembre:** la prima ISO pubblica della beta, 1.0.0-beta.1, esce il 25 dicembre 2026 con tutto ciò che a quella
  data è integrato.

## Integrazioni

| Data | Commit | Corsia | Contenuto |
| --- | --- | --- | --- |
| 21 dic 21:29 | 8a2c892c7 | fx-intelops | Port completo Intel i810/i830/i915, round 1-11 (dettagli sotto). |
| 22 dic 02:32 | 34d112f91 | fx-hllows | Savage: allocazione della texture, flush dei comandi e caricamento in una sola sezione critica. Con un heap NULL i chiamanti passano al software, come r128, mga e i810. Pager: il nuovo tentativo di riduzione resta armato finché una crescita raggiunge la coda trattenuta. |
| 22 dic 03:15 | 56e38bef2 | fx-tdfxfin | 3dfx Voodoo Banshee/3/4/5 e Voodoo Graphics/Voodoo2 (dettagli sotto). |
| 22 dic 03:41 | f78138554 | fx-gtaload | Costi di avvio di GTA III (dettagli sotto). |
| 22 dic 03:52 | 369c4e897 | fx-gtatexenv | Una coppia texenv legacy rifiutata tiene la texture, disegnata `GL_MODULATE`, sui driver senza `texture_env_combine` (Savage, SiS 300, Rage 128, Intel740). |
| 22 dic 06:14 | 4c75d439b | fx-nvfslife | Test del ciclo di vita a schermo intero di nv2d (dettagli sotto). |
| 22 dic 13:13 | a75be64dd | fx-hllight | Lightmap di Half-Life caricate in ordine dalla GPU (dettagli sotto). |
| 22 dic 22:01 | 402156bc6 | fx-vialand | Port completo di VIA UniChrome/Chrome: fx-chromefin, parti 1-17 (dettagli sotto). |
| 23 dic 04:13 | 97ab31e1f | fx-h6land | 3D di VIA Chrome9 (dettagli sotto). |

### Intel (fx-intelops)

- Proprietario DRM, 2D UXA del DDX X.Org e Gallium i915.
- OpRegion e ACPI da Linux 6.1.100. Retroilluminazione come Linux, con la classe condivisa e lo stesso ordine di
  precedenza tra i metodi.
- i810 DRI1 da un master X vivo, `xf86ValidateModes` di X.Org 1.7.7, gen3 su UXA con DRI 1.7.7 intero.
- Crediti e inventario dei sorgenti del CD: linux-acpi 6.1.100, fontsproto 2.1.0, libXfont 1.4.1, xf86driproto 2.1.0.
  xf86-video-intel è registrato come distribuito in INTEL.CKM (a6fb973b9).

### 3dfx (fx-tdfxfin)

- Mesa tdfx tramite il proprietario DRM.
- Funzioni originali della libreria di inizializzazione di Glide (DAC, PLL e modi; 40 funzioni di init di
  Voodoo1/Voodoo2; 83 di Glide), compilate dalla ricetta del modulo VOODOO.CKM.
- Scritture del programma nella finestra LFB intercettate ed eseguite.
- Multisample come upstream (solo FSAA forzato); la scheda SLI/AA ereditata si restituisce come `hwcRestoreVideo` di
  Glide.
- Alla fusione `voodoo_hw.c` resta solo nella ricetta di VOODOO.CKM; prima era compilato anche in VMM.ELF.

### Avvio di GTA III (fx-gtaload)

- Le letture ottiche non mandano più TEST UNIT READY a ogni controllo. Come `sr_check_events` di Linux v6.12, il
  rilevamento del cambio di disco è separato dai trasferimenti; il controllo periodico resta.
- Vista indicizzata delle directory ISO; cache e lettura anticipata dei cluster FAT32.
- Nel test host su una catena di 10 MiB i comandi dati scendono da 2.560 a 563 e i comandi FAT da 2 a 1.
- Attribuzione della CPU per processo; percorsi delle eccezioni più economici nella fase di SafeDisc.
- Corregge anche una regressione di `isomount` nata con la fusione di fx-ntfsreparse (e6db12e34). Il passo dei
  collegamenti NTFS girava anche sui provider senza reparse.

### Texture di GTA III (fx-gtatexenv)

- `legacy_texenv_mode` della patch Wine 9 traduce il colore in `GL_MODULATE`, e nessun ambiente legacy prende la sola
  alpha della texture. La coppia veniva rifiutata e la texture spenta: lo sprite usciva nel colore diffuso, bianco.
- ValidateDevice continua a segnalare la coppia, che è corretto; il disegno ora tiene la texture. Il record texenv ha
  il campo `applied=`.
- Il sorgente grafico di Wine 9 è stato ricostruito con la patch unita.
- Resta aperto il ritaglio con color key su texture RGB allo stadio 0: richiede un'altra ricostruzione di wined3d.

### Test di nv2d (fx-nvfslife)

- Dopo le fusioni di fx-intelops e fx-nvops due chiamate delle fixture host leggevano `DRIMasterFD` del DRI1, che era
  NULL. Le chiamate del DDX nouveau erano già instradate al master KMS.
- Le fixture usano ora `xddx_kms_master_fd`, con un controllo dei simboli.
- `test_presenter_display` completo: 22 famiglie con uscita 0 in 1643 s.

### Lightmap di Half-Life (fx-hllight)

- L'anello di appoggio è ricavato dalla fine dell'heap texture della scheda di ogni client: un ottavo, al massimo
  512 KiB, più una pagina di guardia.
- La copia entra nel prefisso del successivo buffer di comandi del client, senza un batch proprio, come la blit di
  i915.
- Nel modello host (driver savage di Mesa 7.11.2 con la patch 0021):
  - attese di caricamento da 32 a 0 per fotogramma;
  - 49 batch per fotogramma, quanti con la politica di attesa;
  - sul chip 7, da 21,9 a 27,1 fps sia a 45 sia a 240 µs per copia.
- Misura del budget: con l'anello, l'heap texture che Mesa riceve scende sotto il vecchio budget dell'encoder
  (fx-savage16) a 320x240x16, 512x384x16 e nei tre modi a 32 bpp. Il modo della macchina di prova, 1024x768x16, resta
  sopra di 1.069.056 byte.
- Fuori dall'anello restano sull'attesa dei lettori di prima:
  - le destinazioni AGP;
  - un anello pieno anche dopo un controllo e un flush;
  - un intervallo che la copia non può prendere;
  - le pagine non ancora azzerate;
  - un client senza claim trattenuto;
  - il client del desktop, che non ha anello.
- L'heap AGP non era pieno: i segnaposto di `driAgeTextures` sono contati a parte (`placeholder=`).

### VIA UniChrome/Chrome (fx-vialand, fx-chromefin parti 1-17)

- **Master DRM e XvMC:**
  - master DRM di xf86-video-openchrome 0.6.0 nel modulo UNICHROM.CKM;
  - frontend XvMC originale intero: palette, Blend, stato, PutSurface, contesti con le tabelle di quantizzazione.
- **Recupero e ciclo di vita:**
  - ritiro di XvMC e Mesa quando il motore va in quarantena; percorso di dispositivo perso nel livello comune;
  - riapertura condivisa provata anche su Savage, i810, SiS 315 e i740;
  - controllo del proprietario in `via_mem_free`.
- **Risoluzione dei conflitti:** i 34 conflitti con l'albero di integrazione sono stati risolti con una sola
  implementazione per ogni funzione doppia. La vista DRI1 è quella dell'integrazione, con gli adattamenti di
  fx-chromefin come patch L13-L27 solo per gli schermi prestati (VIA).
- **Difetti latenti trovati dal link dell'intero kernel:**
  - l'esportazione del dato `miBrokenData` (sentinella delle regioni) a UNICHROM.CKM;
  - l'esportazione di `drm_client_desktop`;
  - UNICHROM.CKM legato a `xddx_dri1_resume` della Savage, ora `xddx_dri1_lent_resume`/`lent_pause`.
- **Guardia di link in `scripts/build_kernel.py`:** la build fallisce quando il kernel e il server X definiscono lo
  stesso nome (fuori dai nomi rivisti `strcmp` e `strncmp`). Fallisce anche quando il controllo debole del provider DRM
  non si lega a `xddx/drm.c`, cioè quando un solo oggetto del server, quello di `drm.c`, non lo definisce.
- **Altro:**
  - corretti tre fallimenti preesistenti dei test: sonda di epoca savage2d, regola del modulo DRI1 radeon, rilascio
    differito di libdrm per radeon KMS;
  - crediti di videoproto 2.3.2 (0462bbc03).

### VIA Chrome9 (fx-h6land, fx-chromeh6)

- **Sorgente:** driver Chrome9 HD (PCI 1106:7122) da rxrbln/via-chrome9 f27a5925, scritto per Linux 7.2 e
  Mesa 26.2.2.
- **Port:**
  - Gallium Chrome9 riportato sul core 21.3.9;
  - modulo DRM sul livello linuxdrm;
  - DDX modesetting di X.Org, come upstream.
- **Servizio shmem condiviso:** un solo servizio shmem di linuxdrm per i915, nouveau, TTM e Chrome9, con
  `invalidate_mapping_pages` come in Linux v6.1.100 `mm/truncate.c`.
- **Patch 0009 del core:** porta la scansione NIR dei draw, che upstream fa solo con LLVM, anche nella build senza
  LLVM. Ne beneficia anche i915: gli sprite di punti generano di nuovo le coordinate di texture.
- **Aperto:** un test host con una mappatura VMA attiva per `invalidate_mapping_pages`. Il percorso oggi non si
  raggiunge, perché Chrome9 non scarta mai pagine (purge).

### fx-chromerec

Recupero di VIA dopo un blocco del motore, ritorno al DOS con contesti vivi, testo della console di recupero. È in
revisione; non è nell'albero di integrazione.

## Verifica

- **Prove per corsia:**
  - ogni corsia è passata dalla revisione e dalle prove host delle aree toccate, con LSan, i386 e H1 dove previsti;
  - test chiave rifatti dopo ogni fusione: `test_mesa_savage`, `test_savage_owner`, `test_kmod_build`,
    `test_kmod_exports`, `test_render3d` parti 8-9, `linuxdrm`, `chrome9_port`, `chrome9_e2e`, `test_credits`,
    `test_release_beta`;
  - schema dei registri rigenerato; inventario del layout nativo 0/0.
- **22 dicembre, build canonica di 4c75d439b:**
  - fallita al link di VMM.ELF: `i810_gtt_region` non definito. Il round 7 di fx-intelops aveva tolto
    `i810/driver.c` da ogni build e il round 11 aveva esportato la funzione per INTEL.CKM;
  - correzione 3ceedb987: la funzione si sposta in `i810/gtt_region.c`, nella lista diretta del kernel;
  - build rifatta: immagine 97ff05de, sorgente 8a5977aeb;
  - regola tenuta: ogni fusione che tocca le liste di build del kernel ha una build canonica prima del pacchetto
    successivo.
- **23 dicembre:** build canonica di 97ab31e1f, con fx-hllight, fx-vialand e fx-h6land: superata, immagine 4b26f849
  (sorgente a4446a3dd, dopo l'aggiornamento degli hash di Wine). È una build di controllo, senza suite.

## Riferimenti

- Validazioni sull'albero di integrazione: `docs/validation/fx-hllight.md`, `fx-gtaload.md`, `fx-gtatexenv.md`,
  `fx-hllows.md`, `fx-nvfslife.md`, `fx-chromeh6.md`.
- Design: `docs/design/openchrome-ddx-port.md`, `via-drm-complete.md`, `gpu-platform-complete.md` (emendamento 14),
  `intel-ddx-port.md`, `i810-drm-complete.md`, `tdfx-ddx-port.md`.
- Deviazioni e patch upstream: `third_party/mesa-7.11.2/CORE-PATCHES.md` (fx-hllight, 0018, 0020, 0021),
  `third_party/linux-savage-drm/PATCHES.md`, `third_party/xorg-server-headers/PATCHES.md` (fx-vialand).
- Fonti esterne:
  - Mesa 7.11.2 `savagetex.c`, `intel_tex_subimage.c`, `intel_blit.c`;
  - xf86-video-openchrome 0.6.0;
  - xf86-video-savage 2.3.9 `savage_exa.c`;
  - Linux v6.1.100 `drivers/gpu/drm/via/via_dri1.c` e `mm/truncate.c`;
  - Linux v6.12 `drivers/scsi/sr.c`;
  - rxrbln/via-chrome9 f27a5925.
