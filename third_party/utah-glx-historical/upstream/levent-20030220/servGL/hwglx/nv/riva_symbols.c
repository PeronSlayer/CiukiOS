#define FAKESNUM 0 /* fake screen number */

#include "glx_symbols.h"

#include <stdio.h>

#include "riva_glx.h"
#include "riva_symbols.h"
#include "riva_tex.h"

#define RIVA_MINMEMSIZE ( (1024 * 1024) + (128 * 1024) )

#define RIVA_PREFERREDMEMSIZE ( (4 * 1024 * 1024) + (128 * 1024) )


/* This is where we keep per-card information, like
 * cached info on where the mapped video ram is
 * This will be allocated as riva_sinfo[numscreens]
 */
RIVA_GLX_INFO *riva_sinfo=NULL;

/* allocate back, depth buffers, 
 * called from nvHookSymbols only for now.
 * required memory checking already done in nvMapPrivMem() */
static void nvAllocateBuffers(void)
{
   int snum = FAKESNUM;
   char *currfreeptr = riva_sinfo[snum].privMemBase;
   int freebytesleft = riva_sinfo[snum].privMemSize;
   int freeoffset = riva_sinfo[snum].privMemOffset; /* offset from vidram 0 */
   int texturebufsize, backbufsize, depthbufsize;
   
   
   /* use videoareasize as back and depth buffer size for now */
   backbufsize = riva_sinfo[snum].videoareasize;
   depthbufsize = riva_sinfo[snum].videoareasize;   

   /* This is just assumed to always be 0, but it's a consistency thing
    * to have it defined */
   riva_sinfo[snum].frontbufferoffset = 0;

   fprintf(stderr,"nvglx: initial free bytes=%d\n", freebytesleft);

   riva_sinfo[snum].depthbufferoffset = freeoffset;
   riva_sinfo[snum].depthbufmappedaddr = currfreeptr;
   freeoffset += depthbufsize; 
   currfreeptr += depthbufsize;
   freebytesleft -= depthbufsize;

   fprintf(stderr,"nvglx: depthbuffer mapped to %p, offset=%d, size=%d, free bytes=%d\n",
	   riva_sinfo[snum].depthbufmappedaddr,
	   riva_sinfo[snum].depthbufferoffset,
	   depthbufsize, freebytesleft);


   riva_sinfo[snum].backbufferoffset = freeoffset;
   riva_sinfo[snum].backbufmappedaddr = currfreeptr;
   freeoffset += backbufsize;
   currfreeptr += backbufsize;
   freebytesleft -= backbufsize;

   fprintf(stderr,"nvglx: backbuffer mapped to %p, offset=%d, size=%d, free bytes=%d\n",
	   riva_sinfo[snum].backbufmappedaddr,
	   riva_sinfo[snum].backbufferoffset,
	   backbufsize, freebytesleft);

   /* without reserving some memory, random crashes occur.
    * taken from xfree nv driver (nv_driver.c) */
   if (riva_sinfo[snum].riva->Architecture == NV_ARCH_03) {
      freebytesleft -= (32 * 1024);
   } else {
      freebytesleft -= (128 * 1024);
   }
   
   ErrorF("nvglx: %d bytes free in video memory\n", freebytesleft);
   
   riva_sinfo[snum].numtexblocks = freebytesleft / RIVA_TEX_BLOCK_SIZE;

   texturebufsize = riva_sinfo[snum].numtexblocks * RIVA_TEX_BLOCK_SIZE;
   freebytesleft -= texturebufsize;

   fprintf(stderr,"nvglx: will alloc %d texture blocks(0x%x/%d bytes) at %p\n",
	   riva_sinfo[snum].numtexblocks, texturebufsize, texturebufsize,
	   currfreeptr);

    riva_sinfo[snum].textureoffset = freeoffset;
    riva_sinfo[snum].texturebase = currfreeptr;
}

/*
 * return true (1) on okay, false (0) on fail
 * riva_sinfo[].privMemBase,privMemSize   will be set here on okay.
 */
