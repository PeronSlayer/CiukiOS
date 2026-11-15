/* ACCOUNT's durable CAFR table through the production kernel reader.
 * SPDX-License-Identifier: MIT */
#include "../../../src/kernel/fs/native_layout.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==2);
    FILE *file=fopen(argv[1],"rb");assert(file);
    uint8_t *bytes=malloc(512*34);assert(bytes);
    size_t n=fread(bytes,1,512*34,file);assert(!ferror(file) && !fclose(file));
    struct nl_table table;
    assert(!nl_table_read(NL_ALLOCATION,(struct nl_blob){bytes,n},NULL,&table));
    assert(table.count && table.count<=32);
    for(uint32_t i=0;i<table.count;i++) {
        struct nl_record record;struct nl_allocation allocation;uint8_t encoded[512];size_t used=0;
        assert(!nl_table_record(&table,i,&record) && !nl_allocation_read(&record,&allocation));
        assert(!nl_allocation_encode(&allocation,encoded,sizeof(encoded),&used));
        assert(used==512 && !memcmp(encoded,record.data,512));
    }
    printf("L5 production CAFR reader: %u records decode and re-encode byte-identically PASS\n",table.count);
    free(bytes);return 0;
}
