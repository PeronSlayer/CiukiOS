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
    puts("PASS scoped WINS wire: literal RFC name, type/class and scope labels; bounded malformed-scope refusal");
}
