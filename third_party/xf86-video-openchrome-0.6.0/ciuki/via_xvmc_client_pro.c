#ifdef HAVE_DRI
#define CX_PRO 1
#define CX_CREATE chrome_xvmc_pro_create
#define CX_DESTROY chrome_xvmc_pro_destroy
#define CX_LINK chrome_xvmc_pro_link
#define CX_DRAWABLE chrome_xvmc_pro_drawable
#define CX_CHILD chrome_xvmc_pro_child
#define CX_CHILD_DESTROY chrome_xvmc_pro_child_destroy
#define CX_PREFIX(name) CXP_##name
#include "via_xvmc_client_impl.h"
#endif
