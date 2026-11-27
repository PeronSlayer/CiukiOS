/* libgsm amalgamation, original notices in third_party/audio/gsm. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#define NeedFunctionPrototypes 1
#define WAV49 1
#define SASR 1
#define Gsm_Coder cc_lib_Gsm_Coder
#define Gsm_Decoder cc_lib_Gsm_Decoder
#define Gsm_Decoding cc_lib_Gsm_Decoding
#define Gsm_Encoding cc_lib_Gsm_Encoding
#define Gsm_LPC_Analysis cc_lib_Gsm_LPC_Analysis
#define Gsm_Long_Term_Predictor cc_lib_Gsm_Long_Term_Predictor
#define Gsm_Long_Term_Synthesis_Filtering cc_lib_Gsm_Long_Term_Synthesis_Filtering
#define Gsm_Preprocess cc_lib_Gsm_Preprocess
#define Gsm_RPE_Decoding cc_lib_Gsm_RPE_Decoding
#define Gsm_RPE_Encoding cc_lib_Gsm_RPE_Encoding
#define Gsm_Short_Term_Analysis_Filter cc_lib_Gsm_Short_Term_Analysis_Filter
#define Gsm_Short_Term_Synthesis_Filter cc_lib_Gsm_Short_Term_Synthesis_Filter
#define Gsm_Update_of_reconstructed_short_time_residual_signal cc_lib_Gsm_Update_of_reconstructed_short_time_residual_signal
#define gsm_A cc_lib_gsm_A
#define gsm_B cc_lib_gsm_B
#define gsm_DLB cc_lib_gsm_DLB
#define gsm_FAC cc_lib_gsm_FAC
#define gsm_H cc_lib_gsm_H
#define gsm_INVA cc_lib_gsm_INVA
#define gsm_L_add cc_lib_gsm_L_add
#define gsm_L_asl cc_lib_gsm_L_asl
#define gsm_L_asr cc_lib_gsm_L_asr
#define gsm_L_mult cc_lib_gsm_L_mult
#define gsm_L_sub cc_lib_gsm_L_sub
#define gsm_MAC cc_lib_gsm_MAC
#define gsm_MIC cc_lib_gsm_MIC
#define gsm_NRFAC cc_lib_gsm_NRFAC
#define gsm_QLB cc_lib_gsm_QLB
#define gsm_abs cc_lib_gsm_abs
#define gsm_add cc_lib_gsm_add
#define gsm_asl cc_lib_gsm_asl
#define gsm_asr cc_lib_gsm_asr
#define gsm_byte cc_lib_gsm_byte
#define gsm_create cc_lib_gsm_create
#define gsm_debug_longword cc_lib_gsm_debug_longword
#define gsm_debug_longwords cc_lib_gsm_debug_longwords
#define gsm_debug_word cc_lib_gsm_debug_word
#define gsm_debug_words cc_lib_gsm_debug_words
#define gsm_decode cc_lib_gsm_decode
#define gsm_destroy cc_lib_gsm_destroy
#define gsm_div cc_lib_gsm_div
#define gsm_encode cc_lib_gsm_encode
#define gsm_explode cc_lib_gsm_explode
#define gsm_frame cc_lib_gsm_frame
#define gsm_implode cc_lib_gsm_implode
#define gsm_mult cc_lib_gsm_mult
#define gsm_mult_r cc_lib_gsm_mult_r
#define gsm_norm cc_lib_gsm_norm
#define gsm_option cc_lib_gsm_option
#define gsm_print cc_lib_gsm_print
#define gsm_signal cc_lib_gsm_signal
#define gsm_sub cc_lib_gsm_sub
#include "../../../third_party/audio/gsm/src/add.c"
#include "../../../third_party/audio/gsm/src/table.c"
#include "../../../third_party/audio/gsm/src/preprocess.c"
#include "../../../third_party/audio/gsm/src/lpc.c"
#include "../../../third_party/audio/gsm/src/long_term.c"
#include "../../../third_party/audio/gsm/src/rpe.c"
#include "../../../third_party/audio/gsm/src/short_term.c"
#include "../../../third_party/audio/gsm/src/code.c"
#include "../../../third_party/audio/gsm/src/decode.c"
#include "../../../third_party/audio/gsm/src/gsm_encode.c"
#include "../../../third_party/audio/gsm/src/gsm_decode.c"
#undef memcpy
#undef assert
#pragma clang diagnostic pop
