/*

Copyright 1990, 1998  The Open Group

Permission to use, copy, modify, distribute, and sell this software and its
documentation for any purpose is hereby granted without fee, provided that
the above copyright notice appear in all copies and that both that
copyright notice and this permission notice appear in supporting
documentation.

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE OPEN GROUP BE LIABLE FOR ANY CLAIM, DAMAGES OR
OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
OTHER DEALINGS IN THE SOFTWARE.

Except as contained in this notice, the name of The Open Group shall
not be used in advertising or otherwise to promote the sale, use or
other dealings in this Software without prior written authorization
from The Open Group.

*/
#include "native_fbmi.h"
#line 305 "xorg-server-1.7.7/mi/miscrinit.c"
static int miZeroLineScreenKeyIndex;
#line 306 "xorg-server-1.7.7/mi/miscrinit.c"
DevPrivateKey miZeroLineScreenKey = &miZeroLineScreenKeyIndex;
#line 308 "xorg-server-1.7.7/mi/miscrinit.c"
void
miSetZeroLineBias(ScreenPtr pScreen, unsigned int bias)
{
    dixSetPrivate(&pScreen->devPrivates, miZeroLineScreenKey, 
					(unsigned long *)(unsigned long)bias);
}
