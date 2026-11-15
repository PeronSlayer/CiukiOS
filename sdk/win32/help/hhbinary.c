/* SPDX-License-Identifier: LGPL-2.1-or-later
 * CiukiOS binary KLink/ALink index glue over Wine's ITSS storage. */
#include "hhctrl.h"
#include <limits.h>
#include "chm_binary.h"
#include "winhelp_wire.h"
struct binary_index {
    HHInfo *info;
    IndexItem *head, **tail;
    IStream *topics, *urls, *url_strings, *strings;
};
static int read_at(IStream *stream, uint64_t at, void *out, ULONG bytes)
{
    LARGE_INTEGER position;
    ULONG got=0;
    position.QuadPart=at;
    return stream && SUCCEEDED(IStream_Seek(stream,position,STREAM_SEEK_SET,NULL)) &&
        SUCCEEDED(IStream_Read(stream,out,bytes,&got)) && got==bytes;
}
static WCHAR *copy_wide(const unsigned char *bytes,size_t units)
{
    WCHAR *text;
    size_t i;
    if (units>SIZE_MAX/sizeof(WCHAR)-1 || !(text=malloc((units+1)*sizeof(WCHAR)))) return NULL;
    for (i=0;i<units;i++) text[i]=ciuki_wh_u16(bytes+2*i);
    text[units]=0; return text;
}
static WCHAR *stream_string(IStream *stream, uint32_t offset, UINT cp)
{
    char *text=NULL, *larger;
    WCHAR *wide=NULL;
    size_t count=0, capacity=0;
    unsigned char byte;
    int units;
    do {
        if ((uint64_t)offset+count>UINT32_MAX || !read_at(stream,(uint64_t)offset+count,&byte,1)) goto done;
        if (count==capacity) {
            size_t next=capacity ? capacity*2 : 128;
            if (next<capacity || next>INT_MAX || !(larger=realloc(text,next))) goto done;
            text=larger; capacity=next;
        }
        text[count++]=byte;
    } while (byte);
    units=MultiByteToWideChar(cp,0,text,-1,NULL,0);
    if (units && (wide=malloc((size_t)units*sizeof(WCHAR)))) MultiByteToWideChar(cp,0,text,-1,wide,units);
done:
    free(text); return wide;
}
static int binary_keyword(void *context,const struct ciuki_chm_keyword *keyword)
{
    struct binary_index *index=context;
    IndexItem *item=calloc(1,sizeof(*item));
    uint32_t i;
    unsigned char topic[16], url[12];
    if (!item || keyword->topic_count>INT_MAX) { free(item); return 0; }
    *index->tail=item; index->tail=&item->next;
    item->keyword=copy_wide(keyword->name,keyword->name_units);
    item->indentLevel=keyword->depth;
    item->merge=index->info->index->merge;
    if (!item->keyword) return 0;
    if (keyword->see_also) {
        item->see_also=copy_wide(keyword->see_also,keyword->see_also_units);
        return item->see_also!=NULL;
    }
    item->nItems=keyword->topic_count;
    if (item->nItems && !(item->items=calloc(item->nItems,sizeof(*item->items)))) { item->nItems=0; return 0; }
    for (i=0;i<keyword->topic_count;i++) {
        uint32_t id=ciuki_wh_u32(keyword->topics+4*i), title_offset, url_offset;
        if (!read_at(index->topics,(uint64_t)id*16,topic,sizeof(topic))) return 0;
        title_offset=ciuki_wh_u32(topic+4);
        if (!read_at(index->urls,ciuki_wh_u32(topic+8),url,sizeof(url))) return 0;
        url_offset=ciuki_wh_u32(url+8);
        if (url_offset>UINT32_MAX-8) return 0;
        item->items[i].local=stream_string(index->url_strings,url_offset+8,index->info->pCHMInfo->codePage);
        item->items[i].name=stream_string(index->strings,title_offset,index->info->pCHMInfo->codePage);
        if (!item->items[i].local) return 0;
    }
    return 1;
}
void HH_FreeBinaryIndex(IndexItem *item)
{
    while (item) {
        IndexItem *next=item->next;
        int i;
        for (i=0;i<item->nItems;i++) { free(item->items[i].name); free(item->items[i].local); }
        free(item->items); free(item->keyword); free(item->see_also); free(item); item=next;
    }
}
IndexItem *HH_BinaryIndex(HHInfo *info,BOOL associative)
{
    struct binary_index index={0};
    IStream *stream=NULL;
    STATSTG stat;
    unsigned char *bytes=NULL;
    ULONG got;
    BOOL ok=FALSE;
    const WCHAR *names[]={L"#TOPICS",L"#URLTBL",L"#URLSTR",L"#STRINGS"};
    IStream **streams[]={&index.topics,&index.urls,&index.url_strings,&index.strings};
    unsigned i;
    index.info=info; index.tail=&index.head;
    if (FAILED(IStorage_OpenStream(info->pCHMInfo->pStorage,
        associative ? L"$WWAssociativeLinks/BTree" : L"$WWKeywordLinks/BTree",NULL,STGM_READ,0,&stream))) return NULL;
    if (FAILED(IStream_Stat(stream,&stat,STATFLAG_NONAME)) || stat.cbSize.HighPart || !stat.cbSize.LowPart) goto done;
    for (i=0;i<4;i++) if (FAILED(IStorage_OpenStream(info->pCHMInfo->pStorage,names[i],NULL,STGM_READ,0,streams[i]))) goto done;
    bytes=malloc(stat.cbSize.LowPart);
    if (!bytes || FAILED(IStream_Read(stream,bytes,stat.cbSize.LowPart,&got)) || got!=stat.cbSize.LowPart) goto done;
    ok=ciuki_chm_keywords(bytes,got,binary_keyword,&index);
done:
    for (i=0;i<4;i++) if (*streams[i]) IStream_Release(*streams[i]);
    IStream_Release(stream); free(bytes);
    if (!ok) { HH_FreeBinaryIndex(index.head); index.head=NULL; }
    return index.head;
}
