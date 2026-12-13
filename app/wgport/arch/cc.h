/* portage lwIP sous Linux (NO_SYS) : le reste vient des en-tetes standard */
#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#define LWIP_TIMEVAL_PRIVATE 0
#define LWIP_PLATFORM_DIAG(x) do { } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { fprintf(stderr, "lwip: %s (%s:%d)\n", x, __FILE__, __LINE__); abort(); } while (0)
unsigned wg_rand(void);
#define LWIP_RAND() wg_rand()
#endif
