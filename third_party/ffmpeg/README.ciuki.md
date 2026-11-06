# QuickTime decoder algorithm references

`qtpalettes.h` preserves the exact palette arrays and copyright/licence header
from FFmpeg tag n7.1 `libavformat/qtpalette.c`.
https://github.com/FFmpeg/FFmpeg/blob/n7.1/libavformat/qtpalette.c

`active_smc.h` is a bounded adaptation of the block opcodes, pair/quad/octet
cache and flag bit ordering documented by FFmpeg's SMC implementation:
https://github.com/FFmpeg/FFmpeg/blob/n7.1/libavcodec/smc.c

Copyright (C) 2003 The FFmpeg project. Algorithm reference author Mike Melanson.
Copyright (c) 2001 Fabrice Bellard; (c) 2009 Baptiste Coudurier;
(c) 2015 Mats Peterson (QuickTime palettes).

Both are LGPL-2.1-or-later. The complete corresponding sources are available
at the URLs above. Ciuki's adapted source is distributed in this repository;
the LGPL 2.1 text is in `sdk/win32/COPYING.LIB`.
