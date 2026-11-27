#ifndef CIUKI_GLU_WINDEF_H
#define CIUKI_GLU_WINDEF_H
#include <w32/base.h>
#define WINAPI W32API
#define CALLBACK W32API
#define APIENTRY W32API
#define GLAPIENTRY W32API
#define TRUE 1
#define FALSE 0
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#endif
