/* SPDX-License-Identifier: MIT
 * Internet message format for Mail and News (NW-9): RFC 5322 headers,
 * RFC 2045/2046 MIME bodies and multiparts, RFC 2047 encoded words, base64
 * and quoted-printable, and composition of messages and news articles with
 * attachments. Everything works on bounded in-memory buffers. */
#ifndef CIUKI_MAIL_MIME_H
#define CIUKI_MAIL_MIME_H
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#define MIME_PARTS 32          /* leaf parts kept per message */
#define MIME_DEPTH 6           /* nested multiparts */
#define MIME_MESSAGE_MAX (16u * 1024u * 1024u)
#define MIME_LOCATION_MAX 512   /* fx-mail round 3: a longer Content-Location is not used */
#define MIME_THISMESSAGE "thismessage:/"   /* RFC 2557 section 5 (e): the base when no absolute one applies */
struct mime_part {
    char type[64];             /* lower-case "text/plain"; "text/plain" when absent */
    char charset[32], encoding[32], name[128];   /* name: attachment file name, decoded to UTF-8 */
    int attachment;            /* Content-Disposition: attachment, or a named non-text part */
    char cid[128];             /* fx-mail round 2: Content-ID without <> (RFC 2045 7, RFC 2392), "" when absent */
    int related;               /* a part of a multipart/related (RFC 2387): an inline resource of the HTML body */
    /* fx-mail round 3, RFC 2557 sections 4, 5 and 8: the part's Content-Location
     * resolved to an absolute URI (RFC 3986 section 5.2) against the base of its
     * enclosing entities (the nearest absolute Content-Location, else
     * "thismessage:/"); "" when the part has none. inherited: location holds
     * that enclosing base instead (an HTML root without its own location uses
     * it as its document URL; such a part is never matched by location). */
    char location[MIME_LOCATION_MAX]; int inherited;
    size_t body, length;       /* raw (still encoded) body inside the message buffer */
};
/* Offset of the body (after the blank line); len when there is none. */
size_t mime_body_offset(const char *message, size_t len);
/* Header value, unfolded and RFC 2047-decoded to UTF-8; -ENOENT when absent,
 * -E2BIG when it does not fit (truncated, still terminated). */
int mime_header(const char *message, size_t len, const char *name, char *out, size_t capacity);
/* Raw header value unfolded but not decoded (Message-ID, References). */
int mime_header_raw(const char *message, size_t len, const char *name, char *out, size_t capacity);
/* Leaf parts in document order; returns the count or -errno. */
int mime_parts(const char *message, size_t len, struct mime_part *parts, unsigned capacity);
/* Decoded body of a part (transfer encoding removed; inline text converted
 * to UTF-8 with LF line ends, attachments byte for byte). *out is malloc'd and terminated; the caller frees it. */
int mime_decode(const char *message, const struct mime_part *part, char **out, size_t *length);
/* fx-mail round 2: the HTML body to render (the first text/html part that is
 * not an attachment), or -1. */
int mime_html_part(const struct mime_part *parts, int count);
/* fx-mail round 3: RFC 3986 section 5.2 (strict parser), the target URI of
 * ref against the absolute URI base, fragment kept. 0, -EINVAL (base without
 * a scheme) or -E2BIG. */
int mime_resolve_uri(const char *base, const char *ref, char *out, size_t capacity);
/* 1 when two absolute URIs name the same resource for matching a reference
 * to a part (RFC 2557 section 8.2): equal after RFC 3986 section 6.2.2
 * syntax normalization (scheme and host case, percent-encoding case, decoded
 * unreserved characters), an empty path with an authority being "/" and the
 * fragment ignored (NetSurf requests URIs normalized that way, without the fragment). */
int mime_same_uri(const char *a, const char *b);
/* The text to show: the first text/plain part, else text/html with tags
 * removed, else an empty string. *out is malloc'd. */
int mime_display_text(const char *message, size_t len, char **out);
/* Primitive codecs (exported for the tests and the WAB/LDAP code). */
size_t mime_base64_decode(const char *in, size_t n, unsigned char *out);   /* out >= n*3/4+3 */
size_t mime_qp_decode(const char *in, size_t n, char *out, int header);   /* out >= n */
/* charset.c (fx-mail): n bytes in a MIME charset to NUL-terminated UTF-8
 * through libparserutils; 0, -E2BIG (truncated, terminated) or -ENOMEM. */
int mime_charset_utf8(const char *charset, const char *in, size_t n, char *out, size_t capacity);
int mime_valid_utf8(const char *text, size_t n);   /* RFC 3629 well-formed */
/* RFC 2047 decoding of a header value already unfolded. */
int mime_decode_words(const char *in, char *out, size_t capacity);
/* Mailbox list helpers: "Name <a@b>, c@d" -> "a@b" each, stops at capacity. */
int mime_addresses(const char *list, char addresses[][160], unsigned capacity);
/* The display part of the first mailbox ("Name" or the address). */
void mime_display_name(const char *mailbox, char *out, size_t capacity);

struct mime_attachment { const char *path, *name; };   /* name: the shown file name (UTF-8) */
struct mime_compose {
    const char *from, *to, *cc, *bcc, *subject, *body;   /* body: UTF-8 text with \n or \r\n lines */
    const char *newsgroups, *in_reply_to, *references;
    const struct mime_attachment *attachments; unsigned attachment_count;
    time_t date; const char *host;                         /* Message-ID right side */
    unsigned serial;                                       /* uniqueness for Message-ID and boundary */
    int keep_bcc;                                          /* drafts and Outbox keep Bcc; transmitted copies never */
    int html;                                              /* Rich Text (HTML): multipart/alternative with an HTML copy of body */
};
/* A complete CRLF message, at most MIME_MESSAGE_MAX bytes. *out malloc'd. */
int mime_build(const struct mime_compose *, char **out, size_t *length);
/* Drop the Bcc header from a stored message (in place); returns the new length. */
size_t mime_strip_bcc(char *message, size_t len);
/* "Re: " / "Fw: " subject and a "> " quoted reply body. */
void mime_reply_subject(const char *subject, const char *prefix, char *out, size_t capacity);
int mime_quote(const char *text, const char *author, char **out);
#endif
