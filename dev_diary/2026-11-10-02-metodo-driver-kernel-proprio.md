# Metodo dei driver: kernel proprio, fiducia nell'hardware, sequenze copiate da driver funzionanti

- **Data:** 2026-11-10 11:12
- **Tipo:** decisione, prova hardware

## Fatti

1. **3D sul T23, aggiornamenti SSH del 10 novembre:**
   - Pacchetti 4 e 5: il test minimo, rallentato dalla contesa all'avvio (fino a 633 ms di attesa del turno, 0,56 ms di lavoro del motore), è stato rinviato e ripetuto; il test di base è qualificato (disegno, profondità, copie, protezioni, ripristino).
   - Il controllo di precisione pixel per pixel ha rifiutato la fase 1 in tutti i modi video. Il confronto D24S8 ha rifiutato a 0:0 (atteso 00119586, letto 001158df, differenza 15527).
   - Quake III restava sul percorso software.
2. **Confronto delle basi possibili** (fonti verificate il 2026-11-10):
   - **Linux + Wine:** driver maturi, Wine 11 con WoW64 completo; il 3D del Savage è stato rimosso da Mesa 8.0 (2012) e da Linux 6.3 (2023).
   - **ReactOS 0.4.16** (agosto 2026): carica driver video XP, ma è ancora sperimentale, con NTVDM debole.
   - **Kernel CiukiOS:** il lato Win32 usa già le DLL di Wine; il tempo si perde nei driver scritti da zero, nei controlli più severi di quelli di Windows e Linux e nelle prove solo sul T23.

## Decisioni

1. **Opzione D (decisione del proprietario):** CiukiOS mantiene il proprio kernel e cambia metodo.
2. Per ora valgono due regole, registrate in `AGENTS.md` («Driver method»):
   - **fidarsi dell'hardware come Windows 98 e Linux:** test funzionali e rilevamento dei guasti reali; nessun oracolo pixel per pixel o bit per bit come cancello, solo come diagnostica;
   - **copiare fedelmente le sequenze dei driver funzionanti** (Linux, Mesa, XFree86/X.Org, documentazione del costruttore) invece di ricavarle dalle misure.
3. **Prima applicazione, il Savage:**
   - il controllo di precisione non decide più la prospettiva;
   - una parola D24 entro 2^16 dal riferimento vale come punto di campionamento del chip;
   - una sforatura del test minimo dovuta alla contesa viene rinviata e ripetuta una volta, senza lasciare il marcatore.
   Commit `3c36576cc`, `49b5d935c`, `604012ec5` sul ramo `wt/beta-img34it`.
4. Gli altri driver con un cancello di precisione (Matrox, Radeon, Mach64, SiS) vanno verificati e convertiti con la stessa regola.

## Riferimenti

- Direttive: `docs/directives/fx-t34-3d-r3.md` (sospesa: solo miglioramento facoltativo).
- Fonti del confronto: Phoronix (Linux 6.3, ritiro dei driver classic di Mesa), note di rilascio di Mesa 8.0, annuncio di ReactOS 0.4.16, heise e linuxiac (Wine 11), LWN (i686 in Fedora).
