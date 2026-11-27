/* fx-bc-nw5: the new Internet Options fields survive the per-user file
 * (apps/control/internet_storage.h); files written before them keep the IE 5
 * defaults. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include "internet_storage.h"
int main(void)
{
    char path[]="/tmp/ciuki-internet-nw5-XXXXXX";int fd=mkstemp(path);assert(fd>=0);close(fd);
    struct cp_internet_options o,back;internet_defaults(&o);
    strcpy(o.languages,"it-IT,en-US");o.logon[0]=0;o.windows_colors=0;o.text_color=0x112233;o.background_color=0xfefefe;
    o.link_color=0x0000aa;o.visited_color=0x660066;o.hover_color=0xcc0000;o.use_hover=1;o.ignore_colors=1;o.ignore_font_sizes=1;
    strcpy(o.user_css,"/Documents/my.css");o.font_family=1;o.font_size=4;strcpy(o.secure_proxy,"secure.example");o.secure_port=8443;o.same_proxy=0;
    strcpy(o.proxy_exceptions,"*.local;<local>");o.show_pictures=0;o.play_animations=0;o.print_backgrounds=1;o.underline_links=INTERNET_UNDERLINE_HOVER;o.address_search=0;
    strcpy(o.pac_url,"https://config.example/proxy.pac");strcpy(o.dial_entry,"ISP");o.auto_dial=1;o.work_offline=1;
    strcpy(o.cache_folder,"/Documents/BrowserCache");o.cache_check=INTERNET_CACHE_NEVER;
    assert(!internet_save_file(path,&o));
    assert(!internet_load_file(path,&back) && !memcmp(&back,&o,sizeof(o)));
    FILE *old=fopen(path,"w");assert(old);fputs("home=about:welcome\nport=8080\n",old);fclose(old);
    assert(!internet_load_file(path,&back) && back.logon[0] && back.windows_colors && back.same_proxy && back.show_pictures && back.font_size==2 && back.link_color==0x0000ff && back.cache_check==INTERNET_CACHE_AUTOMATIC && !back.auto_dial && !back.work_offline && !back.pac_url[0]);
    old=fopen(path,"w");assert(old);fputs("home=about:welcome\ntext_color=12345\n",old);fclose(old);
    assert(internet_load_file(path,&back)==-1);
    unlink(path);
    puts("PASS fx-bc-nw5 Internet Options storage: new fields round trip, older files keep the IE 5 defaults, malformed colors refused");
    return 0;
}
