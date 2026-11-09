/* Custom rating services through the real Control Panel toolkit.
 * SPDX-License-Identifier: MIT */
#include "rating_storage.h"
enum { CP_RATING_OPEN=8840,CP_RATING_SLOT,CP_RATING_IMPORT,CP_RATING_REMOVE,
       CP_RATING_CATEGORY,CP_RATING_MIN,CP_RATING_MAX,CP_RATING_VALUE,CP_RATING_ALLOW,
       CP_RATING_STORE,CP_RATING_BACK,CP_RATING_FILE,CP_RATING_DETAILS };
static void ratings_close(struct cp_app *a)
{ free(a->rating_service);a->rating_service=NULL; }
static int ratings_load(struct cp_app *a)
{
    ratings_close(a);a->rating_category=a->rating_value=0;
    const char *path=a->internet.rating_paths[a->rating_slot];if(!path[0])return 0;
    struct pics_custom custom;if(pics_custom_load(&custom,path,a->internet.rating_settings[a->rating_slot]))return -1;
    a->rating_service=custom.service;a->rating_policy=custom.policy;return 0;
}
static int ratings_capture(struct cp_app *a)
{
    if(!a->rating_service || a->machine_locked)return 0;
    struct pics_category *c=&a->rating_service->categories[a->rating_category];
    struct pics_category_policy *p=&a->rating_policy.categories[a->rating_category];
    if(c->unordered && c->count) {
        struct du_widget *w=du_get(a->ui,CP_RATING_ALLOW);if(!w)return 0;
        if(w->value)p->allowed|=1u<<a->rating_value;else p->allowed&=~(1u<<a->rating_value);
    } else {
        struct du_widget *lo=du_get(a->ui,CP_RATING_MIN),*hi=du_get(a->ui,CP_RATING_MAX);if(!lo || !hi)return 0;
        char *end;double minimum=strtod(lo->text,&end);if(!*lo->text || *end || minimum< -FLT_MAX || minimum>FLT_MAX || minimum!=minimum)return -1;
        double maximum=strtod(hi->text,&end);if(!*hi->text || *end || maximum< -FLT_MAX || maximum>FLT_MAX || maximum!=maximum)return -1;
        if(minimum>maximum || minimum<c->minimum || maximum>c->maximum)return -1;
        p->minimum=(float)minimum;p->maximum=(float)maximum;
    }
    return pics_policy_encode(a->rating_service,&a->rating_policy,a->internet.rating_settings[a->rating_slot])?0:-1;
}
static void ratings_build(struct cp_app *a)
{
    static struct du_item slots[4];   /* the combo keeps the pointer */
    slots[0].text[0]=_("Service 1");slots[1].text[0]=_("Service 2");slots[2].text[0]=_("Service 3");slots[3].text[0]=_("Service 4");
    add(a,DU_LABEL,8869,24,50,508,20,_("Content Advisor: custom PICS rating services"));
    du_combo_set(add(a,DU_COMBO,CP_RATING_SLOT,24,78,200,24,""),slots,PICS_SERVICES,a->rating_slot);
    add(a,DU_BUTTON,CP_RATING_IMPORT,236,78,140,24,_("Import .rat..."))->disabled=a->machine_locked;
    add(a,DU_BUTTON,CP_RATING_REMOVE,388,78,144,24,_("Remove"))->disabled=a->machine_locked || !a->internet.rating_paths[a->rating_slot][0];
    if(a->rating_service) {
        struct pics_service *s=a->rating_service;struct pics_category *c=&s->categories[a->rating_category];
        struct pics_category_policy *p=&a->rating_policy.categories[a->rating_category];
        for(unsigned i=0;i<s->count;i++)a->rating_categories[i]=(struct du_item){.text={s->categories[i].name,s->categories[i].transmit}};
        struct du_widget *list=add(a,DU_LISTVIEW,CP_RATING_CATEGORY,24,112,508,76,"");list->items=a->rating_categories;list->count=s->count;list->active=a->rating_category;list_style(list,_("Category"));
        add(a,DU_LABEL,8870,24,194,508,18,s->name[0]?s->name:s->service);
        add(a,DU_LABEL,8871,24,214,508,36,c->description[0]?c->description:c->transmit);
        if(c->unordered && c->count) {
            for(unsigned i=0;i<c->count;i++)a->rating_values[i]=(struct du_item){.text={c->values[i].name}};
            du_combo_set(add(a,DU_COMBO,CP_RATING_VALUE,24,256,300,24,""),a->rating_values,c->count,a->rating_value);
            add(a,DU_CHECKBOX,CP_RATING_ALLOW,340,256,192,24,_("Allow this value"))->value=!!(p->allowed&(1u<<a->rating_value));
            add(a,DU_LABEL,8872,24,284,508,24,c->values[a->rating_value].description);
        } else {
            char lo[48],hi[48];snprintf(lo,sizeof(lo),"%.9g",(double)p->minimum);snprintf(hi,sizeof(hi),"%.9g",(double)p->maximum);
            add(a,DU_LABEL,8872,24,254,120,18,_("Allowed minimum:"));add(a,DU_EDIT,CP_RATING_MIN,148,250,130,24,lo);
            add(a,DU_LABEL,8873,286,254,120,18,_("Maximum:"));add(a,DU_EDIT,CP_RATING_MAX,402,250,130,24,hi);
            char range[192];snprintf(range,sizeof(range),_("Service scale: %.9g to %.9g%s%s"),(double)c->minimum,(double)c->maximum,c->integer?_("; integers"):"",c->label_only?_("; named values only"):"");if(c->count) {
                for(unsigned i=0;i<c->count;i++)a->rating_values[i]=(struct du_item){.text={c->values[i].name}};
                du_combo_set(add(a,DU_COMBO,CP_RATING_VALUE,24,284,220,24,""),a->rating_values,c->count,a->rating_value);
                add(a,DU_LABEL,8874,252,282,280,36,c->values[a->rating_value].description);
            } else add(a,DU_LABEL,8874,24,284,508,24,range);
        }
        add(a,DU_BUTTON,CP_RATING_STORE,24,314,200,24,_("Keep category settings"))->disabled=a->machine_locked;
        add(a,DU_BUTTON,CP_RATING_DETAILS,236,314,296,24,_("Service and category details..."));
        if(a->machine_locked) { const int ids[]={CP_RATING_MIN,CP_RATING_MAX,CP_RATING_ALLOW};for(unsigned i=0;i<3;i++) { struct du_widget *w=du_get(a->ui,ids[i]);if(w)w->disabled=1; } }
    } else {
        add(a,DU_LABEL,8870,24,126,508,20,_("Import a PICS 1.1 .rat description."));
        add(a,DU_LABEL,8871,24,150,508,20,_("Choose the allowed categories and values."));
        add(a,DU_LABEL,8872,24,174,508,20,_("New services require explicit category settings."));
    }
    add(a,DU_BUTTON,CP_RATING_BACK,24,348,120,24,_("Back"));
    add(a,DU_LABEL,8875,154,348,378,24,_("Choose Apply on Internet Properties to save."));
}
static int ratings_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page!=CP_INTERNET)return 0;
    if(e->id==CP_RATING_OPEN && e->type==DU_EV_ACTIVATE) { a->internet_tab=8;a->rating_slot=0;int error=ratings_load(a);build(a);if(error)text(a,C_STATUS,_("The admitted rating service cannot be read. Import it again."));return 1; }
    if(a->internet_tab!=8)return 0;
    if(e->type==DU_EV_SELECT && (e->id==CP_RATING_SLOT || e->id==CP_RATING_CATEGORY || e->id==CP_RATING_VALUE)) {
        if(ratings_capture(a)) { text(a,C_STATUS,_("Enter an allowed minimum and maximum within the service scale."));return 1; }
        if(e->id==CP_RATING_SLOT && e->index>=0 && e->index<(int)PICS_SERVICES) { a->rating_slot=(unsigned)e->index;if(ratings_load(a))text(a,C_STATUS,_("This service is unavailable. Import its description again.")); }
        else if(e->id==CP_RATING_CATEGORY && a->rating_service && e->index>=0 && (unsigned)e->index<a->rating_service->count) { a->rating_category=(unsigned)e->index;a->rating_value=0; }
        else if(e->id==CP_RATING_VALUE && a->rating_service && e->index>=0 && (unsigned)e->index<a->rating_service->categories[a->rating_category].count){
            a->rating_value=(unsigned)e->index;struct pics_category *c=&a->rating_service->categories[a->rating_category];
            if(!c->unordered || !c->count)a->rating_policy.categories[a->rating_category].maximum=c->values[a->rating_value].value;
        }
        build(a);return 1;
    }
    if(e->id==CP_RATING_BACK && e->type==DU_EV_ACTIVATE) { if(ratings_capture(a)) { text(a,C_STATUS,_("Enter valid category limits before leaving."));return 1; }ratings_close(a);a->internet_tab=5;build(a);return 1; }
    if(e->id==CP_RATING_DETAILS && e->type==DU_EV_ACTIVATE && a->rating_service) {
        struct pics_service *s=a->rating_service;struct pics_category *c=&s->categories[a->rating_category];
        char detail[1024];const char *value=c->count?c->values[a->rating_value].name:"",*description=c->count?c->values[a->rating_value].description:"";
        snprintf(detail,sizeof(detail),_("%s\n%s\nCategory: %s (%s)\n%s\nValue: %s\n%s"),s->name,s->description,c->name,c->transmit,c->description,value,description);
        static const char *const buttons[]={"OK"};du_message(a->ui,CP_RATING_DETAILS,_("Rating service and category"),detail,0,buttons,1,0,0);return 1;
    }
    if(a->machine_locked)return e->id>=CP_RATING_OPEN && e->id<=CP_RATING_FILE;
    if(e->id==CP_RATING_IMPORT && e->type==DU_EV_ACTIVATE) { du_file_dialog(a->ui,CP_RATING_FILE,0,_("Import PICS rating service (.rat)"),"C:\\Documents","",NULL,NULL);return 1; }
    if(e->id==CP_RATING_FILE && e->type==DU_EV_DIALOG) {
        if(e->index || !e->text || !*e->text)return 1;
        struct pics_service *s=calloc(1,sizeof(*s));if(!s) { text(a,C_STATUS,_("Insufficient memory for this rating service."));return 1; }
        char path[256],*data=NULL;size_t bytes=0;int error=pics_service_file(e->text,s,&data,&bytes);
        if(!error)for(unsigned i=0;i<PICS_SERVICES;i++)if(i!=a->rating_slot && a->internet.rating_paths[i][0]) {
            struct pics_service *other=calloc(1,sizeof(*other));if(!other) { error=-1;break; }
            if(pics_service_file(a->internet.rating_paths[i],other,NULL,NULL) || !strcmp(other->service,s->service))error=-1;free(other);if(error)break;
        }
        if(!error) {
            int n=snprintf(path,sizeof(path),"%s/ContentAdvisor-%s.rat",PICS_SERVICE_DIRECTORY,s->identity);
            if(n<0 || (size_t)n>=sizeof(path))error=-1;
            else { error=pics_service_write(data,bytes,path);data=NULL; }
        }
        free(data);
        if(error) { free(s);text(a,C_STATUS,_("The service is invalid, unsupported, already installed or could not be admitted."));return 1; }
        ratings_close(a);a->rating_service=s;a->rating_category=a->rating_value=0;pics_policy_default(s,&a->rating_policy);
        strcpy(a->internet.rating_paths[a->rating_slot],path);pics_policy_encode(s,&a->rating_policy,a->internet.rating_settings[a->rating_slot]);build(a);
        text(a,C_STATUS,_("Service imported. Choose category limits, then Apply to save."));return 1;
    }
    if(e->id==CP_RATING_REMOVE && e->type==DU_EV_ACTIVATE) { ratings_close(a);a->internet.rating_paths[a->rating_slot][0]=a->internet.rating_settings[a->rating_slot][0]=0;build(a);text(a,C_STATUS,_("Service removal is pending. Choose Apply to save."));return 1; }
    if(e->id==CP_RATING_STORE && e->type==DU_EV_ACTIVATE) { text(a,C_STATUS,ratings_capture(a)?_("Enter valid limits within the service scale."):_("Category settings kept. Choose Apply to save."));return 1; }
    return 0;
}
