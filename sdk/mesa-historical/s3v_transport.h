/* SPDX-License-Identifier: MIT
 * Private Mesa 6 glue. Included after the original context definition.
 * These are RAM staging services, not a kernel submission/verifier ABI. */
#ifndef GPUHIST_S3V_TRANSPORT_H
#define GPUHIST_S3V_TRANSPORT_H
int gpuhist_s3v_dma_init(s3vContextPtr);
int gpuhist_s3v_control(s3vContextPtr, unsigned);
int gpuhist_s3v_cpu_begin(s3vContextPtr);
int gpuhist_s3v_texture_check(s3vContextPtr, s3vTextureObjectPtr);
int gpuhist_s3v_span_begin(s3vContextPtr, struct gl_renderbuffer *);
void gpuhist_s3v_reserve(s3vContextPtr, unsigned, unsigned);
void gpuhist_s3v_out(s3vContextPtr, unsigned);
void gpuhist_s3v_flush(s3vContextPtr);
void gpuhist_s3v_destroy(__DRIcontextPrivate *);
int gpuhist_s3v_edges_cross(int start02, int delt02, int end01, int delt01, int end12, int delt12, unsigned y01y12);

#undef DMAOUT_CHECK
#undef DMAOUT
#undef DMAFLUSH
#define DMAOUT_CHECK(reg, len) gpuhist_s3v_reserve(vmesa, S3V_##reg##_REG, (len))
#define DMAOUT(value) gpuhist_s3v_out(vmesa, (value))
#define DMAFLUSH() gpuhist_s3v_flush(vmesa)
#endif
