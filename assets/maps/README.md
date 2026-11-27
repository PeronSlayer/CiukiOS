# Date/Time geographic selector

Made with Natural Earth. The land data are from Natural Earth 5.1.2,
`geojson/ne_110m_land.geojson`, Git blob
`04811d72fff2701ec67587e30ad8942675b511e3`:
https://github.com/nvkelso/natural-earth-vector/blob/v5.1.2/geojson/ne_110m_land.geojson

The complete source is retained as a deterministic gzip stream (mtime zero).
Natural Earth data are in the Public Domain. Principal authors: Tom Patterson
and Nathaniel Vaughn Kelso, with the Natural Earth contributors. Terms and
upstream source-data notices: https://www.naturalearthdata.com/about/terms-of-use/
The authors provide the data as a public service without warranties of accuracy,
completeness, merchantability or fitness for a particular purpose. The upstream
terms retain acknowledgements of data contributed by The Washington Post and
the European Commission Joint Research Centre. The complete upstream license
and all its notices are retained in `NATURAL-EARTH-LICENSE.md`.

`zone.tab` is the complete IANA tzdb 2026e representative-coordinate source:
https://github.com/eggert/tz/blob/2026e/zone.tab
Its Public Domain notice is retained in the file. These coordinates identify
representative locations, not political time-zone boundaries. Fixed-offset
zones use their standard meridian on the equator.

`python3 assets/maps/generate.py` deterministically emits the 240 by 120,
one-bit equirectangular land map and the locations for the existing bundled
zone IDs into `apps/control/timezone_map.h`. No runtime file I/O, new image
decoder or floating-point renderer is needed. Neither geographic data nor
this display replaces the existing IANA POSIX rules.
