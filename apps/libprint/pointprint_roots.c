/* Period code-signing trust anchors (generated table, third_party/pointprint-roots/README.md).
 * SPDX-License-Identifier: MIT (code); the certificates keep their sources' terms. */
#include "pointprint_trust.h"
#include <stdint.h>
#include "pointprint_roots.inc"
const struct pp_trust_root *pp_trust_default_roots(size_t *count)
{
    if (count) *count = sizeof(pp_roots) / sizeof(pp_roots[0]);
    return pp_roots;
}
