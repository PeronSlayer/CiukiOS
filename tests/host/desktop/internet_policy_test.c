/* SPDX-License-Identifier: MIT */
#include "../../../apps/control/internet_storage.h"
#include <assert.h>
int main(int argc,char **argv)
{
    assert(argc==2);struct cp_internet_options p,q;internet_defaults(&p);
    assert(internet_valid(&p));strcpy(p.trusted,"trusted.example;blocked.example");
    strcpy(p.restricted,"restricted.example;trusted.example");strcpy(p.blocked,"blocked.example");
    assert(internet_zone(&p,"trusted.example")==3);
    assert(!internet_allowed(&p,"trusted.example",INTERNET_SCRIPT));
    assert(!internet_allowed(&p,"restricted.example",INTERNET_COOKIE));
    for(unsigned a=0;a<=INTERNET_CONTENT;a++)assert(!internet_allowed(&p,"BLOCKED.EXAMPLE.",(enum internet_action)a));
    p.cookies[0]=0;p.forms[1]=0;p.downloads[2]=0;strcpy(p.trusted,"trusted.example");
    assert(!internet_allowed(&p,"public.example",INTERNET_COOKIE));
    assert(!internet_allowed(&p,"local",INTERNET_FORM));
    assert(!internet_allowed(&p,"trusted.example",INTERNET_DOWNLOAD));
    assert(internet_allowed(&p,"public.example",INTERNET_CONTENT));
    p.advisor=1;p.unrated=1;p.ratings[0]=1;p.ratings[1]=2;p.ratings[2]=3;p.ratings[3]=4;strcpy(p.approved,"approved.example");
    assert(!internet_save_file(argv[1],&p) && !internet_load_file(argv[1],&q));
    assert(!strcmp(p.home,q.home) && !strcmp(p.trusted,q.trusted) && !strcmp(p.restricted,q.restricted) && !strcmp(p.blocked,q.blocked));
    assert(!memcmp(p.cookies,q.cookies,sizeof(p.cookies)) && !memcmp(p.forms,q.forms,sizeof(p.forms)) && !memcmp(p.downloads,q.downloads,sizeof(p.downloads)));
    assert(q.advisor && q.unrated && !memcmp(p.ratings,q.ratings,sizeof(p.ratings)) && !strcmp(q.approved,p.approved));
    /* Invalid input leaves defaults, never a partly accepted policy. */
    FILE *f=fopen(argv[1],"w");assert(f);fputs("cookies=1012\n",f);assert(!fclose(f));
    assert(internet_load_file(argv[1],&q)==-1 && errno==EINVAL);internet_defaults(&p);assert(!strcmp(p.home,q.home) && q.cookies[0] && !q.cookies[3] && !q.blocked[0]);
    assert(internet_load(argv[1],&q)==-1 && q.policy_error);
    for(unsigned a=0;a<=INTERNET_CONTENT;a++)assert(!internet_allowed(&q,"public.example",(enum internet_action)a));
    f=fopen(argv[1],"w");assert(f);fputs("home=about:welcome\nscripts=1000\n",f);assert(!fclose(f));
    assert(!internet_load_file(argv[1],&q) && q.cookies[0] && !q.cookies[3] && !q.scripts[1]);
    puts("PASS Internet zone actions, restricted/content precedence, DNS case/trailing dot, durable roundtrip, legacy defaults and invalid-file refusal");
    return 0;
}
