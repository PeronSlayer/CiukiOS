/* SPDX-License-Identifier: MIT
 * fx-browser2-webfonts: BrotliDecoderDecompress() for FreeType's WOFF2 code
 * (src/sfnt/sfwoff2.c) with the decoder state on the heap.
 *
 * Google Brotli 1.2.1's own BrotliDecoderDecompress() keeps a
 * BrotliDecoderState on the stack, a 5 KiB frame, above the 4 KiB limit of
 * CiukiOS user code. third_party/brotli stays unchanged: decode.c is built
 * with -DBrotliDecoderDecompress=BrotliDecoderDecompressStackState, and this
 * file provides the public name with the same behaviour
 * (https://github.com/google/brotli/blob/v1.2.1/c/dec/decode.c) using the
 * heap instance API (BrotliDecoderCreateInstance). */
#include <stdint.h>
#include <stddef.h>
#include <brotli/decode.h>

BrotliDecoderResult BrotliDecoderDecompress(size_t encoded_size,
		const uint8_t *encoded_buffer, size_t *decoded_size,
		uint8_t *decoded_buffer)
{
	BrotliDecoderState *s = BrotliDecoderCreateInstance(NULL, NULL, NULL);
	BrotliDecoderResult result;
	size_t total_out = 0;
	size_t available_in = encoded_size;
	const uint8_t *next_in = encoded_buffer;
	size_t available_out = *decoded_size;
	uint8_t *next_out = decoded_buffer;

	if (s == NULL)
		return BROTLI_DECODER_RESULT_ERROR;
	result = BrotliDecoderDecompressStream(s, &available_in, &next_in,
			&available_out, &next_out, &total_out);
	*decoded_size = total_out;
	BrotliDecoderDestroyInstance(s);
	return result == BROTLI_DECODER_RESULT_SUCCESS ?
			result : BROTLI_DECODER_RESULT_ERROR;
}
