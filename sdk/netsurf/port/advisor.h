/* Quarantine HTML until HTTP/META PICS decisions complete. No script,
 * resource fetch or document bytes reach the browser during this parse.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_ADVISOR_H
#define CIUKI_NETSURF_ADVISOR_H
#include "apps/control/content_advisor.h"
#include "apps/control/rating_storage.h"
#include <dom/dom.h>
#include <dom/bindings/hubbub/parser.h>
#include <stdlib.h>
#include <strings.h>
struct ciuki_advisor {
    unsigned enabled,unrated,limits[4];
    struct pics_custom custom[PICS_SERVICES];
    unsigned custom_count;
    uint32_t services_rated;
    struct pics_decisions decisions;
    int html,rating,denied;
    unsigned char *body;
    size_t bytes,capacity;
};
static inline void ciuki_advisor_destroy(struct ciuki_advisor *a)
{ free(a->body);a->body=NULL;a->bytes=a->capacity=0;pics_custom_destroy(a->custom,a->custom_count);a->custom_count=0; }
static inline int ciuki_advisor_label(struct ciuki_advisor *a,const char *label,size_t n,const char *url)
{
    int rating=pics_rating_services_candidates(label,n,url,a->limits,(int64_t)time(NULL),a->custom,a->custom_count,&a->services_rated,&a->decisions);
    if(rating==-2)a->denied=1;
    a->rating=rating;
    return !a->denied;
}
static inline int ciuki_advisor_header(struct ciuki_advisor *a,const char *line,size_t bytes,const char *url)
{
    if(!a->enabled)return 1;
    while(bytes && (line[bytes-1]=='\r' || line[bytes-1]=='\n' || line[bytes-1]==' ' || line[bytes-1]=='\t'))bytes--;
    if(bytes>=13 && !strncasecmp(line,"Content-Type:",13)) {
        line+=13;bytes-=13;while(bytes && (*line==' ' || *line=='\t')) { line++;bytes--; }
        a->html=(bytes>=9 && !strncasecmp(line,"text/html",9) && (bytes==9 || line[9]==';' || line[9]==' ')) ||
            (bytes>=21 && !strncasecmp(line,"application/xhtml+xml",21) && (bytes==21 || line[21]==';' || line[21]==' '));
    } else if(bytes>=11 && !strncasecmp(line,"PICS-Label:",11)) {
        return ciuki_advisor_label(a,line+11,bytes-11,url);
    }
    return 1;
}
static inline int ciuki_advisor_buffer(struct ciuki_advisor *a,const void *data,size_t n)
{
    if(n>8u*1024u*1024u-a->bytes)return 0;
    size_t wanted=a->bytes+n;
    if(wanted>a->capacity) {
        size_t capacity=a->capacity ? a->capacity : 16384;
        while(capacity<wanted)capacity*=2;
        void *body=realloc(a->body,capacity);if(!body)return 0;a->body=body;a->capacity=capacity;
    }
    if(n)memcpy(a->body+a->bytes,data,n);a->bytes=wanted;return 1;
}
static inline int ciuki_advisor_meta(struct ciuki_advisor *a,const char *url)
{
    dom_hubbub_parser *parser=NULL;dom_document *document=NULL;
    dom_hubbub_parser_params params={.enc=NULL,.fix_enc=true,.enable_script=false};
    dom_nodelist *list=NULL;dom_string *meta=NULL,*equiv_name=NULL,*content_name=NULL;
    int ok=dom_hubbub_parser_create(&params,&parser,&document)==DOM_HUBBUB_OK;
    if(ok)ok=dom_hubbub_parser_parse_chunk(parser,a->body,a->bytes)==DOM_HUBBUB_OK && dom_hubbub_parser_completed(parser)==DOM_HUBBUB_OK;
    if(parser)dom_hubbub_parser_destroy(parser);
    if(ok)ok=dom_string_create((const uint8_t *)"meta",4,&meta)==DOM_NO_ERR &&
        dom_string_create((const uint8_t *)"http-equiv",10,&equiv_name)==DOM_NO_ERR &&
        dom_string_create((const uint8_t *)"content",7,&content_name)==DOM_NO_ERR &&
        dom_document_get_elements_by_tag_name(document,meta,&list)==DOM_NO_ERR;
    uint32_t count=0;
    if(ok)ok=dom_nodelist_get_length(list,&count)==DOM_NO_ERR;
    for(uint32_t i=0;ok && i<count;i++) {
        dom_node *node=NULL;dom_string *equiv=NULL,*content=NULL;
        ok=dom_nodelist_item(list,i,&node)==DOM_NO_ERR && node && dom_element_get_attribute(node,equiv_name,&equiv)==DOM_NO_ERR;
        if(ok && equiv && dom_string_byte_length(equiv)==10 && !strncasecmp(dom_string_data(equiv),"PICS-Label",10)) {
            ok=dom_element_get_attribute(node,content_name,&content)==DOM_NO_ERR && content &&
                ciuki_advisor_label(a,dom_string_data(content),dom_string_byte_length(content),url);
        }
        if(content)dom_string_unref(content);if(equiv)dom_string_unref(equiv);if(node)dom_node_unref(node);
    }
    if(list)dom_nodelist_unref(list);if(meta)dom_string_unref(meta);if(equiv_name)dom_string_unref(equiv_name);if(content_name)dom_string_unref(content_name);
    if(document)dom_node_unref(document);return ok;
}
static inline int ciuki_advisor_finish(struct ciuki_advisor *a,const char *url)
{
    if(!a->enabled)return 1;
    if(a->denied)return 0;
    if(a->html && a->bytes && !ciuki_advisor_meta(a,url))return 0;
    for(unsigned i=0;i<=a->custom_count;i++)if(a->decisions.scores[i] && !a->decisions.verdict[i])return 0;
    uint32_t required=((1u<<a->custom_count)-1)<<1;
    return !a->denied && ((a->rating>0 && (a->services_rated&required)==required) || a->unrated);
}
#endif
