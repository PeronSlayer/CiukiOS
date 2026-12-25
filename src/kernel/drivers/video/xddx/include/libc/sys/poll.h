/* <sys/poll.h> of the DDX ports' C library subset: <poll.h> (hosted test
 * builds take the system's). SPDX-License-Identifier: MIT */
#if __STDC_HOSTED__
#include_next <sys/poll.h>
#else
#include "../poll.h"
#endif