static int nvMapPrivMem(ScrnInfoPtr scrninfoP){
	int screennum=scrninfoP->scrnIndex;
	unsigned int byteoffset;
	int numpixels, maxmemsize, memsize, minmemsize;
	ScreenPtr pScreen;
	FBLinearPtr new_linear;
	NVPtr pNv = NVPTR(scrninfoP);
	unsigned char *dst_start;

	pScreen = screenInfo.screens[screennum];
	xf86QueryLargestOffscreenLinear(pScreen, &numpixels, 32,
	    PRIORITY_EXTREME);

	maxmemsize = numpixels * riva_sinfo[screennum].bytesperpixel;
	
	fprintf (stderr, "nvglx: largest offscreen linear size %d(%d pixels)\n",
	    maxmemsize,numpixels);
	
	/* first check we have really enough memory */
	/* a backbuffer, a depthbuffer, min required texture memory */
	minmemsize = (2 * riva_sinfo[screennum].videoareasize)
	    + RIVA_MINMEMSIZE;
	if (maxmemsize < minmemsize) {
	    fprintf (stderr, "nvglx: not enough memory, min %d bytes needed, %d available\n",
		minmemsize,maxmemsize);
	    fprintf (stderr, "  note: supposedly videoareasize=%ld bytes\n",
		     riva_sinfo[screennum].videoareasize);


	    /* I've tried purging here. It does not help any */

	    return 0;
	}

	/* if there isn't enough room for one screen sized memory and
	 * some texture memory, take all memory.
	 * else leave one screen sized memory to x */
	memsize = riva_sinfo[screennum].videoareasize + RIVA_PREFERREDMEMSIZE;
	if (maxmemsize < (minmemsize + memsize))
	{
	    memsize = maxmemsize;
	} else {
	    memsize = maxmemsize - riva_sinfo[screennum].videoareasize;
	}

	/* convert bytes to pixels */
	numpixels = memsize / riva_sinfo[screennum].bytesperpixel;
	new_linear = xf86AllocateOffscreenLinear(pScreen, numpixels, 32,
	    NULL, NULL, NULL);
	
	if (!new_linear)
	{
	    /* ask again */
	    xf86PurgeUnlockedOffscreenAreas(pScreen);
	    new_linear = xf86AllocateOffscreenLinear(pScreen, numpixels, 32,
		NULL, NULL, NULL);

	    if (!new_linear) {
		numpixels = minmemsize / riva_sinfo[screennum].bytesperpixel;
		new_linear = xf86AllocateOffscreenLinear(pScreen, numpixels,
		    32, NULL, NULL, NULL);
		if (!new_linear) {
		    fprintf (stderr, "nvglx: cannot allocate enough memory\n");
		    return 0;
		}
		memsize = minmemsize;
	    }
	}
	fprintf (stderr, "nvglx: allocated %d bytes\n", memsize);
	
	/* skip front buffer, it is already there */
	byteoffset = new_linear->offset * riva_sinfo[screennum].bytesperpixel;
	dst_start = pNv->FbStart + byteoffset;
	fprintf (stderr, "nvglx: dst_start: %p, byteoffset: %u\n",
	    dst_start, byteoffset);
	
	riva_sinfo[screennum].privMemBase   = dst_start;
	riva_sinfo[screennum].privMemOffset = byteoffset;
	riva_sinfo[screennum].privMemSize   = memsize;

	return 1;
}


static void nv3SetSurfaces2D
(
    RIVA_HW_INST *chip,
    unsigned     surf0,
    unsigned     surf1
)
{
    RivaSurface *Surface = (RivaSurface *)&(chip->FIFO[0x0000E000/4]);

    RIVA_FIFO_FREE(*chip,Tri03,5);
    chip->FIFO[0x00003800] = 0x80000003;
    Surface->Offset        = surf0;
    chip->FIFO[0x00003800] = 0x80000004;
    Surface->Offset        = surf1;
    chip->FIFO[0x00003800] = 0x80000013;
}
static void nv4SetSurfaces2D
(
    RIVA_HW_INST *chip,
    unsigned     surf0,
    unsigned     surf1
)
{
    RivaSurface *Surface = (RivaSurface *)&(chip->FIFO[0x0000E000/4]);

    chip->FIFO[0x00003800] = 0x80000003;
    Surface->Offset        = surf0;
    chip->FIFO[0x00003800] = 0x80000004;
    Surface->Offset        = surf1;
    chip->FIFO[0x00003800] = 0x80000014;
}
static void nv10SetSurfaces2D
(
    RIVA_HW_INST *chip,
    unsigned     surf0,
    unsigned     surf1
)
{
    RivaSurface *Surface = (RivaSurface *)&(chip->FIFO[0x0000E000/4]);

    chip->FIFO[0x00003800] = 0x80000003;
    Surface->Offset        = surf0;
    chip->FIFO[0x00003800] = 0x80000004;
    Surface->Offset        = surf1;
    chip->FIFO[0x00003800] = 0x80000014;
}
static void nv3SetSurfaces3D
(
    RIVA_HW_INST *chip,
    unsigned     surf0,
    unsigned     surf1
)
{
    RivaSurface *Surface = (RivaSurface *)&(chip->FIFO[0x0000E000/4]);

    RIVA_FIFO_FREE(*chip,Tri03,5);
    chip->FIFO[0x00003800] = 0x80000005;
    Surface->Offset        = surf0;
    chip->FIFO[0x00003800] = 0x80000006;
    Surface->Offset        = surf1;
    chip->FIFO[0x00003800] = 0x80000013;
}
static void nv4SetSurfaces3D
(
    RIVA_HW_INST *chip,
    unsigned     surf0,
    unsigned     surf1
)
{
    RivaSurface *Surface = (RivaSurface *)&(chip->FIFO[0x0000E000/4]);

    chip->FIFO[0x00003800] = 0x80000005;
    Surface->Offset        = surf0;
    chip->FIFO[0x00003800] = 0x80000006;
    Surface->Offset        = surf1;
    chip->FIFO[0x00003800] = 0x80000014;
}
static void nv10SetSurfaces3D
(
    RIVA_HW_INST *chip,
    unsigned     surf0,
    unsigned     surf1
)
{
    RivaSurface3D *Surfaces3D = (RivaSurface3D *)&(chip->FIFO[0x0000E000/4]);

    RIVA_FIFO_FREE(*chip,Tri03,4);
    chip->FIFO[0x00003800]         = 0x80000007;
    Surfaces3D->RenderBufferOffset = surf0;
    Surfaces3D->ZBufferOffset      = surf1;
    chip->FIFO[0x00003800]         = 0x80000014;
}



