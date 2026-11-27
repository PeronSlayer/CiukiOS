/* Native event-descriptor set; private to the serialized server. */
#ifndef XDDX_SELECT_H
#define XDDX_SELECT_H
#include <stdint.h>
typedef struct { uint32_t bits[32]; } fd_set;
#define FD_ZERO(set) __builtin_memset((set), 0, sizeof(*(set)))
#define FD_SET(fd, set) ((set)->bits[(unsigned)(fd)/32] |= 1u << ((unsigned)(fd)%32))
#define FD_ISSET(fd, set) ((unsigned)(fd) < 1024u && ((set)->bits[(unsigned)(fd)/32] & (1u << ((unsigned)(fd)%32))))
#endif
