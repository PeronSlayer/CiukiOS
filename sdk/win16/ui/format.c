/* USER.420 cdecl formatting: 16-bit ints, far strings, long modifier.
 * No native va_list can describe a segmented 16-bit stack.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
int w16ui_wsprintf(struct w16ui *c,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    const char *format=w16ui_scope_string(c,s,a[1],0);if(!format)return 0;
    char result[1024];unsigned at=0;uint32_t cursor=a[15];
    while(*format) {
        if(*format!='%'){if(at==1023)goto overflow;result[at++]=*format++;continue;}
        format++;if(*format=='%'){if(at==1023)goto overflow;result[at++]='%';format++;continue;}
        int left=0,zero=0;unsigned width=0,precision=1023;int have_precision=0;
        if(*format=='-'){left=1;format++;}if(*format=='0'){zero=1;format++;}
        while(*format>='0' && *format<='9'){width=width*10+(unsigned)(*format++-'0');if(width>1023)goto overflow;}
        if(*format=='.'){format++;precision=0;have_precision=1;
            while(*format>='0' && *format<='9'){precision=precision*10+(unsigned)(*format++-'0');if(precision>1023)goto overflow;}}
        int wide=0;if(*format=='l'){wide=1;format++;}else if(*format=='h')format++;
        char op=*format++;uint32_t value=0;unsigned bytes=op=='s' || op=='S' || wide?4:2;
        if(!op || !w16ui_read(c,cursor,&value,bytes))return 0;cursor+=bytes;
        char number[34];const char *text=number;unsigned length=0;int negative=0;
        if(op=='s' || op=='S') {
            text=w16ui_scope_string(c,s,value,0);if(!text)text="(null)";
            while(text[length] && length<precision)length++;
        } else if(op=='c' || op=='C') {number[0]=(char)value;length=1;}
        else if(op=='d' || op=='i' || op=='u' || op=='x' || op=='X') {
            if(op=='d' || op=='i') {
                int32_t signed_value=wide?(int32_t)value:(int16_t)value;
                if(signed_value<0){negative=1;value=0u-(uint32_t)signed_value;}else value=(uint32_t)signed_value;
            }
            unsigned base=op=='x' || op=='X'?16:10;const char *digits=op=='X'?"0123456789ABCDEF":"0123456789abcdef";
            do{number[length++]=digits[value%base];value/=base;}while(value);
            for(unsigned j=0;j<length/2;j++){char t=number[j];number[j]=number[length-1-j];number[length-1-j]=t;}
        } else return w16ui_fail(c,87,"win16-wsprintf-format");
        unsigned pad=width>length+(unsigned)negative?width-length-(unsigned)negative:0;
        if(at+length+pad+(unsigned)negative>1023)goto overflow;
        if(!left && !zero)while(pad){result[at++]=' ';pad--;}
        if(negative)result[at++]='-';
        if(!left)while(pad){result[at++]=zero && !have_precision?'0':' ';pad--;}
        for(unsigned j=0;j<length;j++)result[at++]=text[j];
        while(pad){result[at++]=' ';pad--;}
    }
    result[at]=0;if(!w16ui_write(c,a[0],result,at+1))return 0;*out=at;return 1;
overflow:return w16ui_fail(c,87,"win16-wsprintf-limit");
}