/* 
 * Very important routine.
 * Not only is this routine responsible for "Hooking in XFree server symbols"
 * but also for a lot of large memory allocation:
 *    BACK BUFFER
 *    DEPTH BUFFER
 *    TEXTURE [memory, not exactly a "buffer"]
 * I would LIKE to do this in the more appropriately named nvInitGLX,
 * however, that routine depends on this stuff already being set up.
 *
 * return true (1) on okay, false (0) on fail
 */
int nvHookServerSymbols( void *handle )
{
   int snum=FAKESNUM; /* XXX hardcode screennum. Bad Boy */
   ScrnInfoPtr scrninfoP;
   ScreenPtr screenP;
   NVPtr nvptr;
   int bytesperpixel;

   fprintf(stderr,"DEBUG: in nvHookServerSymbols\n");

   /* Hook into symbols that are in the XFree nv driver specifically */
   if(riva_sinfo !=NULL){
	ErrorF("nvHookServerSymbols: riva_sinfo not NULL?\n");
	return 0;
   }
   scrninfoP=glxsym.scrninfoList[snum];
   screenP=screenInfo.screens[scrninfoP->scrnIndex];

   nvptr=(NVPtr) scrninfoP->driverPrivate;

   riva_sinfo=(RIVA_GLX_INFO*)xalloc(sizeof (RIVA_GLX_INFO) * screenInfo.numScreens);
   if(!riva_sinfo){
	ErrorF("nvHookServerSymbols: xalloc failed\n");
	return 0;
   }
   bzero(riva_sinfo,sizeof (RIVA_GLX_INFO) * screenInfo.numScreens);
   
   switch (scrninfoP->bitsPerPixel)
   {
   case 15:
   case 16:
      bytesperpixel = 2;
      break;
   case 24:
   case 32:
      bytesperpixel = 4;
      break;
   default:
      fprintf (stderr, "nvglx: unusable depth %d bpp\n",
         scrninfoP->bitsPerPixel);
      return 0;
   }
   fprintf(stderr,"GLX: nvHookServerSym: using %d bytesperpixel(bits=%d)\n",
	   bytesperpixel, scrninfoP->bitsPerPixel);
   fprintf(stderr,"   Xserver rgb masks:%lx/%lx/%lx rgbbits:%x\n",
	   scrninfoP->mask.red,
	   scrninfoP->mask.green,
	   scrninfoP->mask.blue,
	   scrninfoP->rgbBits);

   riva_sinfo[snum].bitsperpixel = scrninfoP->bitsPerPixel;
   riva_sinfo[snum].bytesperpixel = bytesperpixel;

   riva_sinfo[snum].xfree_nvrec= nvptr;
   riva_sinfo[snum].riva=&nvptr->riva;

   /* virtual screen size in bytes */
   riva_sinfo[snum].videoareasize = bytesperpixel * scrninfoP->virtualX *
      scrninfoP->virtualY;

   /* map video memory */
   if(!nvMapPrivMem(scrninfoP)){
	ErrorF("nvHookServerSymbols bailing out\n");
	return 0;
   }

   /* allocate back and depth buffers. */
   nvAllocateBuffers();
   
   switch (riva_sinfo[snum].riva->Architecture) {
   case NV_ARCH_03:
      riva_sinfo[snum].SetSurfaces2D = nv3SetSurfaces2D;
      riva_sinfo[snum].SetSurfaces3D = nv3SetSurfaces3D;
      break;
   case NV_ARCH_04:
      riva_sinfo[snum].SetSurfaces2D = nv4SetSurfaces2D;
      riva_sinfo[snum].SetSurfaces3D = nv4SetSurfaces3D;
      break;
   default:
      riva_sinfo[snum].SetSurfaces2D = nv10SetSurfaces2D;
      riva_sinfo[snum].SetSurfaces3D = nv10SetSurfaces3D;
   }

   ErrorF("Sucessfully linked in GLX NV subdriver\n");
   fprintf(stderr,"DEBUG: nvHook wrapup: depthoffset=0x%x, backoffset=0x%x, textureoffset=0x%lx\n",
		riva_sinfo[snum].depthbufferoffset,
		riva_sinfo[snum].backbufferoffset,
		riva_sinfo[snum].textureoffset);

   return 1;
}
