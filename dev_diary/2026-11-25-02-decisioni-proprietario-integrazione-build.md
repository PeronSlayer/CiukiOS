# Decisioni del proprietario sulla beta, integrazione del 25 novembre e prima build canonica con i nuovi driver

- **Data:** 2026-11-25
- **Tipo:** decisione, integrazione, correzione
- **Versione/commit:** 1.0.0-beta.1; ramo `wt/beta-img53L`; build canonica 9372c8d2f (immagine cf258810fc21467c)
- **Stato:** in corso
- **Completa:** [2026-11-25-01](2026-11-25-01-beta-tester-hardware-3d-tutte-le-schede.md)

## Decisioni

- **Proprietario, regola di metodo (14:32):** nessuna decisione che disattivi, limiti, rinvii una funzione, si
  discosti da upstream o da Windows 98 o cambi l'architettura viene presa senza il suo permesso. Le prove dei tester
  servono alla diagnosi, non accendono né spengono funzioni. Le decisioni prese in sua assenza di questo tipo sono
  state riviste con lui.
- **Proprietario, revisione delle decisioni del lead (14:35):**
  - Radeon R300/R4xx: tutta la memoria video, presentazione col blit della GPU come Mesa, flussi di comandi in
    pipeline come Linux; AGP acceso di default (agpmode=0, diverso dal -1 di Linux 6.1) con ritorno al GART PCI
    se l'AGP fallisce.
  - Nessuna soglia di memoria: il renderer software softpipe è sempre disponibile; i915 usa tutta l'apertura GTT.
  - "Raccogli log": meno filtro. Restano nomi di programmi, moduli e collegamenti; si tolgono nomi degli account,
    percorsi personali, indirizzi e testo libero. La copia non filtrata del Ripristino resta tolta.
- **Correzione del proprietario (14:31):** sui Savage le animazioni del desktop usano il 3D hardware quando il
  controllo funzionale passa, e lo "shadow status" segue l'impostazione di upstream; su NV30/NV40 il numero di
  sampler e le mip chain parziali seguono upstream. Nessuna funzione aspetta la conferma di un tester.
- **Proprietario, moduli del kernel:** i driver delle famiglie diventano moduli caricati per l'hardware presente,
  con scaricamento come i VxD dinamici di Windows 98. La Modalità provvisoria vale al riavvio, con un passaggio di
  classe a runtime. Un cambio da Gestione periferiche si applica subito, un aggiornamento al riavvio; un dispositivo
  in uso chiede il riavvio. Il record di tentativo per audio e rete è quello leggero nei settori riservati. Il modulo
  video si carica sempre quando il driver è nominato.
- **Proprietario, CD di Setup:** la demo di Quake III esce da immagine e CD, i sorgenti GPL sono compressi meglio, la
  SoundFont General MIDI completa viaggia come SF3 (campioni Ogg Vorbis).
- **Proprietario, altre:** patch elencata nel driver Mesa i915 per ricaricare il programma di frammento; il 3D NVIDIA
  si accende solo quando il driver X.Org nouveau dà anche il 2D accelerato; segnalazioni dei tester tramite un modulo
  su ciukios.com; per le famiglie senza driver 3D upstream completo (ViRGE/Trio3D, Riva 128, i740, SiS 315/330,
  Trident Blade) si recuperano e si portano i sorgenti storici; accelerazione del puntatore come Windows 98;
  Voodoo Graphics e Voodoo2 supportati completamente, senza SLI.
- **Lead, conseguenza tecnica:** le domande dei lane che upstream o Windows 98 risolvono senza ambiguità seguono quel
  comportamento (per esempio l'accesso alle texture tiled di i915 tramite le fence come Linux, il collegamento del
  modulo nouveau una volta per scheda come Linux, il modulo Cirrus costruito dal driver X.Org come dice il contratto).

## Fatti

1. **Uniti nel ramo di integrazione:** strato DRM condiviso (giri 5-6: un'unica piattaforma kernel con SVGA, hook
   firmware, IRQ sul nucleo DRI1, dimensionamento delle BAR come Linux, PAT); R300/R4xx giri 5-8; VMware SVGA3D
   giro 4; i915 gen2/gen3 fino al giro 9; NV30/NV40 fino al giro 10 (3D spento finché non arriva il driver X.Org);
   Savage per tutta la famiglia; DRI1 Voodoo/Rage 128/Radeon/MGA/Mach64/i810 giri 5-6; i porting audio completi
   (EMU10K1/Audigy, Trident/ES1371, ES1938/Aureal Vortex/SB16 PnP, instradamento AC'97); i driver di rete come unità
   Linux originali; caricamento a pagine degli eseguibili PE grandi; prima fase dei moduli del kernel con Cirrus;
   CD sotto il limite del CD-R; correzioni del collaudo (disinstallazione, self-test, download, DOS extender,
   installatori).
2. **Build canonica:** sei interruzioni corrette (catalogo italiano, cartella degli header del kernel nelle ricette
   audio, `strcmp` nel libc del kernel per lo strato DRM, margine della mappa d'avvio: buffer statici spostati in
   memoria normale, fine fisica del kernel da 0x00da6000 a 0x00c36000, `useconds_t` nella build PE di Mesa, `alloca`
   nel decoder SF3, SoundFont SF3 generata). Build 9372c8d2f pulita, smoke 4/4.
3. **Disco del computer di sviluppo:** btrfs ha esaurito due volte lo spazio dei metadati (worktree accumulati, circa
   360 GB). Rimossi 127 worktree già uniti con archivio dei rapporti; lo script di merge ora rimuove il worktree di un
   lane appena unito.

## Verifica

- Suite host mirate verdi sull'albero unito (strato DRM, Radeon, Gallium, Mesa, WGL, audio 25 gruppi, testerlogs,
  registro hardware, layout nativo, ABI, riferimento API, cataloghi delle lingue).
- Smoke QEMU 4/4 sull'immagine cf258810; riesecuzione dei casi falliti di acc-t23 e acc-installers in corso.
