# img34: accesso remoto e aggiornamenti verificati in QEMU, spegnimento ordinato, notifiche N1, lingua italiana

- **Data:** 2026-11-09 19:51
- **Tipo:** integrazione, verifica, decisione

## Fatti

1. **img34** unisce img33, le tre corsie fx-ota (log via rete RFC 5424/5426, pacchetti di aggiornamento firmati con ripristino, server SSH Dropbear 2026.94), fx-chunked, fx-census, la correzione del controllo di precisione 3D e le correzioni di integrazione (tabella delle regole di protezione da 32 a 48 voci, cartella `C:\WINDOWS\COMMAND` per i comandi da riga di comando come in Windows 98, creazione delle cartelle FAT senza distinzione di maiuscole).
2. **Prova completa in QEMU (KVM, rete utente, inoltro SSH, raccoglitore dei log sul PC):** ha trovato, uno dopo l'altro, difetti che le suite host non vedevano:
   - la libc copiava al kernel l'intera `struct sigaction`, compreso un campo riservato che i programmi POSIX non scrivono: `sigaction(SIGCHLD)` falliva con EINVAL a seconda del contenuto dello stack e Dropbear terminava a ogni connessione; corretta tutta la classe (select, nanosleep, attese temporizzate, timeout e indirizzi dei socket);
   - il lettore di `trial.cfg` degli aggiornamenti rifiutava la chiave `ssh` dell'altra corsia e scartava tutta la configurazione di prova;
   - le chiavi di prova erano installate per CiukiAdministrator, disattivato su un'immagine nuova: l'account di prova è CiukiUser (uid 1000, amministratore attivo);
   - Dropbear cambiava identità con `seteuid` prima di leggere `authorized_keys`: patch 0003, il servizio legge la propria cartella protetta;
   - `make_update.py` leggeva l'immagine senza l'offset della partizione (FAT32 a LBA 2048); `/Documents/Updates` non esisteva nell'immagine; `scp` di OpenSSH 9 richiede `-O`;
   - netshare riscriveva con fsync l'elenco dei computer ogni 2 s (465 scritture sincrone in 15 minuti di inattività); spooler di stampa e w32srv scrivevano dati invariati; Files leggeva l'elenco dei computer dal percorso e nel formato sbagliati;
   - un riavvio chiesto via SSH veniva rifiutato (`shutdown busy drive=C holder=identity`): la sequenza di spegnimento non terminava alcun processo.
3. **Verificato in QEMU sull'immagine `13837aa6…` (hardware):** log ricevuti sul PC dall'inizio dell'avvio, login SSH con chiave, `ciuki-status`, `ciuki-logs`, cattura dello schermo 1024×768, rifiuto di `scp` verso `/System/VMM.ELF`, pacchetto firmato accettato e messo in attesa (`stage: result=0`).

## Decisioni

1. **Spegnimento (modello ExitWindowsEx di Windows 98/XP):** prima SIGTERM a programmi, servizi e servizio SSH, SIGKILL solo dopo il tempo di grazia; una sola scadenza per richiesta (12 s dalla console, 60 s da remoto); se il salvataggio dei dischi viene rifiutato, il sistema torna operativo (creazione dei processi riaperta, servizi e sessione riavviati); dopo il punto di non ritorno il riavvio avviene comunque o compare lo stato «ora è possibile spegnere»; diritti come Windows XP: Guest mai, utente standard non con altre sessioni aperte; LOGON trasmette la sessione che ha chiesto lo spegnimento.
2. **Notifiche:** progetto N1 approvato dal proprietario (pannello crema, banda blu, icona Tango, azioni), sistema interattivo e completo (direttiva fx-notify); carattere Inter come il resto del desktop.
3. **Lingua italiana (decisione del proprietario, 2026-11-09):** l'interfaccia di tutto il sistema diventa disponibile in italiano completo, oltre all'inglese; la lingua si sceglie in Setup; l'immagine hardware di prova parte in italiano. Sostituisce la regola «UI copy remains English» di AGENTS.md. Il nome del progetto e il motto restano in inglese. Terminologia di riferimento: Windows 98 in italiano.
4. **img34** viene consegnata solo con notifiche e lingua italiana incluse (decisione del proprietario) e dopo la prova completa in QEMU, incluso il ciclo aggiornamento, riavvio e ripristino.

## Riferimenti

- Direttive: `docs/directives/fx-ota.md`, `docs/directives/fx-notify.md`, `docs/directives/fx-l10n.md`.
- Validazione: `docs/validation/fx-ota-*.md`, `fx-reboot-busy.md`, `fx-netshare-io.md`, `fx-netnbhd.md`, `fx-chunked.md` (ramo `wt/beta-img34`).
