/* fx-l10n-gaps: the libc error texts in Italian. Pure table, no I/O: ciuki_strerror()
 * (intl_runtime.h) uses it when the UI language is Italian. Wording follows the Windows 98/XP
 * Italian style (docs/design/localization.md section 7): impersonal, sentence case, accents.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTL_STRERROR_H
#define CIUKI_INTL_STRERROR_H
#include <errno.h>

struct cim_errno_text { int number; const char *text; };
/* Entries whose macro the C library does not define are skipped; the first match wins, so
 * aliases (EWOULDBLOCK == EAGAIN) are harmless. */
static const struct cim_errno_text cim_errno_it[] = {
#ifdef EPERM
    {EPERM, "Operazione non consentita"},
#endif
#ifdef ENOENT
    {ENOENT, "Impossibile trovare il file o la cartella"},
#endif
#ifdef ESRCH
    {ESRCH, "Processo inesistente"},
#endif
#ifdef EINTR
    {EINTR, "Operazione interrotta"},
#endif
#ifdef EIO
    {EIO, "Errore di input/output"},
#endif
#ifdef ENXIO
    {ENXIO, "Dispositivo non configurato"},
#endif
#ifdef E2BIG
    {E2BIG, "Elenco degli argomenti troppo lungo"},
#endif
#ifdef ENOEXEC
    {ENOEXEC, "Formato del file eseguibile non valido"},
#endif
#ifdef EBADF
    {EBADF, "Descrittore di file non valido"},
#endif
#ifdef ECHILD
    {ECHILD, "Nessun processo figlio"},
#endif
#ifdef EAGAIN
    {EAGAIN, "Risorsa temporaneamente non disponibile"},
#endif
#ifdef ENOMEM
    {ENOMEM, "Memoria insufficiente"},
#endif
#ifdef EACCES
    {EACCES, "Accesso negato"},
#endif
#ifdef EFAULT
    {EFAULT, "Indirizzo non valido"},
#endif
#ifdef EBUSY
    {EBUSY, "Risorsa in uso"},
#endif
#ifdef EEXIST
    {EEXIST, "Il file esiste già"},
#endif
#ifdef EXDEV
    {EXDEV, "Impossibile spostare tra unità diverse"},
#endif
#ifdef ENODEV
    {ENODEV, "Dispositivo inesistente"},
#endif
#ifdef ENOTDIR
    {ENOTDIR, "Non è una cartella"},
#endif
#ifdef EISDIR
    {EISDIR, "È una cartella"},
#endif
#ifdef EINVAL
    {EINVAL, "Argomento non valido"},
#endif
#ifdef ENFILE
    {ENFILE, "Troppi file aperti nel sistema"},
#endif
#ifdef EMFILE
    {EMFILE, "Troppi file aperti"},
#endif
#ifdef ENOTTY
    {ENOTTY, "Operazione non appropriata per il dispositivo"},
#endif
#ifdef EFBIG
    {EFBIG, "File troppo grande"},
#endif
#ifdef ENOSPC
    {ENOSPC, "Spazio su disco insufficiente"},
#endif
#ifdef ESPIPE
    {ESPIPE, "Posizionamento non consentito"},
#endif
#ifdef EROFS
    {EROFS, "Il supporto è protetto da scrittura"},
#endif
#ifdef EMLINK
    {EMLINK, "Troppi collegamenti"},
#endif
#ifdef EPIPE
    {EPIPE, "Pipe interrotta"},
#endif
#ifdef EDOM
    {EDOM, "Argomento fuori dal dominio"},
#endif
#ifdef ERANGE
    {ERANGE, "Risultato fuori dall'intervallo"},
#endif
#ifdef EDEADLK
    {EDEADLK, "Deadlock evitato"},
#endif
#ifdef ENAMETOOLONG
    {ENAMETOOLONG, "Nome del file troppo lungo"},
#endif
#ifdef ENOLCK
    {ENOLCK, "Nessun blocco disponibile"},
#endif
#ifdef ENOSYS
    {ENOSYS, "Funzione non implementata"},
#endif
#ifdef ENOTEMPTY
    {ENOTEMPTY, "La cartella non è vuota"},
#endif
#ifdef ELOOP
    {ELOOP, "Troppi livelli di collegamenti simbolici"},
#endif
#ifdef ENOMSG
    {ENOMSG, "Nessun messaggio del tipo richiesto"},
#endif
#ifdef EIDRM
    {EIDRM, "Identificatore rimosso"},
#endif
#ifdef ENOLINK
    {ENOLINK, "Collegamento interrotto"},
#endif
#ifdef EPROTO
    {EPROTO, "Errore di protocollo"},
#endif
#ifdef EBADMSG
    {EBADMSG, "Messaggio non valido"},
#endif
#ifdef EOVERFLOW
    {EOVERFLOW, "Valore troppo grande per il tipo di dati"},
#endif
#ifdef EILSEQ
    {EILSEQ, "Sequenza di byte non valida"},
#endif
#ifdef ENOTSOCK
    {ENOTSOCK, "L'operazione richiede un socket"},
#endif
#ifdef EDESTADDRREQ
    {EDESTADDRREQ, "Indirizzo di destinazione richiesto"},
#endif
#ifdef EMSGSIZE
    {EMSGSIZE, "Messaggio troppo lungo"},
#endif
#ifdef EPROTOTYPE
    {EPROTOTYPE, "Tipo di protocollo errato per il socket"},
#endif
#ifdef ENOPROTOOPT
    {ENOPROTOOPT, "Protocollo non disponibile"},
#endif
#ifdef EPROTONOSUPPORT
    {EPROTONOSUPPORT, "Protocollo non supportato"},
#endif
#ifdef EOPNOTSUPP
    {EOPNOTSUPP, "Operazione non supportata"},
#endif
#ifdef EAFNOSUPPORT
    {EAFNOSUPPORT, "Famiglia di indirizzi non supportata"},
#endif
#ifdef EADDRINUSE
    {EADDRINUSE, "Indirizzo già in uso"},
#endif
#ifdef EADDRNOTAVAIL
    {EADDRNOTAVAIL, "Impossibile assegnare l'indirizzo richiesto"},
#endif
#ifdef ENETDOWN
    {ENETDOWN, "Rete non attiva"},
#endif
#ifdef ENETUNREACH
    {ENETUNREACH, "Rete non raggiungibile"},
#endif
#ifdef ECONNABORTED
    {ECONNABORTED, "Connessione interrotta"},
#endif
#ifdef ECONNRESET
    {ECONNRESET, "Connessione reimpostata dal computer remoto"},
#endif
#ifdef ENOBUFS
    {ENOBUFS, "Spazio nei buffer insufficiente"},
#endif
#ifdef EISCONN
    {EISCONN, "Socket già connesso"},
#endif
#ifdef ENOTCONN
    {ENOTCONN, "Socket non connesso"},
#endif
#ifdef ETIMEDOUT
    {ETIMEDOUT, "Tempo scaduto per l'operazione"},
#endif
#ifdef ECONNREFUSED
    {ECONNREFUSED, "Connessione rifiutata"},
#endif
#ifdef EHOSTUNREACH
    {EHOSTUNREACH, "Computer remoto non raggiungibile"},
#endif
#ifdef EALREADY
    {EALREADY, "Operazione già in corso"},
#endif
#ifdef EINPROGRESS
    {EINPROGRESS, "Operazione in corso"},
#endif
#ifdef ESTALE
    {ESTALE, "Riferimento al file non più valido"},
#endif
#ifdef EDQUOT
    {EDQUOT, "Quota del disco superata"},
#endif
#ifdef ECANCELED
    {ECANCELED, "Operazione annullata"},
#endif
#ifdef EOWNERDEAD
    {EOWNERDEAD, "Il proprietario è terminato"},
#endif
};
/* The Italian text of an errno value, or NULL when the table has none. */
static inline const char *cim_errno_text_it(int number)
{
    if (number <= 0) return NULL;
    for (unsigned i = 0; i < sizeof(cim_errno_it) / sizeof(*cim_errno_it); i++)
        if (cim_errno_it[i].number == number) return cim_errno_it[i].text;
    return NULL;
}
/* fx-q3stab: English texts where the C library's wording names the wrong
 * cause. newlib's EAGAIN text is the historical fork() "No more processes";
 * POSIX <errno.h> defines EAGAIN as "Resource unavailable, try again" (a busy
 * display, a full queue), and "No more processes" sent two investigations
 * after a process table that was not full (fx-desk-threads, trial d44cde08's
 * screenshot "capture: No more processes"). The Italian text above already
 * says "Risorsa temporaneamente non disponibile". */
static inline const char *cim_errno_text_en(int number)
{
#ifdef EAGAIN
    if (number == EAGAIN) return "Resource temporarily unavailable";
#endif
    (void)number;
    return NULL;
}
#endif
