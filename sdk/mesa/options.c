/* SPDX-License-Identifier: MIT
 * Shared DRI schema defaults. Upstream's compiled XML supplies all names,
 * types and defaults; Ciuki has no X server or drirc files. Only the opening
 * option tags are interpreted, never entities or external XML resources. */
#include "main/glheader.h"
#include "xmlconfig.h"
#include <stdlib.h>
#include <string.h>
static int attribute(const char *first,const char *end,const char *key,char out[64]) {
    size_t length=strlen(key);
    for(const char *p=first;p<end;p++) {
        if(p!=first && p[-1]!=' ' && p[-1]!='\t' && p[-1]!='\n') continue;
        if((size_t)(end-p)<=length || strncmp(p,key,length) || p[length]!='=') continue;
        p+=length+1;if(p>=end || (*p!='\'' && *p!='"')) return 0;
        char quote=*p++;const char *value=p;
        while(p<end && *p!=quote) p++;
        if(p==end || p-value>=64) return 0;
        memcpy(out,value,(size_t)(p-value));out[p-value]=0;return 1;
    }
    return 0;
}
static int index_of(const driOptionCache *cache,const char *name) {
    if(!cache || !cache->info || !cache->values) return -1;
    for(unsigned i=0;i<cache->tableSize;i++) if(!strcmp(name,cache->info[i].name)) return (int)i;
    return -1;
}
void driDestroyOptionInfo(driOptionCache *cache) {
    if(cache->info) for(unsigned i=0;i<cache->tableSize;i++) free(cache->info[i].name);
    free(cache->info);free(cache->values);memset(cache,0,sizeof(*cache));
}
void driDestroyOptionCache(driOptionCache *cache) {
    free(cache->values);memset(cache,0,sizeof(*cache));
}
void driParseOptionInfo(driOptionCache *cache,const char *xml,GLuint n) {
    memset(cache,0,sizeof(*cache));if(!xml || !n || n>256) return;
    cache->info=calloc(n,sizeof(*cache->info));cache->values=calloc(n,sizeof(*cache->values));
    if(!cache->info || !cache->values) { driDestroyOptionInfo(cache);return; }
    const char *tag=xml;
    while((tag=strstr(tag,"<option "))!=NULL && cache->tableSize<n) {
        const char *end=strchr(tag,'>');char name[64],type[64],value[64];
        if(!end || !attribute(tag+8,end,"name",name) || !attribute(tag+8,end,"type",type) ||
            !attribute(tag+8,end,"default",value)) break;
        driOptionType kind;
        if(!strcmp(type,"bool")) kind=DRI_BOOL;
        else if(!strcmp(type,"enum")) kind=DRI_ENUM;
        else if(!strcmp(type,"int")) kind=DRI_INT;
        else if(!strcmp(type,"float")) kind=DRI_FLOAT;
        else break;
        unsigned i=cache->tableSize;size_t bytes=strlen(name)+1;
        cache->info[i].name=malloc(bytes);if(!cache->info[i].name) break;
        memcpy(cache->info[i].name,name,bytes);cache->info[i].type=kind;
        if(kind==DRI_BOOL) cache->values[i]._bool=!strcmp(value,"true") || !strcmp(value,"1");
        else if(kind==DRI_FLOAT) cache->values[i]._float=(GLfloat)strtod(value,NULL);
        else cache->values[i]._int=(GLint)strtol(value,NULL,0);
        cache->tableSize++;tag=end+1;
    }
    if(cache->tableSize!=n) driDestroyOptionInfo(cache);
}
void driParseConfigFiles(driOptionCache *cache,const driOptionCache *info,GLint screen,const char *driver) {
    (void)screen;(void)driver;*cache=*info;cache->values=NULL;
    if(info->tableSize) {
        cache->values=calloc(info->tableSize,sizeof(*cache->values));
        if(cache->values) memcpy(cache->values,info->values,info->tableSize*sizeof(*cache->values));
    }
}
GLboolean driCheckOption(const driOptionCache *cache,const char *name,driOptionType type) {
    int i=index_of(cache,name);return i>=0 && cache->info[i].type==type;
}
GLint driQueryOptioni(const driOptionCache *cache,const char *name) {
    int i=index_of(cache,name);return i<0?0:cache->info[i].type==DRI_BOOL?cache->values[i]._bool:cache->values[i]._int;
}
GLboolean driQueryOptionb(const driOptionCache *cache,const char *name) { return driQueryOptioni(cache,name)!=0; }
GLfloat driQueryOptionf(const driOptionCache *cache,const char *name) {
    int i=index_of(cache,name);return i<0?0:cache->values[i]._float;
}
int cm_option_set(void *opaque,const char *name,int value) {
    driOptionCache *cache=opaque;int i=index_of(cache,name);if(i<0) return 0;
    if(cache->info[i].type==DRI_BOOL) cache->values[i]._bool=value!=0;
    else if(cache->info[i].type==DRI_FLOAT) cache->values[i]._float=(GLfloat)value;
    else cache->values[i]._int=value;
    return 1;
}
