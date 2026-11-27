/* Machine description, persisted admission, actual HTTP/META consumers.
 * SPDX-License-Identifier: MIT */
#ifdef CIUKI_RATING_REVIEW_BASELINE
#include "fixtures/content_advisor_review_baseline.h"
#else
#ifdef CIUKI_RATING_RANGE_BASELINE
#include CIUKI_RATING_RANGE_BASELINE
#endif
#include "sdk/netsurf/port/advisor.h"
#endif
#include <assert.h>
#include <sys/stat.h>
static const unsigned levels[4]={1,2,3,4};
static const char url[]="https://fixture.example/page";
static const char service_text[]=
 "((PICS-version 1.1)(rating-system \"https://ratings.example/system\")"
 "(rating-service \"https://ratings.example/service\")(name \"Family +AOk-\")"
 "(description \"An independently selected vocabulary\")"
 "(default (integer true)(min 0)(max 10))"
 "(extension (optional \"https://ratings.example/optional\" (\"ignored\")))"
 "(category (transmit-as \"risk\")(name \"Risk level\")(description \"Maximum content risk\"))"
 "(category (transmit-as \"content\")(name \"Content\")"
 " (category (transmit-as \"intensity\")(integer false)(min 0.0)(max 1.0)(name \"Intensity\")))"
 "(category (transmit-as \"topics\")(name \"Topics\")(multivalue true)(unordered true)(label-only true)"
 " (label (name \"History\")(description \"Historical subjects\")(value 0))"
 " (label (name \"Nature\")(value 1))(label (name \"Industry\")(value 2))))";
