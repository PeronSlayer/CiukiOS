/* Production PICS evaluator and real script-free DOM metadata parsing.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/netsurf/port/advisor.h"
#include <assert.h>
#include <stdio.h>
static const char url[]="https://fixture.example/page";
static const unsigned limits[4]={1,2,3,4};
static struct ciuki_advisor fresh(unsigned unrated)
{ struct ciuki_advisor a={.enabled=1,.unrated=unrated,.html=1,.rating=-1};memcpy(a.limits,limits,sizeof(limits));return a; }
static int html(const char *body,unsigned unrated)
{
    struct ciuki_advisor a=fresh(unrated);assert(ciuki_advisor_buffer(&a,body,strlen(body)));
    int result=ciuki_advisor_finish(&a,url);free(a.body);return result;
}
int main(void)
{
    const char *ok="(PICS-1.1 \"http://www.rsac.org/ratingsv01.html\" l gen true for \"https://fixture.example/\" r (n 1 s 2 v 3 l 4))";
    assert(pics_rating(ok,strlen(ok),url,limits,1800000000)==1);
    const char *exact="(PICS-1.1 \"http://www.rsac.org/ratingsv01.html\" labels for \"https://fixture.example/page\" ratings (n 1 s 2 v 3 l 4))";
    assert(pics_rating(exact,strlen(exact),url,limits,1800000000)==1);
    assert(pics_rating(exact,strlen(exact),"https://fixture.example/page2",limits,1800000000)==-1);
    const char *expired="(PICS-1.1 \"http://www.rsac.org/ratingsv01.html\" l until \"2000.01.01T00:00+0000\" r (n 0 s 0 v 0 l 0))";
    assert(pics_rating(expired,strlen(expired),url,limits,1800000000)==0);
    const char *wrong="(PICS-1.1 \"http://www.rsac.org/ratingsv01.html\" l for \"https://other.example/\" r (n 0 s 0 v 0 l 0))";
    assert(pics_rating(wrong,strlen(wrong),url,limits,1800000000)==-1);
    char text[1024];snprintf(text,sizeof(text),"<html><head><meta http-equiv='PICS-Label' content='%s'></head><body>allowed</body></html>",ok);
    assert(html(text,0));
    snprintf(text,sizeof(text),"<html><head><META CONTENT='%s' HTTP-EQUIV='pics-label'></head><body>allowed</body></html>",ok);
    assert(html(text,0)); /* HTML case/attribute order handled by libdom */
    assert(!html("<html><body><script>throw 'must not execute'</script>unrated</body></html>",0));
    assert(html("<html><body>unrated</body></html>",1));
    assert(!html("<meta http-equiv='PICS-Label' content='malformed'>",1));
    assert(!html("<meta http-equiv='PICS-Label' content='(PICS-1.1 &quot;http://www.rsac.org/ratingsv01.html&quot; l r (n 4 s 0 v 0 l 0))'>",1));
    assert(html("<!-- <meta http-equiv='PICS-Label' content='bad'> --><body>unrated",1));
    snprintf(text,sizeof(text),"<script>const x=\"<meta http-equiv='PICS-Label' content='%s'>\";</script><body>unrated",ok);
    assert(!html(text,0)); /* not an actual metadata element */
    struct ciuki_advisor a=fresh(0);
    snprintf(text,sizeof(text),"PICS-Label: %s\r\n",ok);assert(ciuki_advisor_header(&a,text,strlen(text),url));
    assert(ciuki_advisor_header(&a,"Content-Type: image/png\r\n",25,url));assert(!a.html && ciuki_advisor_finish(&a,url));
    a=fresh(0);assert(!ciuki_advisor_header(&a,"PICS-Label: invalid\r\n",21,url));
    a=fresh(0);
    const char *generic="PICS-Label: (PICS-1.1 \"http://www.rsac.org/\" l gen true for \"https://fixture.example/\" r (n 4 s 0 v 0 l 0))\r\n";
    assert(ciuki_advisor_header(&a,generic,strlen(generic),url));
    const char *specific="<head><meta http-equiv='PICS-Label' content='(PICS-1.1 &quot;http://www.rsac.org/&quot; l for &quot;https://fixture.example/page&quot; r (n 0 s 0 v 0 l 0))'></head>";
    assert(ciuki_advisor_buffer(&a,specific,strlen(specific)));assert(ciuki_advisor_finish(&a,url));ciuki_advisor_destroy(&a);
    int64_t date=0;struct pics_token token={.kind=2,.p="2000.01.01T00:00+0000",.n=21};assert(pics_date(token,&date) && date==946684800);
    token.p="2000.01.01T01:00+0100";assert(pics_date(token,&date) && date==946684800);
    token.p="2001.02.29T01:00+0100";assert(!pics_date(token,&date));
    puts("PASS Content Advisor: RSACi categories, HTTP and actual DOM META, entities/case/comments/script text, exact/generic URL, expiry/time zone, unrated and malformed refusal");fflush(stdout);
}
