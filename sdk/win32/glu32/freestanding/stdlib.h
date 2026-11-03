#ifdef W32_HOST_MODEL
#include_next <stdlib.h>
#else
#include "../../opengl32/freestanding/stdlib.h"
double strtod(const char *, char **);

#endif
