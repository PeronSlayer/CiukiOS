/* SPDX-License-Identifier: MIT
 * Mesa 6.5.3 disabled ViRGE's obsolete screen bootstrap, leaving its static
 * driver API unreachable. Preserve the entire original unit exactly once
 * and expose the existing table to a version-matched private loader. */
#include "s3v_xmesa.c"

const struct __DriverAPIRec *gpuhist_s3v_api(void)
{
    return &s3vAPI;
}

void gpuhist_s3v_destroy(__DRIcontextPrivate *context)
{
    s3vDestroyContext(context);
}
