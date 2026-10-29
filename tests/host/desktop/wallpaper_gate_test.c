/* SPDX-License-Identifier: MIT
 * The production desktop launch permission, including profile-length paths. */
#include "../../../apps/desktop/client.c"
#include <assert.h>
int main(void)
{
    struct desk_client client={0};struct desk_packet packet={0};
    strcpy(client.application,"netsurf");strcpy(packet.title,"control");packet.opcode=DESK_V3_LAUNCH;
    static const char *const paths[]={"/Pictures/a.bmp","/Pictures/a.PNG","/Pictures/a.jpg",
        "/Pictures/a.jpeg","/Pictures/a.jpe","/Pictures/a.GIF",
        "/Windows/Profiles/A long user name/Application Data/NetSurf/Wallpaper-0.gif"};
    for(unsigned i=0;i<sizeof(paths)/sizeof(*paths);i++) {
        snprintf(packet.argument,sizeof(packet.argument),"--set-wallpaper=%s",paths[i]);
        assert(netsurf_wallpaper_request(&client,&packet));
    }
    char path[DESK_ARG_MAX-16+1];memset(path,'a',sizeof(path));path[0]='/';
    memcpy(path+sizeof(path)-5,".gif",5);
    snprintf(packet.argument,sizeof(packet.argument),"--set-wallpaper=%s",path);
    assert(strlen(packet.argument)==DESK_ARG_MAX && netsurf_wallpaper_request(&client,&packet));
    strcpy(client.application,"untrusted");assert(!netsurf_wallpaper_request(&client,&packet));
    strcpy(client.application,"netsurf");strcpy(packet.title,"terminal");assert(!netsurf_wallpaper_request(&client,&packet));
    strcpy(packet.title,"control");
    static const char *const invalid[]={"relative.png","/Pictures/a.txt","/Pictures/../a.png","/Pictures/./a.png","/a\nb.gif"};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) {
        snprintf(packet.argument,sizeof(packet.argument),"--set-wallpaper=%s",invalid[i]);
        assert(!netsurf_wallpaper_request(&client,&packet));
    }
    puts("PASS wallpaper desktop gate: supported formats, maximum launch argument, profile paths and authority/traversal refusals");
    fflush(stdout);return 0;
}