static const char label[]="(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics (0 1)))";
#ifdef CIUKI_RATING_REVIEW_BASELINE
int main(void)
{
    /* Prior code has no custom-service admission and treats this rating as
     * unrated; the same URL and categories below now traverse admission. */
    (void)service_text;assert(pics_rating(label,strlen(label),url,levels,1800000000)==1);
    return 0;
}
#else
static struct pics_custom custom;
static int rating(const char *text)
{ return pics_rating_services(text,strlen(text),url,levels,1800000000,&custom,1); }
static void advisor_verdict(const char *label_text,int expected)
{
    struct ciuki_advisor advisor={.enabled=1,.html=1,.custom_count=1};advisor.custom[0]=custom;
    advisor.custom[0].service=malloc(sizeof(*custom.service));assert(advisor.custom[0].service);*advisor.custom[0].service=*custom.service;
    char header[2048];snprintf(header,sizeof(header),"PICS-Label: %s\r\n",label_text);
    assert(ciuki_advisor_header(&advisor,header,strlen(header),url));assert(ciuki_advisor_finish(&advisor,url)==expected);
    advisor.decisions=(struct pics_decisions){0};advisor.services_rated=0;advisor.rating=-1;
    char body[2560];snprintf(body,sizeof(body),"<meta http-equiv='PICS-Label' content='%s'>",label_text);
    assert(ciuki_advisor_buffer(&advisor,body,strlen(body)));assert(ciuki_advisor_finish(&advisor,url)==expected);ciuki_advisor_destroy(&advisor);
}
static const char extension_allowed[]="(PICS-1.1 \"https://ratings.example/service\" l extension (optional \"https://example.test/extension\" 1 (-2.5 \"text\" +0.25)) r (risk 2 content/intensity 0.5 topics (0 1)))";
static void extension_cases(void)
{
    assert(rating(extension_allowed)==1);advisor_verdict(extension_allowed,1);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l extension (mandatory \"https://example.test/extension\" 1 (-2.5)) r (risk 2 content/intensity 0.5 topics (0 1)))")==-1);
    const char *bad[]={"1e2","NaN","+INF","0:1","1.2.3","+","1/2"};char text[1024];
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        snprintf(text,sizeof(text),"(PICS-1.1 \"https://ratings.example/service\" l extension (optional \"https://example.test/extension\" %s) r (risk 2 content/intensity 0.5 topics (0 1)))",bad[i]);
        assert(rating(text)==0);
    }
}
static const char range_allowed[]="(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics (0:1)))";
static void range_cases(struct pics_service *s)
{
    assert(rating(range_allowed)==1);
    const char *allowed[]={"0: 1","0 :1","0 : 1","1:1","0.5:1.5"};char text[1024];
    for(unsigned i=0;i<sizeof(allowed)/sizeof(*allowed);i++) {
        snprintf(text,sizeof(text),"(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics (%s)))",allowed[i]);
        assert(rating(text)==1);
    }
    const char *denied[]={"0:2","2:0","-1:1","0:11","0:0.5:1","0:",":1","0::1","0:NaN","0:1e1","0.25:0.75"};
    for(unsigned i=0;i<sizeof(denied)/sizeof(*denied);i++) {
        snprintf(text,sizeof(text),"(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics (%s)))",denied[i]);
        assert(rating(text)==0);
    }
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics 0:1))")==0);
    /* Both interval endpoints are allowed but an interior named value is not. */
    custom.policy.categories[3].allowed=5;
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics (0:2)))")==0);
    custom.policy.categories[3].allowed=3;
    s->categories[2].multivalue=1;
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity (0.25:0.75) topics 0))")==1);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity (0.25:0.75000006) topics 0))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity (0.25:1.01) topics 0))")==0);
    s->categories[2].multivalue=0;
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk (1:3) content/intensity 0.5 topics 0))")==0);
    s->categories[0].multivalue=1;
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk (1:3) content/intensity 0.5 topics 0))")==1);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk (1:4) content/intensity 0.5 topics 0))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk (0.1:0.9) content/intensity 0.5 topics 0))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk (0.5:1.5) content/intensity 0.5 topics 0))")==1);
    s->categories[0].minimum=-10;custom.policy.categories[0].minimum=-3;
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk (-1.5:-0.5) content/intensity 0.5 topics 0))")==1);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk (-4:-1) content/intensity 0.5 topics 0))")==0);
    s->categories[0].minimum=0;custom.policy.categories[0].minimum=0;s->categories[0].multivalue=0;
    advisor_verdict(range_allowed,1);
    advisor_verdict("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics (0:2)))",0);
}
static void write_file(const char *path,const char *data)
{ FILE *f=fopen(path,"wb");assert(f);assert(fwrite(data,1,strlen(data),f)==strlen(data));assert(!fclose(f)); }
int main(int argc,char **argv)
{
    assert(argc==2);struct pics_service *s=calloc(1,sizeof(*s));assert(s);
    assert(pics_service_parse(service_text,strlen(service_text),s));assert(s->count==4);
    char decoded_name[64];struct pics_token encoded_name={.kind=2,.p="Caf+AOk space",.n=sizeof("Caf+AOk space")-1};assert(pics_copy(encoded_name,decoded_name,sizeof(decoded_name),1) && !strcmp(decoded_name,"Café space"));
    assert(!strcmp(s->name,"Family é"));assert(!strcmp(s->categories[2].transmit,"content/intensity"));
    assert(s->categories[0].integer && !s->categories[2].integer && s->categories[2].maximum==1);
    custom.service=s;pics_policy_default(s,&custom.policy);
    custom.policy.categories[0].maximum=3;custom.policy.categories[1].maximum=10;
    custom.policy.categories[2].maximum=0.75f;custom.policy.categories[3].maximum=10;custom.policy.categories[3].allowed=3;
    assert(rating(label)==1);
#ifdef CIUKI_RATING_EXTENSION_ONLY
    extension_cases();free(s);puts("PASS PICS label extensions: numeric/nested optional data, unsupported mandatory and malformed-number refusal");fflush(stdout);return 0;
#endif
    range_cases(s);extension_cases();
#ifdef CIUKI_RATING_RANGE_ONLY
    free(s);puts("PASS PICS multivalue ranges: named interior denials, fractional/integer domains, whitespace, malformed/out-of-scale boundaries, actual HTTP and META");fflush(stdout);return 0;
#endif
    assert(rating("(PICS-1.1 \"http://www.rsac.org/\" l r (n 0 s 0 v 0 l 0))")==-1); /* does not bypass a selected custom service */
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 4 content/intensity 0.5 topics (0 1)))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5 topics (0 2)))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.8 topics 0))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2.5 content/intensity 0.5 topics 0))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (Risk 2 content/intensity 0.5 topics 0))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l r (risk 2 content/intensity 0.5))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l gen true r (risk 2 content/intensity 0.5 topics 0))")==0);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l gen true for \"https://fixture.example/\" r (risk 8 content/intensity 0.5 topics 0) for \"https://fixture.example/page\" gen false r (risk 1 content/intensity 0.5 topics 0))")==1);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l extension (mandatory \"https://unknown.example/\") r (risk 2 content/intensity 0.5 topics 0))")==-1);
    assert(rating("(PICS-1.1 \"https://ratings.example/service\" l extension (optional \"https://unknown.example/\") r (risk 2 content/intensity 0.5 topics 0))")==1);
    char settings[PICS_POLICY_TEXT];assert(pics_policy_encode(s,&custom.policy,settings));
    struct pics_policy decoded;assert(pics_policy_decode(s,settings,&decoded));assert(!memcmp(&decoded,&custom.policy,sizeof(decoded)));
    assert(!pics_policy_decode(s,"malformed",&decoded));
    char input[512],snapshot[512];snprintf(input,sizeof(input),"%s/custom.rat",argv[1]);snprintf(snapshot,sizeof(snapshot),"%s/admitted.rat",argv[1]);
    write_file(input,service_text);assert(!pics_service_import(input,snapshot,s));struct stat st;assert(!stat(snapshot,&st) && (st.st_mode&0777)==0644);
    char canonical[256];assert(!pics_service_admit(input,argv[1],canonical,s));struct pics_custom hashed;
    assert(!pics_custom_load(&hashed,canonical,settings));free(hashed.service);
    write_file(canonical,"((PICS-version 1.1)(rating-system \"https://x\")(rating-service \"https://y\")(category (transmit-as \"risk\")))");
    assert(pics_custom_load(&hashed,canonical,settings)==-1);unlink(canonical);
    write_file(input,"attacker replacement after approval");struct pics_custom admitted;assert(!pics_custom_load(&admitted,snapshot,settings));
    assert(pics_rating_services(label,strlen(label),url,levels,1800000000,&admitted,1)==1);
    assert(pics_service_import(input,snapshot,s)==-1);assert(pics_rating_services(label,strlen(label),url,levels,1800000000,&admitted,1)==1);
    struct ciuki_advisor a={.enabled=1,.html=1,.custom_count=1};memcpy(a.limits,levels,sizeof(levels));a.custom[0]=admitted;
    char header[1024];snprintf(header,sizeof(header),"PICS-Label: %s\r\n",label);assert(ciuki_advisor_header(&a,header,strlen(header),url));assert(ciuki_advisor_finish(&a,url));
    a.rating=0;char body[2048];snprintf(body,sizeof(body),"<html><head><meta http-equiv='PICS-Label' content='%s'></head><body>safe</body></html>",label);
    assert(ciuki_advisor_buffer(&a,body,strlen(body)));assert(ciuki_advisor_finish(&a,url));ciuki_advisor_destroy(&a);
    const char *bad[]={
      "((PICS-version 1.1)(rating-system \"https://x\")(rating-service \"https://y\")(category (transmit-as \"x\")(min 5)(max 1)))",
      "((PICS-version 1.1)(rating-system \"https://x\")(rating-service \"https://y\")(extension (mandatory \"https://e\"))(category (transmit-as \"x\")))",
      "((PICS-version 1.1)(rating-system \"https://x\")(rating-service \"https://y\")(category (transmit-as \"x\"))(category (transmit-as \"x\")))",
      "((PICS-version 1.1)(rating-system \"https://x\")(rating-service \"https://y\")(category (transmit-as \"x\")(min 0)(min 1)))"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++)assert(!pics_service_parse(bad[i],strlen(bad[i]),s));
    free(s);unlink(input);unlink(snapshot);
    puts("PASS custom .rat: inherited nested decimal/integer/enumerated/multivalue categories, UTF-7 descriptions, optional/mandatory extensions, restrictive policy persistence, protected admission snapshot, actual HTTP/META quarantine consumers");fflush(stdout);return 0;
}
#endif
