/* Optional actual-family transport for USER/desktop host fixtures. */
#ifndef FSLIFE_MODEL_CLIENT_H
#define FSLIFE_MODEL_CLIENT_H
#include <stdint.h>
__attribute__((weak)) void fslife_client_mode(int game);
__attribute__((weak)) void fslife_client_frame(const void *,unsigned,unsigned,unsigned,unsigned);
__attribute__((weak)) void fslife_client_palette(const void *,unsigned,unsigned);
__attribute__((weak)) void fslife_client_finish(void);
#endif
