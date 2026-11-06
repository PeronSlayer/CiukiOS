# PL_MPEG in CiukiOS

Upstream: https://github.com/phoboslab/pl_mpeg

Imported `pl_mpeg.h` blob: `b42f53f89f868a697435ab1e15742f370819ffbc`.
The author and upstream SPDX `MIT` notice remain in the file; the upstream
README is preserved beside it. Upstream supplies no separate licence file;
`LICENSE` reproduces the standard MIT terms identified by its SPDX notice.

Ciuki changes: optional `PLM_NO_LIBC` for freestanding compilation; checked
allocation of the fixed-memory buffers/video/audio decoders; checked video
frame allocation; fixed-memory buffers retain their bytes for EOF and rewind;
reject negative/free-format MPEG audio bitrate indices;
require only the sequence-header bytes actually present (optional matrices
are checked separately). Ciuki's adapter uses only fixed-memory elementary
video buffers after validating the container, stream dimensions and
frame geometry. No network, host decoder, runtime source downloader or host
library is used by the guest.

The complete upstream source is available at the URL above. These changes
are provided in the same source tree. `sdk/win32/codecs/active_movie.c` and
the graph implementation use LGPL-2.1-or-later; the upstream decoder remains
MIT licensed.

Audio Layers I/II/III use the repository's byte-identical pinned CC0 minimp3
header. JPEG reuses the existing stb_image header with its optional
freestanding include guard. The runtime uses scalar code on the i686 baseline.
