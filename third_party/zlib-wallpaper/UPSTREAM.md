# Wallpaper inflate provenance

zlib **1.3.1**, reusing the already vendored `sdk/libzip` source:
https://github.com/madler/zlib/tree/v1.3.1
See also `sdk/libzip/UPSTREAM.md` and the unchanged `LICENSE` here.

Only inflate, its fast path and Huffman tables, and Adler-32 are compiled.
The four `.c` files are unchanged upstream code. Private headers add an outer
include guard so those sources can share one translation unit without
altering any public SDK header. `apps/desktop/image_png.inc` prefixes every
external definition (including `inflate_copyright`) with `wall_zlib_`, uses
`Z_SOLO`, supplies allocation callbacks and uses the existing libc memory
functions (`HAVE_MEMCPY`). Gzip is disabled. PNG chunk/filter/row downscaling
is CiukiOS code in that adapter; it uses only two source rows, a narrow
premultiplied accumulation row and zlib's sliding dictionary.

No duplicate global names may be introduced into libzip or libjpeg;
`tests/host/desktop/test_wallcache.py` checks the amalgamated object's `nm`
definitions against separately compiled zlib units.

| File | Original SHA-256 | Local SHA-256 |
| --- | --- | --- |
| LICENSE | 845efc77857d485d91fb3e0b884aaa929368c717ae8186b66fe1ed2495753243 | 845efc77857d485d91fb3e0b884aaa929368c717ae8186b66fe1ed2495753243 |
| adler32.c | 9cd1443a24ff2a3053961695bd432035c58347386a420d3388232376ebabe211 | 9cd1443a24ff2a3053961695bd432035c58347386a420d3388232376ebabe211 |
| inffast.c | e6ef64ce5dc0a4cd5c7ad08ceeb2b2a698b8447f6bd156057caeb2edab68c0cb | e6ef64ce5dc0a4cd5c7ad08ceeb2b2a698b8447f6bd156057caeb2edab68c0cb |
| inffast.h | 05cc5dc9ff1da7b8b52a4bd8bda0d8a5c236a2f39efe84b941516ea13857e6c5 | cdb610931d16a6c15a1ddf58a5cab316e4075d48465b2fc235df45d059630165 |
| inffixed.h | 237ba710f090e432b62ebf963bee8b302867e9691406b2d3f8ee89ee7bfef9b0 | 09f83169621b2469ce10b7b2b6d8a85c22a0f52ab3dc60723b3b3af5f80ae419 |
| inflate.c | 34c998ce0037c0537c04b03b276f680b945f9b2c9d1e01b287605bd6879f7fd2 | 34c998ce0037c0537c04b03b276f680b945f9b2c9d1e01b287605bd6879f7fd2 |
| inflate.h | e8d4a51b07694bf48cb91979c19974cf6a5ab0b8a09d26ec0d14df349230673e | f2608fe9c95eb1af968eeb41a78a2b651d33aacc353e8ca9500d79e4af38cbd8 |
| inftrees.c | 5d4f335221d2dc76f17abd2577d92c2d7baf68fa6d7f23373b360830493d1563 | 5d4f335221d2dc76f17abd2577d92c2d7baf68fa6d7f23373b360830493d1563 |
| inftrees.h | 0a0fcaf2ae2fae57426bdc06637270e9bba974f35202cadbdba479d946e6409d | 704606a341642de805532839762720573f6cdd6e14f58846cfc375beefe25f59 |
| zconf.h | f5134250a67d57459234b63858f0d9d3ef8dcc48e9e1028d3f4fdcf6eae677ae | 5af5b6378252c5cfe1bc63328e501ed38ba7d35dae063089da248b3dcd9ff7d0 |
| zlib.h | 8a5579af72ea4f427ff00a4150f0ccb3fc5c1e4379f726e101133b1ab9fc600c | 265374adfb58b0020a980716a2aa9fd89018e49211f7fc8f5c26f76ce4e4fd1a |
| zutil.h | dddb2dc7a1dc339ecf2c8e089b366f08bb731c0839c7110240d17ce731bb4fea | 2e5e61ebdd035063ce1b6ae0b82d9f2d13bc8f878ef0c24540d2f40d33a9f38a |
