/* Feed the runner's malformed TLS flight into the real native TLS factory.
 * No socket, frontend or test-policy hook. SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/tls.c"
#include <assert.h>
bool ciuki_host_clock_rtc(void) { return true; }
int main(int argc,char **argv)
{
    assert(argc==2);
    enum ciuki_tls_error error;
    struct ciuki_tls *tls=ciuki_tls_create("fixture.test",NULL,0,&error);
    assert(tls && error==CIUKI_TLS_OK);
    br_ssl_engine_context *engine=&tls->client.eng;
    size_t bytes;
    assert(br_ssl_engine_sendrec_buf(engine,&bytes) && bytes);
    br_ssl_engine_sendrec_ack(engine,bytes); /* ClientHello transmitted. */
    FILE *input=fopen(argv[1],"rb");assert(input);
    unsigned char flight[256];size_t count=fread(flight,1,sizeof(flight),input);
    assert(count && count<sizeof(flight) && feof(input));fclose(input);
    size_t offset=0;
    while(offset<count){
        unsigned char *buffer=br_ssl_engine_recvrec_buf(engine,&bytes);
        assert(buffer && bytes);
        if(bytes>count-offset)bytes=count-offset;
        memcpy(buffer,flight+offset,bytes);offset+=bytes;
        br_ssl_engine_recvrec_ack(engine,bytes);
        if(br_ssl_engine_last_error(engine))break;
        assert(!(ciuki_tls_state(tls)&BR_SSL_SENDAPP));
    }
    int code=br_ssl_engine_last_error(engine);
    assert(code>=BR_ERR_X509_INVALID_VALUE && code<=BR_ERR_X509_NOT_TRUSTED);
    assert(!(ciuki_tls_state(tls)&BR_SSL_SENDAPP));
    printf("PASS malformed runner flight refused before application data: x509=%d\n",code);
    ciuki_tls_free(tls);return 0;
}
