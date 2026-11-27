/* SPDX-License-Identifier: MIT
 * Private Mesa 6 target declarations; never installed as a public SDK API.
 * Keep the shared CRT/ICD separation and supply the BSD integer spellings
 * used by the original DRI format utility (absent from the Wine CRT).
 */
#include "../mesa/compat-pe/pe_config.h"
#include <stdint.h>
#include <io.h>
typedef uint8_t u_int8_t;
typedef uint16_t u_int16_t;
typedef uint32_t u_int32_t;
typedef uint64_t u_int64_t;
