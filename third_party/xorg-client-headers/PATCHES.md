# X11 client headers

No upstream file is modified. The members are the byte-identical files of
`xorgproto-2024.1.tar.xz` (SHA-256 `372225fd40815b8423547f5d890c5debc72e88b91088fbfb13158c20495ccb59`)
and `libX11-1.8.12.tar.xz` (SHA-256 `fa026f9bb0124f4d6c808f9aef4057aad65e7b35d8ff43951cef0abe06bb9a9a`),
downloaded from <https://www.x.org/releases/individual/>. `UPSTREAM.json` records
every member's SHA-256 (verified against the extracted archives at acquisition),
`SHA256SUMS` covers the vendored files. The archives are not vendored.

Round 15 decision 1 (lead): pin these headers instead of writing a compat
header. The module needs `Xlib.h`/`Xutil.h` through the Utah-GLX `GL/glx.h`, and
`Xproto.h`/`Xmd.h`/`Xprotostr.h`/`Xfuncs.h` through the server GLX layer; the
rest of the list is their include closure. Used only by
`sdk/utah-historical/build.py`; the include path orders these headers before any
host directory so the host's `/usr/include/X11` is never read.

Not verified: the OpenPGP signatures (`.sig`, key ids in `UPSTREAM.json`)
because the build host does not hold the signing keys; no key was fetched.
