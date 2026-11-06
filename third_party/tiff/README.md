# TIFF fax code tables

`t4.h` contains the white/black Huffman tables from LibTIFF 4.7.1, fetched
from the tagged upstream mirror. `UPSTREAM.json` records the URL and hashes.
The only change gives the two table definitions `static const` linkage.
The full upstream permission/copyright notice remains in the header and
`LICENSE`, and the image licence inventory includes both notice and provenance.

CiukiOS uses these tables with its bounded decoder in
`apps/accessories/viewer_fax.inc`; it does not include LibTIFF `.c` files or
export any LibTIFF symbols. The rest of LibTIFF is not vendored.
