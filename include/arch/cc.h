#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
uint32_t bm_rand(void);
#ifdef __cplusplus
}
#endif

#define LWIP_RAND()              bm_rand()
#define LWIP_PLATFORM_ASSERT(x)  do { for (;;) {} } while (0)
