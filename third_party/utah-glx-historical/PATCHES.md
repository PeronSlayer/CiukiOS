# Upstream preservation

No changes to the original archives or to the exposed upstream files.

Round 13 continuation 21 (2026-11-27) only acquired and verified the sources.
The NV03 port is not started in this directory: no build-copy adaptation exists
yet. When one is added, it is applied by a checked script to a build-directory
copy (as `sdk/mesa-historical/build.py` does for Mesa 6.5.3), listed here, and
never to these files.

Measured facts about the unmodified Debian tree (`debian-cvs-20010702`), with
the Mesa 3.2 headers inside the same archive and the archive's own xc-headers:

- `servGL/hwglx/nv/Makefile.in` builds five units: `riva_glx.c`, `riva_ctx.c`,
  `riva_tex.c`, `riva_prim.c`, `riva_symbols.c`. `riva_vb.c` (NVIDIA notice,
  not in `SRCS`) is an inactive upstream file.
- With `-m32 -std=gnu89 -DMESA_PATCH -DMESA31 -DGLXEXT -D__i386__`, include
  paths of the upstream Makefile (`mesa/src` also reachable as `mesaglx/`),
  and without `-DXFree86Server` (that define selects the server-only header
  `GL/glx_ansic.h`, which is in no archive here), all five units compile to
  objects. Their external symbols outside the five units are exactly the 24
  listed in `tests/host/test_gpuhist.py:UTAH_EXTERNALS`: libc/libm/libdl,
  Mesa 3.2 core (`gl_create_context`, `gl_destroy_context`, `gl_make_current`,
  `gl_Viewport`), the server GLX layer (`GLXCreateImage`, `GLXProcs`,
  `glxsym`, `__vislist`), and the xsmesa layer (`XSMesa`, `XSMesaInitVisuals`,
  `XSMesaDestroyBuffer`, `xsmesa_color_to_pixel`, `xsmesa_setup_DD_pointers`).
  All of them are defined inside the same archive (`mesa/src`, `servGL/serverglx`).
- Hardware access is through `GLXSYM(...)` (the `glxsym` pointer table loaded by
  `glx_symbols.c`) and the mapped register block of `riva_hw.h`; there is no
  kernel boundary in the original. The port must replace that table with the
  shared platform services and put the gpuplat D5 verifier in front of the
  command stream, as for ViRGE and Trident.
