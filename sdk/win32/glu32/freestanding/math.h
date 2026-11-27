#ifdef W32_HOST_MODEL
#include_next <math.h>
#else
#include "../../opengl32/freestanding/math.h"
#define M_PI 3.14159265358979323846
static inline float sinf(float x) { return (float)sin(x); }
static inline float cosf(float x) { return (float)cos(x); }
static inline float sqrtf(float x) { return (float)sqrt(x); }

#endif
