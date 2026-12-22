/* The Linux v6.1.100 VIA module supplies legacy DRI1, not KMS. Compile the
 * release's common CRTC selector and explicit missing-KMS refusal in its
 * UMS configuration. The complete KMS unit remains in the source audit.
 * SPDX-License-Identifier: MIT */
#undef HAVE_DRI
#include "gen/via_kms.c"
