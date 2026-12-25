# fx-d3dtests host test rationale

Research checked against the repository before implementation:

- [OpenGL 2.1, sections 2.11.2 and 6.1.2](https://registry.khronos.org/OpenGL/specs/gl/glspec21.pdf):
  matrix commands and texture-matrix queries reject an active unit at or above
  `MAX_TEXTURE_COORDS`. Test `coords - 1`, `coords`, and the highest accepted
  unit with the same command/query block. If the context rejects
  `GL_MAX_TEXTURE_COORDS`, query `GL_MAX_TEXTURE_UNITS`: the Savage driver
  assigns `MaxTextureCoordUnits = MaxTextureUnits` in `savage_xmesa.c:426`.
  If `coords` itself is not an accepted active unit, check its
  `GL_INVALID_ENUM` instead of issuing matrix commands on a different unit.
- [Microsoft wglGetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglgetprocaddress):
  lookup depends on the current context. Test newer entry points on real
  classic Mesa 7.11.2 and Mesa 21.3.9 softpipe contexts.
- [Wine 9 opengl32 unix_wgl.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/opengl32/unix_wgl.c),
  `wrap_glDebugMessageCallback`, `wrap_glDebugMessageCallbackARB` and
  `gl_debug_message_callback`: native Mesa calls a trampoline which forwards
  the application callback and its original user pointer. Test both exported
  names, synchronous delivery, payload, and unregistering through WGL.
  The raw tagged upstream file was retrieved directly for inspection.
- [KHR_debug](https://registry.khronos.org/OpenGL/extensions/KHR/KHR_debug.txt)
  and [ARB_debug_output](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_debug_output.txt):
  use an application-inserted message with an explicit length and synchronous
  output, asserting the callback arguments and no callback after removal.
- [NV_conditional_render](https://registry.khronos.org/OpenGL/extensions/NV/NV_conditional_render.txt)
  and [ARB_polygon_offset_clamp](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_polygon_offset_clamp.txt):
  test the exact advertised extension names independently of a core-version
  promotion. Use the controlled capability fixture for polygon-offset-clamp;
  that extension postdates Mesa 7.11.2 and its real classic drivers cannot
  advertise it. Include missing-extension and token-boundary cases.
- [EXT_external_objects](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_external_objects.txt)
  adds `GetUnsignedBytevEXT` only when `GL_EXT_memory_object` or
  `GL_EXT_semaphore` is reported. The real softpipe context reports neither:
  [Mesa 21.3.9 st_extensions.c](https://raw.githubusercontent.com/chaotic-cx/mesa-mirror/mesa-21.3.9/src/mesa/state_tracker/st_extensions.c)
  gates these strings on `PIPE_CAP_MEMOBJ` and `PIPE_CAP_FENCE_SIGNAL`.
  [sp_screen.c](https://raw.githubusercontent.com/chaotic-cx/mesa-mirror/mesa-21.3.9/src/gallium/drivers/softpipe/sp_screen.c)
  delegates these capabilities to the zero defaults in
  [u_screen.c](https://raw.githubusercontent.com/chaotic-cx/mesa-mirror/mesa-21.3.9/src/gallium/auxiliary/util/u_screen.c).
  Consequently WGL correctly returns NULL there. This contradicts directive
  item 1(b)'s unconditional positive expectation for that name; the report
  records the requested acceptance clarification.
- [Mesa 21.3.9 get_hash_params.py](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-21.3.9/src/mesa/main/get_hash_params.py#L850):
  `TRANSPOSE_TEXTURE_MATRIX_ARB` still uses
  `CONTEXT_MATRIX_T(TextureMatrixStack), NO_EXTRA`, matching Mesa 7.11.2
  `get.c:922`. Preserve upstream's stack-zero behaviour. The tagged upstream
  source was retrieved from the Mesa mirror and compared with the vendored
  range.

These are native host tests. `W32API` uses the repository's host calling
convention model; these runs do not establish i386 stdcall stack cleanup,
hardware rendering, or image qualification. LeakSanitizer and the i386 H1
adapter require reruns outside the implementer's sandbox, recorded in
`build/codex/d3dtests-report.md`.
The callback fixture uses the generated extension boundary's unsigned enum
parameters explicitly: TinyGL's host `GLenum` is signed. Matching these C
types preserves UBSan's function-type checks; both callback names pass with
those checks enabled. The strict external-object expectation still fails as
documented above and needs an acceptance decision.
