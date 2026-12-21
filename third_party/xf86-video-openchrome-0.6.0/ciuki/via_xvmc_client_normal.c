#ifdef HAVE_DRI
#define CX_PRO 0
#define CX_CREATE chrome_xvmc_normal_create
#define CX_DESTROY chrome_xvmc_normal_destroy
#define CX_LINK chrome_xvmc_normal_link
#define CX_DRAWABLE chrome_xvmc_normal_drawable
#define CX_CHILD chrome_xvmc_normal_child
#define CX_CHILD_DESTROY chrome_xvmc_normal_child_destroy
#define CX_PREFIX(name) CXN_##name
#include "via_xvmc_client_impl.h"
#endif
