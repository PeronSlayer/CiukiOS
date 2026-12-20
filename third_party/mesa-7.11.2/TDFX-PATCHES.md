# Mesa 7.11.2 tdfx local adaptations

The complete driver is retained. `TDFX-SHA256SUMS` and `UPSTREAM.json`
`files` record the original archive bytes; those hashes are not rewritten
with patched content. Earlier adaptations and exact upstream provenance
are recorded in `docs/validation/fx-mesatdfx.md` (Upstream modifications).

The fx-tdfxops continuation adds these upstream bug fixes:

- `tdfx_state.c`, `tdfxDDDrawBuffer`: stop overwriting the independent
  `ReadBuffer` when selecting a draw attachment.
- `tdfx_state.c`, `tdfxDDReadBuffer`: flush pending primitives and record
  `ctx->ReadBuffer->_ColorReadBufferIndex`, which the original core's
  `main/buffers.c` resolves before this callback.
- `tdfx_span.c`, `HW_READ_LOCK/HW_WRITE_LOCK` and their unlocks: lock the
  actual `driRenderbuffer.backBuffer` of the span, which already selects its
  pitch. This keeps attachment, pointer and pitch consistent for independent
  read/draw selection and software spans such as CopyPixels.

No entry points, formats or original rendering paths are removed. Tests run
front/back reads with opposite draw attachments and changes of draw selection
through the complete original Mesa/Glide/DRM chain on every family identity.
