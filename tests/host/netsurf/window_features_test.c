/* SPDX-License-Identifier: GPL-2.0-only
 * fx-browser2-ui round 3: window.open(url, target, features) opens a tab unless the features ask for a pop-up
 * window. HTML Living Standard, "window open steps": tokenize the features, drop noopener and noreferrer, then
 * "check if a popup window is requested". Every row is one case of the algorithm. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sdk/netsurf/port/window_names.h"
static void is(const char *features,bool popup)
{
    if(ciuki_window_popup_requested(features)!=popup)fprintf(stderr,"features \"%s\": expected %s\n",features?features:"(null)",popup?"pop-up":"tab");
    assert(ciuki_window_popup_requested(features)==popup);
}
int main(void)
{
    /* no features, no pop-up: a tab */
    is(NULL,false);is("",false);is("   ",false);is(",,,",false);is("=",false);
    /* noopener and noreferrer are removed first, whatever their value */
    is("noopener",false);is("noreferrer",false);is("noopener,noreferrer",false);is("noopener=0",false);is("NOOPENER",false);
    is("noopener,popup",true);
    /* any other feature with the defaults (location and toolbar off) asks for a pop-up */
    is("width=500,height=300",true);is("left=10",true);is("screenx=10",true);is("innerheight=200",true);is("foo",true);is("foo=bar",true);
    /* "popup" decides when given, parsed as a boolean feature: empty, yes, true and a non-zero integer are true */
    is("popup",true);is("popup=",true);is("popup=1",true);is("popup=yes",true);is("popup=true",true);is("POPUP=TRUE",true);is("popup=+1",true);is("popup=-1",true);is("popup=2abc",true);
    is("popup=0",false);is("popup=00",false);is("popup=+0",false);is("popup=-0",false);is("popup=no",false);is("popup=false",false);is("popup=abc",false);is("popup=0,width=300,height=200",false);
    /* every toolbar-like feature on and the window resizable: not a pop-up window */
    is("location=yes,toolbar=yes,menubar=yes,resizable=yes,scrollbars=yes,status=yes",false);
    is("location,toolbar,menubar,resizable,scrollbars,status",false);
    is("toolbar=1,menubar=1,scrollbars=1,status=1",false);           /* location unset but toolbar on; resizable defaults to on */
    is("location=1,menubar=1,scrollbars=1,status=1,width=400",false);
    /* one of them off (or, for those that default to off, missing) asks for a pop-up */
    is("location=0,toolbar=0,menubar=1,scrollbars=1,status=1",true);
    is("location=1,toolbar=1,menubar=0,scrollbars=1,status=1",true);
    is("location=1,toolbar=1,menubar=1,scrollbars=1,status=1,resizable=0",true);
    is("location=1,toolbar=1,menubar=1,scrollbars=0,status=1",true);
    is("location=1,toolbar=1,menubar=1,scrollbars=1,status=0",true);
    is("location=1,toolbar=1,menubar=1,scrollbars=1",true);          /* status missing: off */
    is("location=1,toolbar=1,menubar=1,status=1",true);              /* scrollbars missing: off */
    /* tokenizing: separators are white space, '=' and ','; names and values are lowercased; a later value wins */
    is("  width = 300 ,, height=200  ",true);is("width 300",true);is("popup =1",true);is("popup= 0",false);is("popup,popup=0",false);is("popup=0 popup=1",true);
    is("LOCATION=YES,TOOLBAR=YES,MENUBAR=YES,SCROLLBARS=YES,STATUS=YES",false);
    is("location=yes toolbar=yes menubar=yes scrollbars=yes status=yes",false);
    is("\tlocation\n=\nyes\f,toolbar=yes,menubar=yes,scrollbars=yes,status=yes",false);
    /* the aliases are the same feature: not that these change the answer, a pop-up asked for by size is one */
    is("screeny=5,innerwidth=640",true);
    /* a long string of features is read, not overflowed */
    char many[4096]="";
    for(unsigned i=0;i<200;i++) { char one[32];snprintf(one,sizeof(one),"f%u=1,",i);strcat(many,one); }
    is(many,true);
    char name[2000];memset(name,'a',sizeof(name)-1);name[sizeof(name)-1]=0;
    is(name,true);
    strcat(many,"popup=0");is(many,false);
    /* noopener: noreferrer true makes it so; noopener is a boolean feature; neither changes the popup test */
    assert(!ciuki_window_noopener(NULL) && !ciuki_window_noopener("") && !ciuki_window_noopener("width=300"));
    assert(ciuki_window_noopener("noopener") && ciuki_window_noopener("noopener=1") && ciuki_window_noopener("NOOPENER=yes"));
    assert(!ciuki_window_noopener("noopener=0") && !ciuki_window_noopener("noopener=no") && !ciuki_window_noopener("noopener=false"));
    assert(ciuki_window_noopener("noreferrer") && ciuki_window_noopener("noreferrer=true") && ciuki_window_noopener("noreferrer,noopener=0"));
    assert(!ciuki_window_noopener("noreferrer=0") && !ciuki_window_noopener("noreferrer=0,noopener=0") && ciuki_window_noopener("noreferrer=0,noopener"));
    assert(ciuki_window_noopener("width=300,noopener") && ciuki_window_popup_requested("width=300,noopener"));
    assert(!ciuki_window_popup_requested("noopener,noreferrer=1"));
    puts("window features ok");
    return 0;
}
