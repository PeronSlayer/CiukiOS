/* Independent RFC 1002 name/scope octets. SPDX-License-Identifier: MIT */
#include "../../../src/kernel/net/network_name.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    uint8_t q[128];assert(network_name_query(q,0x1234,"SERVER","")==50);
    const uint8_t plain[]={0x12,0x34,1,0x10,0,1,0,0,0,0,0,0,32};
    assert(!memcmp(q,plain,sizeof(plain)));
    assert(!memcmp(q+13,"FDEFFCFGEFFCCACACACACACACACACACACA",32));
    assert(network_name_query(q,0x1234,"SERVER","EXAMPLE.COM")==62);
    const uint8_t tail[]={7,'E','X','A','M','P','L','E',3,'C','O','M',0,0,32,0,1};
    assert(!memcmp(q+45,tail,sizeof(tail)));
    assert(!network_name_query(q,1,"SERVER",".scope") && !network_name_query(q,1,"SERVER","scope."));
    assert(!network_name_query(q,1,"SERVER","two..labels"));
    char long_scope[100];memset(long_scope,'x',99);long_scope[99]=0;
    assert(!network_name_query(q,1,"SERVER",long_scope));
    /* fx-bc-nw6: Resource Kit node types. */
    uint32_t w[2]={1,2},o[13];const uint32_t B=0xffffffffu;
    assert(network_name_order(1,w,2,B,o)==1 && o[0]==B);
    assert(network_name_order(2,w,2,B,o)==2 && o[0]==1 && o[1]==2);
    assert(network_name_order(4,w,2,B,o)==3 && o[0]==B && o[1]==1 && o[2]==2);
    assert(network_name_order(8,w,2,B,o)==3 && o[0]==1 && o[1]==2 && o[2]==B);
    assert(network_name_order(8,w,0,B,o)==1 && o[0]==B && network_name_order(4,w,0,B,o)==1 && !network_name_order(2,w,0,B,o));
    puts("PASS scoped WINS wire: literal RFC name, type/class and scope labels; bounded malformed-scope refusal; b/p/m/h target order");
}
