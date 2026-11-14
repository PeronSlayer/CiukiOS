/* SPDX-License-Identifier: MIT
 * Private DRM ABI declarations. Commands use the DRM command index at the
 * Ciuki device-control boundary; these encodings are never host ioctls. */
#ifndef CIUKI_MESA_IOCCOM_H
#define CIUKI_MESA_IOCCOM_H
#define IOC_VOID 0u
#define IOC_OUT 2u
#define IOC_IN 1u
#define IOC_INOUT 3u
#define _IOC(dir,group,nr,size) (((dir)<<30)|((size)<<16)|((group)<<8)|(nr))
#define _IO(g,n) _IOC(IOC_VOID,g,n,0)
#define _IOR(g,n,t) _IOC(IOC_OUT,g,n,sizeof(t))
#define _IOW(g,n,t) _IOC(IOC_IN,g,n,sizeof(t))
#define _IOWR(g,n,t) _IOC(IOC_INOUT,g,n,sizeof(t))
#endif
