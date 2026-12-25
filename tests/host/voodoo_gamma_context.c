/* SPDX-License-Identifier: GPL-2.0-only
 * No rendering context in the gamma-only native client fixture. Use the
 * upstream type/layout, never a differently sized stand-in for this symbol. */
#define FX_DLL_DEFINITION 1
#include <3dfx.h>
#include <fxdll.h>
#include <glide.h>
#include "fxglide.h"
struct _GlideRoot_s _GlideRoot;
